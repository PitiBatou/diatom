# Decisions: diatom on the RG ARC-S

The choices behind the ARC-S port, each with its reason and the measurement
or source it rests on. [RIKUGAME.md](RIKUGAME.md) maps where the branch
differs from upstream.

## Presentation

- **OpenGL ES on a GBM surface, page-flipped by a thread, the blit on the
  GPU.** A CPU blit takes 7.7 ms a frame on the ARC-S, beside a SNES core
  that takes 10.5.
- **The panel's colour matrix costs nothing measurable:** 8.69 ms a frame
  with it, 8.86 without, the same within noise. The ARC-S's image carries
  no `/etc/panel-color`, so no colours are corrected there.
- **The scanout format is ARGB8888;** the display refuses any other with
  EINVAL.
- **HDMI asks for 60 Hz,** matching TortOS: SDL's choice by size alone
  lights 1080p30 and 720p50 on an LG TV.
- **The HDMI cable is read from sysfs, not by probing the TV:** 1000 reads
  take 70 ms.

## Audio

- **The buffer is 4096 frames, the Brick's figure:** about 85 ms at 48 kHz,
  rate control holding it near half. Through the desktop port and dmix,
  1,200 frames of Contra drop nothing, the queue between 131 and 2912.
- **A USB DAC's open is retried once, 300 ms later.** A KTMicro adapter
  refuses its first stream ("unable to start PCM stream", Broken pipe) and
  takes the next, however long it has been plugged in (aplay, 0.4 s
  apart). Without the retry the sound stays on the speaker until TortOS
  retries 5 s later.
- **The volume windows match TortOS's** (its DECISIONS.md, Sound): the
  Pixel 2's, which suit the ARC-S. They are attenuation from raw 255, as
  the launcher's shared ladder arithmetic is.

## Input

- **Buttons by the codes each cap sends** (evtest on the ARC-S): A, B, X, Y
  send EAST, SOUTH, NORTH, WEST (305, 304, 307, 308).
- **Input nodes found in one pass, closing none:** each close waits out an
  RCU grace period, 10 to 50 ms while the boot is busy; a scan that opens
  and closes every node spends about 190 ms in close().
- **Built-in devices matched by name too:** by number alone, a GameSir pad
  plugged in at boot takes their places.
- **SDL's signal handlers are off:** SDL swallows SIGTERM before diatom's
  own handler sees it.
- **The Saturn's players 2-4 ports start empty and are plugged in on a
  claim:** with a joypad on every port, Virtual On's device select waits
  for Start on port 2 as well, as a Saturn with two pads would. Saturn
  only: on the other systems every port is a joypad from the start.

## Performance overlay

- **Four levels as the Steam Deck's, recording to CSV.**
- **Fira Sans at 15 pixels, not a pixel font:** the 5x7 font at twice its
  size is too blocky. Fira Sans has flat capitals and is compact, so the
  panel stays narrow; Josefin Sans, TortOS's face, has a pointed M and N
  that draw a pixel low at 16 pixels (half-lit tips), in SDL_ttf's own
  rendering too, so EMU, RAM and VSYNC look uneven. Fira's figures are
  proportional, so digits sit in cells as wide as the widest. The 5x7 font
  stays for a card without the file.
- **Drawn as two textures:** the panel, drawn by the sampling thread twice
  a second, and the graph, drawn and uploaded each frame. Drawn in
  rectangles they would be thousands of draw calls a frame. On the ARC-S
  (ActRaiser, Full and recording): 0.2-0.3 ms a frame in the presenting
  thread, 1-3 ms each half second in the sampling thread, 60.10 fps
  against 60.10.
- **A summary beside each recording,** written when it closes, so Over The
  Hare's Performance page lists recordings without reading every CSV. A
  recording cut short (a power-off) has none; the page works it out from
  its system.csv. The battery's draw counts readings off the charger only:
  while charging, the reading is the charge.
- **GPU busy from Panfrost's own count** of this process's fragment and
  vertex time, which it keeps only with profiling on: on for Full or a
  recording.

