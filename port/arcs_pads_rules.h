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
 * name. The id keeps two pads of one model (two DualShock 4s) apart, which
 * would otherwise share a key and a player. Everything after the first space
 * is the name. */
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

/* Build a pad's key from its GUID, unique id ("" or NULL for none) and name */
static inline void pads_rule_key(const char *guid, const char *uniq, const char *name, char *out)
{
	char u[48];
	int i;

	snprintf(u, sizeof u, "%s", uniq ? uniq : "");
	for (i = 0; u[i]; i++)                /* the key's first space is the name's */
		if (u[i] == ' ' || u[i] == '\t') u[i] = '_';
	snprintf(out, PADS_KEY, "%s%s%s %s", guid, u[0] ? "/" : "", u, name ? name : "");
}

/* Return the name part of a key */
static inline const char *pads_rule_name(const char *key)
{
	const char *sp = strchr(key, ' ');

	return sp ? sp + 1 : key;
}

/* Ignore the built-in controls (read by the device file) and controller
 * sensor and touchpad subdevices, which SDL lists as separate joysticks
 * without gamepad buttons. */
static inline bool pads_rule_skip(const char *name)
{
	return name && (!strcmp(name, PADS_BUILTIN) || strstr(name, "Motion Sensors") ||
	                strstr(name, "Touchpad"));
}

/* Return the player a key claimed this session, or -1 */
static inline int pads_rule_claimed(pads_claims c, const char *key)
{
	int p;

	for (p = 0; p < PADS_PLAYERS; p++)
		if (c[p][0] && !strcmp(c[p], key)) return p;
	return -1;
}

/* Reuse an existing identity's claim; duplicate observations during reconnect
 * must not allocate a second player. Otherwise take player 1 if no pad has
 * joined it, else the first free of 2 to 4. -1 when all four are taken. */
static inline int pads_rule_claim(pads_claims c, const char *key)
{
	int p = pads_rule_claimed(c, key);

	if (p >= 0) return p;
	for (p = 0; p < PADS_PLAYERS && c[p][0]; p++) { }
	if (p == PADS_PLAYERS) return -1;
	snprintf(c[p], PADS_KEY, "%s", key);
	return p;
}

/* Clear every claim so pads join again by pressing: at the first game and
 * when Ext. Cont. Joins As changes. With first 2, hold player 1 for the
 * built-in controls so the first pad pressed is player 2; otherwise it joins
 * player 1 beside them. */
static inline void pads_rule_reset(pads_claims c, int first)
{
	memset(c, 0, sizeof(pads_claims));
	if (first == 2) snprintf(c[0], PADS_KEY, "%s", PADS_NOBODY);
}

/* Parse /tmp/arcs-pads-first: 2, or 1 for anything else, missing included */
static inline int pads_rule_first(const char *text)
{
	return text && atoi(text) == 2 ? 2 : 1;
}

/* Apply Reassign in three steps: begin clears every claim; each
 * /tmp/arcs-pads-assign line, "N<tab>KEY", gives a player its pad, skipping
 * malformed lines and keys already given so a pad has one player; end holds
 * player 1 for the built-in controls when no line gave it a pad. */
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

/* Format one /tmp/arcs-pads line; return 0 when the player has nothing to
 * write (no claim, or player 1 held for the built-in controls) */
static inline int pads_rule_status_line(char *buf, size_t n, int player, bool there, const char *key)
{
	if (!key[0] || !strcmp(key, PADS_NOBODY)) return 0;
	return snprintf(buf, n, "%d\t%d\t%s\n", player + 1, there ? 1 : 0, key);
}

/* Parse one /tmp/arcs-pads line into player (from 0), connected and key;
 * false for a malformed line */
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

/* Report a lost pad only for a claimed player during play. Suppress loss
 * reports for pads removed while paused; the launcher already observed them
 * and may have reassigned players. */
static inline bool pads_rule_lost(int player, bool paused)
{
	return player >= 0 && !paused;
}

/* Route a claimed pad's buttons: player 1's into p1 with the built-in
 * controls, players 2 to 4's into bits[player]. MENU from any claimed pad
 * goes to p1 so Home or Guide opens the menu for whoever presses it; an
 * unclaimed pad (-1) sends nothing. */
static inline void pads_rule_route(int player, uint32_t s, uint32_t mode,
                                   uint32_t *p1, uint32_t bits[PADS_PLAYERS])
{
	if (player < 0 || player >= PADS_PLAYERS) return;
	*p1 |= s & mode;
	if (player == 0) *p1 |= s;
	else             bits[player] |= s & ~mode;
}

#endif
