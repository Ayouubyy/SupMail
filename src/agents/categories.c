/* categories.c — noms et libellés des catégories (voir categories.h). */
#include "agents/categories.h"
#include "util/erreurs.h"

#include <string.h>

static const char *const NOMS[CAT_NB] = {
    "COURS", "DEVOIR", "EXAMEN", "ADMINISTRATION", "CLUB", "EVENEMENT",
    "OPPORTUNITE", "PERSONNEL", "PUBLICITE", "SUSPECT", "INCONNU"
};

static const char *const LIBELLES[CAT_NB] = {
    "COURS", "DEVOIR", "EXAMEN", "ADMINISTRATION", "CLUB", "\xC3\x89V\xC3\x89NEMENT",
    "OPPORTUNIT\xC3\x89", "PERSONNEL", "PUBLICIT\xC3\x89", "SUSPECT", "INCONNU"
};

int categorie_valide(int c)
{
    return c >= 0 && c < CAT_NB;
}

const char *categorie_nom(Categorie c)
{
    return categorie_valide((int)c) ? NOMS[c] : NOMS[CAT_INCONNU];
}

const char *categorie_libelle(Categorie c)
{
    return categorie_valide((int)c) ? LIBELLES[c] : LIBELLES[CAT_INCONNU];
}

/* Égalité de deux chaînes, casse ASCII ignorée. */
static int egal_sans_casse(const char *a, const char *b)
{
    for (;; a++, b++) {
        unsigned char x = (unsigned char)*a, y = (unsigned char)*b;
        if (x >= 'a' && x <= 'z')
            x = (unsigned char)(x - 'a' + 'A');
        if (y >= 'a' && y <= 'z')
            y = (unsigned char)(y - 'a' + 'A');
        if (x != y)
            return 0;
        if (x == '\0')
            return 1;
    }
}

int categorie_depuis_nom(const char *nom, Categorie *c)
{
    if (nom == NULL || c == NULL)
        return SM_ERR_ARGUMENT;
    for (int i = 0; i < CAT_NB; i++) {
        if (egal_sans_casse(nom, NOMS[i]) || strcmp(nom, LIBELLES[i]) == 0) {
            *c = (Categorie)i;
            return SM_OK;
        }
    }
    return SM_ERR_ARGUMENT;
}
