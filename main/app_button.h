// app_button.h - repo key adapter, exposed as plain ints only.
//
// The repo bsp_button.h defines its own bsp_btn_t (UP/DOWN/OK) which
// collides by name with the frozen fw bsp.h enum (NONE/LEFT/RIGHT/OK/
// BACK). app_button.c is the ONLY translation unit that includes the
// repo header; everything else sees these plain PORT_BTN_* ints, and
// main.c pins them to the fw enum with _Static_assert.
//
// Mapping (3 ADC keys, per the frozen interaction spec):
//   short click  UP   -> PORT_BTN_LEFT   (switch card left)
//   short click  DOWN -> PORT_BTN_RIGHT  (switch card right)
//   short click  OK   -> PORT_BTN_OK     (confirm / enter)
//   long  press  OK   -> PORT_BTN_BACK   (fw bsp.h: "long-press OK maps
//                                        here"; 500 ms in the repo BSP,
//                                        spec draft said 600 ms)
#ifndef APP_BUTTON_H
#define APP_BUTTON_H

#include <stdbool.h>

#define PORT_BTN_NONE   0
#define PORT_BTN_LEFT   1
#define PORT_BTN_RIGHT  2
#define PORT_BTN_OK     3
#define PORT_BTN_BACK    4

/* registers the BSP callback; false = ADC/key init failed */
bool mochi_button_init(void);

/* drain one event per call; false when the queue is empty */
bool mochi_button_poll(int *out_btn);

#endif
