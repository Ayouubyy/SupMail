/* encodage.c — base64 en lignes et paramètres RFC 2231 (voir encodage.h). */
#include "mime/encodage.h"
#include "util/erreurs.h"

#include <stdint.h>
#include <string.h>

#define LIGNE_B64 76                  /* caractères par ligne (RFC 2045) */
#define OCTETS_LIGNE (LIGNE_B64 / 4 * 3)

static const char ALPHABET[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

size_t encodage_base64_taille(size_t n)
{
    if (n == 0 || n > (SIZE_MAX - 2) / 4)
        return 0;
    size_t car = (n + 2) / 3 * 4;
    size_t lignes = (car + LIGNE_B64 - 1) / LIGNE_B64;
    if (lignes > (SIZE_MAX - car) / 2)
        return 0;
    return car + 2 * lignes;
}

int encodage_base64(Chaine *sortie, const void *donnees, size_t n)
{
    if (sortie == NULL || (donnees == NULL && n > 0))
        return SM_ERR_ARGUMENT;
    if (n == 0)
        return SM_OK;
    if (encodage_base64_taille(n) == 0)
        return SM_ERR_MEMOIRE;
    const unsigned char *d = donnees;
    char ligne[LIGNE_B64 + 2];
    for (size_t i = 0; i < n; i += OCTETS_LIGNE) {
        size_t fin = n - i < OCTETS_LIGNE ? n : i + OCTETS_LIGNE;
        size_t k = 0;
        for (size_t j = i; j < fin; j += 3) {
            uint32_t v = (uint32_t)d[j] << 16;
            if (j + 1 < fin)
                v |= (uint32_t)d[j + 1] << 8;
            if (j + 2 < fin)
                v |= d[j + 2];
            ligne[k++] = ALPHABET[(v >> 18) & 63];
            ligne[k++] = ALPHABET[(v >> 12) & 63];
            ligne[k++] = j + 1 < fin ? ALPHABET[(v >> 6) & 63] : '=';
            ligne[k++] = j + 2 < fin ? ALPHABET[v & 63] : '=';
        }
        ligne[k++] = '\r';
        ligne[k++] = '\n';
        if (chaine_ajouter(sortie, ligne, k) != SM_OK)
            return SM_ERR_MEMOIRE;
    }
    return SM_OK;
}

static int attr_char(unsigned char c)
{
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
        return 1;
    return c != '\0' && strchr("!#$&+-.^_`|~", c) != NULL;
}

int encodage_parametre(Chaine *sortie, const char *nom, const char *valeur)
{
    if (sortie == NULL || nom == NULL || valeur == NULL)
        return SM_ERR_ARGUMENT;
    static const char HEX[] = "0123456789ABCDEF";
    chaine_ajouter_texte(sortie, "; ");
    chaine_ajouter_texte(sortie, nom);
    chaine_ajouter_texte(sortie, "*=utf-8''");
    for (const unsigned char *p = (const unsigned char *)valeur; *p != '\0'; p++) {
        if (attr_char(*p)) {
            chaine_ajouter_octet(sortie, *p);
        } else {
            char pc[3] = { '%', HEX[*p >> 4], HEX[*p & 15] };
            chaine_ajouter(sortie, pc, sizeof pc);
        }
    }
    return sortie->echec ? SM_ERR_MEMOIRE : SM_OK;
}
