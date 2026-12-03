/* test_entetes.c — bloc d'en-têtes et mots encodés RFC 2047. */
#include "mini_test.h"
#include "mime/avertissements.h"
#include "mime/entetes.h"
#include "mime/mots_encodes.h"
#include "util/arene.h"
#include "util/chaine.h"
#include "util/erreurs.h"

#include <string.h>
#include <time.h>

static int analyser(Arene *a, const char *s, int exiger, BlocEntetes *b, size_t *debut)
{
    return entetes_analyser(a, s, strlen(s), exiger, b, debut);
}

static void test_entetes_simple(void)
{
    Arene *a = arene_creer(0);
    BlocEntetes b;
    size_t debut = 0;
    const char *s = "Subject: Bonjour\r\nFrom: a@b.tn\r\n\r\nCorps";
    VERIFIER_EGAL_ENTIER(analyser(a, s, 1, &b, &debut), SM_OK);
    VERIFIER_EGAL_ENTIER(b.nb, 2);
    VERIFIER_EGAL_TEXTE(entetes_trouver(&b, "subject"), "Bonjour");
    VERIFIER_EGAL_TEXTE(entetes_trouver(&b, "FROM"), "a@b.tn");
    VERIFIER_EGAL_TEXTE(entetes_trouver(&b, "To"), NULL);
    VERIFIER_EGAL_TEXTE(s + debut, "Corps");
    if (b.nb == 2)
        VERIFIER_EGAL_TEXTE(b.liste[0].nom, "Subject");
    arene_liberer(a);
}

static void test_entetes_depliage(void)
{
    Arene *a = arene_creer(0);
    BlocEntetes b;
    size_t debut = 0;
    VERIFIER_EGAL_ENTIER(analyser(a, "Subject: une\r\n  ligne\r\n\tpliee\r\n\r\n", 1, &b, &debut), SM_OK);
    VERIFIER_EGAL_TEXTE(entetes_trouver(&b, "Subject"), "une  ligne\tpliee");
    arene_liberer(a);
}

static void test_entetes_lf_seul(void)
{
    Arene *a = arene_creer(0);
    BlocEntetes b;
    size_t debut = 0;
    const char *s = "Subject: Bonjour\nFrom: a@b.tn\n\nCorps";
    VERIFIER_EGAL_ENTIER(analyser(a, s, 1, &b, &debut), SM_OK);
    VERIFIER_EGAL_ENTIER(b.nb, 2);
    VERIFIER_EGAL_TEXTE(entetes_trouver(&b, "subject"), "Bonjour");
    VERIFIER_EGAL_TEXTE(s + debut, "Corps");
    arene_liberer(a);
}

static void test_entetes_repetes(void)
{
    Arene *a = arene_creer(0);
    BlocEntetes b;
    size_t debut = 0;
    const char *s = "Received: from a\r\nReceived: from b\r\nSubject: x\r\n\r\n";
    VERIFIER_EGAL_ENTIER(analyser(a, s, 1, &b, &debut), SM_OK);
    VERIFIER_EGAL_ENTIER(entetes_compter(&b, "received"), 2);
    VERIFIER_EGAL_TEXTE(entetes_trouver(&b, "Received"), "from a");
    if (b.nb == 3)
        VERIFIER_EGAL_TEXTE(b.liste[1].valeur, "from b");
    VERIFIER_EGAL_TEXTE(entetes_trouver_ieme(&b, "RECEIVED", 0), "from a");
    VERIFIER_EGAL_TEXTE(entetes_trouver_ieme(&b, "received", 1), "from b");
    VERIFIER_EGAL_TEXTE(entetes_trouver_ieme(&b, "Received", 2), NULL);
    arene_liberer(a);
}

