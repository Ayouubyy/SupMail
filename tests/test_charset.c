/* test_charset.c — conversion des jeux de caractères vers UTF-8 et avertissements. */
#include "mini_test.h"
#include "mime/avertissements.h"
#include "mime/charset.h"
#include "util/arene.h"
#include "util/chaine.h"

#include <string.h>

/* Convertit s (n octets) et compare au texte UTF-8 attendu et aux avertissements attendus. */
static void verifier_conversion(const char *s, size_t n, JeuCaracteres cs, const char *attendu,
                                unsigned av_attendus)
{
    Arene *a = arene_creer(0);
    unsigned av = 0;
    char *r = charset_vers_utf8(a, (const unsigned char *)s, n, cs, &av);
    VERIFIER_EGAL_TEXTE(r, attendu);
    VERIFIER_EGAL_ENTIER(av, av_attendus);
    arene_liberer(a);
}

static void test_charset_identifier(void)
{
    VERIFIER_EGAL_ENTIER(charset_identifier("ISO-8859-1"), CS_LATIN1);
    VERIFIER_EGAL_ENTIER(charset_identifier(" \"UTF-8\" "), CS_UTF8);
    VERIFIER_EGAL_ENTIER(charset_identifier("utf8"), CS_UTF8);
    VERIFIER_EGAL_ENTIER(charset_identifier("Windows-1252"), CS_CP1252);
    VERIFIER_EGAL_ENTIER(charset_identifier("cp1252"), CS_CP1252);
    VERIFIER_EGAL_ENTIER(charset_identifier("latin9"), CS_LATIN9);
    VERIFIER_EGAL_ENTIER(charset_identifier("iso-8859-15"), CS_LATIN9);
    VERIFIER_EGAL_ENTIER(charset_identifier("us-ascii"), CS_ASCII);
    VERIFIER_EGAL_ENTIER(charset_identifier(""), CS_ASCII);
    VERIFIER_EGAL_ENTIER(charset_identifier(NULL), CS_ASCII);
    VERIFIER_EGAL_ENTIER(charset_identifier("koi8-r"), CS_INCONNU);
}

static void test_charset_latin1(void)
{
    verifier_conversion("\xE9t\xE9", 3, CS_LATIN1, "\xC3\xA9t\xC3\xA9", 0);   /* été */
    verifier_conversion("\xA4", 1, CS_LATIN1, "\xC2\xA4", 0);                 /* ¤ */
}

static void test_charset_cp1252(void)
{
    verifier_conversion("\x80", 1, CS_CP1252, "\xE2\x82\xAC", 0);    /* € */
    verifier_conversion("\x92", 1, CS_CP1252, "\xE2\x80\x99", 0);    /* ’ */
    verifier_conversion("\x81", 1, CS_CP1252, "\xEF\xBF\xBD", 0);    /* non défini → U+FFFD */
    verifier_conversion("\xE9", 1, CS_CP1252, "\xC3\xA9", 0);
}

static void test_charset_latin9(void)
{
    verifier_conversion("\xA4", 1, CS_LATIN9, "\xE2\x82\xAC", 0);    /* € */
    verifier_conversion("\xBD", 1, CS_LATIN9, "\xC5\x93", 0);        /* œ */
    verifier_conversion("\xE9", 1, CS_LATIN9, "\xC3\xA9", 0);
}

static void test_charset_utf8_validation(void)
{
    verifier_conversion("caf\xC3\xA9", 5, CS_UTF8, "caf\xC3\xA9", 0);
    verifier_conversion("\xC3\x28", 2, CS_UTF8, "\xEF\xBF\xBD(", AV_UTF8_INVALIDE);
    verifier_conversion("\xC0\xAF", 2, CS_UTF8, "\xEF\xBF\xBD\xEF\xBF\xBD", AV_UTF8_INVALIDE);
    verifier_conversion("\xED\xA0\x80", 3, CS_UTF8, "\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD", AV_UTF8_INVALIDE);
    /* Revue : un NUL ne coupe plus le texte (chaîne C) : il devient U+FFFD. */
    verifier_conversion("a\0b", 3, CS_ASCII, "a\xEF\xBF\xBD" "b", 0);
    verifier_conversion("a\0b", 3, CS_UTF8, "a\xEF\xBF\xBD" "b", 0);
    verifier_conversion("a\0b", 3, CS_LATIN1, "a\xEF\xBF\xBD" "b", 0);
    verifier_conversion("a\0b", 3, CS_CP1252, "a\xEF\xBF\xBD" "b", 0);
}

static void test_charset_inconnu(void)
{
    verifier_conversion("abc", 3, CS_INCONNU, "abc", AV_CHARSET_INCONNU);
}

static void test_avertissements_texte(void)
{
    Chaine c;
    chaine_init(&c);
    avertissements_texte(0, &c);
    VERIFIER_EGAL_TEXTE(c.donnees, "aucun");
    chaine_vider(&c);
    avertissements_texte(AV_SANS_DATE | AV_UTF8_INVALIDE, &c);
    VERIFIER_EGAL_TEXTE(c.donnees, "AV_SANS_DATE,AV_UTF8_INVALIDE");
    chaine_vider(&c);
    avertissements_texte(AV_ENTETES_SYNTHETIQUES | AV_PJ_IGNOREE, &c);
    VERIFIER_EGAL_TEXTE(c.donnees, "AV_ENTETES_SYNTHETIQUES,AV_PJ_IGNOREE");
    chaine_vider(&c);
    avertissements_texte(AV_PJ_IGNOREE | AV_CORPS_INDISPONIBLE, &c);
    VERIFIER_EGAL_TEXTE(c.donnees, "AV_PJ_IGNOREE,AV_CORPS_INDISPONIBLE");
    chaine_liberer(&c);
}

void suite_charset(void)
{
    LANCER(test_charset_identifier);
    LANCER(test_charset_latin1);
    LANCER(test_charset_cp1252);
    LANCER(test_charset_latin9);
    LANCER(test_charset_utf8_validation);
    LANCER(test_charset_inconnu);
    LANCER(test_avertissements_texte);
}
