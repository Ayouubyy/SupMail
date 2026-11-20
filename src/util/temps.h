/*
 * temps.h — calculs de dates sans dépendre du fuseau de la machine.
 * Toutes les dates de SupMail sont stockées en secondes UTC depuis le 1970-01-01.
 */
#ifndef SUPMAIL_TEMPS_H
#define SUPMAIL_TEMPS_H

#include <stdint.h>

/* Nombre de jours entre le 1970-01-01 et la date donnée (calendrier grégorien). */
int64_t temps_jours_depuis_epoque(int annee, int mois, int jour);

/* 1 si la date existe (mois 1–12, jour valide, années bissextiles), 0 sinon. */
int temps_date_valide(int annee, int mois, int jour);

/* "2026-11-19T13:05:00Z" */
void temps_iso_utc(int64_t utc, char sortie[21]);

/* "2026-11-19 14:05" dans le fuseau local de la machine (pour l'affichage). */
void temps_local_court(int64_t utc, char sortie[17]);

#endif
