<p align="right">
  <a href="README.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# AI Passport Motion · Axis Scope

![Axis Scope preview using synthetic samples](assets/images/motion-scope.png)

*Computer preview from the firmware renderer with simulated inputs. No hardware measurements.*

Watch the three native acceleration channels in milligravity units (1000 mg = 1 g) and three angular rates in degrees per second. The two panels use different full scales, ±4 g and ±512 °/s.

1. Hold the device still, screen up. Look for roughly −1000 mg on Z and low gyro rates.
2. Tilt it slowly and hold the angle. Gravity moves across the acceleration bars. The rate bars settle as you stop turning.
3. Press **OK** to freeze the displayed values. Press it again to resume. Sampling continues so an outage still clears the display.

[Unit conversion and freeze](main/motion/instrument.c) use the BSP sensitivities. [Host checks](tests/test_scope.c) cover signs, limits and freeze/resume.

## Sensor and display

This offline demo requires an AI Passport **Motion** with a working QMI8658A. **Standard** has no built-in accelerometer or gyroscope. `NO SENSOR`, `I2C ERROR` and `NO SAMPLES` distinguish absence or ID mismatch, bus trouble and stalled samples. A failed probe alone cannot identify the edition.

The driver wakes the sensor before resetting it and checks the configuration. If a stream fails to start within 500 ms of setup, the display stays on `CHECKING` for one immediate restart. If samples are still missing, `NO SAMPLES` appears. Press OK to retry or wait 30 seconds.

[The application](main/motion/motion_app.c) owns the [motion driver](components/bsp/include/bsp_motion.h) from a single worker. It waits for three fresh samples before publishing a view. [The renderer](main/motion/plot.c) takes one snapshot per frame and sends 40-row RGB565 strips directly to the LCD. No LVGL task runs. The [component definition](main/CMakeLists.txt) selects this application. The upstream test menu sources remain for host checks.

## Build and test

With ESP-IDF 5.5.3 activated, run

```sh
git clone --single-branch --branch demo/motion-scope https://github.com/FoloToy/ai-passport.git motion-scope
cd motion-scope
./tools/validate.sh
```

Use `./tools/validate.sh --static` for host checks alone. The complete gate builds and verifies `build/FoloToy-AI-Passport-full.bin` without flashing. Writing a merged image at `0x0` can reset stored data. Read the [flash layout and data policy](docs/development/engineering/firmware-layout.md) first. Validate direction, response and recovery on the device.
