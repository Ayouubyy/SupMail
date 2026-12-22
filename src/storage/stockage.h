/*
 * stockage.h — stockage local des e-mails (base supmail.db).
 *
 * C'est la seule interface que le reste du programme voit : aucun autre
 * module n'inclut sqlite3.h. Si l'encadrant refuse SQLite, il suffit de
 * réécrire stockage_sqlite.c avec des fichiers binaires (cahier des charges §14.3).
 */
#ifndef SUPMAIL_STOCKAGE_H
#define SUPMAIL_STOCKAGE_H

#include <stddef.h>
#include <stdint.h>

#include "agents/categories.h"
#include "agents/echeances.h"
#include "agents/regles.h"
#include "mime/email.h"
#include "security/pieces.h"
#include "util/arene.h"

typedef struct Stockage Stockage;

typedef struct {
    const char *couche;    /* ex. "intake" */
    const char *regle;     /* ex. "eml_mal_forme" */
    const char *gravite;   /* "basse" | "moyenne" | "haute" */
    const char *detail;    /* jamais de donnée personnelle */
} Alerte;

/* Événement à enregistrer avec un e-mail (§9 evenements, schéma v3). */
typedef struct {
    const char   *uid;        /* UID du .ics ; NULL ou "" : sans UID */
    const char   *titre;      /* NULL : "" */
    const char   *lieu;       /* NULL ou "" : sans lieu */
    int64_t       debut;      /* secondes UTC */
    int64_t       fin;        /* secondes UTC, exclue ; fin <= debut : sans fin (NULL en base) */
    int           journee;    /* 1 : journée entière */
    TypeEvenement type;
    Priorite      priorite;   /* calculée à la réception (echeances.h) */
    const char   *source;     /* "ics" | "texte" | "utilisateur" */
    int           sequence;   /* SEQUENCE du .ics (0 sinon) */
    int           exception;  /* 1 : une occurrence d'une série (RECURRENCE-ID du .ics) */
    int64_t       occurrence; /* si exception : instant de l'occurrence visée, secondes UTC */
    int           annule;     /* 1 : enregistré annulé, jamais retenu ni rendu actif (ancienne
                                 date d'un report écrit dans le texte) */
} EnregistrementEvenement;

/* Annulation portée par un e-mail (METHOD:CANCEL, STATUS:CANCELLED…). */
typedef struct {
    const char *uid;          /* NULL ou "" : ignorée */
    int         exception;    /* 0 : tout l'événement (une série avec ses exceptions) ;
                                 1 : la seule occurrence « occurrence » de la série */
    int64_t     occurrence;
} AnnulationEvenement;

/* Ce qu'on enregistre pour un e-mail (préparé par l'intake). */
typedef struct {
    const char        *message_id;       /* NULL → "" */
    const char        *empreinte;
    const char        *expediteur;
    const char        *expediteur_nom;
    const char        *domaine;
    const char        *objet;
    const char        *extrait;
    const char        *statut;           /* "recu" | "traite" | "a_verifier" | "quarantaine" */
    int64_t            date_envoi;
    int64_t            date_reception;
    unsigned           avertissements;
    int                suspect;          /* drapeau SUSPECT du pare-feu (règle R9), 0 ou 1 */
    const PieceJointe *pieces;
    size_t             nb_pieces;
    const VerdictPiece *verdicts;        /* nb_pieces verdicts, dans l'ordre de pieces ; NULL :
                                            toutes les pièces restent « non_analyse » */
    /* Schéma v3 (phase 3). Tous facultatifs : un champ à zéro ou NULL n'écrit rien. */
    const char        *empreinte_contenu; /* empreinte_contenu (empreinte.h) ; NULL : inconnue */
    const char        *objet_masque;     /* objet nettoyé et masqué (§7.5), pour les exemples de
                                            l'IA (F17) ; NULL : "" */
    const Classification *classification; /* NULL : e-mail non classé */
    const char        *source_classification; /* "regle" | "ia" | "utilisateur" ; NULL : "regle" */
    const EnregistrementEvenement *evenements;
    size_t             nb_evenements;
    const AnnulationEvenement *annulations; /* annulations portées par cet e-mail */
    size_t             nb_annulations;
    int                evenements_retenus; /* 1 : événements retenus (voir stockage_enregistrer) */
    const int64_t     *regles_utilisees; /* regles.id dont utilisations augmente de 1 */
    size_t             nb_regles_utilisees;
} EnregistrementEmail;

