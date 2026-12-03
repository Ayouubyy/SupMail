/* expediteur.c — vérification de l'expéditeur, cahier des charges §7.4 (voir expediteur.h). */
#include "security/expediteur.h"
#include "mime/adresses.h"
#include "mime/entetes.h"
#include "security/levenshtein.h"
#include "util/arene.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/utf8.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COUCHE "expediteur"

/* Domaine normalisé le plus long accepté (RFC 1035 : 253 caractères). */
#define DOMAINE_MAX 253

static const char *const DOMAINES_DEFAUT[] = { "supcom.tn" };
static const char *const NOMS_DEFAUT[] = {
    "SUP'COM", "Scolarit\xC3\xA9", "Direction des \xC3\xA9tudes", "Direction", "Administration"
};

void expediteur_config_defaut(ConfigExpediteur *c)
{
    c->domaines_confiance = DOMAINES_DEFAUT;
    c->nb_domaines = sizeof DOMAINES_DEFAUT / sizeof DOMAINES_DEFAUT[0];
    c->noms_proteges = NOMS_DEFAUT;
    c->nb_noms = sizeof NOMS_DEFAUT / sizeof NOMS_DEFAUT[0];
}

static char minuscule(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int est_blanc(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* ======================================================================================
 * Authentication-Results (RFC 8601)
 * ====================================================================================== */

typedef enum { J_FIN, J_MOT, J_EGAL, J_POINT_VIRGULE, J_BARRE, J_CHAINE } TypeJeton;

typedef struct {
    const char *p;
    TypeJeton   type;
    const char *debut;   /* J_MOT : premier caractère du mot */
    size_t      lg;
} Lexeur;

/* Passe les blancs, les commentaires (imbriqués, avec échappements, sans récursion) et les
 * parenthèses fermantes orphelines. Un commentaire jamais fermé va jusqu'au bout. */
static void passer_cfws(Lexeur *lx)
{
    for (;;) {
        char c = *lx->p;
        if (est_blanc(c) || c == ')') {
            lx->p++;
        } else if (c == '(') {
            size_t profondeur = 0;
            while (*lx->p != '\0') {
                c = *lx->p++;
                if (c == '\\' && *lx->p != '\0')
                    lx->p++;
                else if (c == '(')
                    profondeur++;
                else if (c == ')' && --profondeur == 0)
                    break;
            }
        } else {
            return;
        }
    }
}

static int est_delimiteur(char c)
{
    return c == '\0' || est_blanc(c) || c == '(' || c == ')' || c == ';' || c == '=' || c == '"'
        || c == '/';
}

static void jeton_suivant(Lexeur *lx)
{
    passer_cfws(lx);
    char c = *lx->p;
    lx->debut = lx->p;
    lx->lg = 0;
    if (c == '\0') {
        lx->type = J_FIN;
    } else if (c == ';') {
        lx->type = J_POINT_VIRGULE;
        lx->p++;
    } else if (c == '=') {
        lx->type = J_EGAL;
        lx->p++;
    } else if (c == '/') {
        lx->type = J_BARRE;
        lx->p++;
    } else if (c == '"') {
        /* Chaîne entre guillemets (avec échappements) ; jamais fermée : jusqu'au bout. */
        lx->type = J_CHAINE;
        lx->p++;
        while (*lx->p != '\0' && *lx->p != '"') {
            if (*lx->p == '\\' && lx->p[1] != '\0')
                lx->p++;
            lx->p++;
        }
        if (*lx->p == '"')
            lx->p++;
    } else {
        lx->type = J_MOT;
        while (!est_delimiteur(*lx->p))
            lx->p++;
        lx->lg = (size_t)(lx->p - lx->debut);
    }
}

/* Le mot courant vaut-il nom (casse ignorée) ? */
static int mot_egal(const Lexeur *lx, const char *nom)
{
    size_t n = strlen(nom);
    if (lx->type != J_MOT || lx->lg != n)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (minuscule(lx->debut[i]) != nom[i])
            return 0;
    return 1;
}

static int est_echec(const char *resultat)
{
    return strcmp(resultat, "fail") == 0 || strcmp(resultat, "hardfail") == 0;
}

/* Note le résultat du mot courant dans champ, selon la règle de expediteur_lire_authentification.
 * Un résultat qui n'est pas un mot-clé (lettres, chiffres, tiret ; 15 caractères au plus) est ignoré. */
static void noter_resultat(const Lexeur *lx, char champ[16], int pass_l_emporte)
{
    if (lx->type != J_MOT || lx->lg == 0 || lx->lg > 15)
        return;
    char res[16];
    for (size_t i = 0; i < lx->lg; i++) {
        char c = minuscule(lx->debut[i]);
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'))
            return;
        res[i] = c;
    }
    res[lx->lg] = '\0';
    int remplacer = champ[0] == '\0'
                 || (pass_l_emporte && strcmp(res, "pass") == 0)
                 || (!pass_l_emporte && est_echec(res));
    if (remplacer)
        memcpy(champ, res, lx->lg + 1);
}

void expediteur_lire_authentification(const char *valeur, ResultatExpediteur *r)
{
    r->spf[0] = r->dkim[0] = r->dmarc[0] = '\0';
    if (valeur == NULL)
        return;

    /* La valeur est une suite de segments séparés par « ; ». Le premier est l'authserv-id (avec
     * sa version éventuelle), sauf s'il commence par « méthode = » (forme d'Exchange Online).
     * Chaque segment suivant commence par « méthode [/ version] = résultat », puis viennent la
     * raison et les propriétés, ignorées. */
    Lexeur lx = { valeur, J_FIN, valeur, 0 };
    jeton_suivant(&lx);
    while (lx.type != J_FIN) {
        if (lx.type == J_MOT) {
            char *champ = NULL;
            int pass_l_emporte = 0;
            if (mot_egal(&lx, "spf"))
                champ = r->spf;
            else if (mot_egal(&lx, "dkim"))
                champ = r->dkim, pass_l_emporte = 1;
            else if (mot_egal(&lx, "dmarc"))
                champ = r->dmarc;
            jeton_suivant(&lx);
            if (lx.type == J_BARRE) {          /* version de la méthode */
                jeton_suivant(&lx);
                if (lx.type == J_MOT)
                    jeton_suivant(&lx);
            }
            if (lx.type == J_EGAL) {
                jeton_suivant(&lx);
                if (champ != NULL)
                    noter_resultat(&lx, champ, pass_l_emporte);
            }
        }
        /* Reste du segment. */
        while (lx.type != J_FIN && lx.type != J_POINT_VIRGULE)
            jeton_suivant(&lx);
        if (lx.type == J_POINT_VIRGULE)
            jeton_suivant(&lx);
    }
}

/* ======================================================================================
 * Domaines : décodage (UTF-8, Punycode)
 * ====================================================================================== */

#define CP_REMPLACEMENT 0xFFFDu
#define PUNYCODE_ECHEC  ((size_t)-1)

/* Un label « xn-- » plus long que la limite de la RFC 1035 n'est pas décodé (il reste tel quel) :
 * le décodage insère les points un à un, en O(n²) sur la longueur du label. */
#define LABEL_MAX 63

/* Forme canonique d'un domaine d'au plus DOMAINE_MAX octets : au plus 4 octets UTF-8 par octet. */
#define CANON_MAX (4 * DOMAINE_MAX + 1)

/* Point de code qui commence en s (n octets disponibles, n ≥ 1) ; *lg reçoit sa longueur. Un octet
 * qui ne commence pas une séquence UTF-8 valide donne U+FFFD et compte pour un octet. */
static uint32_t lire_point(const unsigned char *s, size_t n, size_t *lg)
{
    size_t l = utf8_sequence_valide(s, n);
    if (l == 0) {
        *lg = 1;
        return CP_REMPLACEMENT;
    }
    *lg = l;
    if (l == 1)
        return s[0];
    uint32_t cp = s[0] & (l == 2 ? 0x1Fu : l == 3 ? 0x0Fu : 0x07u);
    for (size_t k = 1; k < l; k++)
        cp = (cp << 6) | (s[k] & 0x3Fu);
    return cp;
}

/* Points qui séparent les labels (IDNA) : ASCII, idéographique, pleine chasse, demi-chasse. */
static int est_point(uint32_t cp)
{
    return cp == '.' || cp == 0x3002 || cp == 0xFF0E || cp == 0xFF61;
}

enum { PC_BASE = 36, PC_TMIN = 1, PC_TMAX = 26, PC_SKEW = 38, PC_DAMP = 700,
       PC_BIAIS_INITIAL = 72, PC_N_INITIAL = 128 };

static uint32_t punycode_adapter(uint32_t delta, uint32_t nb_points, int premier)
{
    delta = premier ? delta / PC_DAMP : delta / 2;
    delta += delta / nb_points;
    uint32_t k = 0;
    while (delta > ((PC_BASE - PC_TMIN) * PC_TMAX) / 2) {
        delta /= PC_BASE - PC_TMIN;
        k += PC_BASE;
    }
    return k + (PC_BASE - PC_TMIN + 1) * delta / (delta + PC_SKEW);
}

static int punycode_chiffre(char c)
{
    if (c >= 'a' && c <= 'z')
        return c - 'a';
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c >= '0' && c <= '9')
        return c - '0' + 26;
    return -1;
}

/*
 * Décodeur Punycode (RFC 3492 §6.2) de s[0..n), ce qui suit « xn-- », dans sortie (cap places).
 * Renvoie le nombre de points, ou PUNYCODE_ECHEC : octet hors ASCII, chiffre invalide, débordement,
 * point de code ASCII, demi-code ou au-delà de U+10FFFF, ou aucun point inséré (ce ne serait pas
 * un A-label). Chaque point produit consomme au moins un octet : le résultat tient en n places.
 */
static size_t punycode_decoder(const char *s, size_t n, uint32_t *sortie, size_t cap)
{
    size_t nb = 0, pos = 0, tiret = n;
    for (size_t j = n; j > 0; j--)
        if (s[j - 1] == '-') {
            tiret = j - 1;
            break;
        }
    /* Points de base : ceux qui précèdent le dernier tiret (s'il n'est pas en tête). */
    if (tiret < n && tiret > 0) {
        if (tiret > cap)
            return PUNYCODE_ECHEC;
        for (size_t j = 0; j < tiret; j++) {
            if ((unsigned char)s[j] >= 0x80)
                return PUNYCODE_ECHEC;
            sortie[nb++] = (unsigned char)s[j];
        }
        pos = tiret + 1;
    }
    size_t nb_base = nb;
    uint32_t cp = PC_N_INITIAL, i = 0, biais = PC_BIAIS_INITIAL;
    while (pos < n) {
        uint32_t ancien_i = i, w = 1;
        for (uint32_t k = PC_BASE;; k += PC_BASE) {
            if (pos >= n)
                return PUNYCODE_ECHEC;
            int chiffre = punycode_chiffre(s[pos++]);
            if (chiffre < 0 || (uint32_t)chiffre > (UINT32_MAX - i) / w)
                return PUNYCODE_ECHEC;
            i += (uint32_t)chiffre * w;
            uint32_t t = k <= biais ? PC_TMIN : k >= biais + PC_TMAX ? PC_TMAX : k - biais;
            if ((uint32_t)chiffre < t)
                break;
            if (w > UINT32_MAX / (PC_BASE - t))
                return PUNYCODE_ECHEC;
            w *= PC_BASE - t;
        }
        if (nb >= cap)
            return PUNYCODE_ECHEC;
        uint32_t nb_points = (uint32_t)nb + 1;
        biais = punycode_adapter(i - ancien_i, nb_points, ancien_i == 0);
        if (i / nb_points > UINT32_MAX - cp)
            return PUNYCODE_ECHEC;
        cp += i / nb_points;
        i %= nb_points;
        if (cp < 0x80 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
            return PUNYCODE_ECHEC;
        memmove(sortie + i + 1, sortie + i, (nb - i) * sizeof *sortie);
        sortie[i] = cp;
        nb++;
        i++;
    }
    return nb > nb_base ? nb : PUNYCODE_ECHEC;
}

/* Points de code du domaine src[0..n) dans cp, qui a n places (chaque point consomme au moins un
 * octet) : UTF-8 décodé, points de séparation changés en '.', labels « xn-- » d'au plus LABEL_MAX
 * octets décodés (un label invalide reste tel quel). Renvoie le nombre de points. */
static size_t decoder_domaine(const char *src, size_t n, uint32_t *cp)
{
    const unsigned char *s = (const unsigned char *)src;
    size_t nb = 0, i = 0;
    for (;;) {
        size_t debut = i, nb_debut = nb, lg = 0;
        int ascii = 1;
        while (i < n) {
            uint32_t c = lire_point(s + i, n - i, &lg);
            if (est_point(c))
                break;
            ascii &= c < 0x80;
            cp[nb++] = c;
            i += lg;
        }
        size_t lg_label = i - debut;
        if (ascii && lg_label > 4 && lg_label <= LABEL_MAX && (s[debut] | 0x20) == 'x'
            && (s[debut + 1] | 0x20) == 'n' && s[debut + 2] == '-' && s[debut + 3] == '-') {
            uint32_t label[LABEL_MAX];
            size_t k = punycode_decoder(src + debut + 4, lg_label - 4, label, LABEL_MAX);
            if (k != PUNYCODE_ECHEC && k <= nb - nb_debut) {
                memcpy(cp + nb_debut, label, k * sizeof *cp);
                nb = nb_debut + k;
            }
        }
        if (i >= n)
            return nb;
        cp[nb++] = '.';
        i += lg;
    }
}

/* Retire les blancs autour, un « @ » de tête et un point final. Renvoie le début du domaine et sa
 * longueur dans *n (0 pour NULL). */
static const char *rogner_domaine(const char *src, size_t *n)
{
    *n = 0;
    if (src == NULL)
        return "";
    while (est_blanc(*src))
        src++;
    if (*src == '@')
        src++;
    size_t lg = strlen(src);
    while (lg > 0 && est_blanc(src[lg - 1]))
        lg--;
    if (lg > 0 && src[lg - 1] == '.')
        lg--;
    *n = lg;
    return src;
}

/* ======================================================================================
 * Domaines de confiance
 * ====================================================================================== */

/* Minuscule d'un point de code : ASCII, Latin-1, grec et cyrillique de base. */
static uint32_t minuscule_point(uint32_t c)
{
    if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7)
        || (c >= 0x391 && c <= 0x3AB && c != 0x3A2) || (c >= 0x410 && c <= 0x42F))
        return c + 0x20;
    if (c >= 0x400 && c <= 0x40F)
        return c + 0x50;
    return c;
}

