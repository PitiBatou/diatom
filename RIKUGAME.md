# RikuGame: diatom on the Anbernic RG ARC-S

This is the `arc-s` branch of diatom, part of RikuGame (陸亀, "tortoise"), a
port of TortOS, diatom and plastron to the Anbernic RG ARC-S. It is based on
upstream's `main` at 85f43e2.

This file maps where the branch differs from upstream, for merging.
[DECISIONS.md](DECISIONS.md) holds the reasons and measurements behind each
choice.

## How the branch is laid out

- **The device:** `port/arcs.c` (`make PORT=arcs`), with `arcs_pads.h`,
  `arcs_pads_rules.h`, `arcs_shared.h`, `arcs_perf.h` and `arcs_disc.h`
  beside it. It draws with GLES on KMS, as the Pixel 2's port does.
- **Our own features:** `src/rewind.c`, `src/rikugame_ntsc.c`,
  `src/rikugame_ports.c`, `src/rikugame_hotkeys.c`, `src/rikugame_disc.c` and
  `src/rikugame_replay.c`, wholly ours, each reached from upstream's code
  through a few calls.
- **Upstream's files:** every change carries a `RikuGame` marker. Each new
  port hook has a weak default that leaves upstream's ports as they are.

Each feature below says what it does, then its files: **Ours** (wholly ours),
**Hooks** (where upstream's files are touched) and **Checks**.

## Port hooks

| Hook | What the ARC-S port does with it | Default |
|---|---|---|
| `diatom_port_look_file` | loads a shader file as the Look | draw as nearest |
| `diatom_port_pause_capture` | saves the screen as shown for the in-game menu's backdrop | nothing |
| `diatom_port_set_rotation` | takes a core's SET_ROTATION | decline |
| `diatom_port_display_mode` | takes Integer in the TV's pixels on HDMI | nothing |
| `diatom_port_core_named` | writes the core's name and version to `/tmp/arcs-core` | nothing |
| `diatom_port_input_state_ext` | external pads' buttons, player 1 | none |
| `diatom_port_input_state_player` | players 2 to 4 | none |
| `diatom_port_player_claimed` | whether a pad has claimed a player, for ports that start empty | false |
| `diatom_port_level_moved` | a plug brought back an output's own volume | false |
| `diatom_port_session_summary` | logs how frames met the screen, for benchmarks | nothing |
| `diatom_port_perf_turn` | each turn of the frame loop, for the performance overlay | nothing |
| `diatom_port_disc_led`, `diatom_port_disc_side` | the drive's light and the Famicom Disk System's side, for the disc mark | nothing |
| `diatom_port_recording` | the performance recording open, for the game's input to be recorded beside it | none |
| `diatom_port_replay`, `diatom_port_replay_result` | records a replay under its own name, its summary saying what it replayed | nothing |

The hooks are declared in `include/diatom_port.h`, except
`diatom_port_player_claimed` (`src/rikugame_ports.h`). Their weak defaults
sit beside their callers: `src/main.c`, `src/env.c` and `src/levels.c`, or
our own `src/rikugame_disc.c`, `src/rikugame_ports.c` and
`src/rikugame_replay.c`.

`include/diatom_port.h` also gains `DIATOM_BTN_C` and `DIATOM_BTN_Z`, the
ARC's third column of face buttons. Unmapped, they are the RetroPad's R3 and
L3; a launcher's map puts them where a system's pad wants them.

## Looks

The ARC-S draws nearest, `smooth` (bilinear), or any single-pass RetroArch
GLSL shader from the card's `.userdata/arcs/looks`, chosen by SETDISPLAY's
`filter` as `file:<name>`. No shader is compiled in. A file whose first line
is `//look linear` is sampled bilinear, any other nearest, and an optional
`<name>.mask` gives it a texture.

- **Ours:** `diatom_port_look_file` (`port/arcs.c`).
- **Hooks:** the `file:` filter, its name and parser case (`src/main.c`,
  `include/diatom_port.h`).
- **Checks:** none.

## Overlays

A PNG with alpha drawn over the game, decoded by `vendor/stb/stb_image.h`.
On the panel, `/tmp/arcs-bezel` gives the game's rect in panel pixels. On
HDMI, `/tmp/arcs-bezel-hdmi` gives a 16:9 bezel over the whole output, with
the game's window in 1920x1080 pixels, snapped to whole output pixels.

- **Ours:** `port/arcs.c`, `vendor/stb/stb_image.h`.
- **Hooks:** none.
- **Checks:** none.

## The in-game menu's backdrop

At pause the port saves the screen as the player sees it, overlay and Look
included, to `/tmp/arcs-pause-screen.bmp`. TortOS draws it behind its
in-game menu. On HDMI with an overlay the capture is 16:9, and TortOS draws
its middle behind the menu and the sides around it.

- **Ours:** `diatom_port_pause_capture` (`port/arcs.c`).
- **Hooks:** its call in `src/main.c`, before PREVIEW.
- **Checks:** none.

## Turned games

FBNeo's vertical games ask for SET_ROTATION, and the ARC-S port takes it.
`apply_display` places the game by its turned shape, at the aspect the core
reports, which is already the turned game's (3:4 for a vertical shooter).
Saved pictures are turned as the game is, their frame held to the inverse of
that aspect.

- **Ours:** `diatom_port_set_rotation` (`port/arcs.c`).
- **Hooks:** `diatom_port_set_rotation`, called from `src/env.c`;
  `diatom_env_reset_rotation`, before each load (`src/core.c`);
  `apply_display` and `write_preview` (`src/main.c`).
- **Checks:** none.

## Save pictures at the shape shown

`write_preview` writes the picture at the core's reported aspect when the
frame is more than 1.5 times off it: an NTSC filter's 602-wide frame, SNES
hi-res, PlayStation interlaced. Closer frames are written as upstream writes
them. Not specific to the ARC-S: SNES hi-res games show the problem on
upstream's devices too.

- **Ours:** none.
- **Hooks:** `write_preview` (`src/main.c`).
- **Checks:** none.

## Integer on HDMI

On HDMI without an overlay, the 640x480 surface is scaled 1.5 (720p) or 2.25
(1080p) times onto the TV, so a whole-number scale on the surface isn't one
on the TV. `apply_display` tells the port the mode's name, and the port takes
Integer in the TV's pixels, inside its 4:3 picture: GBA 4x at 720p and 6x at
1080p, Game Boy 5x and 7x.

- **Ours:** `diatom_port_display_mode` (`port/arcs.c`).
- **Hooks:** its call in `apply_display` (`src/main.c`).
- **Checks:** none.

## Hotkeys

On player 1's controls (the device's own and the pad that is player 1;
players 2 to 4 have none), Select is the modifier. Select+R1 held is fast
forward and Select+L1 held is rewind: each starts at its first step and goes
up a step after 1 s and 2.5 s held (fast forward 2x, 3x, 4x; rewind 1x, 2x,
4x), and stops when either button is let go; the last of the two pressed
runs. Select+R2 and Select+L2 send `HOTKEY key=save` and `key=load`, and
MENU+Left and MENU+Right `key=slot_prev` and `key=slot_next`, MENU+Up and
MENU+Down `key=perf_more` and `key=perf_less` (the performance overlay's
level): the slots and the level are the launcher's. A `SAVE` with `preview=`
also writes the frame there. Select alone reaches the game held back: given
as a 4-frame press when let go first, at once when any button but L1, R1, L2
and R2 goes down (those four are the hotkeys'), and after 250 ms held. They
replace upstream's MENU+R1 speed step.

- **Ours:** `src/rikugame_hotkeys.[ch]`.
- **Hooks** in `src/main.c`: `rg_hotkeys_frame` in the frame loop in place
  of upstream's MENU+R1 step, its `hide` with `chord_hold`, the speeds and
  events applied beside MENU's handling, `rg_hotkeys_reset` at the start and
  each resume (where fast forward and rewind end), `rg_hotkeys_rewind_ended`
  at the oldest state, the preview on `SAVE`. `diatom_env_give` (`src/env.c`,
  `src/diatom.h`): buttons the core sees though up.
- **Checks:** `make check-hotkeys` (`test/hotkeys_test.c`) plays the chords
  frame by frame.

## The performance overlay

The ARC-S port draws a performance overlay in four levels, as the Steam
Deck's: Off; FPS in the top-left corner; FPS, the frame time and a graph of
the last frames' times (the core's share in green, a frame that missed its
refresh in red, a line at one frame); and Full, a panel down the left side
adding the core's and the drawing's time a frame, the CPU (all, each core,
its clock, yellow when cooling holds it down, its temperature), the GPU
(this process's busy share, its clock and temperature), free memory, the
battery (draw in watts, time left), the sound queue and drops, missed
refreshes and the overlay's own cost. Text is Fira Sans (which TortOS ships
beside its own face) at 15 pixels through SDL_ttf, each glyph on the line's
baseline and digits in cells as wide as the widest so a number holds still;
without the file, a 5x7 font of our own at twice its size. TortOS chooses
the level and whether to record in `/tmp/arcs-perf` (`PERF_FILE`); a
recording writes each turn and each reading to a pair of CSV files a game in
`.userdata/arcs/perf`, and at its end a `.summary` of key=value lines (the
average and lowest rates, the share at full speed, missed refreshes, the
core's time, the hottest CPU and GPU, the battery's draw off the charger) for
TortOS's Performance page. A sampling thread, at a lower priority, reads the
device's files twice a second and draws the panel; the presenting thread
uploads it and draws the graph each frame. Panfrost's profiling is on only
for Full or a recording. Captures leave the overlay out.

