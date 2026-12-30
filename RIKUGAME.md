# RikuGame: diatom on the Anbernic RG ARC-S

This is the `arc-s` branch of diatom. It is part of RikuGame
("ree-koo-gah-meh", リクガメ, Japanese for "tortoise"), a port of TortOS, diatom
and plastron to the Anbernic RG ARC-S. The branch is based on upstream's
`main` at 5be7737.

This file maps where the branch differs from upstream. It is for merging.
[DECISIONS.md](DECISIONS.md) holds the reasons and measurements behind each
choice.

## How the branch is laid out

- **The device:** `port/arcs.c`, built with `make PORT=arcs`. Beside it are
  `arcs_pads.h`, `arcs_pads_rules.h`, `arcs_shared.h`, `arcs_perf.h` and
  `arcs_disc.h`. It draws with GLES on KMS, as the Pixel 2's port does.
- **Our own features:** `src/rewind.c` and the `src/rikugame_*.c` files.
  These files are wholly ours. Upstream's code
  reaches each through a few calls.
- **Upstream's files:** every change carries a `RikuGame` marker. Each new
  port hook has a weak default that leaves upstream's ports as they are.

Each feature below says what it does, then lists its files:

- **Ours:** files that are wholly ours.
- **Hooks:** where upstream's files are touched.
- **Checks:** the tests that cover it.

## Port hooks

| Hook | What the ARC-S port does with it | Default |
|---|---|---|
| `diatom_port_look_file` | loads a shader file as the Look | draw as nearest |
| `diatom_port_pause_capture` | saves the screen as shown, for the in-game menu's backdrop | nothing |
| `diatom_port_set_rotation` | takes a core's SET_ROTATION | decline |
| `diatom_port_display_mode` | takes Integer in the TV's pixels on HDMI | nothing |
| `diatom_port_core_named` | writes the core's name and version to `/tmp/arcs-core` | nothing |
| `diatom_port_input_state_ext` | gives external pads' buttons for player 1 | none |
| `diatom_port_input_state_player` | gives the buttons of players 2 to 4 | none |
| `diatom_port_player_claimed` | says whether a pad has claimed a player, for ports that start empty | false |
| `diatom_port_level_moved` | says when a plug brought back an output's own volume | false |
| `diatom_port_session_summary` | logs how frames met the screen, for benchmarks | nothing |
| `diatom_port_perf_turn` | takes each turn of the frame loop, for the performance overlay | nothing |
| `diatom_port_disc_led`, `diatom_port_disc_side` | take the drive's light and the Famicom Disk System's side, for the disc mark | nothing |
| `diatom_port_recording` | names the performance recording that is open, so the game's input is recorded beside it | none |
| `diatom_port_replay`, `diatom_port_replay_result` | record a replay under its own name, with a summary that says what it replayed | nothing |

The hooks are declared in `include/diatom_port.h`. The exception is
`diatom_port_player_claimed`, declared in `src/rikugame_ports.h`.

Their weak defaults sit beside their callers. Those are `src/main.c`,
`src/env.c` and `src/levels.c`, or our own `src/rikugame_disc.c`,
`src/rikugame_ports.c` and `src/rikugame_replay.c`.

`include/diatom_port.h` also gains `DIATOM_BTN_C` and `DIATOM_BTN_Z`. They
are the ARC's third column of face buttons. Unmapped, they are the
RetroPad's R3 and L3. A launcher's map puts them where a system's pad wants
them.

## Looks

The ARC-S draws in one of three ways:

- nearest;
- `smooth`, which is bilinear;
- any single-pass RetroArch GLSL shader from the card's
  `.userdata/arcs/looks`.

SETDISPLAY's `filter` chooses a shader as `file:<name>`. No shader is
compiled in.

A shader file whose first line is `//look linear` is sampled bilinear. Any
other is sampled nearest. An optional `<name>.mask` gives the shader a
texture.

- **Ours:** `diatom_port_look_file` (`port/arcs.c`).
- **Hooks:** the `file:` filter, its name and its parser case (`src/main.c`,
  `include/diatom_port.h`).
- **Checks:** none.

## Overlays

An overlay is a PNG with alpha, drawn over the game. `vendor/stb/stb_image.h`
decodes it.

On the panel, `/tmp/arcs-bezel` gives the game's rect in panel pixels.

On HDMI, `/tmp/arcs-bezel-hdmi` gives a 16:9 bezel over the whole output. It
gives the game's window in 1920x1080 pixels. The window is snapped to whole
output pixels.

- **Ours:** `port/arcs.c`, `vendor/stb/stb_image.h`.
- **Hooks:** none.
- **Checks:** none.

## The in-game menu's backdrop

At pause, the port saves the screen as the player sees it to
`/tmp/arcs-pause-screen.bmp`. The overlay and the Look are in the picture.
TortOS draws it behind its in-game menu.

On HDMI with an overlay, the capture is 16:9. TortOS draws its middle behind
the menu and its sides around the menu.

- **Ours:** `diatom_port_pause_capture` (`port/arcs.c`).
- **Hooks:** its call in `src/main.c`, before PREVIEW.
- **Checks:** none.

## Turned games

FBNeo's vertical games ask for SET_ROTATION, and the ARC-S port takes it.

`apply_display` places the game by its turned shape, at the aspect the core
reports. That aspect is already the turned game's: 3:4 for a vertical
shooter.

Saved pictures are turned as the game is. Their frame is held to the inverse
of that aspect.

- **Ours:** `diatom_port_set_rotation` (`port/arcs.c`).
- **Hooks:**
  - `diatom_port_set_rotation`, called from `src/env.c`;
  - `diatom_env_reset_rotation`, before each load (`src/core.c`);
  - `apply_display` and `write_preview` (`src/main.c`).
- **Checks:** none.

## Save pictures at the shape shown

`write_preview` writes the picture at the core's reported aspect when the
frame is more than 1.5 times off it. Such frames are an NTSC filter's
602-wide frame, SNES hi-res and PlayStation interlaced. Closer frames are
written as upstream writes them.