## Hotkeys

- **Select, not MENU, for fast forward, rewind, quick save and load; none
  for players 2 to 4.** Held, with a ramp (1 s and 2.5 s), not stepped by
  presses: stepping goes through every speed to reach off, so rewind can't
  stop where it is wanted.
- **Select held back from the game until it is a press of its own:** passed
  at once, every hotkey would show the game a Select press first (Super
  Metroid's Select changes the weapon). 250 ms, or any other button, makes
  it the game's, so a held Select and Select+Start still work.

## NTSC look (32X, PC Engine, PlayStation, Saturn)

- **Tables are built while the game is paused.** snes_ntsc's take about 50
  ms; built on a game frame, they stall the paced loop until its catch-up
  overflows the audio.
- **Kernels of our own, for the cost.** The filter runs inside the core's
  `retro_run`, so its time is the frame's, and all of it is blargg's inner
  loop: for each output pixel 8 scalar loads (12 in hi-res) from tables of
  64-bit entries, a scalar clamp and a scalar pack, about 33 instructions.
  His sum, turned around, has each input pixel add a run of 14 or 16
  consecutive entries to consecutive output pixels, so a running sum in
  vectors does it with 9 vector loads for 4 pixels (md_ntsc), and the clamp
  and pack go 8 at a time; the pixels' table offsets are worked out for the
  whole row first, 8 at a time. aarch64 instructions a frame (gcc 15.2
  `-O2 -mcpu=cortex-a55`, counted under qemu-user, composite, a game-like
  frame), his blitters then the kernels:

  | Frame | Filter | blargg's | Kernels | |
  |---|---|---|---|---|
  | 320x224 | md_ntsc | 4.73 M | 1.39 M | 3.4x |
  | 320x240 | md_ntsc | 5.07 M | 1.49 M | 3.4x |
  | 352x240 | md_ntsc | 5.58 M | 1.64 M | 3.4x |
  | 368x240 | md_ntsc | 5.83 M | 1.71 M | 3.4x |
  | 256x224 | snes_ntsc | 3.85 M | 1.36 M | 2.8x |
  | 512x224 | snes_ntsc, hi-res | 6.02 M | 2.05 M | 2.9x |
  | 704x480 | snes_ntsc, hi-res | 17.71 M | 6.01 M | 2.9x |
- **32-bit table entries.** His `unsigned long` is 64 bits on aarch64, and
  his blitters read nothing above bit 31 (the sums wrap the same way and
  the clamp and pack look no higher), so the tables are repacked:
  snes_ntsc's 8 MB to 5.1 MB. Cachegrind's model of a 32 KB L1 and a 512 KB
  last level, on noise, the worst case: last-level misses a 256x224 frame
  142 k to 101 k.
- **Vector types, not NEON intrinsics.** The same source is NEON on the
  devices and SSE on a PC, so `make check-ntsc` on the PC tests the code
  the device runs; the aarch64 build passes the same test under qemu-user.
  NEON's own narrowing and shift-and-insert would pack 8 pixels in about 4
  instructions fewer of some 70, not worth a second path the PC cannot
  test.
- **Drawn straight into the kept frame.** A buffer of the look's own would
  be copied whole each frame (287 KB at 320x224).
- **On the emulation thread.** A worker would need a core to itself, and
  Yabanjin's threads (three band workers, VDP1, sound) already fill the
  four.
- **The PlayStation's and Saturn's hi-res modes stay unfiltered.** With the
  kernels a 704x480 frame costs 6.0 M instructions, a little more than a
  320x240 one with blargg's blitters (5.1 M) and four times one with the
  kernels; hi-res is also where the Saturn core has the least time to
  spare.
- **sms_ntsc keeps blargg's blitter:** only PicoDrive's 256-wide mode uses
  it.
- **md_ntsc with every 15-bit colour.** blargg's md_ntsc looks a pixel up
  by the top 3 bits of each channel, the Mega Drive's 512 colours: the
  PlayStation's and Saturn's 32 greys, each as a flat field, come out as 8
  (green 0 0 0 0 7 7 7 7 15 15 15 15 24 ...), with every signal, from his
  blitters and the kernels alike, and Sexy Parodius' Konami logo shows
  bands on both consoles. The logo's frame from Yabanjin has 248 colours,
  58 after that index. The RGB565 output is not the cause: a flat 15-bit
  colour fits it exactly. `md_ntsc_init_rgb15` makes his table for all
  32768 colours (4.2 MB in our order, 8.4 MB more while it is made, about
  half of snes_ntsc's time to make); the kernel's loop is the same (1.46 M
  instructions at 320x240). What it costs is the cache: cachegrind's model
  (32 KB L1, 512 KB last level), last-level misses a 320x240 frame, 512
  colours then 15-bit: the logo 0 and 1.6 k; a game's title screen 30 and
  94; ramps through 4800 colours, shaded polygons at their worst, 2.2 k
  and 18.5 k; noise 4 k and 135 k.
- **The whole table's lines fetched ahead.** The frame itself (0.47 MB in
  and out) pushes the table's lines out of a 512 KB cache between frames,
  so no layout of whole entries keeps a game's colours in it (Burning
  Rangers' hangar, 352x224, has 2591), and a miss costs about 107 ns when
  each is waited for in turn. The row's table offsets are known before its
  kernel runs, so each pixel's line is prefetched 16 pixels ahead and the
  misses overlap; and an entry is two cache lines, an even pixel's and an
  odd pixel's (the odd pixels' sums kept apart and joined two pixels
  along), not three with both read across them. 1.58 M instructions at
  320x224 against 1.36 M; the pixels are the whole table's. Milliseconds a
  frame on the ARC-S at 1.8 GHz:

  | | Hangar | Shaded ramps | Game screen | Noise |
  |---|---|---|---|---|
  | blargg's blitter and a copy, 512 colours | 2.54 | 2.31 | 2.07 | 4.36 |
  | Kernels, 512 colours | 1.00 | 0.90 | 0.85 | 2.00 |
  | Kernels, 15-bit, no prefetch | 2.22 | 2.13 | 0.86 | 18.4 |
  | Kernels, 15-bit, prefetched 16 ahead | 1.15 | 1.05 | 0.93 | 2.18 |

  32 and 64 pixels ahead are a little slower. Two small tables (red with
  green, then blue) are slower, 1.96 ms on the hangar and 1.46 on the game
  screen, and a step off in a channel on a third of a game's pixels.