- **Ours:** `port/arcs_perf.h` (the faces, the panels, the graph, the
  parsers); in `port/arcs.c`, the sampling thread, the recording,
  `perf_prepare` and `draw_perf`.
- **Hooks:** `diatom_port_perf_turn` (`include/diatom_port.h`, its weak
  default in `src/main.c`), called each turn of the frame loop with its time
  in the core, the whole turn, frames, refreshes, the mode, the game's rate
  and the sound queue; `perf_core` in that loop; SDL_ttf in the `Makefile`
  for `PORT=arcs`.
- **Checks:** `make check-perf` (`test/perf_test.c`) draws each level over a
  640x480 stand-in in both faces (Fira Sans when TortOS is beside this
  checkout and SDL_ttf is here; the pictures in `build/<port>/perf-*.ppm`)
  and reads the device's `/proc/stat` and Panfrost fdinfo.

## Play recorded and replayed

While the ARC-S port records a game's performance (above), the frame loop
records its input beside it: `<recording>.state`, the core's state at the
next frame, and `<recording>.input`, a text file whose head gives the core,
the game, the shelf, the rate, the clock, the zone (`TZ`), how many times
the core had run, each port's device, the disc and every core option, and
whose lines give, by frame, the buttons each port was answered (when they
change), whether the core is told its frames are shown (fast forward's are
not), plugs, option changes, disc swaps, resets, states loaded, and a hash
of the picture every 60 frames. A frame is one `retro_run` played forwards,
fast forward's unshown ones included. Buttons are taken before each frame
and at each of the core's input polls by asking `cb_input_state`, so the
launcher's map, turbo and the host's chords are in them, and the core is
answered from what was taken. A state loaded during the recording, and the
state a rewind left, are saved as `<recording>.<n>.state`. Each state taken
is loaded straight back into the core, so play goes on from a restored state
as a replay will.

