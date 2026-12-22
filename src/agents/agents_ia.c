/* agents_ia.c — les agents de la phase 4 branchés sur l'orchestrateur (voir agents_ia.h). */
#include "agents/agents_ia.h"
#include "agents/agent_categorie.h"
#include "agents/agent_evenements.h"
#include "agents/contexte_ia.h"
#include "agents/decision.h"
#include "agents/relecteur.h"
#include "agents/sentinelle.h"
#include "ai_client/client_ia.h"
#include "security/expediteur.h"
#include "util/erreurs.h"
#include "util/journal.h"

#include <stdlib.h>
#include <string.h>

struct AgentsIa {
    Stockage        *stockage;
    struct mg_mgr   *boucle;
    int              sans_ia;      /* --sans-ia */
    int              ia_seule;     /* agents_ia_ia_seule : agent b sans l'avis des règles */
    int              active;       /* réglage ia_active */
    ClientIa        *client;       /* NULL : pas encore créé, ou adresse refusée */
    char            *url;          /* adresse du client (malloc) */
    char            *url_refusee;  /* dernière adresse refusée (malloc), signalée une fois */
    ConfigExpediteur expediteur;   /* domaines de confiance : liens permis à l'IA */
    CacheIa          cache;
    BudgetIa         budget;       /* de l'e-mail en cours */
    ContexteIa       ctx;          /* client NULL : sans IA */
    ModeIa           mode;
    CrochetsAgents   crochets;
};

/* ---- Cache de l'IA (§9 cache_ia) ---- */

static int cache_lire(void *contexte, const char *cle, Arene *a, char **json)
{
    return stockage_cache_ia_lire(contexte, cle, a, json);
}

static int cache_ecrire(void *contexte, const char *cle, const char *json)
{
    return stockage_cache_ia_ecrire(contexte, cle, json);
}

/* ---- Réglages ---- */

static char *copier(const char *s)
{
    size_t n = strlen(s) + 1;
    char *c = malloc(n);
    if (c != NULL)
        memcpy(c, s, n);
    return c;
}

/* "0", blancs autour permis. */
static int vaut_zero(const char *v)
{
    while (*v == ' ' || *v == '\t')
        v++;
    if (*v++ != '0')
        return 0;
    while (*v == ' ' || *v == '\t' || *v == '\r' || *v == '\n')
        v++;
    return *v == '\0';
}

/* Client pour l'adresse url (le même si elle n'a pas changé). */
static int changer_url(AgentsIa *x, const char *url)
{
    if ((x->url != NULL && strcmp(x->url, url) == 0)
        || (x->url_refusee != NULL && strcmp(x->url_refusee, url) == 0))
        return SM_OK;
    char *copie = copier(url);
    if (copie == NULL)
        return SM_ERR_MEMOIRE;
    ClientIa *c = NULL;
    int code = client_ia_creer(&c, url, x->boucle, 0);
    if (code == SM_ERR_MEMOIRE) {
        free(copie);
        return code;
    }
    client_ia_liberer(x->client);
    free(x->url);
    free(x->url_refusee);
    x->client = c;
    x->url = code == SM_OK ? copie : NULL;
    x->url_refusee = code == SM_OK ? NULL : copie;
    if (code != SM_OK)   /* la valeur n'est pas écrite : le journal ne garde que la cause */
        journal_ecrire(J_AVERT, "IA locale : r\xC3\xA9glage ia_url refus\xC3\xA9 (seules http://127.x.y.z "
                                "et http://localhost sont admises), mode sans IA");
    return SM_OK;
}

int agents_ia_reglages(AgentsIa *x, Arene *a)
{
    if (x == NULL || a == NULL)
        return SM_ERR_ARGUMENT;
    if (x->sans_ia)
        return SM_OK;
    char *active = NULL, *url = NULL;
    int code = stockage_lire_reglage(x->stockage, AGENTS_IA_REGLAGE_ACTIVE, a, &active);
    if (code == SM_OK || code == SM_ERR_INTROUVABLE)
        code = stockage_lire_reglage(x->stockage, AGENTS_IA_REGLAGE_URL, a, &url);
    if (code != SM_OK && code != SM_ERR_INTROUVABLE)
        return code;
    x->active = active == NULL || !vaut_zero(active);
    code = changer_url(x, url != NULL && url[0] != '\0' ? url : CLIENT_IA_URL_DEFAUT);
    x->ctx.client = x->active ? x->client : NULL;
    return code;
}

