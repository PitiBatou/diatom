# RikuGame: diatom on the Anbernic RG ARC-S

This is the `arc-s` branch of diatom, part of RikuGame (陸亀, "tortoise"),
a port of TortOS, diatom and plastron to the Anbernic RG ARC-S. It adds the
device's port, `port/arcs.c` (`make PORT=arcs`), the C and Z buttons the
ARC's third column of face buttons needs, and one optional hook
(`diatom_port_level_moved`). Based on upstream's c52c347, the diatom TortOS
v2.1.1 ships (upstream has no tag for it). The RK817 headroom that commit
gives the Pixel 2 isn't in `port/arcs.c`: the ARC-S played the same loud
intro clean on its speaker and headphones.

Why the ARC-S code is the way it is, with the measurements and sources behind
each choice, is in [DECISIONS.md](DECISIONS.md).

## Looks

The RG ARC-S draws nearest and `smooth` (bilinear), and any single-pass RetroArch
GLSL shader from the card's looks folder, chosen by SETDISPLAY's `filter` field as
`file:<name>` (`port/arcs.c`). No shader is compiled in. The shared code gains the
enum value (`include/diatom_port.h`) and its name and parser case (`src/main.c`), plus
the weak hook `diatom_port_look_file`. Other ports draw a
file as nearest.

For the benchmarks, in `src/audio.c`, `src/diatom.h` and `src/main.c`: `diatom_audio_drift_stats`, rate control's mean over a session, printed after its last-sync figure, and a weak `diatom_port_session_summary` (`include/diatom_port.h`), through which `port/arcs.c` logs how frames met the screen.

Overlays, panel only: a PNG with alpha drawn over the game (`port/arcs.c`, decoded by
`vendor/stb/stb_image.h`).


## Zips

`src/core.c` honours libretro's `block_extract`, so a zip reaches a core that wants
the archive whole: FBNeo's arcade sets are many files.
A core given a zipped game in memory gets the inner file's name as its path, in the
zip's folder: Nestopia loads the disk BIOS only for a path with `.fds`.
`MAX_RESIDENT` is 16, as a full registry sends the extra cores down the slower path
that restarts the screen for a game. The option tables (`src/options.c`) number the
same, from one count, `DIATOM_MAX_CORES` (`src/diatom.h`): left at 8, a ninth core's
options were ignored. `make check-options` binds 12.

## The in-game menu's backdrop

At pause, `port/arcs.c` saves the screen as the player sees it, overlay and Look
included, to `/tmp/arcs-pause-screen.bmp` (the weak hook `diatom_port_pause_capture`,
called in `src/main.c` before PREVIEW). TortOS draws it behind its in-game menu.

## HDMI overlays and turned games

On HDMI with an overlay, `port/arcs.c` draws the 16:9 bezel over the whole output and the
game in its window (from `/tmp/arcs-bezel-hdmi`, the window in 1920x1080 pixels, snapped
to whole output pixels). The pause capture is then 16:9 too, at the surface's height,
for TortOS to draw its middle behind the menu and the sides around it. Saved previews are
turned as the game is (`src/main.c`, `write_preview`).

A core's SET_ROTATION (FBNeo's vertical games) is now taken by a port that can draw it:
`src/env.c` asks the weak hook `diatom_port_set_rotation` (default: decline, as before),
`src/core.c` resets it before each load, and `src/main.c`'s `apply_display` places the
game by its turned shape.

## The core's name for the launcher

`src/main.c` passes the opened core's name and version to the weak hook
`diatom_port_core_named`; `port/arcs.c` writes them to `/tmp/arcs-core` for TortOS's in-game
Info.

## Save pictures at the shape the game is shown

`src/main.c`'s `write_preview` (marked `RikuGame:`) writes the picture at the core's
reported aspect when the frame is more than 1.5 times off it: an NTSC filter's 602-wide
frame, SNES hi-res, PlayStation interlaced. TortOS draws every picture at its own shape, so
these showed squashed. Closer frames are written as upstream does. Generic, not ARC-S
specific: worth reporting to Eric (SNES hi-res games show it on his devices too).

## Rewind

