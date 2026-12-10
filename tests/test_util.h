/*
 * test_util.h - a tiny test helper, so we need no test library.
 *
 * CHECK(cond)  records a failure (with file:line) if cond is false.
 * RUN(fn)      runs one test function and prints its name.
 * TEST_SUMMARY returns 0 if everything passed, 1 otherwise.
 */
#ifndef TEST_UTIL_H
#define TEST_UTIL_H

#include <stdio.h>

static int g_checks;
static int g_failures;

#define CHECK(cond)                                                       \
    do {                                                                  \
        g_checks++;                                                       \
        if (!(cond)) {                                                    \
            g_failures++;                                                 \
            fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__,     \
                    #cond);                                               \
        }                                                                 \
    } while (0)

#define RUN(fn)                                                           \
    do {                                                                  \
        printf("  %s\n", #fn);                                            \
        fn();                                                             \
    } while (0)

#define TEST_SUMMARY(name)                                                \
    (printf("%s: %d checks, %d failures\n", (name), g_checks, g_failures), \
     g_failures == 0 ? 0 : 1)

#endif /* TEST_UTIL_H */
