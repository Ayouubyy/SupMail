/*
 * agent_categorie.h — agent b : la catégorie proposée par l'IA locale (cahier des charges F7, §8,
 * §7.6 ; plan de la phase 4).
 *
 * prompt protégé (avec l'avis de l'agent a) → cache → llama-server → garde-fou (§7.6) :
 *   - e-mail signalé par la sécurité (suspect) : l'IA n'est jamais appelée, le résultat SUSPECT
 *     est rendu tel quel (F8) ;
 *   - réponse acceptée (de l'IA ou du cache) : la classification de l'IA, source « ia » ;
 *   - réponse rejetée : une nouvelle tentative avec un nouveau délimiteur ; rejetée encore : le
 *     résultat des règles est gardé, statut a_verifier, et une alerte ia_rejet (couche garde_fou,
 *     gravité moyenne, détail : l'agent et le motif, jamais un extrait de la réponse) ;
 *   - sans IA (désactivée, serveur arrêté ou lent, budget épuisé) : le résultat des règles.
 * Les règles de décision du §8 (accord, règle très sûre…) sont appliquées ensuite (decision.h).
 */
#ifndef SUPMAIL_AGENT_CATEGORIE_H
#define SUPMAIL_AGENT_CATEGORIE_H

#include "agents/contexte_ia.h"
#include "agents/regles.h"
#include "security/rapport.h"
#include "util/arene.h"

#define AGENT_COUCHE_GARDE_FOU "garde_fou"   /* couche des alertes ia_rejet */
#define AGENT_REGLE_IA_REJET   "ia_rejet"

typedef struct {
    Classification   classification;  /* réponse de l'IA acceptée, sinon le résultat des règles */
    SourceClassement source;          /* SOURCE_IA : réponse de l'IA acceptée (appel ou cache) */
    int              suspect;         /* 1 : e-mail signalé, rien n'a été demandé (F8) */
    int              a_verifier;      /* 1 : réponses rejetées par le garde-fou : statut a_verifier */
    DemandeIa        demande;         /* détail : appels, cache, rejets, cause d'échec */
} ResultatCategorie;

/*
 * Agent b. entree : l'e-mail tel que le prompt le montre (objet et texte nettoyés et masqués,
 * domaine, noms des pièces, corrections récentes) ; ses champs d'avis et de relecture sont
 * ignorés : l'avis vient de regles (agent a). alertes peut être NULL.
 * SM_OK : *out est rempli dans tous les cas (voir plus haut) ;
 * SM_ERR_ARGUMENT : a, entree, regles ou out NULL ;
 * SM_ERR_MEMOIRE : *out contient le résultat des règles, sans IA.
 */
int agent_categorie(const ContexteIa *ctx, Arene *a, const PromptEntree *entree,
                    const Classification *regles, int suspect, ListeAlertes *alertes,
                    ResultatCategorie *out);

/*
 * Relecture demandée par l'agent f : une seule demande, avec le désaccord énoncé (precedente :
 * la catégorie de la réponse précédente, différente de celle des règles). Pas de nouvelle
 * tentative ni d'alerte : une réponse rejetée laisse la précédente en place.
 * SM_OK et *ia rempli si demande->issue vaut IA_ISSUE_ACCEPTEE (sinon *ia inchangé) ;
 * SM_ERR_ARGUMENT ; SM_ERR_MEMOIRE.
 */
int agent_categorie_relire(const ContexteIa *ctx, Arene *a, const PromptEntree *entree,
                           const Classification *regles, Categorie precedente,
                           Classification *ia, DemandeIa *demande);

#endif
