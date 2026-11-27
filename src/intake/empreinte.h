/*
 * empreinte.h — empreinte d'un e-mail, pour ne jamais l'enregistrer deux fois.
 *
 * On ne prend pas l'empreinte du fichier brut : la macro écrit une frontière
 * MIME aléatoire, donc deux exports du même e-mail n'ont pas les mêmes octets,
 * et une copie exportée d'Outlook Web diffère partout. On hache plutôt les
 * champs qui identifient le message (conception §7.5) :
 *
 *   "supmail-empreinte-v1\n"
 *   message_id en minuscules "\n"
 *   en-tête Date brut "\n"
 *   adresse de l'expéditeur en minuscules "\n"
 *   objet décodé "\n"
 *   pour chaque pièce jointe, triées par nom : nom "\t" taille "\n"
 *   si message_id est vide : "contenu\n" texte "\n" html "\n" octets des pièces jointes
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
