/* test_utf8_temps.c — utilitaires UTF-8 et calculs de dates. */
#include "mini_test.h"
#include "util/temps.h"
#include "util/utf8.h"

#include <string.h>

static void test_utf8_encoder(void)
{
    char b[4];
    VERIFIER_EGAL_ENTIER(utf8_encoder(0x41, b), 1);
    VERIFIER_EGAL_OCTETS(b, 1, "A", 1);
    VERIFIER_EGAL_ENTIER(utf8_encoder(0xE9, b), 2);
    VERIFIER_EGAL_OCTETS(b, 2, "\xC3\xA9", 2);
    VERIFIER_EGAL_ENTIER(utf8_encoder(0x20AC, b), 3);
    VERIFIER_EGAL_OCTETS(b, 3, "\xE2\x82\xAC", 3);
    VERIFIER_EGAL_ENTIER(utf8_encoder(0x1F600, b), 4);
    VERIFIER_EGAL_OCTETS(b, 4, "\xF0\x9F\x98\x80", 4);
    VERIFIER_EGAL_ENTIER(utf8_encoder(0xD800, b), 3);
    VERIFIER_EGAL_OCTETS(b, 3, "\xEF\xBF\xBD", 3);
    VERIFIER_EGAL_ENTIER(utf8_encoder(0x110000, b), 3);
    VERIFIER_EGAL_OCTETS(b, 3, "\xEF\xBF\xBD", 3);
}

static void test_utf8_sequences_invalides(void)
{
    VERIFIER_EGAL_ENTIER(utf8_sequence_valide((const unsigned char *)"a", 1), 1);
    VERIFIER_EGAL_ENTIER(utf8_sequence_valide((const unsigned char *)"\xC3\xA9", 2), 2);
    VERIFIER_EGAL_ENTIER(utf8_sequence_valide((const unsigned char *)"\xF0\x9F\x98\x80", 4), 4);
    VERIFIER_EGAL_ENTIER(utf8_sequence_valide((const unsigned char *)"\xC0\xAF", 2), 0);         /* trop long */
    VERIFIER_EGAL_ENTIER(utf8_sequence_valide((const unsigned char *)"\xED\xA0\x80", 3), 0);     /* demi-code */
    VERIFIER_EGAL_ENTIER(utf8_sequence_valide((const unsigned char *)"\xE2\x82", 2), 0);         /* tronqué */
    VERIFIER_EGAL_ENTIER(utf8_sequence_valide((const unsigned char *)"\xF4\x90\x80\x80", 4), 0); /* > U+10FFFF */
    VERIFIER_EGAL_ENTIER(utf8_sequence_valide((const unsigned char *)"\x80", 1), 0);             /* suite isolée */
    VERIFIER_EGAL_ENTIER(utf8_sequence_valide((const unsigned char *)"\xC3\x28", 2), 0);
}

static void test_utf8_couper_sans_casser(void)
{
    VERIFIER_EGAL_ENTIER(utf8_couper("été", 2), 3);   /* "ét" = 3 octets */
    VERIFIER_EGAL_ENTIER(utf8_couper("abc", 10), 3);
    VERIFIER_EGAL_ENTIER(utf8_couper("abc", 0), 0);
    VERIFIER_EGAL_ENTIER(utf8_compter_points("été"), 3);
    VERIFIER_EGAL_ENTIER(utf8_compter_points(""), 0);
}

static void test_temps_epoque(void)
{
    VERIFIER_EGAL_ENTIER(temps_jours_depuis_epoque(1970, 1, 1), 0);
    VERIFIER_EGAL_ENTIER(temps_jours_depuis_epoque(2000, 3, 1), 11017);
    VERIFIER_EGAL_ENTIER(temps_jours_depuis_epoque(1969, 12, 31), -1);
    VERIFIER_EGAL_ENTIER(temps_jours_depuis_epoque(2026, 11, 19) * 86400 + 13 * 3600 + 5 * 60, 1795093500);
    VERIFIER(temps_date_valide(2024, 2, 29));
    VERIFIER(!temps_date_valide(2026, 2, 29));
    VERIFIER(!temps_date_valide(1900, 2, 29));
    VERIFIER(temps_date_valide(2000, 2, 29));
    VERIFIER(!temps_date_valide(2026, 11, 31));
    VERIFIER(!temps_date_valide(2026, 13, 1));
    VERIFIER(!temps_date_valide(2026, 0, 1));
    VERIFIER(!temps_date_valide(2026, 1, 0));
}

static void test_temps_iso(void)
{
    char iso[21];
    temps_iso_utc(1795093500, iso);
    VERIFIER_EGAL_TEXTE(iso, "2026-11-19T13:05:00Z");
    temps_iso_utc(0, iso);
    VERIFIER_EGAL_TEXTE(iso, "1970-01-01T00:00:00Z");
    temps_iso_utc(1709164800, iso);
    VERIFIER_EGAL_TEXTE(iso, "2024-02-29T00:00:00Z");
    char court[17];
    temps_local_court(1795093500, court);
    VERIFIER_EGAL_ENTIER(strlen(court), 16);
    VERIFIER(court[4] == '-' && court[7] == '-' && court[10] == ' ' && court[13] == ':');
}

void suite_utf8_temps(void)
{
    LANCER(test_utf8_encoder);
    LANCER(test_utf8_sequences_invalides);
    LANCER(test_utf8_couper_sans_casser);
    LANCER(test_temps_epoque);
    LANCER(test_temps_iso);
}
