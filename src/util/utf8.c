/* utf8.c — utilitaires UTF-8 (voir utf8.h). */
#include "util/utf8.h"

int utf8_encoder(uint32_t cp, char sortie[4])
{
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
        cp = 0xFFFD;
    if (cp < 0x80) {
        sortie[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        sortie[0] = (char)(0xC0 | (cp >> 6));
        sortie[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        sortie[0] = (char)(0xE0 | (cp >> 12));
        sortie[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        sortie[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    sortie[0] = (char)(0xF0 | (cp >> 18));
    sortie[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    sortie[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    sortie[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

static int est_suite(unsigned char o)
{
    return (o & 0xC0) == 0x80;
}

size_t utf8_sequence_valide(const unsigned char *s, size_t n)
{
    if (n == 0)
        return 0;
    unsigned char o = s[0];
    if (o < 0x80)
        return 1;
    size_t longueur;
    uint32_t cp, minimum;
    if (o >= 0xC2 && o <= 0xDF) {
        longueur = 2; cp = o & 0x1F; minimum = 0x80;
    } else if (o >= 0xE0 && o <= 0xEF) {
        longueur = 3; cp = o & 0x0F; minimum = 0x800;
    } else if (o >= 0xF0 && o <= 0xF4) {
        longueur = 4; cp = o & 0x07; minimum = 0x10000;
    } else {
        return 0;   /* 0x80–0xC1 (suite isolée ou forme trop longue) ou 0xF5–0xFF */
    }
    if (n < longueur)
        return 0;
    for (size_t i = 1; i < longueur; i++) {
        if (!est_suite(s[i]))
            return 0;
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    if (cp < minimum || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
        return 0;
    return longueur;
}

size_t utf8_couper(const char *s, size_t nb_points_max)
{
    const unsigned char *p = (const unsigned char *)s;
    size_t i = 0, points = 0;
    while (p[i] != '\0' && points < nb_points_max) {
        i++;
        while (p[i] != '\0' && est_suite(p[i]))
            i++;
        points++;
    }
    return i;
}

size_t utf8_compter_points(const char *s)
{
    size_t points = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p != '\0'; p++)
        if (!est_suite(*p))
            points++;
    return points;
}
