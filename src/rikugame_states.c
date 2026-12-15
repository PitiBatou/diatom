/* Save states kept apart by core: src/rikugame_states.h */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE   /* syncfs */
#endif
#include "rikugame_states.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define AUTO_EXT ".auto.state"
/* auto, then the numbered slots: a launcher's six, with room */
static const char *const SLOTS[] = { "auto", "1", "2", "3", "4", "5", "6", "7", "8", "9" };
#define N_SLOTS (sizeof SLOTS / sizeof SLOTS[0])
/* Each holds the longest the one before it can make, so no path is cut short
 * into another file's */
#define DIR_N   1024
#define CORES_N (DIR_N + 8)
#define SUB_N   (CORES_N + 260)
#define GAME_N  512
#define PATH_N  (SUB_N + GAME_N + 16)

/* A folder's name on FAT and exFAT: their forbidden characters become '_',
 * and no space or dot ends it */
static void fat_name(char *s)
{
	size_t n;
	char *p;

	for (p = s; *p; p++)
		if ((unsigned char)*p < 0x20 || strchr("/\\:*?\"<>|", *p)) *p = '_';
	for (n = strlen(s); n && (s[n - 1] == ' ' || s[n - 1] == '.'); n--) s[n - 1] = '\0';
	if (!*s) strcpy(s, "_");
}

/* A state and its picture from one folder to another. The picture goes
 * first: a power cut between the two leaves the state where the next start
 * finds it and finishes the move. */
static bool move(const char *from, const char *to, const char *game, const char *slot)
{
	char a[PATH_N], b[PATH_N];

	snprintf(a, sizeof a, "%s/%s.%s.bmp", from, game, slot);
	snprintf(b, sizeof b, "%s/%s.%s.bmp", to, game, slot);
	if (rename(a, b) != 0 && errno != ENOENT)
		fprintf(stderr, "diatom: states: %s: %s\n", a, strerror(errno));
	snprintf(a, sizeof a, "%s/%s.%s.state", from, game, slot);
	snprintf(b, sizeof b, "%s/%s.%s.state", to, game, slot);
	if (rename(a, b) != 0) {
		fprintf(stderr, "diatom: states: %s: %s\n", a, strerror(errno));
		return false;
	}
	printf("diatom: states: %s to %s\n", a, to);
	return true;
}

bool rg_states_sort(diatom_core *c, const char *auto_path)
{
	char dir[DIR_N], game[GAME_N], cores[CORES_N], sub[SUB_N], path[PATH_N], label[128];
	bool empty[N_SLOTS], moved = false;
	const char *base;
	struct dirent *e;
	size_t i, n;
	DIR *d;

	if (!auto_path || !(base = strrchr(auto_path, '/'))) return false;
	n = strlen(++base);
	if (n <= strlen(AUTO_EXT) || strcmp(base + n - strlen(AUTO_EXT), AUTO_EXT)) return false;
	n -= strlen(AUTO_EXT);
	if (n >= sizeof game || (size_t)(base - auto_path) > sizeof dir) return false;
	snprintf(game, sizeof game, "%.*s", (int)n, base);
	snprintf(dir, sizeof dir, "%.*s", (int)(base - auto_path - 1), auto_path);
	snprintf(cores, sizeof cores, "%s/cores", dir);

	for (i = 0; i < N_SLOTS; i++) {
		snprintf(path, sizeof path, "%s/%s.%s.state", dir, game, SLOTS[i]);
		empty[i] = access(path, F_OK) != 0;
		if (empty[i] || rg_state_owner(c, path, label, sizeof label) != RG_STATE_OTHER) continue;
		fat_name(label);
		snprintf(sub, sizeof sub, "%s/%s", cores, label);
		mkdir(cores, 0755);
		mkdir(sub, 0755);
		if (move(dir, sub, game, SLOTS[i])) empty[i] = moved = true;
	}

	if ((d = opendir(cores))) {
		while ((e = readdir(d))) {
			if (e->d_name[0] == '.') continue;
			snprintf(sub, sizeof sub, "%s/%s", cores, e->d_name);
			for (i = 0; i < N_SLOTS; i++) {
				if (!empty[i]) continue;
				snprintf(path, sizeof path, "%s/%s.%s.state", sub, game, SLOTS[i]);
				if (rg_state_owner(c, path, label, sizeof label) != RG_STATE_OURS) continue;
				if (move(sub, dir, game, SLOTS[i])) { empty[i] = false; moved = true; }
			}
		}
		closedir(d);
	}

	/* The moves reach the card before the game starts */
	if (moved) {
		int fd = open(dir, O_RDONLY | O_DIRECTORY);

		if (fd >= 0) { syncfs(fd); close(fd); }
	}
	return moved;
}