/* Classification lue dans la base. */
typedef struct {
    int       presente;      /* 0 : e-mail jamais classé (enregistré avant la v3, ou illisible) */
    Categorie categorie;
    char     *etiquettes[CLASSIFICATION_ETIQUETTES_MAX];
    int       nb_etiquettes;
    double    confiance;
    char     *justification; /* "" si absente */
    char     *source;        /* "regle" | "ia" | "utilisateur" ("" si absente) */
    int64_t   maj_le;
} FicheClassification;

/* Événement lu dans la base. Les textes absents valent "". */
typedef struct {
    int64_t       id, email_id;
    char         *uid, *titre, *lieu;
    int64_t       debut;
    int64_t       fin;          /* 0 : sans fin */
    int           journee;
    TypeEvenement type;
    Priorite      priorite;     /* calculée à l'enregistrement (echeance_priorite la recalcule) */
    char         *source;
    int           sequence;
    int           annule;
    int           retenu;       /* 1 : retenu, inactif, en attente de l'étudiant (annule vaut 1) */
    int           exception;    /* 1 : une occurrence d'une série (RECURRENCE-ID) */
    int64_t       occurrence;   /* instant de l'occurrence visée (0 sans exception) */
} FicheEvenement;

/* Fin à donner à echeance_priorite : fin, ou pour une journée entière sans fin (extraite du texte)
 * le minuit suivant debut (R7 : passée seulement à la fin du jour). */
int64_t stockage_fin_effective(const FicheEvenement *e);

/* Une ligne de « supmail lister » ou des listes du tableau de bord. */
typedef struct {
    int64_t id;
    int64_t date_reception;
    char   *expediteur;
    char   *objet;
    char   *statut;
    int     nb_pieces;
    int     suspect;
    char   *expediteur_nom;
    int     ignore;                      /* « Ignorer » (F14) */
    size_t  nb_evenements;               /* événements non annulés */
    FicheClassification classification;
} ResumeEmail;

typedef struct {
    char   *nom;
    char   *type_declare;
    char   *type_reel;   /* type d'après les magic bytes, "" si non analysée */
    char   *verdict;     /* "sain" | "suspect" | "bloque" | "non_inspectable" | "non_analyse" */
    char   *raison;      /* raison du verdict, "" si saine */
    int64_t taille;
} FichePiece;

typedef struct {
    char   *couche;
    char   *regle;
    char   *gravite;
    char   *detail;
    int64_t date;
} FicheAlerte;

/* Tout ce qu'on sait d'un e-mail (« supmail afficher »). Les textes absents valent "". */
typedef struct {
    int64_t      id, date_envoi, date_reception, cree_le;
    unsigned     avertissements;
    int          suspect;
    char        *message_id, *empreinte, *expediteur, *expediteur_nom, *domaine, *objet, *extrait, *statut;
    FichePiece  *pieces;
    size_t       nb_pieces;
    FicheAlerte *alertes;
    size_t       nb_alertes;
    int          ignore;
    FicheClassification classification;
    FicheEvenement *evenements;          /* annulés compris, par date de début */
    size_t       nb_evenements;
} FicheEmail;

/* Ouvre la base, la crée au besoin et applique les étapes de schéma qui manquent (migrations.h),
 * même si un autre processus la crée au même moment. SM_ERR_BD si la base vient d'une version
 * plus récente. */
int  stockage_ouvrir(Stockage **s, const char *chemin_bd);
void stockage_fermer(Stockage *s);   /* accepte NULL */

/* Temps d'attente quand la base est occupée par un autre processus (5000 ms par défaut). */
void stockage_definir_delai_attente(Stockage *s, int ms);

int stockage_existe(Stockage *s, const char *message_id, const char *empreinte, int *existe);

