/* garde_fou.c — garde-fou de sortie de l'IA (voir garde_fou.h). */
#include "agents/garde_fou.h"
#include "agents/categories.h"
#include "util/erreurs.h"
#include "util/temps.h"
#include "util/utf8.h"

#include "cJSON.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define DECALAGE_TUNIS  3600              /* Africa/Tunis : UTC+1, sans heure d'été */
#define MAINTENANT_MAX  253402300799LL    /* 9999-12-31T23:59:59Z */

static const char *const ETIQUETTES[GARDE_NB_ETIQUETTES] = {
    "examen", "ds", "tp", "devoir", "rendu", "projet", "cours", "td", "support",
    "administration", "inscription", "attestation", "paiement", "bourse", "stage", "pfe",
    "emploi", "club", "evenement", "atelier", "conference", "hackathon", "formation",
    "urgent", "rappel", "annulation", "report", "changement-salle", "resultats", "notes",
    "promo", "newsletter", "personnel", "securite"
};

static const char *const MOTIFS[] = {
    "ok", "taille", "json_invalide", "texte_en_trop", "pas_un_objet", "profondeur",
    "caractere_interdit", "cle_double", "champ_inconnu", "champ_manquant", "type_invalide",
    "categorie", "etiquette", "trop_etiquettes", "confiance", "texte_trop_long", "lien",
    "date_impossible", "date_lointaine", "trop_evenements", "type_evenement"
};
_Static_assert(sizeof MOTIFS / sizeof MOTIFS[0] == GARDE_NB_MOTIFS, "un nom par motif");

const char *garde_motif_nom(GardeMotif m)
{
    return (int)m >= 0 && m < GARDE_NB_MOTIFS ? MOTIFS[m] : "inconnu";
}

const char *garde_etiquette(size_t i)
{
    return i < GARDE_NB_ETIQUETTES ? ETIQUETTES[i] : NULL;
}

static unsigned char minuscule(unsigned char o)
{
    return o >= 'A' && o <= 'Z' ? (unsigned char)(o - 'A' + 'a') : o;
}

/* Égalité de deux chaînes, casse ASCII ignorée (les octets non ASCII doivent être égaux). */
static int egal_sans_casse(const char *a, const char *b)
{
    for (;; a++, b++) {
        unsigned char x = minuscule((unsigned char)*a), y = minuscule((unsigned char)*b);
        if (x != y)
            return 0;
        if (x == '\0')
            return 1;
    }
}

int garde_etiquette_indice(const char *etiquette)
{
    if (etiquette == NULL)
        return -1;
    for (int i = 0; i < GARDE_NB_ETIQUETTES; i++)
        if (egal_sans_casse(etiquette, ETIQUETTES[i]))
            return i;
    return -1;
}

/* ---- Caractères ---- */

/* Point de code d'une séquence UTF-8 valide de l octets. */
static uint32_t decoder(const unsigned char *s, size_t l)
{
    if (l == 1)
        return s[0];
    uint32_t cp = s[0] & (l == 2 ? 0x1F : l == 3 ? 0x0F : 0x07);
    for (size_t i = 1; i < l; i++)
        cp = (cp << 6) | (s[i] & 0x3F);
    return cp;
}

/* Blancs ramenés à une espace dans les textes : tabulation, sauts de ligne, espaces
 * spéciales, séparateurs de ligne et de paragraphe. */
