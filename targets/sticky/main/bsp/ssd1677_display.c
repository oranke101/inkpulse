/* SSD1677 display backend for the reTerminal Sticky 3.97″ (800×480 e-paper). Implements the esp32s3_display.h interface.
 *
 * - The game draws at logical 400×240 (1bpp, 1 = ink). present() copies only the changed rows into a 1× shadow, queues them
 *   in the refresh policy (epd_policy) and returns at once — it never waits on the panel waveform. wait_idle() is immediate
 *   too (the shadow copy is already done).
 * - A refresh task (core 1, priority 5) takes one job from the policy whenever the panel is free, scales it 2× (ssd1677_pack)
 *   and sends it; presents that arrive while the panel is busy merge into the next job. Jobs: DU (custom 105-byte waveform,
 *   ~183 ms per refresh), partial (factory waveform, RED = previous image — wide changes), wash (factory waveform,
 *   RED = inverted BW, ~0.5–0.64 s — clears DU traces when idle) and full (0xF7, ~1.7 s). After a differential refresh the
 *   chip swaps the BW and RED planes, so both planes of the refreshed window are rewritten afterwards. After a custom LUT has
 *   been loaded, the only way back to the factory waveform is a HW reset + init + rewriting both planes.
 * - Running the custom DU after a HW reset (which a full refresh and a wake from sleep both do) without a factory 0xFC refresh
 *   first turns the whole background rough grey (with both 0xCC and 0x0C). So the first DU after a reset is drawn as a
 *   factory partial refresh (s_fc_ok), and the custom DU is used from then on.
 * - Four modes; EPD_MODE_DEFAULT = B (picked by side-by-side comparison on the device):
 *   A  = custom DU 0xCC (5 frames, power on/off with every refresh) — the fallback when a scan fails, and the only mode on
 *        SSD2677.
 *   C  = custom DU 0x0C (5 frames, power kept on) — sends 0xC0 first if off; when idle, the policy's OFF job sends 0x03.
 *   B  = per-pixel drive, 2 frames × 4 pulses; B8 = 1 frame × 8 (epd_scan.h) — each scan pulses only the changed pixels
 *        once, and presents are taken between scans.
 *   s_powered tracks the power state (from activate's ctrl2 bits: 0x03 → off, 0xC0 → on; failure, reset or sleep → off).
 *   A factory 0xFC refresh also ends with power on, so after it the order is 0x32 → 0x0C with no 0xC0 (the order measured
 *   to leave a clean background). The policy inputs (scan allowed, powered) are used only in C, B and B8 — A runs the plain
 *   job flow. The scan buffers (48 KB counters, internal RAM first; 12 KB drive; 48 KB mask) are allocated on the first
 *   switch to B or B8. If a scan activation fails, the batch is cancelled and synced and the mode falls back to A — a
 *   differential refresh does not redraw cancelled pixels, so the idle wash (policy dirty = accepted range) covers them.
 * - wait_shown() blocks until every queued job is visible (before sleep or power-off). set_lpm(true) puts an idle panel into
 *   deep sleep (0x10); the next job wakes it with a HW reset. hold_pins() finishes a full refresh, then sleeps the panel and
 *   latches the pins.
 * - Chip detection: the idle BUSY level after reset — LOW on SSD1677, HIGH on SSD2677. On SSD2677 BUSY is read inverted and
 *   no custom LUT is used (DU becomes the factory differential waveform — untested). If detection fails, assume SSD1677 and
 *   warn.
 * - The SD card (sdspi, CS 8) shares the SPI2 bus — display write sequences are wrapped in spi_device_acquire_bus, and the
 *   bus is released while waiting on BUSY. CS is driven by hand (with several devices on the same CS, transfers from the
 *   first device did not arrive).
 * - Diagnostics: every 10 s, if anything changed, one `epd:` line — refresh count, presents per refresh, mean DU busy time,
 *   washes, fulls, present-to-visible median/p95.
 * Waveforms and command order come from bench measurements on this panel. */
#include "esp32s3_display.h"
#include "esp32s3_uptime.h"
#include "esp32s3_cmp.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "epd_policy.h"
#include "epd_scan.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "hal/display.h"
#include "ssd1677_display.h"
#include "ssd1677_pack.h"

static const char *TAG = "epd";

#define PIN_SCLK 13
#define PIN_MOSI 14
#define PIN_MISO 12 /* SD card only — the display has no output (its reads would be 3-wire on MOSI) */
#define PIN_CS 15
#define PIN_DC 16
#define PIN_RST 17
#define PIN_BUSY 18
#define SPI_HZ (10 * 1000 * 1000) /* tested value (image correctness at 20 MHz not yet checked on screen) */
#define DMA_CHUNK 4000
#define LOGICAL_BYTES (SSD1677_LWB * SSD1677_LH) /* 12,000 */
#define PANEL_BYTES (SSD1677_WB * SSD1677_H)     /* 48,000 */
#define BUSY_TIMEOUT_MS 10000
#define FULL_TIMEOUT_MS 15000
#define PWR_TIMEOUT_MS 1000 /* 0xC0, 0x0C, 0x03 — if the power state is wrong, fail fast and log instead of a 10 s stall */
#define FULL_RING 16       /* batches awaiting full ink (each needs `budget` scans — at most `budget` in flight) */
#define SHOWN_WAIT_MS 6000 /* one queued job (full 1.7 s) plus one wash — with margin */
#define EV_IDLE BIT0 /* nothing queued — the last present is visible */
#define EV_HELD BIT1 /* the task took the hold_pins request and put the panel to sleep */
#define LAT_RING 128
#define DIAG_PERIOD_US 10000000LL

#ifndef EPD_DIAG
#define EPD_DIAG 1
#endif


typedef enum { EPD_MODE_A = 0, EPD_MODE_C, EPD_MODE_B, EPD_MODE_B8, EPD_MODE_N } epd_mode_t;
static const char *const k_mode_name[EPD_MODE_N] = {"A", "C", "B", "B8"};
#ifndef EPD_MODE_DEFAULT
#define EPD_MODE_DEFAULT EPD_MODE_B
#endif