/* Empreinte du contenu (empreinte_contenu) enregistrée pour (message_id, empreinte), copiée dans
 * hex, et identifiant de la ligne dans *id (id peut être NULL ; 0 si la ligne n'existe pas).
 * SM_OK ; SM_ERR_INTROUVABLE si l'e-mail n'existe pas ou n'a pas d'empreinte de contenu
 * (enregistré avant la v3) : hex vaut alors "" ; SM_ERR_BD. */
int stockage_empreinte_contenu(Stockage *s, const char *message_id, const char *empreinte,
                               char hex[65], int64_t *id);

/*
 * Enregistre en une seule transaction l'e-mail, ses pièces jointes, ses alertes et (v3) sa
 * classification, ses événements, les annulations qu'il porte et l'usage des règles.
 *   - Clé d'un événement « ics » : (UID, exception, occurrence). La série et chacune de ses
 *     exceptions (RECURRENCE-ID) sont des événements distincts. Une clé avec UID non vide
 *     n'apparaît qu'une fois par e-mail (le premier est gardé).
 *   - Annulation : les événements « ics » non annulés (ou retenus) de ce UID, venus d'un autre
 *     e-mail du MÊME expéditeur (adresse, casse ignorée), passent à annule = 1 : tous (la série et ses
 *     exceptions) pour une annulation sans exception, ceux de la même occurrence seulement pour
 *     l'annulation d'une occurrence (la série reste). Un e-mail sans adresse n'annule rien. Un
 *     tiers qui connaîtrait l'UID ne peut donc pas effacer un examen.
 *   - Mise à jour : un événement « ics » avec UID remplace (annule = 1) les événements « ics » de
 *     même clé venus d'autres e-mails du même expéditeur et dont la SEQUENCE n'est pas plus
 *     grande ; s'il en existe un de SEQUENCE plus grande, c'est le nouveau qui est enregistré
 *     annulé. Une exception ne remplace donc jamais la série, ni la série une exception.
 *   - Événements retenus (revue p3-core) : si e->evenements_retenus, e->suspect ou une
 *     classification SUSPECT, les événements sont enregistrés inactifs (annule = 1, retenu = 1),
 *     ne remplacent rien, et les annulations de e ne sont ni appliquées ni gardées. Une version
 *     retenue n'est jamais « plus récente » pour une mise à jour ; une vraie mise à jour ou
 *     annulation du même expéditeur qui la vise la rend définitivement inactive (retenu = 0).
 *     stockage_corriger_categorie et stockage_confirmer les rendent actifs.
 *   - Un événement avec annule = 1 (ancienne date d'un report) est enregistré annulé, jamais
 *     retenu : aucune correction ne le rend actif.
 *   - Statut et catégorie : ceux de e, tels quels (l'orchestrateur les décide).
 * SM_ERR_DOUBLON si (message_id, empreinte) existe déjà ; SM_ERR_ARGUMENT (catégorie, type,
 * priorité ou source invalide) ; SM_ERR_BD sinon. En cas d'échec, rien n'est écrit.
 */
int stockage_enregistrer(Stockage *s, const EnregistrementEmail *e, const Alerte *alertes,
                         size_t nb_alertes, int64_t *id);

/* Les n derniers e-mails (le plus récent d'abord), alloués dans l'arène. */
int stockage_lister(Stockage *s, int n, Arene *a, ResumeEmail **res, size_t *nb);

/* Recherche pour le tableau de bord : e-mails filtrés, le plus récent (plus grand id) d'abord. */
typedef struct {
    const char *statut;      /* NULL : tous ; sinon "recu", "traite", "a_verifier", "quarantaine" */
    int         categorie;   /* -1 : toutes ; CAT_INCONNU : INCONNU ou jamais classé */
    int64_t     decalage;    /* lignes sautées (>= 0) */
    int         limite;      /* lignes rendues au plus (1 à 1000) */
} FiltreEmails;

/* *total (s'il n'est pas NULL) reçoit le nombre de lignes qui passent le filtre.
 * SM_ERR_ARGUMENT pour un filtre invalide (statut inconnu, limite hors bornes…). */
int stockage_chercher(Stockage *s, const FiltreEmails *f, Arene *a, ResumeEmail **res, size_t *nb,
                      int64_t *total);

/* Nombre d'e-mails reçus (date_reception) strictement après depuis, par catégorie ; un e-mail
 * jamais classé compte pour INCONNU. comptes est indexé par Categorie. */
