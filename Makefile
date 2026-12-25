# Diatom.
#
# Port selection is COMPILE-TIME: one binary per device, the port linked in.
# No plugin mechanism -- nobody swaps a device backend at runtime on a handheld,
# and an abstraction with no consumer is a tax (register §0).
#
#   make                 desktop build (SDL2), the development target
#   make PORT=brick      device build for the TrimUI Brick
#   make PORT=pixel2     device build for the GKD Pixel 2
# RikuGame:   make PORT=arcs       device build for the Anbernic RG ARC-S
#                        All three built by plastron's Buildroot, which
#                        supplies CC and the libraries

PORT ?= desktop

CC      ?= cc
CFLAGS  += -std=gnu11 -Wall -Wextra -Wno-unused-parameter -O2
CFLAGS  += -Iinclude -Isrc -Ivendor/rcheevos/include
# Header dependency tracking. Without it, changing a struct in diatom.h leaves
# stale objects calling through old member offsets - which on 2026-08-26 turned
# serialize_size() into a call to a different function entirely and made state
# saving report "no state" while every freshly built file was correct.
CFLAGS  += -MMD -MP
# zlib for zipped ROMs (src/zip.c), on every port
LDFLAGS += -lz

# Objects live under build/$(PORT)/ so host and cross builds cannot collide:
# a leftover x86 main.o in a device link fails late and confusingly.
BUILD := build/$(PORT)
# RikuGame
SRC   := src/main.c src/cheevos.c src/core.c src/env.c src/scale.c src/audio.c src/save.c src/proto.c src/options.c src/zip.c src/levels.c src/rewind.c src/rikugame_ports.c src/rikugame_ntsc.c src/rikugame_lcd.c src/rikugame_hotkeys.c src/rikugame_disc.c src/rikugame_replay.c src/rikugame_states.c src/rikugame_cores.c src/rikugame_clock.c port/$(PORT).c
OBJ   := $(SRC:%.c=$(BUILD)/%.o)
BIN   := $(BUILD)/diatom
CONFORM := $(BUILD)/diatom-conform

# rcheevos, vendored as the achievement evaluator. Listed rather than
# wildcarded: a file appearing in vendor/ should be a decision recorded in its
# README, not something the build picks up because it happens to be on disk.
RC_DIR := vendor/rcheevos
RC_SRC := \
  $(RC_DIR)/src/rc_compat.c $(RC_DIR)/src/rc_util.c $(RC_DIR)/src/rc_version.c \
  $(RC_DIR)/src/rhash/md5.c \
  $(RC_DIR)/src/rcheevos/alloc.c $(RC_DIR)/src/rcheevos/condition.c \
  $(RC_DIR)/src/rcheevos/condset.c $(RC_DIR)/src/rcheevos/consoleinfo.c \
  $(RC_DIR)/src/rcheevos/format.c $(RC_DIR)/src/rcheevos/lboard.c \
  $(RC_DIR)/src/rcheevos/memref.c $(RC_DIR)/src/rcheevos/operand.c \
  $(RC_DIR)/src/rcheevos/rc_validate.c $(RC_DIR)/src/rcheevos/richpresence.c \
  $(RC_DIR)/src/rcheevos/runtime.c $(RC_DIR)/src/rcheevos/runtime_progress.c \
  $(RC_DIR)/src/rcheevos/trigger.c $(RC_DIR)/src/rcheevos/value.c
RC_OBJ := $(RC_SRC:%.c=$(BUILD)/%.o)

# Someone else's code, compiled on its own terms. -Wall -Wextra is a rule this
# project holds itself to; applying it to a dependency only produces noise that
# cannot be fixed here, because vendor/rcheevos/README.md forbids patching -
# a local fix there goes invisible at the next update.
#
# -DRC_DISABLE_LUA is not a preference: rich presence is the only thing that
# wants Lua, Diatom has no Lua, and upstream's own package sets the same define.
RC_CFLAGS := -std=gnu11 -O2 -MMD -MP -DRC_DISABLE_LUA \
             -I$(RC_DIR)/include -I$(RC_DIR)/src
$(RC_OBJ): CFLAGS := $(RC_CFLAGS)

