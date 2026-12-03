/* test_rapport.c — liste d'alertes partagée par les couches de sécurité. */
#include "mini_test.h"
#include "security/rapport.h"
#include "util/erreurs.h"

#include <string.h>

static void test_rapport_ajout_et_maximum(void)
{
    ListeAlertes l;
    alertes_init(&l);
    VERIFIER_EGAL_ENTIER(alertes_max(&l), 0);
    VERIFIER_EGAL_ENTIER(alertes_ajouter(&l, "pj", "double_extension", GRAV_HAUTE, "piece %d", 2), SM_OK);
    VERIFIER_EGAL_ENTIER(alertes_ajouter(&l, "extraction", "texte_cache", GRAV_BASSE, "%s", "1 bloc"), SM_OK);
    VERIFIER_EGAL_ENTIER(l.nb, 2);
    VERIFIER_EGAL_ENTIER(alertes_max(&l), GRAV_HAUTE);
    VERIFIER_EGAL_TEXTE(l.liste[0].couche, "pj");
    VERIFIER_EGAL_TEXTE(l.liste[0].regle, "double_extension");
    VERIFIER_EGAL_TEXTE(l.liste[0].detail, "piece 2");
    VERIFIER_EGAL_TEXTE(l.liste[1].detail, "1 bloc");
    alertes_liberer(&l);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
}

static void test_rapport_detail_tronque(void)
{
    ListeAlertes l;
    alertes_init(&l);
    char long_texte[400];
    memset(long_texte, 'x', sizeof long_texte - 1);
    long_texte[sizeof long_texte - 1] = '\0';
    alertes_ajouter(&l, "porte", "taille", GRAV_MOYENNE, "%s", long_texte);
    VERIFIER_EGAL_ENTIER(strlen(l.liste[0].detail), sizeof l.liste[0].detail - 1);
    for (int i = 0; i < 100; i++)
        alertes_ajouter(&l, "porte", "taille", GRAV_BASSE, "n=%d", i);
    VERIFIER_EGAL_ENTIER(l.nb, 101);
    VERIFIER_EGAL_TEXTE(l.liste[100].detail, "n=99");
    alertes_liberer(&l);
}

static void test_rapport_gravite_texte(void)
{
    VERIFIER_EGAL_TEXTE(gravite_texte(GRAV_BASSE), "basse");
    VERIFIER_EGAL_TEXTE(gravite_texte(GRAV_MOYENNE), "moyenne");
    VERIFIER_EGAL_TEXTE(gravite_texte(GRAV_HAUTE), "haute");
}

void suite_rapport(void)
{
    LANCER(test_rapport_ajout_et_maximum);
    LANCER(test_rapport_detail_tronque);
    LANCER(test_rapport_gravite_texte);
}
