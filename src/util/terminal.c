/* terminal.c — texte affiché sans danger dans un terminal (voir terminal.h). */
#include "util/terminal.h"
#include "util/erreurs.h"
#include "util/utf8.h"

#include <stdint.h>
#include <string.h>

/* Point de code de la séquence valide s (lg octets, 2 à 4). */
static uint32_t point_de_code(const unsigned char *s, size_t lg)
{
    if (lg == 2)
        return ((uint32_t)(s[0] & 0x1F) << 6) | (uint32_t)(s[1] & 0x3F);
    if (lg == 3)
        return ((uint32_t)(s[0] & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (uint32_t)(s[2] & 0x3F);
    return ((uint32_t)(s[0] & 0x07) << 18) | ((uint32_t)(s[1] & 0x3F) << 12)
         | ((uint32_t)(s[2] & 0x3F) << 6) | (uint32_t)(s[3] & 0x3F);
}

static int est_dangereux(uint32_t cp)
{
    return (cp >= 0x80 && cp <= 0x9F)            /* C1 */
        || (cp >= 0x202A && cp <= 0x202E)        /* LRE, RLE, PDF, LRO, RLO */
        || (cp >= 0x2066 && cp <= 0x2069);       /* LRI, RLI, FSI, PDI */
}

int terminal_nettoyer(Chaine *sortie, const char *s, size_t n, unsigned options)
{
    if (sortie == NULL || (s == NULL && n > 0))
        return SM_ERR_ARGUMENT;
    const unsigned char *o = (const unsigned char *)s;
    int lignes = (options & TERMINAL_LIGNES) != 0;
    size_t i = 0;
    while (i < n) {
        unsigned char c = o[i];
        if (c < 0x80) {
            if (c == '\t' || c == '\n') {
                chaine_ajouter_octet(sortie, lignes ? c : ' ');
            } else if (c == '\r') {
                if (!lignes)
                    chaine_ajouter_octet(sortie, ' ');
                else if (i + 1 >= n || o[i + 1] != '\n')
                    chaine_ajouter_octet(sortie, '?');
                /* « \r\n » sur plusieurs lignes : le '\n' suit, seul. */
            } else {
                chaine_ajouter_octet(sortie, c < 0x20 || c == 0x7F ? '?' : c);
            }
            i++;
            continue;
        }
        size_t lg = utf8_sequence_valide(o + i, n - i);
        if (lg == 0) {
            chaine_ajouter_octet(sortie, '?');
            i++;
            continue;
        }
        if (est_dangereux(point_de_code(o + i, lg)))
            chaine_ajouter_octet(sortie, '?');
        else
            chaine_ajouter(sortie, o + i, lg);
        i += lg;
    }
    return sortie->echec ? SM_ERR_MEMOIRE : SM_OK;
}

char *terminal_texte(Arene *a, const char *s, unsigned options)
{
    if (a == NULL)
        return NULL;
    if (s == NULL)
        s = "";
    Chaine c;
    chaine_init(&c);
    char *copie = NULL;
    if (terminal_nettoyer(&c, s, strlen(s), options) == SM_OK)
        copie = chaine_vers_arene(&c, a);
    chaine_liberer(&c);
    return copie;
}
