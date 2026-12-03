/* masquage.c — masquage des données personnelles (voir masquage.h). */
#include "security/masquage.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/utf8.h"

#include <stdint.h>
#include <string.h>

typedef enum { JETON_TEL, JETON_CIN, JETON_INSCRIPTION, JETON_EMAIL, JETON_NB } TypeJeton;

static const char *const NOMS_JETONS[JETON_NB] = { "TEL", "CIN", "INSCRIPTION", "EMAIL" };

#define TABLE_TAILLE 2048      /* puissance de 2, assez grande pour MASQUAGE_VALEURS_MAX */
#define CLE_MAX      255       /* une valeur plus longue est comparée sur ses 255 premiers octets */
#define GROUPES_MAX  8         /* groupes de chiffres lus pour un numéro */
#define FENETRE_MOT_CLE 40     /* octets permis entre un mot-clé et sa valeur */

typedef struct {
    const char *valeur;        /* NULL : case libre */
    uint32_t    empreinte;
    uint32_t    numero;
    TypeJeton   type;
} Entree;

struct Masquage {
    Arene   *arene;
    Entree  *table;
    size_t   nb;                       /* valeurs numérotées */
    uint32_t compteurs[JETON_NB];
    size_t   sans_numero;              /* occurrences masquées par un jeton sans numéro */
};

/* --- Table des valeurs déjà vues ------------------------------------------------------ */

static uint32_t empreinte(TypeJeton t, const char *cle, size_t lg)
{
    uint32_t h = 2166136261u ^ (uint32_t)t;
    for (size_t i = 0; i < lg; i++) {
        h ^= (unsigned char)cle[i];
        h *= 16777619u;
    }
    return h;
}

/* Numéro du jeton de cette valeur (le même à chaque fois), 0 si la table est pleine ou si la
 * mémoire manque : la valeur est alors masquée sans numéro. */
static uint32_t numero_pour(Masquage *m, TypeJeton t, const char *cle, size_t lg)
{
    uint32_t h = empreinte(t, cle, lg);
    size_t i = h & (TABLE_TAILLE - 1);
    for (size_t essais = 0; essais < TABLE_TAILLE; essais++, i = (i + 1) & (TABLE_TAILLE - 1)) {
        Entree *e = &m->table[i];
        if (e->valeur == NULL) {
            if (m->nb >= MASQUAGE_VALEURS_MAX)
                return 0;
            char *copie = arene_strndup(m->arene, cle, lg);
            if (copie == NULL)
                return 0;
            e->valeur = copie;
            e->empreinte = h;
            e->type = t;
            e->numero = ++m->compteurs[t];
            m->nb++;
            return e->numero;
        }
        if (e->empreinte == h && e->type == t && strlen(e->valeur) == lg
            && memcmp(e->valeur, cle, lg) == 0)
            return e->numero;
    }
    return 0;
}

static void ecrire_jeton(Masquage *m, Chaine *sortie, TypeJeton t, const char *cle, size_t lg)
{
    uint32_t numero = numero_pour(m, t, cle, lg);
    if (numero == 0) {
        m->sans_numero++;
        chaine_printf(sortie, "[%s]", NOMS_JETONS[t]);
    } else {
        chaine_printf(sortie, "[%s_%lu]", NOMS_JETONS[t], (unsigned long)numero);
    }
}

/* Clé de comparaison d'une valeur (chiffres seuls, adresse en minuscules…). */
typedef struct {
    char   octets[CLE_MAX + 1];
    size_t lg;
} Cle;

static void cle_ajouter(Cle *c, char o)
{
    if (c->lg < CLE_MAX)
        c->octets[c->lg++] = o;
}

/* --- Classes de caractères ------------------------------------------------------------- */

static int est_chiffre(unsigned char c)
{
    return c >= '0' && c <= '9';
}