# RikuGame: blargg's NTSC filters (vendor/blargg, LGPL 2.1, src/rikugame_ntsc.h),
# compiled on their own terms as rcheevos is
NTSC_SRC := vendor/blargg/md_ntsc.c vendor/blargg/sms_ntsc.c vendor/blargg/snes_ntsc.c
NTSC_OBJ := $(NTSC_SRC:%.c=$(BUILD)/%.o)
$(NTSC_OBJ): CFLAGS := -std=gnu11 -O2 -MMD -MP

ifeq ($(PORT),desktop)
  # sdl2-config ships with SDL2 itself; pkg-config is a separate install and is
  # not always present. Prefer the one that comes with the dependency.
  SDL_CFLAGS := $(shell sdl2-config --cflags 2>/dev/null || pkg-config --cflags sdl2 2>/dev/null)
  SDL_LIBS   := $(shell sdl2-config --libs   2>/dev/null || pkg-config --libs   sdl2 2>/dev/null)
  ifeq ($(strip $(SDL_LIBS)),)
    $(error SDL2 not found: install it, or put sdl2-config/pkg-config on PATH)
  endif
  CFLAGS  += $(SDL_CFLAGS)
  LDFLAGS += $(SDL_LIBS)
  # dlopen lives in libc on macOS and on modern glibc; -ldl is harmless where
  # it exists and absent where it does not. libm is separate on Linux, and
  # macOS links it anyway: the resampler's cos() failed to link in a Linux
  # build on 2026-10-01 without it.
  ifeq ($(shell uname -s),Linux)
    LDFLAGS += -ldl -lpthread -lm
  endif
endif

ifeq ($(PORT),brick)
  # TrimUI Brick, on plastron. Built inside plastron's Buildroot, as the Pixel
  # 2's is: it sets CC and puts a pkg-config on PATH that answers for the
  # device system's own SDL2. The display is fbdev and the sound the codec's
  # controls, which need no library.
  PKG_CONFIG ?= pkg-config
  CFLAGS  += $(shell $(PKG_CONFIG) --cflags sdl2)
  LDFLAGS += $(shell $(PKG_CONFIG) --libs sdl2) -lm -ldl -lpthread
endif

# RikuGame
ifneq ($(filter pixel2 arcs,$(PORT)),)
  # GKD Pixel 2, and the RG ARC-S, the same system on another board. Built
  # inside plastron's Buildroot, which sets CC and puts a
  # pkg-config on PATH that answers for the device system's own
  # libraries: its SDL2 (audio and the clock), and Mesa's EGL, GLES and GBM
  # with libdrm for the display.
  PKG_CONFIG ?= pkg-config
  PIXEL2_PKGS := sdl2 egl glesv2 gbm libdrm
  CFLAGS  += $(shell $(PKG_CONFIG) --cflags $(PIXEL2_PKGS))
  LDFLAGS += $(shell $(PKG_CONFIG) --libs $(PIXEL2_PKGS)) -lm -ldl -lpthread
endif
# RikuGame: the ARC-S's performance overlay draws its text with SDL_ttf
ifeq ($(PORT),arcs)
  CFLAGS  += $(shell $(PKG_CONFIG) --cflags SDL2_ttf)
  LDFLAGS += $(shell $(PKG_CONFIG) --libs SDL2_ttf)
  # RikuGame: diatom's time() for the cores as well, so a recording's clock
  # reaches a core that reads the date (src/rikugame_replay.h)
  LDFLAGS += -Wl,--export-dynamic-symbol=time
endif

.PHONY: all clean check check-seam check-proto check-port check-save check-options check-core \
        check-cheevos check-asan stub run-stub

all: $(BIN)


# A libretro core that is not an emulator, so Diatom can be exercised end to end
# with no third-party binary present. See test/stubcore.c.
STUB := $(BUILD)/stubcore.so

stub: $(STUB)

$(STUB): test/stubcore.c
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -Wno-unused-parameter -O2 -Isrc \
	      -shared -fPIC -o $@ $< -lm

# RikuGame: a core with a battery and a file of its own, for check-saves
# (test/batterycore.c)
BATTERY := $(BUILD)/batterycore.so

