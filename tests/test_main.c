/*
 * test_main.c — point d'entrée du binaire de tests.
 * Usage : build/tests [prefixe]  (ne lance que les tests dont le nom commence par prefixe)
 */
#include "mini_test.h"

void suite_cadre(void);

int main(int argc, char **argv)
{
    if (argc > 1)
        mt_definir_filtre(argv[1]);

    suite_cadre();

    return mt_resume();
}
