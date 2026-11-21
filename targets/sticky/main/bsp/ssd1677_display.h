#ifndef BSP_SSD1677_DISPLAY_H
#define BSP_SSD1677_DISPLAY_H

/* SSD1677-backend-specific API — the shared interface is esp32s3_display.h. Included only by Sticky board sources. */

/* Name of the detected display chip ("SSD1677" or "SSD2677"; "?" before detection). For logs and info screens. */
const char *esp32s3_display_chip_name(void);

/* Screen clean: make the next present a factory full refresh (0xF7, ~1.7 s) that clears accumulated DU ghosting. The request
 * only sets a flag; the next present queues the FULL together with its image under the same lock, so it goes out in one
 * refresh. Presents arriving meanwhile are drawn afterwards as one latest image (normal policy). */
void esp32s3_display_request_clean(void);

/* Refresh-policy game mode — no "big change" PART, no idle wash, no 200-accept FULL; the app calls
 * esp32s3_display_request_clean + present at play breaks (backstop FULL EPD_GAME_SAFETY_MS after the last clean). A cancelled
 * scan batch requests a FULL in game mode. Turning game mode off restores the normal rules at once: the next idle moment
 * washes the rows dirtied during play, and a present soon after may get the 200-accept FULL — request a clean before
 * switching off. */
#include <stdbool.h>
void esp32s3_display_set_game_mode(bool on);

/* Scan-mode pulse shape — frames per pulse at 50 Hz (1..6) and pulses per changed pixel (1..EPD_SCAN_BUDGET_MAX); 0 = the
 * mode's default (B: 2 × 4). Applied between batches. false = out of range. */
#include <stdint.h>
bool esp32s3_display_set_scan_shape(uint8_t frames, uint8_t budget);


#endif /* BSP_SSD1677_DISPLAY_H */
