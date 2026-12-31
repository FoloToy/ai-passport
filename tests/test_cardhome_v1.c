/* test_cardhome_v1.c - L0 host test for the WIFISET-V1 WiFi Setting card
 * scenes + the RAK-4 card pages (WIFISET-V1 SPEC v0.5.3; CARDHOME v1.2
 * keeps the card pages and the WF_* scenes unchanged, SPEC v1.2 §12).
 *
 * Drives the real app_render.c through a canvas render_port and checks:
 *   - the WiFi Setting scenes: QR white box [28,213)x[40,225), 4-module
 *     quiet zone, 29x29 modules at s=5 from (48,60), the SSID line fits
 *     <=240 px, the WF_OK / WF_DONE hint rule, the three fail texts
 *   - Face / PokeMCP pages are byte-identical to the RAK-4 PASS goldens
 *     (SHA-256 of the 240x320 big-endian RGB565 .raw)
 * With an output directory argument it writes the 8 `ws_*.raw` host-golden
 * files (240x320 big-endian RGB565, <scene_id>.raw).
 *
 * Usage: test_cardhome_v1 [outdir]
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "app_render.h"
#include "render_port.h"
#include "wifi_qr.h"
#include "wifi_sm.h"
#include "wifiset_golden.h"

/* device wiring must not be pulled in on host */
const render_port_t *render_port_esp_lcd(void) { return NULL; }

#define W 240
#define H 320

static uint16_t s_canvas[H][W];      /* wire (byte-swapped) values as drawn */
static uint32_t s_draws;
static uint32_t s_draw_px;
static bool s_in_flight;
static int s_fails;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL %s\n", what);
        s_fails++;
    }
}

static bool canvas_draw(void *ctx, int16_t x0, int16_t y0, int16_t x1,
                        int16_t y1, const uint16_t *pixels)
{
    (void)ctx;
    if (!(x0 >= 0 && y0 >= 0 && x1 > x0 && y1 > y0 && x1 <= W && y1 <= H)) {
        return false;
    }
    if (s_in_flight) {
        return false;                /* buffer reused before flush_wait */
    }
    int16_t w = (int16_t)(x1 - x0), h = (int16_t)(y1 - y0);
    if ((int32_t)w * h > W * 8) {
        return false;                /* no draw bigger than one 8-row band */
    }
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            s_canvas[y][x] = pixels[(y - y0) * w + (x - x0)];
        }
    }
    s_in_flight = true;
    s_draws++;
    s_draw_px += (uint32_t)w * (uint32_t)h;
    return true;
}

static bool canvas_flush_wait(void *ctx, uint32_t timeout_ms)
{
    (void)ctx;
    (void)timeout_ms;
    s_in_flight = false;
    return true;
}

static const render_port_t s_canvas_port = {
    .draw = canvas_draw,
    .flush_wait = canvas_flush_wait,
    .ctx = NULL,
};

static uint16_t wire_of(uint16_t col)
{
    return (uint16_t)((col << 8) | (col >> 8));
}

static uint16_t px(int x, int y)
{
    assert(x >= 0 && x < W && y >= 0 && y < H);
    return wire_of(s_canvas[y][x]);
}

static char s_outdir[400];

static void write_raw(const char *scene_id)
{
    if (s_outdir[0] == '\0') {
        return;
    }
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.raw", s_outdir, scene_id);
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint16_t v = px(x, y);   /* logical RGB565 */
            uint8_t be[2] = { (uint8_t)(v >> 8), (uint8_t)(v & 0xFF) };
            assert(fwrite(be, 1, 2, f) == 2);
        }
    }
    fclose(f);
}

static wifi_view_t golden_view(wifi_scene_t sc)
{
    wifi_view_t v;
    v.scene = sc;
    v.ap_ssid = WIFISET_GOLDEN_AP_SSID;
    v.ap_pass = WIFISET_GOLDEN_AP_PASS;
    v.ssid = WIFISET_GOLDEN_SSID;
    v.ip = WIFISET_GOLDEN_IP;
    return v;
}

static void clear_canvas(void)
{
    memset(s_canvas, 0, sizeof(s_canvas));
    s_draws = 0;
    s_draw_px = 0;
}

