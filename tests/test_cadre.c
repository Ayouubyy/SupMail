/* test_cadre.c — vérifie que le cadre de tests lui-même fonctionne. */
#include "mini_test.h"

static void test_cadre_arithmetique(void)
{
    VERIFIER(1 + 1 == 2);
    VERIFIER_EGAL_ENTIER(6 * 7, 42);
    VERIFIER_EGAL_TEXTE("é", "\xC3\xA9");
    VERIFIER_EGAL_TEXTE(NULL, NULL);
}

void suite_cadre(void)
{
    LANCER(test_cadre_arithmetique);
}
