/* agent_categorie.c — agent b : catégorie proposée par l'IA (voir agent_categorie.h). */
#include "agents/agent_categorie.h"
#include "agents/garde_fou.h"
#include "util/erreurs.h"

#include <stdio.h>
#include <string.h>

/* Contexte du garde-fou de l'agent b : la réponse acceptée est rangée dans c. */
typedef struct {
    const ContexteIa *ctx;
    Classification    c;
} GardeCategorie;

static int garder(void *contexte, const char *reponse, size_t n, GardeMotif *motif)
{
    GardeCategorie *g = contexte;
    const char *const *domaines = g->ctx != NULL ? g->ctx->domaines_permis : NULL;
    size_t nb = g->ctx != NULL && domaines != NULL ? g->ctx->nb_domaines : 0;
    return garde_fou_categorie(reponse, n, domaines, nb, &g->c, motif);
}

/* Copie de l'entrée avec l'avis des règles, sans relecture (ou avec celle demandée). */
static PromptEntree preparer(const PromptEntree *entree, const Classification *regles, int relecture,
                             Categorie precedente)
{
    PromptEntree e = *entree;
    e.avis_categorie = regles->categorie;
    e.avis_confiance = regles->confiance;
    e.relecture = relecture;
    e.relecture_categorie = relecture ? precedente : CAT_INCONNU;
    e.relecture_dates = NULL;
    e.relecture_nb_dates = 0;
    return e;
}

/* Résultat SUSPECT (F8) : celui des règles s'il l'est déjà, sinon reconstruit. */
static void suspect_rendre(const Classification *regles, Classification *out)
{
    if (regles->categorie == CAT_SUSPECT) {
        *out = *regles;
        return;
    }
    memset(out, 0, sizeof *out);
    out->categorie = CAT_SUSPECT;
    out->confiance = 1.0f;
    snprintf(out->justification, sizeof out->justification,
             "signal\xC3\xA9 par les contr\xC3\xB4les de s\xC3\xA9" "curit\xC3\xA9");
}

int agent_categorie(const ContexteIa *ctx, Arene *a, const PromptEntree *entree,
                    const Classification *regles, int suspect, ListeAlertes *alertes,
                    ResultatCategorie *out)
{
    if (out == NULL)
        return SM_ERR_ARGUMENT;
    memset(out, 0, sizeof *out);
    out->source = SOURCE_REGLE;
    out->demande.issue = IA_ISSUE_SANS_IA;
    if (a == NULL || entree == NULL || regles == NULL)
        return SM_ERR_ARGUMENT;
    out->classification = *regles;

    if (suspect) {   /* F8 : l'IA n'est jamais appelée pour un e-mail signalé */
        out->suspect = 1;
        suspect_rendre(regles, &out->classification);
        return SM_OK;
    }

    PromptEntree e = preparer(entree, regles, 0, CAT_INCONNU);
    GardeCategorie g = { ctx, { 0 } };
    int code = ia_demander(ctx, a, AGENT_IA_CATEGORIE, &e, IA_TENTATIVES_MAX, garder, &g, &out->demande);
    if (code != SM_OK) {
        out->demande.issue = IA_ISSUE_SANS_IA;
        return code == SM_ERR_ARGUMENT ? SM_ERR_ARGUMENT : SM_ERR_MEMOIRE;
    }
    switch (out->demande.issue) {
    case IA_ISSUE_ACCEPTEE:
        out->classification = g.c;
        out->source = SOURCE_IA;
        break;
    case IA_ISSUE_REJETEE:
        /* §7.6 : le résultat des règles, à vérifier, et une alerte (jamais d'extrait). */
        out->a_verifier = 1;
        if (alertes != NULL &&
            alertes_ajouter(alertes, AGENT_COUCHE_GARDE_FOU, AGENT_REGLE_IA_REJET, GRAV_MOYENNE,
                            "agent %s : %s", prompt_agent_nom(AGENT_IA_CATEGORIE),
                            garde_motif_nom(out->demande.motif)) != SM_OK)
            return SM_ERR_MEMOIRE;
        break;
    case IA_ISSUE_SANS_IA:
        break;
    }
    return SM_OK;
}

int agent_categorie_relire(const ContexteIa *ctx, Arene *a, const PromptEntree *entree,
                           const Classification *regles, Categorie precedente,
                           Classification *ia, DemandeIa *demande)
{
    if (demande == NULL)
        return SM_ERR_ARGUMENT;
    memset(demande, 0, sizeof *demande);
    if (a == NULL || entree == NULL || regles == NULL || ia == NULL)
        return SM_ERR_ARGUMENT;
    PromptEntree e = preparer(entree, regles, 1, precedente);
    GardeCategorie g = { ctx, { 0 } };
    int code = ia_demander(ctx, a, AGENT_IA_CATEGORIE, &e, 1, garder, &g, demande);
    if (code == SM_OK && demande->issue == IA_ISSUE_ACCEPTEE)
        *ia = g.c;
    return code;
}