int garde_fou_caractere_blanc(uint32_t cp)
{
    return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == 0xA0 || cp == 0x1680 ||
           (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 || cp == 0x2029 || cp == 0x202F ||
           cp == 0x205F || cp == 0x3000;
}

/* Caractères refusés dans un texte de l'IA : contrôles, invisibles et mise en forme, zones
 * privées, non-caractères. */
int garde_fou_caractere_interdit(uint32_t cp)
{
    if (cp < 0x20 || (cp >= 0x7F && cp <= 0x9F))
        return 1;
    if (cp == 0xAD || cp == 0x34F || cp == 0x61C || cp == 0x115F || cp == 0x1160 ||
        cp == 0x17B4 || cp == 0x17B5 || cp == 0x3164 || cp == 0xFEFF || cp == 0xFFA0)
        return 1;
    if ((cp >= 0x180B && cp <= 0x180F) || (cp >= 0x200B && cp <= 0x200F) ||
        (cp >= 0x202A && cp <= 0x202E) || (cp >= 0x2060 && cp <= 0x206F) ||
        (cp >= 0xFE00 && cp <= 0xFE0F) || (cp >= 0xFFF0 && cp <= 0xFFFB) ||
        (cp >= 0x1BCA0 && cp <= 0x1BCA3) || (cp >= 0x1D173 && cp <= 0x1D17A))
        return 1;
    if ((cp >= 0xE000 && cp <= 0xF8FF) || (cp >= 0xE0000 && cp <= 0xE0FFF) || cp >= 0xF0000)
        return 1;   /* zone privée ; caractères « tag » et sélecteurs de variante supplémentaires */
    return (cp >= 0xFDD0 && cp <= 0xFDEF) || (cp & 0xFFFE) == 0xFFFE;   /* non-caractères */
}

/* Forme repliée d'un caractère pour chercher les liens : ASCII en minuscules, pleine chasse
 * ramenée à l'ASCII, sosies de « . », « / » et « : », blancs → espace ; tout autre caractère
 * non ASCII → 0x80 (compte comme une lettre d'un nom de domaine). */
static unsigned char plier(uint32_t cp)
{
    if (cp >= 0xFF01 && cp <= 0xFF5E)
        cp -= 0xFEE0;
    if (cp < 0x80)
        return minuscule((unsigned char)cp);
    if (cp == 0x3002 || cp == 0xFF61 || cp == 0x2024 || cp == 0xFE52)
        return '.';
    if (cp == 0x2044 || cp == 0x2215 || cp == 0x29F8 || cp == 0x2571)
        return '/';
    if (cp == 0x2236 || cp == 0xA789 || cp == 0xFE55 || cp == 0xFE13 || cp == 0x589)
        return ':';
    if (garde_fou_caractere_blanc(cp))
        return ' ';
    return 0x80;
}

static int caractere_domaine(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == 0x80;
}

/* Un chemin « .xx/ » : un point précédé d'un caractère de nom de domaine, suivi d'au moins deux
 * autres dont une lettre, puis d'une barre. Chaque point ne lit que la suite qui le suit, jusqu'au
 * prochain caractère hors du nom : le coût reste linéaire. */
static int chemin_domaine(const unsigned char *f, size_t n)
{
    for (size_t i = 1; i < n; i++) {
        if (f[i] != '.' || !caractere_domaine(f[i - 1]))
            continue;
        size_t j = i + 1;
        int lettre = 0;
        while (j < n && caractere_domaine(f[j])) {
            if ((f[j] >= 'a' && f[j] <= 'z') || f[j] == 0x80)
                lettre = 1;
            j++;
        }
        if (j - i - 1 >= 2 && lettre && j < n && f[j] == '/')
            return 1;
    }
    return 0;
}

int garde_fou_lien(const char *texte)
{
    if (texte == NULL)
        return 0;
    size_t n = strlen(texte);
    if (n == SIZE_MAX)
        return 1;
    unsigned char *f = malloc(n + 1);
    if (f == NULL)
        return 1;   /* dans le doute, refus */
    size_t m = 0;
    for (size_t i = 0; i < n;) {
        size_t l = utf8_sequence_valide((const unsigned char *)texte + i, n - i);
        uint32_t cp = l == 0 ? 0xFFFD : decoder((const unsigned char *)texte + i, l);
        i += l == 0 ? 1 : l;
        f[m++] = plier(cp);
    }
    f[m] = '\0';
    static const char *const MOTIFS_LIEN[] = { "http", "www.", "://", "mailto:", "javascript:" };
    int lien = 0;
    for (size_t k = 0; k < sizeof MOTIFS_LIEN / sizeof MOTIFS_LIEN[0] && !lien; k++)
        lien = strstr((const char *)f, MOTIFS_LIEN[k]) != NULL;
    if (!lien)
        lien = chemin_domaine(f, m);
    free(f);
    return lien;
}

/*
 * Copie dans dest (taille octets) le texte s (UTF-8 lu par cJSON) normalisé : blancs ramenés à
 * une espace, réduits et retirés aux bouts. Refuse un caractère interdit, plus de points_max
 * points de code, un texte qui ne tient pas dans dest, ou un lien.
 */
static GardeMotif texte_propre(const char *s, size_t points_max, char *dest, size_t taille)
{
    const unsigned char *u = (const unsigned char *)s;
    size_t n = strlen(s), o = 0, points = 0;
    int espace = 0;
    for (size_t i = 0; i < n;) {
        size_t l = utf8_sequence_valide(u + i, n - i);
        if (l == 0)
            return GARDE_CARACTERE;
        uint32_t cp = decoder(u + i, l);
        if (garde_fou_caractere_blanc(cp)) {
            espace = o > 0;
            i += l;
            continue;
        }
        if (garde_fou_caractere_interdit(cp))
            return GARDE_CARACTERE;
        size_t besoin = l + (espace ? 1 : 0);
        points += espace ? 2 : 1;
        if (points > points_max || besoin >= taille - o)
            return GARDE_TEXTE_LONG;
        if (espace)
            dest[o++] = ' ';
        memcpy(dest + o, u + i, l);
        o += l;
        espace = 0;
        i += l;
    }
    dest[o] = '\0';
    return garde_fou_lien(dest) ? GARDE_LIEN : GARDE_OK;
}

/* ---- Forme de la réponse ---- */

static int blanc_json(unsigned char o)
{
    return o == ' ' || o == '\t' || o == '\n' || o == '\r';
}

/*
 * Avant cJSON : taille, UTF-8 valide, aucun caractère de contrôle brut (hors blancs entre les
 * jetons), aucun « \u0000 », imbrication bornée (cJSON est récursif). Les chaînes sont suivies
 * pour que leurs crochets et accolades ne comptent pas.
 */
static GardeMotif prelire(const unsigned char *r, size_t n)
{
    if (n == 0 || n > GARDE_REPONSE_MAX)
        return GARDE_TAILLE;
    int dans_chaine = 0;
    size_t profondeur = 0;
    for (size_t i = 0; i < n;) {
        unsigned char o = r[i];
        if (o >= 0x80) {
            size_t l = utf8_sequence_valide(r + i, n - i);
            if (l == 0)
                return GARDE_CARACTERE;
            i += l;
            continue;
        }
        if (dans_chaine) {
            if (o < 0x20)
                return GARDE_CARACTERE;
            if (o == '"') {
                dans_chaine = 0;
            } else if (o == '\\') {
                if (i + 1 < n && r[i + 1] == 'u' && n - i >= 6 && memcmp(r + i + 2, "0000", 4) == 0)
                    return GARDE_CARACTERE;
                if (i + 1 < n && r[i + 1] < 0x80) {
                    i += 2;   /* le caractère échappé ne ferme pas la chaîne */
                    continue;
                }
            }
            i++;
            continue;
        }
        if (o == '"') {
            dans_chaine = 1;
        } else if (o == '{' || o == '[') {
            if (++profondeur > GARDE_PROFONDEUR_MAX)
                return GARDE_PROFONDEUR;
        } else if (o == '}' || o == ']') {
            if (profondeur > 0)
                profondeur--;
        } else if (o < 0x20 && !blanc_json(o)) {
            return GARDE_CARACTERE;
        }
        i++;
    }
    return GARDE_OK;
}

/* Lit la réponse : un seul objet JSON, entouré de blancs seulement. *racine reçoit l'objet (à
 * libérer avec cJSON_Delete) si GARDE_OK. */
static GardeMotif lire_objet(const char *reponse, size_t n, cJSON **racine)
{
    *racine = NULL;
    const unsigned char *r = (const unsigned char *)reponse;
    GardeMotif m = prelire(r, n);
    if (m != GARDE_OK)
        return m;
    size_t debut = 0;
    while (debut < n && blanc_json(r[debut]))
        debut++;
    if (debut == n)
        return GARDE_JSON;
    /* Le début d'une valeur JSON : écarte aussi la marque d'ordre des octets, que cJSON sauterait. */
    unsigned char c = r[debut];
    if (!(c == '{' || c == '[' || c == '"' || c == '-' || (c >= '0' && c <= '9') || c == 't' ||
          c == 'f' || c == 'n'))
        return GARDE_JSON;
    const char *fin = NULL;
    cJSON *j = cJSON_ParseWithLengthOpts(reponse + debut, n - debut, &fin, 0);
    if (j == NULL)
        return GARDE_JSON;   /* syntaxe, ou mémoire insuffisante : refus dans les deux cas */
    if (!cJSON_IsObject(j)) {
        cJSON_Delete(j);
        return GARDE_PAS_UN_OBJET;
    }
    for (const unsigned char *p = (const unsigned char *)fin; p < r + n; p++) {
        if (!blanc_json(*p)) {
            cJSON_Delete(j);
            return GARDE_TEXTE_EN_TROP;
        }
    }
    *racine = j;
    return GARDE_OK;
}

/* Range les membres de objet dans valeurs[] d'après leur nom (comparé à la casse près) : clé
 * inconnue ou en double refusée. Les champs absents restent NULL. */
static GardeMotif lire_champs(const cJSON *objet, const char *const *noms, size_t nb,
                              const cJSON **valeurs)
{
    for (size_t k = 0; k < nb; k++)
        valeurs[k] = NULL;
    for (const cJSON *c = objet->child; c != NULL; c = c->next) {
        size_t k = 0;
        while (k < nb && (c->string == NULL || strcmp(c->string, noms[k]) != 0))
            k++;
        if (k == nb)
            return GARDE_CHAMP_INCONNU;
        if (valeurs[k] != NULL)
            return GARDE_CLE_DOUBLE;
        valeurs[k] = c;
    }
    return GARDE_OK;
}

static int finir(GardeMotif m, GardeMotif *motif)
{
    if (motif != NULL)
        *motif = m;
    return m == GARDE_OK ? SM_OK : SM_ERR_FORMAT;
}

/* ---- Agent b ---- */

enum { B_CATEGORIE, B_ETIQUETTES, B_CONFIANCE, B_JUSTIFICATION, B_NB };
static const char *const CHAMPS_B[B_NB] = { "categorie", "etiquettes", "confiance", "justification" };

static GardeMotif verifier_classification(const cJSON *racine, Classification *c)
{
    const cJSON *v[B_NB];
    GardeMotif m = lire_champs(racine, CHAMPS_B, B_NB, v);
    if (m != GARDE_OK)
        return m;
    for (int k = 0; k < B_NB; k++)
        if (v[k] == NULL)
            return GARDE_CHAMP_MANQUANT;
    if (!cJSON_IsString(v[B_CATEGORIE]) || !cJSON_IsArray(v[B_ETIQUETTES]) ||
        !cJSON_IsNumber(v[B_CONFIANCE]) || !cJSON_IsString(v[B_JUSTIFICATION]))
        return GARDE_TYPE;

    if (categorie_depuis_nom(v[B_CATEGORIE]->valuestring, &c->categorie) != SM_OK ||
        c->categorie == CAT_INCONNU)
        return GARDE_CATEGORIE;

    size_t nb = 0;
    for (const cJSON *e = v[B_ETIQUETTES]->child; e != NULL; e = e->next)
        if (++nb > CLASSIFICATION_ETIQUETTES_MAX)
            return GARDE_TROP_ETIQUETTES;
    int indices[CLASSIFICATION_ETIQUETTES_MAX];
    c->nb_etiquettes = 0;
    for (const cJSON *e = v[B_ETIQUETTES]->child; e != NULL; e = e->next) {
        if (!cJSON_IsString(e))
            return GARDE_TYPE;
        int i = garde_etiquette_indice(e->valuestring);
        if (i < 0)
            return GARDE_ETIQUETTE;
        int deja = 0;
        for (int k = 0; k < c->nb_etiquettes; k++)
            deja |= indices[k] == i;
        if (deja)
            continue;
        indices[c->nb_etiquettes] = i;
        /* Les étiquettes de la liste tiennent toutes dans CLASSIFICATION_ETIQUETTE_OCTETS. */
        strcpy(c->etiquettes[c->nb_etiquettes], ETIQUETTES[i]);
        c->nb_etiquettes++;
    }

    double confiance = v[B_CONFIANCE]->valuedouble;
    if (!isfinite(confiance) || confiance < 0.0 || confiance > 1.0)
        return GARDE_CONFIANCE;
    c->confiance = confiance == 0.0 ? 0.0f : (float)confiance;   /* -0 devient 0 */

    return texte_propre(v[B_JUSTIFICATION]->valuestring, CLASSIFICATION_JUSTIFICATION_POINTS,
                        c->justification, sizeof c->justification);
}

int garde_fou_categorie(const char *reponse, size_t n, Classification *out, GardeMotif *motif)
{
    if (out == NULL || (reponse == NULL && n > 0))
        return SM_ERR_ARGUMENT;
    cJSON *racine = NULL;
    GardeMotif m = lire_objet(reponse, n, &racine);
    if (m == GARDE_OK) {
        Classification c;
        memset(&c, 0, sizeof c);
        m = verifier_classification(racine, &c);
        cJSON_Delete(racine);
        if (m == GARDE_OK)
            *out = c;
    }
    return finir(m, motif);
}

/* ---- Agent c ---- */

static int chiffres(const char *s, size_t n, int *valeur)
{
    int v = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9')
            return 0;
        v = v * 10 + (s[i] - '0');
    }
    *valeur = v;
    return 1;
}

