/* RikuGame: the ARC-S controllers' rules (port/arcs_pads_rules.h) on made-up
 * pads, no SDL and no files. A pad here is what arcs_pads.h keeps of one: its
 * key and its player. scan() and press() do what pads_scan and pads_gather do
 * with the rules; each case is a session from a fresh boot. */
#include "../port/arcs_pads_rules.h"

#define MODE (1u << 14)          /* P_MODE in arcs_pads.h */
#define SOUTH (1u << 4)

static int fails;

#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

struct pad { char key[PADS_KEY]; int player; bool open; };
static pads_claims claims;
static struct pad pads[8];

static void fresh(void)
{
	memset(claims, 0, sizeof claims);
	memset(pads, 0, sizeof pads);
}

/* A pad found by the once-a-second look: back to its player, if it had one */
static int scan(const char *guid, const char *uniq, const char *name)
{
	int k;

	for (k = 0; k < 8 && pads[k].open; k++) { }
	pads_rule_key(guid, uniq, name, pads[k].key);
	pads[k].open = true;
	pads[k].player = pads_rule_claimed(claims, pads[k].key);
	return k;
}

static int press(int k)
{
	if (pads[k].player < 0) pads[k].player = pads_rule_claim(claims, pads[k].key);
	return pads[k].player;
}

static void gone(int k) { pads[k].open = false; }

/* After a Reassign, every open pad's player is its key's */
static void reassign(const char *const *lines)
{
	int k;

	pads_rule_assign_begin(claims);
	for (; *lines; lines++) pads_rule_assign_line(claims, *lines);
	pads_rule_assign_end(claims);
	for (k = 0; k < 8; k++)
		if (pads[k].open) pads[k].player = pads_rule_claimed(claims, pads[k].key);
}

/* /tmp/arcs-pads as pads_write writes it */
static void status(char *out, size_t n)
{
	int p, k, w = 0;

	out[0] = '\0';
	for (p = 0; p < PADS_PLAYERS; p++) {
		bool there = false;

		for (k = 0; k < 8; k++)
			if (pads[k].open && pads[k].player == p) there = true;
		w += pads_rule_status_line(out + w, n - w, p, there, claims[p]);
	}
}

#define DS4 "030000004c050000cc09000011810000"
#define LITE "05000000c82d00005112000000010000"
#define T3 "03000000790000004618000010010000"

