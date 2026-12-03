/*
 * ics.h — invitations iCalendar (.ics, RFC 5545), lues à la main (cahier des charges §12, F10).
 *
 * Lecture :
 *   - lignes terminées par CRLF ou LF (un CR seul fait partie de la ligne) ; une ligne qui
 *     commence par une espace ou une tabulation prolonge la précédente (dépliage, au niveau des
 *     octets) ; lignes vides sautées ; BOM UTF-8 accepté au début ;
 *   - paramètres de propriété (« DTSTART;TZID="W. Central Africa Standard Time":… »), entre
 *     guillemets ou non ; une ligne mal formée (pas de « : », nom vide, guillemet non fermé…)
 *     est ignorée ;
 *   - texte : « \\ », « \, », « \; », « \n » (ou « \N ») ; un autre « \x » reste tel quel ;
 *   - METHOD du VCALENDAR ; pour chaque VEVENT placé directement dans un VCALENDAR : UID,
 *     SUMMARY, LOCATION, DESCRIPTION, DTSTART, DTEND ou DURATION, STATUS, SEQUENCE,
 *     RECURRENCE-ID. Les composants imbriqués (VALARM, VEVENT dans un VEVENT…) et tout ce qui
 *     est hors d'un VCALENDAR sont ignorés. La première occurrence d'une propriété l'emporte
 *     (pour DTSTART, DTEND, DURATION, SEQUENCE et RECURRENCE-ID : la première valide) ;
 *   - plusieurs VCALENDAR peuvent se suivre. METHOD et les VTIMEZONE ne valent que dans le
 *     leur, où qu'ils y soient placés (avant ou après les VEVENT).
 *   Un VEVENT répétitif (RRULE) ne donne que sa première occurrence ; une exception
 *   (RECURRENCE-ID) est un VEVENT à part, avec le même UID : exception = 1, et occurrence =
 *   l'instant de l'occurrence qu'elle remplace ou annule, converti comme DTSTART (0 si la valeur
 *   est illisible : le VEVENT reste une exception). Le paramètre RANGE est ignoré.
 *
 * Heures :
 *   - « …Z » : UTC (un TZID éventuel est ignoré) ;
 *   - TZID=X : décalage TZOFFSETTO de l'observance STANDARD/DAYLIGHT du VTIMEZONE X (le premier
 *     de ce nom, comparé à l'octet près) en vigueur à cette heure locale : celle qui est entrée
 *     en vigueur le plus récemment, STANDARD à égalité ; avant toutes, la première STANDARD.
 *     Chaque observance entre en vigueur à son DTSTART, puis selon sa RRULE annuelle
 *     (FREQ=YEARLY ; BYMONTH, BYDAY comme -1SU ou SU, BYMONTHDAY, UNTIL ; INTERVAL=1 seulement ;
 *     COUNT, WKST… ignorés ; occurrence cherchée sur 3 ans au plus). Une RRULE qui ne suit pas
 *     cette forme est ignorée. Sans VTIMEZONE X utilisable : UTC si X vaut UTC, Etc/UTC, GMT
 *     ou Etc/GMT (sans casse), sinon Africa/Tunis (+01:00) ;
 *   - heure « flottante » (ni Z ni TZID) : Africa/Tunis ;
 *   - date seule (8 chiffres, avec ou sans VALUE=DATE) : journée entière, à partir de minuit à
 *     Tunis ;
 *   - années 1 à 9999, seconde 60 acceptée ; une date invalide est ignorée.
 *   Fin : DTEND s'il est valide (il l'emporte sur DURATION), sinon DURATION ; sans l'un ni
 *   l'autre, fin = debut pour une heure, debut + 1 jour pour une date seule. Une fin qui n'est
 *   pas après le début (DTEND antérieur, durée nulle ou négative) donne fin = debut, et
 *   debut + 1 jour pour une date seule (une échéance du jour court jusqu'à minuit) ; une durée
 *   qui mènerait au-delà de l'an 9999 est ignorée.
 *
 * Annulation : annule = 1 si STATUS:CANCELLED, si le VCALENDAR porte METHOD:CANCEL, ou si la
 * méthode annoncée par le Content-Type vaut CANCEL (la macro la tire de la classe du message
 * Outlook, et la ligne METHOD du fichier peut différer). C'est à l'appelant d'annuler
 * l'événement déjà connu qui a le même UID (pour une exception : la même occurrence seulement).
 *
 * Un VEVENT sans DTSTART valide est écarté, sauf s'il est annulé et a un UID (pour retrouver
 * l'événement connu) : debut = fin = 0. Un VEVENT jamais fermé (fichier tronqué) est écarté.
 */
