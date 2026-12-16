<p align="right">
  <strong>简体中文</strong> · <a href="direct-rgb565-games.md">English</a>
</p>

# 游戏与动画怎样绕过 LVGL，直接写入 RGB565 帧缓冲

镜头一移动，几乎整屏像素都要更新。[《驭风龙歌》1.0.0][sky] 和 [《风起樱谷》2.2.0][rotor] 都绕过了 LVGL，把背景、精灵和状态栏直接画进 RGB565 缓冲区，再把画好的像素逐行分批送到屏幕。这样，游戏可以自己决定哪些像素要重画、复制和传输。以静态控件为主的设置页仍可受益于 LVGL 的布局和局部刷新能力。同一时间只让一套渲染逻辑控制屏幕。

## 先算一帧要花多久

[板级配置](../../../components/bsp/include/bsp_pins.h)把 SPI 时钟设为 80 MHz。横屏 320 × 240，一帧需要 153,600 字节（150 KiB）。每个时钟传一位，光传像素就至少要 `153600 × 8 / 80000000 = 15.36 ms`。目标为 30 FPS 时，如果先画完再发送，绘制和其他工作合计最多只剩 17.97 ms。若构建使用 40 MHz，光传像素就要 30.72 ms。先核对实际配置，计时时还要算上设置显示窗口、任务调度和等待的开销。

| 缓冲布局 | 像素占用 | 适用场景 |
| --- | ---: | --- |
| 一块 320 × 24 的条带 | 15 KiB | 依次绘制并发送十条，每个精灵只画落在当前条带内的部分。 |
| 两块同样的条带 | 30 KiB | DMA 读取一块时，CPU 绘制另一块。 |
| 一块 320 × 240 的整帧缓冲 | 150 KiB | 跨行合成画面，再用已传完的行绘制下一帧。 |

两块整帧缓冲就要 300 KiB，还没算任务栈、音频、素材和游戏状态。ESP32-C3 没有 PSRAM，除了看剩余堆内存，还要看可用于 DMA 的最大连续内存块。一次性分配对齐的片内 DMA 缓冲区，后续反复使用。

## 从一个能编译的小例子开始

在使用[本仓库 BSP](../../../components/bsp/include/bsp_display.h) 和 ESP-IDF 5.5.3 的独立游戏工程里，把下面的内容保存为 `main/main.c`。应用组件用 `idf_component_register(SRCS "main.c" REQUIRES bsp)` 只编译这个文件。保留 BSP 依赖，跳过 `bsp_lvgl_init()` 和演示界面。LVGL 端口有自己的刷屏流程，再注册一个 SPI 完成回调会覆盖原来的回调。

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

预期画面从左到右是红、绿、蓝三条色带，一个白方块沿屏幕中线从左向右移动。方块跨过第 120 行的条带边界。十条都用同一份动画状态。模板的系统节拍为 1 kHz，按 33、33、34 ms 循环调度，目标是 30 FPS。如果方块上下错位，先查是否每画一条就推进了动画，或提前改写了仍在传输的内存。即使 DMA 缓冲区使用正确，面板扫描与画面更新相遇时也可能出现撕裂。

- **字节序。** [上游 BSP](../../../components/bsp/src/bsp_display.c) 沿用 ST7789 默认的高字节在前，红色 `0xf800` 应按 `f8 00` 发送。示例在写入每个像素时交换一次字节。两款游戏显式设置了 `LCD_RGB_DATA_ENDIAN_LITTLE`，因此可以直接发送原生像素值。如果 DMA 直接读取保留的帧缓冲，绘制时就按面板字节序存储。每次刷新都原地交换字节，颜色就可能来回变化。
- **传输完成。** `esp_lcd_panel_draw_bitmap` 的结束坐标不包含在绘制范围内。函数返回时，DMA 可能还在读取缓冲区。在 ESP-IDF 5.5.3 的 SPI 实现中，`esp_lcd_panel_io_tx_param(io, -1, NULL, 0)` 会等待队列中的传输完成，不发新命令。这个阻塞示例没有超时保护，具体见该版 SDK 的 `components/esp_lcd/spi/esp_lcd_panel_io_spi.c`。
- **圆角。** 示例填满整个矩形。绕过 LVGL 也会跳过它的[圆角遮罩](../../../components/bsp/src/bsp_display_lvgl.c)。游戏送屏前要按逻辑宽高和 `BSP_LVGL_SCREEN_RADIUS` 把圆角外的像素置黑，状态栏文字也要放在可见区域内。

## 只用一块整帧缓冲，边传上一帧边画下一帧

[《驭风龙歌》的显示任务][stream]从上到下发送上一帧，地形绘制紧跟在后面。理想情况下每条的传输时间约为 1.54 ms，值得测一下逐条阻塞等待占了多少时间。

