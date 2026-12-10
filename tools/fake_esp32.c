/*
 * fake_esp32.c - pretend to be the ESP32 so the board can be tested
 * without any hardware.
 *
 * It listens on a Unix socket. QEMU connects its second serial port
 * (UART1 of the emulated board) to that socket, so whatever this program
 * writes arrives at the kernel driver exactly as if a real ESP32 sent it.
 *
 *   fake_esp32 --socket /tmp/ksl.sock          # start this FIRST
 *   board/start-qemu.sh --fake /tmp/ksl.sock   # then the board
 *
 * What it prints (the QEMU tests read these lines):
 *   LED ON / LED OFF   a $LED command arrived (and was ACKed)
 *   INT <ms>           a $INT command arrived (and was ACKed)
 *   DROPPED <line>     command ignored on purpose (--drop-cmds)
 *   RX ERROR <code>    a damaged line arrived from the board
 *
 * --rehello-after N simulates an ESP32 reset: N readings after the driver
 * sent its first command, the fake sends $HELLO again.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <getopt.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "ksl_proto.h"

#define JUNK_BYTES 300

struct options {
	const char *socket_path;
	unsigned interval_ms;
	unsigned bad_every;
	unsigned junk_every;
	unsigned drop_cmds;
	unsigned rehello_after;
	unsigned fw_version;
	int no_dht;
	int verbose;
};

struct state {
	int client;                     /* -1 when nobody is connected */
	struct ksl_line_buf rx;
	uint32_t seq;
	unsigned readings_this_conn;
	unsigned readings_since_cmd;    /* counted once the driver has talked */
	int got_cmd;
	unsigned dropped;
	int rehello_done;
	long long next_reading_ms;
};

static volatile sig_atomic_t g_stop;

static void on_signal(int sig)
{
	(void)sig;
	g_stop = 1;
}

static long long now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void usage(const char *prog)
{
	fprintf(stderr,
		"usage: %s --socket PATH [--interval-ms N] [--bad-every N]\n"
		"          [--junk-every N] [--no-dht] [--drop-cmds N]\n"
		"          [--rehello-after N] [--fw N] [--verbose]\n", prog);
}

static int parse_uint(const char *s, unsigned *out)
{
	char *end;
	unsigned long v;

	errno = 0;
	v = strtoul(s, &end, 10);
	if (errno || *s == '\0' || *end != '\0' || v > 0xFFFFFFFFul)
		return -1;
	*out = (unsigned)v;
	return 0;
}

static int parse_args(int argc, char **argv, struct options *o)
{
	static const struct option longopts[] = {
		{ "socket",        required_argument, NULL, 's' },
		{ "interval-ms",   required_argument, NULL, 'i' },
		{ "bad-every",     required_argument, NULL, 'b' },
		{ "junk-every",    required_argument, NULL, 'j' },
		{ "no-dht",        no_argument,       NULL, 'n' },
		{ "drop-cmds",     required_argument, NULL, 'd' },
		{ "rehello-after", required_argument, NULL, 'r' },
		{ "fw",            required_argument, NULL, 'f' },
		{ "verbose",       no_argument,       NULL, 'v' },
		{ NULL, 0, NULL, 0 }
	};
	int c;

	memset(o, 0, sizeof(*o));
	o->interval_ms = 2000;
	o->fw_version = 1;
	while ((c = getopt_long(argc, argv, "", longopts, NULL)) != -1) {
		unsigned *target = NULL;

		switch (c) {
		case 's': o->socket_path = optarg; continue;
		case 'n': o->no_dht = 1; continue;
		case 'v': o->verbose = 1; continue;
		case 'i': target = &o->interval_ms; break;
		case 'b': target = &o->bad_every; break;
		case 'j': target = &o->junk_every; break;
		case 'd': target = &o->drop_cmds; break;
		case 'r': target = &o->rehello_after; break;
		case 'f': target = &o->fw_version; break;
		default: return -1;
		}
		if (parse_uint(optarg, target)) {
			fprintf(stderr, "fake_esp32: bad number '%s'\n", optarg);
			return -1;
		}
	}
	if (!o->socket_path || optind != argc)
		return -1;
	if (o->interval_ms < KSL_INT_MIN_MS || o->interval_ms > KSL_INT_MAX_MS) {
		fprintf(stderr, "fake_esp32: --interval-ms must be %d..%d\n",
			KSL_INT_MIN_MS, KSL_INT_MAX_MS);
		return -1;
	}
	return 0;
}

