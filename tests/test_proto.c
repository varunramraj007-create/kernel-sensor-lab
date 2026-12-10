/*
 * test_proto.c - unit tests for the shared KSL line protocol.
 *
 * The same protocol/ksl_proto.c file runs in three places (ESP32 firmware,
 * Linux kernel driver, host tools), so it is tested here on the PC where a
 * mistake is cheap to find.
 */
#include <string.h>

#include "ksl_proto.h"
#include "test_util.h"

/* Format a message and return a pointer to a static copy of the text. */
static const char *fmt(const struct ksl_msg *m)
{
    static char out[KSL_MAX_LINE + 2];
    int n = ksl_format(out, sizeof(out), m);

    CHECK(n > 0);
    return out;
}

/* Feed a whole string into a line buffer; return the last feed() result. */
static int feed_str(struct ksl_line_buf *lb, const char *s, size_t len)
{
    int rc = 0;
    size_t i;

    for (i = 0; i < len; i++)
        rc = ksl_line_feed(lb, s[i]);
    return rc;
}

static struct ksl_msg reading(uint32_t seq, int32_t t, int32_t h,
                              uint8_t light, uint8_t motion)
{
    struct ksl_msg m;

    memset(&m, 0, sizeof(m));
    m.type = KSL_MSG_READING;
    m.u.reading.seq = seq;
    m.u.reading.temp_centi_c = t;
    m.u.reading.hum_centi_pct = h;
    m.u.reading.light_pct = light;
    m.u.reading.motion = motion;
    return m;
}

static int parse_str(const char *s)
{
    struct ksl_msg m;

    return ksl_parse(s, strlen(s), &m);
}

/* Build "$<body>*XX" with a correct checksum, so only the body is wrong. */
static const char *with_sum(const char *body)
{
    static char out[128];
    static const char hex[] = "0123456789ABCDEF";
    size_t n = strlen(body);
    uint8_t c = ksl_checksum(body, n);

    out[0] = '$';
    memcpy(out + 1, body, n);
    out[n + 1] = '*';
    out[n + 2] = hex[c >> 4];
    out[n + 3] = hex[c & 0xF];
    out[n + 4] = '\0';
    return out;
}

static void test_checksum_reference(void)
{
    CHECK(ksl_checksum("KSL,12,2460,5830,72,1", 21) == 0x41);
}

static void test_format_reading(void)
{
    struct ksl_msg m = reading(12, 2460, 5830, 72, 1);
    char buf[64];

    CHECK(strcmp(fmt(&m), "$KSL,12,2460,5830,72,1*41\n") == 0);
    CHECK(ksl_format(buf, sizeof(buf), &m) == 26);
}

static void test_format_na_and_negative(void)
{
    struct ksl_msg m = reading(3, KSL_VALUE_NA, KSL_VALUE_NA, 0, 0);
    const char *s = fmt(&m);

    CHECK(strncmp(s, "$KSL,3,NA,NA,0,0*", 17) == 0);

    m = reading(4, -50, 100, 5, 1);
    s = fmt(&m);
    CHECK(strncmp(s, "$KSL,4,-50,100,5,1*", 19) == 0);
}

static void check_roundtrip(const struct ksl_msg *in)
{
    struct ksl_msg out;
    const char *s = fmt(in);
    size_t len = strlen(s);

    memset(&out, 0xAA, sizeof(out));
    CHECK(len > 1 && s[len - 1] == '\n');
    CHECK(ksl_parse(s, len - 1, &out) == KSL_OK);
    CHECK(out.type == in->type);
    switch (in->type) {
    case KSL_MSG_READING:
        CHECK(out.u.reading.seq == in->u.reading.seq);
        CHECK(out.u.reading.temp_centi_c == in->u.reading.temp_centi_c);
        CHECK(out.u.reading.hum_centi_pct == in->u.reading.hum_centi_pct);
        CHECK(out.u.reading.light_pct == in->u.reading.light_pct);
        CHECK(out.u.reading.motion == in->u.reading.motion);
        break;
    case KSL_MSG_HELLO:
        CHECK(out.u.fw_version == in->u.fw_version);
        break;
    case KSL_MSG_LED:
        CHECK(out.u.led_on == in->u.led_on);
        break;
    case KSL_MSG_INT:
        CHECK(out.u.interval_ms == in->u.interval_ms);
        break;
    case KSL_MSG_ACK:
        CHECK(out.u.acked == in->u.acked);
        break;
    }
}

