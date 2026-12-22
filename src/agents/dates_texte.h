/*
 * dates_texte.h — dates écrites en français dans le texte d'un e-mail (F11, agent c, partie règles).
 *
 * Formes reconnues (accents et casse ignorés) :
 *   - « le 15 novembre », « 15 novembre 2026 », « le 1er déc. », « le lundi 7 décembre » ;
 *     mois abrégés janv. févr. avr. juil. sept. oct. nov. déc., jours abrégés lun. mar. mer.
 *     jeu. ven. sam. dim. (seulement devant une date) ;
 *   - « 15/11 », « 15/11/2026 », « 15/11/26 », « 15-11-2026 », « 15.11.2026 », « 2026-11-15 » ;
 *     « 5/12 » seul (une fraction ?) n'est retenu qu'avec un article, un jour de la semaine,
 *     un mot comme « avant » (même suivi de « : » : « Date limite : 5/12 ») ou une heure ;
 *   - « du 3 au 5 décembre », « du lundi 7 au vendredi 11 décembre », « les 12-13 décembre »
 *     (tiret collé) : journées entières, la fin est le lendemain du dernier jour (une heure
 *     éventuelle est ignorée) ;
 *   - « aujourd'hui », « demain », « après-demain », « ce vendredi » (aujourd'hui compris),
 *     « mardi prochain » (le prochain mardi après aujourd'hui) ; « de demain » (« les métiers
 *     de demain ») n'est retenu que si une heure suit, ou après « à partir », « à compter » ou
 *     une séance (« le TP de demain », « l'examen de demain ») ;
 *   - l'heure juste après la date (un lieu peut s'intercaler : « le 3 décembre en amphi A à
 *     9h » ; « : » ou un tiret aussi : « lundi 7 décembre : 9h-11h » ; « matin », « soir » ou
 *     « après-midi » aussi : « demain matin à 9h »), ou juste avant, sur la même ligne :
 *     « à 9h », « 9h30 », « 9 h 30 », « 14:30 », « à midi », « jusqu'à 23h59 », « de 10h à
 *     12h », « 14h-16h », « entre 14h et 16h », « de 8 à 10h » (un nombre sans « h » ne
 *     commence une plage qu'après « de » ou « entre » : « salle 2 à 14h » vaut 14h ; les
 *     minutes de « 14 h 30 » sont sur la même ligne) ;
 *     une heure impossible (« 24h », « 9h60 ») laisse la date sans heure ;
 *   - le lieu de la même phrase (de préférence après la date) : « salle B12 », « amphi A »,
 *     « labo 3 », « bloc E », « salle n°12 », « labo Réseaux 2 », « salle 12 du bloc B »,
 *     « salles B12, B13 et B14 » ;
 *   - formulaire d'annonce : après une ligne « Date : 15/12/2026 », les lignes « Heure : 10h00 »
 *     et « Lieu : Amphi A » (dans les deux lignes suivantes, sans ligne vide) donnent l'heure et
 *     le lieu qui manquent ;
 *   - reports (phase 4) : « L'examen du 16 décembre est reporté au 18 » donne le 16 avec
 *     reportee = 1 et le 18 actif. Mots : reporté, repoussé, décalé, déplacé, reprogrammé,
 *     avancé, report (pas après « se », « en » ni une apostrophe : « se déplace », « en
 *     avance »). L'ancienne date est la date lue juste avant le mot, dans la même phrase, quand
 *     une nouvelle date suit le mot dans cette phrase et que, entre les deux dates, le mot est un
 *     verbe (auxiliaire au plus deux mots avant : « est reporté », « a été avancé », « est annulé
 *     et reporté ») ou est suivi de « au » (« DS du 16 reporté au 18 », « report au 18 »), sans
 *     négation (ne, n', pas, sans, aucun, non, jamais) ni autre proposition (mais, tandis,
 *     cependant, toutefois ; virgule, « et » ou « ou » suivis d'un article ou d'un pronom) : pas
 *     « n'est pas reporté », « sans report possible, et les soutenances », « le groupe avancé ».
 *     « au 18 » (« au vendredi 18 », sans mois) prend le mois de l'ancienne date, ou le suivant
 *     (le précédent pour « avancé », le plus proche pour « décalé »), aux mêmes conditions ;
 *     « est reporté du 16 au 18 décembre » (auxiliaire juste avant) ou
 *     « report du 16 au 18 » donne deux dates, pas une plage, sauf pour « avancé » (à rebours) ;
 *     « niveau avancé du 14 au 18 », « horaires décalés du 14 au 18 » restent des plages ;
 *     « le 18 décembre au lieu du 16 décembre » marque le 16. Sans nouvelle date
 *     (« reporté à une date ultérieure »), rien n'est marqué. Une ancienne date qui répète une
 *     date déjà lue (autre rendez-vous possible) n'est pas marquée ; une date marquée n'est
 *     complétée par aucune répétition. Limites : seule la dernière date avant le mot est marquée
 *     (« les DS du 14 et du 16 sont reportés au 18 » laisse le 14) ; un report écrit avant les
 *     deux dates (« Report : le DS du 16 aura lieu le 18 ») ou dans un autre e-mail n'est pas vu ;
 *     « Examen reporté du 16 au 18 » (sans auxiliaire) reste une plage, « le DS du 16 décembre
 *     et le TP sont reportés au 18 » (« et le ») ne marque rien : dans le doute, l'ancienne date
 *     reste active.
 *
 * Message cité (réponse, transfert) : ses en-têtes ne sont pas des événements. Sont sautés les
 * lignes qui commencent par « > », la ligne « Le … a écrit : » / « On … wrote: » (même coupée en
 * deux lignes) et le bloc de lignes « De : … Envoyé : … À : … Objet : … » / « From: … Sent: … »
 * (une suite de lignes à étiquette qui contient « Envoyé : » ou « Sent: », ou « De : » et une
 * ligne « Date : » avec l'heure d'envoi « 09:15 » ; une note de service « De : … Date :
 * 15/12/2026 » reste lue). Le texte cité sans « > » (corps d'un message Outlook cité) reste lu.
 *
 * Fuseau : Africa/Tunis, UTC+1 toute l'année (pas d'heure d'été en Tunisie depuis 2009).
 * Année absente : la première date valide à partir de la veille de `maintenant` (un e-mail de
 * décembre qui parle du « 10 janvier » vise l'année suivante ; « 29 février » vise la prochaine
 * année bissextile). Les jours relatifs partent de la date de `maintenant` à Tunis.
 * Limite connue (règle du plan) : une date passée écrite sans année (« les notes du DS du 28
 * novembre », envoyé le 3 décembre) tombe l'année suivante, à près d'un an, et le garde « plus
 * d'un an » ne l'écarte pas. Prendre plutôt l'occurrence la plus proche est à décider avec le plan.
 *
 * Le texte peut être hostile : octets UTF-8 invalides ignorés, aucune allocation, coût linéaire
 * en la taille du texte (le titre et le lieu ne regardent que quelques centaines d'octets autour
 * de chaque date ; un mot, un nombre ou des blancs de plus de 1 Ko sont lus par morceaux et
 * séparent les expressions, si bien qu'aucun regard en avant ne parcourt un mot géant).
 */