$(BATTERY): test/batterycore.c
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -O2 -Isrc -shared -fPIC -o $@ $<

run-stub: $(BIN) $(STUB)
	./$(BIN) --core $(STUB)

# RikuGame
$(BIN): $(OBJ) $(RC_OBJ) $(NTSC_OBJ)
	@mkdir -p $(BUILD)
	$(CC) -o $@ $(OBJ) $(RC_OBJ) $(NTSC_OBJ) $(LDFLAGS)

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

# The port interface's seam test, mechanized. A port that includes libretro.h
# can no longer be built without a core, which destroys the reason the desktop
# backend exists. Cheap to check, so check it.
# Mechanical checks, each guarding a rule that decays the moment nothing fails
# when it is broken: check-seam has held since day one for exactly that reason.
# RikuGame: check-replay, check-saves, check-states, check-cores, check-clock
check: check-seam check-cheevos check-proto check-port check-stateplane check-save check-core check-rewind check-hotkeys check-perf check-disc check-discs check-options check-protosend check-padrules check-shared check-ntsc check-lcd check-replay check-saves check-states check-cores check-clock

# RikuGame: every check, none skipped. `check` stays instant and offline,
# running the integration tests against a desktop build only if one is
# there; this builds the desktop diatom and the stub core first, so on a fresh
# checkout nothing passes by not running. Then the ARC-S's shared controller
# file against TortOS's copy (check-pads), and the markers on our changes to
# upstream files (tools/rikugame-marks.py).
.PHONY: check-all
check-all:
	$(MAKE) --no-print-directory PORT=desktop build/desktop/diatom build/desktop/stubcore.so build/desktop/batterycore.so
	$(MAKE) --no-print-directory PORT=desktop check check-pads
	python3 tools/rikugame-marks.py

# RikuGame: port/arcs_pads.h and arcs_pads_rules.h are one file each with
# TortOS's in src/device/. Compared when TortOS is beside this checkout
# (TORTOS_SRC); without it, said so and skipped, so this repository still
# checks on its own.
TORTOS_SRC ?= ../TortOS
.PHONY: check-pads
check-pads:
	@if [ -f $(TORTOS_SRC)/src/device/arcs_pads.h ]; then \
		for h in arcs_pads.h arcs_pads_rules.h arcs_shared.h; do \
			cmp port/$$h $(TORTOS_SRC)/src/device/$$h || { \
				echo "check-pads: port/$$h differs from $(TORTOS_SRC)/src/device/$$h"; exit 1; }; \
		done; \
		echo "ok: arcs_pads.h, arcs_pads_rules.h and arcs_shared.h are the same as TortOS's"; \
	else echo "check-pads: skipped, no TortOS at $(TORTOS_SRC)"; fi

# RikuGame: the formats shared with the launcher (port/arcs_shared.h)
.PHONY: check-shared
check-shared:
	@mkdir -p $(BUILD)
	@$(CC) -std=gnu11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined \
	      -o $(BUILD)/shared-test test/shared_test.c
	@./$(BUILD)/shared-test

# RikuGame: the ARC-S controllers' rules (port/arcs_pads_rules.h) on made-up
# pads: press to claim, four players, reconnect, a pad seen twice, two of one
# model, no unique id, Reassign, gone while paused, the players' file lines.
.PHONY: check-padrules
check-padrules:
	@mkdir -p $(BUILD)
	@$(CC) -std=gnu11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined \
	      -o $(BUILD)/pads-rules-test test/pads_rules_test.c
	@./$(BUILD)/pads-rules-test

# RikuGame: diatom_proto_send keeps a message within its buffer: short and
# at-the-limit messages arrive whole, a longer one is refused (src/proto.c).
# Under AddressSanitizer, so an overrun fails even if the bytes look right
.PHONY: check-protosend
check-protosend:
	@mkdir -p $(BUILD)
	@$(CC) -std=gnu11 -Wall -Wextra -O1 -g -fsanitize=address,undefined -Iinclude -Isrc \
	      -Ivendor/rcheevos/include -o $(BUILD)/proto-send-test test/proto_send_test.c src/proto.c
	@./$(BUILD)/proto-send-test $(BUILD)/proto-send-test.sock

