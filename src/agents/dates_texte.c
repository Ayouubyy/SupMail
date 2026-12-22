/*
 * dates_texte.c — dates écrites en français dans le texte (voir dates_texte.h).
 *
 * Le texte est lu jeton par jeton (mot, nombre ou signe) directement dans la chaîne, sans
 * allocation. Chaque forme reconnue n'examine que quelques jetons à partir de la position
 * courante ; le lieu et le titre ne regardent qu'une fenêtre de FENETRE octets autour de la
 * date. Le coût reste donc linéaire en la taille du texte, même hostile.
 */
#include "agents/dates_texte.h"
#include "util/erreurs.h"
#include "util/temps.h"
#include "util/utf8.h"

#include <string.h>

#define DECALAGE_TUNIS  3600                    /* UTC+1 toute l'année */
#define MAINTENANT_MAX  INT64_C(253402300799)   /* 9999-12-31T23:59:59Z */
#define ANNEE_MIN       1970
#define ANNEE_MAX       2199
#define FENETRE         320    /* octets examinés de part et d'autre d'une date */
#define MOT_MAX         16     /* le plus long mot-clé : « amphitheatre » */
#define GARDES_MAX      128    /* jetons gardés pour un titre */
#define RETRAITS_MAX    4      /* mots de liaison retirés devant une expression ôtée */
#define COMPLETIONS_MAX 32     /* répétitions d'une date examinées pour compléter lieu et titre */
#define JETON_MAX       1024   /* octets parcourus au plus par une lecture de jeton (voir lire) */
#define BARRIERE        0x110000u   /* « signe » hors Unicode : blancs trop longs, invisible */

/* ---- Lecture en jetons ---- */

typedef enum { J_FIN, J_MOT, J_NOMBRE, J_SIGNE } TypeJeton;

typedef struct {
    TypeJeton type;
    size_t    debut, fin;     /* octets [debut, fin) dans le texte */
    int       blanc;          /* des blancs précèdent le jeton */
    int       lignes;         /* sauts de ligne dans ces blancs (plafonné à 2) */
    char      mot[MOT_MAX];   /* J_MOT : minuscules sans accents ; vide si le mot est trop long */
    int       longueur;       /* J_MOT : lettres gardées (MOT_MAX si le mot est trop long) */
    int       majuscule;      /* J_MOT : commence par une majuscule */
    long      valeur;         /* J_NOMBRE : valeur (plafonnée) */
    int       chiffres;       /* J_NOMBRE : nombre de chiffres (plafonné à 99) */
    uint32_t  signe;          /* J_SIGNE : point de code ; U+FFFD pour un octet invalide */
} Jeton;

typedef struct {
    const char *t;
    size_t      n;
} Texte;