#ifndef SUPMAIL_DATES_TEXTE_H
#define SUPMAIL_DATES_TEXTE_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int64_t debut;         /* secondes UTC ; minuit à Tunis si l'heure n'est pas connue */
    int64_t fin;           /* secondes UTC, fin exclue ; 0 si le texte ne donne pas de fin */
    int     journee;       /* 1 : journée entière (aucune heure trouvée, ou plage de jours) */
    int     heure_connue;  /* 1 : une heure a été trouvée (toujours l'inverse de journee) */
    char    lieu[64];      /* « salle B12 » tel qu'écrit (blancs réduits) ; vide si aucun */
    char    titre[160];    /* la phrase qui contient la date, sans ses dates, heures et lieux ni
                              les mots qui les introduisent (« DS de traitement du signal ») ;
                              vide s'il n'en reste rien d'utile (« Rappel : ») : l'appelant
                              prend alors l'objet de l'e-mail */
    size_t  pos;           /* position (octets) du début de la date dans le texte */
    int     reportee;      /* 1 : ancienne date d'un report (voir plus haut) ; l'appelant ne la garde
                              pas active */
} DateTexte;

/*
 * Extrait les dates de texte (UTF-8 terminé par NUL), dans l'ordre du texte.
 * maintenant : date de référence en secondes UTC (date d'envoi de l'e-mail), de 1970 à 9999.
 * Écrit au plus max dates dans out ; les suivantes sont ignorées. Une même date (mêmes début,
 * fin et précision) n'est rendue qu'une fois, complétée du lieu ou du titre d'une répétition.
 * *nb reçoit le nombre de dates écrites. Le coût croît aussi avec max : prévoir quelques dizaines.
 * Renvoie SM_OK, ou SM_ERR_ARGUMENT (texte ou nb NULL, out NULL avec max > 0, maintenant hors
 * bornes ; *nb vaut alors 0 s'il n'est pas NULL).
 */
int dates_texte_extraire(const char *texte, int64_t maintenant, DateTexte *out, size_t max,
                         size_t *nb);

#endif
