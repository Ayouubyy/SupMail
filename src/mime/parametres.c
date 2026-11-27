/* parametres.c — valeurs d'en-têtes structurées (voir parametres.h). */
#include "mime/parametres.h"
#include "mime/charset.h"
#include "mime/mots_encodes.h"
#include "util/chaine.h"
#include "util/erreurs.h"

#include <ctype.h>
#include <string.h>

#define INDEX_MAX 99   /* numéro de segment RFC 2231 le plus grand accepté */

/* Paramètre tel que lu, avant réassemblage RFC 2231. */
typedef struct {
    char *nom;      /* nom de base, en minuscules */
    int   index;    /* numéro de segment, -1 si aucun */
    int   etendu;   /* 1 si « * » final : valeur en %XX */
    char *valeur;   /* sans guillemets, échappements résolus */
    int   entre_guillemets;
} Brut;

static int est_blanc(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* Copie [debut, fin) sans blancs autour, en minuscules si demandé. */
static char *copier_propre(Arene *a, const char *debut, const char *fin, int minuscules)
{
    while (debut < fin && est_blanc(*debut))
        debut++;
    while (fin > debut && est_blanc(fin[-1]))
        fin--;
    char *r = arene_strndup(a, debut, (size_t)(fin - debut));
    if (r != NULL && minuscules)
        for (char *p = r; *p != '\0'; p++)
            *p = (char)tolower((unsigned char)*p);
    return r;
}

/* Découpe « nom*2* » en nom de base, index et drapeau étendu. */
static void decouper_nom(char *nom, int *index, int *etendu)
{
    *index = -1;
    *etendu = 0;
    char *etoile = strchr(nom, '*');
    if (etoile == NULL)
        return;
    char *p = etoile + 1;
    if (isdigit((unsigned char)*p)) {
        int n = 0;
        while (isdigit((unsigned char)*p) && n <= INDEX_MAX)
            n = n * 10 + (*p++ - '0');
        *index = n <= INDEX_MAX ? n : -1;
    }
    if (*p == '*')
        *etendu = 1, p++;
    else if (*index < 0)
        *etendu = 1;   /* « nom* » */
    *etoile = '\0';
}

static int valeur_hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* Ajoute s à sortie en décodant les %XX. */
static void ajouter_pourcent(Chaine *sortie, const char *s)
{
    for (const char *p = s; *p != '\0'; p++) {
        if (*p == '%' && p[1] != '\0' && p[2] != '\0') {
            int fort = valeur_hex(p[1]), faible = valeur_hex(p[2]);
            if (fort >= 0 && faible >= 0) {
                chaine_ajouter_octet(sortie, (unsigned char)(fort << 4 | faible));
                p += 2;
                continue;
            }
        }
        chaine_ajouter_octet(sortie, (unsigned char)*p);
    }
}

/* Lit les paramètres bruts qui suivent la valeur principale. Renvoie leur nombre. */
static size_t lire_bruts(Arene *a, const char *p, Brut *bruts, size_t max)
{
    size_t nb = 0;
    while (*p != '\0' && nb < max) {
        while (*p == ';' || est_blanc(*p))
            p++;
        if (*p == '\0')
            break;
        const char *debut_nom = p;
        while (*p != '\0' && *p != '=' && *p != ';')
            p++;
        if (*p != '=') {                     /* « sans_egal » : ignoré */
            continue;
        }
        char *nom = copier_propre(a, debut_nom, p, 1);
        p++;                                 /* '=' */
        while (est_blanc(*p))
            p++;
        Chaine v;
        chaine_init(&v);
        int guillemets = 0;
        if (*p == '"') {
            guillemets = 1;
            p++;
            while (*p != '\0' && *p != '"') {
                if (*p == '\\' && p[1] != '\0')
                    p++;
                chaine_ajouter_octet(&v, (unsigned char)*p++);
            }
            if (*p == '"')
                p++;
            while (*p != '\0' && *p != ';')  /* texte parasite après le guillemet fermant */
                p++;
        } else {
            const char *debut = p;
            while (*p != '\0' && *p != ';')
                p++;
            const char *fin = p;
            while (fin > debut && est_blanc(fin[-1]))
                fin--;
            chaine_ajouter(&v, debut, (size_t)(fin - debut));
        }
        char *valeur = chaine_vers_arene(&v, a);
        chaine_liberer(&v);
        if (nom == NULL || valeur == NULL || nom[0] == '\0')
            continue;
        decouper_nom(nom, &bruts[nb].index, &bruts[nb].etendu);
        bruts[nb].nom = nom;
        bruts[nb].valeur = valeur;
        bruts[nb].entre_guillemets = guillemets;
        nb++;
    }
    return nb;
}

/* Valeur finale d'un paramètre simple (non RFC 2231). */
static char *valeur_simple(Arene *a, const Brut *b, unsigned *av)
{
    if (b->entre_guillemets && strstr(b->valeur, "=?") != NULL)
        return mots_encodes_decoder(a, b->valeur, av);
    return charset_vers_utf8(a, (const unsigned char *)b->valeur, strlen(b->valeur), CS_UTF8, av);
}

/* Réassemble tous les segments du paramètre nom (RFC 2231). */
static char *valeur_segments(Arene *a, const Brut *bruts, size_t nb, const char *nom, unsigned *av)
{
    Chaine octets;
    chaine_init(&octets);
    char jeu[40] = "";
    for (int index = 0; index <= INDEX_MAX; index++) {
        const Brut *seg = NULL;
        for (size_t i = 0; i < nb && seg == NULL; i++)
            if (bruts[i].index == index && strcmp(bruts[i].nom, nom) == 0)
                seg = &bruts[i];
        if (seg == NULL)
            break;                           /* segment manquant : on s'arrête là */
        const char *texte = seg->valeur;
        if (seg->etendu && index == 0) {
            /* « jeu'langue'texte » */
            const char *q1 = strchr(texte, '\'');
            const char *q2 = q1 ? strchr(q1 + 1, '\'') : NULL;
            if (q1 != NULL && q2 != NULL) {
                size_t lg = (size_t)(q1 - texte);
                if (lg < sizeof jeu) {
                    memcpy(jeu, texte, lg);
                    jeu[lg] = '\0';
                }
                texte = q2 + 1;
            }
        }
        if (seg->etendu)
            ajouter_pourcent(&octets, texte);
        else
            chaine_ajouter_texte(&octets, texte);
    }
    char *r = NULL;
    if (!octets.echec) {
        JeuCaracteres cs = jeu[0] != '\0' ? charset_identifier(jeu) : CS_UTF8;
        r = charset_vers_utf8(a, (const unsigned char *)octets.donnees, octets.taille, cs, av);
    }
    chaine_liberer(&octets);
    return r;
}

/* Valeur d'un « nom*= » isolé (étendu, sans numéro). */
static char *valeur_etendue(Arene *a, const Brut *b, unsigned *av)
{
    Brut copie = *b;
    copie.index = 0;
    return valeur_segments(a, &copie, 1, b->nom, av);
}

int parametres_analyser(Arene *a, const char *valeur, ValeurStructuree *res, unsigned *avert)
{
    unsigned av = 0;
    res->params = NULL;
    res->nb = 0;
    const char *pv = strchr(valeur, ';');
    const char *fin_principale = pv ? pv : valeur + strlen(valeur);
    res->valeur_principale = copier_propre(a, valeur, fin_principale, 1);
    if (res->valeur_principale == NULL)
        return SM_ERR_MEMOIRE;
    if (pv == NULL)
        return SM_OK;

    size_t max = 1;   /* au plus un paramètre par ';', et jamais plus de PARAMETRES_MAX */
    for (const char *p = pv; *p != '\0' && max < PARAMETRES_MAX; p++)
        if (*p == ';')
            max++;
    Brut *bruts = arene_alloc_tableau(a, max, sizeof *bruts);
    Parametre *params = arene_alloc_tableau(a, max, sizeof *params);
    if (bruts == NULL || params == NULL)
        return SM_ERR_MEMOIRE;
    size_t nb_bruts = lire_bruts(a, pv, bruts, max);

    size_t nb = 0;
    for (size_t i = 0; i < nb_bruts; i++) {
        int deja = 0;
        for (size_t j = 0; j < nb && !deja; j++)
            deja = strcmp(params[j].nom, bruts[i].nom) == 0;
        if (deja)
            continue;                        /* le premier l'emporte */
        char *v;
        if (bruts[i].index >= 0)
            v = valeur_segments(a, bruts, nb_bruts, bruts[i].nom, &av);
        else if (bruts[i].etendu)
            v = valeur_etendue(a, &bruts[i], &av);
        else
            v = valeur_simple(a, &bruts[i], &av);
        if (v == NULL)
            return SM_ERR_MEMOIRE;
        params[nb].nom = bruts[i].nom;
        params[nb].valeur = v;
        nb++;
    }
    res->params = params;
    res->nb = nb;
    if (avert != NULL)
        *avert |= av;
    return SM_OK;
}

const char *parametres_trouver(const ValeurStructuree *v, const char *nom)
{
    for (size_t i = 0; i < v->nb; i++)
        if (strcmp(v->params[i].nom, nom) == 0)
            return v->params[i].valeur;
    return NULL;
}
