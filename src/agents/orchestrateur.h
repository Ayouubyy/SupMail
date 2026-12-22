/*
 * orchestrateur.h — traitement d'un e-mail analysé, de la sécurité à la base (orchestrateur v2 ;
 * cahier des charges §5, §8, F5, F8, F9, F10, F12).
 *
 *   1. Sécurité : securite_analyser (§7.1 à §7.5) donne alertes, verdicts, statut de sécurité,
 *      drapeau SUSPECT (règle R9), texte et objet nettoyés, extrait et objet masqués. Puis l'agent e
 *      (crochet `sentinelle`) vérifie que toutes les couches ont été appliquées, et refait la
 *      sécurité une fois par la relance qu'on lui donne. Les alertes de l'intake
 *      (options->alertes_amont : doublon au contenu différent…) s'y ajoutent.
 *   2. Agent a : regles_classer_sure sur l'objet et le texte NETTOYÉS par le pare-feu d'extraction
 *      (jamais le corps brut, qui peut cacher du texte), avec les règles de la base : avis et
 *      drapeau « règle très sûre ». Puis les agents b et f et les règles de décision du §8
 *      (crochet `classer`).
 *   3. F8 : un e-mail SUSPECT est classé SUSPECT, confiance 1, source « regle » (regles_classer le
 *      fait) ; le crochet `classer` n'est pas appelé : rien ne part à l'IA, et rien ne peut changer
 *      ce classement sauf l'étudiant. F9 et statut final, du plus grave au moins grave :
 *        - « quarantaine » si la sécurité l'a décidé (alerte haute) ;
 *        - « a_verifier » si une alerte moyenne l'a décidé, si l'e-mail est SUSPECT (l'étudiant
 *          doit le voir pour pouvoir le reclasser), ou si la confiance est < 0,6 ;
 *        - sinon « traite ».
 *      Une alerte moyenne de la sécurité n'est donc jamais effacée par une classification sûre.
 *   4. Agenda : chaque partie text/calendar et chaque pièce .ics (nom, casse ignorée) passe par
 *      ics_analyser, avec la méthode annoncée par son Content-Type ; ics_analyser donne le type
 *      (evenement_type). Un événement annulé (METHOD:CANCEL, STATUS:CANCELLED, method=CANCEL)
 *      devient l'annulation de son UID : de toute la série, ou de la seule occurrence visée si
 *      c'est une exception (RECURRENCE-ID) ; stockage.h : seulement les événements du même
 *      expéditeur. Puis l'agent c (crochet `evenements`) : les dates écrites dans le texte, sauf
 *      celles qu'un .ics de l'e-mail invite ou annule (même début, ou même jour si l'une est sans
 *      heure) et celles d'une phrase qui annonce une annulation sans nouvelle date (titre avec
 *      « annul », sans « report », « repouss », « remplac », « décal » ni « rattrap »). L'ancienne
 *      date d'un report écrit dans le texte (« L'examen du 16 décembre est reporté au 18 »,
 *      dates_texte.h) est enregistrée annulée (EnregistrementEvenement.annule), la nouvelle
 *      active. Un e-mail en quarantaine n'ajoute et n'annule AUCUN événement (ses .ics ne sont pas lus, le
 *      crochet n'est pas appelé). Les événements d'un e-mail SUSPECT, classé SUSPECT ou signalé par une alerte au
 *      moins moyenne de l'intake (doublon au contenu différent) sont RETENUS
 *      (evenements_retenus = 1, stockage.h) : gardés inactifs (annule = 1, retenu = 1), hors de
 *      « À faire », sans remplacer aucun événement, et ses annulations sont écartées
 *      (nb_annulations = 0) : une fausse convocation ne doit pas arriver dans « À faire », ni
 *      effacer ou déplacer un vrai examen. L'étudiant qui sort l'e-mail de SUSPECT (ou confirme
 *      la copie) les rend actifs (stockage_corriger_categorie, stockage_confirmer).
 *      Un .ics illisible donne une alerte basse ics/ics_illisible (ics_limite au-delà des limites
 *      d'ics.h : les événements lus avant sont gardés) ; le statut ne change pas.
 *   5. Agent d : priorite = echeance_priorite(type, debut, fin, maintenant = date de réception),
 *      pour tous les événements (ceux du crochet `evenements` compris). Le tableau de bord la
 *      recalcule à l'affichage.
 *   6. Une seule transaction stockage_enregistrer : e-mail, pièces et verdicts, alertes,
 *      classification, événements, annulations et usage des règles déclenchées.
 *
 * Les étapes 1 à 5 (orchestrateur_analyser) et 6 (orchestrateur_enregistrer) sont séparées : entre
 * les deux, l'intake écrit la copie nettoyée d'un e-mail mis en quarantaine (traitement.h).
 *
 * Les crochets de CrochetsAgents sont remplis par agents/agents_ia.h (agents b, c, e, f, règles de
 * décision, cache de l'IA, mode sans IA) ; tous NULL : les règles seules (tests, orchestrateur v1).
 *
 * Aucune donnée de l'e-mail n'est journalisée ici ; les alertes ajoutées n'en contiennent pas.
 */
