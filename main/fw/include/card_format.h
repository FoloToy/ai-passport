/* card_format.h - standard card format v1 (spec section 4 item 3)
 *
 * Fields: title, icon, one-line text, progress, format version.
 * Device ONLY renders this format - new cloud abilities require no
 * firmware change (version byte gates compatibility).
 *
 * Wire form (BLE/flash blob), little-endian, TLV:
 *   byte0      'C'      magic
 *   byte1      0x01     format version
 *   then TLV records: type(1) len(1) value(len)
 *     T_TITLE    1  UTF-8, NUL-free, <= CF_TITLE_MAX bytes
 *     T_ICON     2  icon id (len 1)
 *     T_LINE     3  UTF-8, <= CF_LINE_MAX bytes
 *     T_PROGRESS 4  0..100, or 255 = no progress bar (len 1)
 * Unknown TLV types are SKIPPED (forward compatibility within v1).
 * Truncated / oversized / bad-magic input is rejected (returns negative).
 */
#ifndef CARD_FORMAT_H
#define CARD_FORMAT_H

#include "fw_types.h"

#define CF_TITLE_MAX  48   /* bytes UTF-8 (16 CJK chars) */
#define CF_LINE_MAX   96   /* bytes UTF-8 (32 CJK chars)  */
#define CF_VER        0x01

typedef enum {
    CF_ICON_POKEBALL = 0,
    CF_ICON_LETTER,
    CF_ICON_SWORDS,
    CF_ICON_HEART,
    CF_ICON_BATTERY,
    CF_ICON_PLANE,
    CF_ICON_COUNT_
} cf_icon_t;

typedef struct {
    char    title[CF_TITLE_MAX + 1];
    uint8_t icon;
    char    line[CF_LINE_MAX + 1];
    uint8_t progress; /* 0..100 or 255 = none */
    uint8_t ver;      /* always CF_VER on unpack success */
} card_t;

/* returns packed length, or 0 if it does not fit in cap / field overflow */
size_t cf_pack(const card_t *c, uint8_t *buf, size_t cap);

/* 0 = ok; negative = malformed (bad magic/ver/truncation/overflow/bounds) */
int cf_unpack(const uint8_t *buf, size_t len, card_t *out);

#endif
