/* banc_ia.c — banc de test des agents d'IA (voir banc_ia.h). */
#include "web/inclure_mongoose.h"

#include "banc_ia.h"
#include "mini_test.h"
#include "util/erreurs.h"

#include <stdlib.h>
#include <string.h>

static const char *const DOMAINES[] = { "supcom.tn" };

int banc_ia_ouvrir(BancIa *b, int delai_ms)
{
    memset(b, 0, sizeof *b);
    b->boucle = malloc(sizeof *b->boucle);
    b->a = arene_creer(0);
    VERIFIER(b->boucle != NULL && b->a != NULL);
    if (b->boucle == NULL || b->a == NULL) {
        free(b->boucle);
        arene_liberer(b->a);
        b->boucle = NULL;
        b->a = NULL;
        return 0;
    }
    mongoose_rendre_muet();
    mg_mgr_init(b->boucle);
    int code = faux_llama_demarrer(&b->f, b->boucle);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (code == SM_OK) {
        code = client_ia_creer(&b->c, faux_llama_url(b->f), b->boucle, delai_ms);
        VERIFIER_EGAL_ENTIER(code, SM_OK);
    }
    if (code != SM_OK) {
        banc_ia_fermer(b);
        return 0;
    }
    b->ctx.client = b->c;
    b->ctx.modele = "faux-modele";
    b->ctx.domaines_permis = DOMAINES;
    b->ctx.nb_domaines = 1;
    b->ctx.aleatoire = banc_ia_aleatoire;
    banc_ia_aleatoire_zero();
    return 1;
}

void banc_ia_fermer(BancIa *b)
{
    client_ia_liberer(b->c);
    faux_llama_arreter(b->f);
    if (b->boucle != NULL)
        mg_mgr_free(b->boucle);
    free(b->boucle);
    arene_liberer(b->a);
    memset(b, 0, sizeof *b);
}

void banc_ia_arreter_serveur(BancIa *b)
{
    faux_llama_arreter(b->f);
    b->f = NULL;
}

void banc_ia_repondre(BancIa *b, const char *json)
{
    VERIFIER_EGAL_ENTIER(faux_llama_programmer_contenu(b->f, json), SM_OK);
}

/* ---- Aléa ---- */

static unsigned long compteur;

void banc_ia_aleatoire_zero(void)
{
    compteur = 0;
}

int banc_ia_aleatoire(void *tampon, size_t n)
{
    unsigned char *t = tampon;
    compteur++;
    for (size_t i = 0; i < n; i++)
        t[i] = (unsigned char)(i + 3 >= n ? (compteur >> (8 * (n - 1 - i))) & 0xFF : 0);
    return SM_OK;
}

int banc_ia_aleatoire_panne(void *tampon, size_t n)
{
    (void)tampon;
    (void)n;
    return SM_ERR_ES;
}

/* ---- Cache ---- */

static char *dupliquer(const char *s)
{
    size_t n = strlen(s);
    char *c = malloc(n + 1);
    if (c != NULL)
        memcpy(c, s, n + 1);
    return c;
}

static int indice(const BancCache *k, const char *cle)
{
    for (size_t i = 0; i < k->nb; i++)
        if (strcmp(k->cles[i], cle) == 0)
            return (int)i;
    return -1;
}

static int cache_lire(void *contexte, const char *cle, Arene *a, char **json)
{
    BancCache *k = contexte;
    k->lectures++;
    int i = indice(k, cle);
    if (i < 0)
        return SM_ERR_INTROUVABLE;
    *json = arene_strdup(a, k->valeurs[i]);
    return *json != NULL ? SM_OK : SM_ERR_MEMOIRE;
}

static int cache_ecrire(void *contexte, const char *cle, const char *json)
{
    BancCache *k = contexte;
    k->ecritures++;
    banc_cache_poser(k, cle, json);
    return SM_OK;
}

void banc_cache_init(BancCache *k, CacheIa *interface)
{
    memset(k, 0, sizeof *k);
    interface->lire = cache_lire;
    interface->ecrire = cache_ecrire;
    interface->contexte = k;
}

void banc_cache_liberer(BancCache *k)
{
    for (size_t i = 0; i < k->nb; i++) {
        free(k->cles[i]);
        free(k->valeurs[i]);
    }
    memset(k, 0, sizeof *k);
}

const char *banc_cache_valeur(const BancCache *k, const char *cle)
{
    int i = indice(k, cle);
    return i < 0 ? NULL : k->valeurs[i];
}

void banc_cache_poser(BancCache *k, const char *cle, const char *valeur)
{
    int i = indice(k, cle);
    if (i >= 0) {
        char *v = dupliquer(valeur);
        if (v != NULL) {
            free(k->valeurs[i]);
            k->valeurs[i] = v;
        }
        return;
    }
    if (k->nb >= BANC_CACHE_MAX)
        return;
    k->cles[k->nb] = dupliquer(cle);
    k->valeurs[k->nb] = dupliquer(valeur);
    if (k->cles[k->nb] == NULL || k->valeurs[k->nb] == NULL) {
        free(k->cles[k->nb]);
        free(k->valeurs[k->nb]);
        return;
    }
    k->nb++;
}
