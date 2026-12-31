/* clk_seam.c - RAK-15 FACECLOCK-V1 debug-only `clk#` command seam.
 * See clk_seam.h; semantics are written down in SPEC v0.14 §5.3. */
#include "clk_seam.h"

#include <stdio.h>
#include <string.h>

#include "driver/usb_serial_jtag.h"
#include "esp_log.h"

static const char *TAG = "mochi";

static clk_seam_io_t s_io;
static char s_line[96];
static size_t s_len;

/* ------------------------------------------------------------------ ack -- */

static void seam_log(const char *line)
{
    if (s_io.log != NULL) {
        s_io.log(s_io.user, line);
    } else {
        ESP_LOGI(TAG, "%s", line);
    }
}

static void seam_ack(const char *cmd, bool ok, const char *why)
{
    char buf[64];
    if (ok) {
        snprintf(buf, sizeof(buf), "clk-seam: %s rc=0", cmd);
    } else {
        snprintf(buf, sizeof(buf), "clk-seam: %s rc=1 why=%s", cmd,
                 (why != NULL) ? why : "badarg");
    }
    seam_log(buf);
}

/* ------------------------------------------------------------- parsing --- */

#define MAX_TOK 4
#define TOK_LEN 24

/* split on runs of spaces; returns token count, or -1 when a token is too
 * long (badarg) */
static int tokenize(const char *p, char tok[MAX_TOK][TOK_LEN])
{
    int n = 0;
    while (*p != '\0') {
        while (*p == ' ') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        if (n >= MAX_TOK) {
            return -1;
        }
        size_t k = 0;
        while (*p != '\0' && *p != ' ') {
            if (k + 1 >= TOK_LEN) {
                return -1;
            }
            tok[n][k++] = *p++;
        }
        tok[n][k] = '\0';
        n++;
    }
    return n;
}

static bool parse_u32(const char *s, uint32_t *out)
{
    if (s == NULL || *s == '\0') {
        return false;
    }
    uint64_t v = 0;
    for (const char *p = s; *p != '\0'; p++) {
        if (*p < '0' || *p > '9') {
            return false;
        }
        v = v * 10u + (uint64_t)(*p - '0');
        if (v > 0xFFFFFFFFu) {
            return false;
        }
    }
    *out = (uint32_t)v;
    return true;
}

/* ------------------------------------------------------------- dispatch -- */

