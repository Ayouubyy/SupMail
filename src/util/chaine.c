/* chaine.c — tampon d'octets extensible (voir chaine.h). */
#include "util/chaine.h"
#include "util/erreurs.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Chaîne vide partagée : donnees n'est jamais NULL, même avant le premier ajout. */
static char VIDE[1] = "";

void chaine_init(Chaine *c)
{
    c->donnees = VIDE;
    c->taille = 0;
    c->capacite = 0;
    c->echec = 0;
}

/* Garantit la place pour n octets de plus (et le NUL final). */
static int reserver(Chaine *c, size_t n)
{
    if (c->echec)
        return SM_ERR_MEMOIRE;
    if (n > SIZE_MAX - c->taille - 1) {
        c->echec = 1;
        return SM_ERR_MEMOIRE;
    }
    size_t besoin = c->taille + n + 1;
    if (besoin <= c->capacite)
        return SM_OK;
    size_t nouvelle = c->capacite < 64 ? 64 : c->capacite;
    while (nouvelle < besoin)
        nouvelle = nouvelle > SIZE_MAX / 2 ? besoin : nouvelle * 2;
    char *p = realloc(c->capacite == 0 ? NULL : c->donnees, nouvelle);
    if (p == NULL) {
        c->echec = 1;
        return SM_ERR_MEMOIRE;
    }
    if (c->capacite == 0)
        p[0] = '\0';
    c->donnees = p;
    c->capacite = nouvelle;
    return SM_OK;
}

int chaine_ajouter(Chaine *c, const void *octets, size_t n)
{
    if (reserver(c, n) != SM_OK)
        return SM_ERR_MEMOIRE;
    if (n > 0)
        memcpy(c->donnees + c->taille, octets, n);
    c->taille += n;
    c->donnees[c->taille] = '\0';
    return SM_OK;
}

int chaine_ajouter_texte(Chaine *c, const char *s)
{
    return chaine_ajouter(c, s, strlen(s));
}

int chaine_ajouter_octet(Chaine *c, unsigned char o)
{
    return chaine_ajouter(c, &o, 1);
}

int chaine_printf(Chaine *c, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(NULL, 0, fmt, args);
    va_end(args);
    if (n < 0) {
        c->echec = 1;
        return SM_ERR_MEMOIRE;
    }
    if (reserver(c, (size_t)n) != SM_OK)
        return SM_ERR_MEMOIRE;
    va_start(args, fmt);
    vsnprintf(c->donnees + c->taille, (size_t)n + 1, fmt, args);
    va_end(args);
    c->taille += (size_t)n;
    return SM_OK;
}

char *chaine_vers_arene(const Chaine *c, Arene *a)
{
    return arene_strndup(a, c->donnees, c->taille);
}

void chaine_vider(Chaine *c)
{
    c->taille = 0;
    if (c->capacite > 0)
        c->donnees[0] = '\0';
}

void chaine_liberer(Chaine *c)
{
    if (c->capacite > 0)
        free(c->donnees);
    chaine_init(c);
}
