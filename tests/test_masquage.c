/* test_masquage.c — masquage des données personnelles (cahier des charges §7.5). */
#include "mini_test.h"
#include "security/masquage.h"
#include "security/rapport.h"
#include "util/arene.h"
#include "util/chaine.h"
#include "util/erreurs.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static void verifier_masque(const char *texte, const char *attendu)
{
    Arene *a = arene_creer(0);
    VERIFIER_EGAL_TEXTE(masquer(a, texte, NULL), attendu);
    arene_liberer(a);
}

static void test_masquage_telephones(void)
{
    verifier_masque("Appelez le +216 22 345 678 ou le 22345678.",
                    "Appelez le [TEL_1] ou le [TEL_1].");
    verifier_masque("T\xC3\xA9l : 98765432", "T\xC3\xA9l : [TEL_1]");
    verifier_masque("tel 98 765 432, sinon 22 34 56 78",
                    "tel [TEL_1], sinon [TEL_2]");
    verifier_masque("GSM: 22.345.678 / 22-345-678", "GSM: [TEL_1] / [TEL_1]");
    verifier_masque("(+216) 22 345 678 et 00216 22345678 et +21622345678",
                    "[TEL_1] et [TEL_1] et [TEL_1]");
    verifier_masque("France : +33 6 12 34 56 78.", "France : [TEL_1].");
    verifier_masque("Portable : 2234 5678", "Portable : [TEL_1]");   /* 4-4 permis après un mot-clé */
    verifier_masque("98765432", "[TEL_1]");
    verifier_masque("22 345678 puis 71 234 567", "[TEL_1] puis [TEL_2]");
    /* mot-clé collé au numéro */
    verifier_masque("Tel22345678, GSM:98765432", "Tel[TEL_1], GSM:[TEL_2]");
    /* lien WhatsApp : 216 suivi de 8 chiffres, sans séparateur */
    verifier_masque("https://wa.me/21622345678 ou 22 345 678", "https://wa.me/[TEL_1] ou [TEL_1]");
}

static void test_masquage_cin(void)
{
    verifier_masque("CIN 01234567", "CIN [CIN_1]");
    verifier_masque("N\xC2\xB0 CIN : 12345678", "N\xC2\xB0 CIN : [CIN_1]");   /* le mot-clé l'emporte */
    verifier_masque("carte d\xE2\x80\x99identit\xC3\xA9 n\xC2\xB0 09876543",
                    "carte d\xE2\x80\x99identit\xC3\xA9 n\xC2\xB0 [CIN_1]");
    verifier_masque("C.I.N. 11223344", "C.I.N. [CIN_1]");
    verifier_masque("CIN01234567", "CIN[CIN_1]");
    verifier_masque("01234567 et 01234567", "[CIN_1] et [CIN_1]");       /* 0 en tête : CIN */
    /* « cin » à l'intérieur d'un mot n'est pas un mot-clé */
    verifier_masque("cinema 22345678", "cinema [TEL_1]");
}

static void test_masquage_inscription(void)
{
    verifier_masque("matricule 2024-1234", "matricule [INSCRIPTION_1]");
    verifier_masque("Num\xC3\xA9ro d'inscription : INF2024/0042.",
                    "Num\xC3\xA9ro d'inscription : [INSCRIPTION_1].");
    verifier_masque("Matricule: 2024-1234, matricule 20241234",
                    "Matricule: [INSCRIPTION_1], matricule [INSCRIPTION_1]");
    verifier_masque("Votre num\xC3\xA9ro \xC3\xA9tudiant est le 123456",
                    "Votre num\xC3\xA9ro \xC3\xA9tudiant est le [INSCRIPTION_1]");
    /* une date après le mot-clé n'est pas un numéro d'inscription */
    verifier_masque("n\xC2\xB0 d'inscription : 15/11/2026", "n\xC2\xB0 d'inscription : 15/11/2026");
    verifier_masque("matricule abc", "matricule abc");
}

static void test_masquage_emails(void)
{
    verifier_masque("\xC3\x89""crire \xC3\xA0 prenom.nom@gmail.com ou PRENOM.NOM@GMAIL.COM.",
                    "\xC3\x89""crire \xC3\xA0 [EMAIL_1] ou [EMAIL_1].");
    verifier_masque("<a.b+tp@etud.supcom.tn>, mailto:x_y@supcom.tn",
                    "<[EMAIL_1]>, mailto:[EMAIL_2]");
    verifier_masque("22345678@gmail.com", "[EMAIL_1]");
    /* partie locale accentuée (RFC 6531) : rien n'en reste */
    verifier_masque("\xC2\xAB" "pr\xC3\xA9nom.nom@gmail.com" "\xC2\xBB",
                    "\xC2\xAB[EMAIL_1]\xC2\xBB");
    /* pas des adresses */
    verifier_masque("a@b @ x@y. @gmail.com nom@ @@", "a@b @ x@y. @gmail.com nom@ @@");
}

