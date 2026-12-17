<p align="right">
  <a href="motion-input-games.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# Using the gyroscope and accelerometer in games

## Check the hardware edition first

AI Passport currently comes in two hardware editions.

| Edition | Built-in sensors | Game controls |
| --- | --- | --- |
| **Motion** | QMI8658A with a three-axis gyroscope and a three-axis accelerometer | Use turns, tilts and shakes after verifying the readings. |
| **Standard** | No built-in gyroscope or accelerometer | Use physical buttons. If supporting both editions, provide a button alternative for motion controls. |

**If you cannot read the QMI8658A over I²C, you cannot develop, test or enable
gameplay that requires the built-in gyroscope on that device.** Before enabling
motion controls, check the chip ID and confirm that the sensors you need keep
producing fresh, valid samples.

An `ESP_OK` result from [`bsp_i2c_scan()`](../../../components/bsp/src/bsp_i2c.c)
only means the scan completed. A single failed read cannot identify a Standard
device either. On a known Motion device, check the bus and driver initialization
first. Until readings recover, offer button controls or tell the player that
this game requires a Motion device with a working sensor.

## Choose a signal for the game

Tilt the device to the right, hold it there, then bring it back. The gyroscope
responds during the turn. Once you hold still, angular velocity falls close to
zero while gravity still projects differently onto the sensor axes. Choose the
signal based on what the game should do during that hold.

| What the player sees | Signal on Motion | Controls or behavior on Standard |
| --- | --- | --- |
| The aircraft banks in [Rotor Meadow][pose] or the dragon turns in [Skybond][dragon] | Gravity sustains the pose. Angular velocity adds a brief swing. | Hover or flap as usual. Buttons control menus and combat. |
| The runner stays in the right lane in [Skyrail Dash][lane] | Accelerometer tilt with separate thresholds for entering and leaving a lane | UP and DOWN steer. OK handles obstacles. |
| A shake makes the courier stumble or fall in [Windbell Village][shake] | A short burst of acceleration changes or angular velocity peaks | Hold OK to demonstrate a fall. |

All four linked game projects add their own `bsp_motion` driver. Upstream
`db2ac58` provides the shared I²C API and omits this driver. The example
boards' hardware revisions were not recorded. Verify axes and thresholds
on the target device.

## Check that the data is fresh

1. **Share the bus.** Call `bsp_i2c_init()` during startup. On success, attach
   the device to `bsp_i2c_bus()` alongside the codec and fuel gauge. Manage
   only the sensor handle during probing and recovery. Keep addresses in the
   application's `bsp_pins.h`. See the [shared bus API](../../../components/bsp/include/bsp_i2c.h).
2. **Identify before configuring.** The [six-axis driver][imu] tries 7-bit
   addresses `0x6A` and `0x6B`. After an ACK, read `WHO_AM_I` at `0x00`.
   On known hardware, require the expected value `0x05` before reset and
   configuration. Neither an ACK nor this ID identifies a board revision.
   See the [QST datasheet][qst] for ranges, sensitivities and the sample counter.
3. **Detect a conversion during a read.** Read the 24-bit sample counter.
   Skip repeats. Read 12 contiguous bytes of signed little-endian acceleration
   and angular velocity, then read the counter again. If it changed, retry
   once. Discard startup samples with all three gyro axes at `INT16_MIN`.
   Use outputs only on success. Measure intervals with a local monotonic
   clock in milliseconds. Use the sensor counter to check freshness and coherence.
4. **Keep I²C out of the render loop.** The [menu worker][worker] normally
   polls about every 25 ms and overwrites a one-element queue. The renderer
   peeks without waiting and checks the menu session ID and sample age.
   Recalibrate on each entry and after screen wake. Return zero offsets when
   a pose is older than 300 ms. Send one-shot actions such as a fall
   to the input event queue so the next quiet sample cannot overwrite them.

