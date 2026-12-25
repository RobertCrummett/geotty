/* test.h -- the whole test harness.
 *
 * Deliberately tiny: a counter, two macros and a group label.  Nothing here
 * needs a framework, and a framework would be another dependency. */
#ifndef GTY_TEST_H
#define GTY_TEST_H

#include <math.h>
#include <stdio.h>

extern int         gty_test_checks;
extern int         gty_test_fails;
extern const char *gty_test_group_name;

void gty_test_group(const char *name);

#define CHECK(cond) do {                                                     \
        gty_test_checks++;                                                    \
        if (!(cond)) {                                                       \
            gty_test_fails++;                                                 \
            printf("  FAIL %s:%d  %s\n", gty_test_group_name, __LINE__, #cond); \
        }                                                                    \
    } while (0)

#define CHECK_NEAR(a, b, tol) do {                                           \
        double va_ = (a), vb_ = (b);                                         \
        gty_test_checks++;                                                    \
        if (!(fabs(va_ - vb_) <= (tol))) {                                   \
            gty_test_fails++;                                                 \
            printf("  FAIL %s:%d  %s (%.10g) != %s (%.10g)\n",               \
                   gty_test_group_name, __LINE__, #a, va_, #b, vb_);          \
        }                                                                    \
    } while (0)

/* Suites. */
void gty_tests_core(void);
void gty_tests_vector(void);
void gty_tests_looking(void);
void gty_tests_meta(void);
void gty_tests_interaction(void);
void gty_tests_proj(void);
void gty_tests_inflate(void);
void gty_tests_deflate(void);
void gty_tests_lzw(void);
void gty_tests_jpeg(void);
void gty_tests_zstd(void);
void gty_tests_lerc(void);
void gty_tests_gdb(void);
void gty_tests_gpkg(void);
void gty_tests_grd(void);
void gty_tests_flat(void);
void gty_tests_netcdf(void);
void gty_tests_hdf5(void);
void gty_tests_tiff(void);
void gty_tests_ers(void);
void gty_tests_las(void);
void gty_tests_gdf(void);
void gty_tests_geojson(void);
void gty_tests_stress(void);

#endif /* GTY_TEST_H */
