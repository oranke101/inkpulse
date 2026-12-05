/* PCF8563 clear at boot (D47): I2C side of pcf8563_clear.c. */
#include "rtc_pcf8563.h"

#include <stdint.h>

#include "esp_log.h"
#include "i2c0.h"
#include "pcf8563_clear.h"

static const char *TAG = "rtc";

#define RTC_I2C_HZ 400000
#define RTC_TIMEOUT_MS 10

bool rtc_pcf8563_clear(void) {
    i2c_master_bus_handle_t bus;
    if (board_i2c0(&bus) != ESP_OK) return false; /* logged by board_i2c0 */
    i2c_master_dev_handle_t dev;
    i2c_device_config_t dc = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = PCF8563_I2C_ADDR,
                              .scl_speed_hz = RTC_I2C_HZ};
    esp_err_t e = i2c_master_bus_add_device(bus, &dc, &dev);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "I2C device failed %s - RTC not cleared", esp_err_to_name(e));
        return false;
    }
    const uint8_t reg = PCF8563_REG_CONTROL2;
    uint8_t before = 0;
    esp_err_t er = i2c_master_transmit_receive(dev, &reg, 1, &before, 1, RTC_TIMEOUT_MS);

    /* Try every write even if one fails: each one alone already helps (sources off, or flags cleared). */
    const pcf8563_write_t *w;
    const int n = pcf8563_clear_writes(&w);
    esp_err_t ew = ESP_OK;
    for (int i = 0; i < n; i++) {
        uint8_t b[1 + sizeof w[i].data];
        b[0] = w[i].reg;
        for (int k = 0; k < w[i].len; k++) b[1 + k] = w[i].data[k];
        esp_err_t ei = i2c_master_transmit(dev, b, 1u + w[i].len, RTC_TIMEOUT_MS);
        if (ei != ESP_OK) {
            ESP_LOGE(TAG, "write 0x%02X failed %s", w[i].reg, esp_err_to_name(ei));
            if (ew == ESP_OK) ew = ei;
        }
    }
    (void)i2c_master_bus_rm_device(dev);

    if (er == ESP_OK) {
        char s[32];
        pcf8563_control2_str(before, s, sizeof s);
        ESP_LOGI(TAG, "Control_2 was 0x%02X (%s%s), %s", before & 0x1F, s,
                 pcf8563_int_asserted(before) ? ", INT asserted" : "", ew == ESP_OK ? "alarm and timer cleared" : "clear FAILED");
    } else {
        ESP_LOGE(TAG, "Control_2 read failed %s, %s", esp_err_to_name(er), ew == ESP_OK ? "alarm and timer cleared" : "clear FAILED");
    }
    return ew == ESP_OK;
}