This is not specific to the ARC-S. SNES hi-res games show the problem on
upstream's devices too.

- **Ours:** none.
- **Hooks:** `write_preview` (`src/main.c`).
- **Checks:** none.

## Integer on HDMI

On HDMI without an overlay, the 640x480 surface is scaled onto the TV: 1.5
times at 720p, 2.25 times at 1080p. So a whole-number scale on the surface
isn't one on the TV.

`apply_display` tells the port the mode's name. The port then takes Integer
in the TV's pixels, inside its 4:3 picture:

| System | 720p | 1080p |
|---|---|---|
| GBA | 4x | 6x |
| Game Boy | 5x | 7x |

- **Ours:** `diatom_port_display_mode` (`port/arcs.c`).
- **Hooks:** its call in `apply_display` (`src/main.c`).
- **Checks:** none.

## Hotkeys

The hotkeys are on player 1's controls: the device's own, and the pad that
is player 1. Players 2 to 4 have none. Select is the modifier.

| Buttons | What they do |
|---|---|
| Select+R1, held | fast forward |
| Select+L1, held | rewind |
| Select+R2 | sends `HOTKEY key=save` |
| Select+L2 | sends `HOTKEY key=load` |
| MENU+Left | sends `HOTKEY key=slot_prev` |
| MENU+Right | sends `HOTKEY key=slot_next` |
| MENU+Up | sends `HOTKEY key=perf_more` |
| MENU+Down | sends `HOTKEY key=perf_less` |

`perf_more` and `perf_less` are for the performance overlay's level. The
slots and the level are the launcher's. A `SAVE` with `preview=` also writes
the frame there.

Fast forward and rewind each start at their first step. Each goes up a step
after 1 s held, and again after 2.5 s held:

- fast forward: 2x, 3x, 4x;
- rewind: 1x, 2x, 4x.

Each stops when either button is let go. When both are held, the one pressed
last runs.

Select alone still reaches the game, but held back. The game gets it in one
of three ways:

- Select is let go first: the game gets a 4-frame press.
- Any button but L1, R1, L2 and R2 goes down: the game gets Select at once.
  Those four are the hotkeys'.
- Select is held for 250 ms: the game gets it then.

These hotkeys replace upstream's MENU+R1 speed step.

- **Ours:** `src/rikugame_hotkeys.[ch]`.
- **Hooks:**
  - In `src/main.c`:
    - `rg_hotkeys_frame` in the frame loop, in place of upstream's MENU+R1
      step;
    - its `hide`, with `chord_hold`;
    - the speeds and events, applied beside MENU's handling;
    - `rg_hotkeys_reset` at the start and at each resume, where fast forward
      and rewind end;
    - `rg_hotkeys_rewind_ended` at the oldest state;
    - the preview on `SAVE`.
  - `diatom_env_give` (`src/env.c`, `src/diatom.h`): buttons the core sees
    though they are up.
  - `rg_hotkeys_live_hide` in `src/env.c`'s `cb_input_state`: a chord button
    pressed after the frame's check, while the game polls, stays hidden.
- **Checks:** `make check-hotkeys` (`test/hotkeys_test.c`) plays the chords
  frame by frame.

## The performance overlay

The ARC-S port draws a performance overlay in four levels, as the Steam
Deck's:

1. Off.
2. FPS in the top-left corner.
3. FPS, the frame time, and a graph of the last frames' times. In the graph
   the core's share is green, a frame that missed its refresh is red, and a
   line marks one frame.
4. Full: a panel down the left side. It adds:
   - the core's time and the drawing's time a frame;
   - the CPU: all, each core, its clock and its temperature. The clock is
     yellow when cooling holds it down;
   - the GPU: this process's busy share, its clock and its temperature;
   - free memory;
   - the battery: its draw in watts and the time left;
   - the sound queue and drops;
   - missed refreshes;
   - the overlay's own cost.

**Text.** The text is Fira Sans at 15 pixels, drawn through SDL_ttf. TortOS
ships Fira Sans beside its own face. Each glyph sits on the line's baseline.
Digits sit in cells as wide as the widest digit, so a number holds still.
Without the font file, the text is a 5x7 font of our own at twice its size.

**Recording.** TortOS chooses the level, and whether to record, in
`/tmp/arcs-perf` (`PERF_FILE`). A recording writes each turn and each
reading to a pair of CSV files a game, in `.userdata/arcs/perf`. At its end
it writes a `.summary` of key=value lines for TortOS's Performance page:

- the average and lowest rates;
- the share at full speed;
- missed refreshes;
- the core's time;
- the hottest CPU and GPU;
- the battery's draw off the charger.

**Threads.** A sampling thread runs at a lower priority. Twice a second it
reads the device's files and draws the panel. The presenting thread uploads
the panel and draws the graph each frame.

Panfrost's profiling is on only for Full or a recording. Captures leave the
overlay out.

- **Ours:**
  - `port/arcs_perf.h`: the faces, the panels, the graph and the parsers;
  - in `port/arcs.c`: the sampling thread, the recording, `perf_prepare` and
    `draw_perf`.
- **Hooks:**
  - `diatom_port_perf_turn` (`include/diatom_port.h`, its weak default in
    `src/main.c`). Each turn of the frame loop calls it with the turn's time
    in the core, the whole turn, frames, refreshes, the mode, the game's
    rate and the sound queue;
  - `perf_core` in that loop;
  - SDL_ttf in the `Makefile` for `PORT=arcs`.
- **Checks:** `make check-perf` (`test/perf_test.c`):
  - It draws each level over a 640x480 stand-in, in both faces. Fira Sans is
    drawn when TortOS is beside this checkout and SDL_ttf is here. The
    pictures are in `build/<port>/perf-*.ppm`.
  - It reads the device's `/proc/stat` and Panfrost fdinfo.

## Play recorded and replayed

### Recording

