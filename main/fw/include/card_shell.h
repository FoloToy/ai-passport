/* card_shell.h - B stage card shell, "Card style" stack (frozen decision #1)
 *
 * Style: dark background, colored card stack, card name vertical along edge.
 * Switching left/right reveals the NEXT card's edge + micro displacement.
 * NO fan rotation (ESP32-C3 has no PSRAM; rotation of a 200x288 card would
 * need a scratch buffer we cannot afford).
 *
 * All values below are pure math outputs for the renderer; nothing here
 * touches hardware, so it is fully host-testable.
 */
#ifndef CARD_SHELL_H
#define CARD_SHELL_H

#include "fw_types.h"
#include "bsp.h"

#define CARD_COUNT   3

typedef enum {
    CARD_PREP = 0,     /* 準備卡 */
    CARD_POSTCARD,     /* 明信片卡 */
    CARD_STATUS,       /* 狀態卡 */
    CARD_ID_INVALID = 0xFF
} card_id_t;

/* geometry (240x320 screen), card near full-screen */
#define CS_CARD_W      208
#define CS_CARD_H      288
/* FIX 2026-12-22 (Design v1.0 par4.2, pending Teddy): x0 was centered (16),
 * so the idle next-card strip (x 216..240) was occluded by the current card
 * up to x=224 -> only 16 of the nominal 24 px were actually visible.
 * Anchor at x=8: current card spans 8..216, idle strip 216..240 is a full,
 * genuinely visible CS_EDGE_PX band. */
#define CS_CARD_X0     8
#define CS_CARD_Y0     ((FW_SCREEN_H - CS_CARD_H) / 2)  /* 16 */
#define CS_EDGE_PX     24   /* next card edge revealed while idle   */
#define CS_SHIFT_PX    10   /* micro displacement of current card   */
#define CS_ANIM_MS     180  /* switch animation duration            */

typedef struct {
    int8_t   cur;      /* current card index (0..CARD_COUNT-1)        */
    int8_t   pending;  /* incoming card during anim, -1 if none      */
    int8_t   dir;      /* +1 = switching right(next), -1 = left(prev)*/
    uint16_t anim_ms;  /* ms elapsed in current switch anim          */
    bool     entered;  /* OK pressed: card detail view (back exits)  */
} card_shell_t;

typedef struct { int16_t x, y; uint16_t w, h; } cs_rect_t;

void cs_init(card_shell_t *cs, card_id_t focus);
void cs_tick(card_shell_t *cs, uint32_t dt_ms);
void cs_button(card_shell_t *cs, bsp_btn_t btn);

/* layout for the renderer; next may be NULL. x-only translation, y fixed.
 * While idle: current card at CS_CARD_X0; next card edge peeks on the side
 * you would switch TOWARD (right switch reveals right edge).            */
void cs_layout(const card_shell_t *cs, cs_rect_t *cur, cs_rect_t *next);
card_id_t cs_current(const card_shell_t *cs);
bool cs_switching(const card_shell_t *cs);

#endif