int stockage_compter_categories(Stockage *s, int64_t depuis, int64_t comptes[CAT_NB]);

/* Événements d'examen et de devoir non annulés, pas encore terminés à maintenant (comme
 * echeance_priorite avec stockage_fin_effective : fin exclue ; journée entière sans fin, terminée
 * au minuit suivant ; autre sans fin, terminé après son début), et qui commencent au plus tard à
 * horizon (en cours compris). Triés par début ; au plus 500. */
int stockage_evenements_a_venir(Stockage *s, int64_t maintenant, int64_t horizon, Arene *a,
                                FicheEvenement **evts, size_t *nb);

/* Alertes d'un e-mail, dans l'ordre d'enregistrement. */
int stockage_alertes_email(Stockage *s, int64_t id, Arene *a, FicheAlerte **alertes, size_t *nb);

/* Fiche complète, allouée dans l'arène. SM_ERR_INTROUVABLE si l'identifiant n'existe pas. */
int stockage_obtenir(Stockage *s, int64_t id, Arene *a, FicheEmail **fiche);

/* Alerte qui ne concerne aucun e-mail (limite de débit §7.1 : email_id NULL). SM_ERR_ARGUMENT si
 * al est NULL ; SM_ERR_BD si l'écriture échoue (gravité inconnue comprise). */
int stockage_ajouter_alerte(Stockage *s, const Alerte *al);

/*
 * Réglages (table reglages, clé → valeur texte). Une liste s'écrit une valeur par ligne ('\n').
 * Valeurs par défaut écrites par la migration v2 (règle R4) :
 *   domaines_confiance : supcom.tn
 *   noms_proteges      : SUP'COM, Scolarité, Scolarité SUP'COM, Direction SUP'COM,
 *                        Administration SUP'COM
 * Écrit par le tableau de bord (phase 3) :
 *   derniere_visite    : secondes UTC de la dernière visite (POST /api/visite)
 * stockage_lire_reglage : *valeur allouée dans l'arène ; SM_ERR_INTROUVABLE (et *valeur = NULL)
 * si la clé n'existe pas. stockage_ecrire_reglage crée ou remplace la valeur.
 */
int stockage_lire_reglage(Stockage *s, const char *cle, Arene *a, char **valeur);
int stockage_ecrire_reglage(Stockage *s, const char *cle, const char *valeur);

/* ---- Actions de l'étudiant (F14), journal des corrections (F15) ---- */

/*
 * Changer la catégorie (F14) : en une transaction, la classification devient (nouvelle, confiance
 * 1, source « utilisateur », étiquettes gardées), une ligne corrections (ancienne catégorie, NULL
 * si l'e-mail n'était pas classé ; nouvelle ; date) est ajoutée, et le statut devient « traite »,
 * sauf « quarantaine » qui reste (le tableau de bord ne sort pas un e-mail de quarantaine).
 * Événements (revue p3-core) : vers SUSPECT, les événements actifs de l'e-mail sont retenus
 * (annule = 1, retenu = 1 ; ceux déjà annulés restent annulés) ; vers une autre catégorie, les
 * événements retenus deviennent actifs, sauf en quarantaine, dans l'ordre d'enregistrement et
 * avec les règles de mise à jour de stockage_enregistrer (une version plus récente du même
 * expéditeur l'emporte, sinon ils remplacent les versions de même clé). Les annulations que
 * l'e-mail portait n'ont pas été gardées : elles ne sont pas rejouées.
 * SM_ERR_ARGUMENT : catégorie invalide ou INCONNU ; SM_ERR_INTROUVABLE : id inconnu ; SM_ERR_BD.
 */
int stockage_corriger_categorie(Stockage *s, int64_t id, Categorie nouvelle);

/* Confirmer (F14) : statut « traite » (sauf quarantaine : un e-mail en quarantaine y reste),
 * classification gardée, aucune correction. En une transaction, les événements retenus deviennent
 * actifs (comme stockage_corriger_categorie) si l'e-mail n'est ni en quarantaine ni classé
 * SUSPECT (ni, jamais classé, marqué suspect) : c'est le cas d'une copie au contenu différent.
 * SM_ERR_INTROUVABLE, SM_ERR_BD. */