The ARC-S port records a game's performance (The performance overlay).
While it does, the frame loop records the game's input beside it, in two
files:

- `<recording>.state` is the core's state at the next frame.
- `<recording>.input` is a text file.

The head of the `.input` file gives:

- the core, the game and the shelf;
- the rate, the clock and the zone (`TZ`);
- how many times the core had run;
- each port's device;
- the disc;
- every core option.

Its lines give, by frame:

- the buttons each port was answered, when they change;
- whether the core is told its frames are shown. Fast forward's unshown
  frames are not;
- plugs, option changes, disc swaps, resets and states loaded;
- a hash of the picture every 60 frames.

A frame is one `retro_run` played forwards. Fast forward's unshown frames
count.

Buttons are taken before each frame and at each of the core's input polls,
by asking `cb_input_state`. So the launcher's map, turbo and the host's
chords are in them. The core is answered from what was taken.

Two more kinds of state are saved, as `<recording>.<n>.state`: a state
loaded during the recording, and the state a rewind left.

Each state taken is loaded straight back into the core. Play then goes on
from a restored state, as a replay will.

### Replay

`RUN` with `replay=<recording>` plays the recording again:

- The recording's options, ports, disc and zone take the place of the
  launcher's.
- Its state is loaded after the warmup. The warmup is one frame longer when
  the recording began on a run of the other parity.
- The core is told each frame is shown or not, as the recording's was.
- The core is answered from the recorded buttons, whatever the pads hold.
  MENU and Select's fast forward still work. In fast forward the core draws
  every frame the recording's drew.
- Each picture's hash is compared.
- The game ends at the recording's end, as if the player quit.

A replay runs on a copy of the core's file:

- The copy is in `.cores` beside the recording.
- It is made once the recording has been read, and once for each version of
  the core.
- It is loaded apart from the one the player's games run on.
- It has a save folder of its own in `/tmp/diatom-replay`, emptied before
  each replay.

During a replay, diatom:

- reads no battery save and writes none;
- takes no state from the launcher and writes none;
- loads no achievements;
- keeps no rewind;
- refuses `SETOPT`, `SETDISC`, `SAVE`, `LOAD` and `SETCHEEVOS`.

A `RUN` whose core or game isn't the recording's is refused before its game
loads. They are matched by the files' names.

A recording made on another version of the core is replayed. The replay
reads its states itself (`state_read`). It asks only that the core's name is
the same, and leaves the rest to the core's `unserialize`. A game's own
states keep `diatom_state_load`'s rule, the exact version.

The port records a replay as `<game> (replay)`. Its summary adds
`replay=1`, `replay_of=`, `replay_frames=`, `replay_compared=` and
`desync_frame=`. `desync_frame=` is the first frame whose picture differed,
or `none`.

### The clock

While a recording or a replay runs, diatom's own `time()` gives two answers:

- The core's code gets the recording's clock plus the frames played at the
  game's rate.
- Everyone else gets the real time.

The ARC-S's link exports it (`--export-dynamic-symbol=time`), so the cores
find it before libc's.

### Without a launcher

Three environment variables are for tests:

- `DIATOM_REPLAY=<recording>` replays a recording.
- `DIATOM_REPLAY_RECORD=<recording>` records on a port that records nothing.
- `DIATOM_REPLAY_PRESS` holds buttons down in it.

### Files

- **Ours:**
  - `src/rikugame_replay.[ch]`. The format is in the header's head;
  - `rg_ports_device` and `rg_ports_replay` (`src/rikugame_ports.[ch]`);
  - `rg_disc_state`, `rg_disc_path` and `rg_disc_replay`
    (`src/rikugame_disc.[ch]`);
  - in `port/arcs.c`: `diatom_port_recording`, `diatom_port_replay`,
    `diatom_port_replay_result` and the summary's lines;
  - `REPLAY_REQUEST_FILE` in `port/arcs_shared.h`, for the launcher.
- **Hooks:**
  - In `src/main.c`:
    - `rg_replay_run` and the session's paths, at `RUN`;
    - `rg_replay_failed`, after `diatom_env_bind`;
    - `rg_replay_started`, after the ports;
    - `rg_replay_begin`, after the warmup;
    - `rg_replay_turn`, `rg_replay_frame` and `rg_replay_ran`, in the frame
      loop. `rg_replay_frame`'s `told` goes to `diatom_env_frame_shown`;
    - `rg_replay_video`, in `diatom_on_video`;
    - `rg_replay_reset`, at both resets;
    - `SETCHEEVOS`;
    - `rg_replay_stop`, at the game's end and after `run_session`.
  - In `src/env.c`:
    - `rg_replay_polled`, `rg_replay_latched` and `rg_replay_input`, in the
      input callbacks;
    - `rg_replay_save_dir`;
    - `rg_replay_bind`, in `diatom_env_bind`.
  - In `src/save.c`:
    - `rg_replay_on`, in `diatom_save_init` and `diatom_state_save`;
    - `rg_replay_holds` and `rg_replay_loaded`, in `diatom_state_load`.
  - In `src/options.c`:
    - `rg_replay_holds`, in `diatom_options_set`;
    - `diatom_options_at` (`src/diatom.h`);
    - `MAX_PENDING`, as many as a core's options.
  - `replay` in `diatom_msg` and `src/proto.c`.
  - The three port hooks in `include/diatom_port.h`.
  - The link flag and `check-replay` in the `Makefile`.