/* Point de code en pos (pos < n) ; *lg reçoit sa longueur. Un octet invalide donne U+FFFD. */
static uint32_t point_code(const Texte *x, size_t pos, size_t *lg)
{
    const unsigned char *s = (const unsigned char *)x->t + pos;
    size_t l = utf8_sequence_valide(s, x->n - pos);
    *lg = l == 0 ? 1 : l;
    switch (l) {
    case 1:
        return s[0];
    case 2:
        return ((uint32_t)(s[0] & 0x1F) << 6) | (s[1] & 0x3F);
    case 3:
        return ((uint32_t)(s[0] & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (s[2] & 0x3F);
    case 4:
        return ((uint32_t)(s[0] & 0x07) << 18) | ((uint32_t)(s[1] & 0x3F) << 12)
             | ((uint32_t)(s[2] & 0x3F) << 6) | (s[3] & 0x3F);
    default:
        return 0xFFFD;
    }
}

static int est_blanc(uint32_t c)
{
    return c == ' ' || (c >= 0x09 && c <= 0x0D) || c == 0xA0 || (c >= 0x2000 && c <= 0x200B)
        || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000 || c == 0xFEFF;
}

/* U+00C0 à U+00FF sans accent ; '~' : lettre sans équivalent ; '_' : pas une lettre (× et ÷). */
static const char LATIN1[] = "aaaaaa~ceeeeiiiidnooooo_ouuuuy~~aaaaaa~ceeeeiiiidnooooo_ouuuuy~y";

/* Lettre → minuscule ASCII sans accent ('~' si elle n'en a pas) ; 1 pour un accent combinant
 * (une lettre qui n'écrit rien) ; 0 si ce n'est pas une lettre. */
static int replier(uint32_t c)
{
    if (c >= 'a' && c <= 'z')
        return (int)c;
    if (c >= 'A' && c <= 'Z')
        return (int)(c - 'A' + 'a');
    if (c >= 0xC0 && c <= 0xFF)
        return LATIN1[c - 0xC0] == '_' ? 0 : LATIN1[c - 0xC0];
    if ((c >= 0x100 && c <= 0x24F) || (c >= 0x1E00 && c <= 0x1EFF))
        return '~';
    if (c >= 0x300 && c <= 0x36F)
        return 1;
    return 0;
}

/* Le caractère qui se termine juste avant pos (pos > 0) est-il une lettre ? */
static int lettre_avant(const Texte *x, size_t pos)
{
    size_t p = pos - 1, lg;
    while (p > 0 && pos - p < 4 && ((unsigned char)x->t[p] & 0xC0) == 0x80)
        p--;
    uint32_t c = point_code(x, p, &lg);
    return p + lg == pos && replier(c) != 0;
}

/* Lit le jeton qui commence après les blancs à partir de pos. Une lecture parcourt au plus
 * JETON_MAX octets : un mot ou un nombre plus long est découpé en morceaux, dont les suivants
 * (collés à une lettre ou à un chiffre) ne valent rien (mot vide, nombre de 99 chiffres) ; une
 * suite de blancs plus longue rend une BARRIERE. Chaque regard en avant coûte donc O(JETON_MAX),
 * même devant un mot de 25 Mo. */
static void lire(const Texte *x, size_t pos, Jeton *j)
{
    memset(j, 0, sizeof *j);
    size_t lg, depart = pos;
    while (pos < x->n) {
        uint32_t c = point_code(x, pos, &lg);
        if (!est_blanc(c))
            break;
        if (pos - depart >= JETON_MAX) {
            j->type = J_SIGNE;
            j->signe = BARRIERE;
            j->debut = pos;
            j->fin = pos + lg;
            return;
        }
        j->blanc = 1;
        if (c == '\n' && j->lignes < 2)
            j->lignes++;
        pos += lg;
    }
    j->debut = j->fin = pos;
    if (pos >= x->n) {
        j->type = J_FIN;
        return;
    }
    size_t debut = pos;
    uint32_t c = point_code(x, pos, &lg);
    if (c >= '0' && c <= '9') {
        j->type = J_NOMBRE;
        while (pos < x->n && pos - debut < JETON_MAX && x->t[pos] >= '0' && x->t[pos] <= '9') {
            if (j->valeur < 1000000)
                j->valeur = j->valeur * 10 + (x->t[pos] - '0');
            if (j->chiffres < 99)
                j->chiffres++;
            pos++;
        }
        if (debut > 0 && x->t[debut - 1] >= '0' && x->t[debut - 1] <= '9') {   /* morceau suivant */
            j->valeur = 1000000;
            j->chiffres = 99;
        }
    } else if (replier(c) != 0) {
        j->type = J_MOT;
        j->majuscule = (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7);
        size_t n = 0;
        int trop_long = debut > 0 && !j->blanc && lettre_avant(x, debut);   /* morceau suivant */
        if (trop_long)
            j->majuscule = 0;
        while (pos < x->n && pos - debut < JETON_MAX) {
            int r = replier(point_code(x, pos, &lg));
            if (r == 0)
                break;
            if (r > 1) {
                if (n + 1 < MOT_MAX)
                    j->mot[n++] = (char)r;
                else
                    trop_long = 1;
            }
            pos += lg;
        }
        j->mot[trop_long ? 0 : n] = '\0';
        j->longueur = trop_long ? MOT_MAX : (int)n;
    } else {
        j->type = J_SIGNE;
        j->signe = c;
        pos += lg;
    }
    j->fin = pos;
}

/* Jeton suivant à l'intérieur d'une expression : une ligne vide y met fin. */
static void suivant(const Texte *x, const Jeton *j, Jeton *k)
{
    lire(x, j->fin, k);
    if (k->lignes >= 2)
        k->type = J_FIN;
}

static int dans(const char *mot, const char *const *liste)
{
    for (; *liste != NULL; liste++)
        if (strcmp(mot, *liste) == 0)
            return 1;
    return 0;
}

static int est_mot(const Jeton *j, const char *m)
{
    return j->type == J_MOT && strcmp(j->mot, m) == 0;
}

static int est_mot_de(const Jeton *j, const char *const *liste)
{
    return j->type == J_MOT && j->mot[0] != '\0' && dans(j->mot, liste);
}

static int est_signe(const Jeton *j, uint32_t c)
{
    return j->type == J_SIGNE && j->signe == c;
}

static int est_apostrophe(const Jeton *j)
{
    return j->type == J_SIGNE && (j->signe == '\'' || j->signe == 0x2019 || j->signe == 0x02BC);
}

static int est_tiret(const Jeton *j)
{
    return j->type == J_SIGNE
        && (j->signe == '-' || (j->signe >= 0x2010 && j->signe <= 0x2015) || j->signe == 0x2212);
}

/* Caractère qui ne doit jamais finir dans un titre ou un lieu (contrôle, octet invalide,
 * marque bidirectionnelle, caractère invisible). */
static int invisible(const Jeton *j)
{
    if (j->type != J_SIGNE)
        return 0;
    uint32_t c = j->signe;
    return c < 0x20 || (c >= 0x7F && c <= 0x9F) || c == 0xAD || c == 0xFFFD || c == BARRIERE
        || c == 0x061C || c == 0x180E || c == 0x200E || c == 0x200F || (c >= 0x202A && c <= 0x202E)
        || (c >= 0x2060 && c <= 0x2069) || (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0xFFF9 && c <= 0xFFFB)
        || (c >= 0xE0000 && c <= 0xE007F);
}

/* ---- Calendrier ---- */

typedef struct {
    const char *mot;
    int         valeur;
    int         abrege;
} Entree;

static const Entree MOIS[] = {
    { "janvier", 1, 0 },   { "janv", 1, 1 },  { "jan", 1, 1 },      { "fevrier", 2, 0 },
    { "fevr", 2, 1 },      { "fev", 2, 1 },   { "mars", 3, 0 },     { "avril", 4, 0 },
    { "avr", 4, 1 },       { "mai", 5, 0 },   { "juin", 6, 0 },     { "juillet", 7, 0 },
    { "juil", 7, 1 },      { "aout", 8, 0 },  { "septembre", 9, 0 }, { "sept", 9, 1 },
    { "sep", 9, 1 },       { "octobre", 10, 0 }, { "oct", 10, 1 },  { "novembre", 11, 0 },
    { "nov", 11, 1 },      { "decembre", 12, 0 }, { "dec", 12, 1 }, { NULL, 0, 0 },
};

/* Lundi = 0. Les abréviations ne valent que devant une date (« la mer », « ce jeu »). */
static const Entree JOURS[] = {
    { "lundi", 0, 0 },    { "lun", 0, 1 }, { "mardi", 1, 0 },    { "mar", 1, 1 },
    { "mercredi", 2, 0 }, { "mer", 2, 1 }, { "jeudi", 3, 0 },    { "jeu", 3, 1 },
    { "vendredi", 4, 0 }, { "ven", 4, 1 }, { "samedi", 5, 0 },   { "sam", 5, 1 },
    { "dimanche", 6, 0 }, { "dim", 6, 1 }, { NULL, 0, 0 },
};

static int chercher(const Entree *t, const Jeton *j, int *valeur, int *abrege)
{
    if (j->type != J_MOT || j->mot[0] == '\0')
        return 0;
    for (; t->mot != NULL; t++)
        if (strcmp(j->mot, t->mot) == 0) {
            *valeur = t->valeur;
            *abrege = t->abrege;
            return 1;
        }
    return 0;
}

static int jour_semaine(int64_t jour)
{
    return (int)((jour % 7 + 7 + 3) % 7);   /* le 1970-01-01 était un jeudi */
}

/* Année (grégorienne) du jour donné, en jours depuis 1970-01-01 (jour ≥ -1). */
static int annee_du_jour(int64_t jour)
{
    int a = (int)(ANNEE_MIN + jour / 366);
    while (temps_jours_depuis_epoque(a + 1, 1, 1) <= jour)
        a++;
    return a;
}

/* Jour (depuis 1970-01-01) de jour/mois/annee ; sans année, la première date valide à partir de
 * la veille d'aujourd'hui. -1 si la date n'existe pas. */
static int64_t jour_deduit(int jour, int mois, int annee, int64_t aujourdhui)
{
    if (annee != 0)
        return temps_date_valide(annee, mois, jour) ? temps_jours_depuis_epoque(annee, mois, jour) : -1;
    int a0 = annee_du_jour(aujourdhui - 1);
    for (int a = a0; a <= a0 + 8; a++)
        if (temps_date_valide(a, mois, jour)) {
            int64_t j = temps_jours_depuis_epoque(a, mois, jour);
            if (j >= aujourdhui - 1)
                return j;
        }
    return -1;
}

/* ---- Dates ---- */

typedef struct {
    int jour, mois, annee;   /* annee = 0 : à déduire */
    int deux_chiffres;       /* forme numérique écrite « 05/12 » (pas une fraction « 3/4 ») */
} Jma;

typedef struct {
    int64_t jour;        /* jour à Tunis, en jours depuis 1970-01-01 */
    int64_t jour_fin;    /* dernier jour d'une plage « du … au … », -1 sinon */
    size_t  debut, fin;  /* étendue dans le texte */
    Jeton   dernier;     /* dernier jeton de la date */
    int     faible;      /* « 3/4 » ou « de demain » : gardée seulement si une heure suit */
    int     ancienne;    /* le 16 de « reporté du 16 au 18 décembre » (le 18 est lu ensuite) */
    int     au_lieu;     /* après « au lieu » : « le 18 décembre au lieu du 16 décembre » */
} DateLue;

/* Mots qui annoncent une date numérique sans article : « avant 5/12 ». */
static const char *const CONTEXTE[] = {
    "avant", "apres", "pour", "des", "depuis", "limite", "date", NULL,
};

/* Le nombre j prolonge-t-il ce qui le précède (« v1.2 », « x1/12 », « exemple.tn/15/12 ») ? */
static int colle_a_gauche(const Jeton *j, const Jeton *prec)
{
    if (j->blanc || prec->type == J_FIN)
        return 0;
    if (prec->type != J_SIGNE)
        return 1;
    uint32_t s = prec->signe;
    return s == '/' || s == '.' || s == ',' || s == '-' || s == '+' || s == '_' || s == '#'
        || s == '@' || s == '=' || s == '&' || s == '\\' || s == '%';
}

/* Le jeton c, collé derrière un nombre, le prolonge-t-il (« 1/2/3 », « 15/11x », « 1/2,5 ») ? */
static int colle_a_droite(const Texte *x, const Jeton *c)
{
    if (c->blanc || c->type == J_FIN)
        return 0;
    if (c->type == J_NOMBRE || c->type == J_MOT || est_signe(c, '/'))
        return 1;
    if (est_signe(c, '.') || est_signe(c, ',') || est_signe(c, ':') || est_tiret(c)) {
        Jeton e;
        suivant(x, c, &e);
        return e.type == J_NOMBRE && !e.blanc;
    }
    return 0;
}

/* Après une abréviation, consomme le point collé : « déc. ». d : dernier jeton lu, c : suivant. */
static void point_abreviation(const Texte *x, Jeton *d, Jeton *c)
{
    if (est_signe(c, '.') && !c->blanc) {
        *d = *c;
        suivant(x, d, c);
    }
}

/* « 15 novembre (2026) », « 1er déc. », « 15/11(/2026) », « 15/11/26 », « 15-11-2026 »,
 * « 15.11.2026 » à partir du jeton du jour. Renvoie 1 (mois en lettres), 2 (forme numérique)
 * ou 0 ; *dernier reçoit le dernier jeton de la date. */
static int lire_jma(const Texte *x, const Jeton *j, Jma *r, Jeton *dernier)
{
    if (j->type != J_NOMBRE || j->chiffres > 2 || j->valeur < 1 || j->valeur > 31)
        return 0;
    memset(r, 0, sizeof *r);
    r->jour = (int)j->valeur;
    Jeton d = *j, c;
    suivant(x, &d, &c);
    int ordinal = 0, abrege;
    if (r->jour == 1 && est_mot(&c, "er") && !c.blanc) {
        ordinal = 1;
        d = c;
        suivant(x, &d, &c);
    }
    if (chercher(MOIS, &c, &r->mois, &abrege)) {
        d = c;
        suivant(x, &d, &c);
        if (abrege)
            point_abreviation(x, &d, &c);
        if (c.type == J_NOMBRE && c.blanc && c.chiffres == 4) {
            if (c.valeur < ANNEE_MIN || c.valeur > ANNEE_MAX)
                return 0;   /* « le 15 novembre 1815 » : une année, mais hors bornes */
            r->annee = (int)c.valeur;
            d = c;
        }
        *dernier = d;
        return 1;
    }
    if (ordinal || c.blanc || !(est_signe(&c, '/') || est_signe(&c, '-') || est_signe(&c, '.')))
        return 0;
    uint32_t sep = c.signe;
    Jeton m;
    suivant(x, &c, &m);
    if (m.type != J_NOMBRE || m.blanc || m.chiffres > 2 || m.valeur < 1 || m.valeur > 12)
        return 0;
    r->mois = (int)m.valeur;
    r->deux_chiffres = j->chiffres == 2 && m.chiffres == 2;
    d = m;
    suivant(x, &d, &c);
    if (est_signe(&c, sep) && !c.blanc) {
        Jeton a;
        suivant(x, &c, &a);
        if (a.type != J_NOMBRE || a.blanc || !(a.chiffres == 4 || (a.chiffres == 2 && sep == '/')))
            return 0;
        long annee = a.chiffres == 2 ? 2000 + a.valeur : a.valeur;
        if (annee < ANNEE_MIN || annee > ANNEE_MAX)
            return 0;
        r->annee = (int)annee;
        d = a;
        suivant(x, &d, &c);
    } else if (sep != '/') {
        return 0;   /* « 3-4 », « 3.12 » : il faut l'année */
    }
    if (colle_a_droite(x, &c))
        return 0;
    *dernier = d;
    return 2;
}

/* « 2026-12-15 » à partir du jeton de l'année. */
static int lire_iso(const Texte *x, const Jeton *j, Jma *r, Jeton *dernier)
{
    if (j->type != J_NOMBRE || j->chiffres != 4 || j->valeur < ANNEE_MIN || j->valeur > ANNEE_MAX)
        return 0;
    Jeton t1, m, t2, jr, c;
    suivant(x, j, &t1);
    if (!est_signe(&t1, '-') || t1.blanc)
        return 0;
    suivant(x, &t1, &m);
    if (m.type != J_NOMBRE || m.blanc || m.chiffres != 2 || m.valeur < 1 || m.valeur > 12)
        return 0;
    suivant(x, &m, &t2);
    if (!est_signe(&t2, '-') || t2.blanc)
        return 0;
    suivant(x, &t2, &jr);
    if (jr.type != J_NOMBRE || jr.blanc || jr.chiffres != 2 || jr.valeur < 1 || jr.valeur > 31)
        return 0;
    suivant(x, &jr, &c);
    if (colle_a_droite(x, &c))
        return 0;
    r->jour = (int)jr.valeur;
    r->mois = (int)m.valeur;
    r->annee = (int)j->valeur;
    r->deux_chiffres = 1;
    *dernier = jr;
    return 2;
}

/* « du a au b » : b est complet, a reprend le mois et l'année de b s'ils manquent. */
static int plage(const Jma *a, const Jma *b, int64_t aujourdhui, DateLue *r)
{
    int64_t fin = jour_deduit(b->jour, b->mois, b->annee, aujourdhui);
    if (fin < 0)
        return 0;
    int mois = a->mois != 0 ? a->mois : b->mois;
    int annee = a->annee;
    if (annee == 0) {
        annee = annee_du_jour(fin);
        if (mois > b->mois)
            annee--;   /* « du 28 décembre au 3 janvier » */
    }
    if (!temps_date_valide(annee, mois, a->jour))
        return 0;
    int64_t debut = temps_jours_depuis_epoque(annee, mois, a->jour);
    if (debut < 0 || debut > fin || fin - debut > 366)
        return 0;
    r->jour = debut;
    r->jour_fin = fin;
    return 1;
}

/* ---- Reports : « L'examen du 16 décembre est reporté au 18 » ---- */

/* Sens de la nouvelle date : plus tard, plus tôt (« avancé »), au plus près (« décalé »). */
enum { REPORT_AUCUN, REPORT_APRES, REPORT_AVANT, REPORT_PROCHE };

static const char *const REPORTS_APRES[] = {
    "report", "reports", "reporte", "reportee", "reportes", "reportees", "repousse", "repoussee",
    "repousses", "repoussees", NULL,
};
static const char *const REPORTS_AVANT[] = { "avance", "avancee", "avances", "avancees", NULL };
static const char *const REPORTS_PROCHE[] = {
    "decale", "decalee", "decales", "decalees", "deplace", "deplacee", "deplaces", "deplacees",
    "reprogramme", "reprogrammee", "reprogrammes", "reprogrammees", NULL,
};

/* j est-il un mot de report ? Pas après « se », « en » ni une apostrophe (« l'équipe se
 * déplace », « en avance », « à l'avance »). */
static int sens_report(const Jeton *j, const Jeton *prec)
{
    if (est_mot(prec, "se") || est_mot(prec, "en") || est_apostrophe(prec))
        return REPORT_AUCUN;
    return est_mot_de(j, REPORTS_APRES) ? REPORT_APRES : est_mot_de(j, REPORTS_AVANT) ? REPORT_AVANT
         : est_mot_de(j, REPORTS_PROCHE) ? REPORT_PROCHE : REPORT_AUCUN;
}

/* Un mot de report n'est un report que comme verbe (« est reporté », « a été avancé », « sera de
 * nouveau décalé ») ou nom (« report du », « report au ») ; pas « le groupe avancé », « horaires
 * décalés ». */
static const char *const AUXILIAIRES[] = {
    "est", "sont", "sera", "seront", "serait", "seraient", "ete", "etait", "etaient", "etre", "soit",
    "soient", "fut", NULL,
};
static const char *const NOMS_REPORT[] = { "report", "reports", NULL };
/* Négations (« n'est pas reporté », « sans report », « aucun report ») ; « n' » à part. */
static const char *const NEGATIONS[] = { "ne", "pas", "sans", "aucun", "aucune", "non", "jamais", NULL };
/* Mots qui ouvrent une autre proposition : « …, mais le TP est reporté ». */
static const char *const RUPTURES[] = { "mais", "tandis", "cependant", "toutefois", NULL };
/* Après une virgule, « et » ou « ou » : un autre sujet (« …, et les soutenances auront lieu »). */
static const char *const SUJETS[] = {
    "le", "la", "les", "l", "un", "une", "des", "ce", "cet", "cette", "ces", "c", "celle", "celui",
    "celles", "ceux", "son", "sa", "ses", "leur", "leurs", "notre", "nos", "votre", "vos", "mon", "ma",
    "mes", "il", "elle", "ils", "elles", "on", "nous", "vous", "je", "j", "et", "ou", NULL,
};

/* Jour du mois (0 ou 13 : débordement sur l'année voisine) ; -1 s'il n'existe pas. */
static int64_t jour_du_mois(int annee, int mois, int jour)
{
    if (mois < 1) {
        mois = 12;
        annee--;
    } else if (mois > 12) {
        mois = 1;
        annee++;
    }
    if (annee < ANNEE_MIN || annee > ANNEE_MAX || !temps_date_valide(annee, mois, jour))
        return -1;
    return temps_jours_depuis_epoque(annee, mois, jour);
}

/* Nouvelle date d'un report écrite sans mois (« reporté au 18 ») : dans le mois de l'ancienne
 * date (le jour ancien) ou le suivant pour un report, ou le précédent pour « avancé », ou la plus
 * proche des deux ; -1 si ce jour n'existe pas (« du 30 novembre reporté au 31 »). */
static int64_t jour_du_report(int64_t ancien, int jour, int sens)
{
    int annee = annee_du_jour(ancien), mois = 12;
    while (mois > 1 && temps_jours_depuis_epoque(annee, mois, 1) > ancien)
        mois--;
    int64_t quantieme = ancien - temps_jours_depuis_epoque(annee, mois, 1) + 1;
    int64_t apres = jour_du_mois(annee, jour >= quantieme ? mois : mois + 1, jour);
    int64_t avant = jour_du_mois(annee, jour <= quantieme ? mois : mois - 1, jour);
    if (sens == REPORT_APRES)
        return apres;
    if (sens == REPORT_AVANT || apres < 0 || (avant >= 0 && ancien - avant < apres - ancien))
        return avant;
    return apres;
}

/* Mots après un jour seul qui n'en font pas une date : « reporté au 18 heures ». */
static const char *const UNITES[] = {
    "h", "heure", "heures", "min", "minute", "minutes", "jour", "jours", "semaine", "semaines",
    "mois", "an", "ans", NULL,
};

/* « au 18 », « au vendredi 18 », « au 1er » juste après un mot de report (prec[0]) : le jour seul
 * de la nouvelle date. *sens : celui du report ; *dernier : dernier jeton lu. Pas « au 2e
 * semestre », « au 18 heures ». */
static int lire_jour_reporte(const Texte *x, const Jeton *j, const Jeton prec[2], int *jour,
                             int *sens, Jeton *dernier)
{
    *sens = sens_report(&prec[0], &prec[1]);
    if (*sens == REPORT_AUCUN || !est_mot(j, "au"))
        return 0;
    Jeton d = *j, c, k;
    int js, abrege;
    suivant(x, &d, &c);
    if (chercher(JOURS, &c, &js, &abrege)) {
        d = c;
        suivant(x, &d, &c);
        if (abrege)
            point_abreviation(x, &d, &c);
    }
    if (c.type != J_NOMBRE || c.chiffres > 2 || c.valeur < 1 || c.valeur > 31)
        return 0;
    *dernier = c;
    suivant(x, &c, &k);
    if (c.valeur == 1 && est_mot(&k, "er") && !k.blanc) {
        *dernier = k;
        suivant(x, dernier, &k);
    }
    if (k.type == J_NOMBRE || est_mot_de(&k, UNITES))
        return 0;
    if (!k.blanc && k.type != J_FIN && !est_signe(&k, ',') && !est_signe(&k, '.') && !est_signe(&k, ';')
        && !est_signe(&k, '!') && !est_signe(&k, '?') && !est_signe(&k, ')'))
        return 0;
    *jour = (int)c.valeur;
    return 1;
}

/* Mots devant « de demain » qui en font une date : « à partir de demain », « à compter de
 * demain », « le TP de demain », « l'examen de demain ». */
static const char *const AVANT_DE_DEMAIN[] = {
    "partir", "compter", "cours", "td", "tp", "ds", "seance", "seances", "examen", "examens",
    "controle", "test", "reunion", "soutenance", "soutenances", "rattrapage", "conference",
    "atelier", "formation", "presentation", "oral", "epreuve", NULL,
};

/* « demain », « après-demain », « aujourd'hui » au jeton j. */
static int lire_relatif(const Texte *x, const Jeton *j, const Jeton prec[2], int64_t aujourdhui,
                        DateLue *r)
{
    Jeton d = *j;
    int delta;
    if (est_mot(j, "demain")) {
        delta = 1;
        /* « les métiers de demain » : il faudra une heure (« la réunion de demain à 10h »). */
        r->faible = est_mot(&prec[0], "de") && !est_mot_de(&prec[1], AVANT_DE_DEMAIN);
    } else if (est_mot(j, "aujourdhui")) {
        delta = 0;
    } else if (est_mot(j, "aujourd")) {
        Jeton a;
        suivant(x, j, &a);
        if (!est_apostrophe(&a) || a.blanc)
            return 0;
        suivant(x, &a, &d);
        if (!est_mot(&d, "hui") || d.blanc)
            return 0;
        delta = 0;
    } else if (est_mot(j, "apres")) {
        Jeton t;
        suivant(x, j, &t);
        if (est_tiret(&t))
            suivant(x, &t, &d);
        else
            d = t;
        if (!est_mot(&d, "demain"))
            return 0;
        delta = 2;
    } else {
        return 0;
    }
    r->jour = aujourdhui + delta;
    r->dernier = d;
    r->fin = d.fin;
    return 1;
}

/* Une date qui commence au jeton j ; prec : les deux jetons qui le précèdent. */
static int lire_date(const Texte *x, const Jeton *j, const Jeton prec[2], int64_t aujourdhui,
                     DateLue *r)
{
    memset(r, 0, sizeof *r);
    r->jour_fin = -1;
    r->debut = j->debut;
    r->au_lieu = est_mot(&prec[0], "lieu") && est_mot(&prec[1], "au");
    if (lire_relatif(x, j, prec, aujourdhui, r))
        return 1;

    Jeton c = *j, d;
    int article = 0, du = 0, ce = 0, contexte, js, abrege;
    if (est_mot(&c, "le") || est_mot(&c, "du") || est_mot(&c, "au")) {
        article = 1;
        du = est_mot(&c, "du");
        d = c;
        suivant(x, &d, &c);
    } else if (est_mot(&c, "ce")) {
        ce = 1;
        d = c;
        suivant(x, &d, &c);
    }
    /* « avant 5/12 », « Date limite : 5/12 » (pas « Score : 3/4 ») */
    contexte = article || est_mot_de(&prec[0], CONTEXTE)
            || (est_signe(&prec[0], ':') && est_mot_de(&prec[1], CONTEXTE));

    /* Jour de la semaine : devant une date, ou « mardi prochain », « ce vendredi ». */
    int64_t repli = -1;
    Jeton repli_dernier;
    int semaine = chercher(JOURS, &c, &js, &abrege);
    if (ce && (!semaine || abrege))
        return 0;
    if (semaine) {
        d = c;
        suivant(x, &d, &c);
        if (abrege) {
            point_abreviation(x, &d, &c);
        } else if (est_mot(&c, "prochain")) {
            int delta = (js - jour_semaine(aujourdhui) + 7) % 7;
            r->jour = aujourdhui + (delta == 0 ? 7 : delta);
            r->dernier = c;
            r->fin = c.fin;
            return 1;
        }
        if (ce) {
            repli = aujourdhui + (js - jour_semaine(aujourdhui) + 7) % 7;   /* aujourd'hui compris */
            repli_dernier = d;
        }
        if (est_signe(&c, ',')) {
            d = c;
            suivant(x, &d, &c);
        }
        article = contexte = 1;
    }

    Jma a, b;
    Jeton fin1, fin2;
    int forme = 0;
    if (c.type == J_NOMBRE && (article || !colle_a_gauche(&c, &prec[0]))) {
        forme = lire_jma(x, &c, &a, &fin1);
        if (forme == 0)
            forme = lire_iso(x, &c, &a, &fin1);
    }

    if (du && c.type == J_NOMBRE) {
        /* « du 3 au 5 décembre », « du 28 novembre au 3 décembre », « du 3/12 au 5/12 » */
        Jeton au, fin_a;   /* fin_a : dernier jeton du premier jour */
        if (forme != 0) {
            fin_a = fin1;
            suivant(x, &fin1, &au);
        } else {
            memset(&a, 0, sizeof a);
            a.jour = c.chiffres <= 2 ? (int)c.valeur : 0;
            fin_a = c;
            suivant(x, &fin_a, &au);
            if (a.jour == 1 && est_mot(&au, "er") && !au.blanc) {
                fin_a = au;
                suivant(x, &fin_a, &au);
            }
        }
        if (a.jour >= 1 && a.jour <= 31 && est_mot(&au, "au")) {
            Jeton e, s;
            suivant(x, &au, &e);
            if (chercher(JOURS, &e, &js, &abrege)) {   /* « du lundi 7 au vendredi 11 décembre » */
                s = e;
                suivant(x, &s, &e);
                if (abrege)
                    point_abreviation(x, &s, &e);
            }
            if (lire_jma(x, &e, &b, &fin2) && plage(&a, &b, aujourdhui, r)) {
                int sens = sens_report(&prec[0], &prec[1]);
                if ((sens == REPORT_APRES || sens == REPORT_PROCHE) && r->jour_fin > r->jour
                    && (est_mot_de(&prec[1], AUXILIAIRES) || est_mot_de(&prec[0], NOMS_REPORT))) {
                    /* « est reporté du 16 au 18 décembre », « report du 16 au 18 » : le 16, ancienne
                       date ; « au 18 décembre » est lu ensuite comme une date. « avancé du 14 au
                       18 » irait à rebours, « niveau avancé du 14 au 18 » est une plage. */
                    r->jour_fin = -1;
                    r->ancienne = 1;
                    r->dernier = fin_a;
                    r->fin = fin_a.fin;
                    return 1;
                }
                r->dernier = fin2;
                r->fin = fin2.fin;
                return 1;
            }
        }
    }

    if (forme == 0 && c.type == J_NOMBRE && c.chiffres <= 2 && c.valeur >= 1 && c.valeur <= 31
        && (article || !colle_a_gauche(&c, &prec[0]))) {
        /* « les 12-13 décembre », « 3–4 décembre » : tiret collé, mois en lettres après le second
           jour (« 3-4 » seul ou « 3 - 4 décembre » ne sont pas des plages). */
        Jeton t, e;
        suivant(x, &c, &t);
        if (est_tiret(&t) && !t.blanc) {
            suivant(x, &t, &e);
            memset(&a, 0, sizeof a);
            a.jour = (int)c.valeur;
            if (!e.blanc && lire_jma(x, &e, &b, &fin2) == 1 && plage(&a, &b, aujourdhui, r)) {
                r->dernier = fin2;
                r->fin = fin2.fin;
                return 1;
            }
        }
    }

    if (forme != 0) {
        r->jour = jour_deduit(a.jour, a.mois, a.annee, aujourdhui);
        if (r->jour >= 0) {
            r->faible = forme == 2 && a.annee == 0 && !a.deux_chiffres && !contexte;
            r->dernier = fin1;
            r->fin = fin1.fin;
            return 1;
        }
    }
    if (repli < 0)
        return 0;
    r->jour = repli;
    r->dernier = repli_dernier;
    r->fin = repli_dernier.fin;
    return 1;
}

/* ---- Heures ---- */

typedef struct {
    int    debut_min, fin_min;   /* minutes depuis minuit ; fin_min = -1 sans fin */
    size_t debut, fin;           /* étendue dans le texte, mot d'introduction compris */
    Jeton  dernier;
} Horaire;

/* « 9h », « 9h30 », « 9 h 30 », « 9 heures », « 14:30 » au jeton j. Avec nu = 1, un nombre seul
 * est aussi accepté (début de « de 8 à 10h ») et *forme vaut alors 0. */
static int lire_heure(const Texte *x, const Jeton *j, int nu, int *minutes, int *forme, Jeton *dernier)
{
    if (j->type != J_NOMBRE || j->chiffres > 2 || j->valeur > 23)
        return 0;
    int h = (int)j->valeur, m = 0;
    Jeton d = *j, c;
    suivant(x, &d, &c);
    *forme = 1;
    if (est_mot(&c, "h") || est_mot(&c, "heure") || est_mot(&c, "heures")) {
        d = c;
        suivant(x, &d, &c);
        if (c.type == J_NOMBRE && c.lignes == 0) {   /* pas « à 14h\n30 minutes par binôme » */
            if (c.chiffres == 2 && c.valeur <= 59) {
                m = (int)c.valeur;
                d = c;
            } else if (!c.blanc) {
                return 0;   /* « 9h5 », « 9h60 », « 9h300 » */
            }
        }
    } else if (est_signe(&c, ':') && !c.blanc) {
        Jeton e;
        suivant(x, &c, &e);
        if (e.type != J_NOMBRE || e.blanc || e.chiffres != 2 || e.valeur > 59)
            return 0;
        m = (int)e.valeur;
        d = e;
    } else if (nu) {
        *forme = 0;
    } else {
        return 0;
    }
    *minutes = h * 60 + m;
    *dernier = d;
    return 1;
}

/* Heure ou plage horaire au jeton j (une virgule devant est sautée) : « à 9h », « dès 8h »,
 * « à partir de 8h », « jusqu'à 23h59 », « à midi », « de 10h à 12h », « 14h-16h »,
 * « entre 14h et 16h », « de 8 à 10h ». */
static int lire_horaire(const Texte *x, const Jeton *j, Horaire *r)
{
    Jeton c = *j, d;
    if (est_signe(&c, ',')) {
        d = c;
        suivant(x, &d, &c);
    }
    memset(r, 0, sizeof *r);
    r->debut = c.debut;
    r->fin_min = -1;
    int intro = 0, entre = 0, nu = 0;   /* nu : « de » ou « entre », un nombre seul peut suivre */
    if (est_mot(&c, "a")) {
        Jeton e, f;
        suivant(x, &c, &e);
        d = c;
        if (est_mot(&e, "partir")) {
            suivant(x, &e, &f);
            if (!est_mot(&f, "de"))
                return 0;
            d = f;
        }
        intro = 1;
        suivant(x, &d, &c);
    } else if (est_mot(&c, "vers") || est_mot(&c, "des") || est_mot(&c, "avant") || est_mot(&c, "de")
               || est_mot(&c, "entre")) {
        intro = 1;
        entre = est_mot(&c, "entre");
        nu = entre || est_mot(&c, "de");
        d = c;
        suivant(x, &d, &c);
    } else if (est_mot(&c, "jusqu")) {
        Jeton e, f;
        suivant(x, &c, &e);
        if (!est_apostrophe(&e))
            return 0;
        suivant(x, &e, &f);
        if (!est_mot(&f, "a"))
            return 0;
        intro = 1;
        d = f;
        suivant(x, &d, &c);
    }
    if (intro && est_mot(&c, "midi")) {
        r->debut_min = 12 * 60;
        r->dernier = c;
        r->fin = c.fin;
        return 1;
    }

    /* Sans « de » ni « entre » devant, un nombre seul n'est pas une heure : « salle 2 à 14h »,
       « Groupe 2 à 10h » ne sont pas des plages de 2h à 14h. */
    int t1, t2, forme1, forme2;
    Jeton fin1, fin2, s;
    if (!lire_heure(x, &c, nu, &t1, &forme1, &fin1))
        return 0;
    suivant(x, &fin1, &s);
    if (est_tiret(&s) || est_mot(&s, "a") || (entre && est_mot(&s, "et"))) {
        Jeton h2;
        suivant(x, &s, &h2);
        if (lire_heure(x, &h2, 0, &t2, &forme2, &fin2)) {
            fin1 = fin2;
            if (t2 > t1)
                r->fin_min = t2;   /* « de 16h à 14h » : la fin est ignorée */
        } else if (!forme1) {
            return 0;
        }
    } else if (!forme1) {
        return 0;
    }
    r->debut_min = t1;
    r->dernier = fin1;
    r->fin = fin1.fin;
    return 1;
}

/* ---- Lieux ---- */

typedef struct {
    size_t debut, fin;
} Etendue;

static const char *const LIEUX[] = {
    "salle", "salles", "amphi", "amphis", "amphitheatre", "amphitheatres", "labo", "labos",
    "laboratoire", "laboratoires", "bloc", "blocs", NULL,
};

/* Identifiant de lieu à partir du jeton c, sur la même ligne : jetons collés, avec « - », « . »
 * ou « _ » entre deux (« B12 », « 2-B »). *chiffre : il contient un chiffre. 0 si c ne convient pas. */
static int lire_identifiant(const Texte *x, const Jeton *c, int *chiffre, Jeton *dernier)
{
    if ((c->type != J_NOMBRE && c->type != J_MOT) || c->lignes > 0)
        return 0;
    Jeton d = *c, e, f;
    *chiffre = c->type == J_NOMBRE;
    for (int i = 0; i < 8; i++) {
        suivant(x, &d, &e);
        if (e.blanc || e.type == J_FIN)
            break;
        if (e.type == J_NOMBRE || e.type == J_MOT) {
            *chiffre |= e.type == J_NOMBRE;
            d = e;
            continue;
        }
        if (!(est_tiret(&e) || est_signe(&e, '.') || est_signe(&e, '_')))
            break;
        suivant(x, &e, &f);
        if (f.blanc || (f.type != J_NOMBRE && f.type != J_MOT))
            break;
        *chiffre |= f.type == J_NOMBRE;
        d = f;
    }
    *dernier = d;
    return 1;
}

/* Lieu au jeton j : « salle B12 », « amphi A », « salle n°3 », « labo 2-B », « salles B12, B13 et
 * B14 ». L'identifiant contient un chiffre ou commence par une majuscule (pas « salle
 * informatique ») ; dans une liste, il contient un chiffre ou c'est une seule majuscule, et ce
 * n'est ni une heure ni une date (« salle 12, 14h-16h »). */
static int lire_lieu(const Texte *x, const Jeton *j, size_t *fin)
{
    if (!est_mot_de(j, LIEUX))
        return 0;
    Jeton d = *j, c, e;
    suivant(x, &d, &c);
    if (est_mot(&c, "n")) {
        suivant(x, &c, &e);
        if ((est_signe(&e, 0xB0) || est_signe(&e, 0xBA)) && !e.blanc) {   /* n° */
            d = e;
            suivant(x, &d, &c);
        }
    } else if (est_mot(&c, "no") || est_mot(&c, "num") || est_mot(&c, "numero")) {
        suivant(x, &c, &e);
        if (e.type == J_NOMBRE) {
            d = c;
            c = e;
        }
    }
    int chiffre, minutes, forme;
    Jeton inutile;
    Jma jma;
    if (!lire_identifiant(x, &c, &chiffre, &d) || !(chiffre || (c.type == J_MOT && c.majuscule)))
        return 0;
    if (!chiffre) {
        /* « labo Réseaux 2 », « amphi Kateb 1 » : le numéro qui suit un nom. */
        suivant(x, &d, &e);
        if (e.type == J_NOMBRE && e.chiffres <= 3 && e.lignes == 0
            && !lire_heure(x, &e, 0, &minutes, &forme, &inutile) && !lire_jma(x, &e, &jma, &inutile))
            lire_identifiant(x, &e, &chiffre, &d);
    }
    for (int i = 0; i < 4; i++) {
        Jeton s, fin_e;
        suivant(x, &d, &s);
        if (!(est_signe(&s, ',') || est_signe(&s, '/') || est_mot(&s, "et")))
            break;
        suivant(x, &s, &e);
        if (!lire_identifiant(x, &e, &chiffre, &fin_e)
            || !(chiffre || (e.type == J_MOT && e.majuscule && e.longueur == 1 && fin_e.fin == e.fin))
            || lire_heure(x, &e, 0, &minutes, &forme, &inutile) || lire_jma(x, &e, &jma, &inutile)
            || lire_iso(x, &e, &jma, &inutile))
            break;
        d = fin_e;
    }
    *fin = d.fin;
    return 1;
}

/* Mots qui introduisent un lieu entre une date et son heure (« en », « au », « à l' », « dans la »). */
static const char *const AVANT_LIEU[] = { "en", "au", "a", "l", "dans", "la", NULL };

/* L'heure qui suit la date (dont le dernier jeton est dernier), éventuellement après un lieu :
 * « le 3 décembre à 9h », « le 3 décembre en amphi A à 9h », « le 3 décembre, amphi A, 9h »,
 * « le 3 décembre : 9h-11h », « jeudi 10 décembre - 14h », « demain matin à 9h »,
 * « le 4 décembre après-midi, 14h-16h ». */
static int heure_apres(const Texte *x, const Jeton *dernier, Horaire *h)
{
    Jeton k;
    suivant(x, dernier, &k);
    if (est_mot(&k, "matin") || est_mot(&k, "soir")) {
        suivant(x, &k, &k);
    } else if (est_mot(&k, "apres")) {
        Jeton t, m;
        suivant(x, &k, &t);
        if (est_tiret(&t))
            suivant(x, &t, &m);
        else
            m = t;
        if (est_mot(&m, "midi"))
            suivant(x, &m, &k);
    }
    if (est_signe(&k, ',') || est_signe(&k, ':') || est_tiret(&k))
        suivant(x, &k, &k);
    if (lire_horaire(x, &k, h))
        return 1;
    for (int i = 0; i < 3 && (est_mot_de(&k, AVANT_LIEU) || est_apostrophe(&k)); i++)
        suivant(x, &k, &k);
    size_t f;
    if (!lire_lieu(x, &k, &f))
        return 0;
    Jeton apres_lieu = k;
    apres_lieu.fin = f;
    suivant(x, &apres_lieu, &k);
    return lire_horaire(x, &k, h);
}

static const char *const LIAISONS_LIEU[] = { "du", "de", "au", "en", NULL };

/* Lieu dans [debut, fin) : le premier trouvé, ou le dernier si dernier = 1. Deux lieux qui se
 * suivent (« salle 12 du bloc B », « bloc B, salle 12 ») n'en font qu'un. */
static int chercher_lieu(const Texte *x, size_t debut, size_t fin, int dernier, Etendue *lieu)
{
    int trouve = 0;
    Jeton j;
    lire(x, debut, &j);
    while (j.type != J_FIN && j.fin <= fin) {
        size_t f, f2;
        if (lire_lieu(x, &j, &f) && f <= fin) {
            lieu->debut = j.debut;
            lieu->fin = f;
            trouve = 1;
            Jeton k;
            lire(x, f, &k);
            if (est_signe(&k, ',') || est_tiret(&k) || est_mot_de(&k, LIAISONS_LIEU))
                lire(x, k.fin, &k);
            if (k.type != J_FIN && k.lignes == 0 && lire_lieu(x, &k, &f2) && f2 <= fin)
                lieu->fin = f2;
            if (!dernier)
                return 1;
            lire(x, lieu->fin, &j);
            continue;
        }
        lire(x, j.fin, &j);
    }
    return trouve;
}

/* ---- Phrase et titre ---- */

/* Le caractère en i termine-t-il une phrase ? Un point seulement s'il est suivi d'un blanc puis
 * d'une majuscule, d'un chiffre, d'un saut de ligne ou de la fin (pas « déc. à 9h »). */
static int fin_de_phrase(const Texte *x, size_t i)
{
    unsigned char c = (unsigned char)x->t[i];
    if (c == '\n' || c == '\r' || c == '!' || c == '?' || c == ';' || c == '|')
        return 1;
    if (c != '.')
        return 0;
    size_t k = i + 1;
    if (k >= x->n)
        return 1;
    if (x->t[k] != ' ' && x->t[k] != '\t' && x->t[k] != '\n' && x->t[k] != '\r')
        return 0;
    while (k < x->n && k < i + 16 && (x->t[k] == ' ' || x->t[k] == '\t'))
        k++;
    if (k >= x->n)
        return 1;
    unsigned char s = (unsigned char)x->t[k];
    unsigned char s2 = k + 1 < x->n ? (unsigned char)x->t[k + 1] : 0;
    return s == '\n' || s == '\r' || (s >= 'A' && s <= 'Z') || (s >= '0' && s <= '9')
        || (s == 0xC3 && s2 >= 0x80 && s2 <= 0x9E) || s == '-' || s == '*' || s == '>';
}

static size_t debut_phrase(const Texte *x, size_t pos)
{
    size_t borne = pos > FENETRE ? pos - FENETRE : 0;
    for (size_t i = pos; i > borne; i--)
        if (fin_de_phrase(x, i - 1))
            return i;
    if (borne == 0)
        return 0;
    /* Fenêtre atteinte au milieu d'une phrase : partir d'un blanc, pas du milieu d'un mot. */
    for (size_t i = borne; i < pos; i++)
        if (x->t[i] == ' ' || x->t[i] == '\t')
            return i + 1;
    return pos;
}

static size_t fin_phrase(const Texte *x, size_t pos)
{
    size_t borne = x->n - pos > FENETRE ? pos + FENETRE : x->n;
    for (size_t i = pos; i < borne; i++)
        if (fin_de_phrase(x, i))
            return i;
    return borne;
}

/* Mots de liaison : retirés devant une expression ôtée et en fin de titre. */
static const char *const LIAISONS[] = {
    "a", "au", "aux", "le", "la", "les", "l", "du", "de", "des", "d", "en", "dans", "avant",
    "apres", "pour", "depuis", "jusqu", "partir", "compter", "ce", "cet", "cette", "et", "ou",
    "entre", "vers", "par", "sur", "ici", NULL,
};

/* Mots qui ne font pas un titre à eux seuls. */
static const char *const VIDES[] = {
    "bonjour", "bonsoir", "salut", "rappel", "attention", "important", "urgent", "info", "infos",
    "information", "nb", "ps", "date", "dates", "limite", "heure", "heures", "horaire", "horaires",
    "lieu",
    "merci", "cordialement", "svp", "objet", "re", "tr", "fwd", "puis", "mais", "donc",
    "prochain", "demain", "aujourd", "hui", NULL,
};

static const char *const DEBUTS_RETIRES[] = { "et", "ou", "puis", "mais", "donc", NULL };

static int retirable(const Jeton *j)
{
    return est_mot_de(j, LIAISONS) || est_apostrophe(j) || est_signe(j, ',');
}

static int ouvrant(const Jeton *j)
{
    return j->type == J_SIGNE && (j->signe == '(' || j->signe == '[' || j->signe == 0xAB
                                  || j->signe == '"' || j->signe == 0x201C);
}

static int fermant(const Jeton *j)
{
    return j->type == J_SIGNE && (j->signe == ')' || j->signe == ']' || j->signe == 0xBB
                                  || j->signe == '"' || j->signe == 0x201D);
}

/* « ( ) », « [ ] », « « » » vides après le retrait de ce qu'ils entouraient. */
static int paire_vide(const Jeton *a, const Jeton *b)
{
    return (est_signe(a, '(') && est_signe(b, ')')) || (est_signe(a, '[') && est_signe(b, ']'))
        || (est_signe(a, 0xAB) && est_signe(b, 0xBB)) || (est_signe(a, 0x201C) && est_signe(b, 0x201D));
}

/* Signe qui se colle au mot précédent, même après un retrait. */
static int colle_au_precedent(const Jeton *j)
{
    return est_signe(j, ',') || est_signe(j, '.') || est_signe(j, ')') || est_signe(j, ']');
}

static int utile(const Jeton *j)
{
    int v, ab;
    return j->type == J_MOT && j->longueur >= 2 && !dans(j->mot, LIAISONS) && !dans(j->mot, VIDES)
        && !chercher(MOIS, j, &v, &ab) && !chercher(JOURS, j, &v, &ab);
}

/* Ajoute le texte du jeton (précédé d'une espace si demandé) s'il tient en entier ; un premier
 * jeton trop long est coupé sur une frontière de caractère. Renvoie 0 quand la sortie est pleine. */
static int ajouter(char *s, size_t cap, size_t *lg, const Texte *x, const Jeton *j, int espace)
{
    size_t n = j->fin - j->debut;
    size_t e = espace && *lg > 0;
    if (*lg + e + n < cap) {
        if (e)
            s[(*lg)++] = ' ';
        memcpy(s + *lg, x->t + j->debut, n);
        *lg += n;
        s[*lg] = '\0';
        return 1;
    }
    if (*lg == 0) {
        size_t k = 0;
        while (k < n) {
            size_t l = utf8_sequence_valide((const unsigned char *)x->t + j->debut + k, n - k);
            if (l == 0 || k + l >= cap)
                break;
            k += l;
        }
        memcpy(s, x->t + j->debut, k);
        s[k] = '\0';
        *lg = k;
    }
    return 0;
}

/* Fin de l'expression (date et son heure, heure, lieu) qui commence au jeton j, 0 sinon. */
static size_t expression(const Texte *x, const Jeton *j, const Jeton prec[2], int64_t aujourdhui)
{
    DateLue d;
    Horaire h;
    size_t f;
    int jour, sens;
    if (lire_date(x, j, prec, aujourdhui, &d))
        return heure_apres(x, &d.dernier, &h) ? h.fin : d.fin;
    if (lire_jour_reporte(x, j, prec, &jour, &sens, &d.dernier))   /* « reporté au 18 » */
        return heure_apres(x, &d.dernier, &h) ? h.fin : d.dernier.fin;
    if (lire_horaire(x, j, &h))
        return h.fin;
    if (lire_lieu(x, j, &f))
        return f;
    return 0;
}

/* Titre : la phrase [debut, fin) sans ses dates, heures et lieux, ni les mots de liaison qui les
 * introduisent ; vide s'il n'y reste aucun mot utile. */
static void construire_titre(const Texte *x, size_t debut, size_t fin, int64_t aujourdhui,
                             char *titre, size_t cap)
{
    Jeton gardes[GARDES_MAX];
    size_t nb = 0;
    int separe = 0;            /* quelque chose a été ôté depuis le dernier jeton gardé */
    size_t ote_jusqua = debut;
    Jeton prec[2], j;
    memset(prec, 0, sizeof prec);
    titre[0] = '\0';
    lire(x, debut, &j);
    while (j.type != J_FIN && j.fin <= fin) {
        size_t f;
        if (j.debut < ote_jusqua) {
            /* dans une expression déjà ôtée */
        } else if ((f = expression(x, &j, prec, aujourdhui)) != 0) {
            for (int k = 0; k < RETRAITS_MAX && nb > 0 && retirable(&gardes[nb - 1]); k++)
                nb--;
            ote_jusqua = f;
            separe = 1;
        } else if (invisible(&j)) {
            separe = 1;
        } else if (est_signe(&j, ',') && (nb == 0 || gardes[nb - 1].type == J_SIGNE)) {
            /* virgule orpheline */
        } else if (nb < GARDES_MAX) {
            gardes[nb] = j;
            gardes[nb].blanc = j.blanc || (separe && !colle_au_precedent(&j));   /* espace avant */
            nb++;
            separe = 0;
        }
        prec[1] = prec[0];
        prec[0] = j;
        lire(x, j.fin, &j);
    }

    /* Bords : liaisons et ponctuation en fin, ponctuation et « et, puis… » en tête, paires vides. */
    size_t a = 0;
    for (int change = 1; change;) {
        change = 0;
        while (nb > a && (retirable(&gardes[nb - 1])
                          || (gardes[nb - 1].type == J_SIGNE && !fermant(&gardes[nb - 1])))) {
            nb--;
            change = 1;
        }
        while (a < nb && ((gardes[a].type == J_SIGNE && !ouvrant(&gardes[a]))
                          || est_mot_de(&gardes[a], DEBUTS_RETIRES))) {
            a++;
            change = 1;
        }
        for (size_t i = a; i + 1 < nb; i++)
            if (paire_vide(&gardes[i], &gardes[i + 1])) {
                memmove(&gardes[i], &gardes[i + 2], (nb - i - 2) * sizeof gardes[0]);
                nb -= 2;
                change = 1;
                break;
            }
    }

    int garde = 0;
    for (size_t i = a; i < nb && !garde; i++)
        garde = utile(&gardes[i]);
    if (!garde)
        return;
    size_t lg = 0;
    for (size_t i = a; i < nb; i++)
        if (!ajouter(titre, cap, &lg, x, &gardes[i], gardes[i].blanc))
            break;
}

static void copier_lieu(const Texte *x, const Etendue *e, char *lieu, size_t cap)
{
    size_t lg = 0;
    Jeton j;
    lieu[0] = '\0';
    lire(x, e->debut, &j);
    while (j.type != J_FIN && j.fin <= e->fin) {
        if (!invisible(&j) && !ajouter(lieu, cap, &lg, x, &j, j.blanc))
            break;
        lire(x, j.fin, &j);
    }
}

/* ---- Texte cité (réponse, transfert) ---- */

#define ATTRIBUTION_MAX 512   /* octets examinés pour une ligne « Le … a écrit : » */

/* Position du saut de ligne qui termine la ligne contenant pos, ou fin du texte. */
static size_t fin_ligne(const Texte *x, size_t pos)
{
    const char *p = memchr(x->t + pos, '\n', x->n - pos);
    return p == NULL ? x->n : (size_t)(p - x->t);
}

/* Jeton suivant s'il est sur la même ligne (0 sinon). */
static int sur_la_ligne(const Texte *x, const Jeton *j, Jeton *k)
{
    lire(x, j->fin, k);
    return k->type != J_FIN && k->lignes == 0;
}

typedef enum { E_AUCUNE, E_AUTRE, E_DE, E_DATE, E_ENVOYE } Etiquette;

typedef struct {
    const char *mot, *suite;   /* suite : second mot (« Pièces jointes »), NULL s'il n'y en a pas */
    Etiquette   genre;
} Entete;

static const Entete ENTETES[] = {
    { "de", NULL, E_DE },             { "from", NULL, E_DE },          { "envoye", NULL, E_ENVOYE },
    { "sent", NULL, E_ENVOYE },       { "date", NULL, E_DATE },        { "a", NULL, E_AUTRE },
    { "to", NULL, E_AUTRE },          { "pour", NULL, E_AUTRE },       { "cc", NULL, E_AUTRE },
    { "cci", NULL, E_AUTRE },         { "bcc", NULL, E_AUTRE },        { "objet", NULL, E_AUTRE },
    { "subject", NULL, E_AUTRE },     { "sujet", NULL, E_AUTRE },      { "importance", NULL, E_AUTRE },
    { "attachments", NULL, E_AUTRE }, { "pieces", "jointes", E_AUTRE }, { "piece", "jointe", E_AUTRE },
    { "copie", "a", E_AUTRE },        { "repondre", "a", E_AUTRE },    { "reply", "to", E_AUTRE },
    { NULL, NULL, E_AUCUNE },
};

/* Étiquette d'en-tête qui ouvre la ligne dont j est le premier jeton : « De : », « Envoyé : »,
 * « *Date:* » (gras d'un transfert Gmail converti en texte), « Pièces jointes : », « Reply-To: ». */
static Etiquette etiquette(const Texte *x, const Jeton *j)
{
    Jeton k = *j;
    for (int i = 0; i < 2 && est_signe(&k, '*'); i++)
        if (!sur_la_ligne(x, &k, &k))
            return E_AUCUNE;
    if (k.type != J_MOT || k.mot[0] == '\0')
        return E_AUCUNE;
    const Entete *e = ENTETES;
    while (e->mot != NULL && strcmp(e->mot, k.mot) != 0)
        e++;
    if (e->mot == NULL)
        return E_AUCUNE;
    if (e->suite != NULL) {
        if (!sur_la_ligne(x, &k, &k) || (est_tiret(&k) && !sur_la_ligne(x, &k, &k))
            || !est_mot(&k, e->suite))
            return E_AUCUNE;
    }
    if (!sur_la_ligne(x, &k, &k) || (est_signe(&k, '*') && !sur_la_ligne(x, &k, &k)))
        return E_AUCUNE;
    return est_signe(&k, ':') ? e->genre : E_AUCUNE;
}

/* La ligne de j contient-elle une heure d'envoi « 09:15 » (dans ses FENETRE premiers octets) ? */
static int heure_envoi(const Texte *x, const Jeton *j)
{
    Jeton k = *j, s, m;
    while (k.debut - j->debut < FENETRE) {
        if (!sur_la_ligne(x, &k, &s))
            return 0;
        if (k.type == J_NOMBRE && est_signe(&s, ':') && !s.blanc && sur_la_ligne(x, &s, &m)
            && m.type == J_NOMBRE && !m.blanc && m.chiffres == 2)
            return 1;
        k = s;
    }
    return 0;
}

/* Suite de lignes consécutives à étiquette qui commence à la ligne de j ; *fin reçoit la fin de sa
 * dernière ligne (j->debut si la ligne n'a pas d'étiquette). C'est l'en-tête d'un message cité si
 * elle contient « Envoyé : » (« Sent: »), ou à la fois « De : » (« From: ») et une ligne « Date : »
 * avec une heure d'envoi (« 09:15 ») : un « De : 8h à 10h », un « Objet : … » suivi de « Date : … »
 * ou une note de service « De : Direction … Date : 15/12/2026 » restent lus. */
static int bloc_entetes(const Texte *x, const Jeton *j, size_t *fin)
{
    int de = 0, date = 0, envoye = 0;
    Jeton k = *j;
    *fin = j->debut;
    for (;;) {
        Etiquette e = etiquette(x, &k);
        if (e == E_AUCUNE)
            break;
        de |= e == E_DE;
        date |= e == E_DATE && heure_envoi(x, &k);
        envoye |= e == E_ENVOYE;
        *fin = fin_ligne(x, k.debut);
        lire(x, *fin, &k);
        if (k.type == J_FIN || k.lignes != 1)   /* fin du texte ou ligne vide */
            break;
    }
    return envoye || (de && date);
}

/* Ligne d'attribution d'une réponse : « Le jeu. 3 déc. 2026 à 09:15, Prof <p@supcom.tn> a
 * écrit : », « On Thu, Dec 3, 2026 at 9:15 AM Prof <p@supcom.tn> wrote: ». Elle commence par
 * « Le » ou « On », contient un nombre et se termine par « a écrit : » ou « wrote: » ; elle peut
 * être coupée en deux lignes (pas après une fin de phrase). Renvoie la fin de sa dernière ligne,
 * 0 si la ligne de j n'en est pas une. */
static size_t attribution(const Texte *x, const Jeton *j)
{
    if (!est_mot(j, "le") && !est_mot(j, "on"))
        return 0;
    Jeton a, b, k = *j, s;   /* a, b : les deux jetons qui précèdent k */
    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);
    int nombre = 0, coupee = 0;
    for (;;) {
        lire(x, k.fin, &s);
        nombre |= k.type == J_NOMBRE;
        if (s.type == J_FIN || s.lignes > 0) {   /* k termine une ligne */
            if (est_signe(&k, ':') && nombre
                && ((est_mot(&b, "a") && est_mot(&a, "ecrit")) || est_mot(&a, "wrote")))
                return fin_ligne(x, k.fin);
            if (s.type == J_FIN || s.lignes > 1 || coupee || est_signe(&k, '.') || est_signe(&k, ':')
                || est_signe(&k, '!') || est_signe(&k, '?') || est_signe(&k, ';'))
                return 0;
            coupee = 1;
        }
        if (s.debut - j->debut > ATTRIBUTION_MAX)
            return 0;
        b = a;
        a = k;
        k = s;
    }
}

/* La ligne dont j est le premier jeton appartient-elle à un message cité : ligne « > … »,
 * attribution « Le … a écrit : », bloc d'en-têtes « De : … Envoyé : … » ? *saut reçoit alors la
 * fin de la partie citée. *examinee : fin de la dernière suite de lignes à étiquette déjà
 * examinée, pour ne pas la relire à chacune de ses lignes. */
static int ligne_citee(const Texte *x, const Jeton *j, size_t *examinee, size_t *saut)
{
    if (est_signe(j, '>')) {
        *saut = fin_ligne(x, j->fin);
        return 1;
    }
    size_t f = attribution(x, j);
    if (f != 0) {
        *saut = f;
        return 1;
    }
    if (j->debut < *examinee)
        return 0;
    if (!bloc_entetes(x, j, examinee))
        return 0;
    *saut = *examinee;
    return 1;
}

/* ---- Extraction ---- */

typedef struct {
    const Texte *x;
    int64_t      aujourdhui;
    DateTexte   *out;
    size_t      *nb;
    int          completions;   /* répétitions déjà examinées pour compléter lieu et titre */
    size_t       occ;           /* entrée de la dernière date lue (SIZE_MAX : aucune) */
    size_t       occ_pos, occ_fin;   /* étendue de cette date dans le texte (heure comprise) */
    int64_t      occ_jour;      /* son jour à Tunis */
} Sortie;

/* [a, b) tient-il dans une phrase (et dans FENETRE octets) ? */
static int meme_phrase(const Texte *x, size_t a, size_t b)
{
    if (b < a || b - a > FENETRE)
        return 0;
    for (size_t i = a; i < b; i++)
        if (fin_de_phrase(x, i))
            return 0;
    return 1;
}

/* [a, b) (b - a ≤ FENETRE), entre une date et la suivante, en fait-il un report de la première ?
 * Il y faut un mot de report employé comme verbe (un auxiliaire au plus deux mots avant lui) ou
 * suivi de « au » (« DS du 16 reporté au 18 », « report au 18 »), ou le nom suivi de « du » ; et
 * aucune négation (« n'est pas reporté », « sans report ») ni autre proposition (« mais », « tandis
 * que », une virgule, « et » ou « ou » suivis d'un sujet : « …, et les soutenances »). Dans le
 * doute, rien : mieux vaut l'ancienne date en trop que la nouvelle perdue. */
static int report_entre(const Texte *x, size_t a, size_t b)
{
    Jeton prec, j, k;
    int trouve = 0, depuis_aux = 3;   /* mots lus depuis le dernier auxiliaire (3 : trop loin) */
    memset(&prec, 0, sizeof prec);
    lire(x, a, &j);
    while (j.type != J_FIN && j.fin <= b) {
        if (est_mot_de(&j, NEGATIONS) || (est_apostrophe(&j) && est_mot(&prec, "n"))
            || est_mot_de(&j, RUPTURES)
            || ((est_signe(&prec, ',') || est_mot(&prec, "et") || est_mot(&prec, "ou"))
                && est_mot_de(&j, SUJETS)))
            return 0;
        if (!trouve && sens_report(&j, &prec) != REPORT_AUCUN) {
            lire(x, j.fin, &k);
            trouve = depuis_aux < 3 || est_mot(&k, "au") || (est_mot_de(&j, NOMS_REPORT) && est_mot(&k, "du"));
        }
        if (est_mot_de(&j, AUXILIAIRES))
            depuis_aux = 0;
        else if (j.type == J_MOT && depuis_aux < 3)
            depuis_aux++;
        prec = j;
        lire(x, j.fin, &j);
    }
    return trouve;
}

/* « reporté au 18 » : la nouvelle date d'un report, écrite sans mois, après une date de la même
 * phrase (la dernière lue) dont elle prend le mois ; pas « n'est pas reporté au 18 »
 * (report_entre). */
static int date_reportee(const Sortie *s, const Jeton *j, const Jeton prec[2], DateLue *r)
{
    int jour, sens;
    Jeton dernier;
    if (s->occ >= *s->nb || !lire_jour_reporte(s->x, j, prec, &jour, &sens, &dernier)
        || !meme_phrase(s->x, s->occ_fin, j->debut) || !report_entre(s->x, s->occ_fin, j->debut))
        return 0;
    memset(r, 0, sizeof *r);
    r->jour = jour_du_report(s->occ_jour, jour, sens);
    r->jour_fin = -1;
    r->debut = j->debut;
    r->fin = dernier.fin;
    r->dernier = dernier;
    return r->jour >= 0;
}

/* Champs « Heure : … » et « Lieu : … » des deux lignes qui suivent une ligne « Date : … »
 * (formulaire d'annonce : « Date : 15/12/2026\nHeure : 10h00\nLieu : Amphi A »), sans ligne vide.
 * pos : fin de la date (ou de son heure) ; la fin d'une ligne n'est cherchée que sur FENETRE
 * octets. h vaut NULL si l'heure est déjà connue ; *heure et *a_lieu disent ce qui a été trouvé. */
static void champs_suivants(const Texte *x, size_t pos, Horaire *h, int *heure, Etendue *lieu,
                            int *a_lieu)
{
    for (int i = 0; i < 2; i++) {
        size_t reste = x->n - pos;
        const char *nl = memchr(x->t + pos, '\n', reste < FENETRE ? reste : FENETRE);
        if (nl == NULL)
            return;
        Jeton k, e, v;
        lire(x, (size_t)(nl - x->t), &k);
        if (k.type == J_FIN || k.lignes != 1)
            return;
        if (sur_la_ligne(x, &k, &e) && est_signe(&e, ':') && sur_la_ligne(x, &e, &v)) {
            if (h != NULL && !*heure && est_mot(&k, "heure")) {
                *heure = lire_horaire(x, &v, h);
            } else if (!*a_lieu && est_mot(&k, "lieu") && lire_lieu(x, &v, &lieu->fin)) {
                lieu->debut = v.debut;
                *a_lieu = 1;
            }
        }
        pos = k.debut;
    }
}

/* Ajoute la date d (heure h ou NULL). Le lieu est cherché dans la phrase de la date ; à défaut,
 * champ_lieu (ligne « Lieu : » d'un formulaire) s'il n'est pas NULL. */
static void emettre(Sortie *s, const DateLue *d, const Horaire *h, const Etendue *champ_lieu)
{
    DateTexte e;
    memset(&e, 0, sizeof e);
    int64_t minuit = d->jour * 86400 - DECALAGE_TUNIS;
    if (d->jour_fin >= 0) {
        e.journee = 1;
        e.debut = minuit;
        e.fin = (d->jour_fin + 1) * 86400 - DECALAGE_TUNIS;
    } else if (h != NULL) {
        e.heure_connue = 1;
        e.debut = minuit + (int64_t)h->debut_min * 60;
        if (h->fin_min > h->debut_min)
            e.fin = minuit + (int64_t)h->fin_min * 60;
    } else {
        e.journee = 1;
        e.debut = minuit;
    }
    e.pos = d->debut;
    size_t a = d->debut, b = d->fin;
    if (h != NULL) {
        if (h->debut < a)
            a = h->debut;
        if (h->fin > b)
            b = h->fin;
    }
    /* Ancienne date d'un report : le 16 de « reporté du 16 au 18 », ou de « le 18 au lieu du 16 »
       (la nouvelle date est la précédente, dans la même phrase). */
    int precedente = s->occ < *s->nb && meme_phrase(s->x, s->occ_fin, a);
    e.reportee = d->ancienne || (d->au_lieu && precedente);

    /* Une date répétée complète la première ; au-delà de quelques répétitions, rien à gagner. Une
       date reportée ne se confond avec aucune autre : la même date, ailleurs, peut être un autre
       rendez-vous, qui reste actif. */
    DateTexte *deja = NULL;
    for (size_t i = 0; i < *s->nb && deja == NULL && !e.reportee; i++)
        if (!s->out[i].reportee && s->out[i].debut == e.debut && s->out[i].fin == e.fin
            && s->out[i].heure_connue == e.heure_connue)
            deja = &s->out[i];
    size_t indice = deja != NULL ? (size_t)(deja - s->out) : *s->nb;
    /* « L'examen du 16 décembre est reporté au 18 » : la date lue juste avant, dans la même phrase
       et avant un mot de report, devient l'ancienne date ; seulement si elle a créé son entrée (une
       répétition d'une date antérieure servirait aussi à un autre rendez-vous). */
    if (precedente && !e.reportee && indice != s->occ && s->out[s->occ].pos == s->occ_pos
        && report_entre(s->x, s->occ_fin, a))
        s->out[s->occ].reportee = 1;
    s->occ = indice;
    s->occ_pos = d->debut;
    s->occ_fin = b;
    s->occ_jour = d->jour;
    if (deja != NULL) {
        if ((deja->lieu[0] != '\0' && deja->titre[0] != '\0') || s->completions >= COMPLETIONS_MAX)
            return;
        s->completions++;
    }

    size_t pd = debut_phrase(s->x, a), pf = fin_phrase(s->x, b);
    /* Le lieu peut se trouver entre la date et son heure : on le cherche dès la fin de la date. */
    Etendue lieu;
    if (chercher_lieu(s->x, d->fin, pf, 0, &lieu) || chercher_lieu(s->x, pd, a, 1, &lieu))
        copier_lieu(s->x, &lieu, e.lieu, sizeof e.lieu);
    else if (champ_lieu != NULL)
        copier_lieu(s->x, champ_lieu, e.lieu, sizeof e.lieu);
    construire_titre(s->x, pd, pf, s->aujourdhui, e.titre, sizeof e.titre);

    if (deja == NULL) {
        s->out[(*s->nb)++] = e;
        return;
    }
    if (deja->lieu[0] == '\0')
        memcpy(deja->lieu, e.lieu, sizeof deja->lieu);
    if (deja->titre[0] == '\0')
        memcpy(deja->titre, e.titre, sizeof deja->titre);
}

int dates_texte_extraire(const char *texte, int64_t maintenant, DateTexte *out, size_t max,
                         size_t *nb)
{
    if (nb != NULL)
        *nb = 0;
    if (texte == NULL || nb == NULL || (out == NULL && max > 0) || maintenant < 0
        || maintenant > MAINTENANT_MAX)
        return SM_ERR_ARGUMENT;

    Texte x = { texte, strlen(texte) };
    Sortie s = { &x, (maintenant + DECALAGE_TUNIS) / 86400, out, nb, 0, SIZE_MAX, 0, 0, 0 };
    Jeton prec[2], j;
    size_t examinee = 0, saut, ligne = 0;   /* ligne : premier jeton de la ligne courante */
    int attente = 0;   /* un saut de ligne a été lu dans des blancs coupés par une BARRIERE */
    memset(prec, 0, sizeof prec);
    lire(&x, 0, &j);
    while (j.type != J_FIN && *nb < max) {
        /* Début de ligne (prec[0] n'est vide qu'au premier jeton et après une partie citée) : le
           message cité est sauté. Aucune expression ne lit « > » ni une étiquette suivie de « : »,
           donc aucune ne commence avant et ne déborde dans une ligne citée. */
        int debut_ligne = j.lignes > 0 || prec[0].type == J_FIN || attente;
        attente = debut_ligne && est_signe(&j, BARRIERE);
        if (debut_ligne && !attente && ligne_citee(&x, &j, &examinee, &saut)) {
            memset(prec, 0, sizeof prec);
            lire(&x, saut, &j);
            continue;
        }
        if (debut_ligne && !attente)
            ligne = j.debut;
        DateLue d;
        Horaire h, h2;
        const Jeton *dernier = NULL;   /* dernier jeton de l'expression retenue */
        if (lire_date(&x, &j, prec, s.aujourdhui, &d) || date_reportee(&s, &j, prec, &d)) {
            int heure = heure_apres(&x, &d.dernier, &h);
            if (heure || !d.faible) {
                /* « Date : 15/12/2026 » en tête de ligne : « Heure : » et « Lieu : » peuvent suivre
                   sur les lignes d'après. Leur heure ne déplace pas la lecture (dernier reste la
                   date) ni la phrase du titre (h2 couvre la date). */
                Etendue lieu;
                int champ_heure = 0, champ_lieu = 0;
                if (d.jour_fin < 0 && est_signe(&prec[0], ':') && est_mot(&prec[1], "date")
                    && prec[1].debut == ligne)
                    champs_suivants(&x, heure ? h.fin : d.fin, heure ? NULL : &h2, &champ_heure, &lieu,
                                    &champ_lieu);
                if (champ_heure) {
                    h2.debut = d.debut;
                    h2.fin = d.fin;
                }
                emettre(&s, &d, heure ? &h : champ_heure ? &h2 : NULL, champ_lieu ? &lieu : NULL);
                dernier = heure ? &h.dernier : &d.dernier;
            }
        } else if (lire_horaire(&x, &j, &h)) {
            /* L'heure avant la date : « à 14h le 15 novembre », « 10h, le 4 décembre », sur la
               même ligne (« Horaires : 8h30-17h » en tête d'un e-mail n'est l'heure d'aucune date
               des lignes suivantes). Une heure écrite après une date (« lundi 7 décembre :
               9h-11h, mardi 8 ») a déjà été prise par heure_apres et n'arrive pas ici. */
            Jeton avant[2], k;
            avant[0] = h.dernier;
            memset(&avant[1], 0, sizeof avant[1]);
            suivant(&x, &h.dernier, &k);
            int lignes = k.lignes;
            if (est_signe(&k, ',')) {
                avant[0] = k;
                suivant(&x, &avant[0], &k);
                lignes += k.lignes;
            }
            if (k.type != J_FIN && lignes == 0 && lire_date(&x, &k, avant, s.aujourdhui, &d)) {
                if (heure_apres(&x, &d.dernier, &h2)) {
                    emettre(&s, &d, &h2, NULL);
                    dernier = &h2.dernier;
                } else {
                    emettre(&s, &d, &h, NULL);
                    dernier = &d.dernier;
                }
            }
        }
        if (dernier != NULL) {
            prec[0] = *dernier;
            memset(&prec[1], 0, sizeof prec[1]);
            lire(&x, prec[0].fin, &j);
        } else {
            prec[1] = prec[0];
            prec[0] = j;
            lire(&x, j.fin, &j);
        }
    }
    return SM_OK;
}