`RUN` with `replay=<recording>` plays it again: the recording's options,
ports, disc and zone in place of the launcher's, its state loaded after the
warmup (one frame longer when the recording began on a run of the other
parity), the core told each frame is shown or not as the recording's was,
and answered from the recorded buttons whatever the pads hold (MENU and
Select's fast forward still work; fast, the core draws every frame the
recording's drew), each picture's hash compared, the game ended at the
recording's end as if the player quit. A replay runs on a copy of the core's
file (in `.cores` beside the recording, made once the recording has been
read, and once for each version of the core), loaded apart from the one the
player's games run on, with a save folder of its own in
`/tmp/diatom-replay`, emptied before each replay. It reads no battery save and
writes none, takes no state from the launcher and writes none, loads no
achievements and keeps no rewind; `SETOPT`, `SETDISC`, `SAVE`, `LOAD` and
`SETCHEEVOS` are refused. A `RUN` whose core or game isn't the recording's,
by the files' names, is refused before its game loads. A recording made on
another version of the core is replayed: the replay reads its states itself
(`state_read`), asks only that the core's name is the same, and leaves the
rest to the core's `unserialize`; a game's own states keep
`diatom_state_load`'s exact version. The port records it as
`<game> (replay)`, its summary adding `replay=1`, `replay_of=`,
`replay_frames=`, `replay_compared=` and `desync_frame=` (the first frame
whose picture differed, or `none`).

While either runs, diatom's own `time()` answers the core's code with the
recording's clock plus the frames played at the game's rate, and everyone
else with the real time; the ARC-S's link exports it
(`--export-dynamic-symbol=time`) so the cores find it before libc's.

Without a launcher, `DIATOM_REPLAY=<recording>` replays one,
`DIATOM_REPLAY_RECORD=<recording>` records on a port that records nothing,
and `DIATOM_REPLAY_PRESS` holds buttons down in it: for tests.

- **Ours:** `src/rikugame_replay.[ch]` (the format in the header's head);
  `rg_ports_device` and `rg_ports_replay` (`src/rikugame_ports.[ch]`);
  `rg_disc_state`, `rg_disc_path` and `rg_disc_replay`
  (`src/rikugame_disc.[ch]`); in `port/arcs.c`, `diatom_port_recording`,
  `diatom_port_replay`, `diatom_port_replay_result` and the summary's lines;
  `REPLAY_REQUEST_FILE` in `port/arcs_shared.h`, for the launcher.
- **Hooks:** in `src/main.c`, `rg_replay_run` and the session's paths at
  `RUN`, `rg_replay_failed` after `diatom_env_bind`, `rg_replay_started`
  after the ports, `rg_replay_begin` after the warmup, `rg_replay_turn`,
  `rg_replay_frame` (whose `told` goes to `diatom_env_frame_shown`) and
  `rg_replay_ran` in the frame loop, `rg_replay_video` in `diatom_on_video`,
  `rg_replay_reset` at both resets, `SETCHEEVOS`, `rg_replay_stop` at the
  game's end and after `run_session`. In `src/env.c`, `rg_replay_polled`,
  `rg_replay_latched` and `rg_replay_input` in the input callbacks,
  `rg_replay_save_dir`, `rg_replay_bind` in `diatom_env_bind`. In
  `src/save.c`, `rg_replay_on` in `diatom_save_init` and
  `diatom_state_save`, `rg_replay_holds` and `rg_replay_loaded` in
  `diatom_state_load`. In `src/options.c`, `rg_replay_holds` in
  `diatom_options_set`, `diatom_options_at` (`src/diatom.h`), and
  `MAX_PENDING`, as many as a core's options. `replay`
  in `diatom_msg` and `src/proto.c`. The three port hooks in
  `include/diatom_port.h`. The link flag and `check-replay` in the
  `Makefile`.
- **Checks:** `make check-replay` (`test/replay_test.c`): a made-up core
  whose state and picture follow everything a recording keeps is recorded
  through buttons, an option change, a multitap, a reset, a state loaded,
  unshown frames, a rewind and a disc swap; the file is read for each kind
  of line; a replay on the core started afresh, with other options and
  buttons held, ends on the same frame in the same state with every hash
  the same; a changed button is told apart, another core's recording and
  another game's refused, and the recorder's state loads as diatom's own;
  the recording replays the same on a core that says another version, where
  a game refuses its state, and not on a core of another name.
  `make check-saves` (`test/saves.py`) replays a recording in the desktop
  diatom with a launcher's `resume=`, `exit_state=`, `preview=` and
  `cheevos=` set, `SAVE`, `SETOPT` and `LOAD` sent during it and `SAVE` from
  its menu: every picture the recording's, the save folder (a `.srm`, and
  the file the core writes there itself) and the games byte for byte as
  before, the recording's folder with only the core's copy more.

## The disc mark

A core's lights come through libretro's LED interface. LED 1, the drive's
(as Beetle PSX and Genesis Plus GX Wide number it), goes to the port, and so
does LED 2, which our Nestopia patch makes the Famicom Disk System's disk
and side (0 none, then 1A, 1B, 2A...). The ARC-S port shows a small disc,
or on the Famicom Disk System its yellow card, in the bottom-right corner
while the drive's light is on and 0.4 s after. The disc turns, two bands of
light sweeping round it once in 1.4 s; the card flickers, carries the side
on its label (A or B, the disk's number before it from the second disk on),
and shows steady for 1.5 s when the side changes. Both are drawn smooth
each frame into a small texture. The mark shows when TortOS asks for it in
`/tmp/arcs-disc` (`DISC_FILE`); captures leave it out. The game's summary
says how many times the drive lit.

- **Ours:** `src/rikugame_disc.[ch]` (the interface, the weak
  `diatom_port_disc_led` and `diatom_port_disc_side`); `port/arcs_disc.h`
  (the marks' pictures); in `port/arcs.c`, `disc_refresh`, `disc_shown` and
  `draw_disc`.
- **Hooks:** `RETRO_ENVIRONMENT_GET_LED_INTERFACE` in `src/env.c`;
  `diatom_port_disc_led` and `diatom_port_disc_side` in
  `include/diatom_port.h`; `rg_disc_reset` at a game's end in `src/main.c`.
- **Checks:** `make check-disc` (`test/disc_test.c`) checks the pictures
  (clear corners and hole, a solid face, the light moving and a whole turn
  coming back, the card's sides differing) and draws a turn of the disc and
  the card's four labels (`build/<port>/disc.ppm`).

## Games on several discs

libretro's disk control interface, the old one and the extended one (version
1), kept for each core as its options are, since cores stay loaded. Once a
game runs on more than one disc (an .m3u) diatom says `DISCS` (count, the
disc in, its path); `SETDISC index=` during a game opens the tray, puts that
disc in, and closes the tray after a second of play (`RG_DISC_TRAY_US`; a
turn counts for at most `RG_DISC_TURN_MAX_US`, so the in-game menu's time is
none), long enough for the game to see it open. `SETDISC` between games,
with the disc's `path=`, is the disc the next game starts on
(`set_initial_image`), for a game resumed from a state made on a later
disc. `DISC` asks for
`DISCS` again; a game on one disc is `DISCS count=0`. TortOS chooses (its
Disc row) and remembers the disc last in.

- **Ours:** `src/rikugame_disc.[ch]` (with the lights).
- **Hooks:** `RETRO_ENVIRONMENT_GET_DISK_CONTROL_INTERFACE_VERSION`,
  `RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE` and
  `RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE` in `src/env.c`, and
  `rg_disc_bind` in `diatom_env_bind`; `rg_disc_before_load` between
  `retro_init` and the load in `src/core.c`; `rg_disc_started` after the
  save and state, `rg_disc_tick` each turn, `DISC` and `SETDISC` in
  `state_plane_msg` and `rg_disc_reset` at the end and after each `RUN` (a
  disc chosen for a game that never started is forgotten), in `src/main.c`;
  the two verbs in `src/proto.c` and `src/diatom.h`.
- **Checks:** `make check-discs` (`test/discs_test.c`: the starting disc, a
  swap, the tray closing after a second of play, not before and not during
  the menu, one interface a core, the old interface).

## Rewind

Held on Select+L1 (Hotkeys). While it runs, the game runs backwards, muted.
At the oldest state rewind stops and the game plays on, until L1 is pressed
again.

Every frame the core's state goes into a 32 MB ring, stored as the change
from the last one (the two XORed, runs of zeros coded). Each rewound frame
drops as many states as its speed and loads the newest left. Rewind is off
when a state is over 2 MB, as the PlayStation's is. In fast forward only the
first frame of each refresh is saved. Settings come from the environment
(`src/rewind.h`). `REWIND x=N` (0 off) goes to the launcher on every change,
as `SPEED x=N` does.

- **Ours:** `src/rewind.[ch]`.
- **Hooks** in `src/main.c`: the start after the warmup, a capture after each
  core frame, the rewind step in the frame loop, `rewind_emit`, the summary
  line at the game's end.
- **Checks:** `make check-rewind` (`test/rewind_test.c`) round-trips the
  codec.

## Fast forward

Snes9x and FBNeo ask GET_AUDIO_VIDEO_ENABLE every frame and skip drawing when
video is off. In fast forward diatom answers "video off" for frames that
won't be shown, so those cores skip drawing them, as they do under a frame
skip. A core that never asks is unaffected.

The frame loop's turn holds an unshown frame's estimated cost to a shown
frame's, so one stalled unshown frame can't end unshown frames for the rest
of the game.

- **Ours:** none.
- **Hooks:** `g_av_asked`, `g_video_on` and their reset in
  `diatom_env_bind` (`src/env.c`); `unshown_est` in the frame loop's turn
  (`src/main.c`).
- **Checks:** none.

## External controllers

USB pads on the OTG port and Bluetooth pads play as player 1 beside the
built-in controls. `port/arcs_pads.h` reads them through SDL's game
controller layer (SDL's own layouts, automatic ones for pads the kernel
names, and the community list `SDL_GAMECONTROLLERCONFIG_FILE` names) and
turns each into the built-in pad's key codes by position. Pads start at the
first game, not at diatom's start.

A pad's buttons skip the launcher's per-system map, which is laid out for the
ARC's six buttons, and reach the core by the identity map: East A, South B,
North X, West Y. MENU and its chords see both.

A DualShock 4's or DualSense's motion sensors and touchpad, which SDL lists
as pads of their own, are skipped. A pad's key carries its Bluetooth address,
so two of the same model are two players.

- **Ours:** `port/arcs_pads.h`; `diatom_port_input_state_ext`
  (`port/arcs.c`).
- **Hooks:** `cb_input_state` (`src/env.c`) answers those bits by the
  identity map before the rest goes through the launcher's map;
  `diatom_port_input_state_ext`'s weak default (`src/env.c`).
- **Checks:** `make check-padrules` and `make check-pads` (Local
  multiplayer).

## Local multiplayer

Ports 1 to 3 are made joypads for players 2 to 4, and `cb_input_state`
answers them from `diatom_port_input_state_player` by the identity map. On
the cores listed in `src/rikugame_ports.c` (Yabanjin) they start empty, and
each gets its joypad when a pad claims that player
(`diatom_port_player_claimed`), as a pad plugged in. The ARC-S port claims
players by press: the first external pad joins player 1, the next are 2 to
4, and a pad that goes keeps its player. The launcher's Reassign arrives as
`/tmp/arcs-pads-assign`. A player's pad going mid-game taps MENU and is
written to `/tmp/arcs-pads-lost` for the launcher to say whose; a replay,
which the launcher would stop at that MENU, plays on. The device's
own input nodes are found by name, so a pad plugged in at boot can't take
their place.

The rules (a pad's key, which player it claims, Reassign's lines, a pad gone
while paused, where its buttons go) are in `port/arcs_pads_rules.h`, apart
from SDL and the files. Its head gives the three `/tmp/arcs-pads*` formats,
who writes and reads each, and how.

- **Ours:** `port/arcs_pads.h`, `port/arcs_pads_rules.h`, the same files as
  TortOS's `src/device/` copies; `src/rikugame_ports.[ch]` (the empty ports,
  the weak `diatom_port_player_claimed`); `diatom_port_input_state_player`
  and `diatom_port_player_claimed` (`port/arcs.c`).
- **Hooks:** `rg_ports_players` for ports 1 to 3 and `rg_ports_frame` in the
  main loop (`src/main.c`); `diatom_port_input_state_player` and its weak
  default (`src/env.c`).
- **Checks:** `make check-padrules` (`test/pads_rules_test.c`) runs the
  rules on made-up pads (press to claim, four players, reconnect, a pad seen
  twice, two of one model, no unique id, Reassign, gone while paused);
  `make check-pads` compares the copies with TortOS's.

## Multitaps

Snes9x's multitap (257 on port 1) and Genesis Plus GX's Team Player (1537 on
port 0) and EA 4-Way Play (1025 on both) are libretro port devices, not core
options. TortOS sends them as made-up options, `rikugame_port<N>=<device>`,
which `diatom_options_set` hands to `src/rikugame_ports.c` before the core's
options see them. At load, after ports 1 to 3 are made joypads, the devices
sent are set (`rg_ports_start`), and they are forgotten when the game
ends or fails to start (`rg_ports_stop`). Nestopia's, Beetle SuperGrafx's,
PCSX ReARMed's and Yabanjin's adapters (`yabanjin_multitap_port1`) are core
options and need nothing here.

- **Ours:** `src/rikugame_ports.[ch]`.
- **Hooks:** two calls in `src/main.c` around the game and `rg_ports_stop`
  after each `RUN`, one call in `src/options.c`.
- **Checks:** none.

## The NTSC look for the 32X, PC Engine, PlayStation and Saturn

PicoDrive, Beetle SuperGrafx, PCSX ReARMed and Yabanjin have no NTSC filter
of their own. `src/rikugame_ntsc.c` applies blargg's (`vendor/blargg`, LGPL
2.1) to each frame the core hands over, drawing straight into the frame
diatom keeps. PicoDrive takes the Mega Drive's, as Genesis Plus GX does
(`md_ntsc` at 320 wide, `sms_ntsc` at 256). Beetle SuperGrafx takes
`snes_ntsc`: exact in the 256-wide mode (the same 5.37 MHz pixel clock), an
approximation in 352 and 512, as Mesen2's is. The PlayStation and Saturn
span both clocks, so each width takes the nearer: `snes_ntsc` at 256,
`md_ntsc` from 289 to 400 (320, 352, 368; exact at 320); their hi-res modes
(512 to 704) stay unfiltered.

blargg's code makes the tables. Kernels of our own (`md_row`, `snes_row`,
`snes_row_hires`) draw `md_ntsc`'s and `snes_ntsc`'s frames from them, the
same pixels as his blitters bit for bit, four output pixels at a time in GCC
vector types (NEON on the devices, SSE on a PC). `md_ntsc`'s table has an
entry for every 15-bit colour (`md_ntsc_init_rgb15`), where his has the Mega
Drive's 512; `snes_ntsc` keeps his 4 bits of red and blue and 5 of green.
`sms_ntsc` draws with his blitter.

