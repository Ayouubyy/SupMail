/*
 * empreinte.h — empreinte d'un e-mail, pour ne jamais l'enregistrer deux fois.
 *
 * On ne prend pas l'empreinte du fichier brut : la macro écrit une frontière
 * MIME aléatoire, donc deux exports du même e-mail n'ont pas les mêmes octets,
 * et une copie exportée d'Outlook Web diffère partout. On hache plutôt les
 * champs qui identifient le message (conception §7.5) :
 *
 *   "supmail-empreinte-v2\n"
 *   message_id en minuscules "\n"
 *   date d'envoi analysée, en secondes UTC (ex. "1795093500") ; si elle est absente ou illisible,
 *     le texte de l'en-tête Date, blancs réduits "\n"
 *   adresse de l'expéditeur en minuscules "\n"
 *   objet décodé, blancs réduits (sans blancs autour, chaque suite de blancs → une espace) "\n"
 *   pour chaque pièce jointe, triées par nom : nom "\t" taille "\n"
 *     (sauf l'invitation.ics en text/calendar que la macro régénère à chaque capture)
 *   si message_id est vide : "contenu\n" texte "\n" html "\n" octets de toutes les pièces jointes
 *
 * La v2 (revue de la phase 1) ne dépend plus du pliage des en-têtes Date et Subject ni de
 * l'écriture de la date : la macro et un export Outlook Web du même e-mail donnent la même
 * empreinte. Les lignes déjà enregistrées gardent leur empreinte v1 et ne sont pas recalculées
 * (base d'essai en phase 1) : un e-mail enregistré avant la v2 puis recapturé peut donner une
 * seconde ligne, jamais une perte.
 *
 * La clé unique d'un e-mail est le couple (message_id, empreinte).
 */
#ifndef SUPMAIL_EMPREINTE_H
#define SUPMAIL_EMPREINTE_H

#include <stddef.h>
#include <stdint.h>

#include "mime/email.h"

/* Empreinte canonique (64 caractères hexadécimaux). SM_OK ou SM_ERR_MEMOIRE. */
int empreinte_calculer(const Email *e, char hex[65]);

/* SHA-256 des octets bruts (e-mail illisible mis en quarantaine). */
void empreinte_brute(const unsigned char *donnees, size_t n, char hex[65]);

/* SHA-256 de "trop-gros\n<nom>\n<taille>" (fichier trop gros pour être lu). */
void empreinte_trop_gros(const char *nom, uint64_t taille, char hex[65]);

#endif
