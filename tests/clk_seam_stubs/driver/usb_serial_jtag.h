/* clk_seam_stubs/driver/usb_serial_jtag.h - host stand-in for the IDF
 * USB Serial/JTAG driver (clk_seam_pump only; the host test feeds lines
 * through clk_seam_handle_line directly). */
#pragma once
#include <stdbool.h>

static inline bool usb_serial_jtag_is_driver_installed(void) { return false; }
static inline int usb_serial_jtag_read_bytes(void *buf, unsigned len,
                                             unsigned ticks)
{
    (void)buf; (void)len; (void)ticks;
    return 0;
}
