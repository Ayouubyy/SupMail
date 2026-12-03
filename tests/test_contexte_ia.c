/*
 * test_contexte_ia.c — demande gardée à l'IA (prompt → cache → client → garde-fou, nouvelle
 * tentative), cache des réponses validées et budget de temps de l'e-mail, contre le faux
 * llama-server.
 */
#include "web/inclure_mongoose.h"
#include "cJSON.h"

#include "mini_test.h"
#include "banc_ia.h"
#include "agents/contexte_ia.h"
#include "agents/garde_fou.h"
#include "agents/prompt.h"
#include "util/erreurs.h"

#include <stdio.h>
#include <string.h>

static const char *const VALIDE =
    "{\"categorie\":\"EXAMEN\",\"etiquettes\":[\"ds\"],\"confiance\":0.8,"
    "\"justification\":\"Convocation au DS\"}";
static const char *const AVEC_LIEN =
    "{\"categorie\":\"EXAMEN\",\"etiquettes\":[\"ds\"],\"confiance\":0.8,"
    "\"justification\":\"Voir bit.ly/x pour la convocation\"}";

/* Garde de l'agent b pour les tests : garde_fou_categorie, résultat dans le contexte. */
typedef struct {
    const ContexteIa *ctx;
    Classification    c;
    int               appels;
} Garde;

static int garde_categorie(void *contexte, const char *reponse, size_t n, GardeMotif *motif)
{
    Garde *g = contexte;
    g->appels++;
    return garde_fou_categorie(reponse, n, g->ctx->domaines_permis, g->ctx->nb_domaines, &g->c, motif);
}

static int garde_memoire(void *contexte, const char *reponse, size_t n, GardeMotif *motif)
{
    (void)contexte;
    (void)reponse;
    (void)n;
    *motif = GARDE_OK;
    return SM_ERR_MEMOIRE;
}

static PromptEntree entree(void)
{
    PromptEntree e;
    memset(&e, 0, sizeof e);
    e.objet = "Convocation au DS de traitement du signal";
    e.domaine = "supcom.tn";
    e.texte = "Le DS aura lieu le 3 d\xC3\xA9" "cembre \xC3\xA0 9h, amphi A.";
    e.avis_categorie = CAT_EXAMEN;
    e.avis_confiance = 0.72f;
    return e;
}

static int max_tokens_envoye(const FauxLlama *f)
{
    cJSON *r = cJSON_Parse(faux_llama_derniere_requete(f));
    cJSON *mt = cJSON_GetObjectItemCaseSensitive(r, "max_tokens");
    int v = cJSON_IsNumber(mt) ? mt->valueint : -1;
    cJSON_Delete(r);
    return v;
}

static void test_contexte_ia_budget(void)
{
    BudgetIa b;
    budget_ia_init(&b, 0);
    VERIFIER_EGAL_ENTIER(b.reste_ms, BUDGET_IA_EMAIL_MS);
    budget_ia_init(&b, 2500);
    VERIFIER_EGAL_ENTIER(b.reste_ms, 2500);
    budget_ia_init(NULL, 10);
    VERIFIER_EGAL_TEXTE(source_classement_nom(SOURCE_REGLE), "regle");
    VERIFIER_EGAL_TEXTE(source_classement_nom(SOURCE_IA), "ia");
    VERIFIER_EGAL_TEXTE(source_classement_nom((SourceClassement)9), "regle");
}

