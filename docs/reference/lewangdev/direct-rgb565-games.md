<p align="right">
  <a href="direct-rgb565-games.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# Drawing games and animations directly into RGB565 buffers

When the camera scrolls, almost every pixel changes. In [Skybond 1.0.0][sky] and
[Rotor Meadow 2.2.0][rotor] we bypassed LVGL, drew the background, sprites and
HUD directly into RGB565 memory, and sent the finished rows to the LCD. This
gives the game control over which pixels it draws, copies and transfers.
For a mostly static settings page, LVGL's layout and invalidation can still
be useful. Choose one owner for the panel.

## Start with the cost of one frame

The [board configuration](../../../components/bsp/include/bsp_pins.h) sets an
80 MHz SPI clock. A 320 × 240 landscape frame takes 153,600 bytes (150 KiB).
At one bit per clock, the pixel payload alone takes at least
`153600 × 8 / 80000000 = 15.36 ms`. At 30 FPS that leaves at most 17.97 ms
for drawing and everything else if the stages run in sequence. A build using
40 MHz would spend 30.72 ms on the same payload. Check your build and measure
the time including window commands, scheduling and waits.

| Buffer layout | Pixel storage | When to use it |
| --- | ---: | --- |
| One 320 × 24 strip | 15 KiB | Draw and send ten strips in order. Clip each sprite to the strip. |
| Two such strips | 30 KiB | Draw into one while DMA reads the other. |
| One 320 × 240 frame | 150 KiB | Composite across rows, then reuse completed rows for the next frame. |

Two full frames cost 300 KiB before stacks, audio, assets and game state.
On an ESP32-C3 without PSRAM, check the largest contiguous DMA-capable block
as well as free heap. Use aligned internal DMA memory and allocate it once.

## A small test you can build

In a separate game project using this [BSP](../../../components/bsp/include/bsp_display.h)
and ESP-IDF 5.5.3, build only the following `main/main.c` for the application
component with `idf_component_register(SRCS "main.c" REQUIRES bsp)`.
Keep the BSP dependencies. Skip `bsp_lvgl_init()` and the demo UI. The LVGL
port has its own flush path and registering another SPI completion callback
would replace the previous one.

```c
#include <stdint.h>
#include "bsp_display.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

enum { W = 320, H = 240, ROWS = 24 };
static DMA_ATTR uint16_t strip[ROWS][W];

void app_main(void)
{
    ESP_ERROR_CHECK(bsp_display_init());
    esp_lcd_panel_handle_t panel = bsp_display_panel();
    esp_lcd_panel_io_handle_t io = bsp_display_io();
    ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(panel, true));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel, false, true));

    TickType_t tick = xTaskGetTickCount();
    for (unsigned frame = 0; ; ++frame) {
        int left = 32 + frame % 240;
        for (int y = 0; y < H; y += ROWS) {
            int n = H - y < ROWS ? H - y : ROWS;
            for (int j = 0; j < n; ++j) {
                for (int x = 0; x < W; ++x) {
                    uint16_t c = x < 107 ? 0xf800 : x < 213 ? 0x07e0 : 0x001f;
                    if (x >= left && x < left + 16 && y + j >= 112 && y + j < 128)
                        c = 0xffff;
                    strip[j][x] = __builtin_bswap16(c);
                }
            }
            ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, 0, y, W, y + n, strip));
            ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(io, -1, NULL, 0));
        }
        if (frame == 0) bsp_display_backlight(70);
        xTaskDelayUntil(&tick, pdMS_TO_TICKS(frame % 3 == 2 ? 34 : 33));
    }
}
```

Look for red, green and blue from left to right and a white square moving
across the middle. It crosses the boundary at row 120. All ten strips use the
same animation state. With the template's 1 kHz tick, the 33/33/34 ms schedule
targets 30 FPS. If the square splits, check for a per-strip simulation update
or a write to memory still in use. The panel can also scan across an update
and show tearing, even when the DMA buffer is correct.

- **Byte order.** The [upstream BSP](../../../components/bsp/src/bsp_display.c)
  uses the ST7789 default, high byte first. Red `0xf800` must go out as `f8 00`.
  The example swaps once when storing each pixel. Both games explicitly set
  `LCD_RGB_DATA_ENDIAN_LITTLE` and send native words. Match the panel setting.
  For direct DMA from a retained frame, store pixels in panel byte order
  as you draw. Swapping them in place every refresh can alternate their colors.
- **Completion.** The end coordinates of `esp_lcd_panel_draw_bitmap` are
  exclusive. Its return can leave DMA reading the buffer. On the ESP-IDF 5.5.3
  SPI backend, `esp_lcd_panel_io_tx_param(io, -1, NULL, 0)` waits for queued
  transfers without sending a command. This blocking test has no timeout.
  See `components/esp_lcd/spi/esp_lcd_panel_io_spi.c` in that SDK.