/* Forme canonique du domaine dans dst : rogné, labels « xn-- » décodés, en minuscules, en UTF-8.
 * 0 si le domaine est vide ou fait plus de DOMAINE_MAX octets. */
static int forme_canonique(const char *domaine, char dst[CANON_MAX])
{
    size_t n;
    const char *d = rogner_domaine(domaine, &n);
    if (n == 0 || n > DOMAINE_MAX)
        return 0;
    uint32_t cp[DOMAINE_MAX];
    size_t nb = decoder_domaine(d, n, cp);
    if (nb > 0 && cp[nb - 1] == '.')
        nb--;
    size_t lg = 0;
    for (size_t i = 0; i < nb; i++) {
        char o[4];
        int k = utf8_encoder(minuscule_point(cp[i]), o);
        memcpy(dst + lg, o, (size_t)k);
        lg += (size_t)k;
    }
    dst[lg] = '\0';
    return lg > 0;
}

/* Aucun label vide : pas de point au début, à la fin, ni deux de suite. */
static int labels_non_vides(const char *d)
{
    size_t n = strlen(d);
    return n > 0 && d[0] != '.' && d[n - 1] != '.' && strstr(d, "..") == NULL;
}

/* d est-il égal à t ou l'un de ses sous-domaines ? */
static int egal_ou_sous_domaine(const char *d, const char *t)
{
    size_t nd = strlen(d), nt = strlen(t);
    if (nd == nt)
        return memcmp(d, t, nt) == 0;
    return nd > nt + 1 && d[nd - nt - 1] == '.' && memcmp(d + nd - nt, t, nt) == 0;
}

