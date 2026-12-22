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

/* Jours de Tunis (UTC+1, sans heure d'été) : minuit d'un jour, lecture de « AAAA-MM-JJ ». */
static void test_temps_jour_tunis(void)
{
    int64_t j = temps_jours_depuis_epoque(2026, 12, 3) * 86400;   /* 2026-12-03 00:00 UTC */
    VERIFIER_EGAL_ENTIER(temps_minuit_tunis(j), j - 3600);       /* 01:00 à Tunis : même jour */
    VERIFIER_EGAL_ENTIER(temps_minuit_tunis(j - 3600), j - 3600);
    VERIFIER_EGAL_ENTIER(temps_minuit_tunis(j - 3601), j - 3600 - 86400);
    VERIFIER_EGAL_ENTIER(temps_minuit_tunis(j + 22 * 3600 + 59 * 60), j - 3600);
    VERIFIER_EGAL_ENTIER(temps_minuit_tunis(j + 23 * 3600), j - 3600 + 86400);
    VERIFIER_EGAL_ENTIER(temps_minuit_tunis(-1), -3600);         /* avant 1970 : arrondi vers le bas */
    VERIFIER_EGAL_ENTIER(temps_minuit_tunis(-3601), -3600 - 86400);

    int64_t m = 0;
    VERIFIER(temps_jour_tunis("2026-12-03", &m));
    VERIFIER_EGAL_ENTIER(m, j - 3600);
    VERIFIER(temps_jour_tunis("2024-02-29", &m));
    static const char *const MAUVAIS[] = { "", "2026-12-3", "2026-12-031", "2026-02-29", "2026-13-01",
                                           "2026-00-10", "2026/12/03", " 2026-12-03", "2026-12-03 ",
                                           "+026-12-03", "2026-1a-03", "0999-12-03" };
    for (size_t i = 0; i < sizeof MAUVAIS / sizeof MAUVAIS[0]; i++) {
        m = 42;
        VERIFIER(!temps_jour_tunis(MAUVAIS[i], &m));
        VERIFIER_EGAL_ENTIER(m, 42);
    }
    VERIFIER(!temps_jour_tunis(NULL, &m));
}

void suite_utf8_temps(void)
{
    LANCER(test_utf8_encoder);
    LANCER(test_utf8_sequences_invalides);
    LANCER(test_utf8_couper_sans_casser);
    LANCER(test_temps_epoque);
    LANCER(test_temps_iso);
    LANCER(test_temps_jour_tunis);
}
