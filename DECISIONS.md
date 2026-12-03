# Decisions: diatom on the RG ARC-S

These are the choices behind the ARC-S port. Each has its reason, and the
measurement or source it rests on. [RIKUGAME.md](RIKUGAME.md) maps where the
branch differs from upstream.

## Presentation

- **OpenGL ES on a GBM surface. A thread flips the pages, and the GPU does
  the blit.** A CPU blit takes 7.7 ms a frame on the ARC-S. A SNES core
  beside it takes 10.5.
- **The panel's colour matrix costs nothing measurable.** A frame takes
  8.69 ms with it and 8.86 without, the same within noise. The ARC-S's
  image carries no `/etc/panel-color`, so no colours are corrected there.
- **The scanout format is ARGB8888.** The display refuses any other with
  EINVAL.
- **HDMI asks for 60 Hz,** matching TortOS. SDL's choice by size alone
  lights 1080p30 and 720p50 on an LG TV.
- **The HDMI cable is read from sysfs, not by probing the TV.** 1000 reads
  take 70 ms.

## Audio

- **The buffer is 4096 frames, the Brick's figure.** That is about 85 ms at
  48 kHz. Rate control holds it near half. Through the desktop port and
  dmix, 1,200 frames of Contra drop nothing, and the queue stays between
  131 and 2912.
- **A USB DAC's open is retried once, 300 ms later.** A KTMicro adapter
  refuses its first stream ("unable to start PCM stream", Broken pipe) and
  takes the next. It does so however long it has been plugged in (aplay,
  0.4 s apart). Without the retry, the sound stays on the speaker until
  TortOS retries 5 s later.
- **The volume windows match TortOS's** (its DECISIONS.md, Sound). They are
  the Pixel 2's, which suit the ARC-S. They are attenuation from raw 255,
  as the launcher's shared ladder arithmetic is.

## Input

- **Buttons by the codes each cap sends** (evtest on the ARC-S). A, B, X
  and Y send EAST, SOUTH, NORTH and WEST (305, 304, 307, 308).
- **Input nodes found in one pass, closing none.** Each close waits out an
  RCU grace period: 10 to 50 ms while the boot is busy. A scan that opens
  and closes every node spends about 190 ms in close().
- **Built-in devices matched by name too.** By number alone, a GameSir pad
  plugged in at boot takes their places.
- **SDL's signal handlers are off.** SDL swallows SIGTERM before diatom's
  own handler sees it.
- **The Saturn's ports for players 2-4 start empty and are plugged in on a
  claim.** With a joypad on every port, Virtual On's device select waits
  for Start on port 2 as well, as a Saturn with two pads would. This is for
  the Saturn only. On the other systems every port is a joypad from the
  start.

## Performance overlay

- **Four levels as the Steam Deck's, recording to CSV.**
- **Fira Sans at 15 pixels, not a pixel font.**
  - The 5x7 font at twice its size is too blocky.
  - Fira Sans has flat capitals and is compact, so the panel stays narrow.
  - Josefin Sans is TortOS's face. Its pointed M and N draw a pixel low at
    16 pixels, with half-lit tips, in SDL_ttf's own rendering too. So EMU,
    RAM and VSYNC look uneven.
  - Fira's figures are proportional, so digits sit in cells as wide as the
    widest.
  - The 5x7 font stays for a card without the file.
- **Drawn as two textures.** One is the panel, drawn by the sampling thread
  twice a second. The other is the graph, drawn and uploaded each frame.
  Drawn in rectangles, they would be thousands of draw calls a frame. On
  the ARC-S (ActRaiser, Full and recording):
  - 0.2-0.3 ms a frame in the presenting thread;
  - 1-3 ms each half second in the sampling thread;
  - 60.10 fps against 60.10.
- **A summary beside each recording,** written when it closes. Over The
  Hare's Performance page then lists recordings without reading every CSV.
  A recording cut short (a power-off) has none. The page works it out from
  its system.csv. The battery's draw counts readings off the charger only:
  while charging, the reading is the charge.
- **GPU busy from Panfrost's own count** of this process's fragment and
  vertex time. Panfrost keeps that count only with profiling on. So
  profiling is on for Full or a recording.

## Hotkeys

- **Select, not MENU, for fast forward, rewind, quick save and load. None
  for players 2 to 4.** They are held, with a ramp (1 s and 2.5 s), not
  stepped by presses. Stepping goes through every speed to reach off, so
  rewind can't stop where it is wanted.
