/* RikuGame: diatom_proto_send's bounds (src/proto.c). A short message and one
 * at the limit arrive whole; a longer one is refused, never cut short and
 * never written past the buffer. Built with AddressSanitizer by check-protosend,
 * so an overrun is a failure even when the bytes sent look right. Offline:
 * a socket in the build directory, no core. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "diatom.h"

void diatom_port_log(diatom_log_level level, const char *msg) { (void)level; (void)msg; }

static int fails;
static void ck(int cond, const char *what) { if (!cond) { printf("  FAIL %s\n", what); fails++; } }

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "proto-send-test.sock";
	static char big[5000], edge[1100], got[16384];
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	diatom_msg m;
	int c, i;
	ssize_t n, total = 0;

	unlink(path);
	if (!diatom_proto_listen(path)) { printf("  FAIL listen on %s\n", path); return 1; }
	snprintf(a.sun_path, sizeof a.sun_path, "%s", path);
	c = socket(AF_UNIX, SOCK_STREAM, 0);
	if (c < 0 || connect(c, (struct sockaddr *)&a, sizeof a) != 0) { printf("  FAIL connect\n"); return 1; }
	for (i = 0; i < 5 && !diatom_proto_connected(); i++) diatom_proto_poll(&m, 50, false);
	ck(diatom_proto_connected(), "the launcher's connection is taken");

	memset(big, 'x', sizeof big - 1);
	memset(edge, 'y', 1021);                 /* 1021 + newline + NUL = the 1024-byte buffer less one */
	diatom_proto_send("SHORT\tok=1");
	diatom_proto_send("%s", edge);
	diatom_proto_send("%s", big);
	diatom_proto_send("AFTER\tok=1");

	usleep(100000);
	while (total < (ssize_t)sizeof got - 1 && (n = recv(c, got + total, sizeof got - 1 - total, MSG_DONTWAIT)) > 0)
		total += n;
	got[total] = '\0';
	ck(strstr(got, "SHORT\tok=1\n") != NULL, "a short message arrives");
	{
		char want[1200];

		snprintf(want, sizeof want, "\n%s\n", edge);
		ck(strstr(got, want) != NULL, "a message at the limit arrives whole");
	}
	ck(strstr(got, "xxxxxxxxxx") == NULL, "a longer message is refused, not cut short");
	ck(strstr(got, "AFTER\tok=1\n") != NULL, "and the next message still goes");

	close(c);
	diatom_proto_close();
	unlink(path);
	if (fails) { printf("%d protocol send check(s) failed\n", fails); return 1; }
	printf("ok: protocol messages bounded (short, at the limit, refused past it)\n");
	return 0;
}
