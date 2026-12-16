<p align="right">
  <a href="README.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# CHEER Pocket Praise Spirit

A pocket praise spirit you wear: press OK and it hands you one warm, specific praise card with a soft chime. Fully offline - no network, no account - and the praise is written for things you actually did today. Every card feeds a little paper lantern that glows brighter as you collect.

## Publish information

- **Title**: CHEER Pocket Praise Spirit (published in the community library under its Chinese title, recorded in the [Simplified Chinese peer](README.zh_CN.md))
- **Community listing**: <https://ai-passport.folotoy.cn/plays/?slug=cheer>
- **Published description**:

  Turn your AI Passport into a pocket praise spirit: a little companion that only praises you - and praises you specifically. Fully offline, no setup: press OK and it hands you a warm praise card with a soft chime.

  The praise is written with care: 224 cards across nine scenes - DAILY, WORK, STUDY, BRAVE, NIGHT OWL, OUT & ABOUT, plus three newcomers: CARE for low days and sick days, FIT for exercise, SAY for speaking up - in the vein of "you ate three proper meals today, well done" or "you took your medicine on time: not cool, but reliable": no slogans, only things you actually did today. The praise bag draws without replacement - no repeats until the whole bag empties, and never the same card twice across a reshuffle. Hold OK to pick a scene: only NIGHT OWL cards tonight, or everything at once - your call, and it remembers.

  Every card feeds the little paper lantern bottom-left: six stages from a faint ember to a radiant glow, and the draw chime transposes brighter with each stage; a stage-up plays a small fanfare. Past the top stage the road goes on: at 480, 640, 800, 1000, 1250, 1600 and 2000 cards the lantern takes a new light - moon white, sakura, lake blue, star violet, dawn, comet, aurora - a rising scale plays, and the top line shows how far the next light still is. Hold OK while browsing history to keep a beloved card in the FAVS page - every 10 saved cards earns a little celebration. In a meeting or a class, hold UP to mute the spirit; hold UP again and it answers with one chime. Your count, scene, favorites and mute all survive reboots. After a long workday, reach over and press it.

  If it works for you, tap the heart; tell me what to add next in the comments.

## What it does

- **224 hand-written cards, nine scenes**: DAILY / WORK / STUDY / BRAVE (31 each) and NIGHT OWL / OUT & ABOUT / CARE (low days and sick days) / FIT (exercise) / SAY (speaking up) (20 each; the last three are new in v1.4). Cards praise concrete acts, not slogans.
- **Praise bag**: drawn without replacement - no card repeats until the bag empties, and a reshuffle never deals the same card twice in a row; a picked scene draws from its own bag under the same rules.
- **Scene picker** (hold OK): an 11-row overlay (ALL, the nine scenes, FAVS); the choice is stored in NVS and tags the title row.
- **Favorites** (v1.3): hold OK while browsing history; the FAVS page replays up to 32 saved cards, and every 10 saved cards plays a small celebration.
- **Growth**: six lantern stages at 0/10/30/80/160/320 collected cards; the draw chime transposes up with each stage; a stage-up plays a five-note fanfare.
- **Glow tiers** (v1.4): past the top stage, at 480 / 640 / 800 / 1000 / 1250 / 1600 / 2000 lifetime cards the lantern takes a new light in turn (MOON, SAKURA, LAKE, STAR, DAWN, COMET, AURORA); each tier-up plays a rising scale, and the status line shows the tier and the distance to the next one.
- **Mute switch** (v1.4): hold UP on the card screen; draws and celebrations stay silent, the status line reads MUTED, and the state survives reboots.
- **History and battery**: UP/DOWN browses the latest 20 cards (silent, no count change); battery percentage and cell voltage sit top-right, refreshed about every 30 s and instantly on every draw.
- **Persistence and power**: lifetime count, scene, favorites and mute live in NVS (the deck reshuffles fresh each boot); 10 s idle dims the backlight, about 60 s idle enters deep sleep, any key wakes it in about a second.

## Interaction

Three keys only: OK draws and confirms, UP/DOWN browse history and move in the picker, holding OK opens the scene picker (card screen) or favorites the card in view (history), holding UP toggles mute. One screen: CHEER title with scene tag top-left, battery top-right, a status line under the title (key hints, MUTED, or the glow tier), the praise card in the middle with its category chip, and the glowing paper lantern bottom-left beside the progress lines. Sounds are soft chimes and chords from a Q15 wavetable synth - no setup at all.

## Release information

- **Current version**: v1.4 (community revision 8488, approved 2026-12-15 00:26 Beijing time by the machine review).
- **Previous public version**: v1.3 (community revision 5945, approved 2026-11-18 00:37 Beijing time); first published 2026-10-25.
- **Firmware artifact**: `CHEER-1.4-c771b62e.bin`, 1,063,728 bytes (merged image) - release metadata only; binaries are not stored in the archive.

## Source

- Repository: `arthas276/ai-passport`, branch `feature/cheer` (<https://github.com/arthas276/ai-passport/tree/feature/cheer>); the v1.4 release commit is `2c164a1`.

## Cover

- Cover recorded as `cover.png` (PNG, 1152 × 1536, 3:4) - publish metadata only, the archive is text-only.

## Verification record

Device-tested on 2026-12-14/15 with a build from the same v1.4 sources, four rounds, each confirmed visually by the owner:

1. Fresh state: the first screen, draws, the three new scenes drawing only their own card ranges, the 11-row picker, mute on/off, history browsing.
2. A storage image emulating a v1.3 device (479 cards, scene OUT, three saved favorites): the first draw crossed into the first glow tier (the log showed `glow tier 0 (MOON) at praise 480`), and the old favorites still pointed at the same cards.
3. A muted storage image with an out-of-range scene value: boot log `CHEER ready (praise 320, audio 1, mute 1)`; the scene fell back to ALL, a draw stayed silent, mute survived deep sleep, unmuting logged `mute off`.
4. A 2000-card image: boot log `praise 2000`; the final AURORA tier shown, SAY cards drawn, favorites with CARE / FIT / SAY chips (visually confirmed; only the boot log was captured - the USB link dropped afterwards).

The published image itself was verified on 2026-12-15: `CHEER-1.4-c771b62e.bin` (byte-identical to the merged image of the release build archive) was flashed as a segmented flash and booted clean from a fresh state - boot log `App version: 2c164a1`, `CHEER ready (praise 0, audio 1, mute 0)`, no error lines - and the owner confirmed the first screen, draws, the 11-row picker with the three new scenes, mute on/off and history browsing.

Not verified on hardware: the intermediate glow tiers SAKURA through COMET and the five-digit progress line (host tests only).