/* Réponse acceptée : un appel, max_tokens de l'agent, réponse rangée dans le cache. */
static void test_contexte_ia_acceptee(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    BancCache k;
    CacheIa cache;
    banc_cache_init(&k, &cache);
    b.ctx.cache = &cache;
    PromptEntree e = entree();
    Garde g = { &b.ctx, { 0 }, 0 };
    DemandeIa d;
    banc_ia_repondre(&b, VALIDE);
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, IA_TENTATIVES_MAX,
                                     garde_categorie, &g, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_ACCEPTEE);
    VERIFIER_EGAL_ENTIER(d.appels, 1);
    VERIFIER_EGAL_ENTIER(d.rejets, 0);
    VERIFIER_EGAL_ENTIER(d.depuis_cache, 0);
    VERIFIER_EGAL_ENTIER(d.motif, GARDE_OK);
    VERIFIER_EGAL_ENTIER(d.cause, IA_CAUSE_AUCUNE);
    VERIFIER(d.reponse != NULL && strcmp(d.reponse, VALIDE) == 0);
    VERIFIER_EGAL_ENTIER(g.c.categorie, CAT_EXAMEN);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 1);
    VERIFIER_EGAL_ENTIER(max_tokens_envoye(b.f), prompt_max_tokens(AGENT_IA_CATEGORIE));
    VERIFIER(strstr(faux_llama_derniere_requete(b.f), "<email_000001>") != NULL);

    /* Le cache a reçu la réponse sous la clé du prompt. */
    Prompt p;
    banc_ia_aleatoire_zero();
    VERIFIER_EGAL_ENTIER(prompt_construire_source(b.a, AGENT_IA_CATEGORIE, &e, b.ctx.modele,
                                                  banc_ia_aleatoire, &p), SM_OK);
    VERIFIER_EGAL_ENTIER(k.ecritures, 1);
    VERIFIER(banc_cache_valeur(&k, p.cle_cache) != NULL &&
             strcmp(banc_cache_valeur(&k, p.cle_cache), VALIDE) == 0);

    /* Agent c : son max_tokens. */
    PromptEntree ec = entree();
    banc_ia_repondre(&b, "{\"evenements\":[]}");
    Garde g2 = { &b.ctx, { 0 }, 0 };
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_EVENEMENTS, &ec, 1, garde_memoire, &g2, &d),
                         SM_ERR_MEMOIRE);
    VERIFIER(d.issue != IA_ISSUE_ACCEPTEE);
    VERIFIER_EGAL_ENTIER(max_tokens_envoye(b.f), prompt_max_tokens(AGENT_IA_EVENEMENTS));
    banc_cache_liberer(&k);
    banc_ia_fermer(&b);
}

/* Cache : une réponse connue est rendue sans appel, même serveur arrêté ; une valeur que le
 * garde-fou refuse compte comme absente. */
static void test_contexte_ia_cache(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    BancCache k;
    CacheIa cache;
    banc_cache_init(&k, &cache);
    b.ctx.cache = &cache;
    PromptEntree e = entree();
    Prompt p;
    VERIFIER_EGAL_ENTIER(prompt_construire_source(b.a, AGENT_IA_CATEGORIE, &e, b.ctx.modele,
                                                  banc_ia_aleatoire, &p), SM_OK);
    banc_cache_poser(&k, p.cle_cache, VALIDE);
    banc_ia_arreter_serveur(&b);
    Garde g = { &b.ctx, { 0 }, 0 };
    DemandeIa d;
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, IA_TENTATIVES_MAX,
                                     garde_categorie, &g, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_ACCEPTEE);
    VERIFIER_EGAL_ENTIER(d.depuis_cache, 1);
    VERIFIER_EGAL_ENTIER(d.appels, 0);
    VERIFIER_EGAL_ENTIER(g.c.categorie, CAT_EXAMEN);
    VERIFIER_EGAL_ENTIER(k.lectures, 1);
    VERIFIER_EGAL_ENTIER(k.ecritures, 0);

    /* Un autre modèle : autre clé, pas de réponse du cache ; le serveur arrêté ne répond pas. */
    b.ctx.modele = "autre-modele";
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, IA_TENTATIVES_MAX,
                                     garde_categorie, &g, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_SANS_IA);
    VERIFIER_EGAL_ENTIER(d.depuis_cache, 0);
    VERIFIER(d.reponse == NULL);
    banc_cache_liberer(&k);
    banc_ia_fermer(&b);

    /* Valeur du cache refusée par le garde-fou (base modifiée) : l'IA est appelée, et sa réponse
     * remplace la valeur. */
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    banc_cache_init(&k, &cache);
    b.ctx.cache = &cache;
    VERIFIER_EGAL_ENTIER(prompt_construire_source(b.a, AGENT_IA_CATEGORIE, &e, b.ctx.modele,
                                                  banc_ia_aleatoire, &p), SM_OK);
    banc_cache_poser(&k, p.cle_cache, AVEC_LIEN);
    banc_ia_repondre(&b, VALIDE);
    Garde g2 = { &b.ctx, { 0 }, 0 };
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, IA_TENTATIVES_MAX,
                                     garde_categorie, &g2, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_ACCEPTEE);
    VERIFIER_EGAL_ENTIER(d.depuis_cache, 0);
    VERIFIER_EGAL_ENTIER(d.appels, 1);
    VERIFIER_EGAL_ENTIER(d.rejets, 0);   /* la valeur du cache n'est pas une réponse de l'IA */
    VERIFIER(banc_cache_valeur(&k, p.cle_cache) != NULL &&
             strcmp(banc_cache_valeur(&k, p.cle_cache), VALIDE) == 0);
    banc_cache_liberer(&k);
    banc_ia_fermer(&b);
}

