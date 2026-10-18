#pragma once
// Minimal dependency-free unit-test helpers for host (PC) tests of firmware logic.
#include <stdio.h>
#include <math.h>

static int g_failures = 0;
static int g_checks   = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        g_checks++;                                                                                                    \
        if (!(cond)) {                                                                                                 \
            g_failures++;                                                                                              \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                   \
        }                                                                                                              \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                                                                          \
    do {                                                                                                               \
        g_checks++;                                                                                                    \
        double _a = (a), _b = (b);                                                                                     \
        if (!(fabs(_a - _b) <= (eps))) {                                                                               \
            g_failures++;                                                                                              \
            printf("  FAIL %s:%d: %s ~= %s (%.9g vs %.9g)\n", __FILE__, __LINE__, #a, #b, _a, _b);                     \
        }                                                                                                              \
    } while (0)

// long (not long long): the old MinGW printf format checking rejects %lld, and
// every value compared in these tests fits in 32 bits.
#define CHECK_EQ(a, b)                                                                                                 \
    do {                                                                                                               \
        g_checks++;                                                                                                    \
        long _a = (long)(a), _b = (long)(b);                                                                           \
        if (_a != _b) {                                                                                                \
            g_failures++;                                                                                              \
            printf("  FAIL %s:%d: %s == %s (%ld vs %ld)\n", __FILE__, __LINE__, #a, #b, _a, _b);                       \
        }                                                                                                              \
    } while (0)

#define TEST(name) static void name()
#define RUN(name)                                                                                                      \
    do {                                                                                                               \
        int _before = g_failures;                                                                                      \
        name();                                                                                                        \
        printf("[%s] %s\n", g_failures == _before ? " OK " : "FAIL", #name);                                           \
    } while (0)

#define TEST_SUMMARY() (printf("%d checks, %d failures\n", g_checks, g_failures), g_failures ? 1 : 0)