- **Checks:**
  - `make check-replay` (`test/replay_test.c`) runs a made-up core. Its
    state and picture follow everything a recording keeps.
    - The core is recorded through buttons, an option change, a multitap, a
      reset, a state loaded, unshown frames, a rewind and a disc swap.
    - The file is read for each kind of line.
    - The recording is replayed on the core started afresh, with other
      options and with buttons held. The replay ends on the same frame, in
      the same state, with every hash the same.
    - A changed button is told apart.
    - Another core's recording is refused, and another game's.
    - The recorder's state loads as diatom's own.
    - The recording replays the same on a core that says another version,
      where a game refuses its state.
    - It does not replay on a core of another name.
  - `make check-saves` (`test/saves.py`) replays a recording in the desktop
    diatom.
    - A launcher's `resume=`, `exit_state=`, `preview=` and `cheevos=` are
      set.
    - `SAVE`, `SETOPT` and `LOAD` are sent during the replay, and `SAVE`
      from its menu.
    - Every picture is the recording's.
    - The save folder and the games are byte for byte as before. The save
      folder holds a `.srm` and the file the core writes there itself.
    - The recording's folder has only the core's copy more.

## The disc mark

A core's lights come through libretro's LED interface. Two of them go to
the port:

- LED 1 is the drive's light, as Beetle PSX and Genesis Plus GX Wide number
  it.
- LED 2 is the Famicom Disk System's disk and side, which our Nestopia
  patch adds: 0 for none, then 1A, 1B, 2A...

The ARC-S port shows a mark in the bottom-right corner while the drive's
light is on, and for 0.4 s after. The mark is a small disc. On the Famicom
Disk System it is the system's yellow card.

- The disc turns. Two bands of light sweep round it once in 1.4 s.
- The card flickers. Its label carries the side: A or B, with the disk's
  number before it from the second disk on. The card shows steady for 1.5 s
  when the side changes.

Both are drawn smooth each frame into a small texture.

A core may send a still picture as a dupe, with no pixels. While something
drawn over the game moves (the mark, the performance overlay, a notice or
the blinking battery dot), the ARC-S port draws the shown frame again for a
dupe, at most 30 times a second, so the overlay goes on over the still
picture.

The mark shows when TortOS asks for it in `/tmp/arcs-disc` (`DISC_FILE`).
Captures leave it out. The game's summary says how many times the drive
lit.

- **Ours:**
  - `src/rikugame_disc.[ch]`: the interface, and the weak
    `diatom_port_disc_led` and `diatom_port_disc_side`;
  - `port/arcs_disc.h`: the marks' pictures;
  - in `port/arcs.c`: `disc_refresh`, `disc_shown` and `draw_disc`;
    `overlay_moves` and `redraw_front` for a dupe.
- **Hooks:**
  - `RETRO_ENVIRONMENT_GET_LED_INTERFACE` in `src/env.c`;
  - `diatom_port_disc_led` and `diatom_port_disc_side` in
    `include/diatom_port.h`;
  - `rg_disc_reset` at a game's end in `src/main.c`.
- **Checks:** `make check-disc` (`test/disc_test.c`):
  - It checks the pictures: clear corners and hole, a solid face, the light
    moving, a whole turn coming back, and the card's sides differing.
  - It draws a turn of the disc and the card's four labels
    (`build/<port>/disc.ppm`).

## Games on several discs

diatom takes libretro's disk control interface: the old one, and the
extended one (version 1). The interface is kept for each core, as its
options are, since cores stay loaded.

- **`DISCS`.** Once a game runs on more than one disc (an .m3u), diatom says
  `DISCS` with the count, the disc in and its path. A game on one disc is
  `DISCS count=0`.
- **`SETDISC index=` during a game.** It opens the tray, puts that disc in,
  and closes the tray after a second of play (`RG_DISC_TRAY_US`). That is
  long enough for the game to see the tray open. A turn counts for at most
  `RG_DISC_TURN_MAX_US`, so the in-game menu's time counts for none.
- **`SETDISC` between games, with the disc's `path=`.** It sets the disc the
  next game starts on (`set_initial_image`). It is for a game resumed from a
  state made on a later disc.
- **`DISC`.** It asks for `DISCS` again.

TortOS chooses the disc (its Disc row) and remembers the disc last in.

- **Ours:** `src/rikugame_disc.[ch]`, with the lights.
- **Hooks:**
  - In `src/env.c`:
    - `RETRO_ENVIRONMENT_GET_DISK_CONTROL_INTERFACE_VERSION`,
      `RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE` and
      `RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE`;
    - `rg_disc_bind`, in `diatom_env_bind`.
  - In `src/core.c`: `rg_disc_before_load`, between `retro_init` and the
    load.
  - In `src/main.c`:
    - `rg_disc_started`, after the save and state;
    - `rg_disc_tick`, each turn;
    - `DISC` and `SETDISC`, in `state_plane_msg`;
    - `rg_disc_reset`, at the end and after each `RUN`. A disc chosen for a
      game that never started is forgotten.
  - The two verbs in `src/proto.c` and `src/diatom.h`.
- **Checks:** `make check-discs` (`test/discs_test.c`) covers:
  - the starting disc;
  - a swap;
  - the tray closing after a second of play, not before and not during the
    menu;
  - one interface a core;
  - the old interface.

## Rewind

Rewind is held on Select+L1 (Hotkeys). While it runs, the game runs
backwards, muted. At the oldest state rewind stops and the game plays on,
until L1 is pressed again.

- Every frame, the core's state goes into a 32 MB ring.
- A state is stored as the change from the last one: the two are XORed, and
  runs of zeros are coded.
- The two state buffers start zeroed, so the bytes a core never writes stay
  equal and code to nothing.
- Each rewound frame drops as many states as its speed, then loads the
  newest left.
- Rewind is off when a state is over 2 MB, as the PlayStation's, the Saturn's and the ST-V's are.
- In fast forward, only the first frame of each refresh is saved.

Settings come from the environment (`src/rewind.h`). `REWIND x=N` (0 for
off) goes to the launcher on every change, as `SPEED x=N` does.

- **Ours:** `src/rewind.[ch]`.
- **Hooks**, all in `src/main.c`:
  - the start, after the warmup;
  - a capture after each core frame;
  - the rewind step in the frame loop;
  - `rewind_emit`;
  - the summary line at the game's end.
- **Checks:** `make check-rewind` (`test/rewind_test.c`) round-trips the
  codec.