static spi_device_handle_t s_dev;
static uint8_t *s_dma;    /* DMA-capable internal RAM chunk */
static uint8_t *s_shadow; /* latest logical image (written by present, under s_mx) */
static uint8_t *s_snap;   /* the refresh task's snapshot */
static uint8_t *s_tx;     /* 2× window to send */
static uint8_t *s_shown;  /* 2× image now on the panel (both planes are rewritten from it when returning to the factory waveform) */
static uint8_t s_lut[SSD1677_LUT_LEN];
static SemaphoreHandle_t s_mx;
static SemaphoreHandle_t s_fall;
static EventGroupHandle_t s_ev;
static TaskHandle_t s_task;
static epd_policy_t s_pol;
static volatile int64_t s_t_rise, s_t_fall;
static int s_busy_idle;          /* idle BUSY level (SSD1677 0, SSD2677 1) */
static ssd1677_chip_t s_chip = SSD1677_CHIP_UNKNOWN;
static bool s_ok;
static bool s_next_wide;         /* the next present is a wide change (never set by the game) — used once, then cleared */
static bool s_invert;            /* show the picture inverted (never set by the game) */
static bool s_lpm_want;          /* deep-sleep the panel when idle (never set by the game) */
static bool s_hold_req;          /* hold_pins — after the queued job (full refresh), sleep the panel and stop the task */
static bool s_asleep;            /* panel in deep sleep (the next job wakes it with a HW reset) */
static int s_lut_frames;         /* 0 = factory (OTP), otherwise frame count of the custom waveform (DU 5, scan 2 or 1) */
static bool s_powered;           /* panel clock and analog on — send 0x0C or 0x03 only while true (powered off, BUSY never pulses) */
static epd_mode_t s_mode = EPD_MODE_A; /* always starts at A — the default arrives via s_mode_req so the first mode_apply runs allocation, policy and chip guard */
static volatile epd_mode_t s_mode_req = EPD_MODE_DEFAULT; /* requested mode (set to A on failure); the refresh task applies it between batches */
static epd_scan_t s_scan;
static uint8_t *s_scan_cnt, *s_scan_drv, *s_mask; /* allocated on the first switch to B or B8 */
static struct {
    int64_t t0;
    uint8_t left;
} s_full_q[FULL_RING];           /* accepted batches — "fully inked" when their remaining scan count reaches 0 */
static int s_full_n;
static bool s_fc_ok;             /* has a factory 0xFC refresh run since the HW reset? if not, the next DU is a factory partial refresh */
static int64_t s_batch_t0;       /* earliest time of the presents not yet visible (µs, 0 = none) */
static uint32_t s_batch_n;       /* number of presents in that batch */

static struct {
    uint32_t presents, du, part, wash, wash_idle, full, errors, du_fc, pwr_on, pwr_off, scans, accepts, cancels;
    uint64_t du_busy_us, batch_presents, pwr_on_us, scan_busy_us, win_rows, scan_bytes;
    uint32_t last_busy_us, win_max;
    uint32_t lat_ms[LAT_RING];
    uint32_t lat_n;
    uint32_t full_ms[LAT_RING];
    uint32_t full_n;
} s_st;

static int busy(void) { return gpio_get_level(PIN_BUSY) != s_busy_idle; }

static void IRAM_ATTR busy_isr(void *arg) {
    (void)arg;
    int64_t t = esp_timer_get_time();
    if (gpio_get_level(PIN_BUSY) != s_busy_idle) {
        s_t_rise = t;
    } else {
        s_t_fall = t;
        BaseType_t w = pdFALSE;
        xSemaphoreGiveFromISR(s_fall, &w);
        if (w) portYIELD_FROM_ISR();
    }
}

/* ── SPI (the caller holds the bus with bus_lock) ── */

static void bus_lock(void) { (void)spi_device_acquire_bus(s_dev, portMAX_DELAY); }
static void bus_unlock(void) { spi_device_release_bus(s_dev); }

/* inv = invert while sending (the wash's RED plane — saves a 48 KB inverted buffer) */
static void tx_bytes_inv(int dc, const uint8_t *b, size_t n, bool inv) {
    gpio_set_level(PIN_CS, 0);
    gpio_set_level(PIN_DC, dc);
    while (n) {
        size_t k = n > DMA_CHUNK ? DMA_CHUNK : n;
        memcpy(s_dma, b, k);
        if (inv)
            for (size_t i = 0; i < k; i++) s_dma[i] = (uint8_t)~s_dma[i];
        spi_transaction_t t = {.length = k * 8, .tx_buffer = s_dma};
        if (spi_device_polling_transmit(s_dev, &t) != ESP_OK) s_st.errors++;
        b += k;
        n -= k;
    }
    gpio_set_level(PIN_CS, 1);
}

static void tx_bytes(int dc, const uint8_t *b, size_t n) { tx_bytes_inv(dc, b, n, false); }

/* Data stream of rows x nb bytes taken from src at row pitch `pitch` (whole rows packed into the DMA buffer, one CS frame) */
static void tx_rows_inv(const uint8_t *src, size_t pitch, int rows, size_t nb, bool inv) {
    if (pitch == nb) {
        tx_bytes_inv(1, src, (size_t)rows * nb, inv);
        return;
    }
    gpio_set_level(PIN_CS, 0);
    gpio_set_level(PIN_DC, 1);
    const int per = (int)(DMA_CHUNK / nb); /* nb <= SSD1677_WB < DMA_CHUNK */
    while (rows > 0) {
        int k = rows < per ? rows : per;
        for (int r = 0; r < k; r++) memcpy(s_dma + (size_t)r * nb, src + (size_t)r * pitch, nb);
        size_t len = (size_t)k * nb;
        if (inv)
            for (size_t i = 0; i < len; i++) s_dma[i] = (uint8_t)~s_dma[i];
        spi_transaction_t t = {.length = len * 8, .tx_buffer = s_dma};
        if (spi_device_polling_transmit(s_dev, &t) != ESP_OK) s_st.errors++;
        src += (size_t)k * pitch;
        rows -= k;
    }
    gpio_set_level(PIN_CS, 1);
}

static void cmd(uint8_t c) { tx_bytes(0, &c, 1); }
static void cmd_n(uint8_t c, const uint8_t *d, size_t n) {
    cmd(c);
    if (n) tx_bytes(1, d, n);
}
static void d1(uint8_t c, uint8_t v) { cmd_n(c, &v, 1); }

/* write src (starting at the window's first byte, row pitch `pitch`) to panel rows [y, y+h) x panel bytes [xb, xb+nb) of RAM
 * plane ram (0x24 BW, 0x26 RED). Every RAM write sets its own window, so a narrow scan window never leaks into other writes. */
