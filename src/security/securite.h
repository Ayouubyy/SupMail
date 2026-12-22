/*
 * securite.h — les couches de sécurité (cahier des charges §7.1 à §7.5) en une seule étape.
 *
 * securite_analyser fait passer un e-mail déjà analysé (mime_analyser a rendu SM_OK) par, dans
 * l'ordre du plan de la phase 2 :
 *   D. la porte (§7.1, porte.h) : taille et nombre des pièces jointes, en-têtes exigés ; plus les
 *      pièces que la macro n'a pas exportées (en-têtes X-SupMail-PJ-Ignoree, jamais crus dans une
 *      copie importée) : elles restent dans Outlook sans être passées par le pare-feu, règle
 *      « pj_non_analysee » (moyenne : à vérifier) et verdict « non_analyse » ;
 *   A. le pare-feu des pièces jointes (§7.2, pieces.h), pour chaque pièce, avec un budget de
 *      décompression partagé par tout l'e-mail et les seuils ZIP de la configuration. Les pièces
 *      d'un message/rfc822 de l'e-mail sont déjà dans e->pieces (mime.c lit un niveau). Tout autre
 *      message joint, que mime.c garde opaque, est relu ici (mime_analyser) et ses pièces
 *      analysées : un message dans un message transféré, une pièce de type message/… (global…) ou
 *      nommée .eml, .mht, .mhtml (la macro exporte une pièce de fichier avec le type annoncé par
 *      l'expéditeur, souvent application/octet-stream), ou une pièce dont le contenu commence par
 *      des en-têtes d'e-mail. Au-delà du rang SECURITE_NIVEAUX_MESSAGES, un message n'est plus
 *      relu : il est bloqué (message_trop_imbrique). Un message qui se présente comme tel (type ou
 *      extension) mais ne commence pas par un en-tête n'est pas sain : non_inspectable (moyenne).
 *      Le verdict le plus grave d'une pièce contenue remonte au message qui la contient (« message
 *      transféré : … ») : un message qui porte un exécutable est lui-même bloqué. Une pièce plus
 *      grosse que la limite de la porte est bloquée sans être lue ;
 *   C. la vérification de l'expéditeur (§7.4, expediteur.h) ;
 *   B. le pare-feu d'extraction (§7.3, extraction.h) puis le masquage (§7.5, masquage.h) :
 *      l'extrait enregistré est le texte nettoyé (texte caché, commentaires, invisibles, sosies),
 *      dont les formules d'injection ont été cherchées, masqué puis coupé à 1 500 caractères.
 *
 * Statut : une alerte haute → "quarantaine" ; sinon une alerte moyenne → "a_verifier" ; sinon
 * "recu" (une alerte basse n'est qu'une information).
 * SUSPECT (règle R9 des revues) : une alerte moyenne ou haute des couches « pj » (7.2) ou
 * « expediteur » (7.4), ou TexteNettoye.suspect (formule d'injection, caractères « tag » ou
 * forçages de sens d'écriture dans le texte montré). Les alertes basses de l'extraction (texte
 * caché d'une lettre d'information, sosies, invisibles) ne rendent pas l'e-mail suspect, ni les
 * alertes de la porte (son statut suffit) ni celles du masquage.
 *
 * Aucune donnée personnelle dans les alertes : chaque couche n'y met que des nombres, des
 * extensions, des libellés fixes (et, pour un domaine sosie, le domaine seul).
 */
#ifndef SUPMAIL_SECURITE_H
#define SUPMAIL_SECURITE_H

#include <stddef.h>
#include <stdint.h>

#include "mime/email.h"
#include "security/expediteur.h"
#include "security/extraction.h"
#include "security/pieces.h"
#include "security/porte.h"
#include "security/rapport.h"
#include "security/zip.h"
#include "util/arene.h"

/* Couches appliquées (RapportSecurite.couches), pour l'agent e et le tableau de bord. */
#define SECURITE_PORTE       (1u << 0)   /* 7.1 */
#define SECURITE_PJ          (1u << 1)   /* 7.2 */
#define SECURITE_EXPEDITEUR  (1u << 2)   /* 7.4 */
#define SECURITE_EXTRACTION  (1u << 3)   /* 7.3 */
#define SECURITE_MASQUAGE    (1u << 4)   /* 7.5 */
#define SECURITE_TOUTES      0x1Fu

