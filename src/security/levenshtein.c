/* levenshtein.c — distance d'édition bornée (voir levenshtein.h). */
#include "security/levenshtein.h"

/* Longueur de s plafonnée à LEVENSHTEIN_MAX, sans lire au-delà. */
static size_t longueur_plafonnee(const char *s)
{
    size_t n = 0;
    if (s != NULL)
        while (n < LEVENSHTEIN_MAX && s[n] != '\0')
            n++;
    return n;
}

size_t levenshtein(const char *a, const char *b)
{
    size_t na = longueur_plafonnee(a);
    size_t nb = longueur_plafonnee(b);
    if (na == 0)
        return nb;
    if (nb == 0)
        return na;

    /* Programmation dynamique classique, en ne gardant que la ligne précédente et la ligne
     * courante : prec[j] = distance entre les i premiers octets de a et les j premiers de b. */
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