## Fast forward

Snes9x and FBNeo ask GET_AUDIO_VIDEO_ENABLE every frame, and skip drawing
when video is off. In fast forward, diatom answers "video off" for frames
that won't be shown. Those cores then skip drawing them, as they do under a
frame skip. A core that never asks is unaffected.

The frame loop's turn holds an unshown frame's estimated cost to a shown
frame's. So one stalled unshown frame can't end unshown frames for the rest
of the game.

- **Ours:** none.
- **Hooks:**
  - `g_av_asked`, `g_video_on` and their reset in `diatom_env_bind`
    (`src/env.c`);
  - `unshown_est` in the frame loop's turn (`src/main.c`).
- **Checks:** none.

## External controllers

USB pads on the OTG port and Bluetooth pads play as player 1, beside the
built-in controls. Pads start at the first game, not at diatom's start.

`port/arcs_pads.h` reads them through SDL's game controller layer. That
layer knows a pad from one of three sources:

- SDL's own layouts;
- automatic layouts for pads the kernel names;
- the community list that `SDL_GAMECONTROLLERCONFIG_FILE` names.

`port/arcs_pads.h` turns each pad into the built-in pad's key codes, by
position.

A pad's buttons skip the launcher's per-system map. That map is laid out for
the ARC's six buttons. They reach the core by the identity map: East A,
South B, North X, West Y. MENU and its chords see both.

SDL lists a DualShock 4's or DualSense's motion sensors and touchpad as pads
of their own. They are skipped.

A pad's key carries its Bluetooth address, so two pads of the same model are
two players.

- **Ours:** `port/arcs_pads.h`; `diatom_port_input_state_ext`
  (`port/arcs.c`).
- **Hooks:**
  - `cb_input_state` (`src/env.c`) answers those bits by the identity map.
    The rest then goes through the launcher's map;
  - `diatom_port_input_state_ext`'s weak default (`src/env.c`).
- **Checks:** `make check-padrules` and `make check-pads` (Local
  multiplayer).

## Local multiplayer

Ports 1 to 3 are made joypads for players 2 to 4. `cb_input_state` answers
them from `diatom_port_input_state_player`, by the identity map.

On the cores listed in `src/rikugame_ports.c` (Yabanjin), those ports start
empty. Each gets its joypad when a pad claims that player
(`diatom_port_player_claimed`), as if a pad were plugged in.

The ARC-S port claims players by press:

- The first external pad joins player 1.
- The next pads are players 2 to 4.
- A pad that goes keeps its player.

The launcher's Reassign arrives as `/tmp/arcs-pads-assign`.

When a player's pad goes mid-game, the port taps MENU and writes the pad to
`/tmp/arcs-pads-lost`, for the launcher to say whose it is. A replay plays
on instead: the launcher would stop it at that MENU.

The device's own input nodes are found by name, so a pad plugged in at boot
can't take their place.

The rules are in `port/arcs_pads_rules.h`, apart from SDL and the files.
They cover:

- a pad's key;
- which player it claims;
- Reassign's lines;
- a pad gone while paused;
- where its buttons go.

The head of that file gives the three `/tmp/arcs-pads*` formats, who writes
and reads each, and how.

- **Ours:**
  - `port/arcs_pads.h` and `port/arcs_pads_rules.h`. They are the same files
    as TortOS's `src/device/` copies;
  - `src/rikugame_ports.[ch]`: the empty ports, and the weak
    `diatom_port_player_claimed`;
  - `diatom_port_input_state_player` and `diatom_port_player_claimed`
    (`port/arcs.c`).
- **Hooks:**
  - `rg_ports_players` for ports 1 to 3, and `rg_ports_frame` in the main
    loop (`src/main.c`);
  - `diatom_port_input_state_player` and its weak default (`src/env.c`).
- **Checks:**
  - `make check-padrules` (`test/pads_rules_test.c`) runs the rules on
    made-up pads: press to claim, four players, reconnect, a pad seen twice,
    two of one model, no unique id, Reassign, and gone while paused.
  - `make check-pads` compares the copies with TortOS's.

## Multitaps

Three multitaps are libretro port devices, not core options:

| Core | Multitap | Device | Port |
|---|---|---|---|
| Snes9x | multitap | 257 | 1 |
| Genesis Plus GX | Team Player | 1537 | 0 |
| Genesis Plus GX | EA 4-Way Play | 1025 | both |

TortOS sends them as made-up options, `rikugame_port<N>=<device>`.
`diatom_options_set` hands these to `src/rikugame_ports.c` before the core's
options see them.

At load, ports 1 to 3 are made joypads first. Then the devices sent are set
(`rg_ports_start`). They are forgotten when the game ends or fails to start
(`rg_ports_stop`).

Four cores' adapters are core options and need nothing here: Nestopia's,
Beetle SuperGrafx's, PCSX ReARMed's and Yabanjin's
(`yabanjin_multitap_port1`).

- **Ours:** `src/rikugame_ports.[ch]`.
- **Hooks:**
  - two calls in `src/main.c` around the game, and `rg_ports_stop` after
    each `RUN`;
  - one call in `src/options.c`.
- **Checks:** none.

## The NTSC look

This is the Video Signal of every console shelf but the NES's. The launcher
holds the cores' own filters off, those of Genesis Plus GX and Snes9x, so
only this one draws. The NES keeps Nestopia's: it makes the picture from the
NES's palette entries, which only the core has. `src/rikugame_ntsc.c` applies blargg's (`vendor/blargg`,
LGPL 2.1) to each frame the core hands over. It draws straight into the
frame diatom keeps.

Each core takes the filter that fits it, by the name it gives at load:

- **Genesis Plus GX and PicoDrive** take the Mega Drive's, as Genesis Plus
  GX chooses them: `md_ntsc` at 320 wide, `sms_ntsc` at 256. A Master
  System with its side borders hidden, at 248 or 240, takes `sms_ntsc` too.
