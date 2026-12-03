/*
 * regles.h — classificateur à règles, sans IA (agent a ; cahier des charges F5, F6, F8, §8).
 *
 * Chaque indice ajoute des points à une catégorie ; le meilleur score gagne. À égalité : la
 * catégorie dont le plus fort indice de règle ou de mot-clé est le plus fort (expéditeur 6,
 * domaine 3, un mot-clé : ses points dans l'objet, le texte et le nom ; un bonus de structure
 * ne compte pas), puis la première dans l'ordre de l'énumération Categorie.
 *
 *   1. Règles de la base (table regles), passées par l'appelant :
 *        expediteur  adresse exacte de l'expéditeur (casse ignorée)                        +6
 *        domaine     domaine de l'expéditeur, ou l'un de ses sous-domaines                  +3
 *                    (sans catégorie, c.-à-d. INCONNU : domaine de l'école, comme supcom.tn)
 *        mot_cle     cherché comme un mot-clé intégré (objet, texte), et en plus dans le nom
 *                    affiché de l'expéditeur (+3) : « GDG », « ENACTUS »…
 *      Une règle dont le champ, la valeur ou la catégorie n'a pas de sens est ignorée.
 *   2. Mots-clés intégrés par catégorie, en français et en anglais (annexe du plan de la phase 3) :
 *      +2 dans l'objet, +1 dans le texte nettoyé ; un mot-clé compte une fois par champ. Une règle
 *      mot_cle qui s'écrit comme un mot-clé intégré le remplace (pas de double compte).
 *   3. Structure :
 *        - domaine supcom.tn ou un sous-domaine (ou domaine d'une règle sans catégorie) :
 *          +1 à COURS, DEVOIR, EXAMEN et ADMINISTRATION ;
 *        - pièce .ics jointe (ou text/calendar) : +2 ÉVÉNEMENT ;
 *        - en-tête List-Unsubscribe, ou mot « désabonner » / « unsubscribe » : +3 PUBLICITÉ
 *          (une fois) ;
 *        - adresse personnelle (gmail.com, yahoo.*, hotmail.*, outlook.*) sans aucun autre
 *          indice : PERSONNEL (1 point).
 *
 * confiance = 0,5 + 0,5 × (meilleur − second) / (meilleur + 1), au plus 0,95 ; au moins 0,9 quand
 * une règle d'expéditeur et un mot-clé (objet ou texte) désignent la catégorie retenue (« règle
 * très sûre », §8). Aucun indice : INCONNU, confiance 0,3. E-mail signalé par la sécurité
 * (suspect ≠ 0) : SUSPECT, confiance 1,0, quels que soient les autres indices (F8).
 *
 * Comparaison des mots (mots-clés intégrés et règles mot_cle) :
 *   - accents et casse ignorés (« CONTRÔLE » = « controle »), œ = oe ; apostrophes, tirets, blancs
 *     et ponctuation séparent les mots ; caractères invisibles et accents combinants ignorés ;
 *   - mots entiers : « cours » n'est pas trouvé dans « parcours » ni « concours » ; lettres et
 *     chiffres sont des mots distincts (« TP3 » contient « tp ») ; « % » est un mot à lui seul,
 *     mais dans un texte seulement juste après un nombre (« -40 % », « 40% ») et hors encodage
 *     d'URL (« 19%3a », « Sousse%2C » : « % » suivi de deux chiffres hexadécimaux) ;
 *   - pluriels (décision R6) : un mot-clé ne perd jamais son s ou x final (« MLS » n'est pas
 *     « ML », « soldes » n'est pas « solde ») ; un mot du texte est cherché tel qu'il est écrit,
 *     puis, s'il a au moins 4 lettres, sans son s ou x final (« examens » = « examen », « comptes
 *     rendus » = « compte rendu », mais « TPs » ne devient pas « tp » : « tps » est un mot-clé) ;
 *   - le plus long mot-clé l'emporte à une position donnée : « emploi du temps » (ADMINISTRATION)
 *     cache « emploi » (OPPORTUNITÉ), « devoir surveillé » cache « devoir » ; quelques expressions
 *     courantes ne comptent pour rien (« bonne journée », « au cours de », « bonne lecture », « les
 *     courses »).
 *   Seuls les REGLES_OBJET_MAX premiers octets de l'objet et du nom affiché, et REGLES_TEXTE_MAX du
 *   texte, sont lus.
 *
 * Étiquettes : jusqu'à 5 mots-clés trouvés, ceux de la catégorie retenue d'abord (les plus forts
 * en tête). Justification : en français, 120 points de code au plus, les indices de la catégorie
 * retenue du plus fort au plus faible séparés par « + » (« expéditeur connu scolarite@… + mots-clés
 * « attestation », « frais » »). Jamais de lien (rien qui contienne « :// », « www. », « http: »,
 * « https: » ou « mailto: ») ni d'adresse complète (une règle d'expéditeur est citée « partie@… ») ;
 * une valeur de règle qui en contient, ou des caractères de contrôle, n'est ni citée ni étiquette.
 */
