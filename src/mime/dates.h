/* dates.h — lecture des dates d'e-mail (RFC 5322 §3.3, formes obsolètes comprises). */
#ifndef SUPMAIL_DATES_H
#define SUPMAIL_DATES_H

#include <stdint.h>

/*
 * « Thu, 19 Nov 2026 13:05:00 +0000 » → secondes UTC.
 * Jour de semaine facultatif, mois anglais (casse ignorée), année sur 2 chiffres
 * (< 50 → 20xx, sinon 19xx), secondes facultatives, fuseau ±HHMM ou nommé
 * (UT, GMT, Z, EST, EDT, CST, CDT, MST, MDT, PST, PDT), commentaire « (CET) » ignoré.
 * Fuseau absent : heure de Tunis (+0100 toute l'année), d'où écrivent les systèmes de SUP'COM ;
 * « -0000 » reste UTC. Renvoie SM_OK ou SM_ERR_FORMAT.
 */
int date_rfc5322(const char *valeur, int64_t *utc);

/* Date d'un en-tête Received: (RFC 5322 §3.6.7 : « jetons ; date »), donc le texte après le dernier
 * « ; ». SM_ERR_FORMAT s'il n'y a pas de « ; » ou si la date est illisible. */
int date_de_received(const char *valeur, int64_t *utc);

#endif