The chip can still draw power when polling stops. Before deep sleep, stop
sampling, finish pending transactions and suspend the sensor and other shared
peripherals. After `bsp_i2c_prepare_deep_sleep()`, leave the bus alone until reboot.

## Make the aircraft respond and settle

The [Rotor Meadow 2.2.0 filter][pose] uses ±4 g and ±512 °/s ranges with
8192 counts per g and 64 counts per °/s. Rescale thresholds if the ranges
change. Here `a` and `w` use native sensor axes. Apply the orientation once.

| Display orientation | Screen right, up, out | Bank input when the right edge dips |
| --- | --- | --- |
| Portrait | `Y, X, −Z` | `−aY − center` where `center` is the trimmed mean of `−aY` |
| Clockwise landscape, original top on the right | `X, −Y, −Z` | `nX − aX` where `n` is mean acceleration at rest |

- **Learn a steady grip.** Require six consecutive samples with acceleration
  magnitude in 6800–9600 counts and absolute angular velocity at most 14 °/s
  on each axis. From the second sample, each acceleration axis must stay
  within 450 counts of its running mean. Average each gyro axis to estimate
  its bias. Restart the count on movement. A single OK press can disturb
  the first reading.
- **Separate sustained tilt from the impulse.** Use `nX − aX` for the held
  bank, omitting it when acceleration magnitude is implausible. Subtract
  gyro bias before projecting the rate onto the grip's roll axis with
  `(wy × nZ − wz × nY) / 8192`. Subtract deadbands of 240 counts and 3 °/s
  respectively, returning zero inside each band. A flick moves the plane
  without accumulating gyro error while it sits still.
- **Bound the animation.** For roll, double the acceleration remaining after
  the deadband and add one quarter of the remaining rate, both in raw counts.
  The sum gives the damped spring a target in units of 1/256 degree. Advance at most 90 ms per update in steps of at most 12 ms. Limit
  roll, pitch and yaw offsets to ±22°, ±13° and ±16°. These are visual
  offsets. Buttons still drive menu selection and combat.

### Replay a turn on a computer

Save the following as `replay.c` at the root of the linked Rotor Meadow
revision. It calls the game's filter with a constant Y-axis bias of 2 °/s,
a quick turn and then a held tilt.

```c
#include <stdio.h>
#include "menu_motion.h"

static MenuMotionFilter filter;

static void feed(int count, int ax, int az, int wy)
{
    int16_t a[3] = {ax, 0, az}, w[3] = {0, wy, 0};
    for (int i = 0; i < count; ++i) {
        MenuPose p = menu_motion_sample(&filter, filter.last_ms + 25, a, w);
        if (i == 0 || i == count - 1)
            printf("%u ms   ready=%d   roll=%d\n",
                   (unsigned)filter.last_ms, filter.ready, p.roll);
    }
}

int main(void)
{
    feed(6, 0, -8192, 128);
    feed(4, 0, -8192, 128 - 19200);
    feed(24, 0, -8192, 128);
    feed(24, -2700, -7735, 128);
    feed(24, 0, -8192, 128);
    return 0;
}
```

```sh
cc -std=c11 -Imain replay.c main/menu_motion.c -o replay
./replay
```

| Simulated time | Input phase | Displayed roll |
| --- | --- | ---: |
| 150 ms | Six stationary samples, calibrated | 0° |
| 250 ms | Four samples of angular velocity, unchanged acceleration | 16° |
| 850 ms | Angular velocity back at bias | 0° |
| 1450 ms | Held tilt, angular velocity still at bias | 19° |
| 2050 ms | Original grip restored | 0° |

This deterministic trace checks bias, rebound and sustained tilt. Times start
with the first simulated sampling interval and exclude chip startup, bus
latency and display refresh.

## Detect a lane change and a shake differently

**Hold a lane.** The [Skyrail Dash driver][accel] enables only the
accelerometer and zeroes the gyro output. The [link check][link] requires
three consecutive fresh samples of plausible magnitude at most 80 ms apart.
Once the link is live, [calibrate the grip][lane] for each countdown.

