/*
 * charset.h — conversion des jeux de caractères vers UTF-8.
 *
 * Tout le texte de SupMail est en UTF-8. Les e-mails capturés par la macro
 * sont déjà en UTF-8 ; les autres (import manuel) peuvent être en Latin-1,
 * Windows-1252 ou Latin-9, qu'on convertit avec des tables intégrées.
 */
#ifndef SUPMAIL_CHARSET_H
#define SUPMAIL_CHARSET_H

#include <stddef.h>

#include "util/arene.h"

typedef enum { CS_UTF8, CS_ASCII, CS_LATIN1, CS_CP1252, CS_LATIN9, CS_INCONNU } JeuCaracteres;

/* Reconnaît un nom de jeu de caractères (casse ignorée, espaces et guillemets retirés).
 * NULL ou "" → CS_ASCII ; nom inconnu → CS_INCONNU. */
JeuCaracteres charset_identifier(const char *nom);

/* Convertit n octets en UTF-8 terminé par NUL, alloué dans l'arène (NULL si mémoire insuffisante).
 * CS_UTF8, CS_ASCII et CS_INCONNU sont vérifiés comme de l'UTF-8 : chaque octet invalide
 * devient U+FFFD et ajoute AV_UTF8_INVALIDE à *avert ; CS_INCONNU ajoute aussi AV_CHARSET_INCONNU.
 * Un octet NUL devient U+FFFD (sans avertissement) : le texte n'est jamais coupé en chaîne C. */
char *charset_vers_utf8(Arene *a, const unsigned char *src, size_t n, JeuCaracteres cs, unsigned *avert);

#endif