static int open_listener(const char *path)
{
	struct sockaddr_un addr;
	int fd;

	if (strlen(path) >= sizeof(addr.sun_path)) {
		fprintf(stderr, "fake_esp32: socket path too long\n");
		return -1;
	}
	fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0) {
		perror("fake_esp32: socket");
		return -1;
	}
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	strcpy(addr.sun_path, path);
	unlink(path);   /* left over from an earlier run */
	if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
	    listen(fd, 1) < 0) {
		perror("fake_esp32: bind/listen");
		close(fd);
		return -1;
	}
	return fd;
}

/* Send all bytes; on failure drop the client (the board went away). */
static void send_bytes(struct state *st, const char *buf, size_t len)
{
	while (st->client >= 0 && len > 0) {
		ssize_t n = send(st->client, buf, len, MSG_NOSIGNAL);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0) {
			printf("board disconnected (send failed)\n");
			close(st->client);
			st->client = -1;
			return;
		}
		buf += n;
		len -= (size_t)n;
	}
}

static void send_msg(struct state *st, const struct options *o,
		     const struct ksl_msg *m, int corrupt)
{
	char line[KSL_MAX_LINE + 2];
	int n = ksl_format(line, sizeof(line), m);

	if (n < 0) {
		fprintf(stderr, "fake_esp32: cannot format message (%d)\n", n);
		return;
	}
	if (corrupt)    /* flip the last checksum digit: '0'<->'1', 'A'<->'@' */
		line[n - 2] ^= 1;
	if (o->verbose)
		printf("TX %.*s%s\n", n - 1, line, corrupt ? " (corrupted)" : "");
	send_bytes(st, line, (size_t)n);
}

static void send_hello(struct state *st, const struct options *o)
{
	struct ksl_msg m;

	memset(&m, 0, sizeof(m));
	m.type = KSL_MSG_HELLO;
	m.u.fw_version = o->fw_version;
	send_msg(st, o, &m, 0);
}

static void send_ack(struct state *st, const struct options *o,
		     enum ksl_msg_type what)
{
	struct ksl_msg m;

	memset(&m, 0, sizeof(m));
	m.type = KSL_MSG_ACK;
	m.u.acked = what;
	send_msg(st, o, &m, 0);
}

static void send_junk(struct state *st)
{
	char junk[JUNK_BYTES + 1];
	int i;

	for (i = 0; i < JUNK_BYTES; i++) {
		char c = (char)(1 + rand() % 255);

		junk[i] = (c == '\n') ? 'x' : c;
	}
	junk[JUNK_BYTES] = '\n';
	send_bytes(st, junk, sizeof(junk));
}

/* Slowly changing, realistic-looking values (triangle waves, no libm). */
static int32_t triangle(uint32_t step, int32_t lo, int32_t hi, int32_t inc)
{
	int32_t span = hi - lo;
	int32_t pos = (int32_t)((step * (uint32_t)inc) % (uint32_t)(2 * span));

	return lo + (pos <= span ? pos : 2 * span - pos);
}

static void send_reading(struct state *st, const struct options *o)
{
	struct ksl_msg m;
	unsigned count;

	memset(&m, 0, sizeof(m));
	m.type = KSL_MSG_READING;
	m.u.reading.seq = st->seq++;
	m.u.reading.temp_centi_c = o->no_dht ? KSL_VALUE_NA :
				   triangle(st->seq, 2200, 2800, 13);
	m.u.reading.hum_centi_pct = o->no_dht ? KSL_VALUE_NA :
				    triangle(st->seq, 4000, 7000, 37);
	m.u.reading.light_pct = (uint8_t)triangle(st->seq, 0, 100, 7);
	m.u.reading.motion = (st->seq % 3) == 0;

	count = ++st->readings_this_conn;
	if (o->junk_every && count % o->junk_every == 0)
		send_junk(st);
	send_msg(st, o, &m, o->bad_every && count % o->bad_every == 0);

	if (st->got_cmd)
		st->readings_since_cmd++;
	if (o->rehello_after && !st->rehello_done &&
	    st->readings_since_cmd == o->rehello_after) {
		printf("simulating ESP32 reset: sending HELLO again\n");
		st->rehello_done = 1;
		send_hello(st, o);
	}
}

