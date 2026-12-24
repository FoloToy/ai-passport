// app_render.h - CARDHOME-V1 renderer (SPEC v0.5): palette, geometry,
// layout and scene API. Every number mirrors SPEC §5 / §7.3 so the host
// tests reference the same constants the renderer draws with.
#ifndef APP_RENDER_H
#define APP_RENDER_H

#include <stdint.h>
#include <stdbool.h>

/* ---- palette BONE-GRAPHITE (SPEC v0.5 §5; logical RGB565) ------------- */
#define V1_COL_BG     0x0000u   /* #000000 screen background                 */
#define V1_COL_INK    0xF77Cu   /* #F2EDE1 bone white: text on black, icons  */
#define V1_COL_FACE   0xEF19u   /* #E8E1CF Face card fill                    */
#define V1_COL_POKE   0x5AEAu   /* #5E5E57 PokeMCP card / page panel         */
#define V1_COL_ACCENT 0xE1E6u   /* #E03C31 rail pill (current), Face dot     */
#define V1_COL_SAGE   0x8C50u   /* #8E8B80 rail dot, footer hints            */
#define V1_COL_TILE   0x18C3u   /* #1A1A18 icon tile; text on the Face card  */

/* ---- geometry C (SPEC v0.5 §7.3) --------------------------------------- */
#define V1_CARD_X          28
#define V1_CARD_W          184
#define V1_CARD_R          12
#define V1_STACK_Y         64
#define V1_STACK_H         208
#define V1_CARD_GAP        0
#define V1_H_EXP           168
#define V1_H_COL           40
#define V1_TILE            40
#define V1_TILE_DX         12
#define V1_TILE_DY         0
#define V1_TEXT_RIGHT_PAD  14
#define V1_TITLE_DY        12
#define V1_SUB_DY          72
#define V1_HINT_DY         106
#define V1_RAIL_X          222
#define V1_RAIL_W          8
#define V1_PILL_H          44
#define V1_DOT             8
#define V1_FOOTER_Y        291
#define V1_STATUS_Y        14
#define V1_ANIM_T_MS       180

#define V1_CARD_FACE       0
#define V1_CARD_POKEMCP    1

typedef struct { int16_t x, y, w, h; } home_rect_t;

typedef struct {
    home_rect_t card[2];   /* [V1_CARD_FACE], [V1_CARD_POKEMCP]              */
    home_rect_t pill;      /* rail pill on the current (target) card centre  */
    home_rect_t dot;       /* rail dot on the other card centre              */
    int8_t    target;    /* card the pill points at (0 Face, 1 PokeMCP)    */
} home_layout_t;

/* SPEC AC-08(a): d = round_half_up(128 * e / 180), clamped to 0..180 */
int16_t home_anim_d(int e_ms);

/* SPEC §7.3 home_layout(from, to, e): card heights + rail at elapsed e.
 * from == to (or e >= V1_ANIM_T_MS) is the settled `to` frame. */
void home_layout(int from, int to, int e_ms, home_layout_t *out);

void render_init(void);
/* Full-frame Home paint at elapsed `e_ms` of the from->to transition;
 * render_home(sel, sel, V1_ANIM_T_MS, pct) is the static Home_<sel> frame. */
void render_home(int from, int to, int e_ms, uint8_t battery_pct);
void render_face_card(void);      /* AC-11 idle first frame              */
void render_pokemcp_card(void);   /* AC-12 placeholder page              */
void render_colorpage(void);      /* 5-band RGB565 self-test page        */

/* ---- host-test hooks --------------------------------------------------- */
struct render_port;
void render_attach_port(const struct render_port *port);
uint32_t render_draw_error_count(void);
int16_t render_isqrt32(uint32_t v);

#endif
