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

/* Jours de Tunis (Africa/Tunis : UTC+1, sans heure d'été depuis 2009), pour le calendrier. */
#define TEMPS_DECALAGE_TUNIS 3600

/* Minuit, heure de Tunis, du jour de Tunis qui contient utc (secondes UTC). */
int64_t temps_minuit_tunis(int64_t utc);

/* « AAAA-MM-JJ » exactement (date valide, années 1000 à 9999) : *minuit reçoit minuit de ce jour
 * à Tunis, en secondes UTC. 1 si valide ; 0 sinon (*minuit inchangé). */
int temps_jour_tunis(const char *s, int64_t *minuit);

#endif
