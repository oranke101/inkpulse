#pragma once

/* Passive buzzer on GPIO48, driven directly as an LEDC square wave (game blips need no
 * latency). Settings: 10-bit duty, XTAL clock, pin low when idle. Loudest around 4–5 kHz;
 * below ~1.5 kHz it is quiet. */

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

esp_err_t buzzer_init(void);

/* Start a tone now, replacing any tone playing. duty_pct 1..50 sets loudness (50 = loudest). Returns at once; the tone stops
 * by itself after ms. hz 0 or ms 0 stops the buzzer. */
void buzzer_tone(uint32_t hz, uint32_t ms, uint32_t duty_pct);

/* A short sequence (jingle): up to BUZZER_SEQ_MAX notes, copied, played back to back from a timer. Replaces whatever is
 * playing. A note with hz 0 is a rest. */
#define BUZZER_SEQ_MAX 8
typedef struct {
    uint16_t hz, ms;
} buzzer_note_t;
void buzzer_play(const buzzer_note_t *notes, int n, uint32_t duty_pct);

/* True while a sequence is playing (single tones started with buzzer_tone don't count). */
bool buzzer_seq_busy(void);


/* Mute: while on, every note is a rest of the same length (sequences keep their timing). Starts as BUZZER_MUTE (build flag,
 * default off); the start screen's SOUND box switches it. Not stored: power-off brings back the build's setting. */
void buzzer_set_muted(bool muted);
bool buzzer_muted(void);