int garde_fou_date_iso(const char *s, int64_t *utc, int *journee)
{
    if (s == NULL || utc == NULL || journee == NULL)
        return SM_ERR_ARGUMENT;
    size_t n = strlen(s);
    int a, mo, j;
    if (n < 10 || !chiffres(s, 4, &a) || s[4] != '-' || !chiffres(s + 5, 2, &mo) || s[7] != '-' ||
        !chiffres(s + 8, 2, &j) || !temps_date_valide(a, mo, j))
        return SM_ERR_FORMAT;
    int64_t jours = temps_jours_depuis_epoque(a, mo, j);
    if (n == 10) {
        *utc = jours * 86400 - DECALAGE_TUNIS;
        *journee = 1;
        return SM_OK;
    }
    int h, mi, se = 0;
    if (n < 16 || s[10] != 'T' || !chiffres(s + 11, 2, &h) || s[13] != ':' || !chiffres(s + 14, 2, &mi))
        return SM_ERR_FORMAT;
    size_t i = 16;
    if (i < n && s[i] == ':') {
        if (n < 19 || !chiffres(s + 17, 2, &se))
            return SM_ERR_FORMAT;
        i = 19;
    }
    if (h > 23 || mi > 59 || se > 59)
        return SM_ERR_FORMAT;
    int64_t decalage = DECALAGE_TUNIS;
    if (i < n) {
        int dh, dm;
        if (s[i] == 'Z' && n == i + 1)
            decalage = 0;
        else if ((s[i] == '+' || s[i] == '-') && n == i + 6 && chiffres(s + i + 1, 2, &dh) &&
                 s[i + 3] == ':' && chiffres(s + i + 4, 2, &dm) && dh <= 14 && dm <= 59)
            decalage = (s[i] == '-' ? -1 : 1) * (int64_t)(dh * 3600 + dm * 60);
        else
            return SM_ERR_FORMAT;
    }
    *utc = jours * 86400 + h * 3600 + mi * 60 + se - decalage;
    *journee = 0;
    return SM_OK;
}

