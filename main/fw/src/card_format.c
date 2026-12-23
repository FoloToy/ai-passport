/* card_format.c - v1 card TLV codec with strict bounds checks */
#include "card_format.h"
#include <string.h>

#define CF_MAGIC   'C'
#define CF_HDR_LEN 2

enum { T_TITLE = 1, T_ICON = 2, T_LINE = 3, T_PROGRESS = 4 };

static size_t strnlen_local(const char *s, size_t max)
{
    size_t n = 0;
    while (n < max && s[n] != '\0') { n++; }
    return n;
}

static bool put_tlv_str(uint8_t *buf, size_t cap, size_t *pos,
                        uint8_t type, const char *val, size_t max)
{
    size_t n = strnlen_local(val, max);
    if (n == 0 || n > 255 || *pos + 2 + n > cap) { return false; }
    if (n == max && val[max] != '\0') { return false; } /* overlong: reject */
    buf[(*pos)++] = type;
    buf[(*pos)++] = (uint8_t)n;
    memcpy(buf + *pos, val, n);
    *pos += n;
    return true;
}

size_t cf_pack(const card_t *c, uint8_t *buf, size_t cap)
{
    if (buf == NULL || cap < CF_HDR_LEN) { return 0; }
    /* reject embedded NUL / oversized via strnlen_local bounds in put_tlv_str */
    if (c->icon >= CF_ICON_COUNT_) { return 0; }
    if (c->progress != 255 && c->progress > 100) { return 0; }

    size_t pos = 0;
    buf[pos++] = CF_MAGIC;
    buf[pos++] = CF_VER;

    if (!put_tlv_str(buf, cap, &pos, T_TITLE, c->title, CF_TITLE_MAX)) { return 0; }
    if (!put_tlv_str(buf, cap, &pos, T_LINE, c->line, CF_LINE_MAX)) { return 0; }

    if (pos + 3 > cap) { return 0; }   /* need type+len+value: 3 bytes */
    buf[pos++] = T_ICON;
    buf[pos++] = 1;
    buf[pos++] = c->icon;

    if (pos + 3 > cap) { return 0; }   /* need type+len+value: 3 bytes */
    buf[pos++] = T_PROGRESS;
    buf[pos++] = 1;
    buf[pos++] = c->progress;

    return pos;
}

int cf_unpack(const uint8_t *buf, size_t len, card_t *out)
{
    if (buf == NULL || out == NULL || len < CF_HDR_LEN) { return -1; }
    if (buf[0] != CF_MAGIC) { return -2; }        /* bad magic             */
    if (buf[1] != CF_VER)   { return -3; }        /* unsupported version   */

    memset(out, 0, sizeof(*out));
    out->ver = CF_VER;
    out->progress = 255; /* default: no bar unless a record says otherwise */
    bool have_title = false, have_line = false, have_icon = false;

    size_t pos = CF_HDR_LEN;
    while (pos < len) {
        if (pos + 2 > len) { return -4; }         /* dangling TLV header   */
        uint8_t type = buf[pos], n = buf[pos + 1];
        pos += 2;
        if (pos + n > len) { return -4; }         /* truncated value       */

        switch (type) {
        case T_TITLE:
            if (have_title || n > CF_TITLE_MAX || n == 0) { return -5; }
            if (memchr(buf + pos, '\0', n) != NULL) { return -5; } /* F-01: embedded NUL */
            memcpy(out->title, buf + pos, n);
            out->title[n] = '\0';
            have_title = true;
            break;
        case T_LINE:
            if (have_line || n > CF_LINE_MAX || n == 0) { return -5; }
            if (memchr(buf + pos, '\0', n) != NULL) { return -5; } /* F-01: embedded NUL */
            memcpy(out->line, buf + pos, n);
            out->line[n] = '\0';
            have_line = true;
            break;
        case T_ICON:
            if (have_icon || n != 1 || buf[pos] >= CF_ICON_COUNT_) { return -5; }
            out->icon = buf[pos];
            have_icon = true;
            break;
        case T_PROGRESS:
            if (n != 1) { return -5; }
            if (buf[pos] != 255 && buf[pos] > 100) { return -6; } /* bounds */
            out->progress = buf[pos];
            break;
        default:
            break; /* unknown type: skip value (forward compat within v1)  */
        }
        pos += n;
    }

    if (!have_title || !have_line || !have_icon) { return -7; } /* required */
    return 0;
}
