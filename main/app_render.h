// app_render.h - CARDHOME-V0.7 renderer (SPEC CARDHOME-V0.7 rev3; MIDNIGHT):
// palette, geometry, layout and scene API. Every number mirrors the SPEC /
// DESIGN so the host tests reference the same constants the renderer draws
// with.  WIFISET-V1 card scenes (v0.5.3) are unchanged.
#ifndef APP_RENDER_H
#define APP_RENDER_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/* ---- palette MIDNIGHT (DESIGN v0.7 §2; logical RGB565) ------------------ */
#define V1_COL_BG     0x0843u   /* #080818 screen background                 */
#define V1_COL_INK    0xF77Cu   /* #F7EFE7 warm white: text on dark, icons   */
#define V1_COL_FACE   0xEF9Du   /* #EFF3EF Face card fill                    */
#define V1_COL_CLOCK  0xDD28u   /* #DEA642 Clock card fill                   */
#define V1_COL_POKE   0x1927u   /* #182439 PokeMCP card / page panel         */
#define V1_COL_ACCENT 0xEA68u   /* #EF4D42 rail pill, focus ring, status dot */
#define V1_COL_SAGE   0xA536u   /* #A5A6B5 footer hints, WiFi card fill      */
#define V1_COL_TILE   0x10A3u   /* #101418 pill fill, glyphs on light cards  */
#define V06_COL_NEW_GREY 0x8432u /* #848694 preparing cell / panel (token)   */

/* ---- geometry: CARDHOME-V0.6 HOME_GRID (DESIGN §1) --------------------- */
#define V06_GRID_X         52
#define V06_GRID_Y         48
#define V06_CELL           64   /* cell width and height                      */
#define V06_CELL_GAP       8    /* horizontal and vertical gutter             */
#define V06_CELL_STEP      (V06_CELL + V06_CELL_GAP)   /* 72                 */
#define V06_CELL_R         8
#define V06_CELL_COUNT     4    /* 2x2: Face / Clock / PokeMCP / WiFi Setting */
#define V06_RING_OUT       5    /* focus ring bbox = cell bbox expanded by 5  */
#define V06_RING_R         13
#define V06_RING_W         3
#define V06_RING_GAP       2    /* BG gap between ring and cell face          */
#define V06_ICON_DY        20   /* glyph centre y = y0 + 20 (band y0+4..y0+36)*/
#define V06_LABEL_DY       40   /* short label top inside a cell              */
#define V06_PANEL_X        28
#define V06_PANEL_Y        196
#define V06_PANEL_W        184
#define V06_PANEL_H        96
#define V06_PANEL_R        8
#define V06_PILL_X         84   /* `OK 開始` pill [84,156)x[254,278)          */
#define V06_PILL_Y         254
#define V06_PILL_W         72
#define V06_PILL_H         24
#define V06_PILL_R         8
#define V06_RAIL_X         184  /* rail pill [184,232)x[12,32)                */
#define V06_RAIL_Y         12
#define V06_RAIL_W         48
#define V06_RAIL_H         20
#define V06_RAIL_R         10
#define V06_RAIL_DOT       6    /* dot Ø6, centres x = 191/202/213/224        */
#define V06_RAIL_DOT_X0    188  /* left edge of dot 0 (centre 191)            */
#define V06_RAIL_DOT_STEP  11
#define V06_RAIL_DOT_Y     19   /* top edge (centre y = 22)                   */
#define V06_BATT_X         16   /* battery outline [16,42)x[15,27)            */
#define V06_BATT_Y         15
#define V06_BATT_W         26
#define V06_BATT_H         12
#define V06_BATT_NUB_X     42
#define V06_BATT_NUB_W     3
#define V06_BATT_NUB_H     6
#define V06_BATT_PCT_X     46   /* percentage text starts at x=46, y=14..33   */
#define V06_BATT_PCT_Y     14
#define V06_HINT_Y         296  /* bottom hint line y 296..312                */
#define V06_HINT_LEFT_X    8
#define V06_HINT_RIGHT_X   232