#ifndef SUPMAIL_ORCHESTRATEUR_H
#define SUPMAIL_ORCHESTRATEUR_H

#include <stddef.h>
#include <stdint.h>

#include "agents/categories.h"
#include "agents/echeances.h"
#include "agents/regles.h"
#include "agents/sentinelle.h"
#include "mime/email.h"
#include "security/rapport.h"
#include "security/securite.h"
#include "storage/stockage.h"
#include "util/arene.h"

#define ORCHESTRATEUR_SEUIL_CONFIANCE 0.6f   /* F9 : en dessous, « a_verifier » */
#define ORCHESTRATEUR_EVENEMENTS_MAX  1000   /* événements gardés par e-mail (les suivants : ignorés) */
#define ORCHESTRATEUR_ANNULATIONS_MAX 1000
#define ORCHESTRATEUR_ALERTES_AMONT_MAX 16

/* Règles de l'agent a, avec leur identifiant en base (pour compter leur usage). */
typedef struct {
    const RegleClassement *regles;
    const int64_t         *ids;    /* regles.id, dans le même ordre ; NULL : usage non compté */
    size_t                 nb;
} ReglesOrchestrateur;

/* Règles actives de la base (stockage_lister_regles), copiées dans l'arène. Une règle dont le
 * champ ou la catégorie est inconnu est écartée. SM_OK, SM_ERR_ARGUMENT, SM_ERR_MEMOIRE,
 * SM_ERR_BD. */
int orchestrateur_charger_regles(Stockage *s, Arene *a, ReglesOrchestrateur *out);

/* Ce que reçoivent les crochets de la phase 4. */
typedef struct {
    const Email           *email;
    const RapportSecurite *securite;     /* étape 1 : texte nettoyé (non masqué), objet et extrait
                                            masqués, noms de pièces masqués… Ce qu'un crochet rend
                                            (titre, lieu) vient des textes masqués (§7.5) */
    const Classification  *avis_regles;  /* étape 2 : avis de l'agent a */
    const unsigned char   *declenchees;  /* règles qui ont donné des points (une case par règle) */
    int64_t                reception;    /* secondes UTC */
    ListeAlertes          *alertes;      /* liste VIDE propre à l'appel : le crochet y ajoute ses
                                            alertes (ex. ia_rejet, moyenne ; couche et règle
                                            statiques), ajoutées ensuite à celles de l'e-mail.
                                            Un crochet ne peut ni retirer ni abaisser une alerte
                                            de l'e-mail : les gravités de securite->alertes sont
                                            remises au maximum de l'avant et de l'après. Une
                                            alerte sans couche ou règle, ou de gravité inconnue :
                                            SM_ERR_ARGUMENT. Le statut est décidé après chaque
                                            crochet (revue p3-core) */
    int                    tres_sure;    /* étape 2 : « règle très sûre » (regles_classer_sure) */
    int                    suspect;      /* crochet evenements : 1 si l'e-mail est SUSPECT (signalé
                                            par la sécurité ou classé SUSPECT) : rien ne doit
                                            partir à l'IA ; ses événements seront retenus */
} EntreeAgents;