The launcher sends `rikugame_ntsc=composite|svideo|rgb|monochrome`. The
tables are made at load and when the signal changes, never on a game frame.

- **Ours:** `src/rikugame_ntsc.[ch]`; `test/ntsc_test.c`, `test/ntsc_ref.h`
  (his blitters, called as diatom called them), `test/ntsc_frames.h`,
  `test/ntsc_bench.c`.
- **Hooks:** `md_ntsc_init_rgb15`, added to `vendor/blargg/md_ntsc.[ch]`;
  `rg_ntsc_frame` in `diatom_on_video`, which leaves a filtered frame
  uncopied; `rg_ntsc_core` at load; `rg_ntsc_stop` at the game's end and
  after each `RUN` (`src/main.c`); `diatom_options_set` (`src/options.c`);
  `check-ntsc` and `$(BUILD)/ntsc-bench` (`Makefile`).
- **Checks:** `make check-ntsc` draws every family, signal and width with
  his blitters and with the kernels (noise, every colour at every place in a
  chunk, two-colour patterns, shaded ramps, a made-up game screen) and
  compares each pixel, under AddressSanitizer; his `md_ntsc` blitter is run
  there on the 15-bit table, whose entries for black, white and the six
  colours between are checked against his own table's.
  `make PORT=arcs build/arcs/ntsc-bench` builds the benchmark that times both
  on the device.