/* available[4] bit mask (SPEC v0.6 §7.1 / §11 R2) */
#define V06_AVAIL_FACE     0x01u
#define V06_AVAIL_CLOCK    0x02u
#define V06_AVAIL_POKEMCP  0x04u
#define V06_AVAIL_WIFI     0x08u
#define V06_AVAIL_ALL      0x0Fu

/* card indices (grid order: Face 0, Clock 1, PokeMCP 2, WiFi Setting 3) */
#define V1_CARD_FACE       0
#define V1_CARD_CLOCK      1
#define V1_CARD_POKEMCP    2
#define V1_CARD_WIFI       3
#define V1_CARD_N          4

/* ---- card page footer (unchanged) --------------------------------------- */
#define V1_FOOTER_Y        291

typedef struct { int16_t x, y, w, h; } home_rect_t;

typedef struct {
    home_rect_t cell[V06_CELL_COUNT]; /* 2x2 grid, 64x64, gap 8, no blank cell */
    home_rect_t panel;     /* preview panel [28,212)x[196,292)               */
    home_rect_t pill;      /* `OK 開始` pill [84,156)x[254,278)              */
    home_rect_t rail;      /* rail pill [184,232)x[12,32)                    */
    home_rect_t dot[V06_CELL_COUNT]; /* rail dots, index = card             */
    home_rect_t batt;      /* battery outline [16,42)x[15,27)                */
} home_grid_layout_t;

/* SPEC v0.6 §7.4 geometry table (host tests use the same numbers). */
void home_grid_layout(home_grid_layout_t *out);

void render_init(void);
/* CARDHOME-V0.6 HOME_GRID frame (SPEC v0.6 §7.1): status bar + 2x2 filled
 * icon grid + preview panel + bottom hints.  `sel` = 0 Face / 1 Clock /
 * 2 PokeMCP / 3 WiFi Setting; `avail_mask` = V06_AVAIL_* bits. */
void render_home_grid(uint8_t sel, uint8_t avail_mask, uint8_t battery_pct);
/* Selection repaint (SPEC v0.6 §7.1 "選格只重繪面板、舊 sel 格、新 sel 格之
 * ring 範圍"): recomposes the preview panel, the cells whose selection
 * changed (ring bbox 74x74) and the rail pill through 8-row x-clipped
 * strips.  Pixel-identical to render_home_grid() of the new state (host test
 * asserts 0 px diff). */
void render_home_grid_partial(uint8_t sel, uint8_t avail_mask,
                              uint8_t battery_pct);
void render_face_card(void);      /* Face page (pure expression, AC-15)  */
void render_pokemcp_card(void);   /* PokeMCP page (unchanged)            */
void render_colorpage(void);      /* 5-band RGB565 self-test page        */

/* ---- CARD_CLOCK page (SPEC v0.6 AC-16; DESIGN §1.3) -------------------- */
/* Big clock band y in [110,166) (5 glyph cells h1 30, h2 30, colon 14,
 * m1 30, m2 30, gap 4), x in [45,195); battery row (text RT x=118,
 * icon x 124..152) and the crop mask [72,161) x [12,34). */
#define V06_CLK_CLOCK_X     45
#define V06_CLK_CLOCK_Y     110
#define V06_CLK_CLOCK_W     150
#define V06_CLK_CLOCK_H     56
#define V06_CLK_CELL_X_H1   45
#define V06_CLK_CELL_X_H2   79
#define V06_CLK_CELL_X_COLON 113
#define V06_CLK_CELL_X_M1   131
#define V06_CLK_CELL_X_M2   165
#define V06_CLK_BATT_MASK_X 72   /* crop golden bar: [72,161) x [12,34)     */
#define V06_CLK_BATT_MASK_Y 12
#define V06_CLK_BATT_MASK_W 89
#define V06_CLK_BATT_MASK_H 22