int main(void)
{
	char s[512], key[PADS_KEY];
	int a, b, c, d, e, p;
	bool there;

	/* Keys */
	pads_rule_key(DS4, "a4:ae:12:00:00:01", "Wireless Controller", key);
	CHECK(!strcmp(key, DS4 "/a4:ae:12:00:00:01 Wireless Controller"), "key with id: %s", key);
	pads_rule_key(T3, "", "GameSir T3 Lite", key);
	CHECK(!strcmp(key, T3 " GameSir T3 Lite"), "key, no id: %s", key);
	pads_rule_key(T3, NULL, NULL, key);
	CHECK(!strcmp(key, T3 " "), "key, no id or name: '%s'", key);
	pads_rule_key(T3, "SN 01\t2", "Pad", key);
	CHECK(!strcmp(key, T3 "/SN_01_2 Pad"), "an id's spaces made _: %s", key);
	CHECK(!strcmp(pads_rule_name(key), "Pad"), "the name after the first space");
	pads_rule_key(LITE, "e4:17:d8:00:00:01", "8BitDo Lite 2", key);
	CHECK(!strcmp(pads_rule_name(key), "8BitDo Lite 2"), "a name with spaces kept whole");
	{
		char longname[200];

		memset(longname, 'x', sizeof longname - 1);
		longname[sizeof longname - 1] = '\0';
		pads_rule_key(DS4, "a4:ae:12:00:00:01", longname, key);
		CHECK(strlen(key) == PADS_KEY - 1, "a long name cut to the key's size");
	}

	/* Devices that aren't pads */
	CHECK(pads_rule_skip(PADS_BUILTIN), "the built-in controls skipped");
	CHECK(pads_rule_skip("Wireless Controller Motion Sensors"), "DS4 motion sensors skipped");
	CHECK(pads_rule_skip("Wireless Controller Touchpad"), "DS4 touchpad skipped");
	CHECK(!pads_rule_skip("Wireless Controller") && !pads_rule_skip(NULL), "a pad opened");

	/* Press to claim: the first pad pressed joins player 1, the next is 2 */
	fresh();
	a = scan(DS4, "a4:ae:12:00:00:01", "Wireless Controller");
	b = scan(LITE, "e4:17:d8:00:00:01", "8BitDo Lite 2");
	CHECK(pads[a].player == -1 && pads[b].player == -1, "nobody claimed before a press");
	status(s, sizeof s);
	CHECK(!s[0], "no players, an empty file: '%s'", s);
	CHECK(press(b) == 0, "the first pressed joins player 1");
	CHECK(press(a) == 1, "the next is player 2");
	CHECK(press(b) == 0, "pressing again keeps the player");

	/* Built-in plus external on player 1; MENU from any pad */
	{
		uint32_t p1 = SOUTH, bits[PADS_PLAYERS] = { 0 };

		pads_rule_route(0, 1u << 0, MODE, &p1, bits);
		CHECK(p1 == (SOUTH | 1u), "player 1's pad adds to the built-in controls");
		pads_rule_route(1, SOUTH | MODE, MODE, &p1, bits);
		CHECK(bits[1] == SOUTH && (p1 & MODE), "player 2's MENU to the menu, the rest its own");
		pads_rule_route(-1, SOUTH | MODE, MODE, &p1, bits);
		CHECK(bits[0] == 0 && bits[2] == 0 && bits[3] == 0, "an unclaimed pad sends nothing");
	}

	/* Four players at most */
	fresh();
	a = scan(DS4, "a4:ae:12:00:00:01", "Wireless Controller");
	b = scan(DS4, "a4:ae:12:00:00:02", "Wireless Controller");
	c = scan(LITE, "e4:17:d8:00:00:01", "8BitDo Lite 2");
	d = scan(T3, "", "GameSir T3 Lite");
	e = scan(LITE, "e4:17:d8:00:00:02", "8BitDo Lite 2");
	CHECK(press(a) == 0 && press(b) == 1 && press(c) == 2 && press(d) == 3, "four claim 1-4");
	CHECK(press(e) == -1, "a fifth claims nothing");
	CHECK(press(e) == -1 && pads_rule_claimed(claims, pads[e].key) == -1, "and stays out");

	/* Two of one model, told apart by the unique id */
	CHECK(strcmp(pads[a].key, pads[b].key) && pads[a].player != pads[b].player,
	      "two DualShock 4s, two players");

	/* Reconnect: a pad that went keeps its player, and comes back to it */
	fresh();
	a = scan(DS4, "a4:ae:12:00:00:01", "Wireless Controller");
	b = scan(LITE, "e4:17:d8:00:00:01", "8BitDo Lite 2");
	press(a); press(b);
	gone(b);
	CHECK(pads_rule_lost(pads[b].player, false), "a player's pad gone in play is told");
	status(s, sizeof s);
	CHECK(!strcmp(s, "1\t1\t" DS4 "/a4:ae:12:00:00:01 Wireless Controller\n"
	                 "2\t0\t" LITE "/e4:17:d8:00:00:01 8BitDo Lite 2\n"), "gone shows 0: %s", s);
	c = scan(LITE, "e4:17:d8:00:00:01", "8BitDo Lite 2");
	CHECK(pads[c].player == 1, "back to player 2 without a press");
	d = scan(T3, "", "GameSir T3 Lite");
	CHECK(press(d) == 2, "a new pad meanwhile is player 3, not 2's");

	/* Duplicate observations: a Bluetooth pad open twice, old and new */
	fresh();
	a = scan(DS4, "a4:ae:12:00:00:01", "Wireless Controller");
	CHECK(press(a) == 0, "claims player 1");
	b = scan(DS4, "a4:ae:12:00:00:01", "Wireless Controller");
	CHECK(pads[b].player == 0, "the second sighting is the same player");
	pads[b].player = -1;      /* even if seen before the claim was made */
	CHECK(press(b) == 0, "and pressing it never takes a second player");
	CHECK(!claims[1][0], "player 2 left free");

	/* Without unique ids, two of one model are one key: one player (known) */
	fresh();
	a = scan(T3, "", "GameSir T3 Lite");
	b = scan(T3, "", "GameSir T3 Lite");
	CHECK(press(a) == 0 && press(b) == 0, "two T3s with no id share player 1");

	/* Reassign */
	fresh();
	a = scan(DS4, "a4:ae:12:00:00:01", "Wireless Controller");
	b = scan(LITE, "e4:17:d8:00:00:01", "8BitDo Lite 2");
	c = scan(T3, "", "GameSir T3 Lite");
	press(a); press(b); press(c);
	{
		char l1[PADS_KEY + 8], l2[PADS_KEY + 8], l3[PADS_KEY + 8];
		const char *lines[] = { l1, l2, l3, "x\tjunk", "9\tkey", "2\t", "2", NULL };

		snprintf(l1, sizeof l1, "1\t%s\n", pads[c].key);
		snprintf(l2, sizeof l2, "2\t%s\n", pads[a].key);
		snprintf(l3, sizeof l3, "3\t%s", pads[c].key);       /* given twice */
		reassign(lines);
	}
	CHECK(pads[c].player == 0 && pads[a].player == 1, "the order given");
	CHECK(pads[b].player == -1 && !claims[2][0], "a pad not given claims again; a key once");
	CHECK(press(b) == 2, "and claims the first free when pressed");

	/* Reassign with no pad on player 1: the built-in controls alone */
	{
		char l1[PADS_KEY + 8];
		const char *lines[] = { l1, NULL };

		snprintf(l1, sizeof l1, "2\t%s", pads[a].key);
		reassign(lines);
	}
	CHECK(!strcmp(claims[0], PADS_NOBODY) && pads[a].player == 1, "player 1 held");
	CHECK(press(b) == 2, "a pad pressed after is player 3, not a hand on 1");
	status(s, sizeof s);
	CHECK(!strncmp(s, "2\t1\t", 4), "player 1 held isn't written: %s", s);

	/* Ext. Cont. Joins As: Player 2 */
	CHECK(pads_rule_first("2\n") == 2 && pads_rule_first("1\n") == 1 && pads_rule_first("") == 1 &&
	      pads_rule_first(NULL) == 1 && pads_rule_first("x") == 1, "the setting's file read");
	fresh();
	pads_rule_reset(claims, 2);
	a = scan(DS4, "a4:ae:12:00:00:01", "Wireless Controller");
	b = scan(LITE, "e4:17:d8:00:00:01", "8BitDo Lite 2");
	CHECK(press(a) == 1, "Player 2: the first pad pressed is player 2");
	CHECK(press(b) == 2, "the next player 3");
	status(s, sizeof s);
	CHECK(!strncmp(s, "2\t1\t", 4), "player 1, the device alone, isn't written: %s", s);
	/* Changed back to Player 1: afresh, everyone presses again */
	pads_rule_reset(claims, 1);
	pads[a].player = pads[b].player = -1;
	CHECK(press(b) == 0 && press(a) == 1, "Player 1 again: the first pressed joins player 1");
	fresh();
	pads_rule_reset(claims, 2);
	c = scan(T3, "", "GameSir T3 Lite");
	d = scan(DS4, "a4:ae:12:00:00:01", "Wireless Controller");
	e = scan(DS4, "a4:ae:12:00:00:02", "Wireless Controller");
	CHECK(press(c) == 1 && press(d) == 2 && press(e) == 3, "Player 2: three pads, players 2 to 4");
	b = scan(LITE, "e4:17:d8:00:00:01", "8BitDo Lite 2");
	CHECK(press(b) == -1, "a fourth pad: no player left");

	/* Gone while paused: the menu showed it, nothing told on resume */
	CHECK(!pads_rule_lost(1, true), "gone while paused, not told");
	CHECK(!pads_rule_lost(-1, false), "an unclaimed pad gone, not told");

	/* /tmp/arcs-pads read back */
	CHECK(pads_rule_status_parse("3\t0\t" DS4 "/a4 Wireless Controller\n", &p, &there, key, sizeof key)
	      && p == 2 && !there && !strcmp(key, DS4 "/a4 Wireless Controller"), "a line read back");
	CHECK(pads_rule_status_parse("1\t1\tk n", &p, &there, key, sizeof key) && p == 0 && there,
	      "without its newline");
	CHECK(!pads_rule_status_parse("5\t1\tk n\n", &p, &there, key, sizeof key), "player 5 refused");
	CHECK(!pads_rule_status_parse("1\t2\tk n\n", &p, &there, key, sizeof key), "connected 2 refused");
	CHECK(!pads_rule_status_parse("1\t1\t\n", &p, &there, key, sizeof key), "no key refused");
	CHECK(!pads_rule_status_parse("1\tk n\n", &p, &there, key, sizeof key), "the assign format refused");
	CHECK(!pads_rule_status_parse("", &p, &there, key, sizeof key), "empty refused");
	CHECK(pads_rule_status_line(s, sizeof s, 0, true, "") == 0, "no claim, no line");

	if (fails) { printf("%d pads rule check(s) failed\n", fails); return 1; }
	printf("ok: controller rules (claim, reconnect, reassign, file lines)\n");
	return 0;
}
