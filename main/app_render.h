// app_render.h - CARDHOME-V1.1 + WIFISET-V1 renderer (SPEC v1.1 / WIFISET-V1
// v0.5.3): palette, geometry, layout and scene API. Every number mirrors the
// SPEC so the host tests reference the same constants the renderer draws with.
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

/* ---- geometry (WIFISET-V1 §4.1: 3-card stack 34..282) ------------------ */
#define V1_CARD_X          28
#define V1_CARD_W          184
#define V1_CARD_R          12
#define V1_STACK_Y         34   /* 3-card stack: 34..282 (248)               */
#define V1_STACK_H         248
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
/* V1.1 animation contract (SPEC v1.1 §7.3, v0.6.1): tick P = 50 ms, 3
 * intermediate frames e = 45/90/135, T = 180 ms unchanged. */
#define V1_ANIM_TICK_MS    50
#define V1_ANIM_FRAMES     3
#define V1_ANIM_E_STEP     45

#define V1_CARD_FACE       0
#define V1_CARD_POKEMCP    1
#define V1_CARD_WIFI       2
#define V1_CARD_N          3

typedef struct { int16_t x, y, w, h; } home_rect_t;

typedef struct {
    home_rect_t card[V1_CARD_N]; /* [Face], [PokeMCP], [WiFi Setting]        */
    home_rect_t pill;      /* rail pill on the current (target) card centre  */
    home_rect_t dot[2];    /* rail dots on the two other card centres        */
    int8_t    target;      /* card the pill points at (0/1/2)               */
} home_layout_t;

/* SPEC AC-08(a): d = round_half_up(128 * e / 180), clamped to 0..180 */
int16_t home_anim_d(int e_ms);

/* SPEC §4.1 home_layout(from, to, e): card heights + rail at elapsed e
 * (generalised to the 3-card stack: `from` collapses 168-d, `to` expands
 * 40+d, the third card stays 40).  from == to is the settled frame. */
void home_layout(int from, int to, int e_ms, home_layout_t *out);

void render_init(void);
/* Full-frame Home paint at elapsed `e_ms` of the from->to transition;
 * render_home(sel, sel, V1_ANIM_T_MS, pct) is the static Home_<sel> frame. */
void render_home(int from, int to, int e_ms, uint8_t battery_pct);
/* Partial redraw for the animation (band-compose blit, banded 240x8
 * draws, pixel-identical to render_home()). */
void render_home_partial(int from, int to, int e_ms, uint8_t battery_pct);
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
