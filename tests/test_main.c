#include "test.h"

int         sc_test_checks;
int         sc_test_fails;
const char *sc_test_group_name = "";

void sc_test_group(const char *name)
{
    sc_test_group_name = name;
    printf("%s\n", name);
}

int main(void)
{
    sc_tests_core();
    sc_tests_interaction();
    sc_tests_proj();
    sc_tests_inflate();
    sc_tests_deflate();
    sc_tests_lzw();
    sc_tests_gdb();
    sc_tests_tiff();
    sc_tests_ers();
    sc_tests_stress();

    printf("\n%d checks, %d failures\n", sc_test_checks, sc_test_fails);
    return sc_test_fails ? 1 : 0;
}
