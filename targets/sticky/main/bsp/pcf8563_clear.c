/* PCF8563 clear at boot (D47); declarations and register map in pcf8563_clear.h. Values checked against the NXP PCF8563
 * datasheet (rev. 11): alarm registers reset to AE = 1; Timer_control resets to TE = 0, TD = 11, the value the datasheet
 * recommends while the timer is unused; AF and TF are cleared by writing 0 (writing 1 leaves them unchanged). */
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