/* Display mapping (AC-16(b)): <0 -> none (-1), 0..100 -> value (0 is legal),
 * >100 -> 100. The caller passes the raw bsp_battery_soc() value. */
static inline int face_batt_disp(int soc)
{
    if (soc < 0) {
        return -1;
    }
    if (soc > 100) {
        return 100;
    }
    return soc;
}

/* Full CARD_CLOCK frame: bg, battery row, status dot (218,14), footer
 * `長按 OK 返回` centred x=120 y=291 and the clock band.  valid=0 -> "--:--";
 * batt_pct < 0 -> "--%" + empty box. */
void render_clock_card(int hh, int mm, bool valid, int batt_pct);
/* Minute flip / sync (AC-16(e) AC-4): redraw ONLY the clock band, 7 strips
 * of 150x8 clipped to x in [45,195) y in [110,166). */
void render_clock_band(int hh, int mm, bool valid);
/* Battery row only: 3 x-clipped strips inside [72,161) x [12,34). */
void render_clock_batt(int batt_pct);

/* ---- WIFISET-V1 scenes (DESIGN §2 / §3.2-3.6, unchanged) ---------------- */
typedef enum {
    WIFI_SCENE_NONE = -1,     /* no repaint                                     */
    WIFI_SCENE_QR = 0,        /* ws_qr: WF_AP                                   */
    WIFI_SCENE_WAIT,          /* ws_wait: WF_WAIT                               */
    WIFI_SCENE_JOIN,          /* ws_join: WF_JOIN                               */
    WIFI_SCENE_OK,            /* ws_ok: WF_OK (no OK hint)                      */
    WIFI_SCENE_DONE,          /* ws_ok + `OK 重新設定`: WF_DONE                 */
    WIFI_SCENE_FAIL_PASS,     /* ws_fail_pass                                   */
    WIFI_SCENE_FAIL_NOTFOUND, /* ws_fail_notfound (+ `請用 2.4 GHz`)            */
    WIFI_SCENE_FAIL_OTHER,    /* ws_fail_other                                  */
    WIFI_SCENE_TIMEOUT        /* ws_timeout                                     */
} wifi_scene_t;

typedef struct {
    wifi_scene_t scene;
    const char *ap_ssid;   /* ws_qr / ws_wait: AIPassport-XXXX (<=16 chars)   */
    const char *ap_pass;   /* ws_qr / ws_wait: 8 chars                        */
    const char *ssid;      /* ws_join / ws_ok: home SSID (fitted, <=32 chars) */
    const char *ip;        /* ws_ok: "a.b.c.d" or "--" when unknown           */
} wifi_view_t;

/* Paint one WiFi Setting scene (full frame = text part + QR for ws_qr /
 * ws_wait).  Split entry points: render_wifi_text() paints bg + every text
 * line (no QR), render_wifi_qr() paints ONLY the QR symbol box (white
 * 185x185 patch [28,213)x[40,225) + 29x29 modules at s=5 from (48,60), 24
 * band-compose draws) - the device times exactly that call for the
 * `wf: qr draw ms=` measurement. */
void render_wifi(const wifi_view_t *v);
void render_wifi_text(const wifi_view_t *v);
void render_wifi_qr(const char *ap_ssid, const char *ap_pass);

/* Fit `in` into at most `max_px` (font_ui_text_width): copy as is when it
 * fits, otherwise truncate on a UTF-8 boundary and append U+2026. */
size_t wifi_fit_text(const char *in, char *out, size_t cap, int16_t max_px);

/* ---- host-test hooks --------------------------------------------------- */
struct render_port;
void render_attach_port(const struct render_port *port);
uint32_t render_draw_error_count(void);
int16_t render_isqrt32(uint32_t v);
int16_t render_text_width(const char *s);

#endif