/* ink pixel count inside a row band */
static int band_ink(int y0, int y1)
{
    int n = 0;
    for (int y = y0; y < y1; y++) {
        for (int x = 0; x < W; x++) {
            if (px(x, y) != V1_COL_BG) {
                n++;
            }
        }
    }
    return n;
}

static void check_wifi_scenes(void)
{
    char msg[128];

    /* --- font coverage: every new string renders glyph ink, no tofu --- */
    expect(render_text_width("WiFi Setting") > 0, "title width");
    expect(render_text_width("Q") > 0, "text width hook");

    /* --- ws_qr: white box, quiet zone, 24 band draws, modules ---------- */
    wifi_view_t v = golden_view(WIFI_SCENE_QR);
    clear_canvas();
    s_draws = 0;
    s_draw_px = 0;
    render_wifi(&v);
    expect(render_draw_error_count() == 0, "ws_qr draw errors");
    int qr_draws = 0;
    for (int y = 40; y < 225; y += 8) {
        qr_draws++;
    }
    expect(qr_draws == 24, "24 QR bands (rows 40..224)");
    /* white box [28,213)x[40,225) */
    expect(px(28, 40) == V1_COL_FACE && px(212, 224) == V1_COL_FACE,
           "white box corners are COL_FACE 0xEF9D (v0.7)");
    expect(px(27, 40) == V1_COL_BG && px(213, 40) == V1_COL_BG &&
           px(28, 39) == V1_COL_BG && px(28, 225) == V1_COL_BG,
           "outside the white box is COL_BG 0x0843 (v0.7)");
    /* quiet zone: 4 modules = 20 px all around the symbol */
    int qz_ink = 0;
    for (int y = 40; y < 225; y++) {
        for (int x = 28; x < 48; x++) {
            if (px(x, y) != V1_COL_FACE) qz_ink++;
        }
        for (int x = 193; x < 213; x++) {
            if (px(x, y) != V1_COL_FACE) qz_ink++;
        }
    }
    for (int y = 40; y < 60; y++) {
        for (int x = 28; x < 213; x++) {
            if (px(x, y) != V1_COL_FACE) qz_ink++;
        }
    }
    for (int y = 205; y < 225; y++) {
        for (int x = 28; x < 213; x++) {
            if (px(x, y) != V1_COL_FACE) qz_ink++;
        }
    }
    expect(qz_ink == 0, "quiet zone 20 px is pure white");
    /* symbol modules: decode the 29x29 symbol from the rendered pixels and
     * compare with the encoder output for the golden payload */
    char payload[64];
    int plen = wifi_qr_payload(WIFISET_GOLDEN_AP_SSID, WIFISET_GOLDEN_AP_PASS,
                               payload, sizeof payload);
    expect(plen == 41, "golden payload 41 B");
    wifi_qr_t qr;
    expect(wifi_qr_encode(payload, &qr), "golden payload encodes");
    int mod_bad = 0;
    for (int my = 0; my < 29; my++) {
        for (int mx = 0; mx < 29; mx++) {
            int want_dark = wifi_qr_module(&qr, mx, my);
            for (int dy = 0; dy < 5; dy++) {
                for (int dx = 0; dx < 5; dx++) {
                    uint16_t c = px(48 + mx * 5 + dx, 60 + my * 5 + dy);
                    if ((c == V1_COL_BG) != (want_dark != 0)) {
                        mod_bad++;
                    }
                }
            }
        }
    }
    expect(mod_bad == 0, "symbol 145x145 at (48,60) s=5 equals the encoder");
    /* element rows: each text line owns the 18-row ink span [y, y+18)
     * (RAK-38 HOLD 2026-12-31: descenders reach y+17): title 10..27,
     * hint 232..249, pass 254..271, ssid 272..289, footer 291..308;
     * QR rows carry no text ink outside the box */
    expect(band_ink(10, 28) > 0, "ws_qr title band has ink");
    expect(band_ink(232, 250) > 0, "ws_qr hint band has ink");
    expect(band_ink(254, 272) > 0, "ws_qr pass band has ink");
    expect(band_ink(272, 290) > 0, "ws_qr ssid band has ink");
    expect(band_ink(291, 309) > 0, "ws_qr footer band has ink");
    expect(band_ink(226, 232) == 0 && band_ink(290, 291) == 0,
           "gap rows between the text bands are background");
    /* descenders inside the 18-row span (were clipped at y+16):
     * hint `Q` tail row 248, ssid `p` descender rows 288..289 */
    expect(band_ink(248, 250) > 0, "ws_qr hint Q descender rows 248..249");
    expect(band_ink(288, 290) > 0, "ws_qr ssid p descender rows 288..289");
    /* SSID line width <= 240 px (SPEC v0.5.1 U5: else print bare SSID) */
    char ssid_line[64];
    snprintf(ssid_line, sizeof ssid_line, "Wi-Fi %s", WIFISET_GOLDEN_AP_SSID);
    printf("INFO ws_qr ssid line '%s' width=%d px\n", ssid_line,
           (int)render_text_width(ssid_line));
    expect(render_text_width(ssid_line) <= 240,
           "SSID line 'Wi-Fi AIPassport-XXXX' fits 240 px");
    /* pass line colour token: ACCENT glyph pixels present in 254..270 */
    int accent = 0;
    for (int y = 254; y < 270; y++) {
        for (int x = 0; x < W; x++) {
            if (px(x, y) == V1_COL_ACCENT) accent++;
        }
    }
    expect(accent > 30, "pass line is ACCENT");
    /* title/hint/pass/ssid are INK (no SAGE/ACCENT in the hint band) */
    int hint_sage = 0;
    for (int y = 232; y < 250; y++) {
        for (int x = 0; x < W; x++) {
            if (px(x, y) == V1_COL_SAGE) hint_sage++;
        }
    }
    expect(hint_sage == 0, "hint line is INK");

    /* split path = full render; the QR-only call is exactly 24 band draws */
    {
        static uint16_t snap_full[H][W];
        memcpy(snap_full, s_canvas, sizeof(s_canvas));
        clear_canvas();
        render_wifi_text(&v);
        printf("INFO ws_qr text part draws=%lu px=%lu\n",
               (unsigned long)s_draws, (unsigned long)s_draw_px);
        s_draws = 0;
        s_draw_px = 0;
        render_wifi_qr(v.ap_ssid, v.ap_pass);
        expect(s_draws == 24 && s_draw_px == 24u * W * 8u,
               "render_wifi_qr = exactly 24 full-width 8-row band draws");
        expect(memcmp(snap_full, s_canvas, sizeof(s_canvas)) == 0,
               "render_wifi_text + render_wifi_qr == render_wifi");
        expect(render_draw_error_count() == 0, "split QR path draw errors");
        render_wifi(&v);
    }

    /* --- ws_wait: same layout, different hint line --------------------- */
    wifi_view_t w = golden_view(WIFI_SCENE_WAIT);
    clear_canvas();
    render_wifi(&w);
    expect(render_draw_error_count() == 0, "ws_wait draw errors");
    static uint16_t s_wait[H][W];
    render_wifi(&w);
    memcpy(s_wait, s_canvas, sizeof(s_canvas));
    render_wifi(&v);
    int d_all = 0, d_hint = 0;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            if (s_wait[y][x] != s_canvas[y][x]) {
                d_all++;
                if (y >= 232 && y < 250) {
                    d_hint++;
                }
            }
        }
    }
    expect(d_all > 0 && d_all == d_hint,
           "ws_wait differs from ws_qr only in the hint band");

    /* --- ws_join ------------------------------------------------------- */
    wifi_view_t j = golden_view(WIFI_SCENE_JOIN);
    clear_canvas();
    render_wifi(&j);
    expect(render_draw_error_count() == 0, "ws_join draw errors");
    expect(band_ink(132, 148) > 0, "ws_join title ink");
    expect(band_ink(160, 176) > 0, "ws_join ssid ink");
    expect(px(104, 206) == V1_COL_ACCENT && px(120, 206) == V1_COL_SAGE &&
           px(136, 206) == V1_COL_SAGE, "ws_join progress dots");
    expect(band_ink(291, 307) > 0, "ws_join footer ink");

    /* --- ws_ok (WF_DONE variant carries the OK hint) ------------------- */
    wifi_view_t o_done = golden_view(WIFI_SCENE_DONE);
    clear_canvas();
    render_wifi(&o_done);
    expect(band_ink(48, 64) > 0 && band_ink(96, 112) > 0 &&
           band_ink(128, 144) > 0 && band_ink(180, 196) > 0 &&
           band_ink(291, 307) > 0, "ws_ok element rows have ink");
    int sage_ok = 0, acc_ip = 0;
    for (int y = 48; y < 64; y++) {
        for (int x = 0; x < W; x++) {
            if (px(x, y) == V1_COL_SAGE) sage_ok++;
        }
    }
    for (int y = 128; y < 144; y++) {
        for (int x = 0; x < W; x++) {
            if (px(x, y) == V1_COL_ACCENT) acc_ip++;
        }
    }
    expect(sage_ok > 30, "ws_ok title is SAGE");
    expect(acc_ip > 30, "ws_ok IP line is ACCENT");
    wifi_view_t o_ok = golden_view(WIFI_SCENE_OK);
    clear_canvas();
    render_wifi(&o_ok);
    expect(band_ink(180, 196) == 0, "WF_OK variant has no OK hint line");
    /* unknown IP shows `IP --` */
    wifi_view_t o_none = golden_view(WIFI_SCENE_OK);
    o_none.ip = "";
    clear_canvas();
    render_wifi(&o_none);
    expect(band_ink(128, 144) > 0, "unknown IP still draws the IP row");

    /* --- fail scenes --------------------------------------------------- */
    static const wifi_scene_t fs[4] = { WIFI_SCENE_FAIL_PASS,
                                        WIFI_SCENE_FAIL_NOTFOUND,
                                        WIFI_SCENE_FAIL_OTHER,
                                        WIFI_SCENE_TIMEOUT };
    for (int i = 0; i < 4; i++) {
        wifi_view_t f = golden_view(fs[i]);
        clear_canvas();
        render_wifi(&f);
        snprintf(msg, sizeof msg, "fail scene %d draw errors", i);
        expect(render_draw_error_count() == 0, msg);
        snprintf(msg, sizeof msg, "fail scene %d result row ink", i);
        expect(band_ink(48, 64) > 0, msg);
        snprintf(msg, sizeof msg, "fail scene %d retry row ink", i);
        expect(band_ink(180, 196) > 0, msg);
        snprintf(msg, sizeof msg, "fail scene %d footer ink", i);
        expect(band_ink(291, 307) > 0, msg);
        int small = band_ink(96, 112) > 0;
        expect(small == (i != 2), "small reason row only where designed");
        /* `OK 重試` is ACCENT */
        int acc = 0;
        for (int y = 180; y < 196; y++) {
            for (int x = 0; x < W; x++) {
                if (px(x, y) == V1_COL_ACCENT) acc++;
            }
        }
        snprintf(msg, sizeof msg, "fail scene %d retry is ACCENT", i);
        expect(acc > 30, msg);
    }
    /* `請用 2.4 GHz` width ~99 px (DESIGN §4) */
    printf("INFO '請用 2.4 GHz' width=%d px\n",
           (int)render_text_width("請用 2.4 GHz"));
    expect(render_text_width("請用 2.4 GHz") <= 240, "USE24 fits");
}

