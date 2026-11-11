/* RikuGame: the rules of the ARC-S's external controllers, apart from SDL
 * and the files: who a pad is (its key), which devices are not pads, which
 * player a pad claims, what Reassign's lines mean, and the line format of
 * the players' file. arcs_pads.h finds the pads and moves the files; this
 * decides. test/pads_rules_test.c (make check) runs it on made-up pads.
 *
 * The same file in diatom (port/arcs_pads_rules.h) and TortOS
 * (src/device/arcs_pads_rules.h): keep the two identical (check-pads).
 *
 * The files, all in /tmp, so a reboot starts with no players:
 *
 *   /tmp/arcs-pads         the players. Written by diatom's port whenever a
 *                          pad claims, goes or comes back, and by TortOS
 *                          when Reassign ends; read by TortOS (Controllers,
 *                          the in-game menu's count, the "lost connection"
 *                          line). One line a claimed player, player 1's left
 *                          out while no pad has joined the built-in controls:
 *                          "N<tab>C<tab>KEY\n", N the player from 1, C 1 if
 *                          its pad was connected when written, else 0 (TortOS
 *                          looks for itself: while a game is paused diatom
 *                          looks at nothing), KEY the pad's (below).
 *   /tmp/arcs-pads-assign  Reassign's result. Written by TortOS, read and
 *                          removed by diatom's port within a second of the
 *                          game running again. One line a player who has a
 *                          pad: "N<tab>KEY\n". Every earlier claim is
 *                          forgotten; pads not in it claim when pressed.
 *   /tmp/arcs-pads-lost    players whose pad went during play, "N\n" each.
 *                          Appended by diatom's port; read and removed by
 *                          TortOS when the game stops for it.
 *   /tmp/arcs-pads-first   the player the first external pad pressed joins
 *                          as, "1\n" or "2\n" (the Controllers page's "Ext.
 *                          Cont. Joins As"). Written by TortOS
 *                          at each launch and when the row changes; read by
 *                          diatom's port at its first game and once a
 *                          second after: a change starts the claims afresh.
 *
 * All but the lost players are written whole to NAME.new and renamed over
 * NAME, so a reader never sees half a file. The lost players are appended a
 * short line at a time; a line appended between TortOS's read and its remove
 * is lost, which costs a "lost connection" line, never a player.
 *
 * A pad's KEY: its SDL GUID, then "/" and the kernel's unique id where it has
 * one (a Bluetooth address, a USB serial; spaces made "_"), a space, its
 * name. Without the id two pads of one model (two DualShock 4s) were one key
 * and shared a player. Everything after the first space is the name. */
#ifndef ARCS_PADS_RULES_H
#define ARCS_PADS_RULES_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PADS_PLAYERS  4
#define PADS_KEY      96
/* The built-in controls, which the device file reads itself */
#define PADS_BUILTIN  "rg_arc_joypad"
/* Player 1 held for the built-in controls alone, after a Reassign that gave
 * it no pad: taken, so a pad pressed later is player 2. Never written out. */
#define PADS_NOBODY   "-"

/* Who has each player this session, gone or not: a key, PADS_NOBODY, or "" */
typedef char pads_claims[PADS_PLAYERS][PADS_KEY];

/* A pad's key from its GUID, its unique id ("" or NULL for none) and name */
static inline void pads_rule_key(const char *guid, const char *uniq, const char *name, char *out)
{
	char u[48];
	int i;

	snprintf(u, sizeof u, "%s", uniq ? uniq : "");
	for (i = 0; u[i]; i++)                /* the key's first space is the name's */
		if (u[i] == ' ' || u[i] == '\t') u[i] = '_';
	snprintf(out, PADS_KEY, "%s%s%s %s", guid, u[0] ? "/" : "", u, name ? name : "");
}

/* A pad's name from its key */
static inline const char *pads_rule_name(const char *key)
{
	const char *sp = strchr(key, ' ');

	return sp ? sp + 1 : key;
}

/* Whether SDL's device by this name is not one to open: the built-in controls
 * (read by the device file), and a pad's other halves, which SDL lists as
 * pads of their own (a DualShock 4's or DualSense's motion sensors and
 * touchpad, two entries for each DS4, 2026-11-08) */
static inline bool pads_rule_skip(const char *name)
{
	return name && (!strcmp(name, PADS_BUILTIN) || strstr(name, "Motion Sensors") ||
	                strstr(name, "Touchpad"));
}

/* The player a key claimed this session, or -1 */
static inline int pads_rule_claimed(pads_claims c, const char *key)
{
	int p;

	for (p = 0; p < PADS_PLAYERS; p++)
		if (c[p][0] && !strcmp(c[p], key)) return p;
	return -1;
}

