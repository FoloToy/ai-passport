<p align="right">
  <a href="lvgl-cjk-text-layout-and-label-budgets.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# LVGL CJK Text Layout and Label Pixel Budgets

Collected from a 240 × 320 portrait application whose body text is
Simplified Chinese on a generated 28 px subset font and whose chrome
(status line, hints, battery readout) is Montserrat 14. Three separate
defects before the release were all horizontal-budget failures, and all
three are catchable on the host, without hardware. Line *pitch* budgets are
covered elsewhere - see [Deriving CJK Line Pitch from Font
Metrics](../shinku-chen/cjk-line-pitch-from-font-metrics.md) - and LVGL's
label long-mode traps are collected in [Galgame Reader Porting
Lessons](../shinku-chen/galgame-port-lessons.md); this entry is about the
horizontal budget: how many glyphs a fixed-width label holds, who owns the
pixels next to it, and which font actually has the glyph.

## LVGL wraps CJK at the glyph level, with no line-start rule

LVGL can break a CJK line between any two glyphs; there is no kinsoku
(line-start prohibition) rule. An 186 px label carrying a 28 px glyph
advance holds exactly 6 glyphs per line (6 × 28 = 168 ≤ 186 < 196); the
7th glyph wraps, whatever it is - so a line can open with a fullwidth
comma or a closing quote, and on screen that reads as broken punctuation.
In the earlier 164-card release, 20 of the 164 cards actually wrapped that
way.

The fix has three parts:

- **The data carries the breaks.** A card text either carries explicit
  line breaks (3..6 glyphs on each line, at most 3 lines) or has none, in
  which case the wrap simulation below applies; no text exceeds 18
  glyphs.
- **A host test simulates the wrap.** For texts without explicit breaks
  the test models LVGL's rule - 6 glyphs per line - and rejects any
  wrapped line that would start with closing punctuation (a table of code
  points: U+FF0C, U+3002, U+3001, U+300D, U+300F, U+FF09, U+FF01, U+FF1F,
  U+FF1A, U+FF1B, U+2026, U+2014); it caps 3 lines / 18 glyphs in total
  and requires at least 3 glyphs on the last line, so no orphan line of
  one or two glyphs slips through.
- **Static asserts tie the column count to the label.**
  `COLS × advance ≤ label width < (COLS + 1) × advance` in the shared
  header: widening the label without the column count, or changing the
  font size, breaks the build instead of silently changing the wrap.

The test and the constants live next to the data they guard: the library
header (`main/cheer_cards.h`) owns the column count, label width and
advance, and the library test (`tests/test_cheer_cards.c`) owns the wrap
simulation over the whole library.

## A label's pixel budget is derived from its neighbours

The status line shared its screen rows with a right-aligned voltage label.
An old test comment claimed a 228 px budget for that row; the measured
budget was at most about 134 px with no gap before the voltage column
while the status label was centred (long lines ran into the voltage
readout), and 169 px after moving it to the left edge of the screen with
a 4 px gap to the voltage column. The comment was never
re-derived, and it was wrong in the direction that puts text where it does
not belong.

Rules that made the budget testable:

- **Freeze the font's advance widths into a table.** A frozen table
  holds Montserrat 14's per-character `adv_w` values (in 1/16 px) copied
  from the LVGL font source, so the host can measure any chrome string
  exactly (`tests/cheer_montserrat14_width.h`).
- **Derive the budget, do not state it.** The neighbour's widest producible
  string (a full `<d>.<dd>V` voltage, enumerated digit by digit) floored to
  whole pixels marks where its column starts; subtract the label's own x
  offset and the gap. Floor for the neighbour - an over-estimate would push
  its left edge right and overstate the budget - and ceil for the checked
  string - an under-estimate would pass a line one pixel too wide.
- **Check every string the module can produce, not a sample.** The status
  text is formatted by a pure module (`main/cheer_status.c`), so the test
  enumerates the format boundaries (each stage and glow-tier floor, each
  digit rollover) and every view, and asserts each result's pixel width
  against the derived budget.
- **A failure is a text or a layout change** - shorten the string or
  re-anchor the labels; never widen the budget to make the test pass.

## The glyph gate checks the union of fonts; a label uses one

The chrome font is a subset: Montserrat 14 ships a few non-ASCII glyphs
(the degree sign U+00B0, the bullet U+2022) but not all of them. A progress
line reading `PRAISE n · MAX` once shipped with the middle dot U+00B7,
which Montserrat 14 lacks, and it rendered as a placeholder box on the
device.

The repository's static glyph gate (`tools/check_glyphs.py`) checks string
literals against the **union** of all bundled fonts' cmaps - a limitation
the [engineering guide](../../development/engineering/lvgl-chinese-fonts.md)
states explicitly. A character present in *any* bundled font passes the
gate even when the widget's own font lacks it.

The complement is a per-file rule: a host test rejects every non-ASCII
byte - and every `\uXXXX` escape, which would smuggle a code point past a
byte check - in the string literals of the sources that draw chrome labels
(`tests/test_cheer_ui_ascii.py`). The scope is deliberate: the full UI and
status sources are checked, while in `main.c` only the literals passed to
the hint setter are checked, so Chinese log strings and Chinese comments
stay allowed. A negative case asserts the middle-dot literal is reported
with its line, so the scanner cannot silently match nothing.