- **Beetle SuperGrafx and Snes9x** take `snes_ntsc`. It is exact at 256
  wide, which has the same 5.37 MHz pixel clock on the PC Engine and the
  SNES. It is an approximation in 352 and 512, as Mesen2's is.
  512 is the SNES's hi-res.
- **The PlayStation and Saturn** (PCSX ReARMed, Yabanjin) span both
  clocks, so each width takes the nearer filter:
  - `snes_ntsc` at 256;
  - `md_ntsc` from 289 to 400 (320, 352, 368). It is exact at 320;
  - their hi-res modes (512 to 704) stay unfiltered.

blargg's code makes the tables. Kernels of our own (`md_row`, `snes_row`,
`snes_row_hires`) draw `md_ntsc`'s and `snes_ntsc`'s frames from them. The
kernels give the same pixels as his blitters, bit for bit. They work four
output pixels at a time in GCC vector types: NEON on the devices, SSE on a
PC.

The tables differ in their colours:

- `md_ntsc`'s table has an entry for every 15-bit colour
  (`md_ntsc_init_rgb15`). His has the Mega Drive's 512.
- `snes_ntsc` keeps his 4 bits of red and blue and 5 of green.
- `sms_ntsc` draws with his blitter.

**RF** is Composite as it leaves a modulator and a TV's tuner: less sharp,
with more of the colour carrier left in the picture. `RF_FROM_COMPOSITE`
(`src/rikugame_ntsc.c`) moves five of Composite's settings: sharpness and
resolution down, artifacts, fringing and bleed up. It does so on every
filter, so RF differs from Composite on the Sega clock as on the Nintendo
one. On the Nintendo clock (`snes_ntsc`) the two fields are not merged
either, as in Snes9x's RF. Each frame then shows its own burst phase, and the
colour fringes crawl. blargg's Mega Drive filters keep one phase, so its
fringes stay still.

The launcher sends `rikugame_ntsc=composite|svideo|rgb|monochrome|rf`. The
tables are made at load and when the signal changes, never on a game frame.
`rg_ntsc_setups` gives a signal's setups, for diatom and for the check.

- **Ours:**
  - `src/rikugame_ntsc.[ch]`;
  - `test/ntsc_test.c`;
  - `test/ntsc_ref.h`: his blitters, called as diatom called them;
  - `test/ntsc_frames.h`;
  - `test/ntsc_bench.c`.
- **Hooks:**
  - `md_ntsc_init_rgb15`, added to `vendor/blargg/md_ntsc.[ch]`;
  - `rg_ntsc_frame` in `diatom_on_video`, which leaves a filtered frame
    uncopied;
  - `rg_ntsc_core` at load;
  - `rg_ntsc_stop` at the game's end and after each `RUN` (`src/main.c`);
  - `diatom_options_set` (`src/options.c`);
  - `check-ntsc` and `$(BUILD)/ntsc-bench` (`Makefile`).
- **Checks:**
  - `make check-ntsc` draws every family, signal and width twice: with his
    blitters and with the kernels. It compares each pixel, under
    AddressSanitizer. The frames are noise, every colour at every place in a
    chunk, two-colour patterns, shaded ramps and a made-up game screen.
  - Each core's name is checked to take its family's filters.
  - It also runs his `md_ntsc` blitter on the 15-bit table. That table's
    entries for black, white and the six colours between are checked against
    his own table's.
  - `make PORT=arcs build/arcs/ntsc-bench` builds the benchmark that times
    both on the device.

## The handhelds' palettes, colour correction and blending

`src/rikugame_lcd.c` works on each frame a core hands over, before diatom
keeps it. Any Look draws over the result.

- **Palettes** recolour the grey games. The Game Boy's four shades come from
  Gambatte with its colorization off. They take one of Super-Bit-Shader's palettes (Frost, Jade, Sunset,
  Avocado) or one of Gambatte's (DMG, Pocket, Light, Swampy Ogre, DMG-GOLD,
  BGB). Beetle NeoPop's eight shades take Frost, Jade or Sunset.
  Super-Bit-Shader's are the colours its presets show, of its "Color
  Corrected" pictures. Each pixel
  takes a colour by its luma. Only a frame that is all grey takes the
  palette. A colour frame passes unchanged.
- **Colour correction** gives a colour screen the dimmer colours of its LCD.
  The Game Boy Color takes Pokefan531's `gbc-color`. The Advance and the
  Game Gear take his `gba-color`. The Neo Geo Pocket Color takes `gbc-color`,
  then his `vba-color`. The settings are Super-Bit-Shader's. The Advance,
  which it has no preset for, takes the Game Gear's.
- **Blending** mixes each picture with those before it, as mGBA's libretro port
  does:
  - Simple is half this picture and half the last. A sprite drawn every other
    frame looks half there, steadily.
  - Smart is Simple only where a pixel alternates between pictures, so motion
    isn't blurred.
  - LCD Ghosting fades the last four pictures, as a slow LCD does.
  - LCD Ghosting (Fast) is half this picture and half the mix shown before.

  Gambatte's accurate ghosting (77f2567) swaps the weights of the last picture
  and the third. The order here is mGBA's. Blending comes after the palette and
  the colour correction.

Palettes and colour correction are tables of the 65,536 RGB565 colours, made
when an option or the core changes. A frame is looked up pixel by pixel. The
handhelds have 15-bit colour at most, so nothing is lost on the way in.
An XRGB8888 frame goes through RGB565 and back, to the same colours.
Super-Bit-Shader's Game Gear dither smoothing is not carried over.

The launcher sends:

- `rikugame_palette=off|frost|jade|sunset|avocado|dmg|pocket|light|ogre|gold|bgb`;
- `rikugame_color_correction=off|on|gbc|gba|ngpc|gg`. `on` is the core's own
  screen, where it has one: Beetle NeoPop's and Genesis Plus GX's;
- `rikugame_blend=off|simple|smart|ghost|ghost_fast`.

