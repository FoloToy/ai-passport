<p align="right">
  <a href="web-companion-link-ble-serial.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# A Web Companion Link over Web Bluetooth and Web Serial

Captured while building the computer-link feature of the **Pocket Password
Card** v1.3: one companion web page drives the device over two channels, Web
Serial on the desk and Web Bluetooth away from it. The measurements below were
taken between 2026-12-10 and 2026-12-13, and the lessons generalize to any AI
Passport application that wants a browser page (plus a small script) to act as
its host tool.

> **Verification status.** Measured on Windows 11 (build 29716, MediaTek RZ616
> adapter, driver 1.927.0.202) with Chromium-based browsers against an
> ESP32-C3 + NimBLE peripheral (Nordic UART service) - one machine only;
> other Windows versions and Bluetooth adapters are **not** verified. The
> NimBLE findings come from device logs and from reading the ESP-IDF 5.5.3 and
> Chromium sources cited below. The Android side of the web page (waiting for
> the system pairing) is **not** verified on a real device - none was
> available.

## A web page cannot start BLE pairing on Windows (measured on build 29716)

**Symptom.** Measured on one Windows machine only - Windows 11 Insider
Preview build 29716 with a MediaTek RZ616 adapter (driver 1.927.0.202); other
Windows versions and adapters are **not** verified, and the requirement
document itself words it as "some Windows versions cannot start pairing from a
web page". On that machine, connecting from the page to an unpaired device
links up and then stalls for about 30 seconds: the device logs
`enc change status=7` followed by `disconnect handle=1 reason=533`, and the
page fails
in `startNotifications()` with `NetworkError: Authentication failed`.
Reproduced twice from a clean state (2026-12-10 and 2026-12-11). The Windows
event log shows `Microsoft-Windows-DeviceAssociationService` event 3508
("Device Association Failed - Initialize Association", error `0x80640012`) and
the device-initiated security request being refused (`BTHUSB` event 37). The
side effect is worse: after such a failed attempt the Windows pairing service
jams - pairing from the system settings then also fails, asking to
reconnect the device; toggling Bluetooth does not help, and a non-admin
shell cannot restart the service. One overnight recovery was observed (evening
of 2026-12-11 to 12:25 on 2026-12-12, no reboot), so never let the page
connect to an unpaired device on Windows while testing.

**Cause.** `status=7` is `BLE_HS_ENOTCONN`: the pairing procedure never
completed and the connection dropped in the middle of it (NimBLE `ble_sm.c`,
`ble_sm_connection_broken`). It is not an SMP timeout (the timeout code is
13), and which side gave up first during those 30 seconds was not determined -
do not assert it. The refusal itself is not a missed consent dialog: Windows
rejects the pairing at the association layer, which is what event 3508
records. After the February - March 2026 updates, event 3508 is also a widely
reported general Windows problem (the elevenforum thread
"OneCore-DeviceAssociationService after KB5079473"); the same error is
reported on other devices too, so it is not something specific to this
firmware.

