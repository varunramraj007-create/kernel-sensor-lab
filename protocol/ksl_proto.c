// SPDX-License-Identifier: MIT
/*
 * ksl_proto.c - format and parse Kernel Sensor Lab protocol lines.
 *
 * See ksl_proto.h for the line format. Remember: this file is built into
 * the kernel too, so no printf/strlen/strtol here - only plain loops.
 */
#include "ksl_proto.h"

#define KSL_MAX_FIELDS  7       /* tag + 5 reading fields + 1 spare to detect extras */
#define U32_MAX_VALUE   0xFFFFFFFFu
#define S32_MAX_VALUE   2147483647u

static const char hex_upper[] = "0123456789ABCDEF";

uint8_t ksl_checksum(const char *body, size_t len)
{
	uint8_t sum = 0;
	size_t i;

	for (i = 0; i < len; i++)
		sum ^= (uint8_t)body[i];
	return sum;
}

/* ---------- writing ---------- */

/* A tiny bounded string builder: sets err instead of overflowing. */
struct ksl_writer {
	char *p;
	size_t n;
	size_t cap;
	int err;
};

static void w_char(struct ksl_writer *w, char c)
{
	if (w->n >= w->cap) {
		w->err = 1;
		return;
	}
	w->p[w->n++] = c;
}

static void w_str(struct ksl_writer *w, const char *s)
{
	while (*s)
		w_char(w, *s++);
}

static void w_u32(struct ksl_writer *w, uint32_t v)
{
	char digits[10];
	int i = 0;

	do {
		digits[i++] = (char)('0' + v % 10);
		v /= 10;
	} while (v);
	while (i)
		w_char(w, digits[--i]);
}

/* Signed value, or "NA" for KSL_VALUE_NA. */
static void w_s32_na(struct ksl_writer *w, int32_t v)
{
	if (v == KSL_VALUE_NA) {
		w_str(w, "NA");
	} else if (v < 0) {
		w_char(w, '-');
		w_u32(w, (uint32_t)(-v));
	} else {
		w_u32(w, (uint32_t)v);
	}
}

static int in_range_or_na(int32_t v, int32_t lo, int32_t hi)
{
	return v == KSL_VALUE_NA || (v >= lo && v <= hi);
}

static int reading_ok(const struct ksl_reading *r)
{
	return in_range_or_na(r->temp_centi_c, KSL_TEMP_MIN, KSL_TEMP_MAX) &&
	       in_range_or_na(r->hum_centi_pct, KSL_HUM_MIN, KSL_HUM_MAX) &&
	       r->light_pct <= 100 && r->motion <= 1;
}

/* Write the part between '$' and '*'. Returns KSL_OK or KSL_ERR_RANGE. */
static int write_body(struct ksl_writer *w, const struct ksl_msg *msg)
{
	const struct ksl_reading *r = &msg->u.reading;

	switch (msg->type) {
	case KSL_MSG_READING:
		if (!reading_ok(r))
			return KSL_ERR_RANGE;
		w_str(w, "KSL,");
		w_u32(w, r->seq);
		w_char(w, ',');
		w_s32_na(w, r->temp_centi_c);
		w_char(w, ',');
		w_s32_na(w, r->hum_centi_pct);
		w_char(w, ',');
		w_u32(w, r->light_pct);
		w_char(w, ',');
		w_u32(w, r->motion);
		return KSL_OK;
	case KSL_MSG_HELLO:
		w_str(w, "HELLO,");
		w_u32(w, msg->u.fw_version);
		return KSL_OK;
	case KSL_MSG_LED:
		if (msg->u.led_on > 1)
			return KSL_ERR_RANGE;
		w_str(w, msg->u.led_on ? "LED,1" : "LED,0");
		return KSL_OK;
	case KSL_MSG_INT:
		if (msg->u.interval_ms < KSL_INT_MIN_MS ||
		    msg->u.interval_ms > KSL_INT_MAX_MS)
			return KSL_ERR_RANGE;
		w_str(w, "INT,");
		w_u32(w, msg->u.interval_ms);
		return KSL_OK;
	case KSL_MSG_ACK:
		if (msg->u.acked == KSL_MSG_LED)
			w_str(w, "ACK,LED");
		else if (msg->u.acked == KSL_MSG_INT)
			w_str(w, "ACK,INT");
		else
			return KSL_ERR_RANGE;
		return KSL_OK;
	}
	return KSL_ERR_RANGE;
}

