/*
 * sha256.h — empreinte SHA-256 (FIPS 180-4), écrite pour SupMail.
 * Sert à l'empreinte des e-mails (dédoublonnage) et, plus tard, au cache IA.
 */
#ifndef SUPMAIL_SHA256_H
#define SUPMAIL_SHA256_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t      etat[8];
    uint64_t      nb_octets;     /* total d'octets reçus */
    unsigned char tampon[64];    /* bloc en cours de remplissage */
    size_t        utilise;
} Sha256;

void sha256_init(Sha256 *s);
void sha256_maj(Sha256 *s, const void *donnees, size_t n);
void sha256_fin(Sha256 *s, unsigned char condensat[32]);

/* Raccourci : empreinte de donnees en hexadécimal minuscule (64 caractères + NUL). */
void sha256_hex(const void *donnees, size_t n, char hex[65]);

/* Écrit les n octets en hexadécimal minuscule ; hex doit contenir 2n + 1 caractères. */
void octets_vers_hex(const unsigned char *octets, size_t n, char *hex);

#endif