- **Select held back from the game until it is a press of its own.** Passed
  at once, every hotkey would show the game a Select press first. Super
  Metroid's Select changes the weapon. 250 ms, or any other button, makes
  it the game's. So a held Select and Select+Start still work.

## NTSC look

- **One filter for every console but the NES.** Genesis Plus GX's own
  filter and armSNES's are held off by the launcher, so the look is the
  same on every core. Genesis Plus GX gets md_ntsc and sms_ntsc as it chose
  them itself; armSNES gets snes_ntsc as Snes9x did. armNES keeps its own,
  which needs the NES's palette entries.

- **Tables are built while the game is paused.** snes_ntsc's take about
  50 ms. Built on a game frame, they stall the paced loop until its
  catch-up overflows the audio.
- **Kernels of our own, for the cost.** The filter runs inside the core's
  `retro_run`, so its time is the frame's. All of that time is blargg's
  inner loop. For each output pixel it does 8 scalar loads (12 in hi-res)
  from tables of 64-bit entries, a scalar clamp and a scalar pack: about 33
  instructions.

  His sum can be turned around. Each input pixel then adds a run of 14 or
  16 consecutive entries to consecutive output pixels. A running sum in
  vectors does that with 9 vector loads for 4 pixels (md_ntsc). The clamp
  and pack go 8 at a time. The pixels' table offsets are worked out for the
  whole row first, 8 at a time.

  The table gives aarch64 instructions a frame, for his blitters and then
  for the kernels. They are built with gcc 15.2 `-O2 -mcpu=cortex-a55` and
  counted under qemu-user, with composite, on a game-like frame.

  | Frame | Filter | blargg's | Kernels | |
  |---|---|---|---|---|
  | 320x224 | md_ntsc | 4.73 M | 1.39 M | 3.4x |
  | 320x240 | md_ntsc | 5.07 M | 1.49 M | 3.4x |
  | 352x240 | md_ntsc | 5.58 M | 1.64 M | 3.4x |
  | 368x240 | md_ntsc | 5.83 M | 1.71 M | 3.4x |
  | 256x224 | snes_ntsc | 3.85 M | 1.36 M | 2.8x |
  | 512x224 | snes_ntsc, hi-res | 6.02 M | 2.05 M | 2.9x |
  | 704x480 | snes_ntsc, hi-res | 17.71 M | 6.01 M | 2.9x |
- **32-bit table entries.** His `unsigned long` is 64 bits on aarch64. His
  blitters read nothing above bit 31: the sums wrap the same way, and the
  clamp and pack look no higher. So the tables are repacked. snes_ntsc's
  go from 8 MB to 5.1 MB. Cachegrind's model has a 32 KB L1 and a 512 KB
  last level. On noise, the worst case, a 256x224 frame's last-level misses
  go from 142 k to 101 k.
- **Vector types, not NEON intrinsics.** The same source is NEON on the
  devices and SSE on a PC. So `make check-ntsc` on the PC tests the code
  the device runs. The aarch64 build passes the same test under qemu-user.
  NEON's own narrowing and shift-and-insert would pack 8 pixels in about 4
  instructions fewer, of some 70. That is not worth a second path the PC
  cannot test.
- **Drawn straight into the kept frame.** A buffer of the look's own would
  be copied whole each frame (287 KB at 320x224).
- **On the emulation thread.** A worker would need a core to itself.
  Yabanjin's threads (three band workers, VDP1, sound) already fill the
  four.
- **The PlayStation's and Saturn's hi-res modes stay unfiltered.** With the
  kernels, a 704x480 frame costs 6.0 M instructions. That is a little more
  than a 320x240 frame with blargg's blitters (5.1 M), and four times a
  320x240 frame with the kernels. Hi-res is also where the Saturn core has
  the least time to spare.
- **sms_ntsc keeps blargg's blitter.** Only PicoDrive's 256-wide mode uses
  it.
- **md_ntsc with every 15-bit colour.** blargg's md_ntsc looks a pixel up
  by the top 3 bits of each channel: the Mega Drive's 512 colours. So the
  PlayStation's and Saturn's 32 greys, each as a flat field, come out as 8
  (green 0 0 0 0 7 7 7 7 15 15 15 15 24 ...). This happens with every
  signal, from his blitters and the kernels alike. Sexy Parodius' Konami
  logo shows bands on both consoles. The logo's frame from Yabanjin has 248
  colours, and 58 after that index. The RGB565 output is not the cause: a
  flat 15-bit colour fits it exactly.

  `md_ntsc_init_rgb15` makes his table for all 32768 colours:

  - The table is 4.2 MB in our order.
  - It takes 8.4 MB more while it is made.
  - It takes about half of snes_ntsc's time to make.
  - The kernel's loop is the same: 1.46 M instructions at 320x240.

  What it costs is the cache. Cachegrind's model (32 KB L1, 512 KB last
  level) gives these last-level misses for a 320x240 frame:

  | Frame | 512 colours | 15-bit |
  |---|---|---|
  | The logo | 0 | 1.6 k |
  | A game's title screen | 30 | 94 |
  | Ramps through 4800 colours, shaded polygons at their worst | 2.2 k | 18.5 k |
  | Noise | 4 k | 135 k |
