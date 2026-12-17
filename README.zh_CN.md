<p align="right">
  <strong>简体中文</strong> · <a href="README.md">English</a>
</p>

# AI Passport Motion · 倾斜水平仪

![倾斜水平仪模拟预览](assets/images/motion-level.png)

*电脑使用固件绘图代码和模拟输入生成的预览图。图中数值为模拟值。*

用一颗滚动的小球观察相对倾斜。这个示例只开启加速度计。屏幕数值是相对零点的加速度分量，单位为 mg（1000 mg = 1 g）。

1. 屏幕朝上，放在接近水平的表面。出现 **FINDING ZERO** 时保持静止。
2. 压低右边缘或下边缘，小球应该向该侧滚动。回到中心时小球变绿。
3. 按**确定**后拿稳设备，重新设定零点。重启或长时间断流后需要重新校准。

[水平仪逻辑](main/motion/level.c)取六个稳定样本的均值，排除冲击，对移动做平滑处理，并在中心留出死区。[主机测试](tests/test_level.c)覆盖方向、重新校准和断流。

## 传感器与显示

此离线示例需要能读到 QMI8658A 的 AI Passport **Motion 版**。**标准版**没有内置加速度计和陀螺仪。`NO SENSOR` 表示没有找到匹配的芯片，`I2C ERROR` 表示总线或初始化异常，`NO SAMPLES` 表示样本停止更新。单次探测失败无法判定硬件版本。

传感器会先唤醒再复位，并回读配置。启动后若 500 毫秒内未获得连续样本，界面保持 `CHECKING`，自动重新初始化一次。若仍无数据，界面显示 `NO SAMPLES`。按确定立即重试，或等待 30 秒自动重试。

[应用入口](main/motion/motion_app.c)由专属工作任务调用[体感驱动](components/bsp/include/bsp_motion.h)，连续获得三个新样本后才把数据交给界面。[绘制模块](main/motion/plot.c)每帧读取一次快照，每次向屏幕直传 40 行 RGB565 像素，不启动 LVGL 任务。[组件配置](main/CMakeLists.txt)只编译本示例，保留上游原测试菜单源码供主机验证。

## 构建与测试

激活 ESP-IDF 5.5.3 后运行以下命令。

```sh
git clone --single-branch --branch demo/motion-level https://github.com/FoloToy/ai-passport.git motion-level
cd motion-level
./tools/validate.sh
```

仅运行主机检查时使用 `./tools/validate.sh --static`。完整校验会构建并验证 `build/FoloToy-AI-Passport-full.bin`，不会自动刷机。从 `0x0` 写入完整固件可能重置已存数据，操作前请阅读[分区和数据说明](docs/development/engineering/firmware-layout.zh_CN.md)。方向、响应和异常恢复需要在真机上验证。