## Zips and resident cores

`src/core.c` honours libretro's `block_extract`, so a core that wants the
archive gets the zip whole: FBNeo's arcade sets are many files. A core given
a zipped game in memory gets the inner file's name as its path, in the zip's
folder: Nestopia loads the disk BIOS only for a path ending in `.fds`.

`MAX_RESIDENT` and the option tables (`src/options.c`) share one count,
`DIATOM_MAX_CORES` (`src/diatom.h`), 16. Past it, a core takes the slower
path that restarts the screen for each game.

- **Ours:** none.
- **Hooks:** `block_extract` and the inner file's name (`src/core.c`);
  `DIATOM_MAX_CORES` (`src/diatom.h`), used by `src/core.c` and
  `src/options.c`.
- **Checks:** `make check-options` (`test/options_test.c`) binds 12 cores.

## USB DAC

A USB-C DAC on the OTG port is a fourth output beside the speaker, the
headphones and HDMI, when the launcher sends `usb`. It has its own level
(`usb=N` in `/tmp/arcs-levels`) and its own software volume, "USB Playback
Volume" (plastron's `asound.conf`). A DAC refuses its first stream and takes
the next, so `usb` is tried once more after 300 ms before falling back to the
speaker.

- **Ours:** `port/arcs.c`.
- **Hooks:** none.
- **Checks:** none.