static void test_masquage_numerotation(void)
{
    verifier_masque("22345678, 98765432, 22 345 678, a@b.tn, CIN 01234567, c@d.tn, a@b.tn",
                    "[TEL_1], [TEL_2], [TEL_1], [EMAIL_1], CIN [CIN_1], [EMAIL_2], [EMAIL_1]");

    /* Un contexte partagé : même numérotation dans l'objet et le corps. */
    Arene *a = arene_creer(0);
    Masquage *m = masquage_creer(a);
    VERIFIER(m != NULL);
    VERIFIER_EGAL_TEXTE(masquage_appliquer(m, "Rappel 98765432"), "Rappel [TEL_1]");
    VERIFIER_EGAL_TEXTE(masquage_appliquer(m, "Mon tel : 22345678, l'autre 98 765 432"),
                        "Mon tel : [TEL_2], l'autre [TEL_1]");
    VERIFIER_EGAL_TEXTE(masquage_appliquer(m, NULL), "");
    VERIFIER_EGAL_ENTIER(masquage_nb_jetons(m), 2);
    size_t nb = 99;
    masquer(a, "x@y.tn x@y.tn 22345678", &nb);
    VERIFIER_EGAL_ENTIER(nb, 2);
    arene_liberer(a);
}

/* Extrait enregistré : masqué d'abord, coupé ensuite (un numéro coupé ne serait plus reconnu),
 * sans jeton coupé en deux. */
static void test_masquage_extrait(void)
{
    Arene *a = arene_creer(0);
    Masquage *m = masquage_creer(a);
    VERIFIER(m != NULL);
    VERIFIER_EGAL_TEXTE(masquage_appliquer(m, "Objet 98765432"), "Objet [TEL_1]");
    /* le numéro dépasse la limite : il est masqué quand même, et le jeton coupé disparaît */
    VERIFIER_EGAL_TEXTE(masquage_extrait(m, "Appelez le 22 345 678 vite", 14), "Appelez le");
    VERIFIER_EGAL_TEXTE(masquage_extrait(m, "Appelez le 22 345 678 vite", 18), "Appelez le [TEL_2]");
    VERIFIER_EGAL_TEXTE(masquage_extrait(m, "T\xC3\xA9l 98765432 fin", 100), "T\xC3\xA9l [TEL_1] fin");
    /* coupe en caractères, pas en octets ; blancs de fin retirés */
    VERIFIER_EGAL_TEXTE(masquage_extrait(m, "\xC3\xA9\xC3\xA9\xC3\xA9 \xC3\xA9", 4), "\xC3\xA9\xC3\xA9\xC3\xA9");
    /* un crochet ordinaire n'est pas un jeton */
    VERIFIER_EGAL_TEXTE(masquage_extrait(m, "voir [annexe 2]", 9), "voir [ann");
    VERIFIER_EGAL_TEXTE(masquage_extrait(m, NULL, 10), "");
    VERIFIER_EGAL_TEXTE(masquage_extrait(m, "abc", 0), "");
    arene_liberer(a);
}

/* Aucune fausse alerte : dates, années, heures, salles, prix, codes postaux. */
static void test_masquage_sans_faux_positif(void)
{
    const char *textes[] = {
        "DS le 15/11/2026 \xC3\xA0 14h30, salle B12.",
        "Ann\xC3\xA9""e universitaire 2024-2025",
        "le 15.11.2026 ou le 2026-11-15 ou le 15-11-2026 ou le 15 11 2026",
        "Inscription avant le 15/11/2026 (date limite d'inscription : 20/11/2026)",
        "Prix : 1 500 DT, code postal 2083, bureau 12, 123456789",
        "B\xC3\xA2timent B, 2e \xC3\xA9tage, amphi A, groupe 3",
        "un tel document",
        "Version 1.2.3.4, IP 192.168.1.10",
    };
    for (size_t i = 0; i < sizeof textes / sizeof textes[0]; i++)
        verifier_masque(textes[i], textes[i]);
}

