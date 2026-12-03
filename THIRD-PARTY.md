# Third-party notices

Diatom's own code is under the Mozilla Public License 2.0: its own files stay
open, and the license reaches no further than them, so Diatom escapes GPL
inheritance either way, which is a founding goal of the project.

## `src/libretro.h`

The libretro API header, vendored so the build is self-contained.

- **Copyright (C) 2010-2024 The RetroArch team**
- **MIT-style permissive license**, and the header states that its license
  statement *"only applies to this libretro API header (libretro.h)"*.

That scoping is deliberate on libretro's part and is what makes the whole
arrangement work: any-license frontends may host any-license cores, because the
interface between them carries no copyleft.

Full text is at the top of the file.

## `vendor/rcheevos/`

RetroAchievements' implementation of their achievement condition language,
vendored so the build stays self-contained.

- **Copyright (c) 2018 RetroAchievements.org**
- **MIT licensed**, full text in `vendor/rcheevos/LICENSE`.
- From https://github.com/RetroAchievements/rcheevos at `f1417fb` (2026-08-12);
  `vendor/rcheevos/README.md` says what was taken and what was left out.

MIT is the whole reason this is possible rather than a problem: it fits beside
diatom's own license, so the project's founding goal - escaping GPL inheritance - is
untouched. The networking halves (`rc_client`, `rapi`, `rurl`) are deliberately
not vendored; `vendor/rcheevos/README.md` lists every omission and why.

## Cores

**Diatom ships no cores and has no core list.** It loads whatever shared library
it is handed at runtime. Cores keep their own licenses - commonly GPL - and are
the responsibility of whoever distributes them.

`test/stubcore.c` is diatom's own code: a libretro core that is not an emulator,
so the frontend can be exercised with no third-party binary present.

## stb_image (RG ARC-S only)

`vendor/stb/stb_image.h` decodes the overlays' PNG files in `port/arcs.c`. Unchanged.

- **By Sean Barrett and contributors**, https://github.com/nothings/stb, v2.30, commit d14d46f
- **Public domain (Unlicense) or MIT**, at the reader's choice; the text is at the end of the file

## blargg's NTSC filters (`vendor/blargg/`)

`md_ntsc`, `sms_ntsc` and `snes_ntsc` by Shay Green (blargg), http://www.slack.net/~ant/:
the NTSC look `src/rikugame_ntsc.c` gives PicoDrive, Beetle SuperGrafx, PCSX
ReARMed and Yabanjin.

- **GNU Lesser General Public License 2.1** (or later), full text in
  `vendor/blargg/LICENSE.txt`. Kept as their own files, compiled on their own.
- `snes_ntsc` from Snes9x (https://github.com/libretro/snes9x, `filter/`, at
  `61cced4`); its config set to RGB565 in and 16-bit out.
- `md_ntsc` and `sms_ntsc` from Genesis Plus GX
  (https://github.com/libretro/Genesis-Plus-GX, `core/ntsc/`, at `43b8d34`), as
  EkeEke modified them; their blitters changed again here to read RGB565 pixels
  and write the row they are given, and `md_ntsc_init_rgb15` added to
  `md_ntsc.c` and `.h`: his `md_ntsc_init` for a table of every 15-bit
  colour, in place of the Mega Drive's 512. Each changed file says so at its
  top.
- `src/rikugame_ntsc.c` draws `md_ntsc`'s and `snes_ntsc`'s frames with
  kernels of its own, made from his blitters: the same sums of his tables'
  entries, his clamp and his RGB565 packing, four and eight pixels at a
  time. His files are not changed for it; `make check-ntsc` compares the two.
  A work based on his blitters, the file is under the LGPL 2.1 or later too.
- `test/ntsc_ref.h`, the reference the kernels are compared with and timed
  against, carries his `md_ntsc_blit` line for line, its pixels looked up in
  the 15-bit table; it is under the LGPL 2.1 or later too.

## Super-Bit-Shader's palettes and the colour correction it ships

`src/rikugame_lcd.c` carries their numbers: palettes, thresholds, matrices
and gammas. Their formulas are written again in C as tables. No shader code
is compiled in.

- **Super-Bit-Shader** by Digiflower5 (AshleyPikachu), on base code by
  hunterk, https://github.com/AshleyPikachu/Super-Bit-Shader, commit
  29bdee3: the Game Boy's and the Neo Geo Pocket's palettes, as its "Color
  Corrected" pictures have them, and its settings
  for the colour shaders. **Public domain**, as each shader file states.
- **gbc-color, gba-color and vba-color** ("Color Mangler") by Pokefan531 and
  hunterk, as Super-Bit-Shader ships them: the colour correction of the Game
  Boy Color, the Advance, the Neo Geo Pocket Color and the Game Gear.
  **Public domain**, as each file states.
- **Interframe blending** in `src/rikugame_lcd.c` follows the methods of mGBA's
  and Gambatte's libretro ports (https://github.com/libretro/mgba at e31759b,
  **MPL-2.0**, `src/platform/libretro/libretro.c`;
  https://github.com/libretro/gambatte-libretro at 77f2567, **GPL-2.0**). LCD
  Ghosting's response is Harlequin's Game Boy Classic Shader's. The
  packed mix of two pixels is blargg's
  (http://blargg.8bitalley.com/info/rgb_mixing.html).
- **Gambatte's Game Boy palettes**, as colour values: GB - DMG, GB - Pocket
  and GB - Light, from gambatte-libretro 77f2567
  (https://github.com/libretro/gambatte-libretro,
  `libgambatte/libretro/gbcpalettes.h`, **GPL-2.0**); TWB64 168 - Swampy Ogre
  Green and TWB64 201 - DMG-GOLD by TheWolfBunny64
  (https://www.deviantart.com/thewolfbunny64/gallery/69987002/game-boy-palettes);
  PixelShift 03 - BGB 0.3 Emulator by PixelShift
  (https://github.com/libretro/gambatte-libretro/issues/219).

## Libraries it links

None are carried in this repository or shipped with diatom. It links against
zlib (zipped games), SDL2 (the window, input and sound where SDL drives them)
and, on each device, the system's ALSA and graphics libraries (OpenGL ES and
EGL), all provided by the system it runs on: on the GKD Pixel 2 and the TrimUI
Brick that is plastron, whose package list on a card is
`Licenses/plastron-packages.md`.

## SDL2_ttf (RG ARC-S only)

The ARC-S port links SDL2_ttf, with FreeType beneath it, for the performance
overlay's text. Neither is carried here: plastron provides both, and its
package list gives their licenses.