int stockage_confirmer(Stockage *s, int64_t id);

/* Ignorer (F14) : drapeau ignore = 1, statut « traite » (sauf quarantaine, qui reste). Les
 * événements retenus le restent. Mêmes codes. */
int stockage_ignorer(Stockage *s, int64_t id);

/* Supprimer un événement détecté (F14) : annule = 1 (et retenu = 0 : un événement retenu supprimé
 * ne redevient jamais actif). La ligne reste : un même UID annulé ne revient pas tant qu'aucune
 * mise à jour n'arrive. SM_ERR_INTROUVABLE si l'événement n'existe pas. */
int stockage_supprimer_evenement(Stockage *s, int64_t id_evenement);

/* Une correction de l'étudiant, pour les exemples du prompt (F17). */
typedef struct {
    int64_t   id, email_id, date;
    int       ancienne_connue;   /* 0 : l'e-mail n'était pas classé */
    Categorie ancienne, nouvelle;
    char     *objet_masque;      /* objet nettoyé et masqué, jamais vide */
} CorrectionRecente;

/* Les n dernières corrections (la plus récente d'abord) dont l'e-mail a un objet masqué non vide
 * (e-mail enregistré en v3) et n'est pas marqué suspect par le pare-feu (emails.suspect = 0) :
 * l'objet d'un e-mail suspect peut venir d'un attaquant et ne doit pas entrer dans le prompt,
 * même après une correction de l'étudiant. n entre 0 et 1000, sinon SM_ERR_ARGUMENT. */
int stockage_corrections_recentes(Stockage *s, int n, Arene *a, CorrectionRecente **c, size_t *nb);

/* ---- Règles du classificateur (§9 regles) ---- */

typedef struct {
    int64_t   id;
    char     *champ;          /* REGLE_CHAMP_* */
    char     *valeur;
    Categorie categorie;      /* INCONNU : domaine de l'école, sans catégorie */
    char     *origine;        /* "defaut" | "manuelle" | "apprise" */
    int64_t   utilisations;
    int       active;
    int       proposee;       /* 1 : proposition (F16) qui attend la réponse de l'étudiant */
    int64_t   corrections;    /* stockage_regles_proposees seulement : corrections qui l'ont fait
                                 proposer ; 0 ailleurs */
} RegleStockee;

/* Règles (seulement les actives si actives_seulement), par id croissant. Une base neuve reçoit les
 * règles de regles_par_defaut() (origine « defaut »), écrites par la migration v3. */
int stockage_lister_regles(Stockage *s, int actives_seulement, Arene *a, RegleStockee **r,
                           size_t *nb);

/*
 * Règles apprises (F16, schéma v4). stockage_corriger_categorie compte, dans la même transaction,
 * les e-mails du même expéditeur (adresse, casse ignorée) que l'étudiant a fait passer à la même
 * catégorie (une correction qui change vraiment la catégorie, et qu'il n'a pas défaite depuis).
 * Au STOCKAGE_SEUIL_APPRENTISSAGE-ième, une règle expediteur → catégorie est proposée : origine
 * « apprise », active = 0, proposee = 1, adresse en minuscules. Une seule fois : rien si une règle
 * (expediteur, adresse, catégorie) existe déjà, ni si l'étudiant a refusé cette proposition
 * (stockage_refuser_regle). Jamais vers SUSPECT (un attaquant qui imiterait une vraie adresse
 * pourrait sinon faire retenir les événements de cet expéditeur), et les e-mails marqués suspects
 * par le pare-feu ne comptent pas (leur adresse peut être usurpée). Une règle ne fait jamais
 * baisser SUSPECT : regles_classer garde SUSPECT pour un e-mail signalé par la sécurité.
 */
/* Une adresse n'a qu'une règle expediteur active : ajouter, activer ou modifier une règle expediteur
 * qui reste active désactive, dans la même transaction, les autres règles expediteur actives de la
 * même adresse (casse ignorée). Sinon, à score égal, la catégorie qui vient d'abord dans
 * l'énumération l'emporterait et une règle apprise acceptée ne servirait jamais. */
