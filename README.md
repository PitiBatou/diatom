> **RikuGame's fork.** This is the `diatom` of [RikuGame](https://github.com/PitiBatou/RikuGame) ("ree-koo-gah-meh", リクガメ, Japanese for "tortoise"), a port of TortOS, diatom and plastron to the Anbernic RG ARC-S. The work is on the `arc-s` branch. [RIKUGAME.md](RIKUGAME.md) lists what it changes. Everything below is Eric Reinsmidt's upstream README, unchanged, down to the last section. That last section is RikuGame's. For diatom itself, see [ericreinsmidt/diatom](https://github.com/ericreinsmidt/diatom).

<p align="center">
  <img src="docs/diatom-card.png" alt="diatom: a minimal libretro frontend" width="100%">
</p>

A minimal libretro frontend for low-power ARM Linux handhelds (~1GB RAM). It is
the emulator behind [TortOS](https://github.com/ericreinsmidt/TortOS), which
drives it over a Unix socket, and an open base for any other firmware that
wants one.

**Mozilla Public License 2.0** ([LICENSE](LICENSE)). Diatom's own files stay
open: whoever changes them and shares the result shares their changes too. But
the license stops at Diatom's files, so Diatom can still host cores under any
license - which is what `libretro.h` is permissive for - and it loads whatever
core it is handed and ships none of them. It was MIT until 2026-10-25.

**Status: running on hardware, shipping in TortOS.** Eleven systems across six
cores on the TrimUI Brick and the GKD Pixel 2: NES · SNES · Genesis ·
Master System · Game Gear · Game Boy · Game Boy Color · GBA · PC Engine
(HuCard and CD) · Neo Geo Pocket · Neo Geo Pocket Color. All 2D, all digital input, all light
enough to keep every core resident at once. The six cores are pinned in
[CORES.md](CORES.md) and kept, as the exact files, on
[scutes](https://github.com/ericreinsmidt/scutes).

    diatom --core snes9x2010_libretro.so --rom parodius.sfc

Standalone is the primary mode. A launcher driving a resident diatom over a
Unix socket is an
additional mode, not the fundamental one - designing for a program that stands
alone is a stricter test than designing for one embedder.

---

## Building

    make                        desktop (SDL2), for iteration
    make check                  the checks below; run before committing

The devices' builds are [plastron](https://github.com/ericreinsmidt/plastron)'s:
its Buildroot builds Diatom for the TrimUI Brick and the GKD Pixel 2 with its
own compiler and SDL2 (`PORT=brick` or `PORT=pixel2`, SDL2 found with
pkg-config), from this working tree.

`make check` is not advice. It fails on a port including `libretro.h`,
on documented core measurements describing binaries the
project no longer ships, on any sample rate stated as current truth that the
generated core facts do not record, on a RetroAchievements address failing to
reach the byte it names, on the launcher protocol not reaching the socket, on
the launcher state plane end to end against the stub core, and on the port's
audio contract. Each of those exists because the rule it guards decayed the
moment nothing failed when it was broken.

One suite sits outside it because it needs a build, and is named here so it
does not quietly stop being run:

    make conform-check          determinism, RSS, allocations (~20s, no device)

`conform` is where the memory claims stop being claims: the frame loop
**allocates nothing** (the count is identical at N and 2N frames). Measured on
a Brick, diatom peaks at **8.2 to 8.4 MB** with FCEUmm running.

## Layout

| Path | What it is |
|---|---|
| `src/` | The host: core loading, environment callbacks, frame loop, resampling, saves, the launcher protocol, volume and brightness |
| `port/` | Per-device backends. `desktop` (SDL2), `brick` (raw fbdev) and `pixel2` (GLES on KMS). Pixels, samples, buttons, time, and the hardware under the levels - nothing else |
| `include/diatom_port.h` | The one load-bearing seam, and the rules that keep it honest |
| `test/stubcore.c` | A libretro core that is not an emulator, so the frontend can be exercised with no third-party binary |
| `tools/` | The checks, and the allocation counter `conform` links in |
| `test/` | The stub core, and the suites that exercise the frontend against it |

---

## RikuGame: plans and known issues

> This section is RikuGame's, not upstream's. It covers the `arc-s` branch only. [RIKUGAME.md](RIKUGAME.md) maps the branch. [DECISIONS.md](DECISIONS.md) gives its reasons.

**Plans**

- Taking over a replay. Today a replay ignores the pad, and MENU ends it. MENU would offer the pad from the current frame on. Parked.
- A cheaper HDMI picture at 1080p with a bezel overlay and a shader. The ideas are the bezel drawn once or on a display plane, and 720p for the heavy systems. Parked until measured.
- The real time for a game while it is recorded. It would be written into the recording, for the replay to give back.
- A zipped game's extracted ROM removed from `/tmp` when the game ends.

**Known issues**

- At most 16 cores stay resident. The ARC-S ships 12. A core past the limit takes a slower path, which restarts the screen for each game. On that path MENU quits the game.
- Each core replayed takes one of those 16 places until the next boot. So the fifth different core replayed in one boot is refused.
- While a game is recorded, its clock runs on frames. Fast forward puts it ahead of the real time. The in-game menu puts it behind. It steps to the real time when the recording ends. Record is for benchmark runs.
- Some cores want a file path: Genesis Plus GX, PicoDrive and Beetle SuperGrafx. A zipped game for one of them leaves its extracted ROM in `/tmp` until the next boot. `/tmp` is memory.
- Rewind is off where a game's save state is over the 2 MB limit. That is the PlayStation, the Saturn and the ST-V.
