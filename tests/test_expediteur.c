/* test_expediteur.c — vérification de l'expéditeur (§7.4) : Levenshtein, Authentication-Results,
 * domaines sosies, faux noms affichés. */
#include "mini_test.h"
#include "security/levenshtein.h"
#include "util/erreurs.h"

#include <string.h>

/* ---- Levenshtein ---- */

static void test_levenshtein_vecteurs(void)
{
    VERIFIER_EGAL_ENTIER(levenshtein("", ""), 0);
    VERIFIER_EGAL_ENTIER(levenshtein("abc", ""), 3);
    VERIFIER_EGAL_ENTIER(levenshtein("", "abc"), 3);
    VERIFIER_EGAL_ENTIER(levenshtein("kitten", "sitting"), 3);
    VERIFIER_EGAL_ENTIER(levenshtein("sitting", "kitten"), 3);
    VERIFIER_EGAL_ENTIER(levenshtein("flaw", "lawn"), 2);
    VERIFIER_EGAL_ENTIER(levenshtein("supcom.tn", "supcom.tn"), 0);
    VERIFIER_EGAL_ENTIER(levenshtein("supcom.tn", "supc0m.tn"), 1);
    VERIFIER_EGAL_ENTIER(levenshtein("supcom.tn", "sup-com.tn"), 1);
    VERIFIER_EGAL_ENTIER(levenshtein("supcom.tn", "supcorn.tn"), 2);
    VERIFIER_EGAL_ENTIER(levenshtein("supcom.tn", "supcom-tn.com"), 5);
    VERIFIER_EGAL_ENTIER(levenshtein("supcom-tn.com", "supcom.tn"), 5);
    /* Octets, pas caractères : « é » vaut deux octets. */
    VERIFIER_EGAL_ENTIER(levenshtein("\xC3\xA9", "e"), 2);
    VERIFIER_EGAL_ENTIER(levenshtein(NULL, "ab"), 2);
    VERIFIER_EGAL_ENTIER(levenshtein("ab", NULL), 2);
    VERIFIER_EGAL_ENTIER(levenshtein(NULL, NULL), 0);
}

static void test_levenshtein_plafond(void)
{
    char a[301], b[301];
    memset(a, 'a', 300);
    a[300] = '\0';
    memcpy(b, a, sizeof b);
    VERIFIER_EGAL_ENTIER(levenshtein(a, ""), LEVENSHTEIN_MAX);
    VERIFIER_EGAL_ENTIER(levenshtein("", a), LEVENSHTEIN_MAX);
    /* Au-delà du plafond, les différences ne comptent pas. */
    b[280] = 'b';
    VERIFIER_EGAL_ENTIER(levenshtein(a, b), 0);
    b[10] = 'b';
    VERIFIER_EGAL_ENTIER(levenshtein(a, b), 1);
}

void suite_expediteur(void)
{
    LANCER(test_levenshtein_vecteurs);
    LANCER(test_levenshtein_plafond);
}
