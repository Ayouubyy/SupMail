/* utf8.h — petits utilitaires UTF-8. */
#ifndef SUPMAIL_UTF8_H
#define SUPMAIL_UTF8_H

#include <stddef.h>
#include <stdint.h>

/* Encode le point de code cp ; renvoie le nombre d'octets écrits (1 à 4).
 * Un point de code invalide (> U+10FFFF ou demi-code) est remplacé par U+FFFD. */
int utf8_encoder(uint32_t cp, char sortie[4]);

/* Longueur (1 à 4) de la séquence UTF-8 valide qui commence en s, 0 si elle est
 * invalide (forme trop longue, demi-code, > U+10FFFF, octet de suite isolé, tronquée). */
size_t utf8_sequence_valide(const unsigned char *s, size_t n);

/* Longueur en octets du plus long préfixe de s contenant au plus nb_points_max
 * points de code, sans jamais couper une séquence. s doit être de l'UTF-8 valide. */
size_t utf8_couper(const char *s, size_t nb_points_max);

/* Nombre de points de code de s (UTF-8 valide). */
size_t utf8_compter_points(const char *s);

#endif