static size_t nb_domaines(const ConfigExpediteur *c)
{
    return c->domaines_confiance == NULL ? 0 : c->nb_domaines;
}

int expediteur_domaine_confiance(const char *domaine, const ConfigExpediteur *c)
{
    ConfigExpediteur defaut;
    if (c == NULL) {
        expediteur_config_defaut(&defaut);
        c = &defaut;
    }
    char d[CANON_MAX], t[CANON_MAX];
    if (!forme_canonique(domaine, d) || !labels_non_vides(d))
        return 0;
    for (size_t i = 0; i < nb_domaines(c); i++)
        if (forme_canonique(c->domaines_confiance[i], t) && egal_ou_sous_domaine(d, t))
            return 1;
    return 0;
}

/* ======================================================================================
 * Repli des sosies
 * ====================================================================================== */

typedef struct {
    uint32_t    debut, fin;
    const char *repli;      /* "" : caractère invisible, supprimé */
} Repli;

/* Points de code non ASCII qui imitent un texte ASCII (accents retirés, lettres grecques et
 * cyrilliques à l'apparence latine, espaces, tirets, guillemets) ou qui ne se voient pas. Triés. */
static const Repli REPLIS[] = {
    { 0x00A0, 0x00A0, " " },  { 0x00AB, 0x00AB, "\"" }, { 0x00AD, 0x00AD, "" },
    { 0x00B4, 0x00B4, "'" },  { 0x00B7, 0x00B7, " " },  { 0x00BB, 0x00BB, "\"" },
    { 0x00C0, 0x00C5, "a" },  { 0x00C6, 0x00C6, "ae" }, { 0x00C7, 0x00C7, "c" },
    { 0x00C8, 0x00CB, "e" },  { 0x00CC, 0x00CF, "i" },  { 0x00D0, 0x00D0, "d" },
    { 0x00D1, 0x00D1, "n" },  { 0x00D2, 0x00D6, "o" },  { 0x00D8, 0x00D8, "o" },
    { 0x00D9, 0x00DC, "u" },  { 0x00DD, 0x00DD, "y" },  { 0x00DF, 0x00DF, "ss" },
    { 0x00E0, 0x00E5, "a" },  { 0x00E6, 0x00E6, "ae" }, { 0x00E7, 0x00E7, "c" },
    { 0x00E8, 0x00EB, "e" },  { 0x00EC, 0x00EF, "i" },  { 0x00F0, 0x00F0, "d" },
    { 0x00F1, 0x00F1, "n" },  { 0x00F2, 0x00F6, "o" },  { 0x00F8, 0x00F8, "o" },
    { 0x00F9, 0x00FC, "u" },  { 0x00FD, 0x00FD, "y" },  { 0x00FF, 0x00FF, "y" },
    /* Latin étendu */
    { 0x0100, 0x0105, "a" },  { 0x0106, 0x010D, "c" },  { 0x010E, 0x0111, "d" },
    { 0x0112, 0x011B, "e" },  { 0x011C, 0x0123, "g" },  { 0x0124, 0x0127, "h" },
    { 0x0128, 0x0131, "i" },  { 0x0132, 0x0133, "ij" }, { 0x0134, 0x0135, "j" },
    { 0x0136, 0x0138, "k" },  { 0x0139, 0x0142, "l" },  { 0x0143, 0x014B, "n" },
    { 0x014C, 0x0151, "o" },  { 0x0152, 0x0153, "oe" }, { 0x0154, 0x0159, "r" },
    { 0x015A, 0x0161, "s" },  { 0x0162, 0x0167, "t" },  { 0x0168, 0x0173, "u" },
    { 0x0174, 0x0175, "w" },  { 0x0176, 0x0178, "y" },  { 0x0179, 0x017E, "z" },
    { 0x017F, 0x017F, "s" },  { 0x0180, 0x0180, "b" },  { 0x01C0, 0x01C0, "l" },
    { 0x0237, 0x0237, "j" },  { 0x0251, 0x0251, "a" },  { 0x0261, 0x0261, "g" },
    { 0x0269, 0x026A, "i" },  { 0x0274, 0x0274, "n" },  { 0x028F, 0x028F, "y" },
    { 0x029F, 0x029F, "l" },  { 0x02BC, 0x02BC, "'" },
    /* Diacritiques combinants */
    { 0x0300, 0x036F, "" },
    /* Grec */
    { 0x0386, 0x0386, "a" },  { 0x0388, 0x0388, "e" },  { 0x0389, 0x0389, "h" },
    { 0x038A, 0x038A, "i" },  { 0x038C, 0x038C, "o" },  { 0x038E, 0x038E, "y" },
    { 0x0391, 0x0391, "a" },  { 0x0392, 0x0392, "b" },  { 0x0395, 0x0395, "e" },
    { 0x0396, 0x0396, "z" },  { 0x0397, 0x0397, "h" },  { 0x0399, 0x0399, "i" },
    { 0x039A, 0x039A, "k" },  { 0x039C, 0x039C, "m" },  { 0x039D, 0x039D, "n" },
    { 0x039F, 0x039F, "o" },  { 0x03A1, 0x03A1, "p" },  { 0x03A4, 0x03A4, "t" },
    { 0x03A5, 0x03A5, "y" },  { 0x03A7, 0x03A7, "x" },  { 0x03AA, 0x03AA, "i" },
    { 0x03AB, 0x03AB, "y" },  { 0x03AC, 0x03AC, "a" },  { 0x03AF, 0x03AF, "i" },
    { 0x03B1, 0x03B1, "a" },  { 0x03B3, 0x03B3, "y" },  { 0x03B9, 0x03B9, "i" },
    { 0x03BA, 0x03BA, "k" },  { 0x03BD, 0x03BD, "v" },  { 0x03BF, 0x03BF, "o" },
    { 0x03C1, 0x03C1, "p" },  { 0x03C5, 0x03C5, "u" },  { 0x03C7, 0x03C7, "x" },
    { 0x03C9, 0x03C9, "w" },  { 0x03CA, 0x03CA, "i" },  { 0x03CB, 0x03CB, "u" },
    { 0x03CC, 0x03CC, "o" },  { 0x03CD, 0x03CD, "u" },  { 0x03CE, 0x03CE, "w" },
    { 0x03F2, 0x03F2, "c" },  { 0x03F3, 0x03F3, "j" },  { 0x03F9, 0x03F9, "c" },
    /* Cyrillique */
    { 0x0400, 0x0401, "e" },  { 0x0405, 0x0405, "s" },  { 0x0406, 0x0407, "i" },
    { 0x0408, 0x0408, "j" },  { 0x0410, 0x0410, "a" },  { 0x0412, 0x0412, "b" },
    { 0x0415, 0x0415, "e" },  { 0x041A, 0x041A, "k" },  { 0x041C, 0x041C, "m" },
    { 0x041D, 0x041D, "h" },  { 0x041E, 0x041E, "o" },  { 0x0420, 0x0420, "p" },
    { 0x0421, 0x0421, "c" },  { 0x0422, 0x0422, "t" },  { 0x0423, 0x0423, "y" },
    { 0x0425, 0x0425, "x" },  { 0x042C, 0x042C, "b" },  { 0x0430, 0x0430, "a" },
    { 0x0435, 0x0435, "e" },  { 0x043A, 0x043A, "k" },  { 0x043C, 0x043C, "m" },
    { 0x043D, 0x043D, "h" },  { 0x043E, 0x043E, "o" },  { 0x043F, 0x043F, "n" },
    { 0x0440, 0x0440, "p" },  { 0x0441, 0x0441, "c" },  { 0x0442, 0x0442, "t" },
    { 0x0443, 0x0443, "y" },  { 0x0445, 0x0445, "x" },  { 0x044C, 0x044C, "b" },
    { 0x0450, 0x0451, "e" },  { 0x0455, 0x0455, "s" },  { 0x0456, 0x0457, "i" },
    { 0x0458, 0x0458, "j" },  { 0x04AE, 0x04AF, "y" },  { 0x04BA, 0x04BB, "h" },
    { 0x04C0, 0x04C0, "l" },  { 0x04CF, 0x04CF, "l" },  { 0x0501, 0x0501, "d" },
    { 0x051A, 0x051B, "q" },  { 0x051C, 0x051D, "w" },
    /* Invisibles, espaces, tirets, guillemets, points */
    { 0x061C, 0x061C, "" },   { 0x115F, 0x1160, "" },   { 0x17B4, 0x17B5, "" },
    { 0x180B, 0x180F, "" },   { 0x2000, 0x200A, " " },  { 0x200B, 0x200F, "" },
    { 0x2010, 0x2015, "-" },  { 0x2018, 0x201B, "'" },  { 0x201C, 0x201F, "\"" },
    { 0x2022, 0x2022, " " },  { 0x2024, 0x2024, "." },  { 0x2026, 0x2026, "..." },
    { 0x2028, 0x202E, "" },   { 0x202F, 0x202F, " " },  { 0x205F, 0x205F, " " },
    { 0x2060, 0x2064, "" },   { 0x2066, 0x206F, "" },   { 0x2212, 0x2212, "-" },
    { 0x3000, 0x3000, " " },  { 0x3002, 0x3002, "." },  { 0x3164, 0x3164, "" },
    { 0xFE00, 0xFE0F, "" },   { 0xFE63, 0xFE63, "-" },  { 0xFEFF, 0xFEFF, "" },
    { 0xFF61, 0xFF61, "." },  { 0xFFA0, 0xFFA0, "" },   { 0x1BCA0, 0x1BCA3, "" },
    { 0xE0000, 0xE0FFF, "" },
};

