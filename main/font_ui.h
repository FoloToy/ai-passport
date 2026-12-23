// font_ui.h - generated bitmap font API for the card shell renderer.
//
// Subset font: tools/charset_ui.txt (fixed UI strings) + ASCII. Any
// codepoint outside the subset renders as a tofu box; card payloads from
// the cloud degrade gracefully (they are arbitrary UTF-8).
//
// The blitter draws through app_render.c's font_ui_paint_run() bridge
// (1 px row spans through the render port), so text exercises exactly the
// geometry the regression suite guards - no second draw path.
#ifndef FONT_UI_H
#define FONT_UI_H

#include <stdbool.h>
#include <stdint.h>

/* flags for font_ui_text() */
#define FONT_UI_NO_BG 0x1u   /* skip the opaque background fill (text over
                              * the card interior anyway) */

/* draws one horizontal run of pixels; implemented by app_render.c */
void font_ui_paint_run(int16_t x, int16_t y, int16_t w, uint16_t col);

/* Draw a NUL-terminated UTF-8 string at (x, y) in colour col. */
void font_ui_text(int16_t x, int16_t y, const char *utf8, uint16_t col,
                  unsigned flags);

#endif
