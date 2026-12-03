/* test_regles.c — catégories et classificateur à règles (agent a, F5, F6, F8). */
#include "mini_test.h"
#include "agents/categories.h"
#include "util/erreurs.h"

#include <string.h>

static void test_regles_categories_noms(void)
{
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_COURS), "COURS");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_DEVOIR), "DEVOIR");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_EXAMEN), "EXAMEN");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_ADMINISTRATION), "ADMINISTRATION");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_CLUB), "CLUB");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_EVENEMENT), "EVENEMENT");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_OPPORTUNITE), "OPPORTUNITE");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_PERSONNEL), "PERSONNEL");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_PUBLICITE), "PUBLICITE");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_SUSPECT), "SUSPECT");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_INCONNU), "INCONNU");
    VERIFIER_EGAL_TEXTE(categorie_nom((Categorie)42), "INCONNU");

    VERIFIER_EGAL_TEXTE(categorie_libelle(CAT_COURS), "COURS");
    VERIFIER_EGAL_TEXTE(categorie_libelle(CAT_EVENEMENT), "\xC3\x89V\xC3\x89NEMENT");
    VERIFIER_EGAL_TEXTE(categorie_libelle(CAT_OPPORTUNITE), "OPPORTUNIT\xC3\x89");
    VERIFIER_EGAL_TEXTE(categorie_libelle(CAT_PUBLICITE), "PUBLICIT\xC3\x89");
    VERIFIER_EGAL_TEXTE(categorie_libelle(CAT_SUSPECT), "SUSPECT");
    VERIFIER_EGAL_TEXTE(categorie_libelle((Categorie)42), "INCONNU");

    VERIFIER(categorie_valide(CAT_COURS));
    VERIFIER(categorie_valide(CAT_INCONNU));
    VERIFIER(!categorie_valide(CAT_NB));
    VERIFIER(!categorie_valide(-1));
}

static void test_regles_categories_depuis_nom(void)
{
    Categorie c = CAT_INCONNU;
    VERIFIER_EGAL_ENTIER(categorie_depuis_nom("EXAMEN", &c), SM_OK);
    VERIFIER_EGAL_ENTIER(c, CAT_EXAMEN);
    VERIFIER_EGAL_ENTIER(categorie_depuis_nom("evenement", &c), SM_OK);
    VERIFIER_EGAL_ENTIER(c, CAT_EVENEMENT);
    VERIFIER_EGAL_ENTIER(categorie_depuis_nom("OPPORTUNIT\xC3\x89", &c), SM_OK);
    VERIFIER_EGAL_ENTIER(c, CAT_OPPORTUNITE);
    VERIFIER_EGAL_ENTIER(categorie_depuis_nom("Suspect", &c), SM_OK);
    VERIFIER_EGAL_ENTIER(c, CAT_SUSPECT);

    c = CAT_CLUB;
    VERIFIER_EGAL_ENTIER(categorie_depuis_nom("COURS ", &c), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(categorie_depuis_nom("", &c), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(categorie_depuis_nom("SPAM", &c), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(categorie_depuis_nom(NULL, &c), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(c, CAT_CLUB);
    VERIFIER_EGAL_ENTIER(categorie_depuis_nom("COURS", NULL), SM_ERR_ARGUMENT);
}

void suite_regles(void)
{
    LANCER(test_regles_categories_noms);
    LANCER(test_regles_categories_depuis_nom);
}