# RikuGame: the NTSC look's kernels draw what blargg's blitters draw, bit for
# bit (src/rikugame_ntsc.c against vendor/blargg, test/ntsc_ref.h); offline.
# Under AddressSanitizer, for a read past a row or a write past the frame. The
# look's own lines, one for each table made, are shown only if it fails.
.PHONY: check-ntsc
check-ntsc:
	@mkdir -p $(BUILD)
	@$(CC) -std=gnu11 -Wall -Wextra -O2 -g -fsanitize=address -Isrc \
	      -o $(BUILD)/ntsc-test test/ntsc_test.c src/rikugame_ntsc.c $(NTSC_SRC) -lm
	@./$(BUILD)/ntsc-test 2>$(BUILD)/ntsc-test.log || { cat $(BUILD)/ntsc-test.log; exit 1; }

# RikuGame: the handhelds' palettes and colour correction on made-up frames
# (src/rikugame_lcd.c, test/lcd_test.c); offline
.PHONY: check-lcd
check-lcd:
	@mkdir -p $(BUILD)
	@$(CC) -std=gnu11 -Wall -Wextra -Werror -O2 -g -fsanitize=address,undefined -Isrc \
	      -o $(BUILD)/lcd-test test/lcd_test.c src/rikugame_lcd.c -lm
	@./$(BUILD)/lcd-test

# RikuGame: what the look costs a frame, blargg's blitters against the
# kernels, in ns (test/ntsc_bench.c). Not a check: built by name, with the
# flags of the objects it times, for the device with its compiler as CC and a
# BUILD of its own.
$(BUILD)/ntsc-bench: $(BUILD)/test/ntsc_bench.o $(BUILD)/src/rikugame_ntsc.o $(NTSC_OBJ)
	$(CC) -o $@ $^ -lm

# RikuGame: rewind's codec, both ways, offline (src/rewind.h)
.PHONY: check-rewind
check-rewind:
	@mkdir -p $(BUILD)
	@$(CC) -std=gnu11 -Wall -Wextra -O2 -Iinclude -Isrc -Ivendor/rcheevos/include \
	      -o $(BUILD)/rewind-test test/rewind_test.c src/rewind.c
	@./$(BUILD)/rewind-test

# RikuGame: Select's hotkeys, frame by frame (src/rikugame_hotkeys.h)
.PHONY: check-hotkeys
check-hotkeys:
	@mkdir -p $(BUILD)
	@$(CC) -std=gnu11 -Wall -Wextra -O2 -Iinclude -Isrc \
	      -o $(BUILD)/hotkeys-test test/hotkeys_test.c src/rikugame_hotkeys.c
	@./$(BUILD)/hotkeys-test

# RikuGame: the ARC-S's performance overlay drawn from made-up readings, its
# parsers on the device's own text (port/arcs_perf.h); pictures in $(BUILD)
.PHONY: check-perf
# The face (Fira Sans) is TortOS's copy, when it is beside this checkout and
# SDL_ttf is here; the 5x7 font is drawn and checked either way.
PERF_FACE := $(wildcard ../TortOS/res/fonts/FiraSans-Regular.ttf)
PERF_TTF_FLAGS := $(if $(and $(PERF_FACE),$(shell pkg-config --exists SDL2_ttf && echo y)),\
	-DPERF_TTF $(shell pkg-config --cflags --libs SDL2_ttf))
check-perf:
	@mkdir -p $(BUILD)
	@$(CC) -std=gnu11 -Wall -Wextra -O2 -Iinclude -Isrc \
	      -o $(BUILD)/perf-test test/perf_test.c $(PERF_TTF_FLAGS)
	@./$(BUILD)/perf-test $(BUILD) $(PERF_FACE)

# RikuGame: the disc mark's shapes stay in their square (port/arcs_disc.h);
# a picture of both in $(BUILD)
# RikuGame: a game's discs (src/rikugame_disc.h) against a made-up core
.PHONY: check-discs
check-discs:
	@mkdir -p $(BUILD)
	@$(CC) -std=gnu11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -Isrc -Iinclude \
	    -o $(BUILD)/discs-test test/discs_test.c src/rikugame_disc.c
	@$(BUILD)/discs-test