- **snes_ntsc keeps blargg's 13 bits** (4 of red and blue, 5 of green): a
  table of every 15-bit colour at its three burst phases would be 20 MB.
  The PlayStation's and Saturn's 256-wide modes are rare, and the PC Engine
  is a 9-bit machine.

## Games on several discs

- **A disc chosen, then a second of play with the tray open** before it
  closes. A swap done in one step while the game is paused gives it no
  frame with the tray open, so a game waiting for "open the lid" might not
  see a change. Yabanjin's `set_image_index` also wants the tray open
  first.
- **The second is play, not time:** a turn counts for 100 ms at most, so
  time spent in the in-game menu doesn't close the tray.
- **The disc a game starts on comes from the launcher**
  (`set_initial_image`, as RetroArch does): Yabanjin's and PCSX ReARMed's
  states don't say which disc was in, so a disc-2 state resumed with disc 1
  in reads the wrong disc.
- **Kept a core,** as cores stay loaded: a core declares the interface
  once, at `retro_init`, and the next game on another core must not reach
  it.

## Fast forward

- **An unshown frame's estimate is held to a shown frame's.** A turn runs a
  frame unshown while its averages say one more unshown and the shown one
  still fit in the two periods (31.7 ms on the ARC-S). The unshown average
  is fed by unshown frames alone, so once it is over the budget less a
  shown frame, no frame runs unshown again and it never comes down: every
  turn one frame, 0.50x at 2x, 3x and 4x until the game ends. One stalled
  unshown frame is enough: Burning Rangers on Yabanjin (shown 10.5 ms,
  unshown about 9) after a single unshown frame of about half a second.
  The same turn rule in the Saturn bench's harness, on the ARC-S from that
  game's state at 4x: 1.50x; with one unshown frame held 560 ms, 0.50x
  from then on (unshown average 77.9 ms); with the estimate held, 1.16x
  over the second of the stall and 1.50x after.

