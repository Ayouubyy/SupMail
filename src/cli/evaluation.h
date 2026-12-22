/*
 * evaluation.h — « supmail evaluer » et « supmail mesurer » : précision du tri et temps par e-mail
 * sur un jeu étiqueté (cahier des charges §11 et §13 ; plan des phases 5 et 6, « Phase 6 »).
 *
 * Jeu étiqueté : un dossier de fichiers .eml et son etiquettes.csv (UTF-8, une ligne par e-mail,
 * séparateur « ; », une ligne d'en-tête « fichier;… » facultative, lignes vides ignorées) :
 *     fichier;categorie;evenements_attendus
 *     07-examen-ds-signal.eml;EXAMEN;2026-12-03 09:00
 *     08-examen-calendrier.eml;EXAMEN;2027-01-04 08:30|2027-01-06 08:30
 *     11-admin-attestations.eml;ADMINISTRATION;
 *   - fichier : un nom seul, qui finit par .eml (pas de dossier, ni « .. », ni « / », « \ », « : »,
 *     ni caractère interdit sous Windows) : un etiquettes.csv ne peut pas faire lire un fichier
 *     hors de son dossier ;
 *   - categorie : un nom de categories.h (COURS… INCONNU, casse ignorée) ;
 *   - evenements_attendus : vide, ou des dates séparées par « | », à l'heure de Tunis :
 *     « AAAA-MM-JJ HH:MM » (retrouvée si un événement commence à cette minute) ou « AAAA-MM-JJ »
 *     (retrouvée si un événement commence ce jour-là, heure de Tunis). Un événement trouvé ne
 *     compte que pour une date attendue.
 *
 * Les trois modes (le tableau du §13), chacun sur le vrai chemin de traitement : chaque fichier est
 * lu comme une copie importée (MIME_MARQUE_IMPORT : ses en-têtes X-SupMail-* ne sont pas crus),
 * analysé (mime_analyser), puis orchestrateur_analyser (sécurité §7, agents) ; sans écriture en
 * base. Un fichier illisible pour l'analyse MIME ou trop gros est classé SUSPECT, comme l'intake
 * le met en quarantaine.
 *   - EVAL_REGLES : agents_ia sans IA (agents a, d, e, .ics et dates à règles) ;
 *   - EVAL_IA_SEULE : agent b sans l'avis des règles (agents_ia_ia_seule) ; la sécurité reste
 *     (un e-mail SUSPECT ne part pas à l'IA ; un e-mail en quarantaine non plus, il compte
 *     INCONNU) ; l'agent c n'est pas appelé, ses événements ne sont pas mesurés ;
 *   - EVAL_COMBINE : le vrai chemin de décision (agents b, c, f et règles de décision du §8).
 * Les agents travaillent sur une base SQLite en mémoire, neuve à chaque appel (réglage ia_url, pas
 * de corrections en exemples), sans cache de l'IA (agents_ia_sans_cache : chaque mode demande au
 * modèle pour chaque e-mail, le temps mesuré compte tous les appels) : un résultat ne dépend que
 * du jeu, des règles et de la configuration de sécurité passées. Les modes avec IA ne sont lancés que si llama-server
 * répond à GET /health au début ; sinon ils sont « IA indisponible » et les règles seules sont
 * mesurées quand même.
 * Temps d'un e-mail : de l'analyse MIME à la fin d'orchestrateur_analyser (pf_horloge_us).
 * Rien n'est journalisé ; le rapport ne cite que les noms de fichiers du jeu.
 */
#ifndef SUPMAIL_EVALUATION_H
#define SUPMAIL_EVALUATION_H

#include <stddef.h>
#include <stdint.h>

#include "agents/categories.h"
#include "agents/orchestrateur.h"
#include "security/securite.h"
#include "util/arene.h"
#include "util/chaine.h"

#define EVAL_FICHIER_ETIQUETTES "etiquettes.csv"
#define EVAL_CSV_OCTETS_MAX     (1024 * 1024)   /* etiquettes.csv lu en entier, 1 Mio au plus */
#define EVAL_LIGNE_OCTETS_MAX   4096
#define EVAL_LIGNES_MAX         10000
#define EVAL_ATTENDUS_MAX       20              /* dates attendues par e-mail */
#define EVAL_NOM_OCTETS_MAX     255

typedef struct {
    int64_t debut;     /* secondes UTC ; journee : minuit de ce jour à Tunis */
    int     journee;   /* 1 : date seule */
} DateAttendue;

typedef struct {
    const char  *fichier;                       /* nom seul (arène) */
    Categorie    categorie;
    DateAttendue attendus[EVAL_ATTENDUS_MAX];
    size_t       nb_attendus;
    size_t       ligne;                         /* dans etiquettes.csv, à partir de 1 */
} Etiquette;