- Freeze the countdown. Collect at least eight samples spanning at least
  224 ms. Keep the lateral spread within 700 counts. Skip one outlier,
  restart the window on a second, then discard one minimum and one maximum
  before averaging the accepted samples.
- Enter a side lane at an offset of 1700 counts from center and return
  within 860. Raw and filtered readings must agree on the same new direction
  twice in a row. At +1200 the runner stays centered if coming from center
  and stays right if coming from the right.
- If calibration has not finished after 4 s at start or resume, or the sensor produces no fresh samples for
  500 ms during a motion countdown or run, [pause and switch to buttons][control].
  On recovery, let the player decide when to switch back.

**One fall per shake.** [Windbell Village][shake] subtracts a slowly adjusting
gravity estimate. After a 300 ms settling period, look for two qualifying
samples within 90 ms. One shake can supply both. A sample qualifies if any
axis has an absolute acceleration residual of at least 2800 counts or an
absolute turn rate of at least 120 °/s. A stumble can escalate into a fall
within 260 ms of the first qualifying sample. After a fall, require 350 ms
of quiet before accepting another shake. A gap over 125 ms restarts the
gravity estimate and settling period.

## Test failure modes separately

- **Host replay.** Run `bash tests/motion/run.sh` from the root of each linked
  Skyrail Dash and Windbell Village checkout. Check repeated timestamps,
  conversions during reads, lane boundaries, isolated spikes and sustained
  shaking. Synthetic inputs cover software behavior only.
- **Device feel.** Record firmware commit, board revision and orientation.
  Try a flat grip and a nearly upright one. Press to enter, settle, tilt right,
  hold, return and flick. Check for reversed controls, drift or false triggers.
  Revisit the page and wake the screen to check recalibration.
- **Recovery and compatibility.** Play audio and refresh battery readings while
  timing frames. Count fresh samples, duplicates, retries across conversions
  and bus errors separately. Simulate an outage and recovery in a test driver.
  If supporting both editions, finish a button-only run on Standard. See
  [game demo to device acceptance](../../development/engineering/game-demo-to-device-acceptance.md).

[qst]: https://www.qstcorp.com/upload/pdf/202301/13-52-25%20QMI8658A%20Datasheet%20Rev%20A.pdf
[imu]: https://github.com/lewangdev/rotor-meadow/blob/a3602000c77a21b3d576c24f6eebbc1ee9f1164d/components/bsp/src/bsp_motion.c#L36-L138
[pose]: https://github.com/lewangdev/rotor-meadow/blob/a3602000c77a21b3d576c24f6eebbc1ee9f1164d/main/menu_motion.c#L13-L73
[worker]: https://github.com/lewangdev/rotor-meadow/blob/a3602000c77a21b3d576c24f6eebbc1ee9f1164d/main/menu_motion.c#L85-L176
[dragon]: https://github.com/lewangdev/skybond/blob/caff9cd493a4f819bce553d9c88b5cf549245d79/main/world.c#L352-L369
[accel]: https://github.com/lewangdev/skyrail-dash/blob/1250bfe6eb08cdfe67b00e171012204751149d87/components/bsp/src/bsp_motion.c#L60-L154
[link]: https://github.com/lewangdev/skyrail-dash/blob/1250bfe6eb08cdfe67b00e171012204751149d87/main/motion_link.h#L6-L39
[lane]: https://github.com/lewangdev/skyrail-dash/blob/1250bfe6eb08cdfe67b00e171012204751149d87/main/tilt.c#L3-L113
[control]: https://github.com/lewangdev/skyrail-dash/blob/1250bfe6eb08cdfe67b00e171012204751149d87/main/game.c#L73-L96
[shake]: https://github.com/lewangdev/windbell-village/blob/81f4bb1b70826768da89c2dd55b56132286e4de8/main/village.c#L6-L63