`src/rewind.c` (ours), fast forward's mirror (Bap, 2026-11-07): **MENU+L1** steps it 1x, 2x,
3x, 4x and off, as MENU+R1 steps fast forward, and while it is on the game runs backwards,
muted; turning one on turns the other off, and at the oldest state rewind turns itself off
and the game plays on. Off at each game's start, as fast forward is reset. Every frame the
core's state is saved into a 32 MB ring, keeping only the change from the last one (the two
XORed, zero runs coded); each frame of rewind drops as many as its speed and loads the
newest left. Off when a state is over 2 MB (the PlayStation's 4.3 MB). In fast forward,
which runs several frames a refresh, only the first of each is saved, so
rewind costs one save a refresh there too. Settings from the
environment (`src/rewind.h`). `REWIND x=N` (0 off) goes to the launcher on every change, as
`SPEED x=N` does, for TortOS's notice.

Hooks in `src/main.c`, marked `RikuGame:`: start after the warmup, a capture after each core
frame, the rewind turn in the frame loop, MENU+L1 beside MENU+R1 (L1 hidden from the core
with MENU, as R1), each turning the other off, `rewind_emit` (and again on resuming from the
menu), the summary line at the game's end ("diatom: rewind ..."). `make check-rewind`
round-trips the codec.

## External controllers

USB pads on the RG ARC-S's OTG port and Bluetooth pads play as player 1
beside the built-in controls (2026-11-07). `port/arcs_pads.h`, the same file
as TortOS's `src/device/arcs_pads.h` (`make check-pads` compares them), reads them through SDL's game
controller layer (layouts: SDL's own, automatic ones for pads the kernel
names, and the community list `SDL_GAMECONTROLLERCONFIG_FILE` names, with
RikuGame's corrections beside it) and turns each into the built-in pad's
key codes by position. Begun at the first game, not at diatom's start.

A pad is a four-button pad, and the launcher's per-system maps are laid out
for the ARC's six buttons, so its buttons skip the map and reach the core by
the identity map: East A, South B, North X, West Y. MENU and its chords see
both.

Hooks: `diatom_port_input_state_ext()` (`include/diatom_port.h`, weak and 0
in `src/env.c` for upstream's ports), and in `cb_input_state` (`src/env.c`)
those bits answered by the identity map before the rest goes through the
launcher's.

## Local multiplayer

Players 2 to 4 for the core (2026-11-08): `set_controller_port_device(p,
RETRO_DEVICE_JOYPAD)` for ports 1 to 3 (src/main.c), and `cb_input_state`
answering them from `diatom_port_input_state_player()` (include/diatom_port.h,
weak and 0 in src/env.c for upstream's ports) by the identity map, as player
1's external pads. The ARC-S port claims players by press (port/arcs_pads.h,
ARCS_PADS_CLAIM): the first external pad joins player 1, the next are 2 to 4,
a pad that goes keeps its player; the launcher's Reassign arrives as a file
(/tmp/arcs-pads-assign), and a player's pad going mid-game taps MENU and is
written for the launcher to say whose (/tmp/arcs-pads-lost). The device's own
input nodes are found by name, so a pad plugged in at boot can't take their
place.

The rules (a pad's key, which player it claims, Reassign's lines, a pad gone
while paused, where its buttons go) are in `port/arcs_pads_rules.h`, apart
from SDL and the files (2026-11-11, from the GPT 6.1 Sol review's 2.2), the
same file as TortOS's `src/device/arcs_pads_rules.h`. Its head says the
three /tmp/arcs-pads* files' formats, who writes and reads each, and how
(whole and renamed, or appended). `make check-padrules` runs the rules on
made-up pads (test/pads_rules_test.c): press to claim, four players,
reconnect, a pad seen twice, two of one model, no unique id (two such pads
share a player: known), Reassign, gone while paused, the files' lines.

## Integer on HDMI

On HDMI without an overlay the 640x480 surface is scaled 1.5 (720p) or 2.25
(1080p) times onto the TV, so a whole-number scale chosen on the surface
isn't one on the TV, and a grid shader (LCD Grid) came out uneven
(2026-11-10). `apply_display` (src/main.c) tells the port the mode's name
through the weak hook `diatom_port_display_mode` (include/diatom_port.h;
default: nothing), and `port/arcs.c` then takes Integer in the TV's pixels,
in its 4:3 picture: GBA 4x at 720p and 6x at 1080p, Game Boy 5x and 7x.

## Multitaps

A core's 4-player adapter that is a libretro port device, not a core option
(Snes9x's multitap, 257 on port 1; Genesis Plus GX's Team Player, 1537 on port
0, and EA 4-Way Play, 1025 on both), chosen in the launcher like any option
(2026-11-08). TortOS sends it as a made-up option, `rikugame_port<N>=<device>`,
which `diatom_options_set` hands to `src/rikugame_ports.c` before the core's
options see it; at load, after ports 1 to 3 are made joypads, the devices
asked for are set (`rg_ports_start`, src/main.c), and forgotten when the game
ends (`rg_ports_stop`). Nestopia's, Beetle SuperGrafx's and PCSX ReARMed's are
core options and need nothing here. Our own file behind two calls in
src/main.c and one in src/options.c.

The ARC-S port also skips a DualShock 4's or DualSense's motion sensors and
touchpad, which SDL lists as pads of their own and which had claimed players
(port/arcs_pads.h); a pad's key carries its Bluetooth address (EVIOCGUNIQ), so
two of the same model are two players.

## The NTSC look for the 32X and PC Engine

PicoDrive and Beetle SuperGrafx have no NTSC filter of their own (2026-11-11).
`src/rikugame_ntsc.c` applies blargg's (`vendor/blargg`, LGPL 2.1) to each
frame the core hands over: on PicoDrive the Mega Drive's own, as Genesis Plus GX
chooses them (`md_ntsc` at 320 wide, `sms_ntsc` at 256); on Beetle SuperGrafx
`snes_ntsc`, exact in the 256-wide mode (the same 5.37 MHz pixel clock) and an
approximation in 352 and 512, as Mesen2 does. The launcher sends the signal as
`rikugame_ntsc=composite|svideo|rgb|monochrome`; its tables are made at load
and when the signal changes, never on a game frame (made there, `snes_ntsc`'s
50 ms stalled the paced loop and overflowed the audio). Hooks in shared code:
`diatom_on_video`, the core's name at load and the game's end (`src/main.c`),
and `diatom_options_set` (`src/options.c`).

## USB DAC

A USB-C DAC on the RG ARC-S's OTG port (2026-11-07) is a fourth output beside
the speaker, the headphones and HDMI, when the launcher sends `usb`, with its
own level ("usb=N" in /tmp/arcs-levels) and its own software volume, "USB
Playback Volume" (plastron's asound.conf). A DAC refuses its first stream and
takes the next, so opening `usb` is tried once more after 300 ms before the
speaker. All in `port/arcs.c`; no hook in shared code.

## Checks

`make check` stays instant and offline: the integration tests run against
the desktop build only if one is there. `make check-all` builds the desktop
diatom and the stub core first and runs every check, plus `check-pads` (both
controller headers), so
nothing passes by not running. `check-cheevos` links `-lm` (rcheevos uses
`fmod`; without it the test didn't link on an x86-64 Arch host).

## Protocol messages within their buffer

`diatom_proto_send` (src/proto.c) wrote its newline at the length vsnprintf
wanted, past the 1 KB buffer for a longer message. A message that long is now
refused whole and logged, as cut short it would read as a valid line. `make
check-protosend` sends short, at-the-limit and longer messages under
AddressSanitizer; it fails on the old code with a stack-buffer-overflow. A
generic fix, for Eric (RECORDS.md, Upstream reports).

## About this project

RikuGame was built with AI assistance throughout: the code, kernel and build
changes were written by AI coding agents (Anthropic's Claude, via Claude
Code), working under my direction. I chose the approach, made the design
decisions, and tested every change on real hardware, but I did not write the
code by hand, and it has not been reviewed line by line by an experienced
developer.

RikuGame is an unofficial personal port. It is not affiliated with or
endorsed by Eric Reinsmidt (TortOS, diatom, plastron), the ROCKNIX team, or
Anbernic. Please don't report RikuGame problems to them; their projects
aren't responsible for changes made here.

## Credits

diatom is Eric Reinsmidt's (https://github.com/ericreinsmidt/diatom); its
third-party code is in `THIRD-PARTY.md`. The RikuGame workspace's
`CREDITS.md` credits everything else RikuGame is built on, the libretro
cores' authors among them.

## Markers

Every change to one of upstream's files carries a `RikuGame` marker: a
`RikuGame:` comment over a block, a trailing `RikuGame` on a changed line, or a
marker line just above lines that can't carry a comment. Files that are wholly
ours carry none. `make check-all` checks this against `origin/main` (`tools/rikugame-marks.py`).