## Play recorded and replayed

- **Recorded with the performance recording, replayed in the real
  diatom:** a benchmark that is the player's own play, on the device's
  screen, sound and governor, and the same file read by the Saturn's
  headless bench.
- **Buttons as the core was answered, not the pads.** Taken through
  `cb_input_state` for the RetroPad's 16 ids on each port, before the frame
  and at each input poll, so the launcher's map, turbo, suppression and the
  given Select are in them. While recording the core is answered from what
  was taken, so the file is what it saw even when a pad moves between two
  of its questions.
- **The core told a frame is shown as the recording's was.** What a core
  leaves out of an unshown frame is its own business (Yabanjin has an
  option for its sprites, `yabanjin_frameskip_sprites`), so a frame fast
  forward ran unshown runs unshown in the replay, at whatever speed the
  replay runs.
- **Each state taken is loaded straight back.** A core's state doesn't hold
  all a running core does, so both sides go on from the restored one.
  Yabanjin 0.5.2 on the ARC-S, Astal from power-on, 2400 frames with
  scripted presses: replayed from a state the recorded game only saved, 2
  of 38 pictures differ from the recording's (the first at frame 1140),
  the same two in two replays in diatom and one in the headless bench;
  with the state loaded back as it is taken, all 38 are the same in both.
- **The warmup a frame longer for a recording begun on an even run.**
  Yabanjin keeps the field it weaves from outside its state, and it
  alternates each run. So the head has the core's runs before the
  recording (counted by its input polls), and a replay runs one more warmup
  frame when their parity differs from its own. Burning Rangers, 4500
  frames from power-on: in diatom all 66 pictures are the recording's; in
  the headless bench, loading the state with no frame run before it, 11
  differ, every one a 704x448 interlaced picture, and none with diatom's
  three warmup frames run first. A recording begun at run 2004, 2999 frames
  with 43 interlaced pictures: all the same in both.
- **No hash of frame 0.** In that recording frame 0 alone differs, in
  both: the replay's first picture after its state is still 320x224, the
  size of the warmup's, where the recorded game's is the game's own.
- **A replay's core is a copy of the file, loaded apart.** Yabanjin asks
  for the save folder once, at `retro_init`, and writes the game's backup
  RAM there itself a second after the game writes it, and at unload: on the
  resident core a replay would put the recording's saves over the player's.
  A copy at another path is another library to the dynamic linker (a link
  to the same file is not), so it carries nothing over from the player's
  games and takes the replay's folder whenever it asks. It takes one of the
  16 resident places for each core replayed: with the 12 cores the ARC-S
  ships, the fifth core replayed in one boot is refused (`core_missing`,
  `src/core.c`).
- **A replay crosses versions of a core; play doesn't.** A state's header
  has the core's version, and Yabanjin's has its commit ("0.5.2 (Yabause
  0.9.15) 4d7624f1"), so by `diatom_state_load`'s rule a recording made on
  one build loads no state on the next, where comparing two builds on the
  same play is what the recorder is for. A replay never touches the
  player's data, and a state the core can't take ends it at once, so its
  own reader asks for the same core by name and lets `unserialize` decide.
  In play a refused state is the safe answer (the game starts normally),
  so `diatom_state_load` is upstream's.
- **A recording of another core or another game is refused at `RUN`,** by
  the files' names: its state loaded into another game is garbage or a
  crash, and a crash ends every resident core with it.
