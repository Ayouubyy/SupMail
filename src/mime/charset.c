/* charset.c — conversion vers UTF-8 (voir charset.h). */
#include "mime/charset.h"
#include "mime/avertissements.h"
#include "util/utf8.h"

#include <ctype.h>
#include <stdint.h>
#include <string.h>

/* Windows-1252, octets 0x80 à 0x9F. 0xFFFD = octet non défini. */
static const uint16_t CP1252_80_9F[32] = {
    0x20AC, 0xFFFD, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0xFFFD, 0x017D, 0xFFFD,
    0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0xFFFD, 0x017E, 0x0178,
};

/* Latin-9 = Latin-1 sauf ces huit octets. */
static uint32_t latin9(unsigned char o)
{
    switch (o) {
    case 0xA4: return 0x20AC;   /* € */
    case 0xA6: return 0x0160;   /* Š */
    case 0xA8: return 0x0161;   /* š */
    case 0xB4: return 0x017D;   /* Ž */
    case 0xB8: return 0x017E;   /* ž */
    case 0xBC: return 0x0152;   /* Œ */
    case 0xBD: return 0x0153;   /* œ */
    case 0xBE: return 0x0178;   /* Ÿ */
    default:   return o;
    }
}

static const struct {
    const char   *nom;
    JeuCaracteres cs;
} ALIAS[] = {
    { "utf-8", CS_UTF8 },          { "utf8", CS_UTF8 },
    { "us-ascii", CS_ASCII },      { "ascii", CS_ASCII },
    { "iso-8859-1", CS_LATIN1 },   { "iso8859-1", CS_LATIN1 },   { "iso_8859-1", CS_LATIN1 },
    { "latin1", CS_LATIN1 },       { "latin-1", CS_LATIN1 },     { "l1", CS_LATIN1 },
    { "windows-1252", CS_CP1252 }, { "cp1252", CS_CP1252 },      { "x-cp1252", CS_CP1252 },
    { "iso-8859-15", CS_LATIN9 },  { "iso8859-15", CS_LATIN9 },  { "latin9", CS_LATIN9 },
    { "latin-9", CS_LATIN9 },
};

JeuCaracteres charset_identifier(const char *nom)
{
    if (nom == NULL)
        return CS_ASCII;
    /* Retire espaces et guillemets autour du nom, puis met en minuscules. */
    while (*nom == ' ' || *nom == '\t' || *nom == '"' || *nom == '\'')
        nom++;
    size_t n = strlen(nom);
    while (n > 0 && (nom[n - 1] == ' ' || nom[n - 1] == '\t' || nom[n - 1] == '"' || nom[n - 1] == '\''))
        n--;
    if (n == 0)
        return CS_ASCII;
    char propre[32];
    if (n >= sizeof propre)
        return CS_INCONNU;
    for (size_t i = 0; i < n; i++)
        propre[i] = (char)tolower((unsigned char)nom[i]);
    propre[n] = '\0';
    for (size_t i = 0; i < sizeof ALIAS / sizeof ALIAS[0]; i++)
        if (strcmp(propre, ALIAS[i].nom) == 0)
            return ALIAS[i].cs;
    return CS_INCONNU;
}

char *charset_vers_utf8(Arene *a, const unsigned char *src, size_t n, JeuCaracteres cs, unsigned *avert)
{
    if (n > (SIZE_MAX - 1) / 3)
        return NULL;
    char *sortie = arene_alloc(a, 3 * n + 1);   /* un octet donne au plus 3 octets UTF-8 */
    if (sortie == NULL)
        return NULL;
    size_t o = 0;
    unsigned av = 0;

    if (cs == CS_UTF8 || cs == CS_ASCII || cs == CS_INCONNU) {
        if (cs == CS_INCONNU)
            av |= AV_CHARSET_INCONNU;
        for (size_t i = 0; i < n;) {
            size_t lg = utf8_sequence_valide(src + i, n - i);
            if (lg == 1 && src[i] == '\0') {
                /* Un NUL couperait le texte (chaîne C) : il devient U+FFFD. */
                o += (size_t)utf8_encoder(0xFFFD, sortie + o);
                i++;
            } else if (lg > 0) {
                memcpy(sortie + o, src + i, lg);
                o += lg;
                i += lg;
            } else {
                o += (size_t)utf8_encoder(0xFFFD, sortie + o);
                av |= AV_UTF8_INVALIDE;
                i++;
            }
        }
    } else {
        for (size_t i = 0; i < n; i++) {
            unsigned char c = src[i];
            uint32_t cp = c;
            if (cs == CS_CP1252 && c >= 0x80 && c <= 0x9F)
                cp = CP1252_80_9F[c - 0x80];
            else if (cs == CS_LATIN9)
                cp = latin9(c);
            if (cp == 0)
                cp = 0xFFFD;   /* NUL : voir plus haut */
            o += (size_t)utf8_encoder(cp, sortie + o);
        }
    }
    sortie[o] = '\0';
    if (avert != NULL)
        *avert |= av;
    return sortie;
}
