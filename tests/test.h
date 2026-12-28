/* Test harness: minimal assertions, no framework. */
#ifndef PREPPER_TEST_H
#define PREPPER_TEST_H
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

static int test_failures = 0;

#define CHECK(cond, ...) do { if (!(cond)) { \
    fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
    fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); test_failures++; \
} } while (0)

#define CHECK_NEAR(a, b, tol, ...) CHECK(fabs((a) - (b)) <= (tol), \
    __VA_ARGS__ " (%.6f vs %.6f, tol %.6f)", (double)(a), (double)(b), (double)(tol))

#define TEST_END() do { \
    if (test_failures) { fprintf(stderr, "%d failure(s)\n", test_failures); return 1; } \
    printf("ok\n"); return 0; } while (0)

#endif