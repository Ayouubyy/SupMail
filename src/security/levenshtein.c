/* levenshtein.c — distance d'édition bornée (voir levenshtein.h). */
#include "security/levenshtein.h"
#include "util/utf8.h"

#include <stdint.h>

/* Valeur donnée à un octet invalide : au-delà de U+10FFFF, donc distincte de tout point de code. */
#define OCTET_INVALIDE 0x110000u

/* Programmation dynamique classique sur deux suites d'au plus LEVENSHTEIN_MAX unités, en ne gardant
 * que la ligne précédente et la ligne courante : prec[j] = distance entre les i premières unités
 * de a et les j premières de b. */
static size_t distance(const uint32_t *a, size_t na, const uint32_t *b, size_t nb)
{
    if (na == 0)
        return nb;
    if (nb == 0)
        return na;
    size_t ligne1[LEVENSHTEIN_MAX + 1], ligne2[LEVENSHTEIN_MAX + 1];
    size_t *prec = ligne1, *cour = ligne2;
    for (size_t j = 0; j <= nb; j++)
        prec[j] = j;
    for (size_t i = 1; i <= na; i++) {
        cour[0] = i;
        for (size_t j = 1; j <= nb; j++) {
            size_t cout = (a[i - 1] == b[j - 1]) ? 0 : 1;
            size_t d = prec[j - 1] + cout;     /* substitution (ou rien) */
            if (prec[j] + 1 < d)
                d = prec[j] + 1;               /* suppression dans a */
            if (cour[j - 1] + 1 < d)
                d = cour[j - 1] + 1;           /* insertion dans a */
            cour[j] = d;
        }
        size_t *t = prec;
        prec = cour;
        cour = t;
    }
    return prec[nb];
}

/* Octets de s dans u (au plus LEVENSHTEIN_MAX), sans lire au-delà. Renvoie leur nombre. */
static size_t lire_octets(const char *s, uint32_t u[LEVENSHTEIN_MAX])
{
    size_t n = 0;
    if (s != NULL)
        while (n < LEVENSHTEIN_MAX && s[n] != '\0') {
            u[n] = (unsigned char)s[n];
            n++;
        }
    return n;
}

/* Points de code de s dans u (au plus LEVENSHTEIN_MAX). Renvoie leur nombre. Une séquence n'est
 * jamais lue au-delà du NUL final : utf8_sequence_valide refuse un octet de suite nul. */
static size_t lire_points(const char *s, uint32_t u[LEVENSHTEIN_MAX])
{
    size_t n = 0;
    if (s == NULL)
        return 0;
    const unsigned char *p = (const unsigned char *)s;
    while (n < LEVENSHTEIN_MAX && *p != '\0') {
        size_t reste = (p[1] == 0) ? 1 : (p[2] == 0) ? 2 : (p[3] == 0) ? 3 : 4;
        size_t lg = utf8_sequence_valide(p, reste);
        if (lg == 0) {
            u[n++] = OCTET_INVALIDE + *p;
            p++;
            continue;
        }
        uint32_t cp = (lg == 1) ? p[0] : (uint32_t)(p[0] & (lg == 2 ? 0x1Fu : lg == 3 ? 0x0Fu : 0x07u));
        for (size_t k = 1; k < lg; k++)
            cp = (cp << 6) | (p[k] & 0x3Fu);
        u[n++] = cp;
        p += lg;
    }
    return n;
}

size_t levenshtein(const char *a, const char *b)
{
    uint32_t ua[LEVENSHTEIN_MAX], ub[LEVENSHTEIN_MAX];
    size_t na = lire_octets(a, ua);
    size_t nb = lire_octets(b, ub);
    return distance(ua, na, ub, nb);
}

size_t levenshtein_utf8(const char *a, const char *b)
{
    uint32_t ua[LEVENSHTEIN_MAX], ub[LEVENSHTEIN_MAX];
    size_t na = lire_points(a, ua);
    size_t nb = lire_points(b, ub);
    return distance(ua, na, ub, nb);
}
