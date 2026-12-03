/* rapport.c — alertes des couches de sécurité (voir rapport.h). */
#include "security/rapport.h"
#include "util/erreurs.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

void alertes_init(ListeAlertes *l)
{
    l->liste = NULL;
    l->nb = 0;
    l->cap = 0;
}

int alertes_ajouter(ListeAlertes *l, const char *couche, const char *regle, Gravite g,
                    const char *fmt, ...)
{
    if (l->nb == l->cap) {
        size_t cap = l->cap == 0 ? 8 : l->cap * 2;
        AlerteSecu *t = realloc(l->liste, cap * sizeof *t);
        if (t == NULL)
            return SM_ERR_MEMOIRE;
        l->liste = t;
        l->cap = cap;
    }
    AlerteSecu *a = &l->liste[l->nb];
    a->couche = couche;
    a->regle = regle;
    a->gravite = g;
    va_list args;
    va_start(args, fmt);
    vsnprintf(a->detail, sizeof a->detail, fmt, args);
    va_end(args);
    l->nb++;
    return SM_OK;
}

Gravite alertes_max(const ListeAlertes *l)
{
    Gravite max = 0;
    for (size_t i = 0; i < l->nb; i++)
        if (l->liste[i].gravite > max)
            max = l->liste[i].gravite;
    return max;
}

void alertes_liberer(ListeAlertes *l)
{
    free(l->liste);
    alertes_init(l);
}

const char *gravite_texte(Gravite g)
{
    switch (g) {
    case GRAV_HAUTE:   return "haute";
    case GRAV_MOYENNE: return "moyenne";
    default:           return "basse";
    }
}
