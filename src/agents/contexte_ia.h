/*
 * contexte_ia.h — ce que partagent les agents d'IA b (catégorie), c (événements) et le relecteur f
 * (cahier des charges §8, §9 cache_ia ; plan de la phase 4) : le client de llama-server, le cache
 * des réponses validées, le budget de temps de l'e-mail, et la demande gardée
 * prompt → cache → client → garde-fou, avec une nouvelle tentative.
 *
 * Aucune dépendance au stockage ni à l'orchestrateur : le cache est une interface (CacheIa) que
 * le stockage implémentera ; NULL veut dire « pas de cache ».
 *
 * Rien n'est écrit dans le journal ici (ni prompt, ni réponse, ni clé).
 */
#ifndef SUPMAIL_CONTEXTE_IA_H
#define SUPMAIL_CONTEXTE_IA_H

#include <stddef.h>
#include <stdint.h>

#include "agents/garde_fou.h"
#include "agents/prompt.h"
#include "ai_client/client_ia.h"
#include "security/rapport.h"
#include "util/arene.h"

/*
 * Cache IA (§9, table cache_ia). Clé : Prompt.cle_cache (64 chiffres hexadécimaux minuscules :
 * SHA-256 de l'agent, de la version du prompt, du modèle et des messages sans le délimiteur
 * tiré, voir prompt.h). Valeur : la réponse JSON telle que l'IA l'a donnée, rangée seulement
 * après avoir passé le garde-fou. Une valeur lue repasse quand même par le garde-fou (la base
 * peut avoir été modifiée, la liste des domaines permis ou la date de réception ont pu changer) :
 * rejetée, elle compte comme absente.
 *   lire   : SM_OK et *json (copie dans a, terminée par NUL) si la clé est connue ;
 *            SM_ERR_INTROUVABLE si elle ne l'est pas ; tout autre code compte comme une absence ;
 *   ecrire : range json sous la clé (remplace une valeur existante) ; un échec est ignoré.
 */
typedef struct {
    int  (*lire)(void *contexte, const char *cle, Arene *a, char **json);
    int  (*ecrire)(void *contexte, const char *cle, const char *json);
    void  *contexte;
} CacheIa;

/*
 * Budget de temps d'un e-mail, partagé par toutes ses demandes à l'IA (agents b et c, relectures
 * de f). Le cahier des charges veut 10 s au plus par appel (§8) et moins de 10 s par e-mail avec
 * l'IA (exigences non fonctionnelles) : chaque appel reçoit au plus le reste du budget (et au plus
 * la limite du client), puis sa durée (client_ia_duree_ms) en est retirée. En deçà de
 * BUDGET_IA_APPEL_MIN_MS, plus rien n'est demandé : la réponse n'aurait pas le temps d'arriver.
 * Une réponse du cache ne coûte rien.
 */
#define BUDGET_IA_EMAIL_MS      10000
#define BUDGET_IA_APPEL_MIN_MS  1000

typedef struct {
    uint32_t reste_ms;
} BudgetIa;

/* ms : budget de l'e-mail ; 0 → BUDGET_IA_EMAIL_MS. Accepte NULL. */
void budget_ia_init(BudgetIa *b, uint32_t ms);

/* Source d'un classement (colonne classifications.source). La décision F8 (e-mail signalé par la
 * sécurité → SUSPECT) a la source « regle » : le schéma n'a pas de valeur « securite ». */
typedef enum { SOURCE_REGLE, SOURCE_IA } SourceClassement;

/* "regle" ou "ia" ; "regle" pour une valeur hors de l'énumération. */
const char *source_classement_nom(SourceClassement s);

typedef struct {
    ClientIa          *client;           /* NULL : mode sans IA (ia_active = 0) */
    const char        *modele;           /* nom du modèle chargé (clé du cache) ; NULL → "" */
    const CacheIa     *cache;            /* NULL : pas de cache */
    const char *const *domaines_permis;  /* domaines que l'IA peut citer : ceux de l'école
                                            (ConfigExpediteur.domaines_confiance), jamais celui
                                            d'un expéditeur */
    size_t             nb_domaines;
    BudgetIa          *budget;           /* NULL : seule la limite de chaque appel (10 s) */
    SourceAleatoire    aleatoire;        /* NULL : pf_aleatoire_octets (autre chose : tests) */
} ContexteIa;