- **The whole table's lines fetched ahead.** The frame itself is 0.47 MB in
  and out. It pushes the table's lines out of a 512 KB cache between
  frames. So no layout of whole entries keeps a game's colours in the
  cache: Burning Rangers' hangar, at 352x224, has 2591. A miss costs about
  107 ns when each is waited for in turn.

  Two things bring the cost down:

  - The row's table offsets are known before its kernel runs. So each
    pixel's line is prefetched 16 pixels ahead, and the misses overlap.
  - An entry is two cache lines, an even pixel's and an odd pixel's. The
    odd pixels' sums are kept apart and joined two pixels along. Otherwise
    an entry would be three lines, with both pixels read across them.

  This takes 1.58 M instructions at 320x224, against 1.36 M. The pixels are
  the whole table's. Milliseconds a frame on the ARC-S at 1.8 GHz:

  | | Hangar | Shaded ramps | Game screen | Noise |
  |---|---|---|---|---|
  | blargg's blitter and a copy, 512 colours | 2.54 | 2.31 | 2.07 | 4.36 |
  | Kernels, 512 colours | 1.00 | 0.90 | 0.85 | 2.00 |
  | Kernels, 15-bit, no prefetch | 2.22 | 2.13 | 0.86 | 18.4 |
  | Kernels, 15-bit, prefetched 16 ahead | 1.15 | 1.05 | 0.93 | 2.18 |

  32 and 64 pixels ahead are a little slower. Two small tables (red with
  green, then blue) are slower too: 1.96 ms on the hangar and 1.46 on the
  game screen. They are also a step off in a channel on a third of a game's
  pixels.
- **snes_ntsc keeps blargg's 13 bits** (4 of red and blue, 5 of green). A
  table of every 15-bit colour at its three burst phases would be 20 MB.
  The PlayStation's and Saturn's 256-wide modes are rare, and the PC Engine
  is a 9-bit machine.

## Games on several discs

- **A disc chosen, then a second of play with the tray open** before it
  closes. A swap done in one step while the game is paused gives the game
  no frame with the tray open. A game waiting for "open the lid" might then
  not see a change. Yabanjin's `set_image_index` also wants the tray open
  first.
- **The second is play, not time.** A turn counts for 100 ms at most, so
  time spent in the in-game menu doesn't close the tray.
- **The disc a game starts on comes from the launcher**
  (`set_initial_image`, as RetroArch does). Yabanjin's and PCSX ReARMed's
  states don't say which disc was in. So a disc-2 state resumed with disc 1
  in reads the wrong disc.
- **Kept a core,** as cores stay loaded. A core declares the interface
  once, at `retro_init`. The next game on another core must not reach it.

## Fast forward

- **An unshown frame's estimate is held to a shown frame's.** A turn runs a
  frame unshown while its averages say that one more unshown frame and the
  shown one still fit in the two periods (31.7 ms on the ARC-S). Only
  unshown frames feed the unshown average. So once that average is over the
  budget less a shown frame, no frame runs unshown again, and the average
  never comes down. Every turn then runs one frame: 0.50x at 2x, 3x and 4x,
  until the game ends.

  One stalled unshown frame is enough. Burning Rangers on Yabanjin (shown
  10.5 ms, unshown about 9) does it after a single unshown frame of about
  half a second.

  The same turn rule runs in the Saturn bench's harness, on the ARC-S, from
  that game's state at 4x:

  - with no stall: 1.50x;
  - with one unshown frame held 560 ms: 0.50x from then on (unshown average
    77.9 ms);
  - with the estimate held: 1.16x over the second of the stall, and 1.50x
    after.

## Play recorded and replayed

- **Recorded with the performance recording, replayed in the real diatom.**
  The benchmark is then the player's own play, on the device's screen,
  sound and governor. The Saturn's headless bench reads the same file.
