/* test_arene.c — arène, tampon d'octets (Chaine) et codes d'erreur. */
#include "mini_test.h"
#include "util/arene.h"
#include "util/chaine.h"
#include "util/erreurs.h"

#include <stddef.h>
#include <stdint.h>

static void test_arene_alloc_alignement_et_zero(void)
{
    Arene *a = arene_creer(64);
    VERIFIER(a != NULL);
    for (int i = 0; i < 100; i++) {
        unsigned char *p = arene_alloc(a, 13);
        VERIFIER(p != NULL && ((uintptr_t)p % _Alignof(max_align_t)) == 0 && p[0] == 0 && p[12] == 0);
    }
    VERIFIER(arene_alloc(a, 100000) != NULL);   /* plus grand qu'un bloc : bloc dédié */
    arene_liberer(a);
}

static void test_arene_debordement_refuse(void)
{
    Arene *a = arene_creer(0);
    VERIFIER(arene_alloc_tableau(a, SIZE_MAX / 2, 4) == NULL);
    VERIFIER(arene_alloc(a, SIZE_MAX - 8) == NULL);
    VERIFIER_EGAL_TEXTE(arene_strndup(a, "abcdef", 3), "abc");
    VERIFIER_EGAL_TEXTE(arene_strdup(a, "Salle B12"), "Salle B12");
    arene_liberer(a);
    arene_liberer(NULL);
}

static void test_chaine_ajouts(void)
{
    Chaine c;
    chaine_init(&c);
    chaine_ajouter_texte(&c, "Salle ");
    chaine_printf(&c, "B%d", 12);
    chaine_ajouter_octet(&c, '!');
    VERIFIER_EGAL_TEXTE(c.donnees, "Salle B12!");
    VERIFIER_EGAL_ENTIER(c.taille, 10);
    for (int i = 0; i < 10000; i++)
        chaine_ajouter_texte(&c, "x");
    VERIFIER_EGAL_ENTIER(c.taille, 10010);
    VERIFIER(c.donnees[c.taille] == '\0');
    VERIFIER_EGAL_ENTIER(c.echec, 0);
    chaine_liberer(&c);
}

static void test_chaine_vers_arene_et_vider(void)
{
    Arene *a = arene_creer(0);
    Chaine c;
    chaine_init(&c);
    chaine_ajouter(&c, "ab\0cd", 5);
    char *copie = chaine_vers_arene(&c, a);
    VERIFIER_EGAL_OCTETS(copie, 6, "ab\0cd\0", 6);
    chaine_vider(&c);
    VERIFIER_EGAL_ENTIER(c.taille, 0);
    VERIFIER_EGAL_TEXTE(c.donnees, "");
    chaine_liberer(&c);
    arene_liberer(a);
}

static void test_codes_texte(void)
{
    VERIFIER_EGAL_TEXTE(sm_code_texte(SM_OK), "SM_OK");
    VERIFIER_EGAL_TEXTE(sm_code_texte(SM_ERR_PROFONDEUR), "SM_ERR_PROFONDEUR");
    VERIFIER_EGAL_TEXTE(sm_code_texte(SM_ERR_ARGUMENT), "SM_ERR_ARGUMENT");
    VERIFIER_EGAL_TEXTE(sm_code_texte(999), "SM_INCONNU");
    VERIFIER_EGAL_TEXTE(sm_code_texte(-1), "SM_INCONNU");
}

void suite_arene(void)
{
    LANCER(test_arene_alloc_alignement_et_zero);
    LANCER(test_arene_debordement_refuse);
    LANCER(test_chaine_ajouts);
    LANCER(test_chaine_vers_arene_et_vider);
    LANCER(test_codes_texte);
}
