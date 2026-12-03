/*
 * charset.h — conversion des jeux de caractères vers UTF-8.
 *
 * Tout le texte de SupMail est en UTF-8. Les e-mails capturés par la macro
 * sont déjà en UTF-8 ; les autres (import manuel) peuvent être en Latin-1,
 * Windows-1252, Latin-9, en arabe (Windows-1256, ISO-8859-6) ou en Europe
 * centrale (Windows-1250, Latin-2), qu'on convertit avec des tables intégrées.
 * Tout autre jeu est lu comme de l'UTF-8 (U+FFFD si invalide, AV_CHARSET_INCONNU).
 */
#ifndef SUPMAIL_CHARSET_H
#define SUPMAIL_CHARSET_H

#include <stddef.h>

#include "util/arene.h"

typedef enum {
    CS_UTF8, CS_ASCII, CS_LATIN1, CS_CP1252, CS_LATIN9,
    CS_CP1256, CS_ISO8859_6,   /* arabe : windows-1256, iso-8859-6 */
    CS_CP1250, CS_LATIN2,      /* Europe centrale : windows-1250, iso-8859-2 */
    CS_INCONNU
} JeuCaracteres;

/* Reconnaît un nom de jeu de caractères (casse ignorée, espaces et guillemets retirés).
 * NULL ou "" → CS_ASCII ; nom inconnu → CS_INCONNU. */
JeuCaracteres charset_identifier(const char *nom);

/* Convertit n octets en UTF-8 terminé par NUL, alloué dans l'arène (NULL si mémoire insuffisante).
 * CS_UTF8, CS_ASCII et CS_INCONNU sont vérifiés comme de l'UTF-8 : chaque octet invalide
 * devient U+FFFD et ajoute AV_UTF8_INVALIDE à *avert ; CS_INCONNU ajoute aussi AV_CHARSET_INCONNU.
 * Un octet NUL devient U+FFFD (sans avertissement) : le texte n'est jamais coupé en chaîne C. */
char *charset_vers_utf8(Arene *a, const unsigned char *src, size_t n, JeuCaracteres cs, unsigned *avert);

#endif