- **Corners.** The test fills the whole rectangle. Bypassing LVGL also skips
  its [corner mask](../../../components/bsp/src/bsp_display_lvgl.c). For the
  game, clear the pixels outside the rounded span before submission, using
  the logical width, height and `BSP_LVGL_SCREEN_RADIUS`. Keep HUD text inside.

## Overlap rendering and transfer without a second frame

[Skybond's display task][stream] sends the previous frame from top to bottom.
The terrain renderer follows it. A strip takes about 1.54 ms of ideal wire
time, enough to make repeated blocking waits worth measuring.

1. Create an empty binary semaphore and register `on_color_trans_done` through
   `esp_lcd_panel_io_register_event_callbacks`. Keep the callback context alive.
   Draw and send the first complete frame before turning on the backlight.
2. Keep one strip in flight. The callback only signals completion with
   `xSemaphoreGiveFromISR`. The ESP-IDF 5.5.3 SPI backend passes a null event
   pointer. Check the return from each submission and the result of the wait
   in the writer task. Only on success release those rows and send the next strip.
3. Draw the next frame only in released rows. Clip any effect that crosses the
   boundary, or draw it after all the rows it touches have been released.
   Clearing the entire buffer at frame start breaks this scheme.

| While SPI reads rows 24–47 | Contents | May the renderer write? |
| --- | --- | --- |
| Rows 0–23 | Transfer complete | Yes, draw the next frame here |
| Rows 24–47 | DMA source | Wait for completion |
| Rows 48–239 | Previous frame still waiting to go out | Preserve them too |

This adds one frame of latency. For a cut, a skipped intro or a pause, finish
outstanding transfers and send the new page immediately, even if it will stay
still. Consume the skip key release so it cannot start a game. On submit error
or timeout, stop writing and keep the buffer alive until the bus is known to
be idle. A timeout grants no ownership.

## Spend work where the picture changes

- **Scrolling scenes.** [Skybond's terrain][terrain] reads visible rows of
  indexed maps from flash and keeps four 128-entry RGB565 palettes (1 KiB) in
  RAM. Opaque runs use a lookup per pixel. Only edges need a transparency test.
  Precompute poses, wing occlusion and shadows off-device, then draw visible
  sprite spans over parallax layers. The final LCD stream still costs two
  bytes per pixel.
- **Animated menus.** [Rotor Meadow's menu][menu] redraws the aircraft in a
  188 × 176 rectangle. It reuses the idle depth buffer to pack 88 rows at a
  time, waiting before each reuse. Two transfers total 66,176 bytes, about 43%
  of a full frame. Repaint the background under both the old and new bounds,
  including shadows. Fall back to a full redraw when other controls change.
- **Stride matters.** A pointer to `&fb[y][x]` in a 320-wide frame still has
  320 pixels between row starts. A 188-wide LCD window expects 188. Copy the
  selected pixels of each row into contiguous staging memory in panel byte
  order. Sending the original pointer for several narrow rows skews the image.

## Measure a scene, including the slow frames

Replay fixed inputs and compare RGB565 frames before and after a change.
In host tests, delay a completion, fail a submission and check that no pending
row changes. On hardware, time the whole presentation step, including waits.
Count missed task deadlines separately from calls over budget. Record peak
time, heap headroom and input response for each scene.

One Skybond 1.0.0 device run at a 30 FPS target produced these application
counters. FPS ranges cover individual reporting windows. Counts and peaks
cover all the listed samples.

| Scene | Loop FPS | Presentation calls over 33.33 ms | Peak |
| --- | ---: | ---: | ---: |
| Intro | 29.8–30.0 | 4 / 548 | 40.61 ms |
| Menu | 30.0 | 1 / 450 | 36.73 ms |

The menu averaged 30 FPS even with a slow frame. These samples cover only the
intro and menu. Panel scanout, tearing, gameplay and a speedup relative to
LVGL require separate tests. For a fair comparison, hold the scene, clock,
audio and input trace fixed and change one part of the renderer at a time.
See [game demo to device acceptance](../../development/engineering/game-demo-to-device-acceptance.md).

[sky]: https://github.com/lewangdev/skybond/tree/66caedb7cd6a80ed0d0d7f209cc54efedc2c47d2
[rotor]: https://github.com/lewangdev/rotor-meadow/tree/a3602000c77a21b3d576c24f6eebbc1ee9f1164d
[stream]: https://github.com/lewangdev/skybond/blob/66caedb7cd6a80ed0d0d7f209cc54efedc2c47d2/main/main.c#L170-L249
[terrain]: https://github.com/lewangdev/skybond/blob/66caedb7cd6a80ed0d0d7f209cc54efedc2c47d2/main/world.c#L97-L124
[menu]: https://github.com/lewangdev/rotor-meadow/blob/a3602000c77a21b3d576c24f6eebbc1ee9f1164d/main/main.c#L230-L246
