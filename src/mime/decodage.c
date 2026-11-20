/* decodage.c — base64 et quoted-printable (voir decodage.h). */
#include "mime/decodage.h"

#include <stdint.h>

size_t base64_taille_max(size_t n)
{
    return n / 4 * 3 + 3;
}

/* Valeur d'un caractère base64, -1 s'il n'appartient pas à l'alphabet. */
static int valeur_base64(unsigned char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static int est_blanc(unsigned char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

size_t base64_decoder(const char *src, size_t n, unsigned char *dst, int *invalide)
{
    uint32_t acc = 0;   /* bits accumulés */
    int nb = 0;         /* caractères dans le groupe en cours (0 à 3) */
    size_t sortie = 0;
    int mauvais = 0;

    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '=') {
            /* Fin des données : seuls d'autres '=' ou des blancs peuvent suivre. */
            for (size_t j = i + 1; j < n; j++)
                if (src[j] != '=' && !est_blanc((unsigned char)src[j])) {
                    mauvais = 1;
                    break;
                }
            break;
        }
        int v = valeur_base64(c);
        if (v < 0) {
            if (!est_blanc(c))
                mauvais = 1;
            continue;
        }
        acc = (acc << 6) | (uint32_t)v;
        if (++nb == 4) {
            dst[sortie++] = (unsigned char)(acc >> 16);
            dst[sortie++] = (unsigned char)(acc >> 8);
            dst[sortie++] = (unsigned char)acc;
            acc = 0;
            nb = 0;
        }
    }
    /* Groupe incomplet en fin d'entrée (remplissage absent ou '='). */
    if (nb == 2) {
        dst[sortie++] = (unsigned char)(acc >> 4);
    } else if (nb == 3) {
        dst[sortie++] = (unsigned char)(acc >> 10);
        dst[sortie++] = (unsigned char)(acc >> 2);
    } else if (nb == 1) {
        mauvais = 1;   /* 6 bits ne font pas un octet */
    }
    if (invalide != NULL && mauvais)
        *invalide = 1;
    return sortie;
}

static int valeur_hex(unsigned char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

size_t qp_decoder(const char *src, size_t n, unsigned char *dst, int mode_entete)
{
    size_t sortie = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)src[i];
        if (mode_entete && c == '_') {
            dst[sortie++] = ' ';
            continue;
        }
        if (c != '=') {
            dst[sortie++] = c;
            continue;
        }
        /* Saut de ligne « doux » : '=' puis éventuels blancs puis fin de ligne (ou fin du texte). */
        size_t j = i + 1;
        while (j < n && (src[j] == ' ' || src[j] == '\t'))
            j++;
        if (j == n) {
            i = n;
            continue;
        }
        if (src[j] == '\n') {
            i = j;
            continue;
        }
        if (src[j] == '\r' && j + 1 < n && src[j + 1] == '\n') {
            i = j + 1;
            continue;
        }
        /* « =XX » */
        if (i + 2 < n) {
            int fort = valeur_hex((unsigned char)src[i + 1]);
            int faible = valeur_hex((unsigned char)src[i + 2]);
            if (fort >= 0 && faible >= 0) {
                dst[sortie++] = (unsigned char)(fort << 4 | faible);
                i += 2;
                continue;
            }
        }
        dst[sortie++] = '=';   /* séquence invalide : recopiée telle quelle */
    }
    return sortie;
}