static void test_entetes_pas_d_entete(void)
{
    Arene *a = arene_creer(0);
    BlocEntetes b;
    size_t debut = 99;
    const char *s = "Ceci n'est pas un en-tete\r\n\r\n";
    VERIFIER_EGAL_ENTIER(analyser(a, s, 1, &b, &debut), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(analyser(a, s, 0, &b, &debut), SM_OK);
    VERIFIER_EGAL_ENTIER(b.nb, 0);
    VERIFIER_EGAL_ENTIER(debut, 0);   /* partie sans en-têtes : le corps commence tout de suite */
    VERIFIER_EGAL_ENTIER(analyser(a, "", 1, &b, &debut), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(analyser(a, "\r\nCorps", 0, &b, &debut), SM_OK);
    VERIFIER_EGAL_ENTIER(b.nb, 0);
    VERIFIER_EGAL_ENTIER(debut, 2);
    arene_liberer(a);
}

static void test_entetes_ligne_mbox(void)
{
    Arene *a = arene_creer(0);
    BlocEntetes b;
    size_t debut = 0;
    VERIFIER_EGAL_ENTIER(analyser(a, "From a@b Thu Nov 19 13:05:00 2026\nSubject: x\n\n", 1, &b, &debut), SM_OK);
    VERIFIER_EGAL_ENTIER(b.nb, 1);
    VERIFIER_EGAL_TEXTE(entetes_trouver(&b, "Subject"), "x");
    arene_liberer(a);
}

static void test_entetes_sans_corps(void)
{
    Arene *a = arene_creer(0);
    BlocEntetes b;
    size_t debut = 0;
    const char *s = "Subject: x\r\n";
    VERIFIER_EGAL_ENTIER(analyser(a, s, 1, &b, &debut), SM_OK);
    VERIFIER_EGAL_ENTIER(debut, strlen(s));
    VERIFIER_EGAL_ENTIER(analyser(a, "Subject: x", 1, &b, &debut), SM_OK);
    VERIFIER_EGAL_TEXTE(entetes_trouver(&b, "Subject"), "x");
    VERIFIER_EGAL_ENTIER(debut, 10);
    arene_liberer(a);
}

static void test_entetes_ligne_invalide_ignoree(void)
{
    Arene *a = arene_creer(0);
    BlocEntetes b;
    size_t debut = 0;
    VERIFIER_EGAL_ENTIER(analyser(a, "Subject: x\r\nn'importe quoi\r\nTo: y\r\n\r\n", 1, &b, &debut), SM_OK);
    VERIFIER_EGAL_ENTIER(b.nb, 2);
    VERIFIER_EGAL_TEXTE(entetes_trouver(&b, "To"), "y");
    arene_liberer(a);
}

/* Revue : forme obsolète « Nom : valeur » (RFC 5322 §4.5, blancs avant le deux-points), y compris
 * en première ligne : l'e-mail ne doit pas partir en quarantaine pour si peu. */
static void test_entetes_forme_obsolete(void)
{
    Arene *a = arene_creer(0);
    BlocEntetes b;
    size_t debut = 0;
    const char *s = "Subject : Bonjour\r\nFrom\t: a@b.tn\r\nTo: c@d.tn\r\n\r\nCorps";
    VERIFIER_EGAL_ENTIER(analyser(a, s, 1, &b, &debut), SM_OK);
    VERIFIER_EGAL_ENTIER(b.nb, 3);
    VERIFIER_EGAL_TEXTE(entetes_trouver(&b, "Subject"), "Bonjour");
    VERIFIER_EGAL_TEXTE(entetes_trouver(&b, "From"), "a@b.tn");
    if (b.nb == 3) {
        VERIFIER_EGAL_TEXTE(b.liste[0].nom, "Subject");
        VERIFIER_EGAL_TEXTE(b.liste[1].nom, "From");
    }
    VERIFIER_EGAL_TEXTE(s + debut, "Corps");
    /* « From : » en première ligne est un champ, pas une ligne « From » de fichier mbox. */
    VERIFIER_EGAL_ENTIER(analyser(a, "From : a@b.tn\r\nSubject: x\r\n\r\n", 1, &b, &debut), SM_OK);
    VERIFIER_EGAL_ENTIER(b.nb, 2);
    VERIFIER_EGAL_TEXTE(entetes_trouver(&b, "From"), "a@b.tn");
    /* Un blanc à l'intérieur du nom n'est pas la forme obsolète. */
    VERIFIER_EGAL_ENTIER(analyser(a, "Ceci n'est pas : un en-tete\r\n\r\n", 1, &b, &debut), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(analyser(a, " : rien\r\n\r\n", 1, &b, &debut), SM_ERR_FORMAT);
    arene_liberer(a);
}

/* Revue : dans une partie MIME (exiger_un_champ = 0), la forme obsolète ne vaut que pour les champs
 * Content-* : une partie sans en-têtes qui commence par « Remarque : … » est du texte, à garder en
 * entier. De même, une ligne « From … » n'y est pas une ligne mbox à sauter. */
static void test_entetes_forme_obsolete_partie(void)
{
    Arene *a = arene_creer(0);
    BlocEntetes b;
    size_t debut = 99;
    const char *s = "Remarque : la salle change\r\nMerci\r\n\r\nFin";
    VERIFIER_EGAL_ENTIER(analyser(a, s, 0, &b, &debut), SM_OK);
    VERIFIER_EGAL_ENTIER(b.nb, 0);
    VERIFIER_EGAL_ENTIER(debut, 0);
    /* Au niveau d'un e-mail entier, c'est bien un champ. */
    VERIFIER_EGAL_ENTIER(analyser(a, s, 1, &b, &debut), SM_OK);
    VERIFIER_EGAL_TEXTE(entetes_trouver(&b, "Remarque"), "la salle change");

    s = "Content-Type : text/html\r\ncontent-transfer-encoding\t: 8bit\r\n\r\n<p>x</p>";
    VERIFIER_EGAL_ENTIER(analyser(a, s, 0, &b, &debut), SM_OK);
    VERIFIER_EGAL_ENTIER(b.nb, 2);
    VERIFIER_EGAL_TEXTE(entetes_trouver(&b, "Content-Type"), "text/html");
    VERIFIER_EGAL_TEXTE(entetes_trouver(&b, "Content-Transfer-Encoding"), "8bit");
    VERIFIER_EGAL_TEXTE(s + debut, "<p>x</p>");

    /* Après un vrai champ, « Remarque : x » n'est pas un champ de partie : ligne ignorée. */
    s = "Content-Type: text/plain\r\nRemarque : x\r\n\r\nCorps";
    VERIFIER_EGAL_ENTIER(analyser(a, s, 0, &b, &debut), SM_OK);
    VERIFIER_EGAL_ENTIER(b.nb, 1);
    VERIFIER_EGAL_TEXTE(s + debut, "Corps");

    s = "From now on, salle B12\r\nMerci\r\n";
    VERIFIER_EGAL_ENTIER(analyser(a, s, 0, &b, &debut), SM_OK);
    VERIFIER_EGAL_ENTIER(b.nb, 0);
    VERIFIER_EGAL_ENTIER(debut, 0);
    arene_liberer(a);
}

static void test_entetes_limites(void)
{
    Arene *a = arene_creer(0);
    BlocEntetes b;
    size_t debut = 0;
    Chaine c;
    chaine_init(&c);
    for (int i = 0; i < 1001; i++)
        chaine_printf(&c, "X-Champ-%d: v\r\n", i);
    chaine_ajouter_texte(&c, "\r\n");
    VERIFIER_EGAL_ENTIER(entetes_analyser(a, c.donnees, c.taille, 1, &b, &debut), SM_ERR_LIMITE);

    chaine_vider(&c);
    chaine_ajouter_texte(&c, "Subject: debut\r\n");
    for (int i = 0; i < 1200; i++)
        chaine_ajouter_texte(&c, " ligne de soixante-dix octets environ pour depasser la limite\r\n");
    chaine_ajouter_texte(&c, "\r\n");
    VERIFIER_EGAL_ENTIER(entetes_analyser(a, c.donnees, c.taille, 1, &b, &debut), SM_ERR_LIMITE);
    chaine_liberer(&c);
    arene_liberer(a);
}

static void verifier_mots(const char *entree, const char *attendu, unsigned av_attendus)
{
    Arene *a = arene_creer(0);
    unsigned av = 0;
    VERIFIER_EGAL_TEXTE(mots_encodes_decoder(a, entree, &av), attendu);
    VERIFIER_EGAL_ENTIER(av, av_attendus);
    arene_liberer(a);
}

static void test_mots_encodes(void)
{
    verifier_mots("=?UTF-8?B?Q2Fmw6k=?=", "Caf\xC3\xA9", 0);
    verifier_mots("=?ISO-8859-1?Q?Caf=E9_cr=E8me?=", "Caf\xC3\xA9 cr\xC3\xA8me", 0);
    verifier_mots("=?utf-8?q?a?= =?utf-8?q?b?=", "ab", 0);
    verifier_mots("x =?utf-8?q?a?= y", "x a y", 0);
    verifier_mots("Re: =?UTF-8?B?w6l0w6k=?=", "Re: \xC3\xA9t\xC3\xA9", 0);
    verifier_mots("=?UTF-8?B?w6l0w6k=?=  =?UTF-8?Q?_2026?=", "\xC3\xA9t\xC3\xA9 2026", 0);
    verifier_mots("=?utf-8?B?abc", "=?utf-8?B?abc", 0);
    verifier_mots("=?utf-8?B?a b?=", "=?utf-8?B?a b?=", 0);
    verifier_mots("=?koi8-r?B?YWJj?=", "abc", AV_CHARSET_INCONNU);
    verifier_mots("Bonjour", "Bonjour", 0);
    verifier_mots("", "", 0);
    verifier_mots("=?UTF-8*fr?Q?caf=C3=A9?=", "caf\xC3\xA9", 0);
}

/* Revue finale n°3 : beaucoup de « =? » sans « ?= » ne doit pas rendre le décodage quadratique. */
static void test_mots_encodes_lineaire(void)
{
    Chaine c;
    chaine_init(&c);
    for (int i = 0; i < 30000; i++)
        chaine_ajouter_texte(&c, "=?x?B?a");
    Arene *a = arene_creer(0);
    clock_t debut = clock();
    char *r = mots_encodes_decoder(a, c.donnees, NULL);
    double secondes = (double)(clock() - debut) / CLOCKS_PER_SEC;
    VERIFIER_EGAL_TEXTE(r, c.donnees);   /* aucun mot encodé valide : texte inchangé */
    VERIFIER(secondes < 0.5);
    arene_liberer(a);
    chaine_liberer(&c);
}

void suite_entetes(void)
{
    LANCER(test_mots_encodes_lineaire);
    LANCER(test_entetes_simple);
    LANCER(test_entetes_depliage);
    LANCER(test_entetes_lf_seul);
    LANCER(test_entetes_repetes);
    LANCER(test_entetes_pas_d_entete);
    LANCER(test_entetes_ligne_mbox);
    LANCER(test_entetes_sans_corps);
    LANCER(test_entetes_ligne_invalide_ignoree);
    LANCER(test_entetes_forme_obsolete);
    LANCER(test_entetes_forme_obsolete_partie);
    LANCER(test_entetes_limites);
    LANCER(test_mots_encodes);
}