/* Repli d'un point de code de la table, NULL s'il n'y est pas. */
static const char *repli_table(uint32_t c)
{
    size_t bas = 0, haut = sizeof REPLIS / sizeof REPLIS[0];
    while (bas < haut) {
        size_t m = bas + (haut - bas) / 2;
        if (c < REPLIS[m].debut)
            haut = m;
        else if (c > REPLIS[m].fin)
            bas = m + 1;
        else
            return REPLIS[m].repli;
    }
    return NULL;
}

/* Ajoute à out la forme repliée du point c : pleine chasse et lettres ou chiffres mathématiques
 * ramenés à l'ASCII, ASCII en minuscules, puis table REPLIS ; tout autre point est gardé tel quel. */
static void ajouter_replie(Chaine *out, uint32_t c)
{
    if (c >= 0xFF01 && c <= 0xFF5E) {
        c -= 0xFEE0;
    } else if (c >= 0x1D400 && c <= 0x1D6A3) {
        uint32_t r = (c - 0x1D400) % 52;
        c = 'a' + (r < 26 ? r : r - 26);
    } else if (c >= 0x1D7CE && c <= 0x1D7FF) {
        c = '0' + (c - 0x1D7CE) % 10;
    }
    if (c < 0x80) {
        chaine_ajouter_octet(out, (unsigned char)minuscule((char)c));
        return;
    }
    const char *r = repli_table(c);
    if (r != NULL) {
        chaine_ajouter_texte(out, r);
        return;
    }
    char o[4];
    int k = utf8_encoder(c, o);
    chaine_ajouter(out, o, (size_t)k);
}

