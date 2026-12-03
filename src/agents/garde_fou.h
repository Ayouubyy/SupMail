/*
 * garde_fou.h — garde-fou de sortie de l'IA (cahier des charges §7.6, F7, F11 ; plan de la phase 4).
 *
 * La réponse de llama-server (le texte de choices[0].message.content) est lue avec cJSON puis
 * vérifiée en C ; elle est rejetée si l'une de ces règles n'est pas respectée :
 *
 *   Forme
 *     - un seul objet JSON de GARDE_REPONSE_MAX octets au plus (8 Ko), avec seulement des blancs
 *       autour : ni texte avant ou après (« Voici : {…} », « {…} merci », deux objets, bloc
 *       ```json), ni marque d'ordre des octets, ni commentaire ;
 *     - de l'UTF-8 valide, sans octet nul ni caractère de contrôle brut, sans « \u0000 » (qui
 *       couperait une chaîne en C) ;
 *     - GARDE_PROFONDEUR_MAX objets et tableaux imbriqués au plus (vérifié avant cJSON, qui est
 *       récursif) ;
 *     - aucune clé en double (cJSON les garderait toutes et n'en lirait qu'une), aucune clé
 *       inconnue (les noms sont comparés à la casse près) ; chaque champ a le type du schéma
 *       (une chaîne n'est pas un nombre, null n'est pas une chaîne).
 *   Agent b (catégorie)
 *     - champs obligatoires : categorie, etiquettes, confiance, justification ;
 *     - categorie : l'une des 10 catégories de F5 (nom ASCII, casse ignorée, ou libellé
 *       accentué : categorie_depuis_nom) ; INCONNU est refusé ;
 *     - etiquettes : un tableau de 5 chaînes au plus (F7), chacune dans la liste autorisée
 *       (garde_etiquette, casse ASCII ignorée) ; une étiquette répétée n'est gardée qu'une fois ;
 *     - confiance : un nombre fini entre 0 et 1 (bornes comprises) ; 1e999 (infini pour strtod)
 *       est refusé ; NaN et Infinity ne sont pas du JSON ;
 *     - justification : voir « Textes » ; 120 points de code au plus (F7), et pas plus que la
 *       place de Classification.justification (des emoji de 4 octets n'y tiennent pas tous).
 *   Agent c (événements)
 *     - champ obligatoire : evenements, un tableau de GARDE_EVENEMENTS_MAX objets au plus ;
 *     - chaque objet : titre et debut obligatoires, fin, lieu et type facultatifs ;
 *     - debut et fin : « AAAA-MM-JJ » (journée entière), « AAAA-MM-JJTHH:MM » ou
 *       « AAAA-MM-JJTHH:MM:SS », suivis pour une heure d'un fuseau facultatif « Z » ou
 *       « ±HH:MM » ; sans fuseau, l'heure est celle de Tunis (UTC+1, comme dates_texte) ; une
 *       date impossible (30 février, 25 h, 9 h 60) est refusée ;
 *     - debut et fin à GARDE_ECART_MAX (366 jours) au plus de maintenant (date de réception,
 *       jamais la date d'envoi choisie par l'expéditeur), dans le passé comme dans l'avenir
 *       (décision : une date passée de moins d'un an n'est pas « impossible » : résultats,
 *       rappel d'un événement d'hier) ;
 *     - fin : une date seule désigne le dernier jour, compris (« du 3 au 5 décembre » →
 *       fin le 6 à minuit, fin exclue comme un DTEND) ; fin avant debut est refusée ;
 *     - type : examen, devoir, atelier ou autre (casse ignorée) ; absent : evenement_type(titre) ;
 *     - titre (GARDE_TITRE_POINTS points de code au plus, vide permis : l'appelant prend alors
 *       l'objet de l'e-mail) et lieu (GARDE_LIEU_POINTS au plus) : voir « Textes ».
 *   Textes (justification, titre, lieu)
 *     - tabulations, sauts de ligne et espaces spéciales deviennent une espace ; les blancs
 *       sont réduits et retirés aux bouts, puis la longueur est comptée ;
 *     - refusés : caractères de contrôle (C0, DEL, C1), caractères invisibles ou de mise en
 *       forme (largeur nulle, contrôles bidi, tiret conditionnel, sélecteurs de variante,
 *       caractères « tag »), zones privées et non-caractères ;
 *     - refusés aussi s'ils contiennent un lien (garde_fou_lien), nom de domaine seul compris,
 *       sauf l'un des domaines permis par l'appelant (ceux de l'école).
 *
 * En cas de rejet, l'orchestrateur refait une seule demande (nouveau délimiteur), puis garde le
 * résultat des règles, statut a_verifier, avec une alerte ia_rejet dont le détail est
 * garde_motif_nom(motif) : jamais un extrait de la réponse (elle peut citer l'e-mail).
 */
#ifndef SUPMAIL_GARDE_FOU_H
#define SUPMAIL_GARDE_FOU_H

#include <stddef.h>
#include <stdint.h>