/* Une réponse rejetée, puis une acceptée : nouvelle tentative avec un nouveau délimiteur. */
static void test_contexte_ia_nouvelle_tentative(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    BancCache k;
    CacheIa cache;
    banc_cache_init(&k, &cache);
    b.ctx.cache = &cache;
    PromptEntree e = entree();
    Garde g = { &b.ctx, { 0 }, 0 };
    DemandeIa d;
    banc_ia_repondre(&b, AVEC_LIEN);
    banc_ia_repondre(&b, VALIDE);
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, IA_TENTATIVES_MAX,
                                     garde_categorie, &g, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_ACCEPTEE);
    VERIFIER_EGAL_ENTIER(d.appels, 2);
    VERIFIER_EGAL_ENTIER(d.rejets, 1);
    VERIFIER_EGAL_ENTIER(d.motif, GARDE_LIEN);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 2);
    VERIFIER(strstr(faux_llama_derniere_requete(b.f), "<email_000002>") != NULL);
    VERIFIER(strstr(faux_llama_derniere_requete(b.f), "000001") == NULL);
    VERIFIER_EGAL_ENTIER(k.ecritures, 1);

    /* Deux rejets : REJETEE, rien dans le cache. */
    banc_cache_liberer(&k);
    banc_cache_init(&k, &cache);
    e.objet = "Autre objet";
    banc_ia_repondre(&b, "pas du json");
    banc_ia_repondre(&b, "{\"categorie\":\"INCONNU\",\"etiquettes\":[],\"confiance\":0.5,\"justification\":\"x\"}");
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, IA_TENTATIVES_MAX,
                                     garde_categorie, &g, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_REJETEE);
    VERIFIER_EGAL_ENTIER(d.appels, 2);
    VERIFIER_EGAL_ENTIER(d.rejets, 2);
    VERIFIER_EGAL_ENTIER(d.motif, GARDE_CATEGORIE);
    VERIFIER(d.reponse == NULL);
    VERIFIER_EGAL_ENTIER(k.ecritures, 0);

    /* Une seule tentative demandée : un seul appel. */
    banc_ia_repondre(&b, AVEC_LIEN);
    int avant = faux_llama_nb_completions(b.f);
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, 1, garde_categorie, &g, &d),
                         SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_REJETEE);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f) - avant, 1);
    /* Hors bornes : ramené à 1 ou à IA_TENTATIVES_MAX. */
    banc_ia_repondre(&b, AVEC_LIEN);
    avant = faux_llama_nb_completions(b.f);
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, 0, garde_categorie, &g, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f) - avant, 1);
    for (int i = 0; i < 4; i++)
        banc_ia_repondre(&b, AVEC_LIEN);
    avant = faux_llama_nb_completions(b.f);
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, 9, garde_categorie, &g, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f) - avant, IA_TENTATIVES_MAX);
    banc_cache_liberer(&k);
    banc_ia_fermer(&b);
}

/* Enveloppe illisible ou trop grosse : comptée comme un rejet (nouvelle tentative). Statut
 * HTTP d'erreur : la demande s'arrête, sans IA. */
