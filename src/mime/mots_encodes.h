/*
 * mots_encodes.h — décodage des « mots encodés » de la RFC 2047.
 *
 * Les en-têtes ne peuvent contenir que de l'ASCII ; un objet accentué y est
 * écrit sous la forme =?jeu?B|Q?texte?=  (B = base64, Q = quoted-printable),
 * par exemple =?UTF-8?B?w6l0w6k=?= pour « été ».
 */
#ifndef SUPMAIL_MOTS_ENCODES_H
#define SUPMAIL_MOTS_ENCODES_H

#include "util/arene.h"

/* Décode les mots encodés de valeur ; renvoie de l'UTF-8 alloué dans l'arène.
 * Le texte ordinaire est vérifié comme de l'UTF-8. Les blancs entre deux mots
 * encodés voisins sont supprimés. Un mot encodé mal formé est laissé tel quel.
 * avert peut être NULL. */
char *mots_encodes_decoder(Arene *a, const char *valeur, unsigned *avert);

#endif
