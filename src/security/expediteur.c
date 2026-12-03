/* expediteur.c — vérification de l'expéditeur, cahier des charges §7.4 (voir expediteur.h). */
#include "security/expediteur.h"
#include "mime/adresses.h"
#include "mime/entetes.h"
#include "mime/mots_encodes.h"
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
/* R4 : « Direction » et « Administration » seuls ne sont pas protégés (trop de faux positifs :
 * opérateurs, autres établissements), seulement accolés à SUP'COM. */
static const char *const NOMS_DEFAUT[] = {
    "SUP'COM", "Scolarit\xC3\xA9", "Scolarit\xC3\xA9 SUP'COM", "Direction SUP'COM",
    "Administration SUP'COM"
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

/* Lit le résultat du mot courant dans res : mot-clé en minuscules (lettres, chiffres, tiret ;
 * 15 caractères au plus), "" sinon. */
static void lire_resultat(const Lexeur *lx, char res[16])
{
    res[0] = '\0';
    if (lx->type != J_MOT || lx->lg == 0 || lx->lg > 15)
        return;
    for (size_t i = 0; i < lx->lg; i++) {
        char c = minuscule(lx->debut[i]);
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) {
            res[0] = '\0';
            return;
        }
        res[i] = c;
    }
    res[lx->lg] = '\0';
}

/* Note res dans champ, selon la règle de expediteur_lire_authentification. */
static void noter_resultat(const char res[16], char champ[16], int pass_l_emporte)
{
    if (res[0] == '\0')
        return;
    int remplacer = champ[0] == '\0'
                 || (pass_l_emporte && strcmp(res, "pass") == 0)
                 || (!pass_l_emporte && est_echec(res));
    if (remplacer)
        memcpy(champ, res, strlen(res) + 1);
}

/* Alignement sur les domaines de confiance, calculé pendant la lecture du champ. */
typedef struct {
    const ConfigExpediteur *c;
    int spf_aligne;    /* spf=pass avec smtp.mailfrom sous un domaine de confiance */
    int dkim_aligne;   /* dkim=pass avec header.d (ou header.i) sous un domaine de confiance */
} Alignement;

/* Valeur de propriété la plus longue examinée : partie locale (64) + « @ » + domaine (253). */
#define PROPRIETE_MAX 320

/* La valeur de propriété courante (mot ou chaîne entre guillemets) désigne-t-elle un domaine de
 * confiance ? Le domaine est ce qui suit le dernier « @ » (smtp.mailfrom=x@d, header.i=@d), ou la
 * valeur entière (header.d=d). Une valeur trop longue ne compte pas. */
static int propriete_de_confiance(const Lexeur *lx, const ConfigExpediteur *c)
{
    char v[PROPRIETE_MAX + 1];
    size_t n = 0;
    if (lx->type == J_MOT) {
        if (lx->lg > PROPRIETE_MAX)
            return 0;
        memcpy(v, lx->debut, lx->lg);
        n = lx->lg;
    } else if (lx->type == J_CHAINE) {
        /* Entre le guillemet ouvrant et lx->p (après le fermant, s'il y en a un). */
        const char *q = lx->debut + 1, *fin = lx->p;
        if (fin > q && fin[-1] == '"')
            fin--;
        while (q < fin) {
            if (*q == '\\' && q + 1 < fin)
                q++;
            if (n == PROPRIETE_MAX)
                return 0;
            v[n++] = *q++;
        }
    } else {
        return 0;
    }
    v[n] = '\0';
    const char *dom = strrchr(v, '@');
    return expediteur_domaine_confiance(dom != NULL ? dom + 1 : v, c);
}

/* Lecture du champ ; al (peut être NULL) reçoit l'alignement. */
static void lire_authentification(const char *valeur, ResultatExpediteur *r, Alignement *al)
{
    r->spf[0] = r->dkim[0] = r->dmarc[0] = r->compauth[0] = '\0';
    if (valeur == NULL)
        return;

    /* La valeur est une suite de segments séparés par « ; ». Le premier est l'authserv-id (avec
     * sa version éventuelle), sauf s'il commence par « méthode = » (forme d'Exchange Online).
     * Chaque segment suivant commence par « méthode [/ version] = résultat », puis viennent la
     * raison et les propriétés « type.propriété = valeur » ; seules smtp.mailfrom (SPF) et
     * header.d, header.i (DKIM) d'un résultat « pass » sont lues, pour l'alignement. */
    enum { M_AUTRE, M_SPF, M_DKIM } methode;
    Lexeur lx = { valeur, J_FIN, valeur, 0 };
    jeton_suivant(&lx);
    while (lx.type != J_FIN) {
        char res[16] = "";
        methode = M_AUTRE;
        if (lx.type == J_MOT) {
            char *champ = NULL;
            int pass_l_emporte = 0;
            if (mot_egal(&lx, "spf"))
                champ = r->spf, methode = M_SPF;
            else if (mot_egal(&lx, "dkim"))
                champ = r->dkim, pass_l_emporte = 1, methode = M_DKIM;
            else if (mot_egal(&lx, "dmarc"))
                champ = r->dmarc;
            else if (mot_egal(&lx, "compauth"))
                champ = r->compauth;
            jeton_suivant(&lx);
            if (lx.type == J_BARRE) {          /* version de la méthode */
                jeton_suivant(&lx);
                if (lx.type == J_MOT)
                    jeton_suivant(&lx);
            }
            if (lx.type == J_EGAL) {
                jeton_suivant(&lx);
                if (champ != NULL) {
                    lire_resultat(&lx, res);
                    noter_resultat(res, champ, pass_l_emporte);
                }
            }
        }
        /* Reste du segment : raison et propriétés. */
        int passe = strcmp(res, "pass") == 0;
        while (lx.type != J_FIN && lx.type != J_POINT_VIRGULE) {
            int propriete = al != NULL && passe && lx.type == J_MOT
                && ((methode == M_SPF && mot_egal(&lx, "smtp.mailfrom"))
                    || (methode == M_DKIM && (mot_egal(&lx, "header.d") || mot_egal(&lx, "header.i"))));
            jeton_suivant(&lx);
            if (propriete && lx.type == J_EGAL) {
                jeton_suivant(&lx);
                if (propriete_de_confiance(&lx, al->c)) {
                    if (methode == M_SPF)
                        al->spf_aligne = 1;
                    else
                        al->dkim_aligne = 1;
                }
            }
        }
        if (lx.type == J_POINT_VIRGULE)
            jeton_suivant(&lx);
    }
}

void expediteur_lire_authentification(const char *valeur, ResultatExpediteur *r)
{
    lire_authentification(valeur, r, NULL);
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
 * octet) : UTF-8 décodé, points de séparation changés en '.' (seul le point ASCII sépare les labels
 * si points_idna vaut 0), labels « xn-- » d'au plus LABEL_MAX octets décodés (un label invalide
 * reste tel quel). Renvoie le nombre de points. */