## Shared with the launcher

`port/arcs_shared.h` holds what the ARC-S port and TortOS must agree on: the
volume windows, the backlight's rungs, the `/tmp` files between them and
their formats, the levels file, the HDMI cable's debounce and the HDMI mode
picked. Text files in `/tmp` are written whole (`arcs_write_whole`), so a
reader never sees half of one. A resident diatom (started with `--socket`)
writes its pid to `/tmp/diatom.pid` as its port starts (`pid_tell` in
`port/arcs.c`), where TortOS's launch.sh and launcher read it: one the
launcher started itself is then found as launch.sh's is.

- **Ours:** `port/arcs_shared.h`, the same file as TortOS's
  `src/device/arcs_shared.h`; `pid_tell` (`port/arcs.c`).
- **Hooks:** none.
- **Checks:** `make check-shared` (`test/shared_test.c`) runs its parsers
  and writers; `make check-pads` compares it with TortOS's copy.

## Protocol messages within their buffer

`diatom_proto_send` refuses a message longer than its 1 KB buffer, whole,
and logs it: cut short, it would read as a valid line. Upstream's writes its
newline past the buffer.

- **Ours:** none.
- **Hooks:** `diatom_proto_send` (`src/proto.c`).
- **Checks:** `make check-protosend` (`test/proto_send_test.c`) sends short,
  at-the-limit and longer messages under AddressSanitizer.

