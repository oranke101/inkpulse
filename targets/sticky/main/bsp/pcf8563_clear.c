/* PCF8563 clear at boot (D47); declarations and register map in pcf8563_clear.h. Values checked against the NXP PCF8563
 * product data sheet Rev. 11.1 (2026-01-19): AE = 1 disables each alarm field (Tables 18–21); TE (bit 7) = 0 disables the
 * timer and TD must be 1/60 Hz (11) when it is not in use (Table 23); writing 0 clears AF and TF, writing 1 leaves them
 * unchanged, and Control_status_2 bits 7–5 must always be written 0 (Table 6); the register address auto-increments. */
#include "pcf8563_clear.h"

#include <stdio.h>
#include <string.h>

static const pcf8563_write_t k_writes[] = {
    {PCF8563_REG_MINUTE_ALARM, 4, {0x80, 0x80, 0x80, 0x80}}, /* 0x09–0x0C: every alarm field disabled; stops before 0x0D */
    {PCF8563_REG_TIMER_CONTROL, 1, {0x03}},                  /* TE = 0, TD = 1/60 Hz */
    {PCF8563_REG_CONTROL2, 1, {0x00}},                       /* AF TF cleared, AIE TIE off, TI_TP = 0 */
};

int pcf8563_clear_writes(const pcf8563_write_t **out) {
    *out = k_writes;
    return (int)(sizeof k_writes / sizeof k_writes[0]);
}

void pcf8563_control2_str(uint8_t control2, char *buf, size_t n) {
    static const char *const names[5] = {"TIE", "AIE", "TF", "AF", "TI_TP"};
    if (buf == NULL || n == 0) return;
    char tmp[32] = "";
    for (int bit = 4; bit >= 0; bit--)
        if (control2 & (1u << bit)) {
            if (tmp[0]) strcat(tmp, " ");
            strcat(tmp, names[bit]);
        }
    snprintf(buf, n, "%s", tmp[0] ? tmp : "none");
}

bool pcf8563_int_asserted(uint8_t control2) {
    return ((control2 & 0x08) && (control2 & 0x02)) || ((control2 & 0x04) && (control2 & 0x01));
}