/* ---- Entrée des agents ---- */

/* L'e-mail tel que le prompt le montre : objet, noms de pièces et texte masqués (§7.5), le texte
 * étant l'extrait enregistré (coupé comme dans le prompt) : les titres et lieux des dates du texte,
 * enregistrés, n'en montrent pas plus que lui. Avec exemples (agent b, IA là), les dernières
 * corrections de l'étudiant (F17). */
static int preparer_entree(AgentsIa *x, Arene *a, const EntreeAgents *en, int exemples,
                           PromptEntree *pe)
{
    const RapportSecurite *rs = en->securite;
    memset(pe, 0, sizeof *pe);
    pe->objet = rs->objet_masque;
    pe->domaine = en->email->domaine;
    pe->noms_pieces = (const char *const *)rs->noms_masques;
    pe->nb_pieces = rs->noms_masques != NULL ? rs->texte.nb_pieces : 0;
    pe->texte = rs->extrait;
    pe->date_envoi = en->email->date_envoi;
    if (!exemples || x->ctx.client == NULL)
        return SM_OK;
    CorrectionRecente *c = NULL;
    size_t nb = 0;
    int code = stockage_corrections_recentes(x->stockage, PROMPT_EXEMPLES_MAX, a, &c, &nb);
    if (code != SM_OK || nb == 0)
        return code;
    PromptExemple *ex = arene_alloc_tableau(a, nb, sizeof *ex);
    if (ex == NULL)
        return SM_ERR_MEMOIRE;
    for (size_t i = 0; i < nb; i++) {
        ex[i].objet = c[i].objet_masque;
        ex[i].categorie = c[i].nouvelle;
    }
    pe->exemples = ex;
    pe->nb_exemples = nb;
    return SM_OK;
}

/* ---- Crochets ---- */

static int crochet_sentinelle(void *contexte, RapportSecurite *rs, SentinelleRelancer relancer,
                              void *contexte_relance)
{
    (void)contexte;
    ResultatSentinelle r;
    return sentinelle_controler(rs, relancer, contexte_relance, &r);
}

/* Agents b et f, puis les règles de décision du §8. */
static int crochet_classer(void *contexte, Arene *a, const EntreeAgents *en, Classification *cl,
                           const char **source)
{
    AgentsIa *x = contexte;
    int code = agents_ia_reglages(x, a);
    if (code != SM_OK)
        return code;
    budget_ia_init(&x->budget, 0);
    mode_ia_observer(&x->mode, &x->ctx);
    if (strcmp(en->securite->statut, "quarantaine") == 0) {   /* rien de lui ne part à l'IA */
        if (x->ia_seule) {   /* l'IA n'a rien dit : INCONNU, pas l'avis des règles */
            memset(cl, 0, sizeof *cl);
            cl->categorie = CAT_INCONNU;
            *source = source_classement_nom(SOURCE_REGLE);
        }
        return SM_OK;
    }
    PromptEntree pe;
    ResultatCategorie b;
    ResultatRelecteur f;
    Decision d;
    code = preparer_entree(x, a, en, 1, &pe);
    if (code == SM_OK && x->ia_seule) {
        Classification aucun;
        memset(&aucun, 0, sizeof aucun);
        aucun.categorie = CAT_INCONNU;
        code = agent_categorie(&x->ctx, a, &pe, &aucun, 0, en->alertes, &b);
        *cl = code == SM_OK && b.source == SOURCE_IA ? b.classification : aucun;
        *source = source_classement_nom(code == SM_OK ? b.source : SOURCE_REGLE);
        return code;
    }
    if (code == SM_OK)
        code = agent_categorie(&x->ctx, a, &pe, en->avis_regles, 0, en->alertes, &b);
    if (code == SM_OK)
        code = relecteur_relire(&x->ctx, a, &pe, en->avis_regles, en->tres_sure, en->reception, &b,
                                NULL, &f);
    if (code == SM_OK)
        code = decision_classer(en->avis_regles, en->tres_sure, &b, 0, f.note, &d);
    if (code != SM_OK)
        return code;
    *cl = d.classification;
    *source = source_classement_nom(d.source);
    return SM_OK;
}

