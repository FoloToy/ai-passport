// app_render.h - CARDHOME-V1.2 + WIFISET-V1 renderer (SPEC v1.2 v0.5 /
// WIFISET-V1 v0.5.3): palette, geometry, layout and scene API. Every number
// mirrors the SPEC so the host tests reference the same constants the
// renderer draws with.
#ifndef APP_RENDER_H
#define APP_RENDER_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/* ---- palette BONE-GRAPHITE (SPEC v0.5 §5; logical RGB565) ------------- */
#define V1_COL_BG     0x0000u   /* #000000 screen background                 */
#define V1_COL_INK    0xF77Cu   /* #F2EDE1 bone white: text on black, icons  */
#define V1_COL_FACE   0xEF19u   /* #E8E1CF Face card fill                    */
#define V1_COL_POKE   0x5AEAu   /* #5E5E57 PokeMCP card / page panel         */
#define V1_COL_ACCENT 0xE1E6u   /* #E03C31 rail pill (current), Face dot     */
#define V1_COL_SAGE   0x8C50u   /* #8E8B80 rail dot, footer hints, WiFi card */
#define V1_COL_TILE   0x18C3u   /* #1A1A18 icon tile; text on the Face card  */

/* ---- geometry: CARDHOME-V1.2 HOME_GRID (SPEC v1.2 §7.4, DESIGN §1) ----- */
#define V12_GRID_X         52
#define V12_GRID_Y         48
#define V12_CELL           64   /* cell width and height                      */
#define V12_CELL_GAP       8    /* horizontal and vertical gutter             */
#define V12_CELL_STEP      (V12_CELL + V12_CELL_GAP)   /* 72                 */
#define V12_CELL_R         8
#define V12_CELL_COUNT     4    /* 2x2; cell 3 = the blank (unselectable) one */
#define V12_PANEL_X        28
#define V12_PANEL_Y        196
#define V12_PANEL_W        184
#define V12_PANEL_H        96
#define V12_PANEL_R        8
#define V12_PILL_X         84   /* `OK 開始` pill [84,156)x[254,278)          */
#define V12_PILL_Y         254
#define V12_PILL_W         72
#define V12_PILL_H         24
#define V12_PILL_R         8
#define V12_RAIL_X         184  /* rail pill [184,232)x[12,32)                */
#define V12_RAIL_Y         12
#define V12_RAIL_W         48
#define V12_RAIL_H         20
#define V12_RAIL_R         10
#define V12_RAIL_DOT       6    /* dot Ø6, centres x = 195 / 208 / 221        */
#define V12_RAIL_DOT_X0    192
#define V12_RAIL_DOT_STEP  13
#define V12_RAIL_DOT_Y     19
#define V12_BATT_X         16   /* battery outline [16,42)x[15,27)            */
#define V12_BATT_Y         15
#define V12_BATT_W         26
#define V12_BATT_H         12
#define V12_BATT_NUB_X     42
#define V12_BATT_NUB_W     3
#define V12_BATT_NUB_H     6
#define V12_BATT_PCT_X     46   /* percentage text starts at x=46, y=14..33   */
#define V12_BATT_PCT_Y     14
#define V12_HINT_Y         296  /* bottom hint line y 296..312                */
#define V12_HINT_LEFT_X    8
#define V12_HINT_RIGHT_X   232
#define V12_CELL_LABEL_DY  36   /* short label top inside a cell              */
#define V12_ICON_DY        18   /* icon centre y offset inside a cell         */

/* available[3] bit mask (SPEC v1.2 §7.1 / §11 R2) */
#define V12_AVAIL_FACE     0x01u
#define V12_AVAIL_POKEMCP  0x02u
#define V12_AVAIL_WIFI     0x04u
#define V12_AVAIL_ALL      0x07u

/* CARDHOME-V1.2 tokens (DESIGN §2; logical RGB565) */
#define V12_COL_NEW_GREY   0x840Fu  /* #85817E preparing panel / border       */
#define V12_COL_NEW_BLANK  0x0841u  /* #0B0908 blank cell fill                */

/* ---- WIFISET-V1 card pages (unchanged constants) ----------------------- */
#define V1_FOOTER_Y        291
#define V1_CARD_FACE       0
#define V1_CARD_POKEMCP    1
#define V1_CARD_WIFI       2
#define V1_CARD_N          3

typedef struct { int16_t x, y, w, h; } home_rect_t;

typedef struct {
    home_rect_t cell[V12_CELL_COUNT]; /* 2x2 grid; cell[3] is the blank cell */
    home_rect_t panel;     /* preview panel [28,212)x[196,292)               */
    home_rect_t pill;      /* `OK 開始` pill [84,156)x[254,278)              */
    home_rect_t rail;      /* rail pill [184,232)x[12,32)                    */
    home_rect_t dot[3];    /* rail dots, index = card                         */
    home_rect_t batt;      /* battery outline [16,42)x[15,27)                */
} home_grid_layout_t;

/* SPEC v1.2 §7.4 geometry table (host tests use the same numbers). */
void home_grid_layout(home_grid_layout_t *out);

void render_init(void);
/* CARDHOME-V1.2 HOME_GRID frame (SPEC v1.2 §7.1): status bar + 2x2 icon
 * grid + preview panel + bottom hints.  `sel` = 0 Face / 1 PokeMCP /
 * 2 WiFi Setting; `avail_mask` = V12_AVAIL_* bits. */
void render_home_grid(uint8_t sel, uint8_t avail_mask, uint8_t battery_pct);
/* Selection repaint (SPEC v1.2 §7.1 "選格只重繪面板與焦點邊框"): repaints
 * the preview panel, the two cells whose border changed, the rail dots and
 * (when it follows the selection) the right hint / battery.  Pixel-identical
 * to render_home_grid() of the new state (host test asserts 0 px diff). */
void render_home_grid_partial(uint8_t sel, uint8_t avail_mask,
                              uint8_t battery_pct);
void render_face_card(void);      /* Face page (RAK-4 bytes unchanged)   */
void render_pokemcp_card(void);   /* PokeMCP page (RAK-4 bytes unchanged)*/
void render_colorpage(void);      /* 5-band RGB565 self-test page        */

/* ---- WIFISET-V1 scenes (DESIGN §2 / §3.2-3.6) -------------------------- */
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