## Battery saves in every game

`diatom_save_init` clears the writer's two flags before it starts the
writer thread. Upstream's leaves `g_stop` set from the game before, so from
a process's second game the thread ends at once and a save changed during
play is never written; and it leaves `g_pending` set, so the game after
that has its `.srm` written from a buffer nothing has filled.

A write that fails is tried again: the writer thread notes it
(`g_unwritten`), and the next tick a second later, or the flush at the
game's end, writes the save though the RAM hasn't changed since. Upstream's
counts a save as written once it is handed to the thread.

- **Ours:** none.
- **Hooks:** `diatom_save_init`, `writer`, `diatom_save_tick` and
  `diatom_save_flush` (`src/save.c`).
- **Checks:** `make check-saves` (`test/saves.py`, on `test/batterycore.c`):
  three games in one diatom, each `.srm` its own; a write that fails,
  written again by a tick, and by the flush.

## Benchmarks

`diatom_audio_drift_stats` gives rate control's mean over a session, printed
after its last-sync figure; `diatom_port_session_summary` logs how frames
met the screen.

- **Ours:** `diatom_port_session_summary` (`port/arcs.c`).
- **Hooks:** `diatom_audio_drift_stats` (`src/audio.c`); the summary's call
  and weak default (`src/main.c`).