- **Buttons as the core was answered, not the pads.** They are taken
  through `cb_input_state` for the RetroPad's 16 ids on each port, before
  the frame and at each input poll. So the launcher's map, turbo,
  suppression and the given Select are in them. While recording, the core
  is answered from what was taken. So the file is what the core saw, even
  when a pad moves between two of its questions.
- **The core told a frame is shown as the recording's was.** What a core
  leaves out of an unshown frame is its own business. Yabanjin has an
  option for its sprites, `yabanjin_frameskip_sprites`. So a frame that
  fast forward ran unshown runs unshown in the replay, at whatever speed
  the replay runs.
- **Each state taken is loaded straight back.** A core's state doesn't hold
  all a running core does, so both sides go on from the restored one. The
  test is Yabanjin 0.5.2 on the ARC-S, Astal from power-on, 2400 frames
  with scripted presses:
  - Replayed from a state the recorded game only saved, 2 of 38 pictures
    differ from the recording's, the first at frame 1140. They are the same
    two in two replays in diatom and one in the headless bench.
  - With the state loaded back as it is taken, all 38 are the same in both.
- **The warmup a frame longer for a recording begun on an even run.**
  Yabanjin keeps the field it weaves outside its state, and the field
  alternates each run. So the head has the core's runs before the
  recording, counted by its input polls. A replay runs one more warmup
  frame when their parity differs from its own.

  Burning Rangers, 4500 frames from power-on:

  - In diatom, all 66 pictures are the recording's.
  - In the headless bench, loading the state with no frame run before it,
    11 differ. Every one is a 704x448 interlaced picture.
  - In the headless bench with diatom's three warmup frames run first, none
    differ.

  A recording begun at run 2004, 2999 frames with 43 interlaced pictures:
  all are the same in both.
- **No hash of frame 0.** In that recording frame 0 alone differs, in
  both. The replay's first picture after its state is still 320x224, the
  size of the warmup's. The recorded game's is the game's own size.
- **A replay's core is a copy of the file, loaded apart.** Yabanjin asks
  for the save folder once, at `retro_init`. It writes the game's backup
  RAM there itself, a second after the game writes it, and at unload. On
  the resident core, a replay would put the recording's saves over the
  player's.

  A copy at another path is another library to the dynamic linker. A link
  to the same file is not. So the copy carries nothing over from the
  player's games, and takes the replay's folder whenever it asks.

  The copy takes one of the 16 resident places for each core replayed. With
  the 12 cores the ARC-S ships, the fifth core replayed in one boot is
  refused (`core_missing`, `src/core.c`).
- **A replay crosses versions of a core; play doesn't.** A state's header
  has the core's version. Yabanjin's has its commit too ("0.5.2 (Yabause
  0.9.15) 4d7624f1"). So by `diatom_state_load`'s rule, a recording made on
  one build loads no state on the next. But comparing two builds on the
  same play is what the recorder is for.

  A replay never touches the player's data, and a state the core can't take
  ends it at once. So the replay's own reader asks for the same core by
  name and lets `unserialize` decide.

  In play, a refused state is the safe answer: the game starts normally. So
  `diatom_state_load` is upstream's.
- **A recording of another core or another game is refused at `RUN`,** by
  the files' names. Its state loaded into another game is garbage or a
  crash, and a crash ends every resident core with it.