static void test_contexte_ia_echecs_du_client(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree();
    Garde g = { &b.ctx, { 0 }, 0 };
    DemandeIa d;
    static const char ILLISIBLE[] = "{\"choices\":[]}";
    VERIFIER_EGAL_ENTIER(faux_llama_programmer(b.f, FAUX_REPONDRE, 200, ILLISIBLE, sizeof ILLISIBLE - 1), SM_OK);
    banc_ia_repondre(&b, VALIDE);
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, IA_TENTATIVES_MAX,
                                     garde_categorie, &g, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_ACCEPTEE);
    VERIFIER_EGAL_ENTIER(d.rejets, 1);
    VERIFIER_EGAL_ENTIER(d.motif, GARDE_JSON);
    VERIFIER_EGAL_ENTIER(d.appels, 2);

    static const char ERREUR[] = "{\"error\":\"x\"}";
    VERIFIER_EGAL_ENTIER(faux_llama_programmer(b.f, FAUX_REPONDRE, 500, ERREUR, sizeof ERREUR - 1), SM_OK);
    banc_ia_repondre(&b, VALIDE);   /* jamais demandée */
    int avant = faux_llama_nb_completions(b.f);
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, IA_TENTATIVES_MAX,
                                     garde_categorie, &g, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_SANS_IA);
    VERIFIER_EGAL_ENTIER(d.cause, IA_CAUSE_HTTP);
    VERIFIER_EGAL_ENTIER(d.appels, 1);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f) - avant, 1);

    /* Un rejet, puis un échec du client : l'IA a donné une réponse invalide, c'est REJETEE. */
    static const char *const ILLISIBLE2 = "{\"choices\":[]}";
    banc_ia_fermer(&b);
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    g.ctx = &b.ctx;
    banc_ia_repondre(&b, AVEC_LIEN);
    VERIFIER_EGAL_ENTIER(faux_llama_programmer(b.f, FAUX_REPONDRE, 500, ILLISIBLE2, strlen(ILLISIBLE2)), SM_OK);
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, IA_TENTATIVES_MAX,
                                     garde_categorie, &g, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_REJETEE);
    VERIFIER_EGAL_ENTIER(d.cause, IA_CAUSE_HTTP);
    VERIFIER_EGAL_ENTIER(d.motif, GARDE_LIEN);
    banc_ia_fermer(&b);
}

/* Serveur arrêté, client absent, aléa du système en panne : sans IA, rien d'envoyé. */
static void test_contexte_ia_sans_ia(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    BancCache k;
    CacheIa cache;
    banc_cache_init(&k, &cache);
    b.ctx.cache = &cache;
    PromptEntree e = entree();
    Garde g = { &b.ctx, { 0 }, 0 };
    DemandeIa d;

    /* Pas de client (ia_active = 0) : ni appel, ni cache. */
    ContexteIa sans = b.ctx;
    sans.client = NULL;
    VERIFIER_EGAL_ENTIER(ia_demander(&sans, b.a, AGENT_IA_CATEGORIE, &e, IA_TENTATIVES_MAX,
                                     garde_categorie, &g, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_SANS_IA);
    VERIFIER_EGAL_ENTIER(k.lectures, 0);
    VERIFIER_EGAL_ENTIER(ia_demander(NULL, b.a, AGENT_IA_CATEGORIE, &e, IA_TENTATIVES_MAX,
                                     garde_categorie, &g, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_SANS_IA);

    /* Aléa en panne : aucun prompt, aucun appel. */
    ContexteIa panne = b.ctx;
    panne.aleatoire = banc_ia_aleatoire_panne;
    VERIFIER_EGAL_ENTIER(ia_demander(&panne, b.a, AGENT_IA_CATEGORIE, &e, IA_TENTATIVES_MAX,
                                     garde_categorie, &g, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_SANS_IA);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 0);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_sante(b.f), 0);

    /* Serveur arrêté. */
    banc_ia_arreter_serveur(&b);
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, IA_TENTATIVES_MAX,
                                     garde_categorie, &g, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_SANS_IA);
    VERIFIER(d.cause == IA_CAUSE_CONNEXION || d.cause == IA_CAUSE_INDISPONIBLE);
    VERIFIER_EGAL_ENTIER(d.appels, 1);
    VERIFIER_EGAL_ENTIER(g.appels, 0);
    VERIFIER_EGAL_ENTIER(k.ecritures, 0);
    banc_cache_liberer(&k);
    banc_ia_fermer(&b);
}

