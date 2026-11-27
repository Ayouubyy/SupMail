/* test_parametres.c — paramètres de Content-Type / Content-Disposition (RFC 2045, 2231). */
#include "mini_test.h"
#include "mime/parametres.h"
#include "util/arene.h"
#include "util/chaine.h"
#include "util/erreurs.h"

static void test_parametres_simples(void)
{
    Arene *a = arene_creer(0);
    ValeurStructuree v;
    unsigned av = 0;

    VERIFIER_EGAL_ENTIER(parametres_analyser(a, "multipart/mixed; boundary=\"abc def\"", &v, &av), SM_OK);
    VERIFIER_EGAL_TEXTE(v.valeur_principale, "multipart/mixed");
    VERIFIER_EGAL_TEXTE(parametres_trouver(&v, "boundary"), "abc def");

    VERIFIER_EGAL_ENTIER(parametres_analyser(a, "Text/HTML ; Charset = \"utf-8\"", &v, &av), SM_OK);
    VERIFIER_EGAL_TEXTE(v.valeur_principale, "text/html");
    VERIFIER_EGAL_TEXTE(parametres_trouver(&v, "charset"), "utf-8");

    VERIFIER_EGAL_ENTIER(parametres_analyser(a, "text/plain; charset=UTF-8; format=flowed", &v, &av), SM_OK);
    VERIFIER_EGAL_TEXTE(parametres_trouver(&v, "charset"), "UTF-8");
    VERIFIER_EGAL_TEXTE(parametres_trouver(&v, "format"), "flowed");
    VERIFIER_EGAL_TEXTE(parametres_trouver(&v, "absent"), NULL);
    VERIFIER_EGAL_ENTIER(v.nb, 2);

    VERIFIER_EGAL_ENTIER(parametres_analyser(a, "", &v, &av), SM_OK);
    VERIFIER_EGAL_TEXTE(v.valeur_principale, "");
    VERIFIER_EGAL_ENTIER(v.nb, 0);
    VERIFIER_EGAL_ENTIER(av, 0);
    arene_liberer(a);
}

static void test_parametres_rfc2231(void)
{
    Arene *a = arene_creer(0);
    ValeurStructuree v;
    unsigned av = 0;

    parametres_analyser(a, "attachment; filename*=UTF-8''%C3%A9t%C3%A9.pdf", &v, &av);
    VERIFIER_EGAL_TEXTE(v.valeur_principale, "attachment");
    VERIFIER_EGAL_TEXTE(parametres_trouver(&v, "filename"), "\xC3\xA9t\xC3\xA9.pdf");

    parametres_analyser(a, "attachment; filename*0=\"rapport_\"; filename*1=\"final.pdf\"", &v, &av);
    VERIFIER_EGAL_TEXTE(parametres_trouver(&v, "filename"), "rapport_final.pdf");
    VERIFIER_EGAL_ENTIER(v.nb, 1);

    parametres_analyser(a, "attachment; filename*0*=UTF-8''%C3%A9; filename*1*=t%C3%A9.pdf", &v, &av);
    VERIFIER_EGAL_TEXTE(parametres_trouver(&v, "filename"), "\xC3\xA9t\xC3\xA9.pdf");

    /* Segments dans le désordre : réordonnés par numéro. */
    parametres_analyser(a, "attachment; filename*1=\"b.pdf\"; filename*0=\"a\"", &v, &av);
    VERIFIER_EGAL_TEXTE(parametres_trouver(&v, "filename"), "ab.pdf");

    parametres_analyser(a, "attachment; filename*=iso-8859-1'fr'%E9t%E9.txt", &v, &av);
    VERIFIER_EGAL_TEXTE(parametres_trouver(&v, "filename"), "\xC3\xA9t\xC3\xA9.txt");
    arene_liberer(a);
}

static void test_parametres_cas_particuliers(void)
{
    Arene *a = arene_creer(0);
    ValeurStructuree v;
    unsigned av = 0;

    parametres_analyser(a, "attachment; filename=\"=?UTF-8?B?w6l0w6kucGRm?=\"", &v, &av);
    VERIFIER_EGAL_TEXTE(parametres_trouver(&v, "filename"), "\xC3\xA9t\xC3\xA9.pdf");

    parametres_analyser(a, "attachment; filename=\"a \\\"b\\\".txt\"", &v, &av);
    VERIFIER_EGAL_TEXTE(parametres_trouver(&v, "filename"), "a \"b\".txt");

    parametres_analyser(a, "inline; name=\"abc", &v, &av);
    VERIFIER_EGAL_TEXTE(v.valeur_principale, "inline");
    VERIFIER_EGAL_TEXTE(parametres_trouver(&v, "name"), "abc");

    parametres_analyser(a, "text/plain; charset=a; charset=b", &v, &av);
    VERIFIER_EGAL_TEXTE(parametres_trouver(&v, "charset"), "a");

    parametres_analyser(a, "text/plain; ; sans_egal; x=1", &v, &av);
    VERIFIER_EGAL_TEXTE(parametres_trouver(&v, "x"), "1");

    parametres_analyser(a, "application/pdf; NAME=Rapport.pdf", &v, &av);
    VERIFIER_EGAL_TEXTE(parametres_trouver(&v, "name"), "Rapport.pdf");
    arene_liberer(a);
}

/* Revue finale n°3 : un en-tête rempli de paramètres ne doit ni exploser la mémoire ni le temps. */
static void test_parametres_plafond(void)
{
    Chaine c;
    chaine_init(&c);
    chaine_ajouter_texte(&c, "text/plain; charset=utf-8");
    for (int i = 0; i < 10000; i++)
        chaine_printf(&c, "; p%d*0=x", i);
    Arene *a = arene_creer(0);
    ValeurStructuree v;
    unsigned av = 0;
    VERIFIER_EGAL_ENTIER(parametres_analyser(a, c.donnees, &v, &av), SM_OK);
    VERIFIER(v.nb <= PARAMETRES_MAX);
    VERIFIER_EGAL_TEXTE(parametres_trouver(&v, "charset"), "utf-8");
    arene_liberer(a);
    chaine_liberer(&c);
}

void suite_parametres(void)
{
    LANCER(test_parametres_plafond);
    LANCER(test_parametres_simples);
    LANCER(test_parametres_rfc2231);
    LANCER(test_parametres_cas_particuliers);
}