/* Sosies ASCII, sur place : 0→o, 1 et i→l, 5→s, puis rn→m, vv→w, cl→d. */
static void replier_ascii(Chaine *c)
{
    if (c->taille == 0)
        return;
    char *s = c->donnees;
    size_t j = 0;
    for (size_t i = 0; i < c->taille; i++) {
        char x = s[i];
        if (x == '0')
            x = 'o';
        else if (x == '1' || x == 'i')
            x = 'l';
        else if (x == '5')
            x = 's';
        if (j > 0) {
            char p = s[j - 1];
            char fusion = (p == 'r' && x == 'n') ? 'm'
                        : (p == 'v' && x == 'v') ? 'w'
                        : (p == 'c' && x == 'l') ? 'd' : '\0';
            if (fusion != '\0') {
                s[j - 1] = fusion;
                continue;
            }
        }
        s[j++] = x;
    }
    c->taille = j;
    s[j] = '\0';
}

/* Squelette du domaine src[0..n), ajouté à out : points de code décodés et repliés, puis sosies
 * ASCII. Deux domaines qui se ressemblent à l'œil ont le même squelette. SM_OK ou SM_ERR_MEMOIRE. */
static int squelette_domaine(const char *src, size_t n, Chaine *out)
{
    if (n == 0)
        return SM_OK;
    if (n > SIZE_MAX / sizeof(uint32_t))
        return SM_ERR_MEMOIRE;
    uint32_t *cp = malloc(n * sizeof *cp);
    if (cp == NULL)
        return SM_ERR_MEMOIRE;
    size_t nb = decoder_domaine(src, n, cp);
    for (size_t i = 0; i < nb; i++)
        ajouter_replie(out, cp[i]);
    free(cp);
    if (out->echec)
        return SM_ERR_MEMOIRE;
    replier_ascii(out);
    return SM_OK;
}

/* ======================================================================================
 * Domaines sosies
 * ====================================================================================== */

/* Marque trop courte (moins de 4 caractères) : seule l'égalité des squelettes compte. Moins de 5 :
 * pas de recherche de la marque dans le domaine. 6 et plus : distance 2 permise, sinon 1. */
#define MARQUE_MIN_APPROCHE  4
#define MARQUE_MIN_INCLUSION 5
#define MARQUE_DISTANCE_2    6

/* Début des k derniers labels (k ≥ 1) de s[0..lg), s lui-même s'il en a moins. */
static const char *derniers_labels(const char *s, size_t lg, size_t k)
{
    size_t i = lg;
    while (i > 0) {
        if (s[i - 1] == '.' && --k == 0)
            break;
        i--;
    }
    return s + i;
}

static size_t compter_labels(const char *s)
{
    size_t k = 1;
    for (; *s != '\0'; s++)
        k += *s == '.';
    return k;
}

/* Ajoute à out s[0..lg) sans points, tirets ni soulignés. */
static void ajouter_sans_separateurs(Chaine *out, const char *s, size_t lg)
{
    for (size_t i = 0; i < lg; i++)
        if (s[i] != '.' && s[i] != '-' && s[i] != '_')
            chaine_ajouter_octet(out, (unsigned char)s[i]);
}

/* a et b (chaînes de longueurs la et lb) sont-ils à une distance de 1 à seuil ? */
static int proches(const char *a, size_t la, const char *b, size_t lb, size_t seuil)
{
    size_t ecart = la > lb ? la - lb : lb - la;
    if (ecart > seuil || la > LEVENSHTEIN_MAX || lb > LEVENSHTEIN_MAX)
        return 0;
    size_t d = levenshtein(a, b);
    return d >= 1 && d <= seuil;
}

/*
 * Le squelette d (longueur ld ; d_sep : sans séparateurs) imite-t-il le squelette t (longueur lt ;
 * marque : t sans son dernier label ni séparateurs) ?
 *   - même squelette que t, pour le domaine entier ou pour ses derniers labels (sous-domaine d'un
 *     homographe : etud.supc0m.tn) ;
 *   - distance de Levenshtein de 1 à 2 (1 pour une marque courte), entier ou derniers labels ;
 *   - marque contenue dans le domaine, séparateurs retirés (supcom-tn.com, supcom.tn.evil.com).
 */