/* Issue d'une demande. */
typedef enum {
    IA_ISSUE_SANS_IA = 0,   /* rien d'utilisable : pas de client, serveur indisponible ou arrêté,
                               délai, statut HTTP, budget épuisé, prompt impossible (aléa du
                               système en panne, requête trop grosse) : mode sans IA */
    IA_ISSUE_ACCEPTEE,      /* une réponse (de l'IA ou du cache) a passé le garde-fou */
    IA_ISSUE_REJETEE        /* au moins une réponse rejetée par le garde-fou, et aucune acceptée */
} IssueIa;

typedef struct {
    IssueIa    issue;
    int        depuis_cache;    /* 1 : réponse acceptée lue dans le cache, sans appel */
    int        appels;          /* appels du client (requêtes de complétion tentées) */
    int        rejets;          /* réponses rejetées (garde-fou, enveloppe illisible, trop grosse) */
    GardeMotif motif;           /* motif du dernier rejet, GARDE_OK s'il n'y en a pas */
    IaCause    cause;           /* cause du dernier échec du client, IA_CAUSE_AUCUNE sinon */
    int        budget_epuise;   /* 1 : une demande n'a pas été faite faute de budget */
    char      *reponse;         /* réponse acceptée (arène), NULL sinon */
} DemandeIa;

/*
 * Garde-fou d'une demande : vérifie la réponse (n octets) et, si elle est acceptée, range le
 * résultat lu dans son contexte. SM_OK (acceptée), SM_ERR_FORMAT (rejetée, *motif rempli), ou un
 * autre code d'erreur (mémoire…), qui arrête la demande.
 */
typedef int (*GardeIa)(void *contexte, const char *reponse, size_t n, GardeMotif *motif);

#define IA_TENTATIVES_MAX 2   /* la demande, plus une nouvelle tentative après un rejet (§7.6) */

/*
 * Demande gardée à l'IA pour l'agent et l'entrée e :
 *   1. pas de client : IA_ISSUE_SANS_IA, rien d'autre (ni cache) ;
 *   2. le prompt est construit (prompt_construire_source, aléa de ctx) ; sa clé est cherchée dans
 *      le cache : une valeur acceptée par garde est rendue sans appel (même si le serveur est
 *      arrêté : c'est une réponse déjà validée du même modèle) ;
 *   3. au plus `tentatives` appels (1 à IA_TENTATIVES_MAX ; hors bornes : ramené dans les bornes),
 *      chacun avec un prompt neuf (nouveau délimiteur), le max_tokens de l'agent et le reste du
 *      budget. Une réponse rejetée par garde, une enveloppe illisible ou trop grosse comptent
 *      comme un rejet et donnent lieu à la tentative suivante ; un échec du client (connexion,
 *      délai, statut HTTP, serveur indisponible) arrête la demande ;
 *   4. une réponse acceptée est rangée dans le cache (copie exacte de ce que l'IA a rendu).
 * Issue : ACCEPTEE ; sinon REJETEE s'il y a eu au moins un rejet ; sinon SANS_IA.
 * SM_OK (même sans IA ou après des rejets : voir out->issue) ; SM_ERR_ARGUMENT (a, e, garde ou
 * out NULL, agent inconnu, entrée refusée par prompt_construire) ; SM_ERR_MEMOIRE ou une erreur
 * de garde (out->issue n'est alors pas ACCEPTEE). *out est toujours initialisé.
 */
int ia_demander(const ContexteIa *ctx, Arene *a, AgentIA agent, const PromptEntree *e,
                int tentatives, GardeIa garde, void *contexte_garde, DemandeIa *out);

/* Alerte ia_rejet (§7.6) : réponses de l'IA rejetées deux fois par le garde-fou. */
#define AGENT_COUCHE_GARDE_FOU "garde_fou"   /* couche des alertes ia_rejet */
#define AGENT_REGLE_IA_REJET   "ia_rejet"

/*
 * Ajoute à alertes (NULL : rien) l'alerte ia_rejet de l'agent : couche garde_fou, gravité
 * moyenne, détail « agent <nom> : <motif> » (garde_motif_nom), jamais un extrait de la réponse
 * (elle peut citer l'e-mail). SM_OK ou SM_ERR_MEMOIRE.
 */
int ia_alerte_rejet(ListeAlertes *alertes, AgentIA agent, GardeMotif motif);

#endif
