/*
 * banc_ia.h — banc de test des agents d'IA (b, c, f) : une boucle d'événements mongoose, un faux
 * llama-server (faux_llama.h) et un client branché dessus, un cache en mémoire et une source
 * d'aléa prévisible (délimiteurs 000001, 000002…).
 */
#ifndef BANC_IA_H
#define BANC_IA_H

#include <stddef.h>

#include "faux_llama.h"
#include "agents/contexte_ia.h"
#include "ai_client/client_ia.h"
#include "util/arene.h"

/* Limite des appels qui attendent une réponse : large, pour rester juste sous Valgrind. */
#define BANC_IA_DELAI 5000

typedef struct {
    struct mg_mgr *boucle;
    FauxLlama     *f;        /* NULL après banc_ia_arreter_serveur */
    ClientIa      *c;
    Arene         *a;
    ContexteIa     ctx;      /* client, cache du banc, domaine supcom.tn, aléa prévisible */
} BancIa;

/* Ouvre le banc (limite des appels delai_ms). 1 si tout va bien, 0 sinon (déjà signalé). */
int  banc_ia_ouvrir(BancIa *b, int delai_ms);
void banc_ia_fermer(BancIa *b);

/* Arrête le faux serveur : son port refuse ensuite les connexions (serveur IA arrêté). */
void banc_ia_arreter_serveur(BancIa *b);

/* Programme une réponse de complétion dont le contenu est json. */
void banc_ia_repondre(BancIa *b, const char *json);

/* ---- Source d'aléa prévisible : chaque tirage de 3 octets donne 000001, 000002… ---- */
void banc_ia_aleatoire_zero(void);
int  banc_ia_aleatoire(void *tampon, size_t n);
int  banc_ia_aleatoire_panne(void *tampon, size_t n);   /* toujours SM_ERR_ES */

/* ---- Cache en mémoire (CacheIa) ---- */
#define BANC_CACHE_MAX 16
typedef struct {
    char  *cles[BANC_CACHE_MAX];
    char  *valeurs[BANC_CACHE_MAX];
    size_t nb;
    int    lectures, ecritures;
} BancCache;

void        banc_cache_init(BancCache *k, CacheIa *interface);
void        banc_cache_liberer(BancCache *k);
const char *banc_cache_valeur(const BancCache *k, const char *cle);   /* NULL si absente */
void        banc_cache_poser(BancCache *k, const char *cle, const char *valeur);

#endif