int ksl_format(char *out, size_t size, const struct ksl_msg *msg)
{
	char body[KSL_MAX_LINE + 1];
	struct ksl_writer bw = { body, 0, KSL_MAX_LINE, 0 };
	struct ksl_writer ow;
	uint8_t sum;
	size_t line_len;
	int rc;

	rc = write_body(&bw, msg);
	if (rc != KSL_OK)
		return rc;
	if (bw.err)
		return KSL_ERR_NOSPACE;

	/* '$' + body + '*' + 2 hex + '\n', then a NUL that is not counted. */
	line_len = 1 + bw.n + 1 + 2 + 1;
	if (size < line_len + 1)
		return KSL_ERR_NOSPACE;

	sum = ksl_checksum(body, bw.n);
	ow.p = out;
	ow.n = 0;
	ow.cap = size;
	ow.err = 0;
	w_char(&ow, '$');
	for (rc = 0; (size_t)rc < bw.n; rc++)
		w_char(&ow, body[rc]);
	w_char(&ow, '*');
	w_char(&ow, hex_upper[sum >> 4]);
	w_char(&ow, hex_upper[sum & 0x0F]);
	w_char(&ow, '\n');
	w_char(&ow, '\0');
	return (int)line_len;
}

/* ---------- reading ---------- */

struct ksl_field {
	const char *s;
	size_t len;
};

static int hex_value(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	return -1;
}

static int field_is(const struct ksl_field *f, const char *word)
{
	size_t i;

	for (i = 0; i < f->len; i++)
		if (word[i] == '\0' || word[i] != f->s[i])
			return 0;
	return word[f->len] == '\0';
}

/* Unsigned decimal; fails on empty, non-digits or values above 2^32-1. */
static int parse_u32(const struct ksl_field *f, uint32_t *out)
{
	uint32_t v = 0;
	size_t i;

	if (f->len == 0)
		return -1;
	for (i = 0; i < f->len; i++) {
		uint32_t d;

		if (f->s[i] < '0' || f->s[i] > '9')
			return -1;
		d = (uint32_t)(f->s[i] - '0');
		if (v > (U32_MAX_VALUE - d) / 10)
			return -1;
		v = v * 10 + d;
	}
	*out = v;
	return 0;
}

/* "NA", or an optionally negative decimal that fits in int32_t. */
static int parse_s32_na(const struct ksl_field *f, int32_t *out)
{
	struct ksl_field digits = *f;
	int negative = 0;
	uint32_t mag;

	if (field_is(f, "NA")) {
		*out = KSL_VALUE_NA;
		return 0;
	}
	if (digits.len > 0 && digits.s[0] == '-') {
		negative = 1;
		digits.s++;
		digits.len--;
	}
	if (parse_u32(&digits, &mag) || mag > S32_MAX_VALUE)
		return -1;
	*out = negative ? -(int32_t)mag : (int32_t)mag;
	return 0;
}

static int parse_reading(const struct ksl_field *f, struct ksl_reading *r)
{
	uint32_t light, motion;

	if (parse_u32(&f[1], &r->seq) ||
	    parse_s32_na(&f[2], &r->temp_centi_c) ||
	    parse_s32_na(&f[3], &r->hum_centi_pct) ||
	    parse_u32(&f[4], &light) ||
	    parse_u32(&f[5], &motion))
		return KSL_ERR_FORMAT;
	if (light > 100 || motion > 1)
		return KSL_ERR_RANGE;
	r->light_pct = (uint8_t)light;
	r->motion = (uint8_t)motion;
	if (!reading_ok(r))
		return KSL_ERR_RANGE;
	return KSL_OK;
}

/* Decode the comma-separated body into *out. */
static int parse_fields(const struct ksl_field *f, size_t nf,
			struct ksl_msg *out)
{
	uint32_t v;