- **Ours:** `src/rikugame_lcd.[ch]`, `test/lcd_test.c`.
- **Hooks:**
  - `rg_lcd_frame` in `diatom_on_video`, before the NTSC look;
  - `rg_lcd_core` at load;
  - `rg_lcd_stop` at the game's end and after each `RUN` (`src/main.c`);
  - `diatom_options_set` (`src/options.c`);
  - `check-lcd` (`Makefile`).
- **Checks:** `make check-lcd` runs made-up frames through each table: the
  shades of Gambatte and Beetle NeoPop, colour frames left alone,
  rows longer than the picture, six colours through each colour correction,
  blending over several pictures, and an XRGB8888 frame. The expected colours come from a model
  of Super-Bit-Shader's GLSL and of Gambatte's rounding to 5 bits.

## The cores opened at start

diatom opens only the cores of TortOS's shelves, not every file in the cores
folder: `PREMAP cores=nestopia,snes9x,...` names them, by short name. `src/rikugame_cores.c` keeps the list.

- A `PREMAP` with no `cores=` opens the whole folder, as upstream does.
- With `DIATOM_CORES_NAMED` in the environment, none is opened when no
  `PREMAP` comes. TortOS's ARC-S `launch.sh` sets it.
- A core not opened at start is opened by the `RUN` that asks for it.

- **Ours:** `src/rikugame_cores.[ch]`, `test/cores.py`.
- **Hooks:**
  - `rg_cores_wanted` in `diatom_core_premap` (`src/core.c`);
  - `rg_cores_name` at `PREMAP` (`src/main.c`) and `cores=` (`src/proto.c`);
  - `SRC` and `check-cores` (`Makefile`).
- **Checks:** `make check-cores`.

## Save states kept by core

A state loads only on the core and version that wrote it. `src/rikugame_states.c`
keeps each core's states apart, so a shelf can change core without losing any.
At a game's start, once its core is loaded:

- A state the core would refuse moves, with its picture, to
  `cores/<core name and version>/` in the same folder. The folder's name has
  FAT's forbidden characters as `_`.
- This core's states kept there move back, where their slot is empty.

The files in their usual place are then always the playing core's. The
launcher's paths do not change. A state's header says whose it is, by
`diatom_state_load`'s own rule. A state moved aside replaces only an older one
of the same core, game and slot. Nothing else is deleted.

The header keeps 31 characters of the core's version. A longer version, as a
test build's with its git hash, is cut alike before the two are compared.

The sort covers the auto state and slots 1 to 9 of one game. It needs an auto
state's path, `<game>.auto.state`, in `RUN`'s `exit_state=` or `resume=`. A
replay skips it. `STATES` tells the launcher that files moved.

Battery saves (`.srm`) are not sorted: every core shares them. So is a Game Boy
cartridge's clock (The cartridge's clock).

- **Ours:** `src/rikugame_states.[ch]`, `test/states_test.c`.
- **Hooks:**
  - `rg_states_sort` before the state is loaded (`src/main.c`);
  - `rg_state_owner` (`src/save.c`);
  - the version cut in `version_twins`, and the header's names ended in
    `diatom_state_load` (`src/save.c`);
  - `SRC` and `check-states` (`Makefile`).
- **Checks:** `make check-states` switches pretend cores and versions through
  the real save and load, with a power cut between a picture and its state.

## The cartridge's clock

A cartridge's clock (`RETRO_MEMORY_RTC`) is kept beside the battery save.

- Gambatte's is `<game>.rtc`, the 8 bytes of the clock's start. A longer
  file gives its first 8.
- Any other core's is `<game>.<core>.rtc`, as the layouts differ.
- It is written with each battery save and at the game's end. A blank clock
  makes no file.
- A replay reads and writes none.

- **Ours:** `src/rikugame_clock.[ch]`, `test/clock_test.c`.
- **Hooks:**
  - `rg_clock_start` in `diatom_save_init`, `rg_clock_stage` in
    `diatom_save_tick`, `rg_clock_write` in the writer, `rg_clock_flush` in
    `diatom_save_flush` and `rg_clock_stop` in `diatom_save_shutdown`
    (`src/save.c`);
  - `SRC`, `check-clock`, `check-replay` and `check-states` (`Makefile`).
- **Checks:** `make check-clock` runs pretend cores through the real save code:
  Gambatte's file and a longer one, other cores apart, a game with no battery
  save and a replay.

## Zips and resident cores

`src/core.c` honours libretro's `block_extract`. A core that wants the
archive gets the zip whole: FBNeo's arcade sets are many files.

A core given a zipped game in memory gets the inner file's name as its path,
in the zip's folder. Nestopia loads the disk BIOS only for a path ending in
`.fds`.

Upstream holds up to 30 resident cores (`DIATOM_MAX_CORES`). The ARC-S ships
12. Past the bound, a core takes the slower path that restarts the screen for
each game.

A geometry change a core makes after its game's last frame is dropped before
the next load, so the next game starts at its own size.

- **Ours:** none.
- **Hooks:**
  - `block_extract` and the inner file's name (`src/core.c`);
  - `diatom_env_forget_geometry` (`src/env.c`, `src/diatom.h`), called
    before each load (`src/core.c`).
- **Checks:** upstream's `make check-core` and `make check-options`, with our
  hooks stubbed in `test/core_test.c` and `test/options_test.c`.

## USB DAC

A USB-C DAC on the OTG port is a fourth output, beside the speaker, the
headphones and HDMI. It is used when the launcher sends `usb`.

