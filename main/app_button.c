// app_button.c - repo BSP keys -> fw button ids (see app_button.h).
//
// The ONLY TU that includes the repo bsp_button.h. The BSP callback runs
// in the shared esp_timer task, so it only enqueues; the 50 ms app task
// drains via mochi_button_poll(). The queue is a single-producer /
// single-consumer int ring: index writes are 32-bit and atomic on the
// ESP32-C3, and the BSP never re-enters the callback concurrently.
#include "app_button.h"

#include "bsp_button.h"

#include <string.h>

#define BTN_QUEUE 16u

static volatile uint8_t s_head;      /* producer (BSP timer task)  */
static volatile uint8_t s_tail;       /* consumer (app task)        */
static int8_t s_q[BTN_QUEUE];
static bool s_init_ok;

static void enqueue(int8_t btn)
{
    uint8_t next = (uint8_t)((s_head + 1) % BTN_QUEUE);
    if (next == s_tail) {
        return;                      /* full: drop, keys are lossy UI   */
    }
    s_q[s_head] = btn;
    s_head = next;
}

/* runs in the BSP esp_timer task: bounded, non-blocking work only */
static void btn_cb(bsp_btn_t btn, bsp_btn_ev_t ev, void *user)
{
    (void)user;
    switch (ev) {
    case BSP_BTN_CLICK:
        if (btn == BSP_BTN_UP) {
            enqueue(PORT_BTN_LEFT);
        } else if (btn == BSP_BTN_DOWN) {
            enqueue(PORT_BTN_RIGHT);
        } else if (btn == BSP_BTN_OK) {
            enqueue(PORT_BTN_OK);
        }
        break;
    case BSP_BTN_LONG:
        if (btn == BSP_BTN_OK) {
            enqueue(PORT_BTN_BACK);
        }
        break;
    default:
        break;                      /* PRESS/DOUBLE/RELEASE unused in v1 */
    }
}

bool mochi_button_init(void)
{
    if (s_init_ok) {
        return true;
    }
    memset(s_q, 0, sizeof(s_q));
    s_head = 0;
    s_tail = 0;
    s_init_ok = bsp_button_init(btn_cb, NULL) == ESP_OK;
    return s_init_ok;
}

bool mochi_button_poll(int *out_btn)
{
    if (out_btn == NULL || s_head == s_tail) {
        return false;
    }
    *out_btn = s_q[s_tail];
    s_tail = (uint8_t)((s_tail + 1) % BTN_QUEUE);
    return true;
}