/* Agent c, puis f ; sans IA pour un e-mail SUSPECT (ses événements seront retenus). */
static int crochet_evenements(void *contexte, Arene *a, const EntreeAgents *en,
                              EnregistrementEvenement **evts, size_t *nb)
{
    AgentsIa *x = contexte;
    ContexteIa ctx = x->ctx;
    if (en->suspect)
        ctx.client = NULL;
    else
        mode_ia_observer(&x->mode, &x->ctx);
    PromptEntree pe;
    ResultatRelecteur f;
    ResultatEvenements *r = arene_alloc(a, sizeof *r);
    int code = r != NULL ? preparer_entree(x, a, en, 0, &pe) : SM_ERR_MEMOIRE;
    if (code == SM_OK)
        code = agent_evenements(&ctx, a, &pe, en->reception, 0, en->alertes, r);
    if (code == SM_OK)
        code = relecteur_relire(&ctx, a, &pe, en->avis_regles, en->tres_sure, en->reception, NULL, r,
                                &f);
    if (code != SM_OK || r->nb == 0)
        return code;
    EnregistrementEvenement *t = arene_alloc_tableau(a, r->nb, sizeof *t);
    if (t == NULL)
        return SM_ERR_MEMOIRE;
    memset(t, 0, r->nb * sizeof *t);
    for (size_t i = 0; i < r->nb; i++) {
        const EvenementTexte *ev = &r->evenements[i];
        t[i].titre = ev->titre;
        t[i].lieu = ev->lieu;
        t[i].debut = ev->debut;
        t[i].fin = ev->fin;
        t[i].journee = ev->journee;
        t[i].type = ev->type;
        t[i].source = "texte";
        t[i].annule = ev->reportee;
    }
    *evts = t;
    *nb = r->nb;
    return SM_OK;
}

/* ---- Création ---- */

int agents_ia_creer(AgentsIa **px, Stockage *s, const ConfigSecurite *securite,
                    struct mg_mgr *boucle, int sans_ia)
{
    if (px != NULL)
        *px = NULL;
    if (px == NULL || s == NULL)
        return SM_ERR_ARGUMENT;
    AgentsIa *x = calloc(1, sizeof *x);
    if (x == NULL)
        return SM_ERR_MEMOIRE;
    x->stockage = s;
    x->boucle = boucle;
    x->sans_ia = sans_ia ? 1 : 0;
    if (securite != NULL)
        x->expediteur = securite->expediteur;
    else
        expediteur_config_defaut(&x->expediteur);
    x->cache.lire = cache_lire;
    x->cache.ecrire = cache_ecrire;
    x->cache.contexte = s;
    x->ctx.cache = &x->cache;
    x->ctx.budget = &x->budget;
    x->ctx.domaines_permis = x->expediteur.domaines_confiance;
    x->ctx.nb_domaines = x->expediteur.nb_domaines;
    mode_ia_init(&x->mode);
    x->crochets.sentinelle = crochet_sentinelle;
    x->crochets.contexte_sentinelle = x;
    x->crochets.classer = crochet_classer;
    x->crochets.contexte_classer = x;
    x->crochets.evenements = crochet_evenements;
    x->crochets.contexte_evenements = x;
    *px = x;
    return SM_OK;
}

void agents_ia_liberer(AgentsIa *x)
{
    if (x == NULL)
        return;
    client_ia_liberer(x->client);
    free(x->url);
    free(x->url_refusee);
    free(x);
}

void agents_ia_ia_seule(AgentsIa *x)
{
    if (x != NULL)
        x->ia_seule = 1;
}

void agents_ia_sans_cache(AgentsIa *x)
{
    if (x != NULL)
        x->ctx.cache = NULL;
}

const CrochetsAgents *agents_ia_crochets(const AgentsIa *x)
{
    return x != NULL ? &x->crochets : NULL;
}