/*
 * Lit les n octets de texte (etiquettes.csv) : *t (arène) et *nb. SM_OK ; SM_ERR_ARGUMENT ;
 * SM_ERR_MEMOIRE ; SM_ERR_FORMAT ou SM_ERR_TAILLE (plus de EVAL_CSV_OCTETS_MAX octets) avec *ligne
 * (0 : tout le fichier) et *motif (texte statique en français) : séparateur, nom de fichier refusé
 * ou en double, catégorie inconnue, date invalide, ligne trop longue, trop de lignes, caractère de
 * contrôle, texte qui n'est pas de l'UTF-8, aucun e-mail. ligne et motif peuvent être NULL.
 */
int evaluation_lire_etiquettes(const char *texte, size_t n, Arene *a, Etiquette **t, size_t *nb,
                               size_t *ligne, const char **motif);

/* Pour « mesurer » : les fichiers .eml du dossier (pf_lister), catégorie INCONNU, sans date
 * attendue. SM_OK (liste vide si le dossier est absent), SM_ERR_ES, SM_ERR_MEMOIRE. */
int evaluation_lister(const char *dossier, Arene *a, Etiquette **t, size_t *nb);

typedef enum { EVAL_REGLES, EVAL_IA_SEULE, EVAL_COMBINE, EVAL_NB_MODES } ModeEvaluation;

typedef enum {
    EVAL_SANS_IA,          /* --sans-ia : modes avec IA non lancés */
    EVAL_IA_INDISPONIBLE,  /* llama-server n'a pas répondu à GET /health (ou adresse refusée) */
    EVAL_IA_DISPONIBLE
} EtatIaEvaluation;

typedef struct {
    int      mesure;                     /* 1 : mode lancé */
    size_t   nb, justes;                 /* e-mails, bonnes catégories */
    size_t   confusion[CAT_NB][CAT_NB];  /* [attendue][obtenue] */
    size_t   attendus, retrouves;        /* dates attendues, retrouvées */
    size_t   par_ia;                     /* e-mails dont la catégorie finale vient de l'IA */
    uint64_t duree_us, duree_max_us;     /* somme et maximum par e-mail */
} MesureMode;

typedef struct {
    EtatIaEvaluation ia;
    MesureMode       modes[EVAL_NB_MODES];
    Categorie       *obtenues;           /* nb × EVAL_NB_MODES (arène) : [i * EVAL_NB_MODES + mode] */
    size_t           nb;
} ResultatEvaluation;

struct mg_mgr;

typedef struct {
    const char                *dossier;   /* dossier des fichiers .eml */
    const ConfigSecurite      *securite;  /* NULL : securite_config_defaut ; doit durer l'appel */
    const ReglesOrchestrateur *regles;    /* NULL : regles_par_defaut() */
    const char                *url_ia;    /* NULL : sans IA (--sans-ia) */
    struct mg_mgr             *boucle;    /* boucle mongoose du client (NULL : la sienne) ; tests */
    unsigned                   modes;     /* bits (1u << ModeEvaluation) ; 0 : les trois */
} OptionsEvaluation;

/*
 * Fait passer les nb e-mails de t dans chaque mode demandé (lancé si possible : voir plus haut).
 * SM_OK ; SM_ERR_ARGUMENT ; SM_ERR_MEMOIRE ; SM_ERR_BD (base en mémoire) ; SM_ERR_INTROUVABLE ou
 * SM_ERR_ES pour le fichier t[*fautif] (absent ou illisible) ; ou l'erreur d'un agent. *r est
 * toujours initialisé. fautif peut être NULL.
 */
int evaluation_executer(const OptionsEvaluation *o, const Etiquette *t, size_t nb, Arene *a,
                        ResultatEvaluation *r, size_t *fautif);

/*
 * Résultats de « evaluer » en Markdown, prêts pour le rapport : tableau des trois modes (bonnes
 * catégories, précision et objectif du §11, rappel des événements, temps moyen et maximal par
 * e-mail), précision par catégorie attendue, matrice de confusion et e-mails mal classés de chaque
 * mode lancé. t : les étiquettes passées à evaluation_executer. SM_OK, SM_ERR_ARGUMENT,
 * SM_ERR_MEMOIRE.
 */
int evaluation_rapport(const ResultatEvaluation *r, const Etiquette *t, Chaine *sortie);

/* Résultats de « mesurer » en Markdown : temps moyen et maximal par e-mail, règles seules et avec
 * l'IA (mode combiné), objectifs du §11, et pic de mémoire du processus (octets ; 0 : inconnu). */
int evaluation_rapport_mesure(const ResultatEvaluation *r, uint64_t memoire_pic, Chaine *sortie);

#endif
