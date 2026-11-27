/* mots_encodes.c — décodage RFC 2047 (voir mots_encodes.h). */
#include "mime/mots_encodes.h"
#include "mime/charset.h"
#include "mime/decodage.h"
#include "util/chaine.h"

#include <string.h>

/* Un mot encodé reconnu. */
typedef struct {
    char        jeu[40];      /* nom du jeu de caractères, sans suffixe de langue */
    char        encodage;     /* 'B' ou 'Q' */
    const char *texte;
    size_t      lg_texte;
    size_t      fin;          /* position juste après "?=" */
} MotEncode;

static int est_blanc(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* Essaie de lire un mot encodé en s[i] ; 1 si réussi. Aucun blanc n'est permis dedans. */
static int lire_mot(const char *s, size_t n, size_t i, MotEncode *m)
{
    if (i + 1 >= n || s[i] != '=' || s[i + 1] != '?')
        return 0;
    size_t p = i + 2;
    size_t debut_jeu = p;
    /* Recherche bornée : un nom de jeu de caractères ne dépasse pas sizeof m->jeu. */
    while (p < n && s[p] != '?' && !est_blanc(s[p]) && p - debut_jeu < sizeof m->jeu)
        p++;
    if (p >= n || s[p] != '?' || p == debut_jeu)
        return 0;
    size_t lg_jeu = p - debut_jeu;
    /* RFC 2231 : « UTF-8*fr » → on ignore la langue. */
    const char *etoile = memchr(s + debut_jeu, '*', lg_jeu);
    if (etoile != NULL)
        lg_jeu = (size_t)(etoile - (s + debut_jeu));
    if (lg_jeu == 0 || lg_jeu >= sizeof m->jeu)
        return 0;
    p++;
    if (p + 1 >= n || s[p + 1] != '?')
        return 0;
    char enc = s[p];
    if (enc == 'b') enc = 'B';
    if (enc == 'q') enc = 'Q';
    if (enc != 'B' && enc != 'Q')
        return 0;
    p += 2;
    size_t debut_texte = p;
    while (p + 1 < n && !(s[p] == '?' && s[p + 1] == '=')) {
        /* Un « =? » ne peut pas être dans le texte d'un mot encodé (sauf « =?= », remplissage
         * base64 suivi de la fin « ?= ») : on s'arrête là, ce qui garde le décodage linéaire
         * même avec des milliers de « =? » sans « ?= ». */
        if (est_blanc(s[p]) || (s[p] == '=' && s[p + 1] == '?' && (p + 2 >= n || s[p + 2] != '=')))
            return 0;
        p++;
    }
    if (p + 1 >= n)
        return 0;
    memcpy(m->jeu, s + debut_jeu, lg_jeu);
    m->jeu[lg_jeu] = '\0';
    m->encodage = enc;
    m->texte = s + debut_texte;
    m->lg_texte = p - debut_texte;
    m->fin = p + 2;
    return 1;
}

/* Ajoute du texte ordinaire, vérifié comme UTF-8. */
static void ajouter_texte(Arene *a, Chaine *sortie, const char *s, size_t n, unsigned *av)
{
    if (n == 0)
        return;
    char *propre = charset_vers_utf8(a, (const unsigned char *)s, n, CS_UTF8, av);
    if (propre == NULL) {
        sortie->echec = 1;
        return;
    }
    chaine_ajouter_texte(sortie, propre);
}

static int que_des_blancs(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (!est_blanc(s[i]))
            return 0;
    return 1;
}

char *mots_encodes_decoder(Arene *a, const char *valeur, unsigned *avert)
{
    unsigned av = 0;
    size_t n = strlen(valeur);
    Chaine sortie;
    chaine_init(&sortie);
    size_t debut_ordinaire = 0;   /* début du texte ordinaire en attente */
    int apres_mot = 0;            /* le dernier élément écrit était-il un mot encodé ? */

    for (size_t i = 0; i < n;) {
        MotEncode m;
        if (!lire_mot(valeur, n, i, &m)) {
            i++;
            continue;
        }
        /* Texte ordinaire avant le mot (supprimé s'il ne fait que séparer deux mots encodés). */
        size_t lg = i - debut_ordinaire;
        if (!(apres_mot && que_des_blancs(valeur + debut_ordinaire, lg)))
            ajouter_texte(a, &sortie, valeur + debut_ordinaire, lg, &av);

        unsigned char *octets = arene_alloc(a, base64_taille_max(m.lg_texte) + 1);
        if (octets == NULL) {
            sortie.echec = 1;
            break;
        }
        size_t nb_octets;
        if (m.encodage == 'B') {
            nb_octets = base64_decoder(m.texte, m.lg_texte, octets, NULL);
        } else {
            nb_octets = qp_decoder(m.texte, m.lg_texte, octets, 1);
        }
        char *texte = charset_vers_utf8(a, octets, nb_octets, charset_identifier(m.jeu), &av);
        if (texte == NULL) {
            sortie.echec = 1;
            break;
        }
        chaine_ajouter_texte(&sortie, texte);

        i = m.fin;
        debut_ordinaire = i;
        apres_mot = 1;
    }
    ajouter_texte(a, &sortie, valeur + debut_ordinaire, n - debut_ordinaire, &av);

    char *resultat = sortie.echec ? NULL : chaine_vers_arene(&sortie, a);
    chaine_liberer(&sortie);
    if (avert != NULL)
        *avert |= av;
    return resultat;
}