static size_t decoder_domaine(const char *src, size_t n, uint32_t *cp, int points_idna)
{
    const unsigned char *s = (const unsigned char *)src;
    size_t nb = 0, i = 0;
    for (;;) {
        size_t debut = i, nb_debut = nb, lg = 0;
        int ascii = 1;
        while (i < n) {
            uint32_t c = lire_point(s + i, n - i, &lg);
            if (c == '.' || (points_idna && est_point(c)))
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
 * Seul le point ASCII sépare les labels : « supcom．tn » (point pleine chasse) n'est pas
 * « supcom.tn », et finit chez les sosies. 0 si le domaine est vide ou fait plus de DOMAINE_MAX
 * octets. */
static int forme_canonique(const char *domaine, char dst[CANON_MAX])
{
    size_t n;
    const char *d = rogner_domaine(domaine, &n);
    if (n == 0 || n > DOMAINE_MAX)
        return 0;
    uint32_t cp[DOMAINE_MAX];
    size_t nb = decoder_domaine(d, n, cp, 0);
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

/* Points de code non ASCII qui imitent un texte ASCII (accents retirés, lettres de compatibilité,
 * petites capitales, lettres grecques, cyrilliques, arméniennes et coptes à l'apparence latine,
 * espaces, tirets, guillemets) ou qui ne se voient pas (tous les Default_Ignorable_Code_Point).
 * Triés, sans chevauchement. Un caractère absent de la table n'échappe pas pour autant aux
 * contrôles : la distance se compte en caractères, et les domaines sont aussi comparés sans eux. */
static const Repli REPLIS[] = {
    { 0x00A0, 0x00A0, " " },  { 0x00AA, 0x00AA, "a" },  { 0x00AB, 0x00AB, "\"" },
    { 0x00AD, 0x00AD, "" },   { 0x00B4, 0x00B4, "'" },  { 0x00B7, 0x00B7, " " },
    { 0x00BA, 0x00BA, "o" },  { 0x00BB, 0x00BB, "\"" },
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
    { 0x017F, 0x017F, "s" },  { 0x0180, 0x0183, "b" },  { 0x0187, 0x0188, "c" },
    { 0x0189, 0x018C, "d" },  { 0x0191, 0x0192, "f" },  { 0x0193, 0x0193, "g" },
    { 0x0197, 0x0197, "i" },  { 0x0198, 0x0199, "k" },  { 0x019A, 0x019A, "l" },
    { 0x019D, 0x019E, "n" },  { 0x019F, 0x01A1, "o" },  { 0x01A4, 0x01A5, "p" },
    { 0x01AB, 0x01AE, "t" },  { 0x01AF, 0x01B0, "u" },  { 0x01B2, 0x01B2, "v" },
    { 0x01B3, 0x01B4, "y" },  { 0x01B5, 0x01B6, "z" },  { 0x01C0, 0x01C0, "l" },
    { 0x01C4, 0x01C6, "dz" }, { 0x01C7, 0x01C9, "lj" }, { 0x01CA, 0x01CC, "nj" },
    { 0x01CD, 0x01CE, "a" },  { 0x01CF, 0x01D0, "i" },  { 0x01D1, 0x01D2, "o" },
    { 0x01D3, 0x01DC, "u" },  { 0x01DD, 0x01DD, "e" },  { 0x01DE, 0x01E1, "a" },
    { 0x01E2, 0x01E3, "ae" }, { 0x01E4, 0x01E7, "g" },  { 0x01E8, 0x01E9, "k" },
    { 0x01EA, 0x01ED, "o" },  { 0x01F0, 0x01F0, "j" },  { 0x01F1, 0x01F3, "dz" },
    { 0x01F4, 0x01F5, "g" },  { 0x01F8, 0x01F9, "n" },  { 0x01FA, 0x01FB, "a" },
    { 0x01FC, 0x01FD, "ae" }, { 0x01FE, 0x01FF, "o" },  { 0x0200, 0x0203, "a" },
    { 0x0204, 0x0207, "e" },  { 0x0208, 0x020B, "i" },  { 0x020C, 0x020F, "o" },
    { 0x0210, 0x0213, "r" },  { 0x0214, 0x0217, "u" },  { 0x0218, 0x0219, "s" },
    { 0x021A, 0x021B, "t" },  { 0x021E, 0x021F, "h" },  { 0x0226, 0x0227, "a" },
    { 0x0228, 0x0229, "e" },  { 0x022A, 0x0231, "o" },  { 0x0232, 0x0233, "y" },
    { 0x0237, 0x0237, "j" },
    /* Alphabet phonétique, lettres modificatives */
    { 0x0251, 0x0251, "a" },  { 0x0253, 0x0253, "b" },  { 0x0254, 0x0254, "o" },
    { 0x0256, 0x0257, "d" },  { 0x025B, 0x025B, "e" },  { 0x0260, 0x0262, "g" },
    { 0x0266, 0x0266, "h" },  { 0x0268, 0x026A, "i" },  { 0x026B, 0x026D, "l" },
    { 0x0271, 0x0271, "m" },  { 0x0272, 0x0274, "n" },  { 0x0275, 0x0275, "o" },
    { 0x027C, 0x027E, "r" },  { 0x0280, 0x0280, "r" },  { 0x0282, 0x0282, "s" },
    { 0x0288, 0x0288, "t" },  { 0x0289, 0x0289, "u" },  { 0x028B, 0x028B, "v" },
    { 0x028F, 0x028F, "y" },  { 0x0290, 0x0291, "z" },  { 0x0299, 0x0299, "b" },
    { 0x029C, 0x029C, "h" },  { 0x029D, 0x029D, "j" },  { 0x029F, 0x029F, "l" },
    { 0x02B0, 0x02B0, "h" },  { 0x02B2, 0x02B2, "j" },  { 0x02B3, 0x02B3, "r" },
    { 0x02B7, 0x02B7, "w" },  { 0x02B8, 0x02B8, "y" },  { 0x02B9, 0x02B9, "'" },
    { 0x02BA, 0x02BA, "\"" }, { 0x02BB, 0x02BC, "'" },  { 0x02E1, 0x02E1, "l" },
    { 0x02E2, 0x02E2, "s" },  { 0x02E3, 0x02E3, "x" },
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
    /* Arménien */
    { 0x054D, 0x054D, "u" },  { 0x0555, 0x0555, "o" },  { 0x0561, 0x0561, "w" },
    { 0x0563, 0x0563, "q" },  { 0x0566, 0x0566, "q" },  { 0x0570, 0x0570, "h" },
    { 0x0578, 0x0578, "n" },  { 0x057C, 0x057C, "n" },  { 0x057D, 0x057D, "u" },
    { 0x0581, 0x0581, "g" },  { 0x0585, 0x0585, "o" },
    { 0x061C, 0x061C, "" },   { 0x115F, 0x1160, "" },   { 0x17B4, 0x17B5, "" },
    { 0x180B, 0x180F, "" },
    /* Petites capitales, lettres modificatives et barrées (extensions phonétiques) */
    { 0x1D00, 0x1D00, "a" },  { 0x1D01, 0x1D02, "ae" }, { 0x1D03, 0x1D03, "b" },
    { 0x1D04, 0x1D04, "c" },  { 0x1D05, 0x1D06, "d" },  { 0x1D07, 0x1D07, "e" },
    { 0x1D09, 0x1D09, "i" },  { 0x1D0A, 0x1D0A, "j" },  { 0x1D0B, 0x1D0B, "k" },
    { 0x1D0C, 0x1D0C, "l" },  { 0x1D0D, 0x1D0D, "m" },  { 0x1D0E, 0x1D0E, "n" },
    { 0x1D0F, 0x1D13, "o" },  { 0x1D14, 0x1D14, "oe" }, { 0x1D15, 0x1D15, "ou" },
    { 0x1D16, 0x1D17, "o" },  { 0x1D18, 0x1D18, "p" },  { 0x1D19, 0x1D1A, "r" },
    { 0x1D1B, 0x1D1B, "t" },  { 0x1D1C, 0x1D1E, "u" },  { 0x1D1F, 0x1D1F, "m" },
    { 0x1D20, 0x1D20, "v" },  { 0x1D21, 0x1D21, "w" },  { 0x1D22, 0x1D22, "z" },
    { 0x1D26, 0x1D26, "r" },  { 0x1D28, 0x1D28, "n" },  { 0x1D29, 0x1D29, "p" },
    { 0x1D2C, 0x1D2C, "a" },  { 0x1D2D, 0x1D2D, "ae" }, { 0x1D2E, 0x1D2E, "b" },
    { 0x1D30, 0x1D30, "d" },  { 0x1D31, 0x1D31, "e" },  { 0x1D33, 0x1D33, "g" },
    { 0x1D34, 0x1D34, "h" },  { 0x1D35, 0x1D35, "i" },  { 0x1D36, 0x1D36, "j" },
    { 0x1D37, 0x1D37, "k" },  { 0x1D38, 0x1D38, "l" },  { 0x1D39, 0x1D39, "m" },
    { 0x1D3A, 0x1D3A, "n" },  { 0x1D3C, 0x1D3C, "o" },  { 0x1D3E, 0x1D3E, "p" },
    { 0x1D3F, 0x1D3F, "r" },  { 0x1D40, 0x1D40, "t" },  { 0x1D41, 0x1D41, "u" },
    { 0x1D42, 0x1D42, "w" },  { 0x1D43, 0x1D43, "a" },  { 0x1D47, 0x1D47, "b" },
    { 0x1D48, 0x1D48, "d" },  { 0x1D49, 0x1D49, "e" },  { 0x1D4D, 0x1D4D, "g" },
    { 0x1D4F, 0x1D4F, "k" },  { 0x1D50, 0x1D50, "m" },  { 0x1D52, 0x1D52, "o" },
    { 0x1D56, 0x1D56, "p" },  { 0x1D57, 0x1D57, "t" },  { 0x1D58, 0x1D58, "u" },
    { 0x1D5B, 0x1D5B, "v" },  { 0x1D62, 0x1D62, "i" },  { 0x1D63, 0x1D63, "r" },
    { 0x1D64, 0x1D64, "u" },  { 0x1D65, 0x1D65, "v" },  { 0x1D6C, 0x1D6C, "b" },
    { 0x1D6D, 0x1D6D, "d" },  { 0x1D6E, 0x1D6E, "f" },  { 0x1D6F, 0x1D6F, "m" },
    { 0x1D70, 0x1D70, "n" },  { 0x1D71, 0x1D71, "p" },  { 0x1D72, 0x1D73, "r" },
    { 0x1D74, 0x1D74, "s" },  { 0x1D75, 0x1D75, "t" },  { 0x1D76, 0x1D76, "z" },
    { 0x1D7B, 0x1D7B, "i" },  { 0x1D7D, 0x1D7D, "p" },  { 0x1D7E, 0x1D7E, "u" },
    { 0x1D80, 0x1D80, "b" },  { 0x1D81, 0x1D81, "d" },  { 0x1D82, 0x1D82, "f" },
    { 0x1D83, 0x1D83, "g" },  { 0x1D84, 0x1D84, "k" },  { 0x1D85, 0x1D85, "l" },
    { 0x1D86, 0x1D86, "m" },  { 0x1D87, 0x1D87, "n" },  { 0x1D88, 0x1D88, "p" },
    { 0x1D89, 0x1D89, "r" },  { 0x1D8A, 0x1D8A, "s" },  { 0x1D8C, 0x1D8C, "v" },
    { 0x1D8D, 0x1D8D, "x" },  { 0x1D8E, 0x1D8E, "z" },
    /* Latin étendu additionnel : lettres à points, crochets, tildes… */
    { 0x1E00, 0x1E01, "a" },  { 0x1E02, 0x1E07, "b" },  { 0x1E08, 0x1E09, "c" },
    { 0x1E0A, 0x1E13, "d" },  { 0x1E14, 0x1E1D, "e" },  { 0x1E1E, 0x1E1F, "f" },
    { 0x1E20, 0x1E21, "g" },  { 0x1E22, 0x1E2B, "h" },  { 0x1E2C, 0x1E2F, "i" },
    { 0x1E30, 0x1E35, "k" },  { 0x1E36, 0x1E3D, "l" },  { 0x1E3E, 0x1E43, "m" },
    { 0x1E44, 0x1E4B, "n" },  { 0x1E4C, 0x1E53, "o" },  { 0x1E54, 0x1E57, "p" },
    { 0x1E58, 0x1E5F, "r" },  { 0x1E60, 0x1E69, "s" },  { 0x1E6A, 0x1E71, "t" },
    { 0x1E72, 0x1E7B, "u" },  { 0x1E7C, 0x1E7F, "v" },  { 0x1E80, 0x1E89, "w" },
    { 0x1E8A, 0x1E8D, "x" },  { 0x1E8E, 0x1E8F, "y" },  { 0x1E90, 0x1E95, "z" },
    { 0x1E96, 0x1E96, "h" },  { 0x1E97, 0x1E97, "t" },  { 0x1E98, 0x1E98, "w" },
    { 0x1E99, 0x1E99, "y" },  { 0x1E9A, 0x1E9A, "a" },  { 0x1E9B, 0x1E9D, "s" },
    { 0x1E9E, 0x1E9E, "ss" }, { 0x1EA0, 0x1EB7, "a" },  { 0x1EB8, 0x1EC7, "e" },
    { 0x1EC8, 0x1ECB, "i" },  { 0x1ECC, 0x1EE3, "o" },  { 0x1EE4, 0x1EF1, "u" },
    { 0x1EF2, 0x1EF9, "y" },
    /* Invisibles, espaces, tirets, guillemets, points */
    { 0x2000, 0x200A, " " },  { 0x200B, 0x200F, "" },   { 0x2010, 0x2015, "-" },
    { 0x2018, 0x201B, "'" },  { 0x201C, 0x201F, "\"" }, { 0x2022, 0x2022, " " },
    { 0x2024, 0x2024, "." },  { 0x2026, 0x2026, "..." }, { 0x2028, 0x202E, "" },
    { 0x202F, 0x202F, " " },  { 0x205F, 0x205F, " " },  { 0x2060, 0x206F, "" },
    /* Exposants et indices (lettres ; les chiffres sont repliés à part) */
    { 0x2071, 0x2071, "i" },  { 0x207F, 0x207F, "n" },  { 0x2090, 0x2090, "a" },
    { 0x2091, 0x2091, "e" },  { 0x2092, 0x2092, "o" },  { 0x2093, 0x2093, "x" },
    { 0x2095, 0x2095, "h" },  { 0x2096, 0x2096, "k" },  { 0x2097, 0x2097, "l" },
    { 0x2098, 0x2098, "m" },  { 0x2099, 0x2099, "n" },  { 0x209A, 0x209A, "p" },
    { 0x209B, 0x209B, "s" },  { 0x209C, 0x209C, "t" },
    /* Symboles de type lettre */
    { 0x2100, 0x2100, "a/c" }, { 0x2101, 0x2101, "a/s" }, { 0x2102, 0x2102, "c" },
    { 0x2105, 0x2105, "c/o" }, { 0x2106, 0x2106, "c/u" }, { 0x2107, 0x2107, "e" },
    { 0x210A, 0x210A, "g" },  { 0x210B, 0x210F, "h" },  { 0x2110, 0x2111, "i" },
    { 0x2112, 0x2113, "l" },  { 0x2115, 0x2115, "n" },  { 0x2116, 0x2116, "no" },
    { 0x2119, 0x2119, "p" },  { 0x211A, 0x211A, "q" },  { 0x211B, 0x211D, "r" },
    { 0x2120, 0x2120, "sm" }, { 0x2121, 0x2121, "tel" }, { 0x2122, 0x2122, "tm" },
    { 0x2124, 0x2124, "z" },  { 0x2128, 0x2128, "z" },  { 0x212A, 0x212A, "k" },
    { 0x212B, 0x212B, "a" },  { 0x212C, 0x212C, "b" },  { 0x212D, 0x212D, "c" },
    { 0x212E, 0x2130, "e" },  { 0x2131, 0x2131, "f" },  { 0x2133, 0x2133, "m" },
    { 0x2134, 0x2134, "o" },  { 0x2139, 0x2139, "i" },  { 0x213D, 0x213D, "y" },
    { 0x2145, 0x2146, "d" },  { 0x2147, 0x2147, "e" },  { 0x2148, 0x2148, "i" },
    { 0x2149, 0x2149, "j" },  { 0x2212, 0x2212, "-" },  { 0x2800, 0x2800, " " },
    /* Latin étendu C, copte */
    { 0x2C60, 0x2C62, "l" },  { 0x2C63, 0x2C63, "p" },  { 0x2C64, 0x2C64, "r" },
    { 0x2C65, 0x2C65, "a" },  { 0x2C66, 0x2C66, "t" },  { 0x2C67, 0x2C68, "h" },
    { 0x2C69, 0x2C6A, "k" },  { 0x2C6B, 0x2C6C, "z" },  { 0x2C71, 0x2C71, "v" },
    { 0x2C72, 0x2C73, "w" },  { 0x2C74, 0x2C74, "v" },  { 0x2C7C, 0x2C7C, "j" },
    { 0x2C7D, 0x2C7D, "v" },  { 0x2C9E, 0x2C9F, "o" },  { 0x2CA2, 0x2CA3, "p" },
    { 0x2CA4, 0x2CA5, "c" },
    { 0x3000, 0x3000, " " },  { 0x3002, 0x3002, "." },  { 0x3164, 0x3164, "" },
    /* Latin étendu D */
    { 0xA730, 0xA730, "f" },  { 0xA731, 0xA731, "s" },  { 0xA740, 0xA741, "k" },
    { 0xA748, 0xA749, "l" },  { 0xA750, 0xA755, "p" },  { 0xA756, 0xA759, "q" },
    { 0xA75E, 0xA75F, "v" },  { 0xA7AE, 0xA7AE, "i" },
    /* Ligatures latines */
    { 0xFB00, 0xFB00, "ff" }, { 0xFB01, 0xFB01, "fi" }, { 0xFB02, 0xFB02, "fl" },
    { 0xFB03, 0xFB03, "ffi" }, { 0xFB04, 0xFB04, "ffl" }, { 0xFB05, 0xFB06, "st" },
    { 0xFE00, 0xFE0F, "" },   { 0xFE63, 0xFE63, "-" },  { 0xFEFF, 0xFEFF, "" },
    { 0xFF61, 0xFF61, "." },  { 0xFFA0, 0xFFA0, "" },   { 0xFFF0, 0xFFFB, "" },
    { 0x1BCA0, 0x1BCA3, "" }, { 0x1D173, 0x1D17A, "" }, { 0xE0000, 0xE0FFF, "" },
};

/* Chiffres romains U+2160–216F (et leurs minuscules U+2170–217F), dans l'ordre. */
static const char *const ROMAINS[16] = {
    "i", "ii", "iii", "iv", "v", "vi", "vii", "viii", "ix", "x", "xi", "xii", "l", "c", "d", "m"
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

/* Ajoute à out la forme repliée du point c : pleine chasse, lettres ou chiffres mathématiques,
 * entourés, encadrés, en exposant ou en indice, chiffres romains ramenés à l'ASCII, ASCII en
 * minuscules, puis table REPLIS ; tout autre point est gardé tel quel. */
static void ajouter_replie(Chaine *out, uint32_t c)
{
    if (c >= 0x2160 && c <= 0x217F) {
        chaine_ajouter_texte(out, ROMAINS[(c - 0x2160) % 16]);
        return;
    }
    if (c >= 0xFF01 && c <= 0xFF5E) {
        c -= 0xFEE0;
    } else if (c >= 0x1D400 && c <= 0x1D6A3) {
        uint32_t r = (c - 0x1D400) % 52;
        c = 'a' + (r < 26 ? r : r - 26);
    } else if (c >= 0x1D7CE && c <= 0x1D7FF) {
        c = '0' + (c - 0x1D7CE) % 10;
    } else if (c >= 0x249C && c <= 0x24E9) {             /* ⒜, Ⓐ, ⓐ : trois alphabets */
        c = 'a' + (c - 0x249C) % 26;
    } else if ((c >= 0x1F130 && c <= 0x1F149) || (c >= 0x1F150 && c <= 0x1F169)
               || (c >= 0x1F170 && c <= 0x1F189)) {       /* 🄰, 🅐, 🅰 */
        c = 'a' + (c - 0x1F130) % 32;
    } else if (c >= 0x1F1E6 && c <= 0x1F1FF) {            /* indicateurs régionaux 🇦 */
        c = 'a' + (c - 0x1F1E6);
    } else if (c == 0xB9) {
        c = '1';
    } else if (c == 0xB2 || c == 0xB3) {
        c = '0' + (c - 0xB0);
    } else if (c == 0x2070 || (c >= 0x2074 && c <= 0x2079)) {
        c = '0' + (c - 0x2070);
    } else if (c >= 0x2080 && c <= 0x2089) {
        c = '0' + (c - 0x2080);
    } else if (c == 0x24EA) {
        c = '0';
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
    size_t nb = decoder_domaine(src, n, cp, 1);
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

/* Nombre de caractères de s[0..lg), UTF-8 valide (un squelette est réencodé par utf8_encoder) :
 * les octets de suite ne comptent pas. */
static size_t compter_caracteres(const char *s, size_t lg)
{
    size_t n = 0;
    for (size_t i = 0; i < lg; i++)
        n += ((unsigned char)s[i] & 0xC0u) != 0x80u;
    return n;
}

/* a et b (chaînes terminées par NUL, de longueurs la et lb octets) sont-ils à une distance de 1 à
 * seuil ? La distance se compte en caractères : un caractère non replié, quel que soit le nombre
 * de ses octets, n'est qu'une substitution ou une insertion. */
static int proches(const char *a, size_t la, const char *b, size_t lb, size_t seuil)
{
    size_t na = compter_caracteres(a, la), nb = compter_caracteres(b, lb);
    size_t ecart = na > nb ? na - nb : nb - na;
    if (ecart > seuil || na > LEVENSHTEIN_MAX || nb > LEVENSHTEIN_MAX)
        return 0;
    size_t d = levenshtein_utf8(a, b);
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

/* Squelette d'un domaine examiné : le squelette lui-même (s), et le même sans points, tirets ni
 * soulignés (sep). */
typedef struct {
    Chaine s, sep;
} Squelette;

static void squelette_init(Squelette *q)
{
    chaine_init(&q->s);
    chaine_init(&q->sep);
}

static void squelette_liberer(Squelette *q)
{
    chaine_liberer(&q->s);
    chaine_liberer(&q->sep);
}

/* Remplit q->sep d'après q->s. SM_OK ou SM_ERR_MEMOIRE. */
static int squelette_separer(Squelette *q)
{
    ajouter_sans_separateurs(&q->sep, q->s.donnees, q->s.taille);
    return (q->s.echec || q->sep.echec) ? SM_ERR_MEMOIRE : SM_OK;
}

/* Le squelette a-t-il un caractère que rien n'a replié (octet hors ASCII) ? */
static int a_non_replie(const Chaine *s)
{
    for (size_t i = 0; i < s->taille; i++)
        if ((unsigned char)s->donnees[i] >= 0x80)
            return 1;
    return 0;
}

/* Squelette ASCII de sd dans q : sd sans ses caractères non repliés (« sup⁥com.tn », « supⅽom.tn »
 * sans table → « supcom.tn », « supom.tn »), puis les sosies ASCII à nouveau, car le retrait peut
 * rapprocher deux lettres (r…n → rn → m). SM_OK ou SM_ERR_MEMOIRE. */
static int squelette_ascii(const Chaine *sd, Squelette *q)
{
    for (size_t i = 0; i < sd->taille; i++)
        if ((unsigned char)sd->donnees[i] < 0x80)
            chaine_ajouter_octet(&q->s, (unsigned char)sd->donnees[i]);
    if (q->s.echec)
        return SM_ERR_MEMOIRE;
    replier_ascii(&q->s);
    return squelette_separer(q);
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

    /* Deux squelettes du domaine : le squelette complet, et, s'il garde des caractères que la
     * table ne replie pas, le même sans eux. Chacun est comparé à chaque domaine de confiance. */
    Squelette qd[2];
    squelette_init(&qd[0]);
    squelette_init(&qd[1]);
    size_t nb_squelettes = 1;
    Chaine st, marque;
    chaine_init(&st);
    chaine_init(&marque);
    int res = squelette_domaine(d, n, &qd[0].s) == SM_OK && squelette_separer(&qd[0]) == SM_OK ? 0 : -1;
    if (res == 0 && a_non_replie(&qd[0].s)) {
        nb_squelettes = 2;
        if (squelette_ascii(&qd[0].s, &qd[1]) != SM_OK)
            res = -1;
    }
    for (size_t i = 0; res == 0 && qd[0].s.taille > 0 && i < nb_domaines(c); i++) {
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
        for (size_t k = 0; st.taille > 0 && res == 0 && k < nb_squelettes; k++) {
            const Squelette *q = &qd[k];
            if (q->s.taille > 0 && imite_squelette(q->s.donnees, q->s.taille, q->sep.donnees,
                                                   st.donnees, st.taille, marque.donnees,
                                                   marque.taille)) {
                res = 1;
                if (imite != NULL)
                    *imite = i;
            }
        }
    }
    squelette_liberer(&qd[0]);
    squelette_liberer(&qd[1]);
    chaine_liberer(&st);
    chaine_liberer(&marque);
    return res;
}

/* ======================================================================================
 * Noms protégés
 * ====================================================================================== */

#define NOM_MOTS_MAX 128   /* mots d'un nom examinés : au-delà, le nom est suspect */
#define NOM_MIN      3     /* nom protégé plus court (lettres collées) : jamais cherché */

/* Marque d'un point de code « incertain » : caractère qu'aucune table ne replie, dans un mot fait
 * surtout de lettres latines (« Sc<U+0D20>larité »). Il peut tenir lieu de n'importe quel
 * caractère, ou ne rien valoir. Les points de code s'arrêtent à U+10FFFF : le bit est libre. */
#define CP_INCERTAIN 0x80000000u

/* Mots repliés d'un nom, sans les mots outils, collés bout à bout dans cp : le mot k occupe
 * cp[debut[k] .. debut[k] + lg[k]). coupure[k] : le mot k suit une espace ou une virgule (et non une
 * apostrophe, un tiret ou un point) ; seul un tel mot peut commencer une rotation du nom. */
typedef struct {
    uint32_t     *cp;
    size_t        nb_cp;
    size_t        debut[NOM_MOTS_MAX];
    size_t        lg[NOM_MOTS_MAX];
    unsigned char coupure[NOM_MOTS_MAX];
    size_t        nb;
    int           deborde;   /* plus de NOM_MOTS_MAX mots : la suite n'est pas lue */
} Mots;

/* Titres et mots outils retirés avant la comparaison (R4 : Service, de, la, le, des, du, l', Pr,
 * Dr, M., Mme, Mr, Prof), sous leur forme repliée (i → l). */
static const char *const MOTS_OUTILS[] = {
    "servlce", "de", "la", "le", "des", "du", "l", "pr", "dr", "m", "mme", "mr", "prof"
};

/* Les points de code w[0..n) sont-ils un mot outil ? */
static int est_mot_outil(const uint32_t *w, size_t n)
{
    for (size_t i = 0; i < sizeof MOTS_OUTILS / sizeof MOTS_OUTILS[0]; i++) {
        const char *o = MOTS_OUTILS[i];
        size_t k = 0;
        while (k < n && o[k] != '\0' && w[k] == (unsigned char)o[k])
            k++;
        if (k == n && o[k] == '\0')
            return 1;
    }
    return 0;
}

static int est_alnum_ascii(uint32_t c)
{
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

/* Séparateur qui coupe un nom en parties (espace, virgule, parenthèse…), par opposition à ceux qui
 * relient les morceaux d'un même nom (SUP'COM, Jean-Pierre, M.Ben). */
static int separateur_de_parties(uint32_t c)
{
    return c != '\'' && c != '-' && c != '.' && c != '_';
}

static void mots_liberer(Mots *m)
{
    free(m->cp);
    m->cp = NULL;
}

/*
 * Termine le mot m->cp[debut .. m->nb_cp) : retiré si c'est un mot outil (et outils vaut 1), sinon
 * gardé s'il reste de la place. Si marquer vaut 1 et que le mot mêle lettres ou chiffres ASCII et
 * caractères non repliés, au plus un de ceux-ci pour trois des premiers (un au moins), ils sont
 * marqués incertains. Renvoie 0 si le nom a trop de mots (m->deborde est alors posé), 1 sinon.
 */
static int mot_terminer(Mots *m, size_t debut, int coupure, int outils, int marquer)
{
    uint32_t *w = m->cp + debut;
    size_t n = m->nb_cp - debut, ascii = 0;
    for (size_t k = 0; k < n; k++)
        ascii += w[k] < 0x80;
    if (outils && ascii == n && est_mot_outil(w, n)) {
        m->nb_cp = debut;
        return 1;
    }
    if (m->nb == NOM_MOTS_MAX) {
        m->nb_cp = debut;
        m->deborde = 1;
        return 0;
    }
    size_t autres = n - ascii;
    if (marquer && autres > 0 && ascii > 0 && autres <= (ascii < 3 ? 1 : ascii / 3))
        for (size_t k = 0; k < n; k++)
            if (w[k] >= 0x80)
                w[k] |= CP_INCERTAIN;
    m->debut[m->nb] = debut;
    m->lg[m->nb] = n;
    m->coupure[m->nb] = (unsigned char)(m->nb == 0 || coupure);
    m->nb++;
    return 1;
}

/*
 * Découpe le nom (UTF-8) en mots repliés comme les domaines : casse, accents, sosies et caractères
 * invisibles n'y comptent plus, et tout caractère ASCII qui n'est ni lettre ni chiffre sépare deux
 * mots. Les mots outils sont retirés si outils vaut 1 ; voir mot_terminer pour marquer. Au plus
 * NOM_MOTS_MAX mots gardés. SM_OK ou SM_ERR_MEMOIRE ; mots_liberer dans les deux cas.
 */
static int mots_construire(const char *nom, Mots *m, int outils, int marquer)
{
    m->cp = NULL;
    m->nb_cp = m->nb = 0;
    m->deborde = 0;
    Chaine t;
    chaine_init(&t);
    const unsigned char *s = (const unsigned char *)nom;
    size_t n = strlen(nom), i = 0;
    while (i < n) {
        size_t lg;
        ajouter_replie(&t, lire_point(s + i, n - i, &lg));
        i += lg;
    }
    if (!t.echec)
        replier_ascii(&t);
    /* Le texte replié est de l'UTF-8 valide (réencodé point par point) : au plus un point de code
     * par octet. */
    if (t.echec || t.taille >= SIZE_MAX / sizeof *m->cp
        || (m->cp = malloc((t.taille + 1) * sizeof *m->cp)) == NULL) {
        chaine_liberer(&t);
        return SM_ERR_MEMOIRE;
    }
    const unsigned char *u = (const unsigned char *)t.donnees;
    size_t debut = 0;
    int dans_mot = 0, coupure = 0;
    for (size_t k = 0; k < t.taille;) {
        size_t lg;
        uint32_t c = lire_point(u + k, t.taille - k, &lg);
        k += lg;
        if (c >= 0x80 || est_alnum_ascii(c)) {
            if (!dans_mot) {
                debut = m->nb_cp;
                dans_mot = 1;
            }
            m->cp[m->nb_cp++] = c;
            continue;
        }
        if (dans_mot) {
            dans_mot = 0;
            if (!mot_terminer(m, debut, coupure, outils, marquer))
                break;
            coupure = 0;
        }
        coupure |= separateur_de_parties(c);
    }
    if (dans_mot)
        mot_terminer(m, debut, coupure, outils, marquer);
    chaine_liberer(&t);
    return SM_OK;
}

enum { CMP_STRICT, CMP_JOKER, CMP_SUPPRESSION };
#define CMP_ECHEC ((size_t)-1)

/*
 * Les mots d[s], d[s+1]… collés redonnent-ils exactement la cible tgt[0..lt) ? Renvoie le rang du
 * premier mot qui suit, ou CMP_ECHEC. Un caractère incertain vaut n'importe quel caractère
 * (CMP_JOKER) ou rien (CMP_SUPPRESSION) ; en CMP_STRICT, il doit être égal.
 */
static size_t correspondre(const Mots *d, size_t s, const uint32_t *tgt, size_t lt, int mode)
{
    size_t pos = 0, j = s;
    for (; j < d->nb && pos < lt; j++) {
        const uint32_t *w = d->cp + d->debut[j];
        for (size_t k = 0; k < d->lg[j]; k++) {
            int incertain = (w[k] & CP_INCERTAIN) != 0;
            uint32_t c = w[k] & ~CP_INCERTAIN;
            if (incertain && mode == CMP_SUPPRESSION)
                continue;
            if (pos >= lt || !(c == tgt[pos] || (incertain && mode == CMP_JOKER)))
                return CMP_ECHEC;
            pos++;
        }
    }
    return pos == lt ? j : CMP_ECHEC;
}

/*
 * Compare le nom d au nom protégé p, dans l'ordre de ses mots ou en rotation (« BEN ALI, Mohamed »
 * pour « Mohamed Ben Ali ») : NOM_PROTEGE_IMITE si tous les mots de d, collés, le redonnent
 * (« SUPCOM », « Sup Com », « Mohamed Benali »), NOM_PROTEGE_CONTENU si des mots consécutifs de d le
 * redonnent, NOM_PROTEGE_AUCUN sinon. cible a p->nb_cp places.
 */
static int comparer_nom(const Mots *d, const Mots *p, uint32_t *cible)
{
    size_t lt = p->nb_cp;
    if (p->nb == 0 || lt < NOM_MIN)
        return NOM_PROTEGE_AUCUN;
    int res = NOM_PROTEGE_AUCUN;
    for (size_t r = 0; r < p->nb && res != NOM_PROTEGE_IMITE; r++) {
        if (!p->coupure[r])
            continue;
        size_t a = p->debut[r];
        memcpy(cible, p->cp + a, (lt - a) * sizeof *cible);
        memcpy(cible + (lt - a), p->cp, a * sizeof *cible);
        for (int mode = CMP_STRICT; mode <= CMP_SUPPRESSION && res != NOM_PROTEGE_IMITE; mode++)
            for (size_t s = 0; s < d->nb; s++) {
                size_t fin = correspondre(d, s, cible, lt, mode);
                if (fin == CMP_ECHEC)
                    continue;
                if (s == 0 && fin == d->nb && !d->deborde) {
                    res = NOM_PROTEGE_IMITE;
                    break;
                }
                res = NOM_PROTEGE_CONTENU;
            }
    }
    return res;
}

int expediteur_nom_protege(const char *nom, const ConfigExpediteur *c)
{
    ConfigExpediteur defaut;
    if (c == NULL) {
        expediteur_config_defaut(&defaut);
        c = &defaut;
    }
    if (nom == NULL || c->noms_proteges == NULL || c->nb_noms == 0)
        return NOM_PROTEGE_AUCUN;
    Mots d, p;
    if (mots_construire(nom, &d, 1, 1) != SM_OK) {
        mots_liberer(&d);
        return -1;
    }
    /* Un nom de plus de NOM_MOTS_MAX mots n'est pas lu jusqu'au bout : il est suspect. */
    int res = d.deborde ? NOM_PROTEGE_CONTENU : NOM_PROTEGE_AUCUN;
    for (size_t i = 0; res != NOM_PROTEGE_IMITE && d.nb > 0 && i < c->nb_noms; i++) {
        if (c->noms_proteges[i] == NULL)
            continue;
        int code = mots_construire(c->noms_proteges[i], &p, 1, 0);
        if (code == SM_OK && p.nb == 0) {      /* rien que des mots outils : on les garde */
            mots_liberer(&p);
            code = mots_construire(c->noms_proteges[i], &p, 0, 0);
        }
        uint32_t *cible = code == SM_OK ? malloc((p.nb_cp + 1) * sizeof *cible) : NULL;
        if (cible == NULL) {
            mots_liberer(&p);
            res = -1;
            break;
        }
        int r = comparer_nom(&d, &p, cible);
        if (r > res)
            res = r;
        free(cible);
        mots_liberer(&p);
    }
    mots_liberer(&d);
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

/* Raison d'un faux nom, de la moins grave à la plus grave : l'alerte faux_nom (une par e-mail)
 * reprend la plus grave des adresses du From. */
typedef enum {
    FN_AUCUN = 0,
    FN_ADRESSE,      /* moyenne : adresse d'un autre domaine extérieur dans le nom */
    FN_LISTE,        /* moyenne : nom trompeur relayé par une liste de diffusion connue (R4) */
    FN_CONTIENT,     /* moyenne : nom protégé parmi d'autres mots */
    FN_IMITE         /* haute : nom protégé (titres retirés), ou adresse de confiance ou sosie */
} RaisonFauxNom;

static Gravite gravite_faux_nom(RaisonFauxNom f)
{
    return f >= FN_IMITE ? GRAV_HAUTE : GRAV_MOYENNE;
}

static const char *detail_faux_nom(RaisonFauxNom f)
{
    switch (f) {
    case FN_ADRESSE:
        return "adresse d'un autre domaine dans le nom affich\xC3\xA9";
    case FN_LISTE:
        return "nom affich\xC3\xA9 d'un exp\xC3\xA9" "diteur de confiance, relay\xC3\xA9 par une liste "
               "de diffusion";
    case FN_CONTIENT:
        return "nom affich\xC3\xA9 qui contient un nom prot\xC3\xA9g\xC3\xA9, adresse ext\xC3\xA9rieure";
    default:
        return "nom affich\xC3\xA9 d'un exp\xC3\xA9" "diteur de confiance, adresse ext\xC3\xA9rieure";
    }
}

/* Le domaine réel est-il celui d'une liste de diffusion connue (R4 : googlegroups.com, groups.io,
 * lists.*), qui réécrit le From des messages relayés ? */
static int hote_de_liste(const char *domaine)
{
    char d[CANON_MAX];
    if (!forme_canonique(domaine, d) || !labels_non_vides(d))
        return 0;
    return egal_ou_sous_domaine(d, "googlegroups.com") || egal_ou_sous_domaine(d, "groups.io")
        || strncmp(d, "lists.", 6) == 0;
}

/* Le nom a-t-il la forme d'une réécriture de liste, « 'X' via Liste » (mot « via » entre deux
 * blancs, casse ignorée) ? Les octets sont lus un à un : jamais au-delà du NUL final. */
static int forme_via(const char *nom)
{
    for (const char *p = nom; *p != '\0'; p++)
        if (p > nom && est_blanc(p[-1]) && (p[0] | 0x20) == 'v' && (p[1] | 0x20) == 'i'
            && (p[2] | 0x20) == 'a' && est_blanc(p[3]))
            return 1;
    return 0;
}

/*
 * Adresses (@, ＠ ou ﹫) du nom affiché, autres que le domaine réel : FN_IMITE pour un domaine de
 * confiance ou sosie, FN_ADRESSE pour un autre domaine (au moins deux labels, ni sous-domaine ni
 * domaine parent du domaine réel), sauf si liste vaut 1 (réécriture d'une liste connue, qui recopie
 * l'adresse d'origine) ; FN_AUCUN sinon, -1 si la mémoire manque.
 */
static int adresse_dans_nom(const char *nom, const char *domaine_reel, const ConfigExpediteur *c,
                            int liste)
{
    char reel[CANON_MAX], autre[CANON_MAX];
    int reel_valide = forme_canonique(domaine_reel, reel);
    int res = FN_AUCUN;
    size_t vues = 0;
    for (const char *p = nom; *p != '\0' && vues < NOM_ARROBASES_MAX && res < FN_IMITE; p++) {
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
        int canon = forme_canonique(dom.donnees, autre);
        if (!(reel_valide && canon && strcmp(autre, reel) == 0)) {
            int s = expediteur_domaine_confiance(dom.donnees, c);
            if (s == 0)
                s = expediteur_domaine_sosie(dom.donnees, c, NULL);
            if (s < 0) {
                chaine_liberer(&dom);
                return -1;
            }
            if (s > 0)
                res = FN_IMITE;
            else if (!liste && canon && labels_non_vides(autre) && strchr(autre, '.') != NULL
                     && !(reel_valide && (egal_ou_sous_domaine(autre, reel)
                                          || egal_ou_sous_domaine(reel, autre))))
                res = FN_ADRESSE;
        }
        chaine_liberer(&dom);
    }
    return res;
}

/* Le nom affiché imite-t-il un expéditeur de confiance (le domaine réel n'en est pas un) ? Raison,
 * ou -1 si la mémoire manque. Un message relayé par une liste connue (« 'X' via Liste ») est au
 * plus moyen (R4). */
static int nom_trompeur(const char *nom, const char *domaine_reel, const ConfigExpediteur *c)
{
    if (nom == NULL || *nom == '\0')
        return FN_AUCUN;
    int liste = forme_via(nom) && hote_de_liste(domaine_reel);
    int p = expediteur_nom_protege(nom, c);
    if (p < 0)
        return -1;
    int f = p == NOM_PROTEGE_IMITE ? FN_IMITE : p == NOM_PROTEGE_CONTENU ? FN_CONTIENT : FN_AUCUN;
    if (f < FN_IMITE) {
        int a = adresse_dans_nom(nom, domaine_reel, c, liste);
        if (a < 0)
            return -1;
        if (a > f)
            f = a;
    }
    if (liste && f != FN_AUCUN)
        f = FN_LISTE;
    return f;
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
    int                     confiance_vue;    /* une adresse du From est d'un domaine de confiance */
    RaisonFauxNom           faux_nom;         /* la plus grave des adresses examinées */
    int                     exterieure_vue;   /* une adresse du From n'est pas de confiance */
    RaisonFauxNom           nom_groupe;       /* le plus grave des morceaux qui ne sont pas des
                                               * adresses (nom de groupe, texte avant « ; ») */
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
    if (expediteur_domaine_confiance(adr->domaine, v->c)) {
        v->confiance_vue = 1;
        return SM_OK;
    }
    v->exterieure_vue = 1;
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
    if (f > (int)v->faux_nom)
        v->faux_nom = (RaisonFauxNom)f;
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

/* Morceau qui n'est pas une adresse : nom d'un groupe (« Scolarité SUP'COM: <x@gmail.com>; »),
 * texte avant « ; »… Outlook peut l'afficher comme le nom de l'expéditeur : il est comparé aux noms
 * protégés (après décodage RFC 2047), et compte si une adresse du champ est extérieure. */
static int examiner_nom_seul(Verification *v, Arene *a, const char *texte)
{
    char *nom = mots_encodes_decoder(a, texte, NULL);
    if (nom == NULL)
        return SM_ERR_MEMOIRE;
    int p = expediteur_nom_protege(nom, v->c);
    if (p < 0)
        return SM_ERR_MEMOIRE;
    RaisonFauxNom f = p == NOM_PROTEGE_IMITE ? FN_IMITE
                    : p == NOM_PROTEGE_CONTENU ? FN_CONTIENT : FN_AUCUN;
    if (f > v->nom_groupe)
        v->nom_groupe = f;
    return SM_OK;
}

/* Lit l'adresse du morceau [debut, fin) et la vérifie ; un morceau qui n'est pas une adresse n'est
 * qu'un nom (examiner_nom_seul). Chaque morceau a sa petite arène : la mémoire reste bornée par le
 * plus gros morceau. */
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
            code = examiner_nom_seul(v, a, texte);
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
    if (v->exterieure_vue && v->nom_groupe > v->faux_nom)
        v->faux_nom = v->nom_groupe;
    /* Filet : le nom tel que mime le lit (premier From, « ; » et « : » compris : « Scolarité;
     * SUP'COM <x@gmail.com> ») est celui que voient la porte d'entrée et le rapport. */
    if (code == SM_OK && e->de_nom != NULL && e->domaine != NULL && e->domaine[0] != '\0'
        && !expediteur_domaine_confiance(e->domaine, v->c)) {
        int f = nom_trompeur(e->de_nom, e->domaine, v->c);
        if (f < 0)
            code = SM_ERR_MEMOIRE;
        else if (f > (int)v->faux_nom)
            v->faux_nom = (RaisonFauxNom)f;
    }
    if (code == SM_OK && v->faux_nom != FN_AUCUN) {
        v->r->faux_nom = 1;
        code = alerter(v->alertes, "faux_nom", gravite_faux_nom(v->faux_nom),
                       detail_faux_nom(v->faux_nom));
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
    const char *ar = entetes_trouver(&e->entetes, "Authentication-Results");
    Alignement al = { c, 0, 0 };
    lire_authentification(ar, r, &al);

    int code = SM_OK;
    int dmarc_passe = strcmp(r->dmarc, "pass") == 0;
    int from_confiance = expediteur_domaine_confiance(e->domaine, c);
    if (est_echec(r->dmarc)) {
        if (from_confiance)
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

    Verification v = { c, r, alertes, alertes != NULL ? alertes->nb : 0, 0, from_confiance, FN_AUCUN,
                       0, FN_AUCUN };
    code = verifier_from(e, &v);
    if (code != SM_OK)
        return code;

    /* Usurpation d'un domaine de confiance (règle R5) : un From de confiance que DMARC ne valide
     * pas (none, temperror, permerror… ; un échec a déjà levé dmarc_echec haute) est une
     * usurpation si Exchange l'a jugé ainsi (compauth=fail), ou si ni SPF ni DKIM ne passent pour
     * un domaine de confiance. Sans champ Authentication-Results (fichier importé, en-têtes
     * synthétiques de la macro), rien n'est signalé. */
    if (ar != NULL && v.confiance_vue && !dmarc_passe && !(est_echec(r->dmarc) && from_confiance)) {
        int compauth_echec = strcmp(r->compauth, "fail") == 0;
        if (compauth_echec || (!al.spf_aligne && !al.dkim_aligne)) {
            r->usurpation = 1;
            code = alerter(alertes, "usurpation", GRAV_HAUTE, compauth_echec
                ? "domaine de confiance usurp\xC3\xA9 (compauth=fail)"
                : "domaine de confiance sans SPF ni DKIM align\xC3\xA9s");
        }
    }
    return code;
}
