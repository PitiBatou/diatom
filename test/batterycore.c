/* A libretro core with a battery, for test/saves.py: 64 bytes of save RAM
 * that the game writes at frame 30 (a mark, and how many games have written
 * since the core was loaded), a file of its own in the save folder it asked
 * for at retro_init, written at each unload as Yabanjin writes its backup
 * RAM, and a picture that follows the buttons, so a replay has something to
 * compare. The stub core has no battery on purpose (test/stubcore.c). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "libretro.h"

#define W    64
#define H    48
#define FPS  60.0
#define RATE 48000

static retro_environment_t        env;
static retro_video_refresh_t      video;
static retro_audio_sample_batch_t audio;
static retro_input_poll_t         poll_cb;
static retro_input_state_t        input_cb;

static uint8_t  sram[64];
static char     save_dir[1024];
static unsigned unloads;
static struct { uint32_t frame, x; } st;

void retro_set_environment(retro_environment_t cb) { env = cb; }
void retro_set_video_refresh(retro_video_refresh_t cb) { video = cb; }
void retro_set_audio_sample(retro_audio_sample_t cb) { (void)cb; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { audio = cb; }
void retro_set_input_poll(retro_input_poll_t cb) { poll_cb = cb; }
void retro_set_input_state(retro_input_state_t cb) { input_cb = cb; }
void retro_set_controller_port_device(unsigned port, unsigned device) { (void)port; (void)device; }
unsigned retro_api_version(void) { return RETRO_API_VERSION; }

void retro_init(void)
{
	const char *dir = NULL;

	if (env && env(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &dir) && dir)
		snprintf(save_dir, sizeof save_dir, "%s", dir);
}

void retro_deinit(void) { }

void retro_get_system_info(struct retro_system_info *info)
{
	memset(info, 0, sizeof *info);
	info->library_name = "diatom-battery";
	info->library_version = "1";
	info->valid_extensions = "rom";
}

void retro_get_system_av_info(struct retro_system_av_info *info)
{
	memset(info, 0, sizeof *info);
	info->geometry.base_width = info->geometry.max_width = W;
	info->geometry.base_height = info->geometry.max_height = H;
	info->geometry.aspect_ratio = 4.0f / 3.0f;
	info->timing.fps = FPS;
	info->timing.sample_rate = RATE;
}

bool retro_load_game(const struct retro_game_info *game)
{
	enum retro_pixel_format fmt = RETRO_PIXEL_FORMAT_RGB565;

	(void)game;
	memset(&st, 0, sizeof st);
	return env && env(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &fmt);
}

bool retro_load_game_special(unsigned t, const struct retro_game_info *i, size_t n)
{
	(void)t; (void)i; (void)n;
	return false;
}

/* The core's own file, in the folder it was given when it started */
void retro_unload_game(void)
{
	char path[1100];
	FILE *f;

	if (!save_dir[0]) return;
	snprintf(path, sizeof path, "%s/battery-own.bin", save_dir);
	if (!(f = fopen(path, "w"))) return;
	fprintf(f, "%u\n", ++unloads);
	fclose(f);
}

unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }
void retro_reset(void) { memset(&st, 0, sizeof st); }
void retro_cheat_reset(void) { }
void retro_cheat_set(unsigned i, bool e, const char *c) { (void)i; (void)e; (void)c; }

size_t retro_serialize_size(void) { return sizeof st; }

bool retro_serialize(void *d, size_t n)
{
	if (n < sizeof st) return false;
	memcpy(d, &st, sizeof st);
	return true;
}

bool retro_unserialize(const void *d, size_t n)
{
	if (n < sizeof st) return false;
	memcpy(&st, d, sizeof st);
	return true;
}

void *retro_get_memory_data(unsigned id) { return id == RETRO_MEMORY_SAVE_RAM ? sram : NULL; }
size_t retro_get_memory_size(unsigned id) { return id == RETRO_MEMORY_SAVE_RAM ? sizeof sram : 0; }

void retro_run(void)
{
	static uint16_t px[W * H];
	static int16_t  quiet[2 * (RATE / 60)];
	unsigned i;

	poll_cb();
	if (input_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT)) st.x++;
	if (st.frame == 30) {
		sram[0] = 0x5A;
		sram[1]++;
	}
	for (i = 0; i < W * H; i++) px[i] = (uint16_t)(st.frame * 31 + st.x * 2048 + i);
	st.frame++;
	video(px, W, H, W * sizeof px[0]);
	audio(quiet, RATE / 60);
}