#ifndef SUPMAIL_ICS_H
#define SUPMAIL_ICS_H

#include <stddef.h>
#include <stdint.h>

#include "agents/echeances.h"
#include "util/arene.h"

#define ICS_LIGNES_MAX       1000   /* lignes logiques lues (vides comprises ; les suites pliées
                                       ne comptent pas : base64 d'une pièce jointe, HTML…) */
#define ICS_LIGNE_MAX        8192   /* octets gardés d'une ligne dépliée (la suite est ignorée) */
#define ICS_EVENEMENTS_MAX   50     /* VEVENT par fichier (écartés compris) */
#define ICS_PROFONDEUR_MAX   8      /* composants imbriqués, VCALENDAR compris */
#define ICS_FUSEAUX_MAX      16     /* VTIMEZONE gardés par VCALENDAR (les suivants : ignorés) */
#define ICS_OBSERVANCES_MAX  16     /* STANDARD/DAYLIGHT gardés par VTIMEZONE */
#define ICS_TEXTE_POINTS_MAX 255    /* titre et lieu, en points de code */
#define ICS_DECALAGE_TUNIS   3600   /* Africa/Tunis : UTC+01:00, sans heure d'été depuis 2009 */

typedef struct {
    char          uid[256];      /* nettoyé comme le titre, sans coupe ; "" si absent ;
                                    « sha256:<64 hex> » s'il dépasse 255 octets */
    char         *titre;         /* SUMMARY : jamais NULL ("" si absent), une seule ligne */
    char         *lieu;          /* LOCATION : idem */
    char         *description;   /* DESCRIPTION : jamais NULL, garde les \n et les \t */
    int64_t       debut, fin;    /* secondes UTC ; fin >= debut */
    int           journee;       /* 1 : date seule (journée entière) */
    int           annule;        /* voir plus haut */
    int           sequence;      /* SEQUENCE (0 si absent ou invalide, plafonné à INT_MAX) */
    TypeEvenement type;          /* evenement_type(titre, description) */
    int           exception;     /* 1 : VEVENT avec RECURRENCE-ID (une occurrence d'une série) */
    int64_t       occurrence;    /* RECURRENCE-ID en secondes UTC ; 0 sans exception ou illisible */
} EvenementIcs;

/*
 * Analyse les n octets d'un fichier .ics. Les événements et leurs textes sont alloués dans a.
 * Tous les textes sont de l'UTF-8 valide (séquence invalide → U+FFFD), sans caractère de
 * contrôle (remplacé par une espace ; la description garde \n et \t) ; titre et lieu n'ont pas
 * de blancs autour et sont coupés à ICS_TEXTE_POINTS_MAX points de code.
 * methode_annoncee : paramètre method du Content-Type (insensible à la casse), ou NULL.
 *
 *   SM_OK          : *evts (NULL s'il n'y en a aucun) et *nb sont remplis ;
 *   SM_ERR_LIMITE  : plus de ICS_LIGNES_MAX lignes, de ICS_EVENEMENTS_MAX VEVENT, ou une
 *                    imbrication trop profonde : la lecture s'arrête là ; *evts et *nb gardent
 *                    les événements complets lus avant ;
 *   SM_ERR_FORMAT  : la première ligne non vide n'est pas BEGIN:VCALENDAR (ou le fichier est
 *                    vide) ; *evts = NULL, *nb = 0 ;
 *   SM_ERR_MEMOIRE : *evts = NULL, *nb = 0 ;
 *   SM_ERR_ARGUMENT: a, evts ou nb NULL, ou d NULL avec n > 0.
 */
int ics_analyser(Arene *a, const unsigned char *d, size_t n, const char *methode_annoncee,
                 EvenementIcs **evts, size_t *nb);

#endif
