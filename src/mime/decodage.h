/*
 * decodage.h — décodeurs de « Content-Transfer-Encoding » (RFC 2045).
 *
 * Aucun des deux n'alloue de mémoire : l'appelant fournit dst, assez grand
 * (base64_taille_max(n) pour base64, n octets pour quoted-printable). Ils sont
 * tolérants : une entrée abîmée donne un résultat partiel, jamais un plantage.
 */
#ifndef SUPMAIL_DECODAGE_H
#define SUPMAIL_DECODAGE_H

#include <stddef.h>

/* Taille maximale du résultat du décodage base64 de n caractères. */
size_t base64_taille_max(size_t n);

/* Décode du base64. Espaces, tabulations et fins de ligne sont ignorés sans
 * rien signaler ; tout autre caractère hors alphabet est ignoré et met
 * *invalide à 1. Le décodage s'arrête au premier '='. invalide peut être NULL.
 * Renvoie le nombre d'octets écrits. */
size_t base64_decoder(const char *src, size_t n, unsigned char *dst, int *invalide);

/* Décode du quoted-printable. mode_entete = 1 : '_' devient une espace
 * (encodage Q de la RFC 2047). Une séquence « =XX » invalide est recopiée telle
 * quelle. Renvoie le nombre d'octets écrits (au plus n). */
size_t qp_decoder(const char *src, size_t n, unsigned char *dst, int mode_entete);

#endif
