<p align="right">
  <a href="device-test-storage-images.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# Device-Test Storage Images

A device test sometimes needs a device that has already been used for
months: milestone logic that triggers at 480 collected cards, behavior
past 2000, a mute flag set weeks ago. Pressing a button that many times is
not a test setup. Building a whole NVS partition image and flashing it at
the partition's offset starts the device in any stored state within one
flash. Collected during a release device test that ran four rounds this
way - including one draw short of the first glow tier, a muted device, and
a value out of range.

## Build the image with the ESP-IDF generator

`nvs_partition_gen.py generate <csv> <out.bin> <size>` turns a small CSV
into a complete partition image. The CSV starts with the
`key,type,encoding,value` header, the next row declares the namespace
(type `namespace`), and every further row is one key with its type,
encoding and value. Match the encodings to what the firmware actually
reads (integers, strings, blobs), and generate at the exact size of the
target partition. Keep the CSV next to the test notes: it is the readable
definition of "device state".

## Flash it at the partition offset, and know what it replaces

Writing the generated image at the NVS partition's offset replaces the
stored state without touching the application. Two properties of that
operation matter:

- **It replaces every namespace in the partition**, including data that
  other applications on the device have stored there. On a device that
  carries more than one app's data, get the owner's agreement and take a
  backup first.
- **An application-only flash keeps existing data** - that is the
  counterpart operation for tests that must start from the device's real
  state. What each flashing operation does to stored data (merged image
  written whole from 0x0, segmented flash, one component image at its own
  offset) is recorded in [What Flashing a Merged Image Does to Stored
  Data](../shinku-chen/merged-image-flashing-and-stored-data.md).

States worth building instead of pressing: one draw short of a milestone
(479 of 480) so the very first press crosses it; the mute flag already
set; a value the firmware trusts but never expects (an out-of-range scene
index) to prove the fallback path on real hardware. Mirror the firmware's
storage format exactly - the point is that the boot after the flash
behaves like a device that has been in use for months.

## Serial discipline around the flash

- **Capture the boot log with a retry-open loop.** A hard reset
  re-enumerates the USB port, and an already-running capture stops
  receiving while still looking healthy - "no log lines" is not evidence
  of a quiet boot. Open, wait through the reset window, and if no lines
  arrive, close and reopen until they do. The re-enumeration fact itself
  is recorded in [Idle Power Behind an Always-On BLE
  Link](../shinku-chen/ble-active-idle-power.md).
- **Open the port with DTR and RTS low.** Serial libraries assert DTR and
  RTS by default, and on this board an asserted pair resets it when the
  port closes - the capture would then start from a boot you did not mean
  to trigger. Drop both lines before opening and keep them low.
- **Wait for the wake window.** The application deep-sleeps after about
  60 s idle and its USB port disappears with it. A flasher that waits for
  the port to reappear and writes inside the wake window (any key wakes
  the board for another idle period) does not fight the sleep.

The helper scripts this round used (a CSV builder, a flasher wrapper, a
boot-log capture) live outside the repository; the durable lesson is the
sequence - build state, flash storage, capture the boot inside the wake
window - not the code.
