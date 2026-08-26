/* test.h -- the whole test harness.
 *
 * Deliberately tiny: a counter, two macros and a group label.  Nothing here
 * needs a framework, and a framework would be another dependency. */
#ifndef SC_TEST_H
#define SC_TEST_H

#include <math.h>
#include <stdio.h>

extern int         sc_test_checks;
extern int         sc_test_fails;
extern const char *sc_test_group_name;

void sc_test_group(const char *name);

#define CHECK(cond) do {                                                     \
        sc_test_checks++;                                                    \
        if (!(cond)) {                                                       \
            sc_test_fails++;                                                 \
            printf("  FAIL %s:%d  %s\n", sc_test_group_name, __LINE__, #cond); \
        }                                                                    \
    } while (0)

#define CHECK_NEAR(a, b, tol) do {                                           \
        double va_ = (a), vb_ = (b);                                         \
        sc_test_checks++;                                                    \
        if (!(fabs(va_ - vb_) <= (tol))) {                                   \
            sc_test_fails++;                                                 \
            printf("  FAIL %s:%d  %s (%.10g) != %s (%.10g)\n",               \
                   sc_test_group_name, __LINE__, #a, va_, #b, vb_);          \
        }                                                                    \
    } while (0)

/* Suites. */
void sc_tests_core(void);
void sc_tests_vector(void);
void sc_tests_interaction(void);
void sc_tests_proj(void);
void sc_tests_inflate(void);
void sc_tests_deflate(void);
void sc_tests_lzw(void);
void sc_tests_gdb(void);
void sc_tests_grd(void);
void sc_tests_tiff(void);
void sc_tests_ers(void);
void sc_tests_stress(void);

#endif /* SC_TEST_H */
