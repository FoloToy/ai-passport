<p align="right">
  <a href="README.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# Reference

This area holds reference material for AI Passport development that is not a
binding requirement: reusable development experience and archived application
playbooks. These are consulted when developing something new, not enforced as
rules. Reference is organized by contributing developer's GitHub username: under
each repository-relative `docs/reference/<username>/` folder, experience entries
are stored as flat files and application playbooks as subdirectories.

The engineering rules themselves live under
[`../development/`](../development/README.md); the collaboration conventions under
[`../contribution/`](../contribution/README.md).

## Contributors

### Shinku-Chen

**Experience entries:**

- [Audio Compression Trade-offs on ESP32-C3](shinku-chen/audio-compression-trade-offs.md) — how a voice-playback codec was chosen on limited flash (IMA-ADPCM vs Opus vs MP3), with measured capacity and decoder cost.
- [Post-Release Follow-up for the AI Passport Publishing Flow](shinku-chen/post-release-follow-up.md) — confirm the publish destination, include the data partition in a release, and the consent gates for the post-release tracks.
- [Display Refresh and Deep-sleep on ESP32-C3 (No PSRAM)](shinku-chen/display-refresh-and-deep-sleep.md) — direct panel refresh of a single image rect, RTC-GPIO deep-sleep wakeup, and the LVGL object-type misuse crash signature.
- [Shutting Down On-Board Peripherals Before Deep-Sleep](shinku-chen/deep-sleep-peripheral-power-off.md) — verified register shutdown, shared-bus ordering, terminal GPIO states, LCD deep-sleep holds, the `esp_codec_dev_close()` opened-state trap, and remaining hardware loads.
- [Idle Power Behind an Always-On BLE Link](shinku-chen/ble-active-idle-power.md) — DFS but no system light sleep while the link is up, counting only real traffic as activity, codec suspend and wake, and reconciling with the device's own frame counters.
- [Landscape Rotation and a Deep-sleep Key Wake](shinku-chen/landscape-rotation-and-deep-sleep-key-wake.md) — rotating a portrait panel to a 320 × 240 landscape screen through LVGL, why the corner mask must follow the logical resolution, and how an ADC-owned pin makes a low-level deep-sleep wake fire at sleep entry.
- [Idle Power Stages and Wake Guards](shinku-chen/idle-power-stages-and-wake-guards.md) — a key held through a deep-sleep boot being graded a long press and the release-following guard that fixes it, why automatic light sleep stretches countdowns built on `skip_unhandled_events` timers, and what stopping the radio really costs when a protocol keeps retrying.
- [Wall-clock Budgets for On-Device Game AI](shinku-chen/on-device-game-ai-wall-clock-budget.md) — why node-count limits misfire on this board (about 15k nodes per second), iterative deepening against a time budget, yielding to keep the idle task fed, and difficulty as a blunder rate.
- [Size Static Buffers from the Panel, and Verify the Release Artifact](shinku-chen/release-artifact-verification.md) — a 51 KB buffer mistake that left 8 KB of free heap, reading the startup log of the published merged image, and replacing a just-published release instead of shipping a follow-up.
- [Two-Device BLE Link Between AI Passport Boards (No PSRAM)](shinku-chen/two-device-ble-link.md) — symmetric peer discovery with an address tiebreak instead of host/join, measured link heap on a no-PSRAM part and its conflict with a static screenshot buffer, two hardware-only NimBLE GATT traps (missing `access_cb`, `EDONE` after a successful subscribe), NVS for RF calibration, and a stop-and-wait layer for turn-based play.
- [A Packed Asset Name Is a Contract Between the Packer and the Firmware](shinku-chen/asset-pack-name-contract.md) — a lookup the pack does not answer is a silent blank screen, why the placeholder pack hid the mismatch, the host test that compares packer names with the firmware's lookup literals, and the partition budget.
- [What Flashing a Merged Image Does to Stored Data](shinku-chen/merged-image-flashing-and-stored-data.md) — the merged image carries `0xFF` over NVS without reliably clearing it, and how to keep or clear stored data on purpose.
- [CJK Bitmap Font Subsets for LVGL 9](shinku-chen/lvgl-cjk-font-subsets.md) — building a purpose-built Chinese subset for a fixed screen: LVGL's cmap lookup semantics, PLAIN 4bpp packing, why `lv_font_conv` wrote corrupt bitmaps under current Node.js, whitespace glyphs such as U+3000, and self-verifying the generated C file pixel by pixel.
- [Packing a Visual Novel Into One Flash-Mapped Blob](shinku-chen/packed-visual-novel-data.md) — one little-endian pack read straight out of flash, stripping engine directives from the script at pack time, pre-cropped backgrounds and 1bpp-masked sprites, and traceable provenance.
- [Verifying a Ported Visual Novel's Story Graph](shinku-chen/visual-novel-story-graph-verification.md) — proving every chapter and scene is reachable, enumerating choice combinations to prove each ending, and the interaction rules that sit on top (fast-forward stops at choices; skip-chapter stops at an unreached choice).
- [Three-Key Reader Interaction on the AI Passport](shinku-chen/three-key-reader-interaction.md) — the button driver merges quick taps into a double click, hold-to-repeat needs a long-press threshold plus the release event, and lists must clamp at the ends instead of wrapping.
- [LVGL Font Format Traps and Glyph-Coverage Gates](shinku-chen/lvgl-font-format-and-glyph-coverage.md) — the `FORMAT0_FULL` crash on LVGL 9.6, the TINY plus SPARSE_TINY workaround for an arbitrary CJK subset, per-pixel readback of the emitted font, and a static coverage gate over the application's own strings.
- [Compositing Full-Screen Scenes Without PSRAM](shinku-chen/lossless-sprite-compositing-without-psram.md) — JPEG backgrounds decoded straight into the canvas while sprites and overlays use RGB565 plus a 4 bpp alpha mask cropped to the bounding box, with the measured pack split and composite cost.
- [Three-Key Input Semantics: Only Clicks and Long Presses Are User Intent](shinku-chen/three-key-input-event-semantics.md) — why a mode toggled by a long press died on its own release event, the press-timing constants, callback discipline in the shared timer task, and the activity-versus-waiting distinction for the idle timers.
- [Hands-Off Auto-Advance: Pace from the End of the Text](shinku-chen/hands-off-auto-advance-modes.md) — a fixed 700 ms dwell after the typewriter, surviving chapter transitions, stopping at decisions, and counting the mode as activity so an unattended run keeps the screen lit.
- [Capturing the Real Screen from the LVGL Flush Path](shinku-chen/lvgl-flush-path-frame-capture.md) — reusing the art canvas as the frame store, why `lv_snapshot` wipes a canvas-backed UI, holding the LVGL lock for the whole transfer, the debug-task stack a full re-render needs, and where to hook so the bytes are still LVGL-native.
- [Asset Packs: Make a Field Drift Fail Loudly](shinku-chen/asset-pack-field-drift.md) — a sprite-owner field the packer wrote and the reader never read, why count thresholds passed anyway, and the three habits that catch it (assert distributions, cross-dump one record from both sides, let the producer assert the invariant).
- [What "the Sprite Follows the Speaker" Costs](shinku-chen/speaker-driven-sprite-cost.md) — 3,444 of 11,777 dialogue steps draw a sprite, 5,837 full recomposites over the story, why the 84 KB clean-base cache does not fit without PSRAM, and the knobs worth trying in order.
- [Sizing the LVGL Pool and Proving CJK Glyph Coverage](shinku-chen/lvgl-pool-and-glyph-coverage.md) — size the pool for the worst page instead of the average (24 KB corrupts the UI, 56 KB works), the renamed LVGL 9 pool key, and why a data-generated CJK subset needs a gate that scans the sources too.
- [Answering `FAP_SCREENSHOT_V1` Without a Spare Frame Buffer](shinku-chen/fap-screenshot-without-frame-buffer.md) — the community publisher's serial protocol on a no-PSRAM board: two-pass capture over the art canvas instead of a 150 KB frame buffer, a driver fast path that turns a 56 s frame into 1.7 s, dropped 2048-byte chunks, log bytes interleaving with the payload, and where the USB-Serial-JTAG driver may be installed.
- [Deriving CJK Line Pitch from Font Metrics](shinku-chen/cjk-line-pitch-from-font-metrics.md) — why a generated 16 px CJK subset reports a 20 px line height, how the copied "em size minus 16" spacing overflowed a five-line dialogue box, and the static assert that keeps page layout and label box in agreement.
- [Cleaning a Ported Script Dataset Before It Reaches the Reader](shinku-chen/ported-script-text-cleanup.md) — inline layout directives and leaked translator memos inside a hand-edited dataset, the packer-side rules that remove them without touching dialogue, and the regression that keeps ordinary punctuation safe.
- [Shared Block Buffers Need One Owner](shinku-chen/shared-block-buffer-caches.md) — why per-stream caches over one shared decompression buffer decode the wrong stream from the second page on, why single-frame screenshots cannot see it, and the continuity tests that do.
- [Porting Games Whose Source Is a Linear Page Table](shinku-chen/linear-page-table-ports.md) — compiling a JavaScript branch configuration into verified data tables, packing pages and text as block streams, sorting the chapter list by page, and the duplicated-block loop and route-reachability checks to run before shipping.

- [Packing a Visual-Novel Script for a No-PSRAM Board](shinku-chen/vn-script-pack-budget-and-failure-modes.md) — a 5.06 MB script packed into 1.45 MB, why the chunk size is set by the largest free block (7.7 KB, not by the free heap), and three unrelated defects that all presented as "the story ends immediately" plus the boot self-check that named them.
- [A BLE Voice Uplink Where the Phone Does the Networking](shinku-chen/ble-voice-uplink-and-pairing.md) — keeping the board a pure BLE peripheral so no credential or Wi-Fi setup ever reaches it: NUS framing with magic re-sync, LE Secure Connections pairing with a 6-digit passkey, Opus at about 3 KB/s on a no-PSRAM part, metered audio flow, and a key-down-driven screen reaction with a bounded fallback.
- [When a Newer Toolchain Makes the Firmware Unbootable](shinku-chen/iram-dram-alias-and-toolchain-pitfall.md) — why IRAM code and DRAM data are the same SRAM on the ESP32-C3, how a 16-byte source change plus a newer compiler cost 4 KB of heap (`\.dram0\.dummy` is a mirror of the IRAM image), and the three numbers to compare before flashing.
- [An ADC Ladder Keypad Can Read a Long Press as Another Key](shinku-chen/adc-ladder-keypad-long-press-misread.md) — three keys on one ADC pin behind voltage windows, how a momentary contact break in a held key sweeps the voltage through another key's window and its watchers, the key-identity lock that fixes it, and the key-event black box that records the ADC millivolts behind every event.
- [Packing a Visual Novel into 8 MB with No PSRAM](shinku-chen/packing-a-visual-novel-into-8mb-no-psram.md) — a 5.26 MB image pack and a 1.43 MB script pack around a 7.7 KB largest free block: why the ROM's inflate did not fit, the 3 KB block ceilings and the compression ratio they cost, native-geometry packing, and two silent failures caused by fixed-size limits.

- [Galgame Reader Porting Lessons](shinku-chen/galgame-port-lessons.md) — the shared reader requirements, packing and banded-rendering capabilities, twelve defects that only surfaced on hardware (LVGL 9 label wrap modes, tjpgd's BGR output, `lv_image_set_src` resetting the object size, a root scrollbar from oversized bands, per-band buffers, stack-size and click-swallow traps), and the pre-release acceptance checklist across twelve visual-novel ports.
- [Porting the Newer Galgame Batch](shinku-chen/newer-galgame-port-lessons.md) — shared rules from eight late-2026 ports: pinned watch sources, immediate-advance key semantics, preview isolation, banded display budgets, separate permanent progress, opening-video downsampling, and source-graph reconciliation.
- [Network Audio Streaming and Memory Budgeting on AI Passport](shinku-chen/network-audio-streaming.md) — a bounded HTTP-to-ES8311 playback pipeline on the no-PSRAM ESP32-C3: streaming decode, I2S DMA sizing, the JSON and TLS peaks that actually crash it, and how to tell which memory budget ran out.
- [SoftAP Provisioning, DHCP, and Captive Portal on AI Passport](shinku-chen/softap-provisioning.md) — a provisioning hotspot with DHCP, captive-portal probing and a bounded HTTP form: what to release before Wi-Fi starts, how to cap every request length, and the failure signatures to check first.
**Application playbooks:**

- [Voice Keychain](shinku-chen/voice-keychain/README.md) — a sound-effects keychain that turns the AI Passport into a pocket audio player.
- [What to Eat Today](shinku-chen/eat-what/README.md) — a button-driven food roulette that turns the AI Passport into a "what should I eat?" spinner.
- [Connect Four](shinku-chen/connect-four/README.md) — a landscape 10 × 7 four-in-a-row game with three computer difficulty levels, a two-player mode, synthesized sound, and an idle deep sleep.
- [Asunabi](shinku-chen/asunabi/README.md) — a portrait visual-novel reader that carries a complete 30-chapter story, originally a Xiaomi Band quick app, with six save slots, chapter select, and auto-play.
- [Saya no Uta](shinku-chen/saya-no-uta/README.md) — a landscape visual-novel reader with 44 chapters, 4,078 dialogue lines and three endings, read fully offline with three keys.
- [ATRI Reader](shinku-chen/atri-reader/README.md) — a portrait visual-novel reader that plays the complete *ATRI -My Dear Moments-* story offline: 34 chapters, 1,069 scenes, 12,188 dialogue lines, speaker-driven full-body sprites and three endings.
- [Starry Sky Railroad and Shiro's Journey](shinku-chen/starry-sky-railroad/README.md) — a portrait visual-novel reader carrying a 39-chapter fan port offline, with per-speaker sprites and an automatic save on every scene.
- [Senren * Banka](shinku-chen/senren-banka/README.md) — a portrait visual novel reader that carries the whole game — story, backgrounds, sprites and event illustrations — on the device, with auto-read, fast-forward, chapter skipping and save slots.
- [Sanoba Witch](shinku-chen/sanoba-witch/README.md) — a portrait visual novel reader with 101 chapters, five routes and five endings, packed entirely into Flash.
- [Pocket Intercom](shinku-chen/intercom/README.md) — a phone-tethered AI intercom: hold OK to talk through a companion Android app, with the answer back on the device screen and in the phone, three buttons, and no network setup on the device itself.
- [anemoi](shinku-chen/port-anemoi/README.md) — a landscape reader for the common route of *anemoi*: 71 of 264 source scenes, layered body and face sprites, 30 save slots and an automatic slot.
- [Steins;Gate](shinku-chen/port-steins/README.md) — a landscape reader carrying the complete *Steins;Gate* script, backgrounds, sprites and event CGs offline.
- [Steins;Gate 0](shinku-chen/port-steins0/README.md) — a landscape reader for *Steins;Gate 0* with 104 chapter entries, six endings and a versioned 34-byte unlock blob.
- [CLANNAD](shinku-chen/port-clannad/README.md) — a landscape reader for the 212-scene, 195-chapter *CLANNAD* build, with per-speaker faces and a panel flush to the bottom edge.
- [Summer Pockets REFLECTION BLUE](shinku-chen/port-summer/README.md) — a landscape reader for 422 scenes and 81,040 lines of *Summer Pockets REFLECTION BLUE*, with 14 routes and 136 CG groups.
- [Mahou Shojo no Majo Saiban](shinku-chen/port-manosaba/README.md) — a landscape reader whose pack carries source engine commands: a C virtual machine runs 90,243 commands of *Mahou Shojo no Majo Saiban*.
- [PARQUET](shinku-chen/port-parquet/README.md) — a landscape reader for *PARQUET* built on a two-band canvas, with chapter auto-continue and content de-duplicated sprites.
- [NianNiang Love Story](shinku-chen/port-nianniang/README.md) — the portrait 240x320 reader for *NianNiang Love Story*: 13 scenes, four endings and four independent render bands.
- [Galgame Master](shinku-chen/port-galgod/README.md) — a landscape reader for *Galgame Master* with its own reader layer, a strip canvas pivot fix and content-based sprite de-duplication.
- [eden*](shinku-chen/port-eden/README.md) — a landscape reader for *eden\** that fills the panel with one scaled image instead of bands, because the device gives no large contiguous heap.
- [Stella of the End](shinku-chen/port-stella/README.md) — a landscape reader for the 21-chapter *Stella of the End*, the tightest partition of the batch at 99.20%.
- [Paper no Mahou Tsukai](shinku-chen/port-paper/README.md) — a landscape reader for *Paper no Mahou Tsukai* with a fixed BGR-to-RGB565 path and a runtime CG cover ratio.
- [Tenshi☆Sousou RE-BOOT!](shinku-chen/tsxx-reboot/README.md) — a portrait reader with 61,436 script pages, six heroine routes and fifteen endings, driven by the original flag-gated branch system.
- [Shinuyakata](shinku-chen/shinuyakata/README.md) — a silent portrait reader with 198 runtime pages, 17,409 text records and 56 CG groups, preserving unresolved source nodes rather than inventing content.
- [Café Stella and the Reaper's Butterflies](shinku-chen/cafestella/README.md) — a landscape reader with 923 story nodes, seven endings, five after stories, complete audio and OP video, packed into three 224×42 bands.
- [Maitetsu · Niiroku Route](shinku-chen/maitetsu/README.md) — a landscape reader for the four Niiroku chapters, with 35 CGs, preview-only gallery runs and the complete 283.88-second title theme.
- [9-nine- Kokoiro](shinku-chen/nine-kokoiro/README.md) — a landscape reader with 17 chapters, two loop-gated endings, 30 manual saves and a separate permanent-progress record.
- [9-nine- Sorairo](shinku-chen/nine-sorairo/README.md) — a landscape reader with 21 chapters, 22 CG groups and a gallery opening that plays from the local pack without clearing the story.
- [9-nine- Haruiro](shinku-chen/nine-haruiro/README.md) — a landscape reader with 15 chapters, 13 choices and two endings, reconciled line by line against the source graph.
- [9-nine- Yukiiro](shinku-chen/nine-yukiiro/README.md) — a landscape reader with 23 chapters, 47 choice nodes and two endings, keeping chapter previews out of permanent progress.

### PhoenixZHC

**Experience entries:**

- [Network Audio Streaming and Memory Budgeting on AI Passport](phoenixzhc/network-audio-streaming-and-memory.md) — bounded HTTP audio streaming, ES8311/I2S ownership, and joint memory budgeting for decoding, JSON, DMA, and LVGL.
- [SoftAP Provisioning and Resource Budgets on AI Passport](phoenixzhc/softap-provisioning-and-resource-budget.md) — DHCP state, captive-portal compatibility, bounded forms and uploads, and no-PSRAM resource planning.
- [AI Passport BLE Xbox Controller and Keyboard Integration Lessons](phoenixzhc/ble-xbox-keyboard.md) — BLE transport limits, advertisement merging, Xbox bonding, keyboard passkeys, HID media-report state, and disconnection/reconnection validation.

### Y2Lin

**Experience entries:**

- [Implementing the FAP_SCREENSHOT_V1 Serial Screenshot Protocol](y2lin/serial-screenshot-protocol.md) — install the USB-serial-JTAG driver first, substring-match the command, snapshot into a statically reserved full-screen buffer, chunk payload writes to the tx ring buffer, and mute logs during the binary window.
- [Sound-Meter UI: Smoothing, Anchors, and Stray Blocks](y2lin/meter-ui-smoothing-and-layout.md) — an asymmetric EMA for live readouts, creation-time anchors for mascot animations, the usual suspects behind stray screen blocks, and LVGL pool exhaustion as a white-screen cause.

### sunny0826

**Application playbooks:**

- [Offline Pokédex](sunny0826/offline-pokedex/README.md) — a fully offline Pokédex that embeds all 1,025 Pokémon, their sprites, and cries in the firmware.

### starsms007

**Experience entries:**

- [LVGL Memory Pool Budgeting on ESP32-C3 (No PSRAM)](starsms007/lvgl-pool-budget-without-psram.md) — log `lv_mem_monitor()` from boot, read the margin from `maxused` rather than `free`, sample long enough to separate a peak from a leak, and recognize pool exhaustion as a frozen half-drawn frame rather than a crash.

**Application playbooks:**

- [Faraway](starsms007/faraway/README.md) — a travel journal for an orange cat: send it out for 15 seconds to 12 hours, collect 24 postcards and 24 keepsakes, unlock four mini-games, and watch seven weather layers drift by.
### Noah-1106

**Application playbooks:**

- [Xiaonuo Jianlu (Voice Notes & Lists)](noah-1106/xiaonuo-jianlu/README.md) — hold-to-talk AI notes organized by a self-hosted hub, a stacked-card list UI, offline capture with on-device playback, BLUFI + mDNS zero-config setup, and a work-domain watchdog.

### Raymond-Fan

**Application playbooks:**

- [Tricky Pinyin](raymond-fan/pinyin-quiz/README.md) — a 48-question pinyin drill that keeps only the sounds beginners get wrong, with distractors that reproduce real mistakes and a review book that clears a question only after it is answered right.

### Jiaqingrun

**Experience entries:**

- [Keeping a Persistent World Alive on a Three-Key Handheld](jiaqingrun/persistent-world-simulation-on-a-handheld.md) — tick-length-derived growth, soft tech-driven capacity, and four anti-snowball mechanisms that stop recurring swarms from repeatedly resetting a world.
- [Live Overlays, Redraws and Audio on a No-FPU Handheld](jiaqingrun/live-overlays-and-audio-on-a-handheld.md) — why a full-screen opacity animation stalls the board, a 16 kHz soft-wave audio path, a glyph-coverage gate, and a header that survives billion-scale numbers.
- [A Rotated Full-Screen Map Page on a 240 × 320 Handheld](jiaqingrun/rotated-full-screen-map-page.md) — rotating a map by transposing the writer's index instead of the pixels, the LVGL 9 image-property ordering trap, and why animated overlays over a full-screen image froze the board instead of crashing it.
- [Grid Rows for Entities That May Not Exist Yet](jiaqingrun/grid-rows-for-optional-entities.md) — a species grid that rebooted on page entry whenever a hybrid had not appeared yet, the create-once guard that fixes drawing, hiding and selection together, and why absent is not the same state as hidden.

**Application archives:**

- [Dust of Worlds — God Simulator](jiaqingrun/dust-of-worlds/README.md) — a god-view world simulator where six species and four hybrids evolve on their own across five pages, three fixed rulers, prayers and wonders, and the player only intervenes with disasters and blessings.

### arthas276

**Experience entries:**

- [LVGL CJK Text Layout and Label Pixel Budgets](arthas276/lvgl-cjk-text-layout-and-label-budgets.md) — LVGL breaks CJK lines between any two glyphs with no line-start rule, a label's pixel budget must be derived from the neighbours sharing its rows, and the union-of-fonts glyph gate needs a per-file ASCII rule for subset chrome fonts.
- [Device-Test Storage Images](arthas276/device-test-storage-images.md) — build a whole NVS partition image and flash it at the partition offset so a device test starts in a late state (one draw short of a milestone, muted, out-of-range), plus the serial-port discipline around it.
- [Offline CJK Subset Font Generation](arthas276/offline-cjk-subset-font-generation.md) — regenerating a committed LVGL subset font without bun: npx from the npm cache driven through node's own npx-cli.js, a relative output path, and a coverage self-check.
- [A Web Companion Link over Web Bluetooth and Web Serial](arthas276/web-companion-link-ble-serial.md) — on the tested Windows 11 build a web page cannot start BLE pairing (pair in the system settings first; a failed attempt can jam the pairing service), the 5-second user-activation window in front of `requestDevice()`/`requestPort()`, NimBLE logging pairing-complete when encryption is restored, serial DTR/RTS resetting the board when a port closes, GitHub Pages as the home for the companion page, and the user data a merged image can wipe.

**Application playbooks:**

- [Pocket Password Card](arthas276/pocket-password-card/README.md) — an offline derived-password card: one fixed 8 × 10 grid from a 128-bit seed, sites as row + column + length + mode, masked 8-second reveals, PIN values that never appear on the printable card, on-device seed migration with a CRC-8 checksum, and a v1.3 computer link (Web Serial and Web Bluetooth) with a printable wallet card (a title, the grid and an optional checksum footer - no site list, no seed) and a night-blue look.
- [CHEER Pocket Praise Spirit](arthas276/cheer/README.md) — a fully offline praise-card companion: 224 hand-written cards in nine scenes drawn from a no-repeat bag, an 11-row scene picker, favorites, a six-stage lantern with seven glow tiers beyond it, a mute switch, and count/scene/favorites/mute persisted in NVS.

### jakegu10086

**Application playbooks:**

- [Pocket Physics Quiz](jakegu10086/physics-quiz/README.md) — a 60-question offline physics drill that draws ten random questions per round, checks each answer instantly with a one-line explanation, and scores the round by accuracy.

### lewangdev

**Experience entries:**

- [Drawing games and animations directly into RGB565 buffers](lewangdev/direct-rgb565-games.md) — bypass LVGL for moving scenes, reuse rows after DMA completion, and measure frame times on the device.
- [Using the gyroscope and accelerometer in games](lewangdev/motion-input-games.md) — calibrate a comfortable grip, animate a turn, stabilize steering and detect a single shake.

## Adding an experience entry

Each release may produce **one or more** reusable, post-release learnings; each is
added as its own entry (with the release tag or commit as context). Follow the
repository language rule: keep the default `.md` path in English and the paired
`.zh_CN.md` in Simplified Chinese, aligned in the same change.

An entry is a single `.md` file (with its `.zh_CN.md` peer) stored flat under
`docs/reference/<username>/` and named after the entry's content summary in
lowercase-kebab-case (e.g. `audio-compression-trade-offs.md`), describing the
topic rather than an opaque timestamp. Each entry is routed before submission:
general, upstream-benefiting experience goes to the upstream
`FoloToy/ai-passport` as a PR; fork-specific customization stays in the fork per
[`docs/fork-guide.md`](../fork-guide.md).

## Archiving an application

When an application is published, archive it under the repository-relative
`docs/reference/<username>/<app-name>/`
with an AI-generated bilingual functional summary (`README.md` / `.zh_CN.md`) and
optionally a how-to guide. The archive is **text-only** — record the cover image
by file name and format only, and do not store the firmware `.bin`. The `plays-archive`
skill drives the archive and its convention. Add the application to this index
and its Simplified Chinese peer in the same change.

## Related

- Repository overview and demo branches: [`../README.md`](../README.md)