#define STOCKAGE_SEUIL_APPRENTISSAGE 3
/* Réglage qui garde les propositions refusées : une ligne « CATEGORIE adresse » par refus. */
#define STOCKAGE_REGLES_REFUSEES     "regles_refusees"
#define STOCKAGE_REGLE_VALEUR_MAX    512    /* octets d'une valeur de règle */

/* Une règle. SM_ERR_INTROUVABLE. */
int stockage_obtenir_regle(Stockage *s, int64_t id, Arene *a, RegleStockee **r);

/* Règle ajoutée par l'étudiant : origine « manuelle », active. La valeur est gardée telle quelle
 * (l'appelant la valide et la normalise). SM_ERR_DOUBLON si une règle du même champ, de même
 * valeur (casse ASCII ignorée) et de même catégorie existe ; SM_ERR_ARGUMENT (champ inconnu,
 * valeur vide ou de plus de STOCKAGE_REGLE_VALEUR_MAX octets, catégorie invalide). */
int stockage_ajouter_regle(Stockage *s, const RegleClassement *r, int64_t *id);

/* Modifie une règle : valeur (NULL : inchangée), categorie (-1 : inchangée), active (-1 :
 * inchangé, sinon 0 ou 1). Une règle dont la valeur ou la catégorie change devient « manuelle ».
 * Toute modification répond à une proposition (proposee = 0). SM_ERR_DOUBLON, SM_ERR_INTROUVABLE,
 * SM_ERR_ARGUMENT. */
int stockage_modifier_regle(Stockage *s, int64_t id, const char *valeur, int categorie, int active);

/* Supprime une règle (sans retenir de refus). SM_ERR_INTROUVABLE. */
int stockage_supprimer_regle(Stockage *s, int64_t id);

/* Active une règle (une proposition acceptée : active = 1, proposee = 0). SM_ERR_INTROUVABLE. */
int stockage_activer_regle(Stockage *s, int64_t id);

/* Refuse une proposition : la règle est supprimée et « CATEGORIE adresse » ajouté au réglage
 * STOCKAGE_REGLES_REFUSEES, en une transaction ; elle ne sera plus proposée. SM_ERR_INTROUVABLE ;
 * SM_ERR_ARGUMENT si la règle n'est pas une proposition (proposee = 0). */
int stockage_refuser_regle(Stockage *s, int64_t id);

/* Propositions qui attendent une réponse (proposee = 1), par id croissant, avec leur nombre de
 * corrections. */
int stockage_regles_proposees(Stockage *s, Arene *a, RegleStockee **r, size_t *nb);

/* ---- Calendrier, résumé du jour et journal des alertes (phase 5) ---- */

#define STOCKAGE_PLAGE_MAX 5000   /* événements rendus par stockage_evenements_plage et _actifs */

/* Événements, annulés et retenus compris, qui chevauchent [debut, fin) : ils commencent avant fin
 * et finissent après debut (fin de l'événement exclue ; sans fin, il est ponctuel et compte si son
 * début est dans [debut, fin)). Triés par début puis id ; au plus STOCKAGE_PLAGE_MAX.
 * SM_ERR_ARGUMENT si fin <= debut. */
int stockage_evenements_plage(Stockage *s, int64_t debut, int64_t fin, Arene *a, FicheEvenement **evts,
                              size_t *nb);

/* Événements actifs (ni annulés ni retenus), triés par début puis id ; au plus STOCKAGE_PLAGE_MAX
 * (export .ics, F13). */
int stockage_evenements_actifs(Stockage *s, Arene *a, FicheEvenement **evts, size_t *nb);

/* Un événement. SM_ERR_INTROUVABLE. */
int stockage_obtenir_evenement(Stockage *s, int64_t id, Arene *a, FicheEvenement **ev);

/* Correction d'un événement par l'étudiant (10.2-edit) : titre (non NULL), lieu (NULL ou "" : sans
 * lieu), debut, fin (<= debut : sans fin), journee et priorite de ev remplacent les anciens, et
 * source devient « utilisateur ». uid, type, sequence, exception, occurrence, annule et retenu ne
 * changent pas. Une mise à jour ultérieure de l'invitation (même clé, même expéditeur) ne remplace
 * plus l'événement : elle est enregistrée annulée ; une annulation (METHOD:CANCEL) du même
 * expéditeur l'annule, elle (un examen annulé ne reste pas au calendrier).
 * SM_ERR_INTROUVABLE ; SM_ERR_ARGUMENT (titre NULL, priorité invalide). */
