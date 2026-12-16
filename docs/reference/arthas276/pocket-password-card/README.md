<p align="right">
  <a href="README.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# Pocket Password Card

An offline derived-password card: the device keeps one fixed 8 × 10 character
grid derived from a 128-bit seed, and every site is just a position on that
grid. No password is ever stored, nothing goes online, and the same seed
rebuilds the identical card on any unit.

## Publish information

- **Title**: Pocket Password Card (published in the community library under its
  Chinese title, recorded in the [Simplified Chinese peer](README.zh_CN.md))
- **Community listing**: <https://ai-passport.folotoy.cn/plays/?slug=community-008b1882>
- **Current version**: v1.3 (firmware is revision 8290, approved on
  2026-12-12; revision 8398, approved on 2026-12-14, corrected one sentence of the
  published description - firmware, features and instructions unchanged)
- **Previous public version**: v1.2 (revision 5814)
- **Published description**:

  Pocket password card: a 128-bit seed generated on first boot derives a fixed
  8x10 character grid. Every site stores only row + column + length + mode, and
  its password is re-derived from the same card stream on demand - no password
  is ever stored, nothing goes online, and the same seed rebuilds the identical
  card on any unit. Passwords stay masked by default; OK reveals for 8 seconds
  then re-masks, and any other key masks instantly. Site names are typed on a
  three-key wheel. Sites can be deleted and edited (long-press UP deletes,
  long-press DOWN edits, both on the password screen); passwords run 4-16
  characters; a PIN mode derives 4-6 pure digits, and PIN values never appear on
  the printable wallet card; the seed carries
  a CRC-8 checksum and can be typed into a replacement unit. A 55-character
  unambiguous alphabet gives ~46 bit (8 chars) to ~92 bit (16 chars) of in-card
  entropy - shoulder-surfing and casual-flip protection, not a password manager.

  New in v1.3 - computer link: a new "computer link" page in settings takes a
  USB cable and a Bluetooth connection at the same time, so on a computer you
  plug in the USB cable and open the page in Chrome or Edge (or run the bundled
  script) to list, add, edit and delete sites, export and restore backups, and
  generate a print-ready wallet card; phones and computers can also connect
  over Bluetooth. Changing the seed requires a CRC check and an OK press on the
  device; the Bluetooth connection must be encrypted before it accepts writes
  or subscriptions, so an unpaired device cannot listen in; closing the page
  stops the link. Backup files carry the seed in plaintext - keep them safe; a
  full flash erase clears the seed and the sites, so export a backup before
  updating the firmware. Unreadable data is no longer wiped automatically but
  rebuilt after confirmation. New night-blue look. Existing v1.0/v1.2 data
  migrates automatically and every old password derives bit-identically. 12 s
  backlight dim, 60 s deep sleep, wake on any key.

  If it works for you, tap the heart; tell me what to add next in the comments.

## What it does

- **One card, derived not stored**: first boot generates a 128-bit seed with
  `esp_fill_random`; `xoshiro128**` expands it into a fixed 8 × 10 grid over a
  55-character unambiguous alphabet (no 0/O/o, 1/l/I/i). The seed lives in one
  NVS blob on the device; it leaves the device in plaintext only when the user
  explicitly exports a backup.
- **A site is row + column + length + mode** (13 bytes): the password is the
  run of that many cells starting at that position on the 80-cell stream,
  wrapping past the end. 4-16 characters for standard passwords.
- **PIN mode** (v1.2): 4-6 digits from a domain-separated stream keyed by the
  same seed, the site position and a "PIN1" tag - rebuildable on any unit;
  PIN values are never printed on the card.
- **Masked by default**: OK reveals for 8 seconds with a shrinking countdown
  bar, then re-masks itself; any other key masks instantly.
- **Site management** (v1.2): long-press UP on the password screen deletes the
  site through a double-confirm; long-press DOWN reopens the wizard prefilled
  for in-place editing. Both gestures are stated in on-screen hint lines.
- **Migration without a host tool** (v1.2): the seed view shows the 32 hex
  characters plus a CRC-8 checksum; settings offers on-device seed entry on a
  0-9 a-f typing wheel with a live counter and candidate checksum, so a
  single-character typo shows up as a checksum mismatch instead of silently
  producing a different valid card.
- **Store v2 with automatic v1.0 migration**: the 440-byte blob (mode byte per
  site) converts a 408-byte v1.0 blob in one pure, host-tested step on load and
  self-heals the flash copy; v1.0 passwords derive bit-identically.
