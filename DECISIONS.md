# Decisions: diatom on the RG ARC-S

Why the ARC-S port is the way it is, with the measurement or source behind
each choice. RIKUGAME.md maps where we differ from upstream; RECORDS.md
(outside the repos) keeps the full dated history.

## Presentation

- **OpenGL ES on a GBM surface, page-flipped by a thread, the blit on the
  GPU.** The CPU blit measured 7.7 ms a frame here, against a SNES core that
  already takes 10.5.
- **The panel's colour matrix costs nothing measurable:** 8.69 ms a frame
  with it, 8.86 without, the same within noise (tuned by eye and measured
  2026-10-07). The ARC-S's image carries no `/etc/panel-color`, so no
  colours are corrected there; none have looked off.
- **The scanout format is ARGB8888**; anything else was refused with EINVAL.
- **HDMI asks for 60 Hz**, matching TortOS: SDL's size-only choice had lit
  1080p30 and 720p50 on an LG TV (2026-11-09).
- **The HDMI cable is read from sysfs, not by probing the TV:** 1000 reads
  took 70 ms (2026-11-01).

## Audio

- **The buffer is 4096 frames, the Brick's figure:** about 85 ms at 48 kHz,
  rate control holding it near half. Measured 2026-10-01 through the desktop
  port and dmix: 1,200 frames of Contra, nothing dropped, the queue between
  131 and 2912.
- **A USB DAC's open is retried once, 300 ms later.** A KTMicro adapter
  refuses its first stream ("unable to start PCM stream", Broken pipe) and
  takes the next, however long it has been plugged in (aplay, 0.4 s apart,
  2026-11-07). Without the retry, the sound fell back to the speaker until
  TortOS retried 5 s later.
- **The volume windows match TortOS's** (its DECISIONS.md, Sound): the Pixel
  2's, checked on the ARC-S (2026-11-14). Kept as attenuation from raw 255,
  as the launcher's shared ladder arithmetic was written that way.

## Input

- **Buttons by the codes each cap sends**, measured with evtest on
  2026-10-30: A, B, X, Y send EAST, SOUTH, NORTH, WEST (305, 304, 307, 308).
- **Input nodes found in one pass, closing none:** each close waits out an RCU
  grace period, 10 to 50 ms while the boot is busy; the old scan spent about
  190 ms in close() (2026-10-02).
- **Built-in devices matched by name too:** a GameSir pad plugged in at boot
  took their places (2026-11-08).
- **SDL's signal handlers are off:** SDL swallowed SIGTERM before diatom's own
  handler saw it (2026-08-30).
- **The Saturn's players 2-4 ports start empty and are plugged in on a claim:**
  with a joypad on every port, Virtual On's device select waited for Start on
  port 2 as well, as a Saturn with two pads would (2026-11-19). Saturn only:
  on the other systems every port is a joypad from the start.

## Performance overlay

- **Four levels as the Steam Deck's, recording to CSV** (Bap, 2026-11-23).
- **A smooth face, not a pixel font** (Bap: the 5x7 font at twice its size
  was too blocky). TortOS's Josefin Sans came first; its pointed M and N
  draw a pixel low at 16 pixels (half-lit tips), in SDL_ttf's own rendering
  too, so EMU, RAM and VSYNC looked uneven. **Fira Sans** at 15 pixels (Bap,
  2026-11-24, from Fira, Noto, DejaVu and Roboto side by side): flat
  capitals, compact, so the panel stays narrow. Its figures are
  proportional, so digits sit in cells as wide as the widest. The 5x7 font
  stays for a card without the file.
- **Drawn as two textures:** the panel, drawn by the sampling thread twice a
  second, and the graph, drawn and uploaded each frame. Drawing them in
  rectangles would be thousands of draw calls a frame. On the device
  (ActRaiser, Full and recording): 0.2-0.3 ms a frame in the presenting
  thread, 1-3 ms each half second in the sampling thread, 60.10 fps against
  60.10 (2026-11-23).
- **A summary beside each recording**, written when it closes, so Over The
  Hare's Performance page lists recordings without reading every CSV. A
  recording cut short (a power-off) has none; the page works it out from its
  system.csv. The battery's draw counts readings off the charger only:
  while charging, the reading is the charge.
- **GPU busy from Panfrost's own count** of this process's fragment and
  vertex time, which it keeps only with profiling on: on for Full or a
  recording.

## Hotkeys

- **Select, not MENU, for fast forward, rewind, quick save and load; none
  for players 2 to 4** (Bap, 2026-11-23). Held, with a ramp (1 s and 2.5 s),
  not stepped by presses: stepping went through every speed to reach off, so
  rewind couldn't stop where it was wanted.
