# Luma+ modifications to libctrpf

This is a fork of CTRPluginFramework (libctrpf) for Luma+, based on
upstream commit df021d0 (`git describe`: 0.8.0-50-gdf021d0).
The upstream license (`LICENSE.txt`, Copyright The Pixellizer Group)
is kept unchanged; this file lists what Luma+ changed, as required to
keep modifications identifiable. Modified source files also carry a
`// Luma+ modification:` marker at the top or next to the change.
Distribution must stay free of charge (license condition 1), and the
license text must be retained in source copies (condition 3).

## 1. Japanese menu UI strings

Menu, tool, search, hex-editor, Action Replay, message-box and
file-picker strings were translated to Japanese (UTF-8 literals,
drawn with the console's shared system font; no font is bundled).
Kept in English on purpose:

- `Powered by CTRPluginFramework` / `Copyright (c) The Pixellizer Group`
  (copyright notice, marked DO NOT REMOVE upstream)
- Button names (`Select`, `Start`, `A`, `B`, ...), `Hex`, `8Bits` etc.
- Folder/file names that are part of the on-disk format or existing
  user data: `Guide/`, `Dumps/`, `Search/`, `CTRPFData.bin`, `AR.temp`,
  screenshot file prefix
- AR code-editor display strings for code types (`if ...`, `data += ...`)
  and other low-level technical labels
- The default `PluginMenu` name is now `チート`

## 2. UTF-8 rendering in the ASCII-font path

`Renderer::DrawString` (6x10 Linux font) used to draw every byte of a
UTF-8 sequence as a separate glyph, garbling Japanese text in OSD
notifications, combo boxes, form labels, buttons and the cheat-file
path display. Non-ASCII UTF-8 sequences are now drawn with the shared
system font (same glyph cache as `DrawSysString`), shifted up 3px to
center on the 10px line. ASCII rendering is unchanged.
`Renderer::LinuxFontSize` and non-sysfont `Button` width measurement
now use glyph advances instead of byte counts so Japanese labels stay
centered.

## 3. Cheat txt lookup order

`Initialize()` in `pluginInit.cpp` now picks the first existing file:

1. `/チート/<TitleID>.txt` (Luma+ Japanese folder)
2. `/cheats/<TitleID>.txt` (legacy)
3. `cheats.txt` in the working directory
   (`ActionReplay/<TitleID>/cheats.txt` for a default plugin)

Previously (3) won over (2), so a leftover
`/luma/plugins/ActionReplay/<TitleID>/cheats.txt` silently shadowed
`/cheats/<TitleID>.txt`. If none exists, `/チート/` is created and new
codes are saved to `/チート/<TitleID>.txt`. Edits are always saved
back to the file that was loaded. Saving also creates the parent
folder if it was deleted after loading.

## 4. UTF-8 BOM tolerance

A UTF-8 BOM at the start of a cheat txt no longer makes the first
cheat/folder disappear (`ARCodeLoader.cpp`). BOM-less UTF-8 is still
the recommended encoding; Shift_JIS / UTF-16 are not converted.
`Ltrim`/`Rtrim` now cast to `unsigned char` before `std::isspace`
(plain `char` is negative for UTF-8 bytes, which was undefined).

## 5. Plugin data follows the plugin's own location

`InitFS()` in `pluginInit.cpp` used to hard-code
`/luma/plugins/ActionReplay/<TitleID>/` as the working directory for
a default plugin. It now derives the directory from the plugin path
reported by the loader (`PLGLDR__GetPluginPath`), so a default plugin
in `/Luma+/プラグイン/` keeps its data (`CTRPFData.bin`, `AR.temp`,
backgrounds, menu sounds) under
`/Luma+/プラグイン/ActionReplay/<TitleID>/`. Background/sound lookup
(`Preferences::LoadBackgrounds`, `SoundEngineImpl`) uses the same
derived directory (`Preferences::ActionReplayDir`), falling back to
the legacy path if the loader reports no path. Paths are UTF-8 and
converted to UTF-16 by `FSPath`, so Japanese folders work; the loader
(CFW side) must report the path as UTF-8.

Note: `user_param.bin` and `.swap` are managed by the CFW loader, not
by libctrpf; nothing here references them.

## 6. Per-game cheat folder (plugin 1.1.0)

`Initialize()` in `pluginInit.cpp` now also ensures a per-game folder
`/チート/<game title name> <TitleID>/` exists when the plugin starts
in a game (e.g. `/チート/マリオカート7 0004000000030600/`), so a cheat
txt can simply be dropped in there. The title name is read from the
game's SMDH (ExeFS `icon`, via the savedata-and-content archive;
SD, then game card, then NAND), Japanese first, then English, then
any other language; characters FAT cannot store are replaced with
`_`, line breaks become spaces, and the name is capped at 48 UTF-16
units. If the name cannot be obtained the folder is just
`/チート/<TitleID>/`. An existing folder whose name already ends with
` <TitleID>` is reused as-is, so renaming the folder does not create
a second one. All of this is best-effort: any failure falls back to
the previous behaviour and never stops the plugin.

Lookup order is now:

1. txt inside `/チート/<game title name> <TitleID>/`
   (`cheats.txt` first, otherwise the first `.txt` in name order)
2. `/チート/<TitleID>.txt`
3. `/cheats/<TitleID>.txt` (legacy)
4. `cheats.txt` in the working directory

If no cheat file exists anywhere, a Japanese how-to template is
written as the per-game folder's `cheats.txt` (comment lines only,
so it loads as zero cheats) and new codes are saved there. The
template is not written when a legacy cheat file exists, and a
template-only `cheats.txt` (marker line, no `[cheat]` lines) never
shadows a legacy cheat file; once real codes are added below the
template it counts as a normal cheat file.