- **As many pending options as a core has options** (96, upstream's 32): a
  replay sets every option its recording had off its default before the
  core declares any, and with 32 the 33rd is refused.
- **The replay's save folder emptied before each replay,** so a core's own
  files from one replay (Yabanjin's backup RAM) aren't read by the next.
  What the loaded copy keeps in its own memory between replays stays.
- **The copy on the recording's card, not in `/tmp`.** `/tmp` is memory:
  FBNeo's 81 MB would stay there until the next boot, on 1 GB with no swap.
  A file on the card is mapped from the page cache, which the kernel gives
  back when memory is short, and is copied once, not at each boot. The
  recording is read first, so one that can't be replayed costs no copy.
- **The clock by frames, for the core alone.** Yabanjin's SMPC reads
  `time(NULL)` at each status request. diatom's own `time()` answers a
  caller inside the core's file (`dladdr` on the return address) with the
  recording's clock plus frames over the game's rate; the port's file names
  and everything else keep the real time. The device's ld (binutils 2.44)
  takes `--export-dynamic-symbol=time`. While recording, the player's own
  game keeps that clock: fast forward puts it ahead and the in-game menu
  behind, and at the recording's end it steps to the real time, back after
  fast forward. Record is for benchmark runs.
- **The picture hashed as the core gave it,** before the NTSC look, every
  60 shown frames: a replay under another look or on another screen still
  compares. 64 bits over 8-byte words; a 704x480 frame is 676 KB.
- **States written by a thread.** A Saturn state is 10 MB; taken on the
  frame loop, written off it.
- **A replay plays on when a player's pad goes:** the MENU tap that tells
  the launcher whose pad it is would end the replay.
- **Text, one line an event.** Read by diatom, TortOS (the head), the
  benchmark scripts and the Saturn's headless bench; a recording cut short
  by a power-off still replays to its last whole line. A last line without
  its end is left out: `e 200` cut to `e 20` would end a replay at frame
  20, and a cut hash would count as a picture that differs.

## A game that never started

- **Its ports, NTSC look and starting disc are dropped after the `RUN`,**
  as its options are. Dropped at a game's end only, they wait for whatever
  loads next: on the desktop, `SETOPT rikugame_port1=257`, a `RUN` whose
  ROM is missing, then a `RUN` with nothing sent gives the second game
  device 257 on port 1. TortOS sends `rikugame_port<N>` for the SNES and
  Mega Drive shelves only.

## Battery saves

- **The writer's flags cleared at each game's start.** Three games in one
  desktop diatom, on a stub core that changes its battery RAM at frame 30:
  upstream's code writes the first `.srm`, never makes the second, and
  writes the third from `g_staging` as `malloc` returned it (a heap pointer
  in its first bytes). Resume states hide it on the device, as a state
  carries the RAM. With the flags cleared, all three are right.
- **A failed write noted, not the shadow held back.** The shadow is what
  the tick compares the RAM against each frame, and the writer thread works
  from its own copy, so the thread only says its write failed; the tick and
  the flush then write again whatever the comparison says.

## Rewind

- **One capture per host turn, even in fast forward.** Each save costs
  Snes9x about 1.5 ms; fast forward runs several frames a turn.
- **Off for the PlayStation:** its state (4,352 KB) is over the 2 MB limit.
  On the other systems, headless, saving and coding cost at most about 2 ms
  a frame.

## Cores

- **Up to 16 resident cores,** each with its own option table: the ARC-S
  ships 12, more than upstream's 8.

## Port hooks

- **Weak defaults stay beside their callers** (`main.c`, `env.c`,
  `levels.c`, or our own files). Moving them into one file would edit
  upstream files and cost a conflict on every merge; `grep -rn 'weak' src`
  lists the whole optional surface.

## The pid file

- **The resident diatom writes `/tmp/diatom.pid` itself.** Upstream's
  launch.sh writes it for the diatom it starts; the launcher starts one too
  after a crash (`respawn_resident`) and writes nothing. The file then
  names a dead process: the launcher can send no SIGTERM or SIGKILL to a
  core wedged in `retro_run`, and launch.sh, finding no diatom by the file,
  starts a second one beside the first when the launcher next restarts.
  Written in our port, so upstream's launcher and script stay as they are.
  Resident is read from the command line (`--socket`), as the port isn't
  told.