- **Select held back from the game until it is a press of its own:** passed
  at once, every hotkey would show the game a Select press first (Super
  Metroid's Select changes the weapon). 250 ms, or any other button, makes it
  the game's, so a held Select and Select+Start still work.

## NTSC look (32X, PC Engine, PlayStation, Saturn)

- **Tables are built while the game is paused.** snes_ntsc's take about 50
  ms; built on the next frame, they stalled the paced loop until its catch-up
  overflowed the audio (2026-11-11).
- **Kernels of our own, for the cost** (2026-11-26). The filter runs inside
  the core's `retro_run`, so its time is the frame's. All of it was blargg's
  inner loop: for each output pixel 8 scalar loads (12 in hi-res) from
  tables of 64-bit entries, a scalar clamp and a scalar pack, about 33
  instructions. His sum, turned around, has each input pixel add a run of
  14 or 16 consecutive entries to consecutive output pixels, so a running
  sum in vectors does it with 9 vector loads for 4 pixels (md_ntsc), and the
  clamp and pack go 8 at a time; the pixels' table offsets are worked out
  for the whole row first, 8 at a time. aarch64 instructions a frame
  (gcc 15.2 `-O2 -mcpu=cortex-a55`, counted under qemu-user, composite, a
  game-like frame), his blitters then the kernels:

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
  his blitters read nothing above bit 31 (the sums wrap the same way and the
  clamp and pack look no higher), so the tables are repacked: snes_ntsc's
  8 MB to 5.1 MB. Cachegrind's model of a 32 KB L1 and a 512 KB last level,
  on noise, the worst case: last-level misses a 256x224 frame 142 k to
  101 k.
- **Vector types, not NEON intrinsics.** The same source is NEON on the
  devices and SSE on a PC, so `make check-ntsc` on the PC tests the code the
  device runs; the aarch64 build passed the same test under qemu-user. NEON's
  own narrowing and shift-and-insert would pack 8 pixels in about 4
  instructions fewer of some 70, not worth a second path the PC cannot test.
- **Drawn straight into the kept frame.** The filtered frame went to a
  buffer of the look's own and was then copied whole (287 KB at 320x224);
  it is drawn where diatom keeps it.
- **On the emulation thread still.** A worker would need a core to itself,
  and Yabanjin's threads (three band workers, VDP1, sound) already fill the
  four.
- **The PlayStation's and Saturn's hi-res modes stay unfiltered.** With the
  kernels a 704x480 frame costs 6.0 M instructions, a little more than a
  320x240 one cost with blargg's blitters (5.1 M) and four times what it
  costs now; hi-res is also where the Saturn core has the least time to
  spare.
- **sms_ntsc keeps blargg's blitter:** only PicoDrive's 256-wide mode uses
  it.
- **md_ntsc with every 15-bit colour** (Bap saw bands on Sexy Parodius'
  Konami logo, Saturn and PlayStation, 2026-11-26). blargg's md_ntsc looks a
  pixel up by the top 3 bits of each channel, the Mega Drive's 512 colours:
  the consoles' 32 greys, each as a flat field, came out as 8 (green 0 0 0 0
  7 7 7 7 15 15 15 15 24 ...), with every signal, from his blitters and the
  kernels alike. The logo's frame from Yabanjin has 248 colours, 58 after
  that index. Not the RGB565 output: a flat 15-bit colour fits it exactly.
  `md_ntsc_init_rgb15` makes his table for all 32768 colours (4.2 MB in our
  order, 8.4 MB more while it is made, about half of snes_ntsc's time to
  make); the kernel's loop is the same (1.46 M instructions at 320x240).
  What it costs is the cache: cachegrind's model (32 KB L1, 512 KB last
  level), last-level misses a 320x240 frame, 512 colours then 15-bit: the
  logo 0 and 1.6 k; a game's title screen 30 and 94; ramps through 4800
  colours, shaded polygons at their worst, 2.2 k and 18.5 k; noise 4 k and
  135 k.
