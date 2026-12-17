<p align="right">
  <strong>简体中文</strong> · <a href="README.md">English</a>
</p>

# AI Passport Motion · 六轴读数

![六轴读数模拟预览](assets/images/motion-scope.png)

*电脑使用固件绘图代码和模拟输入生成的预览图。图中数值为模拟值。*

上半屏显示原始 XYZ 三轴加速度，单位为 mg（1000 mg = 1 g）。下半屏显示三轴角速度，单位为度每秒。两个区域的满量程分别是 ±4 g 和 ±512 °/s。

1. 屏幕朝上平放，观察 Z 轴是否接近 −1000 mg，静止时三个角速度读数应接近零。
2. 缓慢倾斜后保持姿势。加速度条会随重力方向改变，停止转动后角速度条会逐渐回到中间。
3. 按**确定**冻结显示，再按一次恢复。冻结时仍在采样，断流时会清除旧读数。

[数值换算与冻结逻辑](main/motion/instrument.c)使用 BSP 的灵敏度常量。[主机测试](tests/test_scope.c)覆盖正负号、边界和冻结恢复。

## 传感器与显示

此离线示例需要能读到 QMI8658A 的 AI Passport **Motion 版**。**标准版**没有内置加速度计和陀螺仪。`NO SENSOR` 表示没有找到匹配的芯片，`I2C ERROR` 表示总线或初始化异常，`NO SAMPLES` 表示样本停止更新。单次探测失败无法判定硬件版本。

传感器会先唤醒再复位，并回读配置。启动后若 500 毫秒内未获得连续样本，界面保持 `CHECKING`，自动重新初始化一次。若仍无数据，界面显示 `NO SAMPLES`。按确定立即重试，或等待 30 秒自动重试。

[应用入口](main/motion/motion_app.c)由专属工作任务调用[体感驱动](components/bsp/include/bsp_motion.h)，连续获得三个新样本后才把数据交给界面。[绘制模块](main/motion/plot.c)每帧读取一次快照，每次向屏幕直传 40 行 RGB565 像素，不启动 LVGL 任务。[组件配置](main/CMakeLists.txt)只编译本示例，保留上游原测试菜单源码供主机验证。

## 构建与测试

激活 ESP-IDF 5.5.3 后运行以下命令。

```sh
git clone --single-branch --branch demo/motion-scope https://github.com/FoloToy/ai-passport.git motion-scope
cd motion-scope
./tools/validate.sh
```

仅运行主机检查时使用 `./tools/validate.sh --static`。完整校验会构建并验证 `build/FoloToy-AI-Passport-full.bin`，不会自动刷机。从 `0x0` 写入完整固件可能重置已存数据，操作前请阅读[分区和数据说明](docs/development/engineering/firmware-layout.zh_CN.md)。方向、响应和异常恢复需要在真机上验证。