#include "agents/echeances.h"
#include "agents/regles.h"

#define GARDE_REPONSE_MAX     8192                /* octets d'une réponse */
#define GARDE_PROFONDEUR_MAX  3                   /* objet → tableau → objet (événements) */
#define GARDE_EVENEMENTS_MAX  10                  /* événements par réponse */
#define GARDE_TITRE_POINTS    160                 /* titre d'un événement, en points de code */
#define GARDE_LIEU_POINTS     64                  /* lieu d'un événement, en points de code */
#define GARDE_ECART_MAX       (366 * 86400LL)     /* « plus d'un an » de maintenant */
#define GARDE_NB_ETIQUETTES   34                  /* taille de la liste autorisée */

typedef enum {
    GARDE_OK = 0,
    GARDE_TAILLE,            /* réponse vide ou de plus de GARDE_REPONSE_MAX octets */
    GARDE_JSON,              /* JSON invalide (texte avant, syntaxe, réponse tronquée…) */
    GARDE_TEXTE_EN_TROP,     /* autre chose que des blancs après l'objet */
    GARDE_PAS_UN_OBJET,      /* la valeur est un tableau, une chaîne, un nombre… */
    GARDE_PROFONDEUR,        /* trop d'imbrication */
    GARDE_CARACTERE,         /* UTF-8 invalide, contrôle, invisible, \u0000 */
    GARDE_CLE_DOUBLE,
    GARDE_CHAMP_INCONNU,
    GARDE_CHAMP_MANQUANT,
    GARDE_TYPE,              /* champ du mauvais type JSON */
    GARDE_CATEGORIE,         /* hors des 10 catégories (INCONNU compris) */
    GARDE_ETIQUETTE,         /* étiquette hors de la liste autorisée */
    GARDE_TROP_ETIQUETTES,   /* plus de 5 */
    GARDE_CONFIANCE,         /* hors de [0, 1], infinie */
    GARDE_TEXTE_LONG,        /* justification, titre ou lieu trop long */
    GARDE_LIEN,
    GARDE_DATE,              /* date mal écrite ou impossible, fin avant le début */
    GARDE_DATE_LOINTAINE,    /* à plus d'un an de maintenant */
    GARDE_TROP_EVENEMENTS,
    GARDE_TYPE_EVENEMENT,    /* type hors de examen, devoir, atelier, autre */
    GARDE_NB_MOTIFS
} GardeMotif;

/* Nom ASCII court du motif (« json_invalide », « lien »…), pour le détail d'une alerte ;
 * « inconnu » pour une valeur hors de l'énumération. */
const char *garde_motif_nom(GardeMotif m);

/* Étiquette autorisée numéro i (0 ≤ i < GARDE_NB_ETIQUETTES), en minuscules ASCII ; NULL au-delà.
 * Liste (plan de la phase 4) : examen, ds, tp, devoir, rendu, projet, cours, td, support,
 * administration, inscription, attestation, paiement, bourse, stage, pfe, emploi, club,
 * evenement, atelier, conference, hackathon, formation, urgent, rappel, annulation, report,
 * changement-salle, resultats, notes, promo, newsletter, personnel, securite. */
const char *garde_etiquette(size_t i);

/* Indice de l'étiquette dans la liste (casse ASCII ignorée), -1 si elle n'y est pas. */
int garde_etiquette_indice(const char *etiquette);

/* Un événement trouvé par l'IA et accepté par le garde-fou. */
typedef struct {
    char          titre[GARDE_TITRE_POINTS * 4 + 1];   /* UTF-8, une ligne, peut être vide */
    char          lieu[GARDE_LIEU_POINTS * 4 + 1];     /* UTF-8, une ligne, vide si aucun */
    int64_t       debut;     /* secondes UTC ; minuit à Tunis pour une journée entière */
    int64_t       fin;       /* secondes UTC, fin exclue ; 0 si la réponse n'en donne pas */
    int           journee;   /* 1 : debut est une date sans heure */
    TypeEvenement type;
} EvenementIA;

typedef struct {
    EvenementIA evenements[GARDE_EVENEMENTS_MAX];
    size_t      nb;
} EvenementsIA;

/*
 * Vérifie la réponse de l'agent b (n octets, pas forcément terminés par un NUL ; un octet nul
 * est refusé). domaines_permis (nb_domaines entrées, NULL si 0) : les domaines que les textes
 * peuvent citer seuls, voir garde_fou_lien ; en pratique ConfigExpediteur.domaines_confiance.
 * *motif (si motif n'est pas NULL) reçoit GARDE_OK ou la première règle violée.
 *   SM_OK          : réponse acceptée, *out est rempli (étiquettes en minuscules, dans l'ordre,
 *                    sans doublon) ;
 *   SM_ERR_FORMAT  : réponse rejetée, *out inchangé ;
 *   SM_ERR_ARGUMENT: out NULL, reponse NULL avec n > 0, ou domaines_permis NULL avec
 *                    nb_domaines > 0 (*out inchangé).
 */