static void write_ram_rect(uint8_t ram, const uint8_t *src, size_t pitch, int y, int h, int xb, int nb, bool inv) {
    ssd1677_window_t w;
    if (!ssd1677_window_x(y, h, xb, nb, &w)) return;
    d1(0x11, 0x01);
    cmd_n(0x44, w.x_range, 4);
    cmd_n(0x45, w.y_range, 4);
    cmd_n(0x4E, w.x_count, 2);
    cmd_n(0x4F, w.y_count, 2);
    cmd(ram);
    tx_rows_inv(src, pitch, h, (size_t)nb, inv);
}

/* full-width rows: src (starting at the window's first row) to panel rows [y, y+h) */
static void write_ram_inv(uint8_t ram, const uint8_t *src, int y, int h, bool inv) {
    write_ram_rect(ram, src, SSD1677_WB, y, h, 0, SSD1677_WB, inv);
}

static void write_ram(uint8_t ram, const uint8_t *src, int y, int h) { write_ram_inv(ram, src, y, h, false); }

static void wait_ready(void) {
    int64_t t0 = esp_timer_get_time();
    while (busy() && esp_timer_get_time() - t0 < (int64_t)BUSY_TIMEOUT_MS * 1000) vTaskDelay(1);
}

/* Time from activation (0x22 ctrl2 → 0x20) until BUSY goes idle (µs, negative on failure). The bus is released while waiting. */
static int64_t activate_raw(uint8_t ctrl2, int timeout_ms) {
    bus_lock();
    d1(0x22, ctrl2);
    xSemaphoreTake(s_fall, 0);
    s_t_rise = 0;
    s_t_fall = 0;
    cmd(0x20);
    bus_unlock();
    int64_t t0 = esp_timer_get_time();
    if (xSemaphoreTake(s_fall, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) return -1;
    if (s_t_rise == 0) return busy() ? -2 : s_t_fall - t0;
    return s_t_fall - t0;
}

/* Track power: power-off bits (0x03) → off; only power-on bits (0xC0) → on (includes 0xFC and 0xCC); neither (0x0C) →
 * unchanged; failure → off */
static int64_t activate(uint8_t ctrl2, int timeout_ms) {
    int64_t b = activate_raw(ctrl2, timeout_ms);
    if (b < 0 || (ctrl2 & 0x03)) s_powered = false;
    else if (ctrl2 & 0xC0) s_powered = true;
    return b;
}

static void hw_reset(void) {
    gpio_set_level(PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
}

static void epd_init(void) {
    hw_reset();
    bus_lock();
    cmd(0x12); /* SW reset */
    bus_unlock();
    vTaskDelay(pdMS_TO_TICKS(10));
    wait_ready();
    bus_lock();
    d1(0x18, 0x80); /* internal temperature sensor */
    cmd_n(0x0C, (const uint8_t[]){0xAE, 0xC7, 0xC3, 0xC0, 0x80}, 5); /* booster soft start */
    cmd_n(0x01, (const uint8_t[]){(SSD1677_H - 1) & 0xFF, (SSD1677_H - 1) >> 8, 0x02}, 3); /* gate count, scan direction */
    d1(0x3C, 0x80); /* border */
    d1(0x21, 0x00);
    bus_unlock();
    s_lut_frames = 0;
    s_asleep = false;
    s_fc_ok = false;
    s_powered = false; /* reset — clock and analog off */
}

static void write_both(const uint8_t *src, int y, int h) {
    bus_lock();
    write_ram(0x24, src, y, h);
    write_ram(0x26, src, y, h);
    bus_unlock();
}

/* After a refresh, set both planes to the current image — the chip swaps BW and RED after a differential refresh */
static void sync_rows(int y, int h) {
    write_both(s_tx, y, h);
    memcpy(s_shown + (size_t)y * SSD1677_WB, s_tx, (size_t)h * SSD1677_WB);
}

/* Back to the factory waveform — after a custom LUT or a deep-sleep wake: HW reset + init + both planes = current panel image */
static void lut_otp(void) {
    if (s_lut_frames == 0 && !s_asleep) return;
    epd_init();
    write_both(s_shown, 0, SSD1677_H);
}

/* Custom waveform (frames frames) — leaves the power state alone (0x32 while powered is the clean order: FC leaves power on
 * → 0x32 → 0x0C) */
static void use_lut(uint8_t frames) {
    if (s_asleep) lut_otp();
    if (s_lut_frames == frames) return;
    ssd1677_du_lut(s_lut, frames, SSD1677_DU_FR);
    bus_lock();
    cmd_n(0x32, s_lut, sizeof s_lut);
    bus_unlock();
    s_lut_frames = frames;
}

static void busy_fail(const char *what, int64_t b) {
    s_st.errors++;
    ESP_LOGW(TAG, "%s busy=%lld (BUSY %d), waiting for idle", what, (long long)b, busy());
    wait_ready();
}

static int64_t push_part(int y, int h);

/* Before 0x0C — one 0xC0 if powered off (false on failure) */
static bool power_on(void) {
    if (s_powered) return true;
    int64_t b = activate(0xC0, PWR_TIMEOUT_MS);
    if (b < 0) {
        busy_fail("power-on", b);
        return false;
    }
    s_st.pwr_on++;
    s_st.pwr_on_us += (uint64_t)b;
    return true;
}

/* Before the policy's OFF or sleep — only when powered (0x03 while off gets no BUSY pulse and times out). Not on SSD2677. */
static void power_off(void) {
    if (!s_powered || s_asleep || s_chip == SSD1677_CHIP_SSD2677) return;
    int64_t b = activate(0x03, PWR_TIMEOUT_MS);
    if (b < 0) busy_fail("power-off", b);
    else s_st.pwr_off++;
}

/* Normal update (DU) — custom waveform. SSD2677 uses no custom LUT: factory differential (RED = previous image, drives only
 * changed pixels). */
static int64_t push_du(int y, int h) {
    int64_t b;
    if (s_chip == SSD1677_CHIP_SSD2677) {
        lut_otp();
        bus_lock();
        write_ram(0x24, s_tx, y, h);
        d1(0x3C, 0xC0);
        bus_unlock();
        b = activate(0xFC, BUSY_TIMEOUT_MS);
    } else if (!s_fc_ok || s_asleep) { /* first DU after a reset — factory partial refresh (that FC keeps later DUs from greying the background) */
        s_st.du_fc++;
        return push_part(y, h);
    } else {
        use_lut(SSD1677_DU_FRAMES);
        bool c = s_mode == EPD_MODE_C && power_on(); /* C — 0x0C with power kept on */
        if (s_mode == EPD_MODE_C && !c) { /* power-on failed — 0xCC this time, stay in A from now on (same as B and B8) */
            s_mode_req = EPD_MODE_A;
            ESP_LOGW(TAG, "C power-on failed: 0xCC this time, switching to mode A");
        }
        bus_lock();
        write_ram(0x24, s_tx, y, h);
        d1(0x3C, 0xC0);
        bus_unlock();
        b = c ? activate(0x0C, PWR_TIMEOUT_MS) : activate(0xCC, BUSY_TIMEOUT_MS);
    }
    if (b < 0) busy_fail("du", b);
    sync_rows(y, h);
    return b;
}

/* Wash (factory waveform, RED = inverted BW → re-drives every pixel in the window) */
static int64_t push_wash(int y, int h) {
    lut_otp();
    bus_lock();
    write_ram(0x24, s_tx, y, h);
    write_ram_inv(0x26, s_tx, y, h, true);
    d1(0x3C, 0xC0);
    bus_unlock();
    int64_t b = activate(0xFC, BUSY_TIMEOUT_MS);
    if (b < 0) busy_fail("wash", b);
    else s_fc_ok = true;
    sync_rows(y, h);
    return b;
}

/* Factory partial refresh (RED = current panel image → drives only changed pixels) — wide changes (PART in
 * epd_policy.h) */
static int64_t push_part(int y, int h) {
    lut_otp();
    bus_lock();
    write_ram(0x24, s_tx, y, h);
    write_ram(0x26, s_shown + (size_t)y * SSD1677_WB, y, h); /* previous image — don't trust the plane left by the post-refresh swap */
    d1(0x3C, 0xC0);
    bus_unlock();
    int64_t b = activate(0xFC, BUSY_TIMEOUT_MS);
    if (b < 0) busy_fail("part", b);
    else s_fc_ok = true;
    sync_rows(y, h);
    return b;
}

/* Factory full refresh (0xF7) — first image, before sleep or power-off, safety interval */
static int64_t push_full(void) {
    epd_init();
    write_both(s_tx, 0, SSD1677_H);
    bus_lock();
    d1(0x3C, 0x80);
    bus_unlock();
    int64_t b = activate(0xF7, FULL_TIMEOUT_MS);
    if (b < 0) busy_fail("full", b);
    sync_rows(0, SSD1677_H);
    return b;
}

static void panel_sleep(void) {
    if (s_asleep) return;
    if (s_mode != EPD_MODE_A) power_off(); /* never sleep while powered on — A already powers off after every refresh */
    bus_lock();
    d1(0x10, 0x01); /* deep sleep mode 1 (RAM kept, but waking needs a HW reset, so both planes are rewritten) */
    bus_unlock();
    s_asleep = true;
    s_powered = false;
}

/* ── Per-pixel drive (B, B8 — follows the driver sequence in epd_scan.h) ── */

static uint8_t *big_alloc(size_t n);

static bool scan_mode(void) { return s_mode == EPD_MODE_B || s_mode == EPD_MODE_B8; }
/* Scan shape override (esp32s3_display_set_scan_shape) — requested by the app, applied by mode_apply only between batches
 * (no live counter, no dirty row), so pixels in flight keep the pulse length and count they started with. 0 = mode default. */
static volatile uint16_t s_shape_req; /* frames << 8 | budget: one 16-bit store, so the task never sees half a request */
static uint8_t s_shape_frames, s_shape_budget;
static uint8_t mode_frames(void) { return s_mode == EPD_MODE_B8 ? 1 : 2; }
static uint8_t mode_budget(void) { return s_mode == EPD_MODE_B8 ? 8 : 4; }
static uint8_t scan_frames(void) { return s_shape_frames ? s_shape_frames : mode_frames(); }
static uint8_t scan_budget(void) { return s_shape_budget ? s_shape_budget : mode_budget(); }

/* After a batch ends or is cancelled — set both planes of the bytes the scans wrote to the image (no activation). Must run
 * before any other refresh. Dirty bytes come as rectangles (logical rows x logical bytes, doubled to panel rows and bytes). */
static void scan_sync(void) {
    epd_scan_run_t runs[EPD_SCAN_MAX_RUNS];
    int n = epd_scan_sync_runs(&s_scan, runs);
    if (n == 0) return;
    bus_lock();
    for (int i = 0; i < n; i++) {
        int y0 = runs[i].y0, h = runs[i].y1 - runs[i].y0, xb = 2 * runs[i].x0, nb = 2 * (runs[i].x1 - runs[i].x0);
        const uint8_t *src = s_shown + (size_t)y0 * 2 * SSD1677_WB + xb;
        write_ram_rect(0x24, src, SSD1677_WB, y0 * 2, h * 2, xb, nb, false);
        write_ram_rect(0x26, src, SSD1677_WB, y0 * 2, h * 2, xb, nb, false);
    }
    bus_unlock();
    epd_scan_synced(&s_scan);
}

/* No failed-window argument — rows a failed scan wrote were already marked dirty by epd_scan_plan.
 * repair: in game mode there is no idle wash to redraw the cancelled (faint or undrawn) pixels — s_shown already holds the
 * target, so nothing else re-drives them — so request a FULL now. Not for cancels that a FULL itself causes. Takes s_mx. */
static void scan_cancel(bool repair) {
    if (s_scan_cnt == NULL) return;
    bool live = epd_scan_active(&s_scan);
    if (live) s_st.cancels++;
    epd_scan_cancel(&s_scan);
    scan_sync();
    s_full_n = 0;
    if (!live || !repair) return;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    bool game = s_pol.game;
    if (game) epd_policy_request_full(&s_pol);
    xSemaphoreGive(s_mx);
    if (game) ESP_LOGW(TAG, "scan cancelled in game mode, requesting a full refresh to redraw cancelled pixels");
}

static void lat_push(uint32_t *ring, uint32_t *n, int64_t t0) {
    ring[(*n)++ % LAT_RING] = (uint32_t)((esp_timer_get_time() - t0) / 1000);
}

/* One scan — runs → a mask per run (RED in s_tx, BW in s_mask, each run packed at its own width, back to back) → both planes
 * of each run's rectangle → one 0x0C → step. On failure, cancel and sync, then fall back to A. */
static void scan_one(void) {
    epd_scan_run_t runs[EPD_SCAN_MAX_RUNS];
    int n = epd_scan_plan(&s_scan, runs);
    if (n == 0) return;
    use_lut(scan_frames());
    if (!power_on()) {
        scan_cancel(true);
        s_mode_req = EPD_MODE_A; /* the next mode_apply also turns off scans in the policy */
        ESP_LOGW(TAG, "scan power-on failed: batch cancelled, switching to mode A");
        return;
    }
    int rows = 0;      /* masks for all runs first (outside the bus lock), packed one after another */
    size_t bytes = 0;  /* bytes per plane: each run is 2*h panel rows x 2*(x1-x0) panel bytes */
    for (int i = 0; i < n; i++) {
        epd_scan_masks(&s_scan, s_shown, &runs[i], s_tx + bytes, s_mask + bytes);
        rows += runs[i].y1 - runs[i].y0;
        bytes += (size_t)(runs[i].y1 - runs[i].y0) * 2 * (size_t)(2 * (runs[i].x1 - runs[i].x0));
    }
    bus_lock();
    for (int i = 0, off = 0; i < n; i++) {
        int h = runs[i].y1 - runs[i].y0, xb = 2 * runs[i].x0, nb = 2 * (runs[i].x1 - runs[i].x0);
        write_ram_rect(0x26, s_tx + off, (size_t)nb, runs[i].y0 * 2, h * 2, xb, nb, false);
        write_ram_rect(0x24, s_mask + off, (size_t)nb, runs[i].y0 * 2, h * 2, xb, nb, false);
        off += h * 2 * nb;
    }
    d1(0x3C, 0xC0);
    bus_unlock();
    int64_t b = activate(0x0C, PWR_TIMEOUT_MS);
    if (b < 0) {
        busy_fail("scan", b);
        scan_cancel(true);
        s_mode_req = EPD_MODE_A; /* the next mode_apply also turns off scans in the policy */
        ESP_LOGW(TAG, "scan failed: batch cancelled, switching to mode A");
        return;
    }
    epd_scan_step(&s_scan);
    s_st.scans++;
    s_st.scan_busy_us += (uint64_t)b;
    s_st.win_rows += (uint64_t)rows; /* rows written (sum of runs) — the "rows avg" in the epd: line */
    s_st.scan_bytes += 2 * (uint64_t)bytes; /* RAM data bytes of both planes — the "bytes avg" in the epd: line */
    if ((uint32_t)rows > s_st.win_max) s_st.win_max = (uint32_t)rows;
    int k = 0;
    for (int i = 0; i < s_full_n; i++) { /* fully inked — after each batch's budget-th scan */
        if (--s_full_q[i].left == 0) lat_push(s_st.full_ms, &s_st.full_n, s_full_q[i].t0);
        else s_full_q[k++] = s_full_q[i];
    }
    s_full_n = k;
    if (!epd_scan_active(&s_scan)) scan_sync();
}

/* accept (in place of DU) — the first refresh after a reset is a factory partial refresh (s_fc_ok); after that, accept + one
 * scan within the same job (interface contract) */
static void push_accept(int ly0, int ly1, int64_t batch_t0) {
    if (!s_fc_ok || s_asleep) {
        s_st.du_fc++;
        (void)push_part(ly0 * 2, (ly1 - ly0) * 2);
        return;
    }
    s_st.accepts++;
    if (epd_scan_accept(&s_scan, s_shown, s_tx, ly0, ly1) == 0) return; /* no changed pixels — already visible */
    if (batch_t0 != 0 && s_full_n < FULL_RING) {
        s_full_q[s_full_n].t0 = batch_t0;
        s_full_q[s_full_n++].left = scan_budget();
    }
    scan_one();
}

static bool scan_alloc(void) {
    if (s_scan_cnt != NULL) return true;
    uint8_t *cnt = heap_caps_calloc(1, EPD_SCAN_CNT_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    bool cnt_int = cnt != NULL;
    if (cnt == NULL) cnt = heap_caps_calloc(1, EPD_SCAN_CNT_BYTES, MALLOC_CAP_SPIRAM);
    uint8_t *drv = heap_caps_calloc(1, EPD_SCAN_DRV_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    uint8_t *mask = big_alloc(PANEL_BYTES);
    if (cnt == NULL || drv == NULL || mask == NULL || !epd_scan_init(&s_scan, cnt, drv, scan_budget())) {
        heap_caps_free(cnt);
        heap_caps_free(drv);
        heap_caps_free(mask);
        ESP_LOGW(TAG, "scan buffer alloc failed, mode unchanged");
        return false;
    }
    s_scan_cnt = cnt;
    s_scan_drv = drv;
    s_mask = mask;
    ESP_LOGI(TAG, "scan buffers: counters %s, drive internal, mask %s, internal RAM free %u", cnt_int ? "internal" : "PSRAM",
             esp_ptr_external_ram(mask) ? "PSRAM" : "internal", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    return true;
}

/* Apply the requested mode and scan shape between batches (refresh task) */
static void mode_apply(void) {
    epd_mode_t req = s_mode_req;
    const uint16_t shape = s_shape_req;
    const uint8_t fr = (uint8_t)(shape >> 8), bu = (uint8_t)shape;
    if ((fr != s_shape_frames || bu != s_shape_budget) && scan_mode() && s_scan_cnt != NULL && !epd_scan_active(&s_scan) &&
        s_scan.n_dirty == 0 && epd_scan_set_budget(&s_scan, bu ? bu : mode_budget())) {
        s_shape_frames = fr;
        s_shape_budget = bu;
        ESP_LOGI(TAG, "epd: scan shape %u frames x %u pulses", (unsigned)scan_frames(), (unsigned)scan_budget());
    }
    if (req == s_mode) return;
    if (s_chip == SSD1677_CHIP_SSD2677 && req != EPD_MODE_A) {
        s_mode_req = EPD_MODE_A;
        ESP_LOGW(TAG, "epd: SSD2677 supports mode A only");
        return;
    }
    bool to_scan = req == EPD_MODE_B || req == EPD_MODE_B8;
    if (to_scan && !scan_alloc()) {
        s_mode_req = s_mode;
        return;
    }
    scan_cancel(true); /* leftover batch — faint pixels get the idle wash (game mode requests a full refresh) */
    s_mode = req;
    if (to_scan) (void)epd_scan_set_budget(&s_scan, scan_budget());
    xSemaphoreTake(s_mx, portMAX_DELAY);
    epd_policy_allow_scan(&s_pol, to_scan);
    xSemaphoreGive(s_mx);
    ESP_LOGI(TAG, "epd: mode %s", k_mode_name[s_mode]);
}

static void diag_tick(void) {
#if EPD_DIAG
    static int64_t s_last;
    static uint32_t s_last_presents = UINT32_MAX;
    int64_t now = esp_timer_get_time();
    if (now - s_last < DIAG_PERIOD_US || s_st.presents == s_last_presents) return;
    s_last = now;
    s_last_presents = s_st.presents;
    uint32_t n = s_st.lat_n < LAT_RING ? s_st.lat_n : LAT_RING;
    uint32_t sorted[LAT_RING];
    memcpy(sorted, s_st.lat_ms, n * sizeof sorted[0]);
    qsort(sorted, n, sizeof sorted[0], cmp_u32);
    uint32_t upd = s_st.du + s_st.du_fc + s_st.part + s_st.wash + s_st.full + s_st.accepts;
    uint32_t fn = s_st.full_n < LAT_RING ? s_st.full_n : LAT_RING;
    uint32_t fsorted[LAT_RING];
    memcpy(fsorted, s_st.full_ms, fn * sizeof fsorted[0]);
    qsort(fsorted, fn, sizeof fsorted[0], cmp_u32);
    ESP_LOGI(TAG, "epd: chip=%s present=%" PRIu32 " refresh=%" PRIu32 "(du %" PRIu32 " part %" PRIu32 " wash %" PRIu32 "/idle %" PRIu32 " full %" PRIu32
                  ") du->part %" PRIu32 " present/refresh=%.2f du_busy=%.1fms shown median=%" PRIu32 "ms p95=%" PRIu32 "ms errors=%" PRIu32,
             ssd1677_chip_name(s_chip), s_st.presents, upd, s_st.du, s_st.part, s_st.wash, s_st.wash_idle, s_st.full,
             s_st.du_fc, upd ? (double)s_st.batch_presents / upd : 0.0, s_st.du ? s_st.du_busy_us / 1000.0 / s_st.du : 0.0,
             n ? sorted[n / 2] : 0, n ? sorted[n * 95 / 100] : 0, s_st.errors);
    if (s_mode != EPD_MODE_A || s_st.scans || s_st.pwr_on)
        ESP_LOGI(TAG, "epd: stack free=%u mode=%s accept=%" PRIu32 " scan=%" PRIu32 "(busy %.1fms rows avg %.1f max %" PRIu32 " bytes avg %.0f) cancel=%" PRIu32
                      " inked median=%" PRIu32 "ms p95=%" PRIu32 "ms on=%" PRIu32 "(%.1fms) off=%" PRIu32,
                 (unsigned)uxTaskGetStackHighWaterMark(NULL), k_mode_name[s_mode], s_st.accepts, s_st.scans, s_st.scans ? s_st.scan_busy_us / 1000.0 / s_st.scans : 0.0,
                 s_st.scans ? (double)s_st.win_rows / s_st.scans : 0.0, s_st.win_max,
                 s_st.scans ? (double)s_st.scan_bytes / s_st.scans : 0.0, s_st.cancels,
                 fn ? fsorted[fn / 2] : 0, fn ? fsorted[fn * 95 / 100] : 0, s_st.pwr_on,
                 s_st.pwr_on ? s_st.pwr_on_us / 1000.0 / s_st.pwr_on : 0.0, s_st.pwr_off);
#endif
}

static void refresh_task(void *arg) {
    (void)arg;
    (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY); /* wait for the first present — no full refresh of a blank image */
    for (;;) {
        mode_apply();
        xSemaphoreTake(s_mx, portMAX_DELAY);
        uint32_t now_ms = uptime_ms();
        /* feed driver state to the policy before every next() (epd_policy.h). In A both are false: the plain job flow */
        epd_policy_scan_left(&s_pol, scan_mode() && epd_scan_active(&s_scan));
        epd_policy_powered(&s_pol, s_mode != EPD_MODE_A && s_powered && s_chip != SSD1677_CHIP_SSD2677);
        bool pending_before = epd_policy_pending(&s_pol);
        epd_act_t a = epd_policy_next(&s_pol, now_ms);
        int64_t batch_t0 = 0;
        uint32_t batch_n = 0;
        bool invert = s_invert, want_sleep = s_lpm_want, hold = s_hold_req;
        uint32_t wait = UINT32_MAX;
        const bool off = a.kind == EPD_ACT_OFF; /* image unchanged — don't touch "visible" */
        if (a.kind != EPD_ACT_NONE && !off) {
            xEventGroupClearBits(s_ev, EV_IDLE); /* a job started without a present (e.g. idle wash) isn't "visible" until it ends */
            memcpy(s_snap + (size_t)a.y0 * SSD1677_LWB, s_shadow + (size_t)a.y0 * SSD1677_LWB,
                   (size_t)(a.y1 - a.y0) * SSD1677_LWB);
            if (pending_before) {
                batch_t0 = s_batch_t0;
                batch_n = s_batch_n;
                s_batch_t0 = 0;
                s_batch_n = 0;
            }
        } else if (!off) {
            wait = epd_policy_wait_ms(&s_pol, now_ms);
            xEventGroupSetBits(s_ev, EV_IDLE); /* no queued job and no scans left — the last present is fully visible */
        }
        xSemaphoreGive(s_mx);

        if (off) {
            power_off();
            xSemaphoreTake(s_mx, portMAX_DELAY);
            epd_policy_done(&s_pol, uptime_ms());
            xSemaphoreGive(s_mx);
            continue;
        }

        if (a.kind == EPD_ACT_NONE) {
            if (hold) {
                s_asleep = false; /* the last full refresh woke the panel — make sure it sleeps again */
                panel_sleep();
                xEventGroupSetBits(s_ev, EV_HELD);
                vTaskSuspend(NULL); /* right before deep sleep or power-off — never resumes */
                continue;
            }
            diag_tick();
            if (want_sleep && !s_asleep && wait == UINT32_MAX) panel_sleep(); /* after any pending idle wash */
            TickType_t to = wait == UINT32_MAX ? pdMS_TO_TICKS(DIAG_PERIOD_US / 1000) : pdMS_TO_TICKS(wait) + 1;
            (void)ulTaskNotifyTake(pdTRUE, to);
            continue;
        }
        if (a.cancel_scan) scan_cancel(a.kind == EPD_ACT_PART); /* PART, FULL — cancel and sync the batch first (faint pixels left get the idle wash) */
        if (a.kind != EPD_ACT_SCAN) (void)ssd1677_pack_rows(s_snap, SSD1677_LWB, a.y0, a.y1, invert, s_tx);
        int py = a.y0 * SSD1677_SCALE, ph = (a.y1 - a.y0) * SSD1677_SCALE;
        int64_t b = 0;
        switch (a.kind) {
        case EPD_ACT_SCAN:
            scan_one();
            break;
        case EPD_ACT_DU: {
            if (scan_mode()) { /* accept + one scan — the end of this job = first ink */
                push_accept(a.y0, a.y1, batch_n > 0 ? batch_t0 : 0);
                break;
            }
            uint32_t fc0 = s_st.du_fc;
            b = push_du(py, ph);
            if (s_st.du_fc != fc0) break; /* drawn as a factory partial refresh — counted as du->part, not in the du count or mean */
            s_st.du++;
            if (b > 0) s_st.du_busy_us += (uint64_t)b;
            break;
        }
        case EPD_ACT_PART:
            b = push_part(py, ph);
            s_st.part++;
            break;
        case EPD_ACT_WASH:
            b = push_wash(py, ph);
            s_st.wash++;
            if (!pending_before) s_st.wash_idle++;
            break;
        default:
            b = push_full();
            s_st.full++;
            break;
        }
        if (a.kind != EPD_ACT_SCAN) s_st.last_busy_us = b > 0 ? (uint32_t)b : 0;
        xSemaphoreTake(s_mx, portMAX_DELAY);
        epd_policy_done(&s_pol, uptime_ms()); /* the OFF deadline counts from the end time */
        xSemaphoreGive(s_mx);
        if (batch_n > 0) {
            s_st.batch_presents += batch_n;
            lat_push(s_st.lat_ms, &s_st.lat_n, batch_t0); /* B, B8: first ink (end of the accepting scan) */
        }
    }
}

/* ── Interface (esp32s3_display.h) ── */

static void out_pin(int pin, int lvl) {
    gpio_reset_pin((gpio_num_t)pin);
    gpio_set_direction((gpio_num_t)pin, GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)pin, lvl);
}

/* Tell the chips apart by the idle BUSY level after reset (SSD1677 LOW, SSD2677 HIGH) */
static void detect_chip(void) {
    hw_reset();
    vTaskDelay(pdMS_TO_TICKS(20));
    uint8_t smp[5];
    for (int i = 0; i < 5; i++) {
        smp[i] = (uint8_t)gpio_get_level(PIN_BUSY);
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    s_chip = ssd1677_chip_from_busy(smp, sizeof smp);
    if (s_chip == SSD1677_CHIP_SSD2677) {
        s_busy_idle = 1;
        ESP_LOGW(TAG, "display chip SSD2677 (BUSY idle HIGH): factory waveforms only, no custom DU (untested)");
    } else {
        s_busy_idle = 0;
        if (s_chip == SSD1677_CHIP_UNKNOWN) {
            ESP_LOGW(TAG, "display chip detection failed (BUSY %u%u%u%u%u), assuming SSD1677", smp[0], smp[1], smp[2], smp[3], smp[4]);
            s_chip = SSD1677_CHIP_SSD1677;
        } else {
            ESP_LOGI(TAG, "display chip SSD1677");
        }
    }
}

static uint8_t *big_alloc(size_t n) {
    uint8_t *p = heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM);
    return p != NULL ? p : heap_caps_calloc(1, n, MALLOC_CAP_8BIT);
}

esp_err_t esp32s3_display_init(void) {
    if (s_ok) return ESP_OK;
    s_dma = heap_caps_malloc(DMA_CHUNK, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    /* PSRAM first, internal RAM if there is none (~120 KB in total) */
    s_shadow = big_alloc(LOGICAL_BYTES);
    s_snap = big_alloc(LOGICAL_BYTES);
    s_tx = big_alloc(PANEL_BYTES);
    s_shown = big_alloc(PANEL_BYTES);
    s_mx = xSemaphoreCreateMutex();
    s_fall = xSemaphoreCreateBinary();
    s_ev = xEventGroupCreate();
    if (!s_dma || !s_shadow || !s_snap || !s_tx || !s_shown || !s_mx || !s_fall || !s_ev) {
        ESP_LOGE(TAG, "buffer alloc failed");
        return ESP_ERR_NO_MEM;
    }
    memset(s_shown, 0xFF, PANEL_BYTES); /* unknown image — fine, the first job is a full refresh */
    /* pins were latched before deep sleep (hold_pins) — release them first */
    static const int outs[] = {PIN_CS, PIN_DC, PIN_RST, PIN_SCLK, PIN_MOSI};
    for (unsigned i = 0; i < sizeof outs / sizeof outs[0]; i++) (void)gpio_hold_dis((gpio_num_t)outs[i]);
    out_pin(PIN_CS, 1);
    out_pin(PIN_DC, 1);
    out_pin(PIN_RST, 1);
    gpio_reset_pin((gpio_num_t)PIN_BUSY);
    gpio_set_direction((gpio_num_t)PIN_BUSY, GPIO_MODE_INPUT);
    gpio_set_pull_mode((gpio_num_t)PIN_BUSY, GPIO_FLOATING);
    spi_bus_config_t bc = {.sclk_io_num = PIN_SCLK, .mosi_io_num = PIN_MOSI, .miso_io_num = PIN_MISO,
                           .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = 4096};
    esp_err_t e = spi_bus_initialize(SPI2_HOST, &bc, SPI_DMA_CH_AUTO);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "SPI bus init failed: %s", esp_err_to_name(e));
        return e;
    }
    spi_device_interface_config_t dc = {.clock_speed_hz = SPI_HZ, .mode = 0, .spics_io_num = -1, .queue_size = 2};
    e = spi_bus_add_device(SPI2_HOST, &dc, &s_dev);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "SPI device add failed: %s", esp_err_to_name(e));
        return e;
    }
    detect_chip();
    gpio_set_intr_type((gpio_num_t)PIN_BUSY, GPIO_INTR_ANYEDGE);
    e = gpio_install_isr_service(0);
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) return e; /* already installed is fine */
    e = gpio_isr_handler_add((gpio_num_t)PIN_BUSY, busy_isr, NULL);
    if (e != ESP_OK) return e;
    epd_init();
    epd_policy_init(&s_pol, SSD1677_LH);
    if (xTaskCreatePinnedToCore(refresh_task, "epd", 6144, NULL, 5, &s_task, 1) != pdPASS) {
        ESP_LOGE(TAG, "refresh task create failed");
        return ESP_ERR_NO_MEM;
    }
    s_ok = true;
    ESP_LOGI(TAG, "SSD1677 %dx%d (logical %dx%d x%d) SPI %dMHz buffers %s, internal RAM free %u", SSD1677_W, SSD1677_H, SSD1677_LW, SSD1677_LH,
             SSD1677_SCALE, SPI_HZ / 1000000, esp_ptr_external_ram(s_tx) ? "PSRAM" : "internal",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    return ESP_OK;
}

int hal_display_width(void) { return SSD1677_LW; }
int hal_display_height(void) { return SSD1677_LH; }
_Static_assert(SSD1677_LW == BOARD_FB_W && SSD1677_LH == BOARD_FB_H, "board.h framebuffer size must equal the SSD1677 logical size");

static bool s_clean_req; /* clean request — the next present turns it into a full refresh (under s_mx) */

hal_err_t hal_display_present(const uint8_t *fb, const hal_rect_t *dirty, size_t n) {
    bool wide = s_next_wide; /* read and clear on entry — never leaks into the next present, whatever path returns */
    s_next_wide = false;
    if (!s_ok || fb == NULL) return HAL_ERR_INVAL;
    int y0 = 0, y1 = SSD1677_LH;
    if (n > 0 && dirty != NULL) {
        y0 = SSD1677_LH;
        y1 = 0;
        for (size_t i = 0; i < n; i++) {
            int a = dirty[i].y, b = dirty[i].y + dirty[i].h;
            if (dirty[i].w <= 0 || dirty[i].h <= 0) continue;
            if (a < y0) y0 = a;
            if (b > y1) y1 = b;
        }
        if (y0 < 0) y0 = 0;
        if (y1 > SSD1677_LH) y1 = SSD1677_LH;
    }
    int c0 = -1, c1 = -1;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    s_st.presents++;
    for (int y = y0; y < y1; y++) {
        uint8_t *dst = s_shadow + (size_t)y * SSD1677_LWB;
        const uint8_t *src = fb + (size_t)y * SSD1677_LWB;
        if (memcmp(dst, src, SSD1677_LWB) != 0) {
            memcpy(dst, src, SSD1677_LWB);
            if (c0 < 0) c0 = y;
            c1 = y + 1;
        }
    }
    if (s_clean_req) {
        s_clean_req = false;
        epd_policy_request_full(&s_pol); /* esp32s3_display_request_clean — factory full refresh with the image just presented */
    }
    bool kick = c0 >= 0 || epd_policy_pending(&s_pol); /* the first present (full pending) wakes the task even with no changed rows */
    if (c0 >= 0) {
        epd_policy_present(&s_pol, c0, c1, wide, uptime_ms());
        if (s_batch_n == 0) s_batch_t0 = esp_timer_get_time();
        s_batch_n++;
    }
    if (kick) xEventGroupClearBits(s_ev, EV_IDLE);
    xSemaphoreGive(s_mx);
    if (kick) xTaskNotifyGive(s_task);
    return HAL_OK;
}

void esp32s3_display_wait_idle(void) {} /* the shadow copy finished inside present — present never waits on the panel */

void esp32s3_display_wait_shown(void) {
    if (!s_ok) return;
    EventBits_t b = xEventGroupWaitBits(s_ev, EV_IDLE, pdFALSE, pdTRUE, pdMS_TO_TICKS(SHOWN_WAIT_MS));
    if (!(b & EV_IDLE)) ESP_LOGW(TAG, "wait_shown timed out after %dms, continuing", SHOWN_WAIT_MS);
}

void esp32s3_display_request_clean(void) {
    if (!s_ok) return;
    /* only set a flag — the full request and the wake happen in the next present, under the same lock that puts the new image
     * in the shadow (waking first would send F7 with the old image, then the new image again as a DU) */
    xSemaphoreTake(s_mx, portMAX_DELAY);
    s_clean_req = true;
    xSemaphoreGive(s_mx);
}

/* Game mode in the refresh policy (epd_policy_set_game). Wakes the task so its wait deadline is recomputed under the new
 * rules. */
void esp32s3_display_set_game_mode(bool on) {
    if (!s_ok) return;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    bool changed = s_pol.game != on;
    epd_policy_set_game(&s_pol, on);
    xSemaphoreGive(s_mx);
    /* wake only on a change — a wake before the first present would release the refresh task's first-present gate and run
     * the boot FULL on a blank shadow */
    if (changed) xTaskNotifyGive(s_task);
}

/* Pulse length (frames at 50 Hz, 1..6) and pulse count (1..EPD_SCAN_BUDGET_MAX) for scan modes B/B8; 0 = the mode's
 * default. Takes effect between batches. Out-of-range values are rejected (false, nothing changes). */
bool esp32s3_display_set_scan_shape(uint8_t frames, uint8_t budget) {
    if (frames > 6 || budget > EPD_SCAN_BUDGET_MAX) return false;
    s_shape_req = (uint16_t)(frames << 8 | budget);
    return true;
}

void esp32s3_display_hold_pins(void) {
    if (!s_ok) return;
    /* the last picture stays up after power-off — make it clean with a factory full refresh (including any earlier
     * presents), then sleep the panel once it is visible */
    xSemaphoreTake(s_mx, portMAX_DELAY);
    epd_policy_request_full(&s_pol);
    s_hold_req = true; /* the task sleeps the panel — only one task uses the SPI */
    xEventGroupClearBits(s_ev, EV_IDLE);
    xSemaphoreGive(s_mx);
    xTaskNotifyGive(s_task);
    EventBits_t b = xEventGroupWaitBits(s_ev, EV_HELD, pdFALSE, pdTRUE, pdMS_TO_TICKS(SHOWN_WAIT_MS));
    if (!(b & EV_HELD)) ESP_LOGW(TAG, "panel sleep timed out after %dms, latching pins anyway", SHOWN_WAIT_MS);
    static const int outs[] = {PIN_CS, PIN_DC, PIN_RST, PIN_SCLK, PIN_MOSI};
    for (unsigned i = 0; i < sizeof outs / sizeof outs[0]; i++) (void)gpio_hold_en((gpio_num_t)outs[i]);
    ESP_LOGI(TAG, "panel asleep, pins latched (du %" PRIu32 " part %" PRIu32 " wash %" PRIu32 " full %" PRIu32 ")", s_st.du, s_st.part,
             s_st.wash, s_st.full);
}

const char *esp32s3_display_chip_name(void) { return ssd1677_chip_name(s_chip); }
bool esp32s3_display_scans_supported(void) { return ssd1677_chip_runs_scans(s_chip); }