static void test_roundtrip_all_types(void)
{
    struct ksl_msg m;

    m = reading(4294967295u, -4000, 10000, 100, 1);
    check_roundtrip(&m);
    m = reading(0, 8000, 0, 0, 0);
    check_roundtrip(&m);

    memset(&m, 0, sizeof(m));
    m.type = KSL_MSG_HELLO;
    m.u.fw_version = 1;
    check_roundtrip(&m);

    m.type = KSL_MSG_LED;
    m.u.led_on = 1;
    check_roundtrip(&m);
    m.u.led_on = 0;
    check_roundtrip(&m);

    m.type = KSL_MSG_INT;
    m.u.interval_ms = 2000;
    check_roundtrip(&m);

    m.type = KSL_MSG_ACK;
    m.u.acked = KSL_MSG_LED;
    check_roundtrip(&m);
    m.u.acked = KSL_MSG_INT;
    check_roundtrip(&m);
}

static void test_parse_bad_checksum(void)
{
    CHECK(parse_str("$KSL,12,2460,5830,72,1*42") == KSL_ERR_CHECKSUM);
}

static void test_parse_format_errors(void)
{
    CHECK(parse_str("$KSL,12,2460,5830,72,1") == KSL_ERR_FORMAT); /* no '*' */
    CHECK(parse_str("ets Jun  8 2016 00:22:57") == KSL_ERR_NO_START);
    CHECK(parse_str("\r") == KSL_ERR_NO_START);
    CHECK(parse_str("$LED,1*5") == KSL_ERR_FORMAT);             /* 1 hex digit */
    CHECK(parse_str("$LED,1*ZZ") == KSL_ERR_FORMAT);            /* not hex */
    CHECK(parse_str("$LED,1*50x") == KSL_ERR_FORMAT);           /* trailing */
    CHECK(parse_str(with_sum("FOO,1")) == KSL_ERR_FORMAT);      /* unknown tag */
    CHECK(parse_str(with_sum("KSL,12,2460,5830,72")) == KSL_ERR_FORMAT);
    CHECK(parse_str(with_sum("KSL,12,2460,5830,72,1,9")) == KSL_ERR_FORMAT);
    CHECK(parse_str(with_sum("KSL,1x,2460,5830,72,1")) == KSL_ERR_FORMAT);
    CHECK(parse_str(with_sum("KSL,,2460,5830,72,1")) == KSL_ERR_FORMAT);
    CHECK(parse_str(with_sum("LED,on")) == KSL_ERR_FORMAT);
    CHECK(parse_str(with_sum("ACK,KSL")) == KSL_ERR_FORMAT);
    CHECK(parse_str(with_sum("KSL,99999999999,1,1,1,1")) == KSL_ERR_FORMAT);
    CHECK(parse_str(with_sum("KSL,1,NA,-NA,1,1")) == KSL_ERR_FORMAT);
    CHECK(parse_str(with_sum("KSL,-1,1,1,1,1")) == KSL_ERR_FORMAT); /* seq unsigned */
    CHECK(parse_str(with_sum("KSL,1,-,1,1,1")) == KSL_ERR_FORMAT);
}

static void test_parse_range(void)
{
    CHECK(parse_str(with_sum("KSL,1,2000,5000,101,0")) == KSL_ERR_RANGE);
    CHECK(parse_str(with_sum("KSL,1,2000,5000,50,2")) == KSL_ERR_RANGE);
    CHECK(parse_str(with_sum("KSL,1,8001,5000,50,0")) == KSL_ERR_RANGE);
    CHECK(parse_str(with_sum("KSL,1,-4001,5000,50,0")) == KSL_ERR_RANGE);
    CHECK(parse_str(with_sum("KSL,1,2000,10001,50,0")) == KSL_ERR_RANGE);
    CHECK(parse_str(with_sum("KSL,1,2000,-1,50,0")) == KSL_ERR_RANGE);
    CHECK(parse_str(with_sum("INT,499")) == KSL_ERR_RANGE);
    CHECK(parse_str(with_sum("INT,60001")) == KSL_ERR_RANGE);
    CHECK(parse_str(with_sum("LED,2")) == KSL_ERR_RANGE);
    CHECK(parse_str(with_sum("INT,500")) == KSL_OK);
    CHECK(parse_str(with_sum("INT,60000")) == KSL_OK);
}

static void test_parse_na(void)
{
    struct ksl_msg m;
    const char *s = with_sum("KSL,7,NA,NA,10,0");

    CHECK(ksl_parse(s, strlen(s), &m) == KSL_OK);
    CHECK(m.type == KSL_MSG_READING);
    CHECK(m.u.reading.temp_centi_c == KSL_VALUE_NA);
    CHECK(m.u.reading.hum_centi_pct == KSL_VALUE_NA);
    CHECK(m.u.reading.seq == 7);
}

