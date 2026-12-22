/*
 * export_ics.h — calendrier iCalendar (RFC 5545) des événements actifs (F13, 10.2-ics).
 *
 * Un VCALENDAR (VERSION 2.0, PRODID, CALSCALE:GREGORIAN, METHOD:PUBLISH) avec un VEVENT par
 * événement ni annulé ni retenu :
 *   - UID « <id>@supmail.local », DTSTAMP (maintenant), en UTC ;
 *   - heure : DTSTART (et DTEND s'il a une fin après le début) en UTC « AAAAMMJJTHHMMSSZ » ;
 *   - journée entière : DTSTART;VALUE=DATE (jour de Tunis du début) et DTEND;VALUE=DATE exclu
 *     (jour de Tunis de la fin, arrondi au jour suivant ; sans fin : le lendemain) ;
 *   - SUMMARY et LOCATION (si non vide) en TEXT échappé : « \ » « ; » « , » précédés d'un « \ »,
 *     saut de ligne → « \n » (CR supprimé), autres contrôles → espace, UTF-8 invalide → U+FFFD ;
 *   - examen et devoir : un VALARM (ACTION:DISPLAY, TRIGGER:-P1D : la veille).
 * Lignes terminées par CRLF, pliées à EXPORT_ICS_LIGNE_OCTETS octets (CRLF non compris) ; une
 * suite commence par une espace ; une séquence UTF-8 n'est jamais coupée.
 * Un événement dont le début ou la fin sort de 1970–9999 est ignoré.
 */
#ifndef SUPMAIL_EXPORT_ICS_H
#define SUPMAIL_EXPORT_ICS_H

#include <stddef.h>
#include <stdint.h>

#include "storage/stockage.h"
#include "util/chaine.h"

#define EXPORT_ICS_LIGNE_OCTETS 75
#define EXPORT_ICS_DOMAINE_UID  "supmail.local"

/* Ajoute le calendrier à sortie. maintenant : DTSTAMP (secondes UTC).
 * SM_OK, SM_ERR_ARGUMENT (sortie NULL, evts NULL avec nb > 0), SM_ERR_MEMOIRE. */
int export_ics_ecrire(const FicheEvenement *evts, size_t nb, int64_t maintenant, Chaine *sortie);

#endif