# RikuGame: a game's play recorded and replayed (src/rikugame_replay.h) on a
# made-up core: each kind of line in the file, and a replay that ends on the
# recording's frame in its state
.PHONY: check-replay
check-replay:
	@mkdir -p $(BUILD)
	@$(CC) -std=gnu11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -Isrc -Iinclude \
	    -Ivendor/rcheevos/include -o $(BUILD)/replay-test test/replay_test.c src/rikugame_replay.c \
	    src/options.c src/rikugame_ports.c src/rikugame_disc.c src/save.c src/rikugame_clock.c -lpthread -ldl
	@$(BUILD)/replay-test $(BUILD) >$(BUILD)/replay-test.log 2>&1 || { cat $(BUILD)/replay-test.log; exit 1; }
	@tail -1 $(BUILD)/replay-test.log

# RikuGame: the player's saves through the real frame loop (test/saves.py):
# every game's battery save written, a failed write tried again, and a replay
# that leaves the save folder as it was. Against the desktop build, on
# check-proto's terms: skipped when there is none.
.PHONY: check-saves
check-saves:
	@if [ -e $(BIN) ]; then $(MAKE) --no-print-directory $(BIN) $(BATTERY); fi
	@python3 test/saves.py >$(BUILD)/saves-test.log 2>&1 || { cat $(BUILD)/saves-test.log; exit 1; }
	@echo "ok: battery saves in every game, a failed write tried again, a replay leaves the saves alone"

# RikuGame: which cores the premap opens (src/rikugame_cores.c, test/cores.py),
# on check-proto's terms. Its last case waits out the premap's five seconds.
.PHONY: check-cores
check-cores:
	@if [ -e $(BIN) ]; then $(MAKE) --no-print-directory $(BIN) $(BATTERY); fi
	@python3 test/cores.py >$(BUILD)/cores-test.log 2>&1 || { cat $(BUILD)/cores-test.log; exit 1; }
	@echo "ok: the premap opens the cores the launcher names"

# RikuGame: a game's save states kept apart by core (src/rikugame_states.c,
# test/states_test.c); offline
.PHONY: check-states
check-states:
	@mkdir -p $(BUILD)
	@rm -rf $(BUILD)/states-test.d && mkdir $(BUILD)/states-test.d
	@$(CC) -std=gnu11 -Wall -Wextra -Werror -O2 -g -fsanitize=address,undefined -Isrc -Iinclude -Ivendor/rcheevos/include \
	      -o $(BUILD)/states-test test/states_test.c src/rikugame_states.c src/save.c src/rikugame_clock.c -lpthread
	@./$(BUILD)/states-test $(BUILD)/states-test.d >$(BUILD)/states-test.log 2>&1 || { cat $(BUILD)/states-test.log; exit 1; }
	@tail -1 $(BUILD)/states-test.log

# RikuGame: the cartridge's clock beside its battery save
# (src/rikugame_clock.c, test/clock_test.c)
.PHONY: check-clock
check-clock:
	@mkdir -p $(BUILD)
	@rm -rf $(BUILD)/clock-test.d && mkdir $(BUILD)/clock-test.d
	@$(CC) -std=gnu11 -Wall -Wextra -Werror -O2 -g -fsanitize=address,undefined -Isrc -Iinclude -Ivendor/rcheevos/include \
	      -o $(BUILD)/clock-test test/clock_test.c src/rikugame_clock.c src/save.c -lpthread
	@./$(BUILD)/clock-test $(BUILD)/clock-test.d >$(BUILD)/clock-test.log 2>&1 || { cat $(BUILD)/clock-test.log; exit 1; }
	@tail -1 $(BUILD)/clock-test.log

.PHONY: check-disc
check-disc:
	@mkdir -p $(BUILD)
	@$(CC) -std=gnu11 -Wall -Wextra -O2 -o $(BUILD)/disc-test test/disc_test.c -lm
	@./$(BUILD)/disc-test $(BUILD)