static int est_lettre_ascii(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static int est_alnum(unsigned char c)
{
    return est_chiffre(c) || est_lettre_ascii(c);
}

static unsigned char minuscule(unsigned char c)
{
    return c >= 'A' && c <= 'Z' ? (unsigned char)(c - 'A' + 'a') : c;
}

/* Point de code qui se termine juste avant s[i] (0 en début de texte). */
static uint32_t point_precedent(const unsigned char *s, size_t i)
{
    if (i == 0)
        return 0;
    size_t debut = i - 1;
    while (debut > 0 && i - debut < 4 && (s[debut] & 0xC0) == 0x80)
        debut--;
    unsigned char o = s[debut];
    if (o < 0x80)
        return o;
    uint32_t cp;
    size_t lg;
    if (o >= 0xC0 && o < 0xE0) { cp = o & 0x1F; lg = 2; }
    else if (o >= 0xE0 && o < 0xF0) { cp = o & 0x0F; lg = 3; }
    else if (o >= 0xF0 && o < 0xF8) { cp = o & 0x07; lg = 4; }
    else return 0xFFFD;
    if (debut + lg != i)
        return 0xFFFD;
    for (size_t k = debut + 1; k < i; k++)
        cp = (cp << 6) | (s[k] & 0x3F);
    return cp;
}

/* Le point de code fait-il partie d'un mot (lettre, chiffre) ? Approximation : ASCII
 * alphanumérique ou « _ », ou lettre hors ASCII (hors ponctuation et symboles usuels). */
static int est_car_mot(uint32_t cp)
{
    if (cp < 0x80)
        return est_alnum((unsigned char)cp) || cp == '_';
    if (cp < 0xC0 || cp == 0xD7 || cp == 0xF7)
        return 0;
    if (cp >= 0x2000 && cp <= 0x2BFF)    /* ponctuation générale, symboles, flèches… */
        return 0;
    if (cp >= 0x3000 && cp <= 0x303F)
        return 0;
    return 1;
}

static int debut_de_mot(const unsigned char *s, size_t i)
{
    return !est_car_mot(point_precedent(s, i));
}

/* --- Mots-clés --------------------------------------------------------------------------- */

/* Lettres de base des points de code U+00C0–U+00FF (ligatures et symboles : '?'). */
static const char LATIN1_BASE[] =
    "aaaaaa?ceeeeiiiidnooooo?ouuuuy??aaaaaa?ceeeeiiiidnooooo?ouuuuy?y";

typedef enum { U_FIN, U_LETTRE, U_SEP, U_PONCT, U_AUTRE } ClasseUnite;

/*
 * Lit une « unité » normalisée en s[i] : lettre ou chiffre (minuscule ASCII, accents
 * retirés), séparateur interne aux mots-clés (espace, tabulation, . ' - ’ ° º espace
 * insécable), ponctuation sautée avant une valeur (: # = ( ) / saut de ligne), ou autre.
 */
static ClasseUnite lire_unite(const unsigned char *s, size_t n, size_t i, char *c, size_t *lg)
{
    *c = 0;
    if (i >= n) {
        *lg = 0;
        return U_FIN;
    }
    unsigned char o = s[i];
    *lg = 1;
    if (est_alnum(o)) {
        *c = (char)minuscule(o);
        return U_LETTRE;
    }
    if (o == ' ' || o == '\t' || o == '.' || o == '\'' || o == '-')
        return U_SEP;
    if (o == ':' || o == '#' || o == '=' || o == '(' || o == ')' || o == '/' || o == '\n'
        || o == '\r')
        return U_PONCT;
    if (o == 0xC3 && i + 1 < n && s[i + 1] >= 0x80 && s[i + 1] <= 0xBF) {
        char base = LATIN1_BASE[s[i + 1] - 0x80];
        *lg = 2;
        if (base == '?')
            return U_AUTRE;
        *c = base;
        return U_LETTRE;
    }
    if (o == 0xC2 && i + 1 < n && (s[i + 1] == 0xB0 || s[i + 1] == 0xBA || s[i + 1] == 0xA0)) {
        *lg = 2;
        return U_SEP;
    }
    if (o == 0xE2 && i + 2 < n && s[i + 1] == 0x80 && (s[i + 2] == 0x99 || s[i + 2] == 0xAF)) {
        *lg = 3;   /* ’ et espace fine insécable */
        return U_SEP;
    }
    /* autre point de code : on saute la séquence entière */
    size_t k = 1;
    while (i + k < n && k < 4 && (s[i + k] & 0xC0) == 0x80)
        k++;
    *lg = k;
    return U_AUTRE;
}

/* Reconnaît le mot-clé (minuscules ASCII, une espace = un ou plusieurs séparateurs) en s[i].
 * Renvoie la position qui suit le mot-clé, 0 s'il n'est pas là. Le mot-clé doit finir à
 * une frontière de mot, ou juste avant un chiffre (« Tel22345678 »). */
static size_t lire_mot_cle(const unsigned char *s, size_t n, size_t i, const char *motcle)
{
    size_t j = i;
    for (const char *k = motcle; *k != '\0'; k++) {
        char c;
        size_t lg;
        ClasseUnite cl = lire_unite(s, n, j, &c, &lg);
        if (*k == ' ') {
            if (cl != U_SEP)
                return 0;
            while (cl == U_SEP) {
                j += lg;
                cl = lire_unite(s, n, j, &c, &lg);
            }
            k++;
            if (*k == '\0')
                return 0;
        }
        if (cl != U_LETTRE || c != *k)
            return 0;
        j += lg;
    }
    char c;
    size_t lg;
    ClasseUnite suite = lire_unite(s, n, j, &c, &lg);
    if (suite == U_LETTRE && !est_chiffre(s[j]))
        return 0;
    /* lettre non latine collée (« telж ») : pas un mot-clé */
    if (suite == U_AUTRE && s[j] >= 0x80 && est_car_mot(point_precedent(s, j + lg)))
        return 0;
    return j;
}

typedef struct {
    const char *motcle;
    TypeJeton   type;
} MotCle;

/* Les variantes les plus longues d'abord. */
static const MotCle MOTS_CLES[] = {
    { "carte d identite nationale", JETON_CIN },
    { "carte nationale d identite", JETON_CIN },
    { "carte d identite", JETON_CIN },
    { "carte nationale", JETON_CIN },
    { "piece d identite", JETON_CIN },
    { "numero de cin", JETON_CIN },
    { "numero cin", JETON_CIN },
    { "identity card", JETON_CIN },
    { "national id", JETON_CIN },
    { "id card", JETON_CIN },
    { "n cin", JETON_CIN },
    { "c i n", JETON_CIN },
    { "cin", JETON_CIN },
    { "numero d inscription", JETON_INSCRIPTION },
    { "numero de inscription", JETON_INSCRIPTION },
    { "numero inscription", JETON_INSCRIPTION },
    { "num d inscription", JETON_INSCRIPTION },
    { "num inscription", JETON_INSCRIPTION },
    { "no d inscription", JETON_INSCRIPTION },
    { "no inscription", JETON_INSCRIPTION },
    { "n d inscription", JETON_INSCRIPTION },
    { "n inscription", JETON_INSCRIPTION },
    { "inscription numero", JETON_INSCRIPTION },
    { "inscription no", JETON_INSCRIPTION },
    { "inscription n", JETON_INSCRIPTION },
    { "numero d etudiant", JETON_INSCRIPTION },
    { "numero etudiant", JETON_INSCRIPTION },
    { "identifiant etudiant", JETON_INSCRIPTION },
    { "code etudiant", JETON_INSCRIPTION },
    { "id etudiant", JETON_INSCRIPTION },
    { "no etudiant", JETON_INSCRIPTION },
    { "n etudiant", JETON_INSCRIPTION },
    { "matricule", JETON_INSCRIPTION },
    { "student id", JETON_INSCRIPTION },
    { "student number", JETON_INSCRIPTION },
    { "registration number", JETON_INSCRIPTION },
    { "numero de telephone", JETON_TEL },
    { "telephone", JETON_TEL },
    { "tel", JETON_TEL },
    { "phone", JETON_TEL },
    { "mobile", JETON_TEL },
    { "portable", JETON_TEL },
    { "gsm", JETON_TEL },
    { "whatsapp", JETON_TEL },
    { "fax", JETON_TEL },
    { "cell", JETON_TEL },
};

/* Petits mots permis entre un mot-clé et sa valeur (« n° », « est le », « de l'étudiant »). */
static const char *const MOTS_VIDES[] = {
    "n", "no", "nr", "num", "numero", "number", "est", "es", "is", "de", "du", "des", "d", "l",
    "le", "la", "les", "a", "au", "votre", "vos", "ton", "ta", "son", "sa", "mon", "ma", "your",
    "my", "etudiant", "etudiante", "eleve", "fixe", "perso", "personnel", "suivant", NULL,
};

/* Le mot (lettres ASCII et accentuées) en s[i] est-il un mot vide ? Renvoie sa fin, 0 sinon. */
static size_t lire_mot_vide(const unsigned char *s, size_t n, size_t i)
{
    for (const char *const *m = MOTS_VIDES; *m != NULL; m++) {
        size_t fin = lire_mot_cle(s, n, i, *m);
        if (fin != 0)
            return fin;
    }
    return 0;
}

/* --- Valeurs -------------------------------------------------------------------------- */

typedef struct {
    size_t lg[GROUPES_MAX];     /* chiffres de chaque groupe */
    size_t fin[GROUPES_MAX];    /* position qui suit chaque groupe */
    size_t debut[GROUPES_MAX];
    size_t nb;
} Groupes;

/* Lit au plus GROUPES_MAX groupes de chiffres séparés par une espace, un point ou un tiret
 * (et la parenthèse fermante d'un indicatif « (+216) »). */
static void lire_groupes(const unsigned char *s, size_t n, size_t j, int parenthese, Groupes *g)
{
    g->nb = 0;
    while (g->nb < GROUPES_MAX && j < n && est_chiffre(s[j])) {
        size_t debut = j;
        while (j < n && est_chiffre(s[j]))
            j++;
        g->debut[g->nb] = debut;
        g->lg[g->nb] = j - debut;
        g->fin[g->nb] = j;
        g->nb++;
        if (parenthese && g->nb == 1 && j < n && s[j] == ')') {
            j++;
            if (j < n && s[j] == ' ')
                j++;
            continue;
        }
        if (j + 1 < n && (s[j] == ' ' || s[j] == '.' || s[j] == '-') && est_chiffre(s[j + 1]))
            j++;
        else
            break;
    }
}

/* Le numéro se termine-t-il proprement en s[fin] ? (pas collé à une lettre, et pas la suite
 * d'une expression numérique comme « 12345678,50 » ou « 12.345.678.9 »). */
static int fin_propre(const unsigned char *s, size_t n, size_t fin)
{
    if (fin >= n)
        return 1;
    unsigned char c = s[fin];
    if (est_alnum(c) || c == '_' || c == '@')
        return 0;
    if (c >= 0x80) {
        /* lettre non ASCII collée ? */
        size_t k = 1;
        while (fin + k < n && k < 4 && (s[fin + k] & 0xC0) == 0x80)
            k++;
        if (est_car_mot(point_precedent(s, fin + k)))
            return 0;
    }
    if ((c == '.' || c == ',' || c == '-' || c == '/') && fin + 1 < n && est_chiffre(s[fin + 1]))
        return 0;
    return 1;
}

static void cle_chiffres(Cle *c, const unsigned char *s, size_t debut, size_t fin, size_t sauter)
{
    c->lg = 0;
    for (size_t k = debut; k < fin; k++)
        if (est_chiffre(s[k])) {
            if (sauter > 0)
                sauter--;
            else
                cle_ajouter(c, (char)s[k]);
        }
}

/*
 * Numéro de téléphone (ou CIN de 8 chiffres) en s[i]. contexte : -1 sans mot-clé, sinon le
 * type imposé par le mot-clé (8 chiffres groupés librement). Renvoie la fin, 0 si rien.
 */
static size_t lire_numero(const unsigned char *s, size_t n, size_t i, int contexte, TypeJeton *type,
                          Cle *cle)
{
    size_t j = i;
    int parenthese = 0, international = 0;
    if (j < n && s[j] == '(' && j + 1 < n && s[j + 1] == '+') {
        parenthese = 1;
        j++;
    }
    if (j < n && s[j] == '+') {
        international = 1;
        j++;
    }
    Groupes g;
    lire_groupes(s, n, j, parenthese, &g);
    if (g.nb == 0)
        return 0;
    if (parenthese && !(g.fin[0] < n && s[g.fin[0]] == ')'))
        return 0;

    size_t total[GROUPES_MAX];
    for (size_t k = 0; k < g.nb; k++)
        total[k] = (k > 0 ? total[k - 1] : 0) + g.lg[k];

    const unsigned char *premier = s + g.debut[0];
    int tunisie_plus = international && g.lg[0] >= 3 && memcmp(premier, "216", 3) == 0;
    int tunisie_00 = !international && g.lg[0] >= 5 && memcmp(premier, "00216", 5) == 0;
    /* « 216 22 345 678 », ou « 21622345678 » d'un seul bloc (liens wa.me/…) */
    int tunisie_nu = !international && ((g.lg[0] == 3 && g.nb > 1) || g.lg[0] == 11)
                     && memcmp(premier, "216", 3) == 0;
    int autre_00 = !international && !tunisie_00 && g.lg[0] >= 2 && premier[0] == '0'
                   && premier[1] == '0';

    if (tunisie_plus || tunisie_00 || tunisie_nu) {
        size_t indicatif = tunisie_00 ? 5 : 3;
        for (size_t k = 0; k < g.nb; k++)
            if (total[k] == indicatif + 8 && fin_propre(s, n, g.fin[k])) {
                *type = JETON_TEL;
                cle_chiffres(cle, s, g.debut[0], g.fin[k], indicatif);
                return g.fin[k];
            }
        return 0;
    }
    if (international || autre_00) {
        size_t min = international ? 8 : 10, max = international ? 15 : 17;
        for (size_t k = g.nb; k-- > 0;)
            if (total[k] >= min && total[k] <= max && fin_propre(s, n, g.fin[k])) {
                *type = JETON_TEL;
                cle->lg = 0;
                cle_ajouter(cle, '+');
                Cle chiffres;
                cle_chiffres(&chiffres, s, g.debut[0], g.fin[k], international ? 0 : 2);
                for (size_t q = 0; q < chiffres.lg; q++)
                    cle_ajouter(cle, chiffres.octets[q]);
                return g.fin[k];
            }
        return 0;
    }
    /* 8 chiffres */
    for (size_t k = 0; k < g.nb; k++) {
        if (total[k] < 8)
            continue;
        if (total[k] > 8)
            return 0;
        int groupement_admis = contexte >= 0
            || (k == 0)                                                        /* 12345678 */
            || (k == 1 && g.lg[0] == 2)                                        /* 12 345678 */
            || (k == 2 && g.lg[0] == 2 && g.lg[1] == 3)                        /* 12 345 678 */
            || (k == 3 && g.lg[0] == 2 && g.lg[1] == 2 && g.lg[2] == 2);       /* 12 34 56 78 */
        if (!groupement_admis || !fin_propre(s, n, g.fin[k]))
            return 0;
        if (contexte >= 0)
            *type = (TypeJeton)contexte;
        else
            *type = premier[0] == '0' || premier[0] == '1' ? JETON_CIN : JETON_TEL;
        cle_chiffres(cle, s, g.debut[0], g.fin[k], 0);
        return g.fin[k];
    }
    return 0;
}

/* Date « 15/11/2026 », « 15.11.26 », « 2026-11-15 », « 11/2026 » ? */
static int est_date(const unsigned char *s, size_t debut, size_t fin)
{
    size_t lg[4] = { 0 };
    size_t nb = 0;
    unsigned char sep = 0;
    for (size_t k = debut; k < fin; k++) {
        if (est_chiffre(s[k])) {
            lg[nb]++;
        } else if (s[k] == '/' || s[k] == '.' || s[k] == '-') {
            if ((sep != 0 && s[k] != sep) || nb == 2 || lg[nb] == 0)
                return 0;
            sep = s[k];
            nb++;
        } else {
            return 0;
        }
    }
    nb++;
    if (nb == 3)
        return (lg[0] <= 2 && lg[1] <= 2 && (lg[2] == 2 || lg[2] == 4))
            || (lg[0] == 4 && lg[1] <= 2 && lg[2] <= 2);
    if (nb == 2)
        return lg[0] <= 2 && lg[1] == 4;
    return 0;
}

/* Numéro d'inscription en s[i] : lettres, chiffres, « - » et « / », au moins 3 chiffres, au
 * plus 32 caractères, pas une date. Renvoie la fin, 0 si rien. La lecture s'arrête au
 * 33e caractère : sans cela, chaque mot-clé d'une longue suite « matricule-matricule-… »
 * relirait toute la suite (masquage quadratique). */
static size_t lire_code(const unsigned char *s, size_t n, size_t i, Cle *cle)
{
    size_t j = i;
    while (j < n && j - i <= 32
           && (est_alnum(s[j]) || ((s[j] == '-' || s[j] == '/' || s[j] == '.')
                                   && j + 1 < n && est_alnum(s[j + 1]))))
        j++;
    if (j == i || j - i > 32 || !fin_propre(s, n, j))
        return 0;
    size_t chiffres = 0;
    for (size_t k = i; k < j; k++)
        chiffres += est_chiffre(s[k]);
    if (chiffres < 3 || est_date(s, i, j))
        return 0;
    cle->lg = 0;
    for (size_t k = i; k < j; k++)
        if (est_alnum(s[k]))
            cle_ajouter(cle, (char)(est_lettre_ascii(s[k]) && s[k] >= 'a' ? s[k] - 'a' + 'A' : s[k]));
    return j;
}

/*
 * Mot-clé en s[i] suivi de sa valeur ? *debut_valeur et la valeur de retour (sa fin) la
 * délimitent ; 0 si rien. Entre les deux, seulement des séparateurs et des mots vides.
 */
static size_t lire_valeur_mot_cle(const unsigned char *s, size_t n, size_t i, size_t *debut_valeur,
                                  TypeJeton *type, Cle *cle)
{
    char c0;
    size_t lg0;
    if (lire_unite(s, n, i, &c0, &lg0) != U_LETTRE)
        return 0;
    for (size_t m = 0; m < sizeof MOTS_CLES / sizeof MOTS_CLES[0]; m++) {
        if (MOTS_CLES[m].motcle[0] != c0)
            continue;
        size_t j = lire_mot_cle(s, n, i, MOTS_CLES[m].motcle);
        if (j == 0)
            continue;
        size_t limite = j + FENETRE_MOT_CLE;
        while (j < n && j < limite) {
            char c;
            size_t lg;
            ClasseUnite cl = lire_unite(s, n, j, &c, &lg);
            if (cl == U_SEP || cl == U_PONCT) {
                j += lg;
                continue;
            }
            if (cl != U_LETTRE && s[j] != '+')
                break;
            TypeJeton t = MOTS_CLES[m].type;
            size_t fin = 0;
            if (t == JETON_INSCRIPTION)
                fin = lire_code(s, n, j, cle);
            else if (est_chiffre(s[j]) || s[j] == '+' || s[j] == '(')
                fin = lire_numero(s, n, j, (int)t, type, cle);
            if (fin != 0) {
                if (t == JETON_INSCRIPTION)
                    *type = t;
                if (t == JETON_CIN && *type != JETON_CIN)
                    return 0;   /* un numéro international après « CIN » : on laisse la suite décider */
                *debut_valeur = j;
                return fin;
            }
            size_t vide = lire_mot_vide(s, n, j);
            if (vide == 0)
                break;
            j = vide;
        }
        return 0;   /* le mot-clé le plus long a été reconnu : pas besoin d'essayer les autres */
    }
    return 0;
}

/* --- Adresses e-mail ------------------------------------------------------------------- */

static int car_local(unsigned char c)
{
    return est_alnum(c) || c == '.' || c == '_' || c == '%' || c == '+' || c == '-';
}

/* Longueur de la lettre non ASCII (séquence UTF-8 valide) en s[i], 0 sinon. Les adresses
 * internationalisées (RFC 6531) en contiennent, dans la partie locale comme dans le domaine ;
 * la ponctuation non ASCII (« » ’) n'en fait pas partie. */
static size_t lettre_unicode(const unsigned char *s, size_t n, size_t i)
{
    if (i >= n || s[i] < 0x80)
        return 0;
    size_t lg = utf8_sequence_valide(s + i, n - i);
    if (lg == 0 || !est_car_mot(point_precedent(s, i + lg)))
        return 0;
    return lg;
}

/* Longueur du caractère de partie locale en s[i] (0 s'il n'en est pas un). */
static size_t lg_local(const unsigned char *s, size_t n, size_t i)
{
    if (i >= n)
        return 0;
    return car_local(s[i]) ? 1 : lettre_unicode(s, n, i);
}

/* Longueur du caractère d'étiquette de domaine en s[i] (0 s'il n'en est pas un). */
static size_t lg_domaine(const unsigned char *s, size_t n, size_t i)
{
    if (i >= n)
        return 0;
    return est_alnum(s[i]) || s[i] == '-' ? 1 : lettre_unicode(s, n, i);
}

/* Une partie locale peut-elle commencer en s[i] (le caractère d'avant n'en fait pas partie) ? */
static int debut_local(const unsigned char *s, size_t n, size_t i)
{
    if (lg_local(s, n, i) == 0)
        return 0;
    uint32_t avant = point_precedent(s, i);
    if (avant == 0)
        return 1;
    return avant < 0x80 ? !car_local((unsigned char)avant) : !est_car_mot(avant);
}

/* Adresse e-mail qui commence en s[i] ? Renvoie sa fin, 0 sinon. */
static size_t lire_email(const unsigned char *s, size_t n, size_t i, Cle *cle)
{
    size_t j = i, lg;
    while ((lg = lg_local(s, n, j)) != 0)
        j += lg;
    if (j == i || j >= n || s[j] != '@')
        return 0;
    size_t debut_domaine = ++j;
    size_t dernier_point = 0, etiquettes = 0;
    size_t debut_etiquette = j;
    while (j < n) {
        if ((lg = lg_domaine(s, n, j)) != 0) {
            j += lg;
        } else if (s[j] == '.' && j > debut_etiquette && lg_domaine(s, n, j + 1) != 0) {
            dernier_point = j;
            etiquettes++;
            j++;
            debut_etiquette = j;
        } else {
            break;
        }
    }
    while (j > debut_domaine && s[j - 1] == '-')
        j--;
    if (etiquettes == 0 || dernier_point < debut_domaine || j - dernier_point - 1 < 2)
        return 0;
    int lettre = 0;
    for (size_t k = dernier_point + 1; k < j; k++)
        lettre |= !est_chiffre(s[k]);
    if (!lettre)
        return 0;
    cle->lg = 0;
    for (size_t k = i; k < j; k++)
        cle_ajouter(cle, (char)minuscule(s[k]));
    return j;
}

/* --- Masquage ------------------------------------------------------------------------- */

Masquage *masquage_creer(Arene *a)
{
    Masquage *m = arene_alloc(a, sizeof *m);
    if (m == NULL)
        return NULL;
    m->arene = a;
    m->table = arene_alloc_tableau(a, TABLE_TAILLE, sizeof *m->table);
    return m->table == NULL ? NULL : m;
}

char *masquage_appliquer(Masquage *m, const char *texte)
{
    if (texte == NULL)
        texte = "";
    const unsigned char *s = (const unsigned char *)texte;
    size_t n = strlen(texte);
    Chaine sortie;
    chaine_init(&sortie);
    Cle cle;
    size_t i = 0;
    while (i < n && !sortie.echec) {
        size_t fin;
        TypeJeton type = JETON_TEL;
        unsigned char c = s[i];
        int debut = debut_de_mot(s, i);

        if (debut_local(s, n, i)
            && (fin = lire_email(s, n, i, &cle)) != 0) {
            ecrire_jeton(m, &sortie, JETON_EMAIL, cle.octets, cle.lg);
            i = fin;
            continue;
        }
        size_t debut_valeur;
        if (debut && (fin = lire_valeur_mot_cle(s, n, i, &debut_valeur, &type, &cle)) != 0) {
            chaine_ajouter(&sortie, s + i, debut_valeur - i);
            ecrire_jeton(m, &sortie, type, cle.octets, cle.lg);
            i = fin;
            continue;
        }
        int candidat = est_chiffre(c) || (c == '+' && i + 1 < n && est_chiffre(s[i + 1]))
                       || (c == '(' && i + 2 < n && s[i + 1] == '+' && est_chiffre(s[i + 2]));
        if (candidat && debut && c != '+' && c != '(' && i >= 2
            && (s[i - 1] == '.' || s[i - 1] == '/' || s[i - 1] == '-' || s[i - 1] == ','
                || s[i - 1] == ':')
            && est_chiffre(s[i - 2]))
            candidat = 0;   /* suite d'une date, d'une heure ou d'une version */
        if (candidat && debut && (fin = lire_numero(s, n, i, -1, &type, &cle)) != 0) {
            ecrire_jeton(m, &sortie, type, cle.octets, cle.lg);
            i = fin;
            continue;
        }
        chaine_ajouter_octet(&sortie, c);
        i++;
    }
    char *r = sortie.echec ? NULL : chaine_vers_arene(&sortie, m->arene);
    chaine_liberer(&sortie);
    return r;
}

size_t masquage_nb_jetons(const Masquage *m)
{
    return m->nb;
}

int masquage_signaler(const Masquage *m, ListeAlertes *alertes)
{
    if (m->sans_numero == 0)
        return SM_OK;
    return alertes_ajouter(alertes, "masquage", "jetons_limite", GRAV_BASSE,
                           "%lu valeur(s) masqu\xC3\xA9""e(s) sans num\xC3\xA9ro (plus de %d valeurs distinctes)",
                           (unsigned long)m->sans_numero, MASQUAGE_VALEURS_MAX);
}

char *masquer(Arene *a, const char *texte, size_t *nb_jetons)
{
    Masquage *m = masquage_creer(a);
    if (m == NULL)
        return NULL;
    char *r = masquage_appliquer(m, texte);
    if (nb_jetons != NULL)
        *nb_jetons = m->nb;
    return r;
}

/* Longueur du jeton qui commence en s (« [TEL_12] », « [CIN] »…), 0 si ce n'en est pas un. */
static size_t lg_jeton(const char *s)
{
    if (s[0] != '[')
        return 0;
    for (int t = 0; t < JETON_NB; t++) {
        size_t lg = strlen(NOMS_JETONS[t]);
        if (strncmp(s + 1, NOMS_JETONS[t], lg) != 0)
            continue;
        size_t k = 1 + lg;
        if (s[k] == '_') {
            size_t debut = ++k;
            while (est_chiffre((unsigned char)s[k]))
                k++;
            if (k == debut)
                continue;
        }
        if (s[k] == ']')
            return k + 1;
    }
    return 0;
}

#define JETON_LG_MAX 32   /* « [INSCRIPTION_1000] » : 18 octets */

char *masquage_extrait(Masquage *m, const char *texte, size_t nb_points_max)
{
    char *r = masquage_appliquer(m, texte);
    if (r == NULL)
        return NULL;
    size_t coupe = utf8_couper(r, nb_points_max);
    if (r[coupe] != '\0') {
        /* Jeton tranché par la coupe : on le retire en entier. */
        size_t limite = coupe > JETON_LG_MAX ? coupe - JETON_LG_MAX : 0;
        for (size_t k = coupe; k-- > limite;) {
            if (r[k] == ']')
                break;
            if (r[k] == '[') {
                size_t lg = lg_jeton(r + k);
                if (lg != 0 && k + lg > coupe)
                    coupe = k;
                break;
            }
        }
    }
    while (coupe > 0 && (r[coupe - 1] == ' ' || r[coupe - 1] == '\t' || r[coupe - 1] == '\r'
                         || r[coupe - 1] == '\n'))
        coupe--;
    r[coupe] = '\0';
    return r;
}