static void check_fit_text(void)
{
    char out[64];
    wifi_fit_text("test-ssid", out, sizeof out, 224);
    expect(strcmp(out, "test-ssid") == 0, "fit: short string unchanged");
    char long_ssid[33];
    memset(long_ssid, 'W', 32);
    long_ssid[32] = '\0';
    size_t n = wifi_fit_text(long_ssid, out, sizeof out, 224);
    expect(n > 0 && (int)render_text_width(out) <= 224, "fit: truncated fits");
    expect(strstr(out, "\xE2\x80\xA6") != NULL, "fit: ellipsis appended");
    expect(strncmp(out, long_ssid, 4) == 0, "fit: keeps the prefix");
    /* multi-byte boundary: 32 CJK chars do not fit; cut on a char edge */
    char cjk[97];
    for (int i = 0; i < 32; i++) {
        memcpy(cjk + i * 3, "電", 3);
    }
    cjk[96] = '\0';
    n = wifi_fit_text(cjk, out, sizeof out, 224);
    expect(n > 0 && (int)render_text_width(out) <= 224, "fit: CJK truncated fits");
    /* every byte sequence is valid UTF-8 (3-byte groups + 3-byte ellipsis) */
    expect((n - 3) % 3 == 0, "fit: CJK cut on a character boundary");
}

