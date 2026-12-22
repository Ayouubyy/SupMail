/*
 * decision.h — règles de décision entre les agents a (règles) et b (IA) du cahier des charges
 * §8, F8 et F9, et état du mode sans IA. Fonction pure : ni IA, ni stockage, ni journal.
 *
 * Dans l'ordre :
 *   1. e-mail signalé par la sécurité (drapeau suspect du rapport ou de la sentinelle, résultat
 *      des règles SUSPECT, ou agent b qui l'a vu signalé) : SUSPECT quel que soit l'avis de l'IA
 *      (F8), source « regle » (la colonne source n'a pas de valeur « securite ») ;
 *   2. aucune réponse de l'IA acceptée (sans IA, serveur arrêté, budget épuisé, réponses
 *      rejetées par le garde-fou) : le résultat des règles, source « regle » ; à vérifier si
 *      l'agent b a vu ses réponses rejetées (§7.6) ;
 *   3. a et b d'accord (même catégorie) : la réponse de l'IA (étiquettes, justification), dont
 *      la confiance devient max(a, b) + DECISION_BONUS_ACCORD, au plus DECISION_CONFIANCE_MAX ;
 *      source « ia » ;
 *   4. règle très sûre (expéditeur connu + mot-clé, regles_classer_sure) et IA en désaccord : la
 *      règle l'emporte, source « regle » ; l'agent f a été consulté et sa note (relecteur.h) est
 *      mise en tête de la justification (« relecture : l'IA maintient COURS ; expéditeur
 *      connu… »), le tout coupé à 120 caractères (F7), la note en entier si elle tient ;
 *   5. autrement : la réponse de l'IA acceptée par le garde-fou, source « ia » (une règle peu
 *      sûre, ou aucun indice, ne pèse pas contre elle : l'agent f l'a déjà fait relire).
 * F9 : une confiance finale inférieure à DECISION_SEUIL (0,6) met l'e-mail « à vérifier ».
 */
#ifndef SUPMAIL_DECISION_H
#define SUPMAIL_DECISION_H

#include "agents/agent_categorie.h"
#include "agents/contexte_ia.h"
#include "agents/regles.h"
#include "ai_client/client_ia.h"

#define DECISION_SEUIL          0.6f    /* F9 : en deçà, « à vérifier » */
#define DECISION_BONUS_ACCORD   0.1f    /* a et b d'accord */
#define DECISION_CONFIANCE_MAX  0.99f

typedef enum {
    DECISION_REGLES = 0,     /* pas de réponse de l'IA acceptée : les règles */
    DECISION_SUSPECT,        /* signalé par la sécurité (F8) */
    DECISION_ACCORD,         /* a et b d'accord */
    DECISION_REGLE_SURE,     /* règle très sûre, IA en désaccord : la règle */
    DECISION_IA              /* la réponse gardée de l'IA */
} RegleDecision;

/* "regles", "suspect", "accord", "regle_sure", "ia" ; "regles" hors de l'énumération. */
const char *decision_regle_nom(RegleDecision r);

typedef struct {
    Classification   classification;
    SourceClassement source;
    RegleDecision    regle;        /* la règle appliquée */
    int              a_verifier;   /* F9, ou réponses de l'IA rejetées (§7.6) */
} Decision;

/*
 * regles : résultat de l'agent a ; tres_sure : son drapeau « règle très sûre » ; ia : résultat
 * de l'agent b après les relectures de f (NULL : sans IA) ; suspect : drapeau de la sécurité
 * (RapportSecurite.suspect, posé aussi par la sentinelle) ; note : note de l'agent f (NULL ou
 * vide : « l'IA proposait X »), utilisée seulement par la règle 4.
 * Une confiance hors de [0, 1] (ou NaN) est ramenée dans les bornes.
 * SM_OK ; SM_ERR_ARGUMENT (regles ou out NULL).
 */
int decision_classer(const Classification *regles, int tres_sure, const ResultatCategorie *ia,
                     int suspect, const char *note, Decision *out);

/*
 * Mode sans IA (§8) : l'orchestrateur n'utilise que les agents a, d, e, le parsing .ics et
 * l'extracteur de dates à règles quand l'IA est désactivée (--sans-ia, ia_active = 0, ia_url
 * refusée : pas de client) ou que llama-server ne répond pas (/health en échec, délai dépassé :
 * client_ia_disponible).
 * Une ligne INFO est écrite au journal quand le mode change (avec IA ↔ sans IA), et au premier
 * état connu ; jamais de donnée personnelle (seulement la cause : « connexion », « delai »…).
 */
typedef enum {
    MODE_IA_INCONNU = 0,     /* rien d'observé encore (compte comme sans IA) */
    MODE_IA_AVEC,
    MODE_IA_DESACTIVEE,      /* sans IA : --sans-ia, ia_active = 0 ou ia_url refusée */
    MODE_IA_INDISPONIBLE     /* sans IA : serveur arrêté, lent ou en erreur */
} EtatModeIa;

typedef struct {
    EtatModeIa etat;
} ModeIa;

void mode_ia_init(ModeIa *m);

/* 1 si l'état connu est sans IA (inconnu compris), 0 avec IA ; 1 pour NULL. */
int mode_ia_sans_ia(const ModeIa *m);

/*
 * Note l'état observé (cause : celle du client quand il est indisponible). Renvoie 1 si le
 * mode a changé (une ligne INFO écrite), 0 sinon (NULL compris). Passer d'une raison d'être
 * sans IA à une autre n'est pas un changement.
 */
int mode_ia_noter(ModeIa *m, EtatModeIa etat, IaCause cause);

/*
 * État de l'IA vu du contexte : pas de contexte ou pas de client → DESACTIVEE ; sinon
 * client_ia_disponible (au plus un GET /health par minute) → AVEC ou INDISPONIBLE, avec la
 * cause du client dans *cause (si cause n'est pas NULL ; IA_CAUSE_AUCUNE sinon).
 */
EtatModeIa mode_ia_etat(const ContexteIa *ctx, IaCause *cause);

/* mode_ia_etat puis mode_ia_noter : 1 si l'IA est utilisable pour cet e-mail, 0 sinon. */
int mode_ia_observer(ModeIa *m, const ContexteIa *ctx);

#endif
