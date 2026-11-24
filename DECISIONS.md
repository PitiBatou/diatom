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
  2026-10-07).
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
  2's, provisional on the ARC-S. Kept as attenuation from raw 255, as the
  launcher's shared ladder arithmetic was written that way.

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
  port 2 as well, as a Saturn with two pads would (2026-11-19). Saturn only for
  now; the other systems are meant to follow, each after a multiplayer test.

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

## NTSC look (32X, PC Engine)

- **Tables are built while the game is paused.** snes_ntsc's take about 50
  ms; built on the next frame, they stalled the paced loop until its catch-up
  overflowed the audio (2026-11-11).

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

## Rewind

- **One capture per host turn, even in fast forward.** Each save cost Snes9x
  about 1.5 ms; fast forward runs several frames a turn.
- **Cost:** measured headless 2026-11-07, saving and coding at most about 2
  ms a frame outside the PlayStation, whose 4.5 MB state is over the 2 MB
  limit, so rewind is off there.

## Cores

- **Up to 16 resident cores,** each with its own option table: the ARC-S
  ships more cores than upstream's 8.

## Port hooks

- **Weak defaults stay beside their callers** (`main.c`, `env.c`,
  `levels.c`). Moving them into one file would edit upstream files and cost
  a conflict on every merge; `grep -rn 'weak' src` lists the whole optional
  surface (review 2026-11-12, B6).
