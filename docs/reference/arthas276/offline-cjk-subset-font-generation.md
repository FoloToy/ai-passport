<p align="right">
  <a href="offline-cjk-subset-font-generation.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# Offline CJK Subset Font Generation

A committed LVGL subset font is a generated artifact that is regenerated
only when the string inventory changes - for one card-based application,
when the card library changes. What the glyphs should be and which bitmap
format survives LVGL 9 are covered elsewhere: the generation procedure in
[LVGL Chinese Text: Integration and
Troubleshooting](../../development/engineering/lvgl-chinese-fonts.md), the
subset design and format pitfalls in [CJK Bitmap Font Subsets for LVGL
9](../shinku-chen/lvgl-cjk-font-subsets.md). This entry is narrower: how to
actually run the converter (`lv_font_conv`) on a machine that has node and
an npm cache but no bun, fully offline.

## The offline path: npx --no-install

`npx --no-install lv_font_conv ...` resolves the converter from the local
npm cache and never touches the network. A package that was installed once
is enough - no global install, no registry access, and no bunx.

## Spawning it from a script on Windows

When the generator launches the converter as a subprocess, on Windows the
obvious calls fail:

- Spawning `npx` directly fails (ENOENT, EINVAL on some setups): npm
  installs its shims as `.cmd` files, and `CreateProcess` cannot launch a
  `.cmd` file without a shell.
- Adding `shell: true` gets past the launch but corrupts the argument
  list - the converter's `--symbols` argument is one long string of CJK
  characters, and its trip through the shell's quoting and code page can
  mangle it, so the generated subset no longer matches the inventory.

The working recipe keeps the shell out and lets node do the launching.
Resolve npm's own entry script next to the running interpreter
(`node_modules/npm/bin/npx-cli.js`, relative to `process.execPath`) and
spawn `process.execPath npx-cli.js --no-install lv_font_conv ...`. POSIX
package-manager installs have no npx-cli.js next to node, so the fallback
is plain `npx` - still spawned without a shell.

One residual Windows caveat, guarded rather than fixed: npm's npx itself
starts the converter binary through cmd.exe, so the CJK argument still
leaves your control for one hop. The self-check below is what catches a
mangled subset - do not skip it on Windows.

## Output path hygiene

Pass a relative output path (`-o main/cheer_font.c` style) and run the
converter with the repository root as the working directory: the generated
header then records no absolute checkout path, and the committed file stays
byte-stable across checkouts.

## The self-check must verify coverage for real

"The converter printed the right number of glyphs" is not evidence. What
matters is that the generated font's cmap covers every character in the
bundled string literals, so the generator ends by running the repository's
own gate (`tools/check_glyphs.py`, the same invocation the static build
gate uses) and fails on its exit code. Generation and validation then
cannot drift apart. Remember the gate's limitation too - it checks the
union of all bundled fonts, so a per-file ASCII rule for chrome strings
stays necessary (see [LVGL CJK Text Layout and Label Pixel
Budgets](lvgl-cjk-text-layout-and-label-budgets.md)).

## Regenerate only when the inventory changes

The subset is derived from the card library, which is the single source of
truth for the glyph set; the generator parses it directly. Between changes
to that library, the generated file is treated like any other committed
source - regenerating it on a whim is how a clean tree starts differing
from CI for no reason.
