/* html_texte.c — HTML vers texte et extrait (voir html_texte.h). */
#include "mime/html_texte.h"
#include "util/chaine.h"
#include "util/utf8.h"

#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Texte produit, avec gestion des blancs et des sauts de ligne en attente. */
typedef struct {
    Chaine sortie;
    int    espace_en_attente;
    int    sauts_en_attente;
} Texte;

static void ecrire(Texte *t, const char *s, size_t n)
{
    if (t->sortie.taille > 0) {
        if (t->sauts_en_attente > 0) {
            chaine_ajouter(&t->sortie, "\n\n", t->sauts_en_attente > 1 ? 2 : 1);
        } else if (t->espace_en_attente) {
            chaine_ajouter_octet(&t->sortie, ' ');
        }
    }
    t->sauts_en_attente = 0;
    t->espace_en_attente = 0;
    chaine_ajouter(&t->sortie, s, n);
}

static void ecrire_point(Texte *t, uint32_t cp)
{
    char tampon[4];
    int n = utf8_encoder(cp, tampon);
    ecrire(t, tampon, (size_t)n);
}

static void blanc(Texte *t)
{
    t->espace_en_attente = 1;
}

static void saut(Texte *t)
{
    t->sauts_en_attente++;
    t->espace_en_attente = 0;
}

