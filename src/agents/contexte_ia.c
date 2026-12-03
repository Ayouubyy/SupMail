/* contexte_ia.c — demande gardée à l'IA, cache et budget (voir contexte_ia.h). */
#include "agents/contexte_ia.h"
#include "util/chaine.h"
#include "util/erreurs.h"

#include <limits.h>
#include <string.h>

void budget_ia_init(BudgetIa *b, uint32_t ms)
{
    if (b != NULL)
        b->reste_ms = ms > 0 ? ms : BUDGET_IA_EMAIL_MS;
}

const char *source_classement_nom(SourceClassement s)
{
    return s == SOURCE_IA ? "ia" : "regle";
}

int ia_alerte_rejet(ListeAlertes *alertes, AgentIA agent, GardeMotif motif)
{
    if (alertes == NULL)
        return SM_OK;
    const char *nom = prompt_agent_nom(agent);
    return alertes_ajouter(alertes, AGENT_COUCHE_GARDE_FOU, AGENT_REGLE_IA_REJET, GRAV_MOYENNE,
                           "agent %s : %s", nom != NULL ? nom : "inconnu", garde_motif_nom(motif));
}

/* Réponse du cache pour cle, si elle existe et tient dans la taille d'une réponse. */
static char *cache_lire(const CacheIa *cache, const char *cle, Arene *a)
{
    if (cache == NULL || cache->lire == NULL)
        return NULL;
    char *json = NULL;
    if (cache->lire(cache->contexte, cle, a, &json) != SM_OK || json == NULL)
        return NULL;
    size_t n = 0;
    while (n <= GARDE_REPONSE_MAX && json[n] != '\0')
        n++;
    return n <= GARDE_REPONSE_MAX ? json : NULL;
}

static void cache_ecrire(const CacheIa *cache, const char *cle, const char *json)
{
    if (cache != NULL && cache->ecrire != NULL)
        (void)cache->ecrire(cache->contexte, cle, json);
}

/* Fin d'une demande sans réponse acceptée. */
static void finir_sans_reponse(DemandeIa *out)
{
    out->issue = out->rejets > 0 ? IA_ISSUE_REJETEE : IA_ISSUE_SANS_IA;
    out->reponse = NULL;
}

int ia_demander(const ContexteIa *ctx, Arene *a, AgentIA agent, const PromptEntree *e,
                int tentatives, GardeIa garde, void *contexte_garde, DemandeIa *out)
{
    if (out == NULL)
        return SM_ERR_ARGUMENT;
    memset(out, 0, sizeof *out);
    out->issue = IA_ISSUE_SANS_IA;
    out->motif = GARDE_OK;
    out->cause = IA_CAUSE_AUCUNE;
    if (a == NULL || e == NULL || garde == NULL || prompt_agent_nom(agent) == NULL)
        return SM_ERR_ARGUMENT;
    if (ctx == NULL || ctx->client == NULL)
        return SM_OK;   /* IA désactivée : ni appel, ni cache */
    if (tentatives < 1)
        tentatives = 1;
    if (tentatives > IA_TENTATIVES_MAX)
        tentatives = IA_TENTATIVES_MAX;

    Prompt p;
    int code = prompt_construire_source(a, agent, e, ctx->modele, ctx->aleatoire, &p);
    if (code == SM_ERR_ARGUMENT || code == SM_ERR_MEMOIRE)
        return code;
    if (code != SM_OK)
        return SM_OK;   /* aléa du système en panne ou délimiteur introuvable : sans IA */

    /* Cache : une réponse déjà validée, revérifiée. */
    char *json = cache_lire(ctx->cache, p.cle_cache, a);
    if (json != NULL) {
        GardeMotif motif = GARDE_OK;
        code = garde(contexte_garde, json, strlen(json), &motif);
        if (code == SM_OK) {
            out->issue = IA_ISSUE_ACCEPTEE;
            out->depuis_cache = 1;
            out->reponse = json;
            return SM_OK;
        }
        if (code != SM_ERR_FORMAT)
            return code;
        /* Rejetée : comme absente (ce n'est pas une réponse de l'IA, elle ne compte pas). */
    }

    Chaine contenu;
    chaine_init(&contenu);
    int resultat = SM_OK;
    for (int t = 0; t < tentatives; t++) {
        if (t > 0) {   /* nouvelle tentative : nouveau délimiteur */
            code = prompt_construire_source(a, agent, e, ctx->modele, ctx->aleatoire, &p);
            if (code == SM_ERR_MEMOIRE) {
                resultat = code;
                break;
            }
            if (code != SM_OK)
                break;
        }
        int limite = 0;
        if (ctx->budget != NULL) {
            if (ctx->budget->reste_ms < BUDGET_IA_APPEL_MIN_MS) {
                out->budget_epuise = 1;
                break;
            }
            limite = ctx->budget->reste_ms > (uint32_t)INT_MAX ? INT_MAX : (int)ctx->budget->reste_ms;
        }
        out->appels++;
        code = client_ia_completer_limite(ctx->client, p.systeme, p.utilisateur, p.schema, p.max_tokens,
                                          limite, &contenu);
        if (ctx->budget != NULL &&
            (code == SM_OK || code == SM_ERR_ES || code == SM_ERR_TAILLE || code == SM_ERR_FORMAT)) {
            uint64_t duree = client_ia_duree_ms(ctx->client);
            ctx->budget->reste_ms -= duree < ctx->budget->reste_ms ? (uint32_t)duree : ctx->budget->reste_ms;
        }
        if (code == SM_ERR_FORMAT || code == SM_ERR_TAILLE) {
            /* L'IA a répondu, mais rien de lisible : un rejet comme un autre. */
            out->rejets++;
            out->motif = code == SM_ERR_TAILLE ? GARDE_TAILLE : GARDE_JSON;
            out->cause = client_ia_cause(ctx->client);
            continue;
        }
        if (code == SM_ERR_MEMOIRE) {
            resultat = code;
            break;
        }
        if (code != SM_OK) {
            /* Connexion, délai, statut HTTP, serveur indisponible ; ou requête refusée (trop grosse). */
            out->cause = code == SM_ERR_ES ? client_ia_cause(ctx->client) : IA_CAUSE_AUCUNE;
            break;
        }
        GardeMotif motif = GARDE_OK;
        code = garde(contexte_garde, contenu.donnees, contenu.taille, &motif);
        if (code == SM_OK) {
            char *r = arene_strndup(a, contenu.donnees, contenu.taille);
            if (r == NULL) {
                resultat = SM_ERR_MEMOIRE;
                break;
            }
            cache_ecrire(ctx->cache, p.cle_cache, r);
            out->issue = IA_ISSUE_ACCEPTEE;
            out->reponse = r;
            chaine_liberer(&contenu);
            return SM_OK;
        }
        if (code != SM_ERR_FORMAT) {
            resultat = code;
            break;
        }
        out->rejets++;
        out->motif = motif;
    }
    chaine_liberer(&contenu);
    finir_sans_reponse(out);
    return resultat;
}