static int imite_squelette(const char *d, size_t ld, const char *d_sep, const char *t, size_t lt,
                           const char *marque, size_t lm)
{
    const char *suffixe = derniers_labels(d, ld, compter_labels(t));
    size_t ls = ld - (size_t)(suffixe - d);
    if ((ld == lt && memcmp(d, t, lt) == 0) || (ls == lt && memcmp(suffixe, t, lt) == 0))
        return 1;
    if (lm < MARQUE_MIN_APPROCHE)
        return 0;
    size_t seuil = lm >= MARQUE_DISTANCE_2 ? 2 : 1;
    if (proches(d, ld, t, lt, seuil) || proches(suffixe, ls, t, lt, seuil))
        return 1;
    return lm >= MARQUE_MIN_INCLUSION && strstr(d_sep, marque) != NULL;
}

int expediteur_domaine_sosie(const char *domaine, const ConfigExpediteur *c, size_t *imite)
{
    ConfigExpediteur defaut;
    if (c == NULL) {
        expediteur_config_defaut(&defaut);
        c = &defaut;
    }
    size_t n;
    const char *d = rogner_domaine(domaine, &n);
    if (n == 0 || d[0] == '[' || nb_domaines(c) == 0 || expediteur_domaine_confiance(domaine, c))
        return 0;   /* rien, littéral [adresse IP], aucune liste, ou domaine de confiance */

    Chaine sd, sd_sep, st, marque;
    chaine_init(&sd);
    chaine_init(&sd_sep);
    chaine_init(&st);
    chaine_init(&marque);
    int res = squelette_domaine(d, n, &sd) == SM_OK ? 0 : -1;
    if (res == 0) {
        ajouter_sans_separateurs(&sd_sep, sd.donnees, sd.taille);
        if (sd_sep.echec)
            res = -1;
    }
    for (size_t i = 0; res == 0 && sd.taille > 0 && i < nb_domaines(c); i++) {
        size_t nt;
        const char *t = rogner_domaine(c->domaines_confiance[i], &nt);
        if (nt == 0 || nt > DOMAINE_MAX)
            continue;
        chaine_vider(&st);
        chaine_vider(&marque);
        if (squelette_domaine(t, nt, &st) != SM_OK) {
            res = -1;
            break;
        }
        const char *tld = derniers_labels(st.donnees, st.taille, 1);
        size_t lg_marque = tld > st.donnees ? (size_t)(tld - st.donnees) - 1 : st.taille;
        ajouter_sans_separateurs(&marque, st.donnees, lg_marque);
        if (marque.echec) {
            res = -1;
            break;
        }
        if (st.taille > 0 && imite_squelette(sd.donnees, sd.taille, sd_sep.donnees, st.donnees,
                                             st.taille, marque.donnees, marque.taille)) {
            res = 1;
            if (imite != NULL)
                *imite = i;
        }
    }
    chaine_liberer(&sd);
    chaine_liberer(&sd_sep);
    chaine_liberer(&st);
    chaine_liberer(&marque);
    return res;
}

/* ======================================================================================
 * Noms protégés
 * ====================================================================================== */

#define NOM_MOTS_MAX 128   /* mots d'un nom examinés : les suivants ne comptent pas */
#define NOM_MIN      3     /* nom protégé plus court (lettres collées) : jamais cherché */

/* Mots repliés d'un nom, collés bout à bout dans texte : le mot k occupe
 * texte[debut[k] .. debut[k] + lg[k]), et texte entier est la concaténation des mots. */
typedef struct {
    Chaine texte;
    size_t debut[NOM_MOTS_MAX];
    size_t lg[NOM_MOTS_MAX];
    size_t nb;
} Mots;

/* Octet d'un mot : lettre ou chiffre ASCII (déjà en minuscules), ou octet d'un caractère non ASCII
 * sans repli (arabe…). */
static int octet_de_mot(unsigned char o)
{
    return (o >= 'a' && o <= 'z') || (o >= '0' && o <= '9') || o >= 0x80;
}

/* Découpe le nom (UTF-8) en mots repliés comme les domaines : casse, accents, sosies et caractères
 * invisibles n'y comptent plus, et tout caractère ASCII qui n'est ni lettre ni chiffre sépare deux
 * mots. Au plus NOM_MOTS_MAX mots. SM_OK ou SM_ERR_MEMOIRE (rien à libérer). */
static int mots_construire(const char *nom, Mots *m)
{
    chaine_init(&m->texte);
    m->nb = 0;
    const unsigned char *s = (const unsigned char *)nom;
    size_t n = strlen(nom), i = 0;
    while (i < n) {
        size_t lg;
        ajouter_replie(&m->texte, lire_point(s + i, n - i, &lg));
        i += lg;
    }
    if (m->texte.echec) {
        chaine_liberer(&m->texte);
        return SM_ERR_MEMOIRE;
    }
    replier_ascii(&m->texte);

    /* Les mots sont recollés sur place, sans leurs séparateurs. */
    char *t = m->texte.donnees;
    size_t j = 0;
    int dans_mot = 0;
    for (size_t k = 0; k < m->texte.taille; k++) {
        unsigned char o = (unsigned char)t[k];
        if (!octet_de_mot(o)) {
            dans_mot = 0;
            continue;
        }
        if (!dans_mot) {
            if (m->nb == NOM_MOTS_MAX)
                break;
            m->debut[m->nb] = j;
            m->lg[m->nb] = 0;
            m->nb++;
            dans_mot = 1;
        }
        t[j++] = (char)o;
        m->lg[m->nb - 1]++;
    }
    m->texte.taille = j;
    if (m->texte.capacite > 0)
        t[j] = '\0';
    return SM_OK;
}

/* Le nom d contient-il le nom protégé p ? Oui si des mots consécutifs de d, collés, donnent les mots
 * de p collés (« SUPCOM », « Sup Com », « Mohamed Benali »), ou si chaque mot de p est un mot de d,
 * dans n'importe quel ordre (« BEN ALI, Mohamed »). */