1. 先创建一个初始为空的二值信号量，通过 `esp_lcd_panel_io_register_event_callbacks` 注册 `on_color_trans_done`，确保回调上下文一直有效。首帧画完并完整送屏后再开背光。
2. 每次只让一条处于传输中。回调只用 `xSemaphoreGiveFromISR` 通知完成。ESP-IDF 5.5.3 的 SPI 实现传给回调的事件指针为空。显示任务要检查每次提交的返回值和等待结果，两者都成功后才能交还这几行，再发送下一条。
3. 只在已交还的行上画下一帧。跨条带的特效可以裁剪，也可以等涉及的行全部交还后再画。每帧开头就清空整块缓冲区会破坏还没送出的画面。

| 当 SPI 正在读取第 24–47 行时 | 当前状态 | 绘制任务能否改写 |
| --- | --- | --- |
| 第 0–23 行 | 已传完 | 可以在这里画下一帧 |
| 第 24–47 行 | DMA 正在读取 | 等完成通知 |
| 第 48–239 行 | 上一帧还没发出的部分 | 也要保留原样 |

这种做法多一帧延迟。切场景、跳过开场或暂停时，等在途传输完成，立即送出新页面，即使接下来画面会静止。跳过开场的按键要处理到松手，避免误触开始游戏。提交失败或等待超时时，停止写入，保留缓冲区直到确认总线空闲。超时不代表这块内存可以重用。

## 把时间花在画面变化的地方

- **滚动场景。** [《驭风龙歌》的地形绘制][terrain]从闪存读取索引地图的可见行，在内存中只保留四张各含 128 个 RGB565 颜色的调色板，共 1 KiB。连续不透明区域逐像素查表，只在边缘判断透明度。飞龙姿态、翅膀遮挡和投影可在开发机上预计算，设备只需把可见的精灵像素段叠到多层视差背景上。最终送屏仍需每像素两字节。
- **动态菜单。** [《风起樱谷》的菜单][menu]只在 188 × 176 的矩形内重画飞机。复用此时闲置的深度缓冲，每次连续打包 88 行，传完再复用。两次共传 66,176 字节，约为整帧的 43%。恢复背景时要覆盖物体新旧位置和阴影。其他控件也变化时就回到整帧刷新。
- **别忽略行距。** 在宽 320 的帧里，即使指针移到了 `&fb[y][x]`，相邻两行的起点仍相隔 320 个像素。宽 188 的显示窗口却只认连续的 188 个像素。把每行选中的部分按面板字节序紧密复制到中转缓冲区。直接把原指针传给多行窄窗口会导致画面错行。

## 分场景测量，记下最慢的帧

用固定输入回放，逐帧比较改动前后的 RGB565 画面。主机测试中故意延迟完成通知、让提交失败，检查尚未传完的行是否被改写。上板后统计整次绘制和送屏的耗时，包含等待。分别统计任务调度迟到的次数和单帧耗时超出预算的次数。每个场景都要记录峰值耗时、剩余内存和按键响应。

下面是《驭风龙歌》1.0.0 在一台设备上以 30 FPS 为目标运行时的应用层统计。帧率范围取自各个统计窗口，超时次数和峰值覆盖表内该场景的全部样本。

| 场景 | 主循环 FPS | 绘制与送屏超过 33.33 ms 的次数 | 峰值耗时 |
| --- | ---: | ---: | ---: |
| 开场 | 29.8–30.0 | 4 / 548 | 40.61 ms |
| 菜单 | 30.0 | 1 / 450 | 36.73 ms |

菜单平均达到 30 FPS，仍有一帧超时。这批样本只覆盖开场和菜单。屏幕实际扫描、画面撕裂、游玩帧率和相对 LVGL 的提速幅度都需要另测。做对照时固定场景、时钟、音频和输入序列，每次只改渲染流程中的一个环节。另见[游戏从演示到真机验收的流程](../../development/engineering/game-demo-to-device-acceptance.zh_CN.md)。

[sky]: https://github.com/lewangdev/skybond/tree/66caedb7cd6a80ed0d0d7f209cc54efedc2c47d2
[rotor]: https://github.com/lewangdev/rotor-meadow/tree/a3602000c77a21b3d576c24f6eebbc1ee9f1164d
[stream]: https://github.com/lewangdev/skybond/blob/66caedb7cd6a80ed0d0d7f209cc54efedc2c47d2/main/main.c#L170-L249
[terrain]: https://github.com/lewangdev/skybond/blob/66caedb7cd6a80ed0d0d7f209cc54efedc2c47d2/main/world.c#L97-L124
[menu]: https://github.com/lewangdev/rotor-meadow/blob/a3602000c77a21b3d576c24f6eebbc1ee9f1164d/main/main.c#L230-L246