- **Checks:** none.

## Checks

`make check` stays offline: the integration tests run against the desktop
build only if one is there (`check-saves` takes about 15 s then).
`make check-all` builds the desktop diatom, the stub core and the battery
core first, then runs every check, `check-pads`
included, so nothing passes by not running, then the markers' check.
`check-cheevos` links `-lm`, as rcheevos uses `fmod`.

- **Ours:** the `test/` files named above.
- **Hooks:** `Makefile` (`check`, `check-all`, our targets, `$(BATTERY)`).
- **Checks:** `make check-all`.

## Markers

Every change to one of upstream's code files carries a `RikuGame` marker: a
`RikuGame:` comment over a block, a trailing `RikuGame` on a changed line, or
a marker line just above lines that can't carry a comment. Files wholly ours
carry none.

- **Ours:** `tools/rikugame-marks.py`.
- **Hooks:** none.
- **Checks:** `make check-all` runs it against the merge base with
  `origin/main`.

## Docs

Upstream's `README.md` carries a banner of ours above its first line and a
section of ours at its end, "RikuGame: plans and known issues"; the text
between is upstream's. `THIRD-PARTY.md` gains the sections for what the
branch adds: stb_image, blargg's NTSC filters and SDL2_ttf.

- **Ours:** `RIKUGAME.md`, `DECISIONS.md`.
- **Hooks:** the banner and the last section of `README.md`; three sections
  of `THIRD-PARTY.md`.
- **Checks:** none.

## About this project

RikuGame is built with AI assistance throughout: the code, kernel and build
changes are written by AI coding agents under the maintainer's direction.
The maintainer chooses the approach, makes the design decisions and tests
every change on real hardware, but does not write the code by hand, and it
is not reviewed line by line by an experienced developer.

RikuGame is an unofficial personal port. It is not affiliated with or
endorsed by Eric Reinsmidt (TortOS, diatom, plastron), the ROCKNIX team, or
Anbernic. Please don't report RikuGame problems to them; their projects
aren't responsible for changes made here.

## Credits

diatom is Eric Reinsmidt's (https://github.com/ericreinsmidt/diatom); its
third-party code is in `THIRD-PARTY.md`. TortOS's `CREDITS.md` credits
everything else RikuGame is built on, the libretro cores' authors among
them.