static int mots_contiennent(const Mots *d, const Mots *p)
{
    size_t total = p->texte.taille;
    if (p->nb == 0 || total < NOM_MIN)
        return 0;
    const char *td = d->texte.donnees, *tp = p->texte.donnees;
    for (size_t s = 0; s < d->nb; s++) {
        size_t pos = 0;
        for (size_t j = s; j < d->nb && pos < total; j++) {
            if (d->lg[j] > total - pos || memcmp(td + d->debut[j], tp + pos, d->lg[j]) != 0)
                break;
            pos += d->lg[j];
        }
        if (pos == total)
            return 1;
    }
    if (p->nb < 2)
        return 0;
    for (size_t k = 0; k < p->nb; k++) {
        int trouve = 0;
        for (size_t j = 0; j < d->nb && !trouve; j++)
            trouve = d->lg[j] == p->lg[k]
                  && memcmp(td + d->debut[j], tp + p->debut[k], p->lg[k]) == 0;
        if (!trouve)
            return 0;
    }
    return 1;
}

int expediteur_nom_protege(const char *nom, const ConfigExpediteur *c)
{
    ConfigExpediteur defaut;
    if (c == NULL) {
        expediteur_config_defaut(&defaut);
        c = &defaut;
    }
    if (nom == NULL || c->noms_proteges == NULL)
        return 0;
    Mots d, p;
    if (mots_construire(nom, &d) != SM_OK)
        return -1;
    int res = 0;
    for (size_t i = 0; res == 0 && d.nb > 0 && i < c->nb_noms; i++) {
        if (c->noms_proteges[i] == NULL)
            continue;
        if (mots_construire(c->noms_proteges[i], &p) != SM_OK) {
            res = -1;
            break;
        }
        res = mots_contiennent(&d, &p);
        chaine_liberer(&p.texte);
    }
    chaine_liberer(&d.texte);
    return res;
}

/* ---- Adresse dans le nom affiché ---- */

#define NOM_ARROBASES_MAX 8   /* adresses du nom affiché examinées */

/* Arobase en s (ASCII, pleine chasse U+FF20 ou petite U+FE6B) : sa longueur en octets, 0 sinon.
 * Les octets sont lus un à un : jamais au-delà du NUL final. */
static size_t arobase(const char *s)
{
    const unsigned char *o = (const unsigned char *)s;
    if (o[0] == '@')
        return 1;
    if (o[0] == 0xEF && ((o[1] == 0xBC && o[2] == 0xA0) || (o[1] == 0xB9 && o[2] == 0xAB)))
        return 3;
    return 0;
}

/* Le nom affiché contient-il une adresse d'un domaine de confiance ou sosie, autre que le domaine
 * réel ? 1, 0, ou -1 si la mémoire manque. */
static int adresse_dans_nom(const char *nom, const char *domaine_reel, const ConfigExpediteur *c)
{
    char reel[CANON_MAX], autre[CANON_MAX];
    int reel_valide = forme_canonique(domaine_reel, reel);
    size_t vues = 0;
    for (const char *p = nom; *p != '\0' && vues < NOM_ARROBASES_MAX; p++) {
        size_t lg = arobase(p);
        if (lg == 0)
            continue;
        vues++;
        const char *debut = p + lg;
        size_t n = strcspn(debut, " \t<>()\"',;:[]@");
        if (n == 0)
            continue;
        Chaine dom;
        chaine_init(&dom);
        if (chaine_ajouter(&dom, debut, n) != SM_OK)
            return -1;
        int res = 0;
        if (!(reel_valide && forme_canonique(dom.donnees, autre) && strcmp(autre, reel) == 0)) {
            res = expediteur_domaine_confiance(dom.donnees, c);
            if (res == 0)
                res = expediteur_domaine_sosie(dom.donnees, c, NULL);
        }
        chaine_liberer(&dom);
        if (res != 0)
            return res;
    }
    return 0;
}

/* Le nom affiché imite-t-il un expéditeur de confiance (le domaine réel n'en est pas un) ? */
static int nom_trompeur(const char *nom, const char *domaine_reel, const ConfigExpediteur *c)
{
    if (nom == NULL || *nom == '\0')
        return 0;
    int res = expediteur_nom_protege(nom, c);
    return res != 0 ? res : adresse_dans_nom(nom, domaine_reel, c);
}

/* ======================================================================================
 * Vérification d'un e-mail
 * ====================================================================================== */

#define MORCEAUX_MAX 100   /* morceaux de champs From examinés par e-mail */
#define ADRESSES_MAX 50    /* adresses vérifiées en détail par e-mail */

/* Domaine dans un détail d'alerte : au plus DETAIL_DOMAINE_MAX caractères (puis « ... »). */
#define DETAIL_DOMAINE_MAX 100

typedef struct {
    const ConfigExpediteur *c;
    ResultatExpediteur     *r;
    ListeAlertes           *alertes;          /* NULL : résultat seul */
    size_t                  premiere_alerte;  /* rang de la première alerte posée par cet appel */
    size_t                  nb_adresses;
} Verification;

static int alerter(ListeAlertes *l, const char *regle, Gravite g, const char *detail)
{
    if (l == NULL)
        return SM_OK;
    return alertes_ajouter(l, COUCHE, regle, g, "%s", detail);
}

/* Domaine pour un détail d'alerte : ASCII imprimable gardé, tout autre caractère remplacé par « ? »,
 * coupé à DETAIL_DOMAINE_MAX caractères. */
static void domaine_pour_detail(const char *s, char dst[DETAIL_DOMAINE_MAX + 4])
{
    size_t n = strlen(s), i = 0, j = 0;
    while (i < n && j < DETAIL_DOMAINE_MAX) {
        unsigned char o = (unsigned char)s[i];
        size_t lg = 1;
        if (o >= 0x20 && o < 0x7F) {
            dst[j++] = (char)o;
        } else {
            lire_point((const unsigned char *)s + i, n - i, &lg);
            dst[j++] = '?';
        }
        i += lg;
    }
    if (i < n) {
        memcpy(dst + j, "...", 3);
        j += 3;
    }
    dst[j] = '\0';
}

/* Une alerte de cette règle et de ce détail a-t-elle déjà été posée par cet appel ? */
static int deja_signale(const Verification *v, const char *regle, const char *detail)
{
    for (size_t i = v->premiere_alerte; i < v->alertes->nb; i++)
        if (strcmp(v->alertes->liste[i].regle, regle) == 0
            && strcmp(v->alertes->liste[i].detail, detail) == 0)
            return 1;
    return 0;
}