/* A pad pressed with no player: the one its key has (a pad found twice, as a
 * Bluetooth pad reconnecting can be for a moment, old and new, takes the one
 * it has, never a second: 2026-11-08, a DualShock 4 on players 2 and 3);
 * else player 1 if no pad has joined it, else the first free of 2 to 4,
 * claimed for the key. -1 when all four are taken. */
static inline int pads_rule_claim(pads_claims c, const char *key)
{
	int p = pads_rule_claimed(c, key);

	if (p >= 0) return p;
	for (p = 0; p < PADS_PLAYERS && c[p][0]; p++) { }
	if (p == PADS_PLAYERS) return -1;
	snprintf(c[p], PADS_KEY, "%s", key);
	return p;
}

/* The claims afresh, every pad to press again: at the first game, and when
 * the Controllers page's "Ext. Cont. Joins As" changes. With
 * first 2, player 1 is held for the built-in controls (they are always
 * player 1), so the first pad pressed is player 2; with 1 (or anything
 * else), it joins player 1 beside them. */
static inline void pads_rule_reset(pads_claims c, int first)
{
	memset(c, 0, sizeof(pads_claims));
	if (first == 2) snprintf(c[0], PADS_KEY, "%s", PADS_NOBODY);
}

/* /tmp/arcs-pads-first's contents: 2, or 1 for anything else (missing,
 * unreadable) */
static inline int pads_rule_first(const char *text)
{
	return text && atoi(text) == 2 ? 2 : 1;
}

/* Reassign, in three steps: begin forgets every claim; each line of
 * /tmp/arcs-pads-assign, "N<tab>KEY" with or without its newline, gives a
 * player its pad (a malformed line, or a key already given, is passed over:
 * one player a pad); end holds player 1 for the built-in controls if no line
 * gave it a pad. */
static inline void pads_rule_assign_begin(pads_claims c)
{
	memset(c, 0, sizeof(pads_claims));
}

static inline void pads_rule_assign_line(pads_claims c, const char *line)
{
	const char *tab = strchr(line, '\t');
	size_t n;
	int p;

	if (!tab || (p = atoi(line)) < 1 || p > PADS_PLAYERS) return;
	n = strcspn(tab + 1, "\n");
	if (!n || n >= PADS_KEY) return;
	{
		char key[PADS_KEY];

		memcpy(key, tab + 1, n);
		key[n] = '\0';
		if (pads_rule_claimed(c, key) >= 0) return;
		memcpy(c[p - 1], key, n + 1);
	}
}

static inline void pads_rule_assign_end(pads_claims c)
{
	if (!c[0][0]) snprintf(c[0], PADS_KEY, "%s", PADS_NOBODY);
}

/* One line of /tmp/arcs-pads into buf: 0 for a player with nothing to write
 * (no claim, or player 1 held for the built-in controls), else its length */
static inline int pads_rule_status_line(char *buf, size_t n, int player, bool there, const char *key)
{
	if (!key[0] || !strcmp(key, PADS_NOBODY)) return 0;
	return snprintf(buf, n, "%d\t%d\t%s\n", player + 1, there ? 1 : 0, key);
}

/* One line of /tmp/arcs-pads read back: the player (from 0), whether it was
 * connected, its key into key; false for a line that isn't one */
static inline bool pads_rule_status_parse(const char *line, int *player, bool *there,
                                   char *key, size_t kn)
{
	const char *t1 = strchr(line, '\t'), *t2;
	int p;

	if (!t1 || !(t2 = strchr(t1 + 1, '\t'))) return false;
	if ((p = atoi(line)) < 1 || p > PADS_PLAYERS) return false;
	if (t1[1] != '0' && t1[1] != '1') return false;
	if (!t2[1] || t2[1] == '\n') return false;
	*player = p - 1;
	*there = t1[1] == '1';
	snprintf(key, kn, "%.*s", (int)strcspn(t2 + 1, "\n"), t2 + 1);
	return true;
}

/* Whether a pad that went is told to the launcher (/tmp/arcs-pads-lost) and
 * stops the game: a player's, gone in play. Not one that went while the game
 * was paused: the launcher's menu was up and showed it, and saying so on
 * resume was a stale report of a pad since reassigned (2026-11-08). */
static inline bool pads_rule_lost(int player, bool paused)
{
	return player >= 0 && !paused;
}

/* Where a claimed pad's buttons go (s, as the built-in pad's bits; mode the
 * bit of MENU): player 1's into p1, with the built-in controls; players 2 to
 * 4's into bits[player]; MENU from any claimed pad into p1, so Home or Guide
 * opens the menu whoever presses it. An unclaimed pad (-1) sends nothing. */
static inline void pads_rule_route(int player, uint32_t s, uint32_t mode,
                                   uint32_t *p1, uint32_t bits[PADS_PLAYERS])
{
	if (player < 0 || player >= PADS_PLAYERS) return;
	*p1 |= s & mode;
	if (player == 0) *p1 |= s;
	else             bits[player] |= s & ~mode;
}

#endif