- **Computer link** (v1.3): a "computer link" page in settings keeps the device
  awake and offers two channels at once - "cable connect" over Web Serial (USB
  cable, no pairing) and "Bluetooth connect" over Web Bluetooth (encrypted
  link, pairings stored on the device, up to 3 remembered with the oldest
  replaced when full). The companion web page and a command-line tool can both
  list, add, edit and delete sites, export and restore backups, and generate a
  printable wallet card; writes and subscriptions are accepted only on an
  encrypted link, and closing the page stops the link.
- **Printable wallet card** (v1.3): the page (a `CARD` command) and the
  command-line tool both emit a self-contained print-ready card in
  business-card size (85.60 × 54.00 mm); its content is only a title, the
  8 × 10 character grid (column headers A-J, row numbers 1-8) and an optional
  checksum footer (two CRC-8 digits of the seed) - no site list and no seed on
  the card; PIN values never appear on it (a v1.2 design carried over).
- **Night-blue color scheme** (v1.3): the interface switched to a night-blue
  look.
- **Idle policy**: 12 s backlight dim, 60 s deep sleep with button wake and the
  repo key-guard anti-accidental-press contract.

## Interaction

Three keys only: UP/DOWN move and accelerate (hold to repeat), OK confirms;
long-press OK is a consistent per-screen back. Eleven screens: the card grid
(column headers A-J, row numbers 1-8, cursor row highlighted), the site list
(with a fixed add-site row), the password screen (masked/revealed), a five-step
add/edit wizard (mode, row, column, length, name typing wheel), settings
(regenerate card, view seed, restore seed, clear sites, help, computer link),
one confirm screen (shared by regenerate, clear, delete, restore and rebuild),
seed view, seed entry, a first-boot help overlay, the computer link page, and a
storage-unavailable page. Every screen footer states the current gestures.

The v1.3 computer link adds a page in settings (the device stays awake while
it is open; any key leaves) together with a companion web page
(`pwcard_ble.html`, <https://arthas276.github.io/ai-passport/pwcard_ble.html>)
and a command-line tool:

- The web page opens in Chrome or Edge (on phones, only Android Chrome); if
  the address does not open, download `pwcard_ble.html` from the `tools/`
  folder of the source repository and open the file in the browser. The page
  lists, adds, edits and deletes sites, exports and restores backups, and
  generates a print-ready wallet card.
- Cable connect: plug in the USB cable on the computer, click the button, and
  pick the device's serial port in the browser dialog - no pairing needed.
- Bluetooth on Windows: pairing cannot be started from the web page - pair
  PWCARD-LINK in the system Bluetooth settings first, then click "Bluetooth
  connect" in the page and confirm with "already paired, continue" to pick the
  device. Do not click that button before pairing: it will not connect and can
  leave Windows pairing out of order for a while (on a computer the USB cable
  is the simpler route).
- Bluetooth on Android: when the subscription is refused, the page shows a
  "waiting for pairing" hint and retries the subscription about once a second,
  for up to 20 seconds, writing nothing to the device meanwhile; accept the
  pairing prompt if the system shows one (not verified on a real Android
  device).
- The device remembers paired devices, up to 3 (the oldest pairing is replaced
  when full); a full flash erase clears the pairings - remove PWCARD-LINK from
  the system's Bluetooth list and pair again.
- Command line: `tools/pwcard_tool.py` needs Python 3 and pyserial, e.g.
  `python pwcard_tool.py --port COM3 list`, with the computer link page open
  on the device first.
- Backup files carry the seed in plaintext - keep them safe; a full flash
  erase clears the seed and the sites, so export a backup before updating the
  firmware.

## Source

- Repository: `arthas276/ai-passport`, branch `feature/pwcard`
  (<https://github.com/arthas276/ai-passport/tree/feature/pwcard>); the v1.3
  release commit is `1165677`.
- Companion web page: <https://arthas276.github.io/ai-passport/pwcard_ble.html>
  (the page's source file is `tools/pwcard_ble.html` on the `feature/pwcard`
  branch; the root of the `gh-pages` branch holds a copy named
  `pwcard_ble.html`, which is what Pages serves); command-line tool
  `tools/pwcard_tool.py` (Python 3 + pyserial).

## Cover

- Cover recorded as `cover.png` (PNG, 1152 × 1536, 3:4) — publish metadata only,
  the archive is text-only.
