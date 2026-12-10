/*
 * ksl_proto.h - the Kernel Sensor Lab line protocol.
 *
 * The ESP32 and the Linux driver talk in short text lines, like GPS (NMEA):
 *
 *     $KSL,12,2460,5830,72,1*41\n
 *      |   |  |    |    |  |  |
 *      |   |  |    |    |  |  +-- checksum: XOR of every char between $ and *
 *      |   |  |    |    |  +----- motion (0/1)
 *      |   |  |    |    +-------- light (0-100 %)
 *      |   |  |    +------------- humidity in 1/100 % (58.30 %), or NA
 *      |   |  +------------------ temperature in 1/100 degC (24.60 C), or NA
 *      |   +--------------------- sequence number
 *      +------------------------- message tag
 *
 * Other messages:  $HELLO,<fw>    ESP32 just booted (driver re-sends settings)
 *                  $LED,<0|1>     board -> ESP32: switch the LED
 *                  $INT,<ms>      board -> ESP32: report every <ms> milliseconds
 *                  $ACK,<LED|INT> ESP32 -> board: command done
 *
 * Text lines are easy to watch with picocom, and the '$' + checksum let the
 * receiver skip any junk (the ESP32 prints boot messages on the same wire).
 *
 * This file is compiled into THREE programs: the ESP32 firmware, the Linux
 * kernel driver and the PC tools/tests. So it uses no C library functions
 * at all, only fixed-size integer types, and no 64-bit division (32-bit ARM
 * kernels do not allow it).
 */
#ifndef KSL_PROTO_H
#define KSL_PROTO_H

#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stddef.h>
#include <stdint.h>
#endif

#define KSL_MAX_LINE     80                 /* chars per line, without '\n' */
#define KSL_VALUE_NA     (-2147483647 - 1)  /* "not available" (INT32_MIN) */
#define KSL_INT_MIN_MS   500
#define KSL_INT_MAX_MS   60000

#define KSL_TEMP_MIN     (-4000)            /* DHT22 range: -40.00 .. 80.00 C */
#define KSL_TEMP_MAX     8000
#define KSL_HUM_MIN      0                  /* 0.00 .. 100.00 % */
#define KSL_HUM_MAX      10000

enum ksl_msg_type {
	KSL_MSG_READING,
	KSL_MSG_HELLO,
	KSL_MSG_LED,
	KSL_MSG_INT,
	KSL_MSG_ACK,
};

enum ksl_err {
	KSL_OK           = 0,
	KSL_ERR_FORMAT   = -1,  /* not a valid KSL line */
	KSL_ERR_CHECKSUM = -2,  /* line damaged on the wire */
	KSL_ERR_TOO_LONG = -3,  /* line longer than KSL_MAX_LINE was dropped */
	KSL_ERR_RANGE    = -4,  /* well-formed, but a value is impossible */
	KSL_ERR_NOSPACE  = -5,  /* output buffer too small */
	KSL_ERR_NO_START = -6,  /* no '$' at all: not meant for us (boot text) */
};

struct ksl_reading {
	uint32_t seq;
	int32_t temp_centi_c;   /* or KSL_VALUE_NA */
	int32_t hum_centi_pct;  /* or KSL_VALUE_NA */
	uint8_t light_pct;
	uint8_t motion;
};

struct ksl_msg {
	enum ksl_msg_type type;
	union {
		struct ksl_reading reading;     /* KSL_MSG_READING */
		uint32_t fw_version;            /* KSL_MSG_HELLO */
		uint8_t led_on;                 /* KSL_MSG_LED */
		uint32_t interval_ms;           /* KSL_MSG_INT */
		enum ksl_msg_type acked;        /* KSL_MSG_ACK: LED or INT */
	} u;
};

/* Collects bytes until a '\n' arrives (see ksl_line_feed). */
struct ksl_line_buf {
	char buf[KSL_MAX_LINE + 1];
	size_t len;
	int overflow;   /* current line is too long: drop it at '\n' */
	int ready;      /* last call returned a complete line */
};

/* XOR of len chars of body (the part between '$' and '*'). */
uint8_t ksl_checksum(const char *body, size_t len);

/*
 * Write msg as one line ("$...*XX\n") plus a terminating NUL into out.
 * Returns the line length including '\n' (not the NUL),
 * KSL_ERR_RANGE if a value is impossible, or KSL_ERR_NOSPACE if size is too
 * small (nothing past out[size - 1] is ever written).
 */
int ksl_format(char *out, size_t size, const struct ksl_msg *msg);

/*
 * Parse one line (without '\n'; a trailing '\r' is ignored; any bytes
 * before the first '$' are skipped). Returns KSL_OK and fills *out, or a
 * negative enum ksl_err.
 */
int ksl_parse(const char *line, size_t len, struct ksl_msg *out);

void ksl_line_init(struct ksl_line_buf *lb);

/*
 * Feed one received byte.
 * Returns 1 when a complete non-empty line is in lb->buf (NUL-terminated,
 * length lb->len; valid until the next call), 0 when more bytes are needed,
 * or KSL_ERR_TOO_LONG when an over-long line just ended and was dropped.
 */
int ksl_line_feed(struct ksl_line_buf *lb, char c);

#endif /* KSL_PROTO_H */
