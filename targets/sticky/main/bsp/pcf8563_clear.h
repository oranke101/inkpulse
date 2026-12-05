#ifndef BSP_PCF8563_CLEAR_H
#define BSP_PCF8563_CLEAR_H

/* PCF8563 RTC: the register writes that release its INT line and disarm it (D47) — plain C, tested on the PC
 * (tests/test_pcf8563.c); the I2C side is rtc_pcf8563.c. On this board INT pulls the 3.3 V regulator's enable, so an armed
 * alarm or timer turns the unit on from off, and an asserted INT keeps it on when the power latch is cut. */

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

#define PCF8563_I2C_ADDR 0x51
#define PCF8563_REG_CONTROL2 0x01      /* bits 7–5: 0 (read back undefined), 4 TI_TP, 3 AF, 2 TF, 1 AIE, 0 TIE */
#define PCF8563_REG_MINUTE_ALARM 0x09  /* 0x09–0x0C minute, hour, day, weekday alarm; bit 7 AE (1 = disabled) */
#define PCF8563_REG_WEEKDAY_ALARM 0x0C
#define PCF8563_REG_CLKOUT 0x0D        /* not written */
#define PCF8563_REG_TIMER_CONTROL 0x0E /* bit 7 TE, bits 1–0 TD (11 = 1/60 Hz); bits 6–2 read back undefined */

typedef struct {
    uint8_t reg;     /* first register; the chip auto-increments within a write */
    uint8_t len;     /* data bytes (1..4) */
    uint8_t data[4];
} pcf8563_write_t;

/* The writes in order: alarms off (AE), timer off (TE = 0), then Control_2 = 0 (AF, TF, AIE, TIE cleared) — sources
 * first, so a running timer cannot set TF again after the clear. Constants, no read-modify-write. Returns the count. */
int pcf8563_clear_writes(const pcf8563_write_t **out);

/* Control_2's defined flags as text for the log ("TF TIE", "none"). Always NUL-terminated when n > 0. */
void pcf8563_control2_str(uint8_t control2, char *buf, size_t n);

/* INT is driven while (AF and AIE) or (TF and TIE). */
bool pcf8563_int_asserted(uint8_t control2);

#endif /* BSP_PCF8563_CLEAR_H */
