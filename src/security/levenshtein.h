/*
 * levenshtein.h — distance d'édition entre deux chaînes (cahier des charges §7.4, écrite à la main
 * comme le demande §12).
 *
 * Nombre minimal d'insertions, de suppressions et de substitutions pour passer de a à b.
 * Chaque entrée est plafonnée à LEVENSHTEIN_MAX unités (seules les premières comptent) : la
 * mémoire reste bornée à deux lignes de LEVENSHTEIN_MAX + 1 entiers, et le temps à O(n·m).
 * NULL compte comme la chaîne vide.
 */
#ifndef SUPMAIL_LEVENSHTEIN_H
#define SUPMAIL_LEVENSHTEIN_H

#include <stddef.h>

#define LEVENSHTEIN_MAX 255

/* Distance en octets : une lettre accentuée en UTF-8 compte pour deux octets. */
size_t levenshtein(const char *a, const char *b);

/* Distance en caractères (points de code UTF-8) : un caractère compte pour 1, quel que soit le
 * nombre de ses octets. Un octet qui ne commence pas une séquence UTF-8 valide compte pour un
 * caractère à lui seul, distinct de tout autre octet et de tout point de code. */
size_t levenshtein_utf8(const char *a, const char *b);

#endif
