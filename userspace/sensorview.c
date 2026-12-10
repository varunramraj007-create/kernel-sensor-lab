/*
 * sensorview - show the ESP32 readings that the esp32_sensor driver puts in
 * sysfs. This is an ordinary Linux program: it only opens and reads files.
 *
 *   sensorview                    one line per second until Ctrl-C
 *   sensorview --once             one line, then exit
 *   sensorview --interval-ms 500  faster
 *   sensorview --dev DIR          read another folder (the tests use this)
 *
 * Output:
 *   seq=12 temp=24.60C hum=58.30% light=72% motion=1 age=350ms errors=0
 * A field the driver cannot give (no DHT22 -> "No data available") is "--".
 */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <glob.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define DEFAULT_GLOB     "/sys/bus/serial/drivers/esp32_sensor/serial*/"
#define INTERVAL_DEFAULT 1000
#define INTERVAL_MIN     100
#define INTERVAL_MAX     60000
#define FIELD_LEN        24

struct options {
	const char *dev;        /* NULL = find it with DEFAULT_GLOB */
	int once;
	long interval_ms;
};

static void usage(FILE *out)
{
	fprintf(out, "usage: sensorview [--dev DIR] [--once] [--interval-ms N]\n"
		"  N = %d..%d, default %d\n",
		INTERVAL_MIN, INTERVAL_MAX, INTERVAL_DEFAULT);
}

/* Returns 0 on success, 2 on a bad command line. */
static int parse_args(int argc, char **argv, struct options *o)
{
	int i;

	o->dev = NULL;
	o->once = 0;
	o->interval_ms = INTERVAL_DEFAULT;
	for (i = 1; i < argc; i++) {
		char *end;

		if (strcmp(argv[i], "--once") == 0) {
			o->once = 1;
		} else if (strcmp(argv[i], "--dev") == 0 && i + 1 < argc) {
			o->dev = argv[++i];
		} else if (strcmp(argv[i], "--interval-ms") == 0 && i + 1 < argc) {
			errno = 0;
			o->interval_ms = strtol(argv[++i], &end, 10);
			if (errno || *end || o->interval_ms < INTERVAL_MIN ||
			    o->interval_ms > INTERVAL_MAX) {
				fprintf(stderr, "sensorview: --interval-ms must be %d..%d\n",
					INTERVAL_MIN, INTERVAL_MAX);
				return 2;
			}
		} else if (strcmp(argv[i], "--help") == 0) {
			usage(stdout);
			exit(0);
		} else {
			fprintf(stderr, "sensorview: unknown option '%s'\n", argv[i]);
			usage(stderr);
			return 2;
		}
	}
	return 0;
}

/* Find the driver's sysfs folder. Writes it to out; returns 0 if found. */
static int find_device(const char *dev, char *out, size_t size)
{
	struct stat st;
	glob_t g;
	int found;

	if (dev) {
		if (stat(dev, &st) != 0 || !S_ISDIR(st.st_mode))
			return -1;
		snprintf(out, size, "%s", dev);
		return 0;
	}
	if (glob(DEFAULT_GLOB, 0, NULL, &g) != 0)
		return -1;
	found = g.gl_pathc > 0;
	if (found)
		snprintf(out, size, "%s", g.gl_pathv[0]);
	globfree(&g);
	return found ? 0 : -1;
}

/* Read one number from DIR/name. Returns 0 on success, -1 if unavailable. */
static int read_long(const char *dir, const char *name, long *value)
{
	char path[PATH_MAX];
	char text[32];
	char *end;
	FILE *f;
	int ok;

	snprintf(path, sizeof(path), "%s/%s", dir, name);
	f = fopen(path, "r");
	if (!f)
		return -1;
	/* A sysfs read that fails (e.g. ENODATA) makes fgets return NULL. */
	ok = fgets(text, sizeof(text), f) != NULL;
	fclose(f);
	if (!ok)
		return -1;
	errno = 0;
	*value = strtol(text, &end, 10);
	if (errno || end == text)
		return -1;
	return 0;
}

/* milli-units (24600) -> "24.60" followed by unit; "--" if unavailable. */
static void fmt_milli(char *out, const char *dir, const char *name,
		      const char *unit)
{
	long v;
	long centi;

	if (read_long(dir, name, &v) != 0) {
		snprintf(out, FIELD_LEN, "--");
		return;
	}
	centi = (v < 0 ? -v : v) / 10;
	snprintf(out, FIELD_LEN, "%s%ld.%02ld%s",
		 v < 0 ? "-" : "", centi / 100, centi % 100, unit);
}

static void fmt_plain(char *out, const char *dir, const char *name,
		      const char *unit)
{
	long v;

	if (read_long(dir, name, &v) != 0)
		snprintf(out, FIELD_LEN, "--");
	else
		snprintf(out, FIELD_LEN, "%ld%s", v, unit);
}

static void print_sample(const char *dir)
{
	char seq[FIELD_LEN], temp[FIELD_LEN], hum[FIELD_LEN], light[FIELD_LEN];
	char motion[FIELD_LEN], age[FIELD_LEN], errors[FIELD_LEN];

	fmt_plain(seq, dir, "seq", "");
	fmt_milli(temp, dir, "temperature", "C");
	fmt_milli(hum, dir, "humidity", "%");
	fmt_plain(light, dir, "light", "%");
	fmt_plain(motion, dir, "motion", "");
	fmt_plain(age, dir, "last_update_ms", "ms");
	fmt_plain(errors, dir, "errors", "");
	printf("seq=%s temp=%s hum=%s light=%s motion=%s age=%s errors=%s\n",
	       seq, temp, hum, light, motion, age, errors);
	fflush(stdout);
}

int main(int argc, char **argv)
{
	struct options o;
	char dir[PATH_MAX];
	struct timespec pause;
	int rc = parse_args(argc, argv, &o);

	if (rc != 0)
		return rc;
	if (find_device(o.dev, dir, sizeof(dir)) != 0) {
		fprintf(stderr, "sensorview: no esp32_sensor device found "
			"(is the driver loaded?)\n");
		return 1;
	}
	pause.tv_sec = o.interval_ms / 1000;
	pause.tv_nsec = (o.interval_ms % 1000) * 1000000L;
	for (;;) {
		print_sample(dir);
		if (o.once)
			return 0;
		nanosleep(&pause, NULL);        /* Ctrl-C ends the program */
	}
}