int stockage_modifier_evenement(Stockage *s, int64_t id, const EnregistrementEvenement *ev);

/* Nombre d'e-mails reçus (date_reception) dans [debut, fin), par catégorie ; un e-mail jamais
 * classé compte pour INCONNU. */
int stockage_compter_categories_entre(Stockage *s, int64_t debut, int64_t fin, int64_t comptes[CAT_NB]);

/* Une ligne du journal des alertes de sécurité (10.3-alerts-log). */
typedef struct {
    int64_t id;
    int64_t email_id;     /* 0 : alerte sans e-mail (limite de débit) */
    char   *couche, *regle, *gravite, *detail;
    int64_t date;
    char   *objet;        /* objet de l'e-mail ; NULL pour une alerte sans e-mail */
} AlerteJournal;

/* Alertes, la plus récente (plus grand id) d'abord : limite (1 à 1000) lignes après decalage
 * (>= 0) ; *total (s'il n'est pas NULL) reçoit leur nombre. SM_ERR_ARGUMENT. */
int stockage_lister_alertes(Stockage *s, int64_t decalage, int limite, Arene *a, AlerteJournal **t,
                            size_t *nb, int64_t *total);

/* Écrit plusieurs réglages en une seule transaction : valeurs[i] NULL supprime la clé cles[i].
 * Rien n'est écrit en cas d'échec. SM_ERR_ARGUMENT, SM_ERR_BD. */
int stockage_ecrire_reglages(Stockage *s, const char *const *cles, const char *const *valeurs, size_t nb);

/* ---- Rattrapage du classement (e-mails enregistrés avant la phase 3) ---- */

/* E-mail jamais classé (aucune ligne classifications), relu depuis la base. */
typedef struct {
    int64_t id;
    char   *expediteur, *expediteur_nom, *domaine, *objet;
    char   *extrait;      /* extrait nettoyé et masqué tel qu'enregistré ("" si vidé) */
    char   *statut;
    int     suspect;
} EmailNonClasse;

/* Au plus n (1 à 1000) e-mails jamais classés d'id > apres, par id croissant. SM_ERR_ARGUMENT. */
int stockage_non_classes(Stockage *s, int64_t apres, int n, Arene *a, EmailNonClasse **t, size_t *nb);

/* Classe un e-mail jamais classé, en une transaction : classification c (source « regle »), statut
 * (« quarantaine » et « a_verifier » restent ; sinon il devient statut), utilisations des règles
 * regles[0..nb_regles-1] augmentées de 1. SM_ERR_DOUBLON s'il est déjà classé (rien n'est écrit) ;
 * SM_ERR_INTROUVABLE ; SM_ERR_ARGUMENT (classification ou statut invalide). */
int stockage_classer(Stockage *s, int64_t id, const Classification *c, const char *statut,
                     const int64_t *regles, size_t nb_regles);

/* ---- Cache de l'IA (§9 cache_ia, phase 4) ---- */

#define STOCKAGE_CACHE_CLE_MAX     128      /* chiffres hexadécimaux minuscules */
#define STOCKAGE_CACHE_REPONSE_MAX 65536    /* octets de la réponse JSON */

/* Réponse enregistrée pour la clé (hexadécimal minuscule, 1 à STOCKAGE_CACHE_CLE_MAX chiffres),
 * allouée dans l'arène. SM_ERR_INTROUVABLE (*json = NULL) ; SM_ERR_ARGUMENT (clé invalide). */
int stockage_cache_ia_lire(Stockage *s, const char *cle, Arene *a, char **json);

/* Crée ou remplace l'entrée (date = maintenant). json doit être un texte JSON valide (objet ou
 * tableau) d'au plus STOCKAGE_CACHE_REPONSE_MAX octets, sinon SM_ERR_ARGUMENT. */
int stockage_cache_ia_ecrire(Stockage *s, const char *cle, const char *json);

#endif