# The checks that run without SDL, built with AddressSanitizer and
# UndefinedBehaviorSanitizer into build/asan, so an overrun, a use after free
# or undefined behavior fails instead of passing. Not part of `check`, being a
# full rebuild; run it before a release and after touching the cheevos code.
#
# check-port, check-proto and check-stateplane are left out: on a Mac,
# Homebrew's SDL2 is sdl2-compat, which can't load SDL3 inside a sanitized
# process and says so in a dialog box, one per run. Leaks aren't caught
# either: macOS's AddressSanitizer has no leak detection.
#
# tools/sanitize-ignore.txt keeps UBSan out of the vendored rcheevos, whose
# sizing pass takes a field's address through a null pointer without reading
# it (condset.c, still so upstream on 2026-10-30). AddressSanitizer still
# covers it.
SANITIZE = -fsanitize=address,undefined -fno-omit-frame-pointer \
           -fno-sanitize-recover=undefined \
           -fsanitize-ignorelist=$(CURDIR)/tools/sanitize-ignore.txt
check-asan:
	@$(MAKE) --no-print-directory BUILD=build/asan check-cheevos \
	         CC="$(CC) $(SANITIZE)"

# Does a RetroAchievements address reach the byte it names? Offline, needs no
# core and no ROM, and links only cheevos.c plus the vendored runtime - so it
# belongs in `check` rather than beside the conformance suite. It is also the
# only thing that fails if the vendored library is updated and the mapping
# stops agreeing with it.
CHEEVOS_TEST := $(BUILD)/cheevos-test

check-cheevos: $(CHEEVOS_TEST)
	@./$(CHEEVOS_TEST)

# RikuGame: -lm for fmod
$(CHEEVOS_TEST): test/cheevos_test.c src/cheevos.c $(RC_OBJ)
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -Wno-unused-parameter -O2 \
	      -Iinclude -Isrc -I$(RC_DIR)/include -DRC_DISABLE_LUA \
	      -o $@ test/cheevos_test.c src/cheevos.c $(RC_OBJ) -lm

# Deliberately NOT part of `check`. It needs a build and it runs in real time -
# Diatom paces to the core's frame rate, so 300 frames costs five seconds of
# wall clock and the suite costs about twenty. `check` is what runs before every
# commit and it stays instant and offline; this is what runs before a release or
# after touching the frame loop, and it is named in README so it does not
# quietly stop being run.
conform-check: $(BIN)
	@python3 test/conform.py
.PHONY: conform-check check-stateplane

# The state plane is a promise to a launcher in ANOTHER repository, and no
# compiler here can see it: a verb can be in the enum, parsed and dispatched and
# still never reach a socket. So this one speaks the protocol.
#
# It is in `check` despite starting a process, because it costs about a second
# and needs no core, no ROM and no network - and it SKIPS rather than builds
# when build/desktop/diatom is absent, so `check` keeps its promise of being
# instant and offline for someone who has not built yet.
#
# But a build that IS there is brought up to date first. These run the binary
# as it sits in build/desktop, and nothing else rebuilt it: on 2026-10-07
# check-stateplane failed on a DISPLAY field added five days earlier, against a
# binary from the day before that.
FRESH_IF_BUILT = @if [ -e $(BIN) ]; then $(MAKE) --no-print-directory $(BIN) $(STUB); fi

check-proto:
	$(FRESH_IF_BUILT)
	@python3 test/proto.py

# The state plane, end to end against the stub core. On the same terms as
# check-proto: a second of wall time, no core, no ROM, no network.
#
# IT WAS NOT IN `check` UNTIL 2026-09-17, and the cost of that showed the day it
# was added: it had been asserting `proto=3` since the audio state bumped the
# number to 4, and nothing noticed because nothing ran it. A test outside the
# suite is a test that rots while looking like coverage.
check-stateplane:
	$(FRESH_IF_BUILT)
	@python3 test/stateplane.py

# The port's audio contract: falls back, is idempotent, and ALWAYS returns.
# The last one is the reason this exists - a close that joins a stuck audio
# thread is a hang, not a wrong answer, so the test arms an alarm and lets the
# timeout be the failure. Driven against port/desktop.c with SDL's dummy
# drivers: no device, no display, no sound. Also the clock arithmetic both
# ports share, which is the one piece of the Brick's port this can reach.
PORT_TEST := $(BUILD)/port-test