- **As many pending options as a core has options** (96, upstream's 32). A
  replay sets every option its recording had off its default, before the
  core declares any. With 32, the 33rd is refused.
- **The replay's save folder emptied before each replay.** A core's own
  files from one replay (Yabanjin's backup RAM) are then not read by the
  next. What the loaded copy keeps in its own memory between replays stays.
- **The copy on the recording's card, not in `/tmp`.** `/tmp` is memory.
  FBNeo's 81 MB would stay there until the next boot, on 1 GB with no swap.
  A file on the card is mapped from the page cache, which the kernel gives
  back when memory is short. It is copied once, not at each boot. The
  recording is read first, so a recording that can't be replayed costs no
  copy.
- **The clock by frames, for the core alone.** Yabanjin's SMPC reads
  `time(NULL)` at each status request. diatom's own `time()` finds its
  caller by `dladdr` on the return address:
  - A caller inside the core's file gets the recording's clock plus frames
    over the game's rate.
  - The port's file names and everything else keep the real time.

  The device's ld (binutils 2.44) takes `--export-dynamic-symbol=time`.

  While recording, the player's own game keeps that clock. Fast forward
  puts it ahead, and the in-game menu puts it behind. At the recording's
  end it steps to the real time, which is a step back after fast forward.
  Record is for benchmark runs.
- **The picture hashed as the core gave it,** before the NTSC look, every
  60 shown frames. A replay under another look or on another screen still
  compares. The hash is 64 bits, taken over 8-byte words. A 704x480 frame
  is 676 KB.
- **States written by a thread.** A Saturn state is 10 MB. It is taken on
  the frame loop and written off it.
- **A replay plays on when a player's pad goes.** The MENU tap that tells
  the launcher whose pad it is would end the replay.
- **Text, one line an event.** The file is read by diatom, TortOS (the
  head), the benchmark scripts and the Saturn's headless bench. A recording
  cut short by a power-off still replays to its last whole line. A last
  line without its end is left out. `e 200` cut to `e 20` would end a
  replay at frame 20, and a cut hash would count as a picture that differs.

## A game that never started

- **Its ports, NTSC look and starting disc are dropped after the `RUN`,**
  as its options are. Dropped at a game's end only, they wait for whatever
  loads next. On the desktop, three steps show it:
  1. `SETOPT rikugame_port1=257`.
  2. A `RUN` whose ROM is missing.
  3. A `RUN` with nothing sent.

  The second game then gets device 257 on port 1. TortOS sends
  `rikugame_port<N>` for the SNES and Mega Drive shelves only.

## Battery saves

- **The writer's flags cleared at each game's start.** The test is three
  games in one desktop diatom, on a stub core that changes its battery RAM
  at frame 30. Upstream's code:
  - writes the first `.srm`;
  - never makes the second;
  - writes the third from `g_staging` as `malloc` returned it, with a heap
    pointer in its first bytes.

  Resume states hide it on the device, as a state carries the RAM. With the
  flags cleared, all three are right.
- **A failed write noted, not the shadow held back.** The shadow is what
  the tick compares the RAM against each frame. The writer thread works
  from its own copy. So the thread only says its write failed. The tick and
  the flush then write again, whatever the comparison says.

## The cartridge's clock

- **One file for both Game Boy cores.** Gambatte's is 8 bytes, the time the
  clock started. armGBA's 80 bytes begin with the same 8, and armGBA reads a
  file of Gambatte's. With a test cartridge, the clock a game sees is the same
  after a switch each way.
- **No write in between.** Both cores run the clock on the device's time, from
  what the file says. An older file still gives the right time until the game
  sets its clock, and games save after that.
- **A frame before a resumed state, only when a file was read.** armGBA lets a
  state loaded before its first frame replace the clock, so the time spent
  off is lost. With no file, a frame first would leave the clock at 0.

## Super-Bit-Shader's palettes

- **The colours are those of its "Color Corrected" pictures, not its
  shaders'.** Its presets run two passes. The first sets the palette. The
  second, `mix_frames`, averages with RetroArch's previous frame, which is the
  core's grey picture. The shaders' own colours are strong to make up for it:
  alone, they are up to 86 levels from the README's pictures. The corrected
  ones are within 4 on the ARC-S's 16-bit colours, with Gambatte and with
  armGBA, in Fydo's Magic Tiles. Greys of 255, 173, 89 and 0 in the mix give
  its 16 Game Boy colours to within 1.
- **The other half of the mix, the frame before, is Interframe Blending.** It
  is a row of its own.

## Rewind

- **One capture per host turn, even in fast forward.** Each save costs
  Snes9x about 1.5 ms, and fast forward runs several frames a turn.
- **Off for the PlayStation, the Saturn and the ST-V.** Their states are over the 2 MB limit: the
  PlayStation's is 4,352 KB, the Saturn's about 10 MB.
  On the other systems, headless, saving and coding cost at most about 2 ms
  a frame.

## Cores

- **Up to 16 resident cores,** each with its own option table. The ARC-S
  ships 12, more than upstream's 8.

## Port hooks

- **Weak defaults stay beside their callers** (`main.c`, `env.c`,
  `levels.c`, or our own files). Moving them into one file would edit
  upstream files and cost a conflict on every merge.
  `grep -rn 'weak' src` lists the whole optional surface.

## The pid file

- **The resident diatom writes `/tmp/diatom.pid` itself.** Upstream's
  launch.sh writes it for the diatom it starts. The launcher starts one too
  after a crash (`respawn_resident`), and writes nothing. The file then
  names a dead process, with two results:
  - The launcher can send no SIGTERM or SIGKILL to a core wedged in
    `retro_run`.
  - launch.sh finds no diatom by the file. When the launcher next restarts,
    launch.sh starts a second diatom beside the first.

  The file is written in our port, so upstream's launcher and script stay
  as they are. Resident is read from the command line (`--socket`), as the
  port isn't told.
