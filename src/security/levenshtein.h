/*
 * levenshtein.h — distance d'édition entre deux chaînes (cahier des charges §7.4, écrite à la main
 * comme le demande §12).
 *
 * Nombre minimal d'insertions, de suppressions et de substitutions d'octets pour passer de a à b.
 * Les octets sont comparés tels quels : une lettre accentuée en UTF-8 compte pour deux octets.
 * Chaque entrée est plafonnée à LEVENSHTEIN_MAX octets (seuls les premiers comptent) : la mémoire
 * reste bornée à deux lignes de LEVENSHTEIN_MAX + 1 entiers, et le temps à O(n·m).
 * NULL compte comme la chaîne vide.
 */
#ifndef SUPMAIL_LEVENSHTEIN_H
#define SUPMAIL_LEVENSHTEIN_H

#include <stddef.h>

#define LEVENSHTEIN_MAX 255

size_t levenshtein(const char *a, const char *b);

#endif