#define SECURITE_TAILLE_EMAIL_MAX ((uint64_t)25 * 1024 * 1024)  /* §7.1, vérifiée avant l'analyse */
#define SECURITE_DEBIT_MAX        50u     /* e-mails par minute (§7.1, surveillance.c) */
#define SECURITE_EXTRAIT_POINTS   1500    /* caractères de l'extrait (§7.3) */
#define SECURITE_IGNOREES_MAX     100     /* pièces non exportées gardées dans le rapport */
#define SECURITE_NIVEAUX_MESSAGES 4       /* messages transférés lus les uns dans les autres */
#define SECURITE_LISTE_MAX        256     /* entrées d'une liste de réglages */
#define SECURITE_ENTREE_MAX       255     /* octets d'une entrée de liste */

/* Tous les seuils du §7, avec les valeurs du cahier des charges (securite_config_defaut). Les
 * seuils réglables (page Réglages) et les listes de l'expéditeur sont lus dans la table reglages
 * par reglages_charger_securite (intake/reglages.h). */
typedef struct {
    uint64_t         taille_email_max;   /* 25 Mio : fichier .eml (traitement.c, avant l'analyse) */
    ConfigPorte      porte;              /* 20 Mio par pièce jointe, 20 pièces jointes */
    SeuilsZip        zip;                /* 100:1, 500 Mio annoncés, 1 000 fichiers, 2 niveaux */
    unsigned         debit_max;          /* 50 e-mails par minute (surveillance.c) ; 0 : sans limite */
    ConfigExpediteur expediteur;         /* domaines de confiance, noms protégés (non possédés) */
} ConfigSecurite;

void securite_config_defaut(ConfigSecurite *c);

/*
 * Remplace les listes de l'expéditeur par des valeurs de réglages (domaines_confiance,
 * noms_proteges) : une entrée par ligne, blancs autour retirés, lignes vides ignorées, copies dans
 * l'arène. Une valeur NULL garde la liste actuelle ; une valeur vide donne une liste vide (choix de
 * l'utilisateur). Au plus SECURITE_LISTE_MAX entrées de SECURITE_ENTREE_MAX octets : les suivantes,
 * et les entrées plus longues, sont ignorées. SM_OK, SM_ERR_ARGUMENT, SM_ERR_MEMOIRE.
 */
int securite_config_listes(ConfigSecurite *c, Arene *a, const char *domaines, const char *noms);

/* Pièce que la macro n'a pas exportée (X-SupMail-PJ-Ignoree). */
typedef struct {
    char       *nom;      /* nom décodé (RFC 2047), arène : enregistré, jamais journalisé */
    const char *raison;   /* "taille", "type", "erreur" ou "inconnue" (statique) */
} PieceIgnoree;

typedef struct {
    ListeAlertes       alertes;        /* toutes les couches, dans l'ordre (securite_liberer) */
    Gravite            gravite;        /* la plus haute, 0 s'il n'y a aucune alerte */
    const char        *statut;         /* "recu" | "a_verifier" | "quarantaine" (statique) */
    int                suspect;        /* 0 ou 1, règle R9 */
    unsigned           couches;        /* SECURITE_* des couches appliquées */
    VerdictPiece      *verdicts;       /* un par pièce de e, dans l'ordre (arène) ; NULL si aucune */
    size_t            *conteneurs;     /* un par pièce : 0 = pièce de l'e-mail, k = pièce du message
                                          transféré e->pieces[k - 1] (arène) ; NULL si aucune */
    PieceIgnoree      *ignorees;       /* (arène) */
    size_t             nb_ignorees;    /* au plus SECURITE_IGNOREES_MAX */
    char              *extrait;        /* nettoyé, masqué, coupé (arène) : ce qui est enregistré */
    char              *objet_masque;   /* objet nettoyé et masqué (pour l'IA) */
    char             **noms_masques;   /* noms de pièces nettoyés et masqués, un par pièce */
    ResultatExpediteur expediteur;
    TexteNettoye       texte;          /* sortie du pare-feu d'extraction : NON masquée */
} RapportSecurite;

/*
 * Analyse e (c NULL : securite_config_defaut). Tout ce que le rapport pointe vit dans l'arène a,
 * sauf la liste des alertes (securite_liberer). *r est toujours initialisé : securite_liberer
 * peut être appelée même après une erreur.
 * SM_OK ; SM_ERR_ARGUMENT (a, e ou r NULL) ; SM_ERR_MEMOIRE (le rapport est alors incomplet :
 * l'appelant réessaie plus tard, l'e-mail n'est pas enregistré).
 */
int securite_analyser(Arene *a, const Email *e, const ConfigSecurite *c, RapportSecurite *r);

void securite_liberer(RapportSecurite *r);   /* accepte NULL */

#endif