/* Budget de l'e-mail : chaque appel le consomme ; en deçà du minimum, rien n'est demandé ; un
 * appel est borné par le reste, sans que le serveur soit déclaré indisponible. */
static void test_contexte_ia_budget_email(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree();
    Garde g = { &b.ctx, { 0 }, 0 };
    DemandeIa d;
    BudgetIa budget;
    budget_ia_init(&budget, BUDGET_IA_EMAIL_MS);
    b.ctx.budget = &budget;
    banc_ia_repondre(&b, VALIDE);
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, IA_TENTATIVES_MAX,
                                     garde_categorie, &g, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_ACCEPTEE);
    VERIFIER_EGAL_ENTIER((uint64_t)budget.reste_ms + client_ia_duree_ms(b.c), BUDGET_IA_EMAIL_MS);

    /* Budget sous le minimum : rien n'est demandé. */
    budget.reste_ms = BUDGET_IA_APPEL_MIN_MS - 1;
    int avant = faux_llama_nb_completions(b.f);
    banc_ia_repondre(&b, VALIDE);
    e.objet = "Objet 2";
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, IA_TENTATIVES_MAX,
                                     garde_categorie, &g, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_SANS_IA);
    VERIFIER_EGAL_ENTIER(d.budget_epuise, 1);
    VERIFIER_EGAL_ENTIER(d.appels, 0);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), avant);
    VERIFIER_EGAL_ENTIER(budget.reste_ms, BUDGET_IA_APPEL_MIN_MS - 1);

    /* Serveur muet : l'appel est borné par le reste (pas par la limite du client), le budget
     * est épuisé, le serveur reste disponible. */
    banc_ia_fermer(&b);
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    g.ctx = &b.ctx;
    b.ctx.budget = &budget;
    VERIFIER_EGAL_ENTIER(client_ia_verifier(b.c), 1);
    budget.reste_ms = BUDGET_IA_APPEL_MIN_MS + 200;
    faux_llama_programmer(b.f, FAUX_MUET, 0, NULL, 0);
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, IA_TENTATIVES_MAX,
                                     garde_categorie, &g, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_SANS_IA);
    VERIFIER_EGAL_ENTIER(d.cause, IA_CAUSE_DELAI);
    VERIFIER(client_ia_duree_ms(b.c) < BANC_IA_DELAI / 2);
    VERIFIER(budget.reste_ms < BUDGET_IA_APPEL_MIN_MS);
    VERIFIER_EGAL_ENTIER(client_ia_disponible(b.c), 1);
    banc_ia_fermer(&b);
}

static void test_contexte_ia_arguments(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree();
    Garde g = { &b.ctx, { 0 }, 0 };
    DemandeIa d;
    memset(&d, 0x5A, sizeof d);
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, NULL, AGENT_IA_CATEGORIE, &e, 1, garde_categorie, &g, &d),
                         SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_SANS_IA);
    VERIFIER(d.reponse == NULL);
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, NULL, 1, garde_categorie, &g, &d),
                         SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, 1, NULL, &g, &d), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, 1, garde_categorie, &g, NULL),
                         SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, (AgentIA)7, &e, 1, garde_categorie, &g, &d),
                         SM_ERR_ARGUMENT);
    e.nb_pieces = 2;   /* noms NULL */
    VERIFIER_EGAL_ENTIER(ia_demander(&b.ctx, b.a, AGENT_IA_CATEGORIE, &e, 1, garde_categorie, &g, &d),
                         SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 0);
    banc_ia_fermer(&b);
}

void suite_contexte_ia(void)
{
    LANCER(test_contexte_ia_budget);
    LANCER(test_contexte_ia_acceptee);
    LANCER(test_contexte_ia_cache);
    LANCER(test_contexte_ia_nouvelle_tentative);
    LANCER(test_contexte_ia_echecs_du_client);
    LANCER(test_contexte_ia_sans_ia);
    LANCER(test_contexte_ia_budget_email);
    LANCER(test_contexte_ia_arguments);
}