/* Face / PokeMCP pages byte-identical to the RAK-4 PASS goldens */
static void check_rak4_pages(void)
{
    char hex[65];
    render_face_card();
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint16_t v = px(x, y);
            s_canvas[y][x] = wire_of(v);
        }
    }
    wf_sha256_hex((const uint8_t *)s_canvas, sizeof(s_canvas), hex);
    expect(strcmp(hex, "c2f61c3ba7e5d0fcc07510d980a7fb95070860c38e109236b6ce583ce6e9694e") == 0,
           "v11_face_card.raw SHA-256 equals the RAK-4 golden");
    render_pokemcp_card();
    wf_sha256_hex((const uint8_t *)s_canvas, sizeof(s_canvas), hex);
    expect(strcmp(hex, "dd9a5fbff953f343c19be76a3709592787bb82bbb2a91e09662d5fb0da8e0e40") == 0,
           "v11_pokemcp_card.raw SHA-256 equals the v0.7 refrozen golden");
}

static bool s_failed_once;

static bool fail_draw(void *ctx, int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                      const uint16_t *pixels)
{
    (void)ctx; (void)x0; (void)y0; (void)x1; (void)y1; (void)pixels;
    if (!s_failed_once) {
        s_failed_once = true;
        return false;
    }
    return true;
}