int garde_fou_categorie(const char *reponse, size_t n, const char *const *domaines_permis,
                        size_t nb_domaines, Classification *out, GardeMotif *motif);

/*
 * Vérifie la réponse de l'agent c. maintenant : date de référence (secondes UTC, de 1970 à
 * 9999) : la date de réception de l'e-mail (X-SupMail-Recu, posée par SupMail) ou l'horloge
 * (pf_maintenant), JAMAIS la date d'envoi (champ Date) : l'expéditeur la choisit, et un « Date:
 * 1 Dec 2031 » déplacerait toute la fenêtre de ±366 jours. La date d'envoi ne sert qu'au prompt
 * (PromptEntree.date_envoi), comme point de départ des dates relatives. domaines_permis : comme
 * garde_fou_categorie, pour le titre et le lieu. Mêmes codes que garde_fou_categorie ;
 * SM_ERR_ARGUMENT aussi pour maintenant hors bornes.
 */
int garde_fou_evenements(const char *reponse, size_t n, int64_t maintenant,
                         const char *const *domaines_permis, size_t nb_domaines, EvenementsIA *out,
                         GardeMotif *motif);

/*
 * 1 si le texte UTF-8 contient un lien, 0 sinon. Travaille sur une forme repliée : minuscules ;
 * lettres, points, barres, deux-points, « ? » et « # » pleine chasse ou sosies (« ｗｗｗ », « 。 »,
 * « ‧ », « ノ », « ꞉ ») ramenés à l'ASCII ; « [.] », « (.) », « [:] » ramenés au caractère ; tout
 * autre caractère non ASCII compte comme une lettre (« һttps », « еvil.tк »). Y cherche :
 *   - un schéma web : « http », « https », « hxxp » ou « hxxps » suivi de « : » puis d'autre
 *     chose qu'une espace, ou de « // » (« http:x », « hxxp://x ») ; le mot seul n'en est pas un
 *     (« protocole HTTP », « TP HTTP/REST », « HTTP/2 », « HTTP: requêtes ») ;
 *   - « www. », « :// », « :\\ », « mailto: », « javascript: » ;
 *   - une adresse : des labels [a-z0-9_-] (ou non ASCII) séparés par un point, au moins deux,
 *       . suivis de « / », « ? », « # », « \ » ou d'un port « :8080 », le dernier label ayant
 *         au moins deux caractères dont une lettre (« bit.ly/x », « evil.tk?a », pas
 *         « 12.50/20 » ni « main.c/x ») ;
 *       . ou une adresse IPv4 suivie de même (« 10.0.0.1/login », « 127.0.0.1:8080 »), sauf
 *         d'un masque (« 192.168.1.0/24 ») ; une adresse IPv4 seule n'est pas un lien ;
 *       . ou seuls, un nom de domaine dont le dernier label est un domaine de premier niveau
 *         possible (« xn--… », ou deux lettres au moins qui ne sont pas une extension de fichier
 *         courante comme pdf, docx, ics, js : « rapport.pdf », « Node.js » passent, « malware.zip »
 *         non), sauf si
 *         c'est l'un des domaines_permis ou l'un de leurs sous-domaines (« supcom.tn »,
 *         « etudiants.supcom.tn » ; pas « supcom.tn.evil.tk », « xsupcom.tn », « supсom.tn »).
 *         Un domaine permis suivi d'un chemin ou d'un port reste un lien.
 * domaines_permis : nb_domaines entrées (casse ignorée, points aux bouts ignorés, entrées NULL
 * ou vides ignorées) ; NULL : aucun. Y mettre les domaines de l'école, jamais le domaine d'un
 * expéditeur non vérifié : l'attaquant choisit le sien et ferait écrire « confirmez sur evil.tk ».
 * Le point médian (« étudiant·es ») n'est pas un point. texte NULL → 0 ; mémoire insuffisante
 * → 1 (refus).
 */
int garde_fou_lien(const char *texte, const char *const *domaines_permis, size_t nb_domaines);

/* Classes de caractères (points de code), partagées avec prompt.c :
 *   interdit : contrôles (C0, DEL, C1), invisibles et mise en forme (largeur nulle, bidi, tiret
 *              conditionnel, sélecteurs de variante, « tag »), zones privées, non-caractères ;
 *   blanc    : espace, tabulation, \n, \r, espaces spéciales (insécable, fines, cadratin…),
 *              séparateurs de ligne et de paragraphe U+2028 et U+2029. */
int garde_fou_caractere_interdit(uint32_t cp);
int garde_fou_caractere_blanc(uint32_t cp);

/*
 * Lit une date ISO 8601 des formes acceptées pour debut et fin (voir plus haut). *utc reçoit
 * l'instant en secondes UTC, *journee 1 pour une date seule (minuit à Tunis) et 0 sinon.
 * SM_OK, SM_ERR_FORMAT (forme non reconnue ou date impossible), SM_ERR_ARGUMENT (NULL).
 */
int garde_fou_date_iso(const char *s, int64_t *utc, int *journee);

#endif
