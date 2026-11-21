#ifndef BSP_BOARD_H
#define BSP_BOARD_H

/* Seeed Studio reTerminal Sticky 3.97" (ESP32-S3R8, panel controller SSD1677). Pins were measured with probe firmware.
 * Only pins used by the shared sources are listed here; the display (ssd1677_display.c) keeps its own pins in that file. */

#include <stdbool.h>

#define BOARD_ID "sticky"
#define BOARD_FB_W 400                      /* logical screen: the 800x480 panel drawn at 2x */
#define BOARD_FB_H 240
#define BOARD_I2C_SDA 1                     /* I2C0: fuel gauge BQ27220 (0x55), RTC PCF8563 (0x51), temp/humidity (0x44), IMU (0x6A) */
#define BOARD_I2C_SCL 0                     /* GPIO0 = SCL; reconfiguring it as a button input cuts off the fuel gauge */
#define BOARD_RTC_REG_SECONDS 0x02          /* PCF8563: registers 0x02..0x08 have the same layout as PCF85063 0x04..0x0A (seconds bit 7 = VL/OS, month bit 7 century ignored) */
#define BOARD_BTN_BOOT_GPIO 6               /* DOWN (side, lower) */
#define BOARD_BTN_KEY_GPIO 5                /* UP (side, upper) */
#define BOARD_POWER_BUTTON 1
#define BOARD_DISPLAY_SLOW 1                /* slow display (e-paper) */
#define BOARD_HAS_TOUCH 1                   /* touch panel (GT911) */
/* GT911 touch (touch_gt911.c): own I2C1 bus; INT must be low during reset to select address 0x5D. Raw coordinates are portrait
 * 480x800; logical = ((799 - ry)/2, (479 - rx)/2), i.e. axes swapped and both inverted. First response about 280 ms after power-on. */
#define BOARD_TOUCH_I2C_PORT 1
#define BOARD_TOUCH_SDA_GPIO 3
#define BOARD_TOUCH_SCL_GPIO 2
#define BOARD_TOUCH_INT_GPIO 21               /* RTC GPIO (could wake from deep sleep; not used for that) */
#define BOARD_TOUCH_RST_GPIO 41
#define BOARD_TOUCH_EN_GPIO 42                /* power enable (high = on); held low in deep sleep (board_sleep_hold) */
#define BOARD_TOUCH_I2C_ADDR 0x5D
#define BOARD_TOUCH_RAW_W 480
#define BOARD_TOUCH_RAW_H 800
#define BOARD_TOUCH_SWAP_XY 1
#define BOARD_TOUCH_INVERT_X 1
#define BOARD_TOUCH_INVERT_Y 1
#define BOARD_TOUCH_POWER_MS 300              /* wait between power-on and reset (first response measured at 277 ms) */
#define BOARD_TOUCH_POLL_MS 20                /* read interval; the chip updates every 10 ms, a tap lasts 60 ms or more */
#define BOARD_TOUCH_STALE_MS 150              /* while pressed, no ready frame for this long = released (the release frame was missed) */
#define BOARD_CHG_STAT_GPIO 40              /* charger BQ25616 STAT (schematic: CHARGE_STATE), low while charging, open drain */
#define BOARD_POWER_BTN_GPIO 4              /* right side power button */
#define BOARD_WAKE_GPIO_MASK ((1ULL << 4) | (1ULL << 5) | (1ULL << 6)) /* all RTC GPIOs, 0 when pressed */
#define BOARD_HOLD_A_GPIO 45                /* power latch D (PWR_HOLD): high on the first line of boot, kept through deep sleep (digital pin hold) */
#define BOARD_HOLD_B_GPIO 46                /* power latch CP (PWR_LOCK): a rising edge latches D (74AHC1G79) */
#define BOARD_PERIPH_PWR_GPIO 47            /* peripheral power: must be on for the display BUSY pin to respond */
#define BOARD_SD_PWR_GPIO 10                /* SD power: if off, the display on the same bus stops responding */
#define BOARD_CHG_EN_N_GPIO 39              /* charge enable (low = on, BQ25616 /CE) */
#define BOARD_BUZZER_GPIO 48                /* passive buzzer, driven with an LEDC square wave; low when idle */
#define BOARD_CARD_SDSPI 1                  /* the SD card shares the display's SPI2 bus (CS 8), sdspi mode */
#define BOARD_CARD_CS_GPIO 8
#define BOARD_CARD_SPI_KHZ 10000          /* same 10 MHz as the display; 20 MHz gave timeouts and CRC errors during card writes */
#define BOARD_SPI_HOST 2                    /* SPI2_HOST: the display (ssd1677_display.c) creates the bus and the card attaches to it */

/* First line of boot: power hold (45 and 46 high), peripheral and SD power, charging on, buzzer low. If missed, the device
 * turns off when running on battery alone. */
void board_early_init(void);
/* Cut power (45 and 46 low); on battery alone the device turns off here. If USB power is present it returns (the caller
 * continues into deep sleep). */
void board_power_cut(void);
/* Just before deep sleep: latch power hold (45, 46), peripheral and SD power (47, 10; left on, because a floating line causes
 * latch-up) and charge enable (39) at their current levels. */
void board_sleep_hold(void);

#endif /* BSP_BOARD_H */