- **The whole table's lines asked for ahead** (2026-11-26). On the ARC-S at
  1.8 GHz the 15-bit table cost Burning Rangers' hangar (352x224, 2591
  colours) 2.22 ms a frame against 1.01 with 512 colours, shaded ramps 2.13
  against 0.90, noise 18.4 against 2.0; the made-up game screen the same
  0.86. The cache model's last-level misses on the hangar, 12.4 k against
  1.1 k, put a miss at about 107 ns: one after another, each waited for.
  The frame itself (0.47 MB in and out) pushes the table's lines out of a
  512 KB cache between frames, so no layout of whole entries keeps 2591
  colours in it. The row's table offsets are known before its kernel runs,
  so each pixel's line is prefetched 16 pixels ahead and the misses overlap;
  and an entry is two cache lines, an even pixel's and an odd pixel's (the
  odd pixels' sums kept apart and joined two pixels along), where it was
  three with both read across them. 1.58 M instructions at 320x224 against
  1.36 M. The pixels are the whole table's, as before. On the ARC-S at
  1.8 GHz, 16 pixels ahead (32 and 64 a little slower): the hangar 1.15 ms,
  shaded ramps 1.05, the game screen 0.93, noise 2.18 (512 colours: 1.00,
  0.90, 0.85, 2.00; blargg's blitter and the copy before it: 2.54, 2.31,
  2.07, 4.36). Two small tables (red with green, then blue) were tried and
  dropped: 1.96 ms on the hangar, 1.46 on the game screen, and a step off
  in a channel on a third of a game's pixels.
- **snes_ntsc keeps blargg's 13 bits** (4 of red and blue, 5 of green): a
  table of every 15-bit colour at its three burst phases would be 20 MB. The
  PlayStation's and Saturn's 256-wide modes are rare, and the PC Engine is a
  9-bit machine.

## Games on several discs

- **A disc chosen, then a second of play with the tray open** before it
  closes (Bap, 2026-11-25). A swap done in one step while the game is paused
  gives it no frame with the tray open, so a game waiting for "open the lid"
  might not see a change. Yabanjin's `set_image_index` also wants the tray
  open first.
- **The disc a game starts on comes from the launcher** (`set_initial_image`,
  as RetroArch does): Yabanjin's and PCSX ReARMed's states don't say which
  disc was in, so a disc-2 state resumed with disc 1 in reads the wrong disc.
- **Kept a core**, as cores stay loaded: a core declares the interface once,
  at `retro_init`, and the next game on another core must not reach it.

## Fast forward

- **An unshown frame's estimate is held to a shown frame's.** A turn runs a
  frame unshown while its averages say one more unshown and the shown one
  still fit in the two periods (31.7 ms on the ARC-S). The unshown average
  is fed by unshown frames alone, so once it passed the budget less a shown
  frame, no frame ran unshown again and it never came down: every turn one
  frame, 0.50x at 2x, 3x and 4x until the game ended. Burning Rangers on
  Yabanjin (shown 10.5 ms, unshown about 9) did it in play, 2026-11-27,
  after one unshown frame of about half a second (the summary's "79.7 ms
  unshown", an eighth of it); what stalled that frame isn't known. The same
  turn rule in the Saturn bench's harness, on the ARC-S from that session's
  state at 4x: 1.50x; with one unshown frame held 560 ms, 0.50x from then on
  (unshown 77.9 ms); with the estimate held, 1.16x over the second of the
  stall and 1.50x after.

## Play recorded and replayed

- **Recorded with the performance recording, replayed in the real diatom**
  (Bap, 2026-11-27): a benchmark that is the player's own play, on the
  device's screen, sound and governor, and the same file read by the
  Saturn's headless bench.
- **Buttons as the core was answered, not the pads.** Asked through
  `cb_input_state` for the RetroPad's 16 ids on each port, before the frame
  and at each input poll, so the launcher's map, turbo, suppression and the
  given Select are in them. While recording the core is answered from what
  was taken, so the file is what it saw even when a pad moves between two of
  its questions.
- **The core told a frame is shown as the recording's was.** What a core
  leaves out of an unshown frame is its own business (Yabanjin has an option
  for its sprites, `yabanjin_frameskip_sprites`), so a frame fast forward
  ran unshown runs unshown in the replay, at whatever speed the replay runs.
- **Each state taken is loaded straight back.** Yabanjin 0.5.2 on the
  ARC-S, Astal from power-on, 2400 frames with scripted presses
  (2026-11-27): replayed from a state the recorded game had only saved, 2 of
  38 pictures differed from the recording's (the first at frame 1140), the
  same two in two replays in diatom and one in the headless bench; with the
  state loaded back as it was taken, all 38 were the same in both. A core's
  state doesn't hold all a running core does, so both sides go on from the
  restored one.
- **The warmup a frame longer for a recording begun on an even run.**
  Burning Rangers, 4500 frames from power-on (2026-11-27): in diatom all 66
  pictures were the recording's; in the headless bench, which loaded the
  state with no frame run before it, 11 differed, every one a 704x448
  interlaced picture, and none once it ran diatom's three warmup frames
  first. Yabanjin keeps the field it weaves from outside its state, and it
  alternates each run. So the head has the core's runs before the recording
  (counted by its input polls), and a replay runs one more warmup frame when
  their parity differs from its own. A recording begun at run 2004, 2999
  frames with 43 interlaced pictures: all the same in both.
- **No hash of frame 0.** In that recording frame 0 alone differed, in both:
  the replay's first picture after its state was still 320x224, the size of
  the warmup's, where the recorded game's was the game's own.
- **A replay's core is a copy of the file, loaded apart.** Yabanjin asks for
  the save folder once, at `retro_init`, and writes the game's backup RAM
  there itself a second after the game writes it, and at unload: on the
  resident core a replay would put the recording's saves over the player's.
  A copy at another path is another library to the dynamic linker (a link to
  the same file is not), so it carries nothing over from the player's games
  and takes the replay's folder whenever it asks. It takes one of the 16
  resident places for each core replayed: with the 12 cores the ARC-S ships,
  the fifth core replayed in one boot is refused (`core_missing`,
  `src/core.c`).
- **A replay crosses versions of a core; play doesn't** (2026-11-28). A
  state's header has the core's version, and Yabanjin's has its commit
  ("0.5.2 (Yabause 0.9.15) 4d7624f1"), so a recording made on one build
  loaded no state on the next, where comparing the two builds on the same
  play is what the recorder is for. A replay never touches the player's
  data, and a state the core can't take ends it at once, so its own reader
  asks for the same core by name and lets `unserialize` decide. In play a
  refused state is the safe answer (the game starts normally), so
  `diatom_state_load` is unchanged.
- **As many pending options as a core has options** (96, upstream's 32): a
  replay sets every option its recording had off its default before the
  core declares any, and the 33rd was refused.
- **The replay's save folder emptied before each replay.** A core's own
  files from one replay (Yabanjin's backup RAM) were read by the next. What
  the loaded copy keeps in its own memory between replays stays.
- **The copy on the recording's card, not in `/tmp`** (2026-11-28). `/tmp`
  is memory: FBNeo's 81 MB stayed there until the next boot, on 1 GB with
  no swap. A file on the card is mapped from the page cache, which the
  kernel gives back when memory is short, and is copied once, not at each
  boot. The recording is read first, so one that can't be replayed costs no
  copy.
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
- **Text, one line an event.** Read by diatom, TortOS (the head), the
  workspace's bench and the Saturn's headless one; a recording cut short by
  a power-off still replays to its last whole line. A last line without its
  end is left out: `e 200` cut to `e 20` ended a replay at frame 20, and a
  cut hash would count as a picture that differs (2026-11-28).

## A game that never started

- **Its ports, NTSC look and starting disc are dropped after the `RUN`,**
  as its options are (2026-11-28). They were dropped at a game's end only:
  on the desktop, `SETOPT rikugame_port1=257`, a `RUN` whose ROM is missing,
  then a `RUN` with nothing sent gave the second game device 257 on port 1.
  TortOS sends `rikugame_port<N>` for the SNES and Mega Drive shelves only.

## Battery saves

- **The writer's flags cleared at each game's start** (2026-11-28). Three
  games in one desktop diatom, on a stub core that changes its battery RAM
  at frame 30: upstream's code wrote the first `.srm`, never made the
  second, and wrote the third from `g_staging` as `malloc` returned it (a
  heap pointer in its first bytes). Resume states hide it on the device, as
  a state carries the RAM. With the flags cleared, all three are right.
- **A failed write noted, not the shadow held back.** The shadow is what
  the tick compares the RAM against each frame, and the writer thread works
  from its own copy, so the thread only says its write failed; the tick and
  the flush then write again whatever the comparison says.

## Rewind

- **One capture per host turn, even in fast forward.** Each save cost Snes9x
  about 1.5 ms; fast forward runs several frames a turn.
- **Cost:** measured headless 2026-11-07, saving and coding at most about 2
  ms a frame outside the PlayStation, whose state (4,352 KB) is over the 2 MB
  limit, so rewind is off there.

## Cores

- **Up to 16 resident cores,** each with its own option table: the ARC-S
  ships more cores than upstream's 8.

## Port hooks

- **Weak defaults stay beside their callers** (`main.c`, `env.c`,
  `levels.c`, or our own files). Moving them into one file would edit
  upstream files and cost a conflict on every merge; `grep -rn 'weak' src`
  lists the whole optional surface.

## The pid file

- **The resident diatom writes `/tmp/diatom.pid` itself** (2026-11-28).
  Upstream's launch.sh writes it for the diatom it starts; the launcher
  starts one too after a crash (`respawn_resident`) and writes nothing. The
  file then named a dead process: the launcher could send no SIGTERM or
  SIGKILL to a core wedged in `retro_run`, and launch.sh, finding no diatom
  by the file, started a second one beside the first when the launcher next
  restarted (seen on the ARC-S, 2026-11-08). Written in our port, so
  upstream's launcher and script stay as they are. Resident is read from the
  command line (`--socket`), as the port isn't told.