**What we did.** The working flow is to pair once in the system Bluetooth
settings first (add device -> Bluetooth -> pick the device; about 1 second, no
dialog; the device logs `enc change status=0 encrypted=1`, Windows logs BTHUSB
event 8 and DeviceAssociationService event 2500). Afterwards the page connects
with one click and the link re-encrypts with the saved pairing (verified
2026-12-11 08:42 and 2026-12-12 12:25). The page is designed around this: on
Windows its Bluetooth button only opens an in-page hint bar with a
`ms-settings:bluetooth` link, a second button on the bar ("already paired,
continue") calls `requestDevice()` directly, and a failure is never retried
automatically; on a desktop the cable (Web Serial) is the first choice; on
non-Windows platforms (including Android) the page shows a waiting hint and
retries the subscription about once a second for up to 20 seconds, writing
nothing to the device meanwhile. The device side matches: the notify
characteristic demands an encrypted link (the CCCD write carries the ENC flag)
and the encryption state is re-checked before every notification, so a
subscription from an unpaired host is refused at the ATT layer - "subscribing
triggers pairing" does not work, the host must initiate pairing. The device
therefore never initiates pairing itself (Windows refuses such requests and
pops a failed wizard), and pairings are stored in NVS, at most 3 with the
oldest evicted when full. When the device loses its pairing records (a full
flash erase or an NVS rebuild) while the system still lists it, a page
connection logs `connect status=19` followed immediately by
`disconnect handle=1 reason=531`: the system drops the link on the spot, the device
resumes advertising at once and never enters a pairing flow (measured twice
on the release image, 2026-12-13 22:43). Windows does not drop the stale
entry by itself - remove the device in the system Bluetooth settings and pair
again (after removal, pairing succeeded on the first try). One honest gap:
in this situation the page log says only "disconnected", with no reason
given; the log should state the cause directly (the link was dropped right
after connecting, most likely because the device forgot the pairing) - a
known improvement point.

**How to tell.** A healthy Windows pairing shows
`enc change status=0 encrypted=1` on the device plus BTHUSB 8 and
DeviceAssociationService 2500 in the Windows event log; a web-initiated
attempt on the earlier builds shows `enc change status=7` followed by
`disconnect handle=1 reason=533`, plus event 3508. On the release image a
web-initiated unpaired connection takes a different shape: the system
connects, subscribes to Service Changed and drops the link itself about
5 seconds later, with no `enc change` in between (see the three follow-up
observations on the release image below).

### Three follow-up observations on the release image

- **The error text is not unique.** Earlier builds reported
  `NetworkError: Authentication failed`; on 2026-12-13 the release image
  reported `NetworkError: GATT Error: Not paired.`
  The page does not branch on the error name - everything except "not
  supported" is handled as waiting-for-pairing, so both texts get the
  guidance.
- **A single unpaired attempt (2026-12-13 22:50).** The system connected,
  subscribed to Service Changed and disconnected by itself after 5 seconds
  (`disconnect handle=1 reason=531`); no SMP flow ran on the device, and 25 seconds
  later pairing in the system settings succeeded - this one attempt did not
  jam the pairing service. It is a single observation: earlier builds and
  sessions did show the 30-second stall and the jammed pairing service, so
  the rule stands - do not use the page to connect to an unpaired device on
  Windows while testing, and the on-page reminder stays.
- **First connect right after pairing.** The page sat at "connecting" for
  about 69 seconds and connected only after a refresh (2026-12-13, observed
  once, cause not determined). Improvement direction: give the connect flow
  a timeout and a message.

## The browser's user gesture lasts only 5 seconds

**Symptom (a scenario the rule predicts, not one we observed).** Two users
click the same button; one gets the permission chooser, the other is refused
with `SecurityError: Must be handling a user gesture to show a permission
request.`

**Cause.** Chromium's transient user activation expires after 5 seconds
(`third_party/blink/public/common/frame/user_activation_state.h`,
`kActivationLifespan = base::Seconds(5)`). Both `Bluetooth::requestDevice` and
`Serial::requestPort` check it (`modules/bluetooth/bluetooth.cc`,
`modules/serial/serial.cc`, through `LocalFrame::HasTransientUserActivation`),
and `window.confirm()` / `alert()` do not extend the window. Measured on
Chromium 152 (2026-12-12): calling `requestDevice()` 6.5 seconds after the
click is refused, while a second real click 8 seconds later opens the chooser
normally.

**What we did.** The first version put a `window.confirm()` second
confirmation in front of the call, so every user who read the dialog longer
than 5 seconds failed deterministically. The page now confirms in two in-page
steps: the second button calls `requestDevice()` directly inside its own click
handler with nothing `await`ed in front of it. The rule: never put a modal
dialog before `requestDevice()` / `requestPort()`.

**How to tell.** Stub-DOM behavior tests cannot see this - the version with
`window.confirm()` passes them too (the page's suite has 414 assertions).
What catches it now is a source-level assertion added later: the page source
must not contain `confirm(`. Even so, exercise the real flow once in a real
engine: click, wait longer than 5 seconds, and check whether the chooser
still opens (it will not).

## NimBLE reports pairing complete when encryption is restored too

**Symptom.** After waking from sleep and reconnecting, the device logs
`pairing complete status=0` again - easy to misread as "the bond was not
persisted and the devices paired once more".

**Cause.** In the ESP-IDF 5.5.3 NimBLE stack, restoring encryption with saved
keys has `ble_sm.c`'s `ble_sm_process_result` call
`ble_gap_pairing_complete_event` first (that is the
`BLE_GAP_EVENT_PAIRING_COMPLETE` you see), then `ble_gap_enc_event` (with
`security_restored`), and then `ble_gatts_bonding_restored` restores the
subscriptions, triggering `BLE_GAP_EVENT_SUBSCRIBE` with reason=3 (RESTORE).

**What we did.** Persist bonds with `CONFIG_BT_NIMBLE_NVS_PERSIST=y` (the
pairings live in the NVS namespace `nimble_bond`); sleep-wake is a restart,
and connections after wake take the restore path (measured passing). Also mind
the host task stack: after one full Windows pairing session the NimBLE host
task (4096 bytes) was left with 900 bytes at the minimum, at log level INFO -
do not grow anything on the host task.

**How to tell.** A restore logs, in order, `pairing complete status=0` ->
`enc change status=0 encrypted=1 bonded=1` -> `subscribe ... reason=3` (two
lines), with GAP's `connect status=0` printing about 120 ms later (the
callback runs after Read Remote Version); there are no reason=1 subscription
writes and no repeat-pairing line (measured 2026-12-12 12:46). Seeing only
`pairing complete status=0` reads like a lost bond plus a fresh pairing -
read the whole sequence.

## Serial control lines reset the board on Windows

**Symptom.** Closing the serial port reboots the board, so a page or script
that "just connects and disconnects" also interrupts the session running on
the device. Opening the port itself showed no reset (Chromium raises both
lines at the same time when it opens).

**Cause.** Chromium's Windows serial backend
(`services/device/serial/serial_io_handler_win.cc`) asserts DTR and RTS in the
same `SetCommState` call when the port opens, and `SetControlSignals` changes
DTR before RTS; one `setSignals()` lowering both lines therefore passes
through a state with DTR low and RTS high, and the ESP32-C3 auto-reset circuit
pulls EN exactly at that combination. pyserial on Windows behaves the same
way: it opens with default DTR/RTS, so the board resets when the port closes.

**What we did.** Open the port with
`{ baudRate, dataTerminalReady: false, requestToSend: false }`; on close,
lower `requestToSend` first, then `dataTerminalReady`, then close the port.
With pyserial, set both lines to `False` before opening. Carry one design
constraint along with this: the board's USB log and the link answers share one
serial port, so log lines interleave with protocol traffic and a host tool
must ignore non-protocol lines.

**How to tell.** Watch the device across a port open and close: a freshly
printed boot banner in the middle of a session means the control lines reset
it.

## Where to host the companion page

**Symptom.** The page must load in any browser, but several obvious static
hosts fail in ways that look like a network problem rather than a hosting
decision.

**Cause.** Measured on 2026-12-12 from the developer's own network:
`raw.githack.com` times out; `raw.githubusercontent.com` and jsDelivr are
reachable but serve `.html` as `text/plain` with
`X-Content-Type-Options: nosniff`, so the browser displays the source instead
of running the page.

**What we did.** GitHub Pages on the fork: push a `gh-pages` branch holding
the page and a `.nojekyll` file, and Pages came up after the first push (one
observation, on this fork). The git transport itself (`github.com:443`) was
intermittent while `api.github.com` stayed reachable, so pushes ran with
background retries and every publish operation wrote its receipt to a file.

**How to tell.** Open the hosted URL and check that the page actually runs
(buttons render, no source text on screen); if only the source appears, the
host is serving the wrong content type.

## Flashing a merged image can wipe user data

**Symptom.** In the one observed full-image write (2026-12-12 19:00), the
merged `full.bin` flashed from 0x0 left the device booting like a factory
unit: seed, sites and Bluetooth pairings all gone. The upstream entry
[What Flashing a Merged Image Does to Stored Data](../shinku-chen/merged-image-flashing-and-stored-data.md)
already describes the mechanism and words it carefully: a merged image *may*
wipe stored data, and a full-image write must not be treated as an erase.

**Cause.** The merged image covers 0x0-0x12CFCF (1,232,848 bytes) and
includes the NVS partition at 0x9000, so the write replaces the whole
partition. Only one such write is on record (2026-12-12 19:00). Only
segmented flashing (bootloader, partition table and application each at its
own address) preserves stored data.

**What we did.** The release notes say "export a backup before upgrading" -
this sentence belongs in the notes whenever a merged image is the distribution
artifact. The companion page itself only warns that backups carry the seed in
plaintext; it does not ask for an export before upgrading. What this entry
adds on top of the upstream entry is the device side failing safe in two
ways: a missing storage namespace (a factory unit or a freshly flashed one)
is treated as first boot instead of reporting "storage unavailable", and when
stored data cannot be read the device stops at the "storage unavailable" page
and rebuilds only after the user presses OK - it never wipes automatically.

**How to tell.** Flash the merged image on a test device and read the boot
log: the first-boot seed line plus the ready line with `sites=0` is the wipe
showing itself.

## Release image verification

The release image `PwCard-1.3-1165677.bin` (1,232,848 bytes, sha256
`4c49d3413b7e13f7cce1f24ecfe8ec5e41e5c3a6d342701d2f53bffe98819ac4`), flashed
from 0x0 onto a real device and checked on 2026-12-12 and 2026-12-13:

- 12-12 19:00:11 - first boot after the full-image flash:
  `App version: 1165677`, then the first-boot line (a new card seed was
  generated), then `pwcard v1.3`, then the ready line with `sites=0`; no
  error lines.
- 12-12 19:02:17 - empty storage: `LIST 0`; adding a site (`FIRST PW 1 A 8`)
  succeeded and re-listing shows 1 entry; all 3 checks passed.
- 12-12 19:02:58 - v1.0 data carried over (3 sites): boot after migration
  logs `sites=3`; no error lines. 19:12:54 - the migrated data checked
  against the host-side reference implementation: list, card and export all
  match; all 3 checks passed (the migrated sites are all password mode).
- 12-12 19:13-19:15 - raw stage: with the link page open, a 96-byte overlong
  line with a delete command tucked at its end reports "line too long" once
  and the smuggled delete is not executed; with the page closed, a delete
  command gets no answer at all; after re-entering, the sites are unchanged.
  All 3 checks passed.
- 12-12 19:16:54 - old-name data (leading spaces, repeated inner spaces,
  empty names): after boot the names are canonicalized (trimmed, inner runs
  collapsed) and the empty-name sites are kept as-is; delete and export work.
  All 4 checks passed.
- 12-13 21:52:03 - leftover records (old records a v1.2 deletion left in free
  slots): the list shows only the 4 valid sites, and card and export match;
  all 3 checks passed.
- 12-13 21:52:55 - unreadable data: the boot log reports storage unavailable
  (`ESP_ERR_INVALID_STATE`) and entering the storage page to wait for a
  rebuild; the device stops at the storage-unavailable page and does not wipe
  automatically. 22:07:01 - after the user confirms with a short OK press:
  rebuild, new seed generated, storage rebuilt and continuing as first boot,
  then the help page. 22:07:19 - the link page opens with an empty list and
  adding sites works; all 3 checks passed.
- 12-13 22:41:06 - restoring a backup exported before the flash: the confirm
  page auto-cancels after 60 seconds without a key press (six times in a
  row); after OK the device answered with the restore-completed line - 8/8
  sites, seed applied.
- 12-13 22:43:14 and 22:43:21 - connecting from the page while the device has
  forgotten the pairing but the system still lists it: the device logs
  `connect status=19` followed immediately by `disconnect handle=1 reason=531` (the
  system drops the link on the spot), resumes advertising right away and
  never enters a pairing flow; the page log shows only "disconnected" lines
  (the hint-bar text stays visible).
- 12-13 22:45:45-46 - after the old entry is deleted by hand, pairing in the
  system settings succeeds (`pairing complete status=0`,
  `enc change status=0 encrypted=1 bonded=1`), so the two rejected
  connections above did not jam the pairing service.
- 12-13 22:45:46-22:46:55 - right after that pairing, the page's first
  connect sits at "connecting" for about 69 seconds with no progress (the
  device-side link is kept by Windows the whole time, with no page activity);
  refreshing the page drops the connection.
- 12-13 22:46:57 - the second connect after the refresh succeeds within
  2 seconds over the restore path (`pairing complete` ->
  `enc change ... bonded=1` -> `subscribe handle=8 reason=3`); the site
  list is fine.
- 12-13 22:50:07-12 - a single "continue while unpaired" attempt: the system
  connects, subscribes to Service Changed and disconnects by itself 5 seconds
  later (`disconnect handle=1 reason=531`); no SMP flow runs on the device (no
  `enc change status=7`, no 30-second stall). The page log reports the
  subscription refusal (link not encrypted) with
  `NetworkError: GATT Error: Not paired.` plus pairing guidance, and no
  "connection failed" line.
- 12-13 22:50:37-38 - 25 seconds later, pairing in the system settings
  succeeds (`repeat pairing, old bond delete rc=0` ->
  `pairing complete status=0`), so this unpaired attempt did not jam the
  pairing service.

Still unverified: an Android real device (none available); Windows versions
and adapters other than the test machine; pairing restore after deep-sleep
wake on this release image (verified on a build from the same sources at
2026-12-12 12:46, not redone here); visual checks such as the wizard mode
page and the color scheme, left to user feedback.

## Generalization for the next release

- Let the OS own pairing on Windows: never drive the pairing of an unpaired
  device from the page; show a hint bar with an explicit "already paired,
  continue" step, and make Web Serial the first choice on the desktop.
- Keep `requestDevice()` / `requestPort()` immediately behind a real click -
  no modal dialog in front, nothing `await`ed - and click the real flow once
  in a real engine; stub-DOM behavior tests cannot see activation expiry, so
  back them with a source-level assertion (no `confirm(` in front of the
  call).
- Do not read a NimBLE pairing-complete event as "a pairing happened";
  separate restore from re-pairing with the log sequence (`bonded=1`,
  subscribe reason=3), and keep additions to the host task small (900 bytes
  were left of 4096).
- Treat DTR/RTS as reset lines next to an auto-reset circuit: open serial
  ports with both lines deasserted (with pyserial, set both to `False` before
  opening) and lower them in a safe order before closing, in Web Serial and
  pyserial alike.
- Host browser-facing pages on GitHub Pages (a branch with `.nojekyll`); raw
  file CDNs serve `.html` as `text/plain` and the page will not run.
- Whenever the distribution artifact is a merged image, write "export a backup
  before upgrading" into the release notes, and make the device fail safe: a
  missing namespace means first boot, and a rebuild happens only after
  confirmation.