static int examiner_adresse(Verification *v, const Adresse *adr)
{
    if (expediteur_domaine_confiance(adr->domaine, v->c))
        return SM_OK;
    int s = expediteur_domaine_sosie(adr->domaine, v->c, NULL);
    if (s < 0)
        return SM_ERR_MEMOIRE;
    if (s > 0) {
        v->r->sosie = 1;
        char dom[DETAIL_DOMAINE_MAX + 4], detail[sizeof dom + 16];
        domaine_pour_detail(adr->domaine, dom);
        snprintf(detail, sizeof detail, "domaine sosie %s", dom);
        if (v->alertes != NULL && !deja_signale(v, "domaine_sosie", detail)) {
            int code = alerter(v->alertes, "domaine_sosie", GRAV_HAUTE, detail);
            if (code != SM_OK)
                return code;
        }
    }
    int f = nom_trompeur(adr->nom, adr->domaine, v->c);
    if (f < 0)
        return SM_ERR_MEMOIRE;
    if (f > 0 && !v->r->faux_nom) {
        v->r->faux_nom = 1;
        return alerter(v->alertes, "faux_nom", GRAV_HAUTE,
                       "nom affich\xC3\xA9 d'un exp\xC3\xA9" "diteur de confiance, adresse ext\xC3\xA9rieure");
    }
    return SM_OK;
}

/* Fin du morceau de champ From qui commence en p : première virgule, point-virgule ou deux-points
 * hors guillemets, commentaires, chevrons et crochets (« : » et « ; » encadrent les groupes de la
 * RFC 6854), sinon la fin de la chaîne. Sans récursion : les commentaires imbriqués sont comptés. */
static const char *fin_morceau(const char *p)
{
    int guillemets = 0, chevrons = 0, crochets = 0;
    size_t parentheses = 0;
    for (; *p != '\0'; p++) {
        char c = *p;
        if (guillemets || parentheses > 0) {
            if (c == '\\' && p[1] != '\0')
                p++;
            else if (guillemets)
                guillemets = c != '"';
            else if (c == '(')
                parentheses++;
            else if (c == ')')
                parentheses--;
            continue;
        }
        if (c == '"')
            guillemets = 1;
        else if (c == '(')
            parentheses = 1;
        else if (c == '<')
            chevrons = 1;
        else if (c == '>')
            chevrons = 0;
        else if (c == '[')
            crochets = 1;
        else if (c == ']')
            crochets = 0;
        else if (!chevrons && !crochets && (c == ',' || c == ';' || c == ':'))
            return p;
    }
    return p;
}

static int que_des_blancs(const char *debut, const char *fin)
{
    for (; debut < fin; debut++)
        if (!est_blanc(*debut))
            return 0;
    return 1;
}

/* Lit l'adresse du morceau [debut, fin) et la vérifie ; un morceau qui n'est pas une adresse est
 * ignoré. Chaque morceau a sa petite arène : la mémoire reste bornée par le plus gros morceau. */
static int examiner_morceau(Verification *v, const char *debut, const char *fin)
{
    Arene *a = arene_creer(4096);
    if (a == NULL)
        return SM_ERR_MEMOIRE;
    int code = SM_ERR_MEMOIRE;
    char *texte = arene_strndup(a, debut, (size_t)(fin - debut));
    if (texte != NULL) {
        Adresse adr;
        unsigned avert = 0;
        code = adresse_analyser_from(a, texte, &adr, &avert);
        if (code == SM_OK) {
            v->nb_adresses++;
            code = examiner_adresse(v, &adr);
        } else if (code != SM_ERR_MEMOIRE) {
            code = SM_OK;
        }
    }
    arene_liberer(a);
    return code;
}

/* Vérifie chaque adresse de chaque champ From (au plus ADRESSES_MAX, dans MORCEAUX_MAX morceaux),
 * puis signale plusieurs champs ou plusieurs adresses. */
static int verifier_from(const Email *e, Verification *v)
{
    size_t nb_champs = entetes_compter(&e->entetes, "From");
    size_t nb_morceaux = 0;
    int code = SM_OK, fini = 0;
    for (size_t i = 0; i < nb_champs && code == SM_OK && !fini; i++) {
        const char *p = entetes_trouver_ieme(&e->entetes, "From", i);
        while (p != NULL && code == SM_OK && !fini) {
            const char *fin = fin_morceau(p);
            if (!que_des_blancs(p, fin)) {
                nb_morceaux++;
                if (nb_morceaux <= MORCEAUX_MAX && v->nb_adresses < ADRESSES_MAX)
                    code = examiner_morceau(v, p, fin);
                else
                    fini = nb_morceaux > 1;   /* plus rien à vérifier, from_multiple acquis */
            }
            p = *fin != '\0' ? fin + 1 : NULL;
        }
    }
    if (code == SM_OK && (nb_champs > 1 || nb_morceaux > 1))
        code = alerter(v->alertes, "from_multiple", GRAV_MOYENNE,
                       "plusieurs exp\xC3\xA9" "diteurs (From)");
    return code;
}

int expediteur_verifier(const Email *e, const ConfigExpediteur *c, ResultatExpediteur *r,
                        ListeAlertes *alertes)
{
    if (r == NULL)
        return SM_ERR_ARGUMENT;
    memset(r, 0, sizeof *r);
    if (e == NULL)
        return SM_ERR_ARGUMENT;
    ConfigExpediteur defaut;
    if (c == NULL) {
        expediteur_config_defaut(&defaut);
        c = &defaut;
    }

    /* Le champ le plus haut est celui du dernier serveur de réception. */
    expediteur_lire_authentification(entetes_trouver(&e->entetes, "Authentication-Results"), r);

    int code = SM_OK;
    int dmarc_passe = strcmp(r->dmarc, "pass") == 0;
    if (est_echec(r->dmarc)) {
        if (expediteur_domaine_confiance(e->domaine, c))
            code = alerter(alertes, "dmarc_echec", GRAV_HAUTE,
                           "DMARC en \xC3\xA9" "chec pour un domaine de confiance");
        else
            code = alerter(alertes, "dmarc_echec", GRAV_MOYENNE, "DMARC en \xC3\xA9" "chec");
    }
    if (code == SM_OK && est_echec(r->spf) && !dmarc_passe)
        code = alerter(alertes, "spf_echec", GRAV_MOYENNE, "SPF en \xC3\xA9" "chec");
    if (code == SM_OK && est_echec(r->dkim) && !dmarc_passe)
        code = alerter(alertes, "dkim_echec", GRAV_MOYENNE, "DKIM en \xC3\xA9" "chec");
    if (code != SM_OK)
        return code;

    Verification v = { c, r, alertes, alertes != NULL ? alertes->nb : 0, 0 };
    return verifier_from(e, &v);
}