#ifndef SUPMAIL_REGLES_H
#define SUPMAIL_REGLES_H

#include <stddef.h>

#include "agents/categories.h"
#include "mime/email.h"

#define REGLE_CHAMP_EXPEDITEUR "expediteur"
#define REGLE_CHAMP_DOMAINE    "domaine"
#define REGLE_CHAMP_MOT_CLE    "mot_cle"

#define REGLES_OBJET_MAX       4096    /* octets lus de l'objet et du nom affiché */
#define REGLES_TEXTE_MAX       65536   /* octets lus du texte nettoyé */
#define REGLES_MOTS_CLES_MAX   1000    /* règles mot_cle prises en compte, les suivantes sont ignorées */
#define REGLES_MOT_CLE_OCTETS  128     /* une règle mot_cle plus longue est ignorée… */
#define REGLES_MOT_CLE_MOTS_MAX 12     /* …ou de plus de mots (borne le travail par position du texte) */

#define CLASSIFICATION_ETIQUETTES_MAX       5
#define CLASSIFICATION_ETIQUETTE_OCTETS     32
#define CLASSIFICATION_JUSTIFICATION_POINTS 120

typedef struct {
    const char *champ;      /* REGLE_CHAMP_* ; une autre valeur (ou NULL) : règle ignorée */
    const char *valeur;     /* adresse, domaine ou mot-clé, en UTF-8 */
    Categorie   categorie;  /* INCONNU n'a de sens que pour un domaine (domaine de l'école) */
} RegleClassement;

typedef struct {
    Categorie categorie;
    char      etiquettes[CLASSIFICATION_ETIQUETTES_MAX][CLASSIFICATION_ETIQUETTE_OCTETS]; /* UTF-8 */
    int       nb_etiquettes;
    float     confiance;                                       /* entre 0 et 1 */
    char      justification[364];   /* 120 points de code × 3 octets au plus + NUL */
} Classification;

/*
 * Classe un e-mail. texte_nettoye est le texte sorti du pare-feu d'extraction (§7.3), NULL s'il
 * n'y en a pas : le corps brut de e n'est jamais lu (il peut cacher du texte). Les champs de e
 * peuvent être NULL (e-mail reconstitué depuis la base). regles peut être NULL si nb vaut 0.
 *   SM_OK : *out est rempli.
 *   SM_ERR_ARGUMENT : e ou out NULL, ou regles NULL avec nb > 0 (*out inchangé).
 *   SM_ERR_MEMOIRE : *out vaut INCONNU (confiance 0,3).
 */
int regles_classer(const Email *e, const char *texte_nettoye, int suspect,
                   const RegleClassement *regles, size_t nb, Classification *out);

/* Comme regles_classer ; en plus, si declenchees n'est pas NULL (nb cases), declenchees[i] reçoit
 * 1 si la règle i a donné des points à la catégorie retenue, 0 sinon (pour tenir à jour
 * regles.utilisations). Toutes les cases valent 0 pour un e-mail SUSPECT ou en cas d'erreur. */
int regles_classer_detail(const Email *e, const char *texte_nettoye, int suspect,
                          const RegleClassement *regles, size_t nb, Classification *out,
                          unsigned char *declenchees);

/* Comme regles_classer_detail ; en plus, si tres_sure n'est pas NULL, il reçoit 1 quand une
 * règle d'expéditeur et un mot-clé (objet ou texte) désignent la catégorie retenue (« règle très
 * sûre », §8 : elle l'emporte sur l'IA en cas de désaccord), 0 sinon (SUSPECT, aucun indice et
 * erreurs compris). La confiance ne suffit pas à le savoir : beaucoup de mots-clés sans règle
 * d'expéditeur montent aussi à 0,9. */
int regles_classer_sure(const Email *e, const char *texte_nettoye, int suspect,
                        const RegleClassement *regles, size_t nb, Classification *out,
                        unsigned char *declenchees, int *tres_sure);

/* Règles installées dans une base neuve : scolarite@supcom.tn → ADMINISTRATION, le domaine
 * supcom.tn (sans catégorie) et les noms des clubs (GDG, ENACTUS, IEEE, Junior Entreprise, MLS,
 * SC) → CLUB. *nb (s'il n'est pas NULL) reçoit leur nombre. */
const RegleClassement *regles_par_defaut(size_t *nb);

#endif
