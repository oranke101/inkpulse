#include "buzzer.h"

#include "board.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "buzzer";

#define BZ_MODE LEDC_LOW_SPEED_MODE
#define BZ_TIMER LEDC_TIMER_0
#define BZ_CH LEDC_CHANNEL_0
#define BZ_RES LEDC_TIMER_10_BIT
#define BZ_DUTY_FULL 1024u
#define BZ_HZ_MIN 200u
#define BZ_HZ_MAX 10000u
#ifndef BUZZER_MUTE
#define BUZZER_MUTE 0 /* 1 = start muted (`idf.py -DBUZZER_MUTE=1`); the start screen's SOUND box switches it */
#endif

static esp_timer_handle_t s_stop;
/* The sequence state is shared by the caller's task and the stop timer's callback (esp_timer task); both take this mutex.
 * esp_timer_stop() does not wait for a callback already dispatched, so a callback can run after a new sound replaced its
 * own: every arm records when its timer is due (s_due_us), and a callback that runs before that belongs to the replaced
 * sound and does nothing. (esp_timer_is_active() is true while the callback runs, so it cannot tell them apart.) */
static SemaphoreHandle_t s_mx;
static int64_t s_due_us;
static bool s_ok;
static buzzer_note_t s_seq[BUZZER_SEQ_MAX];
static volatile int s_seq_n, s_seq_i; /* s_seq_i < s_seq_n while a sequence plays */
static uint32_t s_seq_duty;
static volatile bool s_muted = BUZZER_MUTE; /* every note becomes a rest of the same length (timing unchanged) */

static void start_note(uint32_t hz, uint32_t ms, uint32_t duty_pct);

static void silence(void) {
    (void)ledc_set_duty(BZ_MODE, BZ_CH, 0);
    (void)ledc_update_duty(BZ_MODE, BZ_CH);
}

static void stop_cb(void *arg) {
    (void)arg;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    if (esp_timer_get_time() + 100 < s_due_us) { /* not this arm's expiry: a replaced sound's callback */
    } else if (s_seq_i + 1 < s_seq_n) { /* next note of a sequence (runs in the esp_timer task) */
        s_seq_i++;
        start_note(s_seq[s_seq_i].hz, s_seq[s_seq_i].ms, s_seq_duty);
    } else {
        s_seq_n = 0;
        silence();
    }
    xSemaphoreGive(s_mx);
}

esp_err_t buzzer_init(void) {
    ledc_timer_config_t t = {
        .speed_mode = BZ_MODE,
        .duty_resolution = BZ_RES,
        .timer_num = BZ_TIMER,
        .freq_hz = 4000,
        .clk_cfg = LEDC_USE_XTAL_CLK, /* pitch stays put if APB frequency changes */
    };
    esp_err_t e = ledc_timer_config(&t);
    if (e == ESP_OK) {
        ledc_channel_config_t c = {
            .gpio_num = BOARD_BUZZER_GPIO,
            .speed_mode = BZ_MODE,
            .channel = BZ_CH,
            .timer_sel = BZ_TIMER,
            .duty = 0,
            .hpoint = 0,
        };
        e = ledc_channel_config(&c);
    }
    if (e == ESP_OK) {
        s_mx = xSemaphoreCreateMutex();
        if (s_mx == NULL) e = ESP_ERR_NO_MEM;
    }
    if (e == ESP_OK) {
        const esp_timer_create_args_t a = {.callback = stop_cb, .name = "buzzer_stop"};
        e = esp_timer_create(&a, &s_stop);
    }
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "init failed: %s", esp_err_to_name(e));
        gpio_set_direction((gpio_num_t)BOARD_BUZZER_GPIO, GPIO_MODE_OUTPUT);
        gpio_set_level((gpio_num_t)BOARD_BUZZER_GPIO, 0);
        return e;
    }
    s_ok = true;
    return ESP_OK;
}

/* Arm the stop timer; if that fails, end the sequence so it does not stay "busy" with nothing to end it. */
static void arm_stop(uint32_t ms) {
    s_due_us = esp_timer_get_time() + (int64_t)ms * 1000;
    esp_err_t e = esp_timer_start_once(s_stop, (uint64_t)ms * 1000u);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "stop timer failed: %s", esp_err_to_name(e));
        s_seq_n = 0;
        silence();
    }
}

/* Start one note now (caller holds s_mx); the stop timer fires after ms. hz 0 = rest (silent but timed). */
static void start_note(uint32_t hz, uint32_t ms, uint32_t duty_pct) {
    if (s_muted || hz == 0 || duty_pct == 0) {
        silence();
        arm_stop(ms);
        return;
    }
    if (hz < BZ_HZ_MIN) hz = BZ_HZ_MIN;
    if (hz > BZ_HZ_MAX) hz = BZ_HZ_MAX;
    if (duty_pct > 50) duty_pct = 50;
    esp_err_t e = ledc_set_freq(BZ_MODE, BZ_TIMER, hz);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "freq %luHz failed: %s", (unsigned long)hz, esp_err_to_name(e));
        silence();
        arm_stop(ms); /* keep a sequence moving — else it stays "busy" */
        return;
    }
    (void)ledc_set_duty(BZ_MODE, BZ_CH, BZ_DUTY_FULL * duty_pct / 100u);
    (void)ledc_update_duty(BZ_MODE, BZ_CH);
    arm_stop(ms);
}

void buzzer_tone(uint32_t hz, uint32_t ms, uint32_t duty_pct) {
    if (!s_ok) return;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    (void)esp_timer_stop(s_stop); /* ESP_ERR_INVALID_STATE when not running — fine */
    s_seq_n = 0;
    if (hz == 0 || ms == 0 || duty_pct == 0) silence();
    else start_note(hz, ms, duty_pct);
    xSemaphoreGive(s_mx);
}

void buzzer_play(const buzzer_note_t *notes, int n, uint32_t duty_pct) {
    if (!s_ok || notes == NULL || n <= 0) return;
    if (n > BUZZER_SEQ_MAX) n = BUZZER_SEQ_MAX;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    (void)esp_timer_stop(s_stop);
    for (int i = 0; i < n; i++) s_seq[i] = notes[i];
    s_seq_duty = duty_pct;
    s_seq_i = 0;
    s_seq_n = n;
    start_note(s_seq[0].hz, s_seq[0].ms ? s_seq[0].ms : 1, duty_pct);
    xSemaphoreGive(s_mx);
}

bool buzzer_seq_busy(void) { return s_seq_n != 0; }

void buzzer_set_muted(bool muted) {
    s_muted = muted;
    if (muted && s_ok) silence(); /* a note already sounding stops now; its timer still ends it */
}

bool buzzer_muted(void) { return s_muted; }
