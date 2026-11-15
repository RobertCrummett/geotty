/* test.h -- the whole test harness.
 *
 * Deliberately tiny: a counter, two macros and a group label.  Nothing here
 * needs a framework, and a framework would be another dependency. */
#ifndef RV_TEST_H
#define RV_TEST_H

#include <math.h>
#include <stdio.h>

extern int         rv_test_checks;
extern int         rv_test_fails;
extern const char *rv_test_group_name;

void rv_test_group(const char *name);

#define CHECK(cond) do {                                                     \
        rv_test_checks++;                                                    \
        if (!(cond)) {                                                       \
            rv_test_fails++;                                                 \
            printf("  FAIL %s:%d  %s\n", rv_test_group_name, __LINE__, #cond); \
        }                                                                    \
    } while (0)

#define CHECK_NEAR(a, b, tol) do {                                           \
        double va_ = (a), vb_ = (b);                                         \
        rv_test_checks++;                                                    \
        if (!(fabs(va_ - vb_) <= (tol))) {                                   \
            rv_test_fails++;                                                 \
            printf("  FAIL %s:%d  %s (%.10g) != %s (%.10g)\n",               \
                   rv_test_group_name, __LINE__, #a, va_, #b, vb_);          \
        }                                                                    \
    } while (0)

/* Suites. */
void rv_tests_core(void);
void rv_tests_vector(void);
void rv_tests_interaction(void);
void rv_tests_proj(void);
void rv_tests_inflate(void);
void rv_tests_deflate(void);
void rv_tests_lzw(void);
void rv_tests_jpeg(void);
void rv_tests_gdb(void);
void rv_tests_grd(void);
void rv_tests_tiff(void);
void rv_tests_ers(void);
void rv_tests_stress(void);

#endif /* RV_TEST_H */