/* Entrées hostiles : rien ne plante, rien ne fuit. */
static void test_masquage_robustesse(void)
{
    verifier_masque("", "");
    verifier_masque("@", "@");
    verifier_masque("+", "+");
    verifier_masque("(+", "(+");
    verifier_masque("+216", "+216");
    verifier_masque("tel", "tel");
    verifier_masque("matricule", "matricule");
    verifier_masque("CIN :", "CIN :");

    Arene *a = arene_creer(0);
    Chaine c;
    chaine_init(&c);
    for (int i = 0; i < 20000; i++)
        chaine_ajouter_texte(&c, i % 2 ? "1" : "1 ");
    for (int i = 0; i < 5000; i++)
        chaine_ajouter_texte(&c, "a.");
    chaine_ajouter_texte(&c, "@");
    for (int i = 0; i < 5000; i++)
        chaine_ajouter_texte(&c, "b.");
    VERIFIER(masquer(a, c.donnees, NULL) != NULL);

    /* Plus de valeurs distinctes que la table n'en garde : toutes restent masquées. */
    chaine_vider(&c);
    for (int i = 0; i < MASQUAGE_VALEURS_MAX + 10; i++)
        chaine_printf(&c, "%08d ", 20000000 + i);
    Masquage *m = masquage_creer(a);
    char *r = masquage_appliquer(m, c.donnees);
    VERIFIER(r != NULL);
    VERIFIER(r != NULL && strstr(r, "2000") == NULL);
    VERIFIER(r != NULL && strstr(r, "[TEL] ") != NULL);
    VERIFIER_EGAL_ENTIER(masquage_nb_jetons(m), MASQUAGE_VALEURS_MAX);
    ListeAlertes l;
    alertes_init(&l);
    VERIFIER_EGAL_ENTIER(masquage_signaler(m, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(l.nb, 1);
    if (l.nb == 1) {
        VERIFIER_EGAL_TEXTE(l.liste[0].couche, "masquage");
        VERIFIER_EGAL_TEXTE(l.liste[0].regle, "jetons_limite");
        VERIFIER_EGAL_ENTIER(l.liste[0].gravite, GRAV_BASSE);
    }
    alertes_liberer(&l);

    /* Sans dépassement, aucune alerte. */
    Masquage *m2 = masquage_creer(a);
    masquage_appliquer(m2, "22345678");
    alertes_init(&l);
    VERIFIER_EGAL_ENTIER(masquage_signaler(m2, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    alertes_liberer(&l);

    /* Revue : dans une longue suite « matricule-matricule-… », chaque « matricule » est un
     * mot-clé suivi d'un code ; relire toute la suite à chaque fois rendait le masquage
     * quadratique (des heures pour un e-mail de 25 Mo). Le temps est comparé à celui d'un texte
     * ordinaire de même taille, mesuré dans le même processus : la vitesse de la machine (ou de
     * Valgrind) s'annule. Linéaire, le rapport reste petit ; quadratique, il dépasse le millier. */
    chaine_vider(&c);
    chaine_ajouter_texte(&c, "matricule ");
    for (int i = 0; i < 100000; i++)
        chaine_ajouter_texte(&c, "matricule-");
    Chaine ordinaire = { 0 };
    for (int i = 0; i < 100001; i++)
        chaine_ajouter_texte(&ordinaire, "cours tp ");
    clock_t debut = clock();
    VERIFIER(masquer(a, ordinaire.donnees, NULL) != NULL);
    double reference = (double)(clock() - debut) / CLOCKS_PER_SEC;
    debut = clock();
    VERIFIER(masquer(a, c.donnees, NULL) != NULL);
    double secondes = (double)(clock() - debut) / CLOCKS_PER_SEC;
    char message[128];
    snprintf(message, sizeof message, "suite de matricules : %.3f s, texte ordinaire : %.3f s",
             secondes, reference);
    mt_verifier(secondes <= 20 * reference + 0.1, message, __FILE__, __LINE__);
    chaine_liberer(&ordinaire);

    chaine_liberer(&c);
    arene_liberer(a);
}

void suite_masquage(void)
{
    LANCER(test_masquage_telephones);
    LANCER(test_masquage_cin);
    LANCER(test_masquage_inscription);
    LANCER(test_masquage_emails);
    LANCER(test_masquage_numerotation);
    LANCER(test_masquage_extrait);
    LANCER(test_masquage_sans_faux_positif);
    LANCER(test_masquage_robustesse);
}
