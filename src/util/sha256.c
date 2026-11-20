/* sha256.c — SHA-256 selon FIPS 180-4 (voir sha256.h). */
#include "util/sha256.h"

#include <string.h>

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static uint32_t rotd(uint32_t x, unsigned n)
{
    return (x >> n) | (x << (32 - n));
}

/* Traite un bloc de 64 octets. */
static void compresser(uint32_t etat[8], const unsigned char bloc[64])
{
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)bloc[4 * i] << 24 | (uint32_t)bloc[4 * i + 1] << 16
             | (uint32_t)bloc[4 * i + 2] << 8 | (uint32_t)bloc[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotd(w[i - 15], 7) ^ rotd(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotd(w[i - 2], 17) ^ rotd(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    uint32_t a = etat[0], b = etat[1], c = etat[2], d = etat[3];
    uint32_t e = etat[4], f = etat[5], g = etat[6], h = etat[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = rotd(e, 6) ^ rotd(e, 11) ^ rotd(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + S1 + ch + K[i] + w[i];
        uint32_t S0 = rotd(a, 2) ^ rotd(a, 13) ^ rotd(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    etat[0] += a; etat[1] += b; etat[2] += c; etat[3] += d;
    etat[4] += e; etat[5] += f; etat[6] += g; etat[7] += h;
}

void sha256_init(Sha256 *s)
{
    static const uint32_t H0[8] = {
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
    };
    memcpy(s->etat, H0, sizeof H0);
    s->nb_octets = 0;
    s->utilise = 0;
}

void sha256_maj(Sha256 *s, const void *donnees, size_t n)
{
    const unsigned char *p = donnees;
    s->nb_octets += n;
    while (n > 0) {
        size_t place = 64 - s->utilise;
        size_t k = n < place ? n : place;
        memcpy(s->tampon + s->utilise, p, k);
        s->utilise += k;
        p += k;
        n -= k;
        if (s->utilise == 64) {
            compresser(s->etat, s->tampon);
            s->utilise = 0;
        }
    }
}

void sha256_fin(Sha256 *s, unsigned char condensat[32])
{
    uint64_t nb_bits = s->nb_octets * 8;
    unsigned char un = 0x80, zero = 0;
    sha256_maj(s, &un, 1);
    while (s->utilise != 56)
        sha256_maj(s, &zero, 1);
    unsigned char longueur[8];
    for (int i = 0; i < 8; i++)
        longueur[i] = (unsigned char)(nb_bits >> (56 - 8 * i));
    sha256_maj(s, longueur, 8);
    for (int i = 0; i < 8; i++) {
        condensat[4 * i]     = (unsigned char)(s->etat[i] >> 24);
        condensat[4 * i + 1] = (unsigned char)(s->etat[i] >> 16);
        condensat[4 * i + 2] = (unsigned char)(s->etat[i] >> 8);
        condensat[4 * i + 3] = (unsigned char)s->etat[i];
    }
}

void octets_vers_hex(const unsigned char *octets, size_t n, char *hex)
{
    static const char CHIFFRES[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        hex[2 * i]     = CHIFFRES[octets[i] >> 4];
        hex[2 * i + 1] = CHIFFRES[octets[i] & 0x0f];
    }
    hex[2 * n] = '\0';
}

void sha256_hex(const void *donnees, size_t n, char hex[65])
{
    Sha256 s;
    unsigned char condensat[32];
    sha256_init(&s);
    sha256_maj(&s, donnees, n);
    sha256_fin(&s, condensat);
    octets_vers_hex(condensat, 32, hex);
}
