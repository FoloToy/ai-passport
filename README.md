<p align="right">
  <a href="README.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# AI Passport Motion · Shake Counter

![Shake Counter preview using synthetic samples](assets/images/motion-shake.png)

*Computer preview from the firmware renderer with simulated inputs. No hardware measurements.*

Count distinct shakes with the accelerometer and gyroscope. The last event's peak residual acceleration (mg) and angular rate (degrees per second) appear below the count.

1. Hold still until **READY** appears.
2. Gently shake the device once, then stop. The count increases and the ring pulses. Keep still for 350 ms to rearm.
3. Press **OK** to clear the count and peaks. The counter stops at 9999. Nothing is saved after restart.

[Gesture detection](main/motion/shake.c) subtracts gravity and requires two qualifying samples within 90 ms. [Host tests](tests/test_shake.c) exercise spikes, bursts and rearming.

## Sensor and display

This offline demo requires an AI Passport **Motion** with a working QMI8658A. **Standard** has no built-in accelerometer or gyroscope. `NO SENSOR`, `I2C ERROR` and `NO SAMPLES` distinguish absence or ID mismatch, bus trouble and stalled samples. A failed probe alone cannot identify the edition.

The driver wakes the sensor before resetting it and checks the configuration. If a stream fails to start within 500 ms of setup, the display stays on `CHECKING` for one immediate restart. If samples are still missing, `NO SAMPLES` appears. Press OK to retry or wait 30 seconds.

[The application](main/motion/motion_app.c) owns the [motion driver](components/bsp/include/bsp_motion.h) from a single worker. It waits for three fresh samples before publishing a view. [The renderer](main/motion/plot.c) takes one snapshot per frame and sends 40-row RGB565 strips directly to the LCD. No LVGL task runs. The [component definition](main/CMakeLists.txt) selects this application. The upstream test menu sources remain for host checks.

## Build and test

With ESP-IDF 5.5.3 activated, run

```sh
git clone --single-branch --branch demo/motion-shake https://github.com/FoloToy/ai-passport.git motion-shake
cd motion-shake
./tools/validate.sh
```

Use `./tools/validate.sh --static` for host checks alone. The complete gate builds and verifies `build/FoloToy-AI-Passport-full.bin` without flashing. Writing a merged image at `0x0` can reset stored data. Read the [flash layout and data policy](docs/development/engineering/firmware-layout.md) first. Validate direction, response and recovery on the device.