static int proche(int64_t t, int64_t maintenant)
{
    return t >= maintenant - GARDE_ECART_MAX && t <= maintenant + GARDE_ECART_MAX;
}

enum { C_TITRE, C_DEBUT, C_FIN, C_LIEU, C_TYPE, C_NB };
static const char *const CHAMPS_C[C_NB] = { "titre", "debut", "fin", "lieu", "type" };

static GardeMotif verifier_evenement(const cJSON *objet, int64_t maintenant, EvenementIA *e)
{
    if (!cJSON_IsObject(objet))
        return GARDE_TYPE;
    const cJSON *v[C_NB];
    GardeMotif m = lire_champs(objet, CHAMPS_C, C_NB, v);
    if (m != GARDE_OK)
        return m;
    if (v[C_TITRE] == NULL || v[C_DEBUT] == NULL)
        return GARDE_CHAMP_MANQUANT;
    for (int k = 0; k < C_NB; k++)
        if (v[k] != NULL && !cJSON_IsString(v[k]))
            return GARDE_TYPE;

    m = texte_propre(v[C_TITRE]->valuestring, GARDE_TITRE_POINTS, e->titre, sizeof e->titre);
    if (m == GARDE_OK && v[C_LIEU] != NULL)
        m = texte_propre(v[C_LIEU]->valuestring, GARDE_LIEU_POINTS, e->lieu, sizeof e->lieu);
    if (m != GARDE_OK)
        return m;

    if (garde_fou_date_iso(v[C_DEBUT]->valuestring, &e->debut, &e->journee) != SM_OK)
        return GARDE_DATE;
    if (!proche(e->debut, maintenant))
        return GARDE_DATE_LOINTAINE;
    if (v[C_FIN] != NULL) {
        int journee_fin;
        if (garde_fou_date_iso(v[C_FIN]->valuestring, &e->fin, &journee_fin) != SM_OK)
            return GARDE_DATE;
        if (!proche(e->fin, maintenant))
            return GARDE_DATE_LOINTAINE;
        if (journee_fin) {
            /* Dernier jour compris : il ne précède pas le jour du début (à Tunis), et la fin,
             * exclue, est au minuit suivant. */
            int64_t local = e->debut + DECALAGE_TUNIS;
            int64_t jour_debut = (local >= 0 ? local / 86400 : -((-local + 86399) / 86400)) * 86400 -
                                 DECALAGE_TUNIS;
            if (e->fin < jour_debut)
                return GARDE_DATE;
            e->fin += 86400;
        } else if (e->fin < e->debut) {
            return GARDE_DATE;
        }
    }

    if (v[C_TYPE] == NULL) {
        e->type = evenement_type(e->titre, NULL);
        return GARDE_OK;
    }
    for (int t = EVT_EXAMEN; t <= EVT_AUTRE; t++) {
        if (egal_sans_casse(v[C_TYPE]->valuestring, evenement_type_nom((TypeEvenement)t))) {
            e->type = (TypeEvenement)t;
            return GARDE_OK;
        }
    }
    return GARDE_TYPE_EVENEMENT;
}

