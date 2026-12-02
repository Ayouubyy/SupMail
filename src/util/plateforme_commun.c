/* plateforme_commun.c — parties de la couche plateforme identiques sous Windows et Linux. */
#include "util/plateforme.h"
#include "util/erreurs.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(_WIN32)
#define SEPARATEUR '\\'
#else
#define SEPARATEUR '/'
#endif

static int est_separateur(char c)
{
    return c == '/' || c == '\\';
}

char *pf_joindre(const char *a, const char *b)
{
    size_t na = strlen(a), nb = strlen(b);
    int ajouter = na > 0 && !est_separateur(a[na - 1]);
    char *r = malloc(na + (size_t)ajouter + nb + 1);
    if (r == NULL)
        return NULL;
    memcpy(r, a, na);
    if (ajouter)
        r[na] = SEPARATEUR;
    memcpy(r + na + (size_t)ajouter, b, nb + 1);
    return r;
}

int pf_lire_fichier(const char *chemin, uint64_t taille_max, unsigned char **donnees, size_t *taille)
{
    *donnees = NULL;
    *taille = 0;
    uint64_t annoncee = 0;
    if (pf_taille_fichier(chemin, &annoncee) != SM_OK)
        return SM_ERR_ES;
    if (annoncee > taille_max)
        return SM_ERR_TAILLE;

    FILE *f = pf_fopen(chemin, "rb");
    if (f == NULL)
        return SM_ERR_ES;
    /* Le fichier peut grandir entre la mesure et la lecture : on lit au plus taille_max + 1. */
    size_t capacite = (size_t)annoncee + 1;
    unsigned char *tampon = malloc(capacite + 1);
    if (tampon == NULL) {
        fclose(f);
        return SM_ERR_MEMOIRE;
    }
    size_t lu = 0;
    for (;;) {
        if (lu == capacite) {
            if (lu > taille_max) {
                free(tampon);
                fclose(f);
                return SM_ERR_TAILLE;
            }
            size_t nouvelle = capacite * 2 > taille_max + 1 ? (size_t)taille_max + 1 : capacite * 2;
            unsigned char *p = realloc(tampon, nouvelle + 1);
            if (p == NULL) {
                free(tampon);
                fclose(f);
                return SM_ERR_MEMOIRE;
            }
            tampon = p;
            capacite = nouvelle;
        }
        size_t n = fread(tampon + lu, 1, capacite - lu, f);
        lu += n;
        if (n == 0)
            break;
    }
    int erreur = ferror(f);
    fclose(f);
    if (erreur) {
        free(tampon);
        return SM_ERR_ES;
    }
    if (lu > taille_max) {
        free(tampon);
        return SM_ERR_TAILLE;
    }
    tampon[lu] = '\0';
    *donnees = tampon;
    *taille = lu;
    return SM_OK;
}

int pf_ecrire_fichier(const char *chemin, const void *donnees, size_t n)
{
    FILE *f = pf_fopen(chemin, "wb");
    if (f == NULL)
        return SM_ERR_ES;
    size_t ecrit = n == 0 ? 0 : fwrite(donnees, 1, n, f);
    int ok = ecrit == n;
    if (fclose(f) != 0)
        ok = 0;
    return ok ? SM_OK : SM_ERR_ES;
}

int pf_copier_fichier_prefixe(const char *source, const char *dest, const void *prefixe, size_t n)
{
    FILE *in = pf_fopen(source, "rb");
    if (in == NULL)
        return SM_ERR_ES;
    /* "x" (C11) : échoue si dest existe déjà, sans fenêtre entre la vérification et la création. */
    FILE *out = pf_fopen(dest, "wbx");
    if (out == NULL) {
        fclose(in);
        return SM_ERR_ES;
    }
    int ok = n == 0 || fwrite(prefixe, 1, n, out) == n;
    char tampon[65536];
    size_t lu;
    while (ok && (lu = fread(tampon, 1, sizeof tampon, in)) > 0)
        ok = fwrite(tampon, 1, lu, out) == lu;
    if (ferror(in))
        ok = 0;
    fclose(in);
    if (fclose(out) != 0)
        ok = 0;
    if (!ok)
        pf_supprimer(dest);
    return ok ? SM_OK : SM_ERR_ES;
}

int64_t pf_maintenant(void)
{
    return (int64_t)time(NULL);
}
