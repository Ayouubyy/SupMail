/*
 * encodage.h — écriture MIME : corps en base64 et paramètres d'en-tête RFC 2231.
 *
 * Sert à la copie nettoyée d'un e-mail mis en quarantaine (cahier des charges §9) : tout ce qui
 * vient de l'e-mail (noms de pièces, contenu) est réécrit sous une forme qui ne peut pas casser la
 * structure du message (pas de fin de ligne ni de guillemet dans un en-tête, pas de frontière
 * MIME dans un corps base64).
 */
#ifndef SUPMAIL_ENCODAGE_H
#define SUPMAIL_ENCODAGE_H

#include <stddef.h>

#include "util/chaine.h"

/* Taille exacte de encodage_base64 pour n octets (fins de ligne comprises) ; 0 si n vaut 0 ou si
 * le calcul déborde. */
size_t encodage_base64_taille(size_t n);

/* Ajoute à sortie les n octets en base64 (RFC 4648), en lignes de 76 caractères au plus, chacune
 * suivie de CRLF. SM_OK, SM_ERR_ARGUMENT (donnees NULL avec n > 0), SM_ERR_MEMOIRE (taille qui
 * déborde comprise). */
int encodage_base64(Chaine *sortie, const void *donnees, size_t n);

/* Ajoute « ; nom*=utf-8''valeur » (RFC 2231) : les octets hors attr-char (lettres, chiffres,
 * ! # $ & + - . ^ _ ` | ~) sont écrits %XX. nom est un nom de paramètre de SupMail (filename,
 * name), valeur un texte terminé par NUL. SM_OK, SM_ERR_ARGUMENT, SM_ERR_MEMOIRE. */
int encodage_parametre(Chaine *sortie, const char *nom, const char *valeur);

#endif
