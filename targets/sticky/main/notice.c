/* SSD2677 notice text and layout (D48); see notice.h. The font has capitals, digits and - : ! . @ / only. */
#include "notice.h"

#include <string.h>

#include "fb.h"

static const notice_line_t k_lines[] = {
    {10, 3, "INKPULSE"},
    {44, 2, "INKPULSE NEEDS THE SSD1677"},
    {64, 2, "DISPLAY CONTROLLER. THIS UNIT"},
    {84, 2, "HAS THE NEWER SSD2677. IT IS"},
    {104, 2, "NOT SUPPORTED YET."},
    {134, 2, "GO BACK: OFFICIAL FIRMWARE AT"},
    {154, 2, "GITHUB.COM/SEEED-PROJECTS/"},
    {174, 2, "OSHW-RETERMINAL-STICKY"},
    {200, 1, "OR USE STICKY PLAYGROUND IN A BROWSER."},
    {220, 1, "HOLD THE POWER BUTTON FOR 2 S TO TURN OFF."},
};

const notice_line_t *notice_lines(int *n) {
    *n = (int)(sizeof k_lines / sizeof k_lines[0]);
    return k_lines;
}

void notice_draw(uint8_t *fb) {
    memset(fb, 0, FB_SIZE);
    for (unsigned i = 0; i < sizeof k_lines / sizeof k_lines[0]; i++) {
        const notice_line_t *l = &k_lines[i];
        fb_draw_text(fb, (FB_W - fb_text_width(l->text, l->scale)) / 2, l->y, l->text, l->scale, 1);
    }
}