check-port: $(PORT_TEST)
	@./$(PORT_TEST)

$(PORT_TEST): test/port_test.c port/desktop.c port/port_clock.h include/diatom_port.h
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -Wno-unused-parameter -O1 -g \
	      -Iinclude -Isrc -Iport -o $@ test/port_test.c port/desktop.c \
	      $(SDL_CFLAGS) $(SDL_LIBS)

# The save writer against a card that fails: save.c built into the test, with
# fsync swapped for one that fails on request. A failed write must leave the
# save already on the card as it was.
SAVE_TEST := $(BUILD)/save-test

check-save: $(SAVE_TEST)
	@./$(SAVE_TEST)

$(SAVE_TEST): test/save_test.c src/save.c
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -Wno-unused-parameter -O2 \
	      -Iinclude -Isrc -I$(RC_DIR)/include -o $@ test/save_test.c -lpthread

# One table of options for every core the registry can hold: the two were
# sized apart and drifted, and the ninth core lost its options.
OPTIONS_TEST := $(BUILD)/options-test

check-options: $(OPTIONS_TEST)
	@./$(OPTIONS_TEST)

# A zipped game staged for a core that wants a path: named after the zip, one
# at a time, gone when the game stops, and a save under the old name kept.
CORE_TEST := $(BUILD)/core-test

check-core: $(CORE_TEST)
	@./$(CORE_TEST)

$(CORE_TEST): test/core_test.c src/core.c src/diatom.h
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -Wno-unused-parameter -O2 \
	      -Iinclude -Isrc -I$(RC_DIR)/include -o $@ test/core_test.c -lpthread -ldl

$(OPTIONS_TEST): test/options_test.c src/options.c src/diatom.h
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -Wno-unused-parameter -O2 \
	      -Iinclude -Isrc -I$(RC_DIR)/include -o $@ test/options_test.c src/options.c

check-seam:
	@if grep -nE '^[[:space:]]*#[[:space:]]*include.*libretro\.h' \
	        port/*.c include/*.h 2>/dev/null; then \
		echo "FAIL: a port or the port header includes libretro.h"; \
		exit 1; \
	else \
		echo "ok: no port includes libretro.h"; \
	fi
	@# Keeping achievements in the frontend made rcheevos a second thing on
	@# the frontend's side of the seam, and this is the check that guards
	@# it. A port reaching for it would be reaching past the frontend for
	@# the core's memory.
	@if grep -nE '^[[:space:]]*#[[:space:]]*include.*(rc_|rcheevos|rhash)' \
	        port/*.c include/*.h 2>/dev/null; then \
		echo "FAIL: a port or the port header includes rcheevos"; \
		exit 1; \
	else \
		echo "ok: no port includes rcheevos"; \
	fi

clean:
	rm -rf build

# The conformance build: identical to $(BIN) but with its own allocations
# counted. Separate target rather than a flag, so nothing test-shaped is linked
# into what ships. --wrap is a GNU ld feature; Apple's ld64 has no equivalent,
# which makes this a Linux and device check. That is the platform the memory
# thesis is actually about.
TOOLS_DIR := $(BUILD)/tools
$(TOOLS_DIR)/allocwatch.o: tools/allocwatch.c
	@mkdir -p $(TOOLS_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

# RikuGame
$(CONFORM): $(OBJ) $(RC_OBJ) $(NTSC_OBJ) $(TOOLS_DIR)/allocwatch.o
	$(CC) -o $@ $^ $(LDFLAGS) \
	  -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=free

conform: $(CONFORM)
.PHONY: conform

# At the END, after `all:` is established: an included .d file's first rule
# would otherwise become the default goal, and `make` would silently build one
# object and stop - which it did, on 2026-08-26, and looked exactly like the
# docker mtime staleness it was added to prevent.
# RikuGame
-include $(OBJ:.o=.d) $(RC_OBJ:.o=.d) $(NTSC_OBJ:.o=.d)