static void handle_line(struct state *st, struct options *o,
			const char *line, size_t len)
{
	struct ksl_msg m;
	int rc = ksl_parse(line, len, &m);

	if (rc != KSL_OK) {
		printf("RX ERROR %d\n", rc);
		return;
	}
	if (m.type != KSL_MSG_LED && m.type != KSL_MSG_INT) {
		printf("RX ignored (not a command)\n");
		return;
	}
	st->got_cmd = 1;
	if (st->dropped < o->drop_cmds) {
		st->dropped++;
		printf("DROPPED %.*s\n", (int)len, line);
		return;
	}
	if (m.type == KSL_MSG_LED) {
		printf("LED %s\n", m.u.led_on ? "ON" : "OFF");
		send_ack(st, o, KSL_MSG_LED);
	} else {
		printf("INT %u\n", (unsigned)m.u.interval_ms);
		o->interval_ms = m.u.interval_ms;
		send_ack(st, o, KSL_MSG_INT);
	}
}

static void read_client(struct state *st, struct options *o)
{
	char buf[256];
	ssize_t n = read(st->client, buf, sizeof(buf));
	ssize_t i;

	if (n < 0 && errno == EINTR)
		return;
	if (n <= 0) {
		printf("board disconnected\n");
		close(st->client);
		st->client = -1;
		return;
	}
	for (i = 0; i < n && st->client >= 0; i++) {
		int rc = ksl_line_feed(&st->rx, buf[i]);

		if (rc == 1)
			handle_line(st, o, st->rx.buf, st->rx.len);
		else if (rc < 0)
			printf("RX ERROR %d\n", rc);
	}
}

static void accept_client(int listener, struct state *st,
			  const struct options *o)
{
	st->client = accept(listener, NULL, NULL);
	if (st->client < 0) {
		if (errno != EINTR)
			perror("fake_esp32: accept");
		return;
	}
	printf("board connected\n");
	ksl_line_init(&st->rx);
	st->readings_this_conn = 0;
	st->readings_since_cmd = 0;
	st->got_cmd = 0;
	send_hello(st, o);
	st->next_reading_ms = now_ms() + o->interval_ms;
}

static void run(int listener, struct options *o)
{
	struct state st;

	memset(&st, 0, sizeof(st));
	st.client = -1;
	while (!g_stop) {
		struct pollfd pfd;
		int timeout = -1;

		if (st.client < 0) {
			pfd.fd = listener;
		} else {
			long long wait = st.next_reading_ms - now_ms();

			pfd.fd = st.client;
			timeout = wait > 0 ? (int)wait : 0;
		}
		pfd.events = POLLIN;
		pfd.revents = 0;
		if (poll(&pfd, 1, timeout) < 0) {
			if (errno == EINTR)
				continue;
			perror("fake_esp32: poll");
			break;
		}
		if (st.client < 0) {
			if (pfd.revents & POLLIN)
				accept_client(listener, &st, o);
			continue;
		}
		if (pfd.revents & (POLLIN | POLLHUP | POLLERR))
			read_client(&st, o);
		if (st.client >= 0 && now_ms() >= st.next_reading_ms) {
			send_reading(&st, o);
			st.next_reading_ms += o->interval_ms;
		}
	}
	if (st.client >= 0)
		close(st.client);
}

int main(int argc, char **argv)
{
	struct options o;
	struct sigaction sa;
	int listener;

	if (parse_args(argc, argv, &o)) {
		usage(argv[0]);
		return 2;
	}
	setvbuf(stdout, NULL, _IOLBF, 0);   /* tests read our output live */
	srand(1);

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_signal;
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	signal(SIGPIPE, SIG_IGN);

	listener = open_listener(o.socket_path);
	if (listener < 0)
		return 1;
	printf("fake_esp32: waiting for the board on %s (interval %u ms)\n",
	       o.socket_path, o.interval_ms);
	run(listener, &o);
	close(listener);
	unlink(o.socket_path);
	printf("fake_esp32: stopped\n");
	return 0;
}