static const struct {
    const char *nom;
    uint32_t    cp;
} ENTITES[] = {
    { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' },
    { "nbsp", 0xA0 }, { "eacute", 0xE9 }, { "egrave", 0xE8 }, { "ecirc", 0xEA }, { "euml", 0xEB },
    { "agrave", 0xE0 }, { "acirc", 0xE2 }, { "ccedil", 0xE7 }, { "ugrave", 0xF9 }, { "ucirc", 0xFB },
    { "ocirc", 0xF4 }, { "icirc", 0xEE }, { "iuml", 0xEF }, { "laquo", 0xAB }, { "raquo", 0xBB },
    { "euro", 0x20AC }, { "rsquo", 0x2019 }, { "lsquo", 0x2018 }, { "rdquo", 0x201D },
    { "ldquo", 0x201C }, { "hellip", 0x2026 }, { "ndash", 0x2013 }, { "mdash", 0x2014 },
};

/* Décode l'entité qui commence en s[i] ('&'). Renvoie sa longueur, 0 si non reconnue. */
static size_t lire_entite(const char *s, size_t n, size_t i, uint32_t *cp)
{
    size_t j = i + 1;
    size_t fin = i + 12 < n ? i + 12 : n;
    while (j < fin && s[j] != ';' && s[j] != '&' && s[j] != '<' && !isspace((unsigned char)s[j]))
        j++;
    if (j >= fin || s[j] != ';' || j == i + 1)
        return 0;
    const char *nom = s + i + 1;
    size_t lg = j - i - 1;
    if (nom[0] == '#') {
        int hexa = lg > 1 && (nom[1] == 'x' || nom[1] == 'X');
        size_t k = hexa ? 2 : 1;
        if (k >= lg)
            return 0;
        uint32_t v = 0;
        for (; k < lg; k++) {
            int c = (unsigned char)nom[k];
            int chiffre = isdigit(c) ? c - '0'
                        : hexa && isxdigit(c) ? tolower(c) - 'a' + 10 : -1;
            if (chiffre < 0)
                return 0;
            v = v > 0x10FFFF ? v : v * (hexa ? 16 : 10) + (uint32_t)chiffre;
        }
        *cp = v == 0 ? 0xFFFD : v;   /* utf8_encoder remplace les valeurs hors Unicode */
        return j - i + 1;
    }
    for (size_t k = 0; k < sizeof ENTITES / sizeof ENTITES[0]; k++)
        if (strlen(ENTITES[k].nom) == lg && memcmp(ENTITES[k].nom, nom, lg) == 0) {
            *cp = ENTITES[k].cp;
            return j - i + 1;
        }
    return 0;
}

/* Recherche insensible à la casse de motif (minuscule) dans s[i..n). Renvoie sa position ou n. */
static size_t chercher(const char *s, size_t n, size_t i, const char *motif)
{
    size_t m = strlen(motif);
    for (; i + m <= n; i++) {
        size_t k = 0;
        while (k < m && tolower((unsigned char)s[i + k]) == motif[k])
            k++;
        if (k == m)
            return i;
    }
    return n;
}

static int nom_dans(const char *nom, const char *const *liste)
{
    for (; *liste != NULL; liste++)
        if (strcmp(nom, *liste) == 0)
            return 1;
    return 0;
}

char *html_vers_texte(Arene *a, const char *html, size_t n)
{
    static const char *const SAUT_OUVRANT[] = { "br", "li", NULL };
    static const char *const SAUT_FERMANT[] = { "p", "div", "tr", "li", "h1", "h2", "h3", "h4", "h5", "h6", NULL };
    static const char *const IGNORES[] = { "script", "style", "head", NULL };

    Texte t;
    chaine_init(&t.sortie);
    t.espace_en_attente = 0;
    t.sauts_en_attente = 0;

    size_t i = 0;
    int plus_de_chevron = 0;   /* plus aucun '>' dans la suite : inutile de le rechercher encore */
    while (i < n) {
        char c = html[i];
        if (c == '<' && i + 3 < n && memcmp(html + i, "<!--", 4) == 0) {
            size_t fin = chercher(html, n, i + 4, "-->");
            i = fin < n ? fin + 3 : n;
            continue;
        }
        if (c == '<' && !plus_de_chevron && i + 1 < n
            && (isalpha((unsigned char)html[i + 1]) || html[i + 1] == '/'
                || html[i + 1] == '!' || html[i + 1] == '?')) {
            const char *fin_balise = memchr(html + i, '>', n - i);
            if (fin_balise == NULL) {
                /* Balise jamais fermée : c'est du texte (« Salle <B12 »), la suite est gardée. */
                plus_de_chevron = 1;
                ecrire(&t, html + i, 1);
                i++;
                continue;
            }
            size_t j = i + 1;
            int fermante = html[j] == '/';
            if (fermante)
                j++;
            char nom[16];
            size_t lg = 0;
            while (j < n && lg + 1 < sizeof nom
                   && (isalnum((unsigned char)html[j]) || html[j] == ':' || html[j] == '-'))
                nom[lg++] = (char)tolower((unsigned char)html[j++]);
            nom[lg] = '\0';
            i = (size_t)(fin_balise - html) + 1;

            if (!fermante && nom_dans(nom, IGNORES)) {
                char motif[20] = "</";
                strcat(motif, nom);
                size_t ferme = chercher(html, n, i, motif);
                if (ferme >= n) {
                    i = n;
                } else {
                    const char *gt = memchr(html + ferme, '>', n - ferme);
                    i = gt ? (size_t)(gt - html) + 1 : n;
                }
                continue;
            }
            if ((!fermante && nom_dans(nom, SAUT_OUVRANT)) || (fermante && nom_dans(nom, SAUT_FERMANT)))
                saut(&t);
            else if (fermante && (strcmp(nom, "td") == 0 || strcmp(nom, "th") == 0))
                blanc(&t);
            continue;
        }
        if (c == '&') {
            uint32_t cp;
            size_t lg = lire_entite(html, n, i, &cp);
            if (lg > 0) {
                if (cp == 0xA0)
                    blanc(&t);
                else
                    ecrire_point(&t, cp);
                i += lg;
                continue;
            }
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            blanc(&t);
            i++;
            continue;
        }
        ecrire(&t, html + i, 1);
        i++;
    }
    char *r = t.sortie.echec ? NULL : chaine_vers_arene(&t.sortie, a);
    chaine_liberer(&t.sortie);
    return r;
}

static int est_blanc(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

char *extrait_construire(Arene *a, const Email *e, size_t nb_points_max)
{
    const char *base = NULL;
    if (e->texte != NULL) {
        for (const char *p = e->texte; *p != '\0' && base == NULL; p++)
            if (!est_blanc(*p))
                base = e->texte;
    }
    if (base == NULL && e->html != NULL)
        base = html_vers_texte(a, e->html, strlen(e->html));
    if (base == NULL)
        base = "";
    while (est_blanc(*base))
        base++;
    size_t lg = strlen(base);
    while (lg > 0 && est_blanc(base[lg - 1]))
        lg--;
    /* Messages transférés : leur texte suit celui de l'e-mail. */
    const char *inclus = e->texte_inclus != NULL ? e->texte_inclus : "";
    while (est_blanc(*inclus))
        inclus++;
    size_t lg_inclus = strlen(inclus);
    while (lg_inclus > 0 && est_blanc(inclus[lg_inclus - 1]))
        lg_inclus--;
    Chaine c;
    chaine_init(&c);
    chaine_ajouter(&c, base, lg);
    if (lg > 0 && lg_inclus > 0)
        chaine_ajouter_texte(&c, "\n\n");
    chaine_ajouter(&c, inclus, lg_inclus);
    char *propre = c.echec ? NULL : chaine_vers_arene(&c, a);
    chaine_liberer(&c);
    if (propre == NULL)
        return NULL;
    propre[utf8_couper(propre, nb_points_max)] = '\0';
    return propre;
}