typedef struct {
    /* Agent e (sentinelle, sentinelle.h) : contrôle le rapport de sécurité ; s'il manque une
     * couche, relancer(contexte_relance, rs) refait la sécurité de l'e-mail (une fois au plus,
     * c'est à l'agent d'y veiller) ; s'il en manque encore, rs passe en quarantaine, suspect.
     * SM_OK ; tout autre code arrête l'analyse (l'e-mail sera réessayé). NULL : pas de contrôle. */
    int  (*sentinelle)(void *contexte, RapportSecurite *rs, SentinelleRelancer relancer,
                       void *contexte_relance);
    void  *contexte_sentinelle;

    /* Agents b et f (catégorie par l'IA, relecture, règles de décision du §8) : *classement
     * contient l'avis des règles et *source vaut "regle" ; le crochet peut les remplacer (source
     * "regle" ou "ia", chaîne statique). Jamais appelé pour un e-mail SUSPECT. Une IA absente ou
     * rejetée n'est pas une erreur : le crochet garde l'avis des règles (et ajoute au besoin une
     * alerte). SM_OK ; tout autre code arrête l'analyse (l'e-mail sera réessayé). */
    int  (*classer)(void *contexte, Arene *a, const EntreeAgents *entree, Classification *classement,
                    const char **source);
    void  *contexte_classer;

    /* Agent c : événements trouvés dans le texte (tableau dans l'arène). Un type inconnu ou une
     * source autre que "ics", "texte", "utilisateur" : SM_ERR_ARGUMENT. Puis chaque événement
     * est borné (revue p3-core) : source forcée à "texte", UID vide, SEQUENCE, exception et
     * occurrence à 0 (il ne remplace ni n'annule aucune invitation) ; début hors de l'an 1 à
     * l'an 9999 : écarté ; fin hors bornes ou pas après le début : sans fin. Leur priorité est
     * recalculée à l'étape 5. Une alerte haute ajoutée par le crochet met l'e-mail en
     * quarantaine, sans événement ni annulation. Jamais appelé pour un e-mail en quarantaine ;
     * pour un e-mail SUSPECT, appelé avec entree->suspect = 1 (sans IA) : ses événements sont
     * retenus comme ceux de ses .ics. SM_OK ; tout autre code arrête l'analyse. */
    int  (*evenements)(void *contexte, Arene *a, const EntreeAgents *entree,
                       EnregistrementEvenement **evts, size_t *nb);
    void  *contexte_evenements;
} CrochetsAgents;

typedef struct {
    const ConfigSecurite      *securite;          /* NULL : securite_config_defaut */
    const ReglesOrchestrateur *regles;            /* NULL : regles_par_defaut(), usage non compté */
    const char                *empreinte;         /* clé de l'e-mail (empreinte.h), obligatoire */
    const char                *empreinte_contenu; /* NULL : inconnue */
    int64_t                    reception;         /* date de réception, secondes UTC ; <= 0 ou
                                                     après l'an 9999 : maintenant. C'est le
                                                     « maintenant » de l'agent d */
    const AlerteSecu          *alertes_amont;     /* couche et règle statiques ; ajoutées à celles de la
                                                     sécurité avant la décision du statut */
    size_t                     nb_alertes_amont;  /* au plus ORCHESTRATEUR_ALERTES_AMONT_MAX */
    CrochetsAgents             agents;            /* agents_ia.h ; tous NULL : règles seules */
} OptionsOrchestrateur;

/* Tout à zéro (crochets NULL). */
void orchestrateur_options_defaut(OptionsOrchestrateur *o);

typedef struct {
    RapportSecurite          securite;       /* étape 1 (libéré par orchestrateur_liberer) */
    Classification          *classement;     /* étapes 2 et 3 (arène) */
    const char              *source;         /* "regle" | "ia" (statique) */
    const char              *statut;         /* "traite" | "a_verifier" | "quarantaine" (statique) */
    EnregistrementEvenement *evenements;     /* étapes 4 et 5 (arène) */
    size_t                   nb_evenements;
    AnnulationEvenement     *annulations;    /* UID annulés, série ou occurrence (arène) */
    size_t                   nb_annulations;
    int                      evenements_retenus; /* 1 : événements retenus, annulations écartées
                                                    (étape 4) */
    int64_t                 *regles_utilisees;
    size_t                   nb_regles_utilisees;
    Alerte                  *alertes;        /* toutes les alertes, prêtes pour le stockage */
    size_t                   nb_alertes;
    EnregistrementEmail      enregistrement; /* ce qu'écrit l'étape 6 (pointe dans l'arène et dans
                                                securite : valable jusqu'à orchestrateur_liberer) */
} ResultatOrchestrateur;

/*
 * Étapes 1 à 5 pour l'e-mail e (mime_analyser a rendu SM_OK). Tout est alloué dans a (en général
 * e->arene), sauf la liste d'alertes du rapport de sécurité (orchestrateur_liberer). *r est
 * toujours initialisé : orchestrateur_liberer peut être appelée même après une erreur.
 * SM_OK ; SM_ERR_ARGUMENT (a, e, o, r ou o->empreinte NULL, trop d'alertes amont) ;
 * SM_ERR_MEMOIRE ; ou le code d'erreur d'un crochet. Après une erreur, rien n'est à enregistrer.
 */
int orchestrateur_analyser(Arene *a, const Email *e, const OptionsOrchestrateur *o,
                           ResultatOrchestrateur *r);

/* Étape 6 : stockage_enregistrer(r->enregistrement, r->alertes) ; mêmes codes (SM_ERR_DOUBLON…). */
int orchestrateur_enregistrer(Stockage *s, const ResultatOrchestrateur *r, int64_t *id);

void orchestrateur_liberer(ResultatOrchestrateur *r);   /* accepte NULL */

#endif
