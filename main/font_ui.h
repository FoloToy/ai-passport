// font_ui.h - generated bitmap font API for the CARDHOME-V1 renderer.
//
// Subset font: tools/charset_ui.txt (fixed UI strings) + ASCII. Any
// codepoint outside the subset renders as a tofu box.
//
// Text is composed into a caller-owned band buffer (font_ui_compose) and
// flushed through the render port by app_render.c, one draw per band with
// ink, so the whole renderer keeps a single draw path.
#ifndef FONT_UI_H
#define FONT_UI_H

#include <stdint.h>

#define FONT_UI_LINE_H 18   /* cell height; glyphs hang from baseline 14 */

/* pen advance sum (px) of a NUL-terminated UTF-8 string */
int16_t font_ui_text_width(const char *utf8);

/* Compose the glyph pixels of `utf8` (pen origin x, y = top of the cell)
 * that fall inside the screen rectangle [bx, bx+bw) x [by, by+rows) into
 * dst (row-major, bw*rows pixels). Returns the number of pixels written;
 * the caller skips bands that got none. */
int16_t font_ui_compose(int16_t x, int16_t y, const char *utf8, uint16_t col,
                        uint16_t *dst, int16_t bx, int16_t by, int16_t bw,
                        int16_t rows);

#endif