static void test_parse_crlf_and_junk_prefix(void)
{
    struct ksl_msg m;
    const char *s = "\xff\x01garbage$KSL,12,2460,5830,72,1*41\r";

    CHECK(ksl_parse(s, strlen(s), &m) == KSL_OK);
    CHECK(m.u.reading.seq == 12);
    CHECK(m.u.reading.temp_centi_c == 2460);

    /* Checksum hex digits may be lowercase ("INT,500" sums to 0x4A). */
    CHECK(parse_str("$INT,500*4a") == KSL_OK);
    CHECK(parse_str("$INT,500*4A") == KSL_OK);
}

static void test_line_feed_basic(void)
{
    struct ksl_line_buf lb;
    struct ksl_msg m;
    char line[KSL_MAX_LINE + 2];
    int n, i;

    memset(&m, 0, sizeof(m));
    m.type = KSL_MSG_LED;
    m.u.led_on = 1;
    n = ksl_format(line, sizeof(line), &m);
    CHECK(n > 0);

    ksl_line_init(&lb);
    for (i = 0; i < n - 1; i++)
        CHECK(ksl_line_feed(&lb, line[i]) == 0);
    CHECK(ksl_line_feed(&lb, '\n') == 1);
    CHECK(lb.len == (size_t)(n - 1));
    CHECK(memcmp(lb.buf, line, (size_t)(n - 1)) == 0);
    CHECK(lb.buf[lb.len] == '\0');

    /* An empty line is not reported as a line. */
    CHECK(ksl_line_feed(&lb, '\n') == 0);

    /* The buffer starts fresh after a complete line. */
    CHECK(feed_str(&lb, "ab\n", 3) == 1);
    CHECK(lb.len == 2 && strcmp(lb.buf, "ab") == 0);
}

static void test_line_overflow_then_valid(void)
{
    struct ksl_line_buf lb;
    struct ksl_msg m;
    char junk[300];
    const char *good = "$KSL,12,2460,5830,72,1*41\n";

    memset(junk, 'J', sizeof(junk));
    ksl_line_init(&lb);
    CHECK(feed_str(&lb, junk, sizeof(junk)) == 0);
    CHECK(ksl_line_feed(&lb, '\n') == KSL_ERR_TOO_LONG);

    CHECK(feed_str(&lb, good, strlen(good)) == 1);
    CHECK(ksl_parse(lb.buf, lb.len, &m) == KSL_OK);
    CHECK(m.u.reading.seq == 12);

    /* A line of exactly KSL_MAX_LINE chars still fits. */
    memset(junk, 'x', KSL_MAX_LINE);
    CHECK(feed_str(&lb, junk, KSL_MAX_LINE) == 0);
    CHECK(ksl_line_feed(&lb, '\n') == 1);
    CHECK(lb.len == KSL_MAX_LINE);
}

static void test_format_nospace(void)
{
    struct ksl_msg m = reading(12, 2460, 5830, 72, 1);
    char buf[16];
    char exact[27];

    memset(buf, '#', sizeof(buf));
    CHECK(ksl_format(buf, 10, &m) == KSL_ERR_NOSPACE);
    CHECK(buf[10] == '#' && buf[15] == '#');

    /* Exactly enough room: 26 chars + NUL. */
    CHECK(ksl_format(exact, sizeof(exact), &m) == 26);
    CHECK(ksl_format(exact, sizeof(exact) - 1, &m) == KSL_ERR_NOSPACE);
}

static void test_format_rejects_bad_values(void)
{
    struct ksl_msg m = reading(1, 2000, 5000, 101, 0);
    char buf[64];

    CHECK(ksl_format(buf, sizeof(buf), &m) == KSL_ERR_RANGE);
    m = reading(1, 9000, 5000, 50, 0);
    CHECK(ksl_format(buf, sizeof(buf), &m) == KSL_ERR_RANGE);

    memset(&m, 0, sizeof(m));
    m.type = KSL_MSG_INT;
    m.u.interval_ms = 10;
    CHECK(ksl_format(buf, sizeof(buf), &m) == KSL_ERR_RANGE);

    m.type = KSL_MSG_ACK;
    m.u.acked = KSL_MSG_READING;
    CHECK(ksl_format(buf, sizeof(buf), &m) == KSL_ERR_RANGE);
}

int main(void)
{
    printf("test_proto\n");
    RUN(test_checksum_reference);
    RUN(test_format_reading);
    RUN(test_format_na_and_negative);
    RUN(test_roundtrip_all_types);
    RUN(test_parse_bad_checksum);
    RUN(test_parse_format_errors);
    RUN(test_parse_range);
    RUN(test_parse_na);
    RUN(test_parse_crlf_and_junk_prefix);
    RUN(test_line_feed_basic);
    RUN(test_line_overflow_then_valid);
    RUN(test_format_nospace);
    RUN(test_format_rejects_bad_values);
    return TEST_SUMMARY("test_proto");
}
