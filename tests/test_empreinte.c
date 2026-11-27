/* test_empreinte.c — empreinte canonique des e-mails (dédoublonnage). */
#include "mini_test.h"
#include "outils_test.h"
#include "intake/empreinte.h"
#include "mime/email.h"
#include "util/erreurs.h"
#include "util/sha256.h"

#include <string.h>

static void empreinte_de(const char *s, char hex[65])
{
    Email *e = NULL;
    VERIFIER_EGAL_ENTIER(mime_analyser((const unsigned char *)s, strlen(s), &e), SM_OK);
    hex[0] = '\0';
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(empreinte_calculer(e, hex), SM_OK);
    email_liberer(e);
}

#define MESSAGE(id, objet, frontiere, pj1, pj2)                                          \
    "Message-ID: <" id ">\r\nDate: Thu, 19 Nov 2026 13:05:00 +0000\r\n"                    \
    "From: Nom <a@B.tn>\r\nSubject: " objet "\r\n"                                         \
    "Content-Type: multipart/mixed; boundary=" frontiere "\r\n\r\n"                        \
    "--" frontiere "\r\nContent-Type: text/plain\r\n\r\ncorps\r\n"                         \
    "--" frontiere "\r\nContent-Disposition: attachment; filename=" pj1 "\r\n\r\nabc\r\n"  \
    "--" frontiere "\r\nContent-Disposition: attachment; filename=" pj2 "\r\n\r\nxy\r\n"   \
    "--" frontiere "--\r\n"

static void test_empreinte_format_exact(void)
{
    const char *s = "Message-ID: <ABC@x>\r\nDate: Thu, 19 Nov 2026 13:05:00 +0000\r\n"
                    "From: Nom <a@B.tn>\r\nSubject: Salut\r\n"
                    "Content-Type: multipart/mixed; boundary=f\r\n\r\n"
                    "--f\r\nContent-Type: text/plain\r\n\r\ncorps\r\n"
                    "--f\r\nContent-Disposition: attachment; filename=b.txt\r\n\r\nabc\r\n--f--\r\n";
    char hex[65], attendu[65];
    empreinte_de(s, hex);
    const char *canonique = "supmail-empreinte-v1\nabc@x\nThu, 19 Nov 2026 13:05:00 +0000\na@b.tn\nSalut\nb.txt\t3\n";
    sha256_hex(canonique, strlen(canonique), attendu);
    VERIFIER_EGAL_TEXTE(hex, attendu);
}

static void test_empreinte_frontieres_differentes(void)
{
    char h1[65], h2[65];
    empreinte_de(MESSAGE("id@x", "Objet", "AAA", "a.txt", "b.txt"), h1);
    empreinte_de(MESSAGE("id@x", "Objet", "ZZZ", "a.txt", "b.txt"), h2);
    VERIFIER_EGAL_TEXTE(h1, h2);
}

static void test_empreinte_ordre_pieces(void)
{
    char h1[65], h2[65];
    empreinte_de(MESSAGE("id@x", "Objet", "AAA", "a.txt", "b.txt"), h1);
    empreinte_de(MESSAGE("id@x", "Objet", "AAA", "b.txt", "a.txt"), h2);
    /* Noms échangés mais tailles aussi (abc / xy) : contenu différent → empreintes différentes. */
    VERIFIER(strcmp(h1, h2) != 0);
    const char *s1 = "Message-ID: <i@x>\r\nSubject: s\r\nContent-Type: multipart/mixed; boundary=f\r\n\r\n"
                     "--f\r\nContent-Disposition: attachment; filename=a\r\n\r\n1\r\n"
                     "--f\r\nContent-Disposition: attachment; filename=b\r\n\r\n22\r\n--f--\r\n";
    const char *s2 = "Message-ID: <i@x>\r\nSubject: s\r\nContent-Type: multipart/mixed; boundary=f\r\n\r\n"
                     "--f\r\nContent-Disposition: attachment; filename=b\r\n\r\n22\r\n"
                     "--f\r\nContent-Disposition: attachment; filename=a\r\n\r\n1\r\n--f--\r\n";
    empreinte_de(s1, h1);
    empreinte_de(s2, h2);
    VERIFIER_EGAL_TEXTE(h1, h2);
}

static void test_empreinte_objet_different(void)
{
    char h1[65], h2[65];
    empreinte_de(MESSAGE("id@x", "Objet", "AAA", "a.txt", "b.txt"), h1);
    empreinte_de(MESSAGE("id@x", "Autre", "AAA", "a.txt", "b.txt"), h2);
    VERIFIER(strcmp(h1, h2) != 0);
}

/* Revue n°5 : le même e-mail capturé par la macro et exporté d'Outlook Web. */
static void test_empreinte_macro_et_owa_identiques(void)
{
    int c1, c2;
    Email *macro = mt_charger_fixture("07-capture-macro-mail.eml", &c1);
    Email *owa = mt_charger_fixture("16-owa-meme-message.eml", &c2);
    VERIFIER_EGAL_ENTIER(c1, SM_OK);
    VERIFIER_EGAL_ENTIER(c2, SM_OK);
    char h1[65] = "", h2[65] = "x";
    if (macro != NULL && owa != NULL) {
        empreinte_calculer(macro, h1);
        empreinte_calculer(owa, h2);
    }
    VERIFIER_EGAL_TEXTE(h1, h2);
    email_liberer(macro);
    email_liberer(owa);
}

static void test_empreinte_brute_et_trop_gros(void)
{
    char hex[65], attendu[65];
    empreinte_trop_gros("x.eml", 31457280, hex);
    sha256_hex("trop-gros\nx.eml\n31457280", 24, attendu);
    VERIFIER_EGAL_TEXTE(hex, attendu);
    empreinte_brute((const unsigned char *)"abc", 3, hex);
    VERIFIER_EGAL_TEXTE(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

/* Revue finale n°2 : sans Message-ID, deux e-mails aux mêmes en-têtes mais au contenu
 * différent ne doivent pas avoir la même empreinte (le second serait supprimé comme doublon). */
static void test_empreinte_sans_message_id_contenu(void)
{
    char h1[65], h2[65], h3[65];
    empreinte_de("From: scolarite@supcom.tn\r\nSubject: Rappel\r\n"
                 "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\n\r\nExamen lundi", h1);
    empreinte_de("From: scolarite@supcom.tn\r\nSubject: Rappel\r\n"
                 "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\n\r\nExamen annul\xC3\xA9", h2);
    empreinte_de("From: scolarite@supcom.tn\r\nSubject: Rappel\r\n"
                 "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\n\r\nExamen lundi", h3);
    VERIFIER(strcmp(h1, h2) != 0);
    VERIFIER_EGAL_TEXTE(h1, h3);   /* le même fichier redéposé reste un doublon */

    char h4[65], h5[65];
    empreinte_de("X-A: 1\r\n\r\npremier", h4);
    empreinte_de("X-A: 1\r\n\r\nsecond", h5);
    VERIFIER(strcmp(h4, h5) != 0);
}

void suite_empreinte(void)
{
    LANCER(test_empreinte_sans_message_id_contenu);
    LANCER(test_empreinte_format_exact);
    LANCER(test_empreinte_frontieres_differentes);
    LANCER(test_empreinte_ordre_pieces);
    LANCER(test_empreinte_objet_different);
    LANCER(test_empreinte_macro_et_owa_identiques);
    LANCER(test_empreinte_brute_et_trop_gros);
}