void clk_seam_handle_line(const char *line)
{
    if (line == NULL || s_io.clk == NULL) {
        return;
    }
    if (strncmp(line, "clk#", 4) != 0) {
        return;                          /* not a seam command */
    }
    const char *p = line + 4;
    char tok[MAX_TOK][TOK_LEN];
    int n = tokenize(p, tok);
    if (n <= 0) {
        return;                          /* "clk#" alone: no command */
    }
    const char *cmd = tok[0];
    bool is_epoch = (strcmp(cmd, "epoch") == 0);
    bool is_batt = (strcmp(cmd, "batt") == 0);
    bool is_shift = (strcmp(cmd, "shift") == 0);
    bool is_flipcap = (strcmp(cmd, "flipcap") == 0);
    bool is_shot = (strcmp(cmd, "shot") == 0);
    if (!is_epoch && !is_batt && !is_shift && !is_flipcap && !is_shot) {
        return;                          /* not one of the five commands */
    }

    /* -- argument validation (badarg first, then the timing gate) -- */
    uint32_t val = 0;
    int batt_kind = 0;                   /* 1 pct, 2 none, 3 auto */
    bool arg_ok = true;
    if (is_epoch) {
        arg_ok = (n == 2) && parse_u32(tok[1], &val);
    } else if (is_batt) {
        if (n != 2) {
            arg_ok = false;
        } else if (strcmp(tok[1], "auto") == 0) {
            batt_kind = 3;
        } else if (strcmp(tok[1], "none") == 0) {
            batt_kind = 2;
        } else if (parse_u32(tok[1], &val) && val <= 100u) {
            batt_kind = 1;
        } else {
            arg_ok = false;
        }
    } else if (is_shift) {
        arg_ok = (n == 2) && parse_u32(tok[1], &val) &&
                 val >= 1u && val <= 0x7FFFFFFFu;
    } else if (is_flipcap) {
        if (n == 2 && (strcmp(tok[1], "0") == 0 ||
                       strcmp(tok[1], "1") == 0)) {
            val = (uint32_t)(tok[1][0] - '0');
        } else {
            arg_ok = false;
        }
    } else if (is_shot) {
        arg_ok = (n == 1);
    }
    if (!arg_ok) {
        seam_ack(cmd, false, "badarg");
        return;
    }

    /* -- common gate: Face inner page + screen on (SPEC §5.3) -- */
    if (s_io.gate != NULL) {
        int g = s_io.gate(s_io.user);
        if (g != 0) {
            seam_ack(cmd, false, (g == 1) ? "notclock" : (g == 2) ? "dim" : "off");
            return;
        }
    }

    clk_ctx_t *c = s_io.clk;
    uint32_t now = (s_io.now_ms != NULL) ? s_io.now_ms(s_io.user) : 0u;
    clk_out_t out;
    memset(&out, 0, sizeof(out));

    if (is_epoch) {
        int rc = clk_sm_seam_epoch_check(c);
        if (rc == 1) {
            seam_ack(cmd, false, "nosrc");
            return;
        }
        if (rc == 2) {
            seam_ack(cmd, false, "giveup");
            return;
        }
        seam_ack(cmd, true, NULL);
        /* in-flight abort (S11/S13): the teardown runs between the ack line
         * and the ending / start line (SPEC §5.3 step order) */
        if (clk_sm_seam_epoch_aborts(c)) {
            clk_out_t ab;
            memset(&ab, 0, sizeof(ab));
            ab.act = CLK_ACT_RADIO_STOP;
            if (s_io.apply != NULL) {
                s_io.apply(s_io.user, &ab);
            }
        }
        clk_sm_seam_epoch_apply(c, now, val, &out);
        if (s_io.apply != NULL) {
            s_io.apply(s_io.user, &out);
        }
        return;
    }
    if (is_batt) {
        seam_ack(cmd, true, NULL);
        if (batt_kind == 3) {
            clk_sm_seam_batt_auto(c, &out);
        } else if (batt_kind == 2) {
            clk_sm_seam_batt_set(c, -1, &out);
        } else {
            clk_sm_seam_batt_set(c, (int)val, &out);
        }
        if (s_io.apply != NULL) {
            s_io.apply(s_io.user, &out);
        }
        return;
    }
    if (is_shift) {
        seam_ack(cmd, true, NULL);
        clk_sm_seam_shift(c, now, val, &out);
        if (s_io.apply != NULL) {
            s_io.apply(s_io.user, &out);
        }
        return;
    }
    if (is_flipcap) {
        seam_ack(cmd, true, NULL);
        clk_sm_seam_flipcap(c, val == 1u);
        return;
    }
    /* shot */
    seam_ack(cmd, true, NULL);
    c->shot_used = true;
    out.shot = true;
    if (s_io.apply != NULL) {
        s_io.apply(s_io.user, &out);
    }
}

/* --------------------------------------------------------------- serial -- */

void clk_seam_bind(const clk_seam_io_t *io)
{
    if (io != NULL) {
        s_io = *io;
    }
    s_len = 0;
}

void clk_seam_pump(void)
{
    if (!usb_serial_jtag_is_driver_installed()) {
        return;
    }
    unsigned char ch;
    while (usb_serial_jtag_read_bytes(&ch, 1, 0) > 0) {
        if (ch == '\r' || ch == '\n') {
            if (s_len > 0) {
                s_line[s_len] = '\0';
                s_len = 0;
                clk_seam_handle_line(s_line);
            }
            continue;
        }
        if (s_len + 1 < sizeof(s_line)) {
            s_line[s_len++] = (char)ch;
        } else {
            s_len = 0;                   /* overlong line: drop */
        }
    }
}