static GardeMotif verifier_evenements(const cJSON *racine, int64_t maintenant, EvenementsIA *e)
{
    static const char *const CHAMPS[] = { "evenements" };
    const cJSON *v[1];
    GardeMotif m = lire_champs(racine, CHAMPS, 1, v);
    if (m != GARDE_OK)
        return m;
    if (v[0] == NULL)
        return GARDE_CHAMP_MANQUANT;
    if (!cJSON_IsArray(v[0]))
        return GARDE_TYPE;
    size_t nb = 0;
    for (const cJSON *x = v[0]->child; x != NULL; x = x->next)
        if (++nb > GARDE_EVENEMENTS_MAX)
            return GARDE_TROP_EVENEMENTS;
    e->nb = 0;
    for (const cJSON *x = v[0]->child; x != NULL; x = x->next) {
        m = verifier_evenement(x, maintenant, &e->evenements[e->nb]);
        if (m != GARDE_OK)
            return m;
        e->nb++;
    }
    return GARDE_OK;
}

int garde_fou_evenements(const char *reponse, size_t n, int64_t maintenant, EvenementsIA *out,
                         GardeMotif *motif)
{
    if (out == NULL || (reponse == NULL && n > 0) || maintenant < 0 || maintenant > MAINTENANT_MAX)
        return SM_ERR_ARGUMENT;
    cJSON *racine = NULL;
    GardeMotif m = lire_objet(reponse, n, &racine);
    if (m == GARDE_OK) {
        EvenementsIA *e = calloc(1, sizeof *e);
        if (e == NULL) {
            m = GARDE_JSON;   /* mémoire insuffisante : refus, comme un échec de cJSON */
        } else {
            m = verifier_evenements(racine, maintenant, e);
            if (m == GARDE_OK)
                *out = *e;
            free(e);
        }
        cJSON_Delete(racine);
    }
    return finir(m, motif);
}