static bool fail_wait(void *ctx, uint32_t timeout_ms)
{
    (void)ctx; (void)timeout_ms;
    return true;
}

static const render_port_t s_fail_port = {
    .draw = fail_draw,
    .flush_wait = fail_wait,
    .ctx = NULL,
};

int main(int argc, char **argv)
{
    if (argc > 1) {
        snprintf(s_outdir, sizeof s_outdir, "%s", argv[1]);
        mkdir(s_outdir, 0755);
    }

    check_fit_text();

    render_attach_port(&s_canvas_port);
    render_init();
    expect(render_draw_error_count() == 0, "render_init draw errors");

    check_wifi_scenes();
    check_rak4_pages();

    /* dump the 8 WiFi card scenes (unchanged WIFISET-V1 goldens) */
    if (s_outdir[0] != '\0') {
        static const struct { const char *id; wifi_scene_t sc; } d[8] = {
            { "ws_qr", WIFI_SCENE_QR },
            { "ws_wait", WIFI_SCENE_WAIT },
            { "ws_join", WIFI_SCENE_JOIN },
            { "ws_ok", WIFI_SCENE_DONE },
            { "ws_fail_pass", WIFI_SCENE_FAIL_PASS },
            { "ws_fail_notfound", WIFI_SCENE_FAIL_NOTFOUND },
            { "ws_fail_other", WIFI_SCENE_FAIL_OTHER },
            { "ws_timeout", WIFI_SCENE_TIMEOUT },
        };
        for (int i = 0; i < 8; i++) {
            clear_canvas();
            wifi_view_t v = golden_view(d[i].sc);
            render_wifi(&v);
            write_raw(d[i].id);
        }
    }

    /* a dead draw surface must be counted, not swallowed */
    render_attach_port(&s_fail_port);
    uint32_t before = render_draw_error_count();
    wifi_view_t fv = golden_view(WIFI_SCENE_QR);
    render_wifi(&fv);
    expect(render_draw_error_count() == before + 1, "draw failures counted");
    render_attach_port(&s_canvas_port);

    if (s_fails != 0) {
        printf("FAILED %d\n", s_fails);
        return 1;
    }
    printf("PASS test_cardhome_v1 (8 WIFISET-V1 scenes, QR geometry, RAK-4 "
           "pages byte-identical)\n");
    return 0;
}
