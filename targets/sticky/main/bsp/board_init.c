/* reTerminal Sticky board initialization: declarations in board.h. board_early_init must be the first call in app_main. Pin
 * values are from measurements with probe firmware. */
#include "board.h"

#include "driver/gpio.h"
#include "esp_rom_sys.h"

static void out_level(int pin, int lvl) {
    gpio_set_direction((gpio_num_t)pin, GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)pin, lvl);
}

void board_early_init(void) {
    /* After a wake from deep sleep the pin holds are still set: write the same level first, so power is not interrupted when
     * the hold is released */
    static const int keep_high[] = {BOARD_HOLD_A_GPIO, BOARD_HOLD_B_GPIO, BOARD_PERIPH_PWR_GPIO, BOARD_SD_PWR_GPIO};
    for (unsigned i = 0; i < sizeof keep_high / sizeof keep_high[0]; i++) {
        gpio_set_level((gpio_num_t)keep_high[i], 1);
        out_level(keep_high[i], 1);
        (void)gpio_hold_dis((gpio_num_t)keep_high[i]);
    }
    /* The power latch (schematic U3, 74AHC1G79: D = 45 PWR_HOLD, CP = 46 PWR_LOCK) captures D only on a rising edge of CP. If 46
     * is already held high after a wake (turned off while on USB power, latch Q = L, deep sleep), the writes above create no
     * edge, so pulse low then high to latch Q = H again; otherwise the device turns off when USB is unplugged after the wake.
     * CP low with D = H keeps Q, so power stays on during the pulse. */
    gpio_set_level((gpio_num_t)BOARD_HOLD_B_GPIO, 0);
    esp_rom_delay_us(10);
    gpio_set_level((gpio_num_t)BOARD_HOLD_B_GPIO, 1);
    gpio_set_level((gpio_num_t)BOARD_CHG_EN_N_GPIO, 0);
    out_level(BOARD_CHG_EN_N_GPIO, 0); /* charging on */
    (void)gpio_hold_dis((gpio_num_t)BOARD_CHG_EN_N_GPIO);
    out_level(BOARD_BUZZER_GPIO, 0);
    (void)gpio_hold_dis((gpio_num_t)BOARD_BUZZER_GPIO); /* held low in deep sleep (board_sleep_hold): release it, or the buzzer stays silent after a wake */
    out_level(BOARD_CARD_CS_GPIO, 1); /* release the card CS so the card does not treat display transfers on the same bus as commands */
    gpio_deep_sleep_hold_dis();
    /* Keep the power-hold pins held: a core reset from the brownout ISR restores digital GPIO outputs but not holds (RTC
     * domain). board_power_cut releases them first. */
    (void)gpio_hold_en((gpio_num_t)BOARD_HOLD_A_GPIO);
    (void)gpio_hold_en((gpio_num_t)BOARD_HOLD_B_GPIO);
}

void board_power_cut(void) {
    /* The latch captures D (45) on a rising edge of CP (46). Lowering both together is a falling edge and leaves Q = H, so the
     * device did not turn off. Set D = L first, then pulse CP low to high: Q = L and the 3.3 V regulator EN goes low. While the
     * power button is held or USB power is present, the device stays alive by other paths; the caller continues into deep sleep. */
    (void)gpio_hold_dis((gpio_num_t)BOARD_HOLD_A_GPIO);
    (void)gpio_hold_dis((gpio_num_t)BOARD_HOLD_B_GPIO);
    gpio_set_level((gpio_num_t)BOARD_HOLD_A_GPIO, 0);
    gpio_set_level((gpio_num_t)BOARD_HOLD_B_GPIO, 0);
    esp_rom_delay_us(10);
    gpio_set_level((gpio_num_t)BOARD_HOLD_B_GPIO, 1);
}

void board_sleep_hold(void) {
    /* Touch is off during sleep (it does not wake the device): hold EN, RST and INT low so the unpowered chip is not fed through the signal lines */
    static const int touch_off[] = {BOARD_TOUCH_EN_GPIO, BOARD_TOUCH_RST_GPIO, BOARD_TOUCH_INT_GPIO};
    for (unsigned i = 0; i < sizeof touch_off / sizeof touch_off[0]; i++) {
        gpio_set_intr_type((gpio_num_t)touch_off[i], GPIO_INTR_DISABLE);
        out_level(touch_off[i], 0);
        (void)gpio_hold_en((gpio_num_t)touch_off[i]);
    }
    static const int pins[] = {BOARD_HOLD_A_GPIO, BOARD_HOLD_B_GPIO, BOARD_PERIPH_PWR_GPIO, BOARD_SD_PWR_GPIO,
                               BOARD_CHG_EN_N_GPIO, BOARD_BUZZER_GPIO};
    for (unsigned i = 0; i < sizeof pins / sizeof pins[0]; i++) (void)gpio_hold_en((gpio_num_t)pins[i]);
    gpio_deep_sleep_hold_en();
}
