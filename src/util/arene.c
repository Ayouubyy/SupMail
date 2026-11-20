/* arene.c — allocateur par arène (voir arene.h). */
#include "util/arene.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define TAILLE_BLOC_DEFAUT 65536u
#define ALIGNEMENT _Alignof(max_align_t)

/* Un bloc : en-tête suivi de ses données. */
typedef struct Bloc {
    struct Bloc *suivant;
    size_t       capacite;   /* octets de données disponibles après l'en-tête */
    size_t       utilise;
    max_align_t  donnees[];  /* aligné sur max_align_t */
} Bloc;

struct Arene {
    Bloc  *courant;      /* bloc dans lequel on distribue */
    Bloc  *dedies;       /* blocs créés pour les grosses demandes */
    size_t taille_bloc;
};

static Bloc *bloc_creer(size_t capacite)
{
    if (capacite > SIZE_MAX - sizeof(Bloc))
        return NULL;
    Bloc *b = malloc(sizeof(Bloc) + capacite);
    if (b == NULL)
        return NULL;
    b->suivant = NULL;
    b->capacite = capacite;
    b->utilise = 0;
    return b;
}

Arene *arene_creer(size_t taille_bloc)
{
    Arene *a = malloc(sizeof *a);
    if (a == NULL)
        return NULL;
    a->taille_bloc = taille_bloc == 0 ? TAILLE_BLOC_DEFAUT : taille_bloc;
    a->courant = NULL;
    a->dedies = NULL;
    return a;
}

/* Arrondit n au multiple supérieur de l'alignement ; 0 si débordement. */
static size_t arrondir(size_t n)
{
    if (n > SIZE_MAX - (ALIGNEMENT - 1))
        return 0;
    return (n + ALIGNEMENT - 1) / ALIGNEMENT * ALIGNEMENT;
}

void *arene_alloc(Arene *a, size_t taille)
{
    if (a == NULL)
        return NULL;
    size_t n = arrondir(taille == 0 ? 1 : taille);
    if (n == 0)
        return NULL;

    /* Grosse demande (plus d'un quart de bloc) : bloc dédié. */
    if (n > a->taille_bloc / 4) {
        Bloc *b = bloc_creer(n);
        if (b == NULL)
            return NULL;
        b->utilise = n;
        b->suivant = a->dedies;
        a->dedies = b;
        memset(b->donnees, 0, n);
        return b->donnees;
    }

    if (a->courant == NULL || a->courant->capacite - a->courant->utilise < n) {
        Bloc *b = bloc_creer(arrondir(a->taille_bloc));
        if (b == NULL)
            return NULL;
        b->suivant = a->courant;
        a->courant = b;
    }
    unsigned char *p = (unsigned char *)a->courant->donnees + a->courant->utilise;
    a->courant->utilise += n;
    memset(p, 0, n);
    return p;
}

void *arene_alloc_tableau(Arene *a, size_t nb, size_t taille)
{
    if (taille != 0 && nb > SIZE_MAX / taille)
        return NULL;
    return arene_alloc(a, nb * taille);
}

char *arene_strndup(Arene *a, const char *s, size_t n)
{
    if (s == NULL || n == SIZE_MAX)
        return NULL;
    char *copie = arene_alloc(a, n + 1);
    if (copie == NULL)
        return NULL;
    memcpy(copie, s, n);
    copie[n] = '\0';
    return copie;
}

char *arene_strdup(Arene *a, const char *s)
{
    if (s == NULL)
        return NULL;
    return arene_strndup(a, s, strlen(s));
}

static void liberer_chaine_de_blocs(Bloc *b)
{
    while (b != NULL) {
        Bloc *suivant = b->suivant;
        free(b);
        b = suivant;
    }
}

void arene_liberer(Arene *a)
{
    if (a == NULL)
        return;
    liberer_chaine_de_blocs(a->courant);
    liberer_chaine_de_blocs(a->dedies);
    free(a);
}