It has its own level, `usb=N` in `/tmp/arcs-levels`. It has its own software
volume, "USB Playback Volume" (plastron's `asound.conf`).

A DAC refuses its first stream and takes the next. So `usb` is tried once
more after 300 ms before falling back to the speaker.

- **Ours:** `port/arcs.c`.
- **Hooks:** `src/levels.c`: `diatom_port_level_moved`'s weak default, and
  the loop that reads a level the port moved afresh.
- **Checks:** none.

## Shared with the launcher

`port/arcs_shared.h` holds what the ARC-S port and TortOS must agree on:

- the volume windows;
- the backlight's rungs;
- the `/tmp` files between them and their formats;
- the levels file;
- the HDMI cable's debounce;
- the HDMI mode picked.

Text files in `/tmp` are written whole (`arcs_write_whole`), so a reader
never sees half of one.

A resident diatom is one started with `--socket`. It writes its pid to
`/tmp/diatom.pid` as its port starts (`pid_tell` in `port/arcs.c`). TortOS's
launch.sh and launcher read it there. So a diatom the launcher started
itself is found as launch.sh's is.

- **Ours:**
  - `port/arcs_shared.h`, the same file as TortOS's
    `src/device/arcs_shared.h`;
  - `pid_tell` (`port/arcs.c`).
- **Hooks:** none.
- **Checks:**
  - `make check-shared` (`test/shared_test.c`) runs its parsers and writers.
  - `make check-pads` compares it with TortOS's copy.

## Protocol messages within their buffer

`diatom_proto_send` refuses a message longer than its 1 KB buffer. It
refuses the whole message and logs it: cut short, it would read as a valid
line. Upstream's writes its newline past the buffer.

- **Ours:** none.
- **Hooks:** `diatom_proto_send` (`src/proto.c`).
- **Checks:** `make check-protosend` (`test/proto_send_test.c`) sends short,
  at-the-limit and longer messages under AddressSanitizer.

## Battery saves in every game

`diatom_save_init` clears the writer's two flags before it starts the writer
thread. Upstream's leaves both set:

- `g_stop` stays set from the game before. From a process's second game, the
  thread ends at once, and a save changed during play is never written.
- `g_pending` stays set. The game after that has its `.srm` written from a
  buffer nothing has filled.

A write that fails is tried again. The writer thread notes the failure
(`g_unwritten`). The next tick, a second later, writes the save though the
RAM hasn't changed since. So does the flush at the game's end. Upstream's
counts a save as written once it is handed to the thread.

- **Ours:** none.
- **Hooks:** `diatom_save_init`, `writer`, `diatom_save_tick` and
  `diatom_save_flush` (`src/save.c`).
- **Checks:** `make check-saves` (`test/saves.py`, on `test/batterycore.c`):
  - three games in one diatom, each `.srm` its own;
  - a write that fails, written again by a tick, and by the flush.

## Every game's load lines

A core's INFO lines are dropped while a game runs. Upstream's quiet starts
before the first game's frames and never ends, so a resident core's second
game logs nothing of its load. Each game's load lets them through again, and
the quiet starts again before its first frame.

- **Ours:** none.
- **Hooks:** `run_session_inner` (`src/main.c`) lowers the quiet.
- **Checks:** none.

## Benchmarks

`diatom_audio_drift_stats` gives rate control's mean over a session. It is
printed after its last-sync figure. `diatom_port_session_summary` logs how
frames met the screen. A session's frame rate stops at its last frame, before
the exit's saves and preview.

- **Ours:** `diatom_port_session_summary` (`port/arcs.c`).
- **Hooks:**
  - `diatom_audio_drift_stats` (`src/audio.c`);
  - the summary's call and weak default (`src/main.c`);
  - `t_stop`, the clock read after the last frame (`src/main.c`).
- **Checks:** none.

## Checks

`make check` stays offline. Its integration tests run against the desktop
build only if one is there. `check-saves` takes about 15 s then.

`make check-all` runs everything, so nothing passes by not running:

1. It builds the desktop diatom, the stub core and the battery core.
2. It runs every check, `check-pads` included.
3. It runs the markers' check.

`check-cheevos` links `-lm`, as rcheevos uses `fmod`.

The integration tests run the desktop diatom with SDL's dummy video and audio,
so a check opens no window and plays no sound.

- **Ours:** the `test/` files named above.
- **Hooks:**
  - `Makefile` (`check`, `check-all`, our targets, `$(BATTERY)`).
  - `test/stateplane.py`: SDL's dummy drivers, as `test/proto.py` has them.
- **Checks:** `make check-all`.

## Markers

Every change to one of upstream's code files carries a `RikuGame` marker.
The marker takes one of three forms:

- a `RikuGame:` comment over a block;
- a trailing `RikuGame` on a changed line;
- a marker line just above lines that can't carry a comment.

Files wholly ours carry none.

- **Ours:** `tools/rikugame-marks.py`.
- **Hooks:** none.
- **Checks:** `make check-all` runs it against the merge base with
  `origin/main`.

## Docs

Upstream's `README.md` carries two parts of ours: a banner above its first
line, and a section at its end, "RikuGame: plans and known issues". The text
between is upstream's.

`THIRD-PARTY.md` gains sections for what the branch adds: stb_image,
blargg's NTSC filters, Super-Bit-Shader's palettes and SDL2_ttf.

- **Ours:** `RIKUGAME.md`, `DECISIONS.md`.
- **Hooks:** the banner and the last section of `README.md`; four sections
  of `THIRD-PARTY.md`.
- **Checks:** none.

## About this project

RikuGame was built with AI assistance throughout: the code, kernel and build
changes were written by AI coding agents (Anthropic's Claude Opus and Claude
Fable, via Claude Code), working under my direction. I chose the approach, made the design
decisions, and tested every change on real hardware, but I did not write the
code by hand, and it has not been reviewed line by line by an experienced
developer.

RikuGame is an unofficial personal port. It is not affiliated with or
endorsed by Eric Reinsmidt (TortOS, diatom, plastron), the ROCKNIX team, or
Anbernic. Please don't report RikuGame problems to them; their projects
aren't responsible for changes made here.

## Credits

diatom is Eric Reinsmidt's (https://github.com/ericreinsmidt/diatom). Its
third-party code is in `THIRD-PARTY.md`. TortOS's `CREDITS.md` credits
everything else RikuGame is built on, the libretro cores' authors among
them.