	if (field_is(&f[0], "KSL")) {
		if (nf != 6)
			return KSL_ERR_FORMAT;
		out->type = KSL_MSG_READING;
		return parse_reading(f, &out->u.reading);
	}
	if (nf != 2)
		return KSL_ERR_FORMAT;

	if (field_is(&f[0], "ACK")) {
		out->type = KSL_MSG_ACK;
		if (field_is(&f[1], "LED"))
			out->u.acked = KSL_MSG_LED;
		else if (field_is(&f[1], "INT"))
			out->u.acked = KSL_MSG_INT;
		else
			return KSL_ERR_FORMAT;
		return KSL_OK;
	}

	if (parse_u32(&f[1], &v))
		return KSL_ERR_FORMAT;

	if (field_is(&f[0], "HELLO")) {
		out->type = KSL_MSG_HELLO;
		out->u.fw_version = v;
		return KSL_OK;
	}
	if (field_is(&f[0], "LED")) {
		if (v > 1)
			return KSL_ERR_RANGE;
		out->type = KSL_MSG_LED;
		out->u.led_on = (uint8_t)v;
		return KSL_OK;
	}
	if (field_is(&f[0], "INT")) {
		if (v < KSL_INT_MIN_MS || v > KSL_INT_MAX_MS)
			return KSL_ERR_RANGE;
		out->type = KSL_MSG_INT;
		out->u.interval_ms = v;
		return KSL_OK;
	}
	return KSL_ERR_FORMAT;
}

int ksl_parse(const char *line, size_t len, struct ksl_msg *out)
{
	struct ksl_field fields[KSL_MAX_FIELDS];
	size_t start, star, i, nf;
	int hi, lo;

	if (len > 0 && line[len - 1] == '\r')
		len--;

	/* Skip junk before the first '$'. */
	for (start = 0; start < len && line[start] != '$'; start++)
		;
	if (start == len)
		return KSL_ERR_NO_START;

	for (star = start + 1; star < len && line[star] != '*'; star++)
		;
	if (star == len || len - star != 3)   /* exactly "*XX" must remain */
		return KSL_ERR_FORMAT;

	hi = hex_value(line[star + 1]);
	lo = hex_value(line[star + 2]);
	if (hi < 0 || lo < 0)
		return KSL_ERR_FORMAT;
	if (ksl_checksum(line + start + 1, star - start - 1) != (hi << 4 | lo))
		return KSL_ERR_CHECKSUM;

	/* Split the body on ','. */
	nf = 0;
	fields[0].s = line + start + 1;
	for (i = start + 1; i <= star; i++) {
		if (i == star || line[i] == ',') {
			if (nf == KSL_MAX_FIELDS)
				return KSL_ERR_FORMAT;
			fields[nf].len = (size_t)(line + i - fields[nf].s);
			nf++;
			if (i < star) {
				if (nf == KSL_MAX_FIELDS)
					return KSL_ERR_FORMAT;
				fields[nf].s = line + i + 1;
			}
		}
	}
	return parse_fields(fields, nf, out);
}

/* ---------- byte-by-byte line assembly ---------- */

void ksl_line_init(struct ksl_line_buf *lb)
{
	lb->len = 0;
	lb->overflow = 0;
	lb->ready = 0;
	lb->buf[0] = '\0';
}

int ksl_line_feed(struct ksl_line_buf *lb, char c)
{
	if (lb->ready) {        /* previous line was handed out: start over */
		lb->len = 0;
		lb->ready = 0;
	}

	if (c == '\n') {
		if (lb->overflow) {
			lb->overflow = 0;
			lb->len = 0;
			return KSL_ERR_TOO_LONG;
		}
		if (lb->len == 0)
			return 0;
		lb->buf[lb->len] = '\0';
		lb->ready = 1;
		return 1;
	}

	if (lb->overflow)
		return 0;
	if (lb->len >= KSL_MAX_LINE) {
		lb->overflow = 1;
		return 0;
	}
	lb->buf[lb->len++] = c;
	return 0;
}
