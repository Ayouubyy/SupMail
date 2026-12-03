/* ics.c — invitations iCalendar (.ics, RFC 5545), lues à la main (voir ics.h). */
#include "agents/ics.h"

#include "util/erreurs.h"
#include "util/sha256.h"
#include "util/temps.h"
#include "util/utf8.h"

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define JOUR          ((int64_t)86400)
#define NOM_MAX       64   /* octets gardés du nom d'un composant, pour reconnaître son END */
#define ANNEES_RETOUR 2    /* années examinées avant la première (RRULE) : les règles des fuseaux
                              se déclenchent chaque année ; 2 suffit pour franchir un UNTIL */

/* Un instant tel qu'écrit dans le fichier, avant sa conversion en UTC. */
typedef struct {
    int         valide;
    int         date_seule;      /* AAAAMMJJ */
    int         utc;             /* suffixe Z */
    int         annee, mois, jour, h, mi, s;
    const char *tzid;            /* paramètre TZID (copie dans l'arène), NULL si absent */
    size_t      l_tzid;
} Horodatage;

/* RRULE d'une observance : seule la forme annuelle est comprise. */
typedef struct {
    int      utilisable;
    unsigned mois;               /* BYMONTH : bit m pour le mois m ; 0 : mois du DTSTART */
    uint32_t jours_pos;          /* BYMONTHDAY : bit k pour k (1 à 31) */
    uint32_t jours_neg;          /*              bit k pour -k */
    int      a_jours_sem;        /* BYDAY présent */
    unsigned jours_sem[7];       /* par jour (0 = dimanche) : bit 0 chaque semaine, bit n le
                                    n-ième du mois (1 à 5), bit 5+n le n-ième avant la fin */
    int      a_fin, fin_utc;     /* UNTIL */
    int      fin_annee;
    int64_t  fin;                /* secondes UTC si fin_utc, sinon heure locale */
} Regle;

/* Observance STANDARD ou DAYLIGHT d'un VTIMEZONE. */
typedef struct {
    int        standard;
    int        a_debut, a_vers, a_de, a_regle;
    Horodatage debut;
    int64_t    debut_local;      /* DTSTART en secondes « locales » (heure murale comptée comme UTC) */
    int        vers, de;         /* TZOFFSETTO, TZOFFSETFROM en secondes */
    Regle      regle;
} Observance;

typedef struct {
    const char *tzid;            /* NULL tant que la propriété TZID n'est pas lue */
    size_t      l_tzid;
    Observance  obs[ICS_OBSERVANCES_MAX];
    int         nb_obs;
} Fuseau;

/* VEVENT en cours de lecture, puis lu (heures pas encore converties). */
typedef struct {
    EvenementIcs e;
    Horodatage   debut, fin;
    Horodatage   occurrence;     /* RECURRENCE-ID (première valeur valide) */
    int          a_occurrence;   /* RECURRENCE-ID présent, valide ou non */
    int          a_duree;
    int64_t      duree;
    int          a_uid, a_titre, a_lieu, a_description, a_statut, a_sequence;
    int          statut_annule;
} EvtBrut;

/* Rôle d'un composant ouvert. */
enum { R_IGNORE, R_CALENDRIER, R_EVENEMENT, R_FUSEAU, R_OBSERVANCE };

typedef struct {
    int    role;
    size_t l_nom;
    char   nom[NOM_MAX];         /* en majuscules, coupé à NOM_MAX octets */
} Niveau;

typedef struct {
    Arene               *a;
    char                *vide;   /* "" dans l'arène : texte absent */
    int                  annonce_annule;   /* Content-Type method=CANCEL */

    /* Lecture */
    const unsigned char *d;
    size_t               n, pos, nb_lignes;
    char                 ligne[ICS_LIGNE_MAX];   /* ligne logique (dépliée), sans NUL final */
    size_t               l;

    /* Composants ouverts */
    Niveau               pile[ICS_PROFONDEUR_MAX];
    int                  profondeur;

    /* VCALENDAR en cours */
    int                  a_methode, methode_annule;
    Fuseau               fuseaux[ICS_FUSEAUX_MAX];
    int                  nb_fuseaux;
    size_t               debut_calendrier;   /* premier de ses événements dans evts */

    Observance           obs;                /* observance en cours */
    EvtBrut              courant;            /* VEVENT en cours */
    EvtBrut              evts[ICS_EVENEMENTS_MAX];
    size_t               nb_evts;
    int                  nb_vevent;          /* VEVENT rencontrés dans tout le fichier */
} Analyse;

/* ---------- Petits outils ---------- */

static int majuscule(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

static int est_chiffre(char c)
{
    return c >= '0' && c <= '9';
}

/* Caractère d'un nom (iana-token, x-name). */
static int est_nom(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
}

/* CONTROL de la RFC 5545 : C0 sauf la tabulation, et DEL. */
static int est_controle(unsigned char c)
{
    return (c < 0x20 && c != '\t') || c == 0x7F;
}

/* 1 si s[0..n) vaut mot (ASCII en majuscules), sans tenir compte de la casse. */
static int egal_ci(const char *s, size_t n, const char *mot)
{
    if (n != strlen(mot))
        return 0;
    for (size_t i = 0; i < n; i++)
        if (majuscule((unsigned char)s[i]) != (unsigned char)mot[i])
            return 0;
    return 1;
}

/* s[0..*n) sans les espaces et tabulations qui l'entourent. */
static const char *rogner(const char *s, size_t *n)
{
    while (*n > 0 && (s[0] == ' ' || s[0] == '\t')) {
        s++;
        (*n)--;
    }
    while (*n > 0 && (s[*n - 1] == ' ' || s[*n - 1] == '\t'))
        (*n)--;
    return s;
}

/* Valeur de n chiffres décimaux (n <= 4), -1 si l'un n'en est pas un. */
static int chiffres(const char *s, size_t n)
{
    int v = 0;
    for (size_t i = 0; i < n; i++) {
        if (!est_chiffre(s[i]))
            return -1;
        v = v * 10 + (s[i] - '0');
    }
    return v;
}

/* Entier de 1 à 3 chiffres, signe facultatif ; 0 si invalide. */
static int entier_court(const char *s, size_t n, int *x)
{
    size_t i = 0;
    int signe = 1;
    if (i < n && (s[i] == '+' || s[i] == '-'))
        signe = s[i++] == '-' ? -1 : 1;
    if (i >= n || n - i > 3)
        return 0;
    int v = chiffres(s + i, n - i);
    if (v < 0)
        return 0;
    *x = signe * v;
    return 1;
}

static int jours_dans_mois(int annee, int mois)
{
    static const int JOURS[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int bissextile = (annee % 4 == 0 && annee % 100 != 0) || annee % 400 == 0;
    return JOURS[mois - 1] + (mois == 2 && bissextile);
}

/* Jour de la semaine du jour z (jours depuis le 1970-01-01, un jeudi) : 0 = dimanche. */
static int jour_semaine(int64_t z)
{
    return (int)((z % 7 + 7 + 4) % 7);
}

/* ---------- Lecture des lignes ---------- */

/* Ligne physique qui commence en an->pos : contenu [*deb, *fin) sans le CR final ; la suivante
 * commence en *suite. */
static void ligne_physique(const Analyse *an, size_t *deb, size_t *fin, size_t *suite)
{
    const unsigned char *lf = memchr(an->d + an->pos, '\n', an->n - an->pos);
    size_t f = lf != NULL ? (size_t)(lf - an->d) : an->n;
    *deb = an->pos;
    *suite = lf != NULL ? f + 1 : an->n;
    if (f > an->pos && an->d[f - 1] == '\r')
        f--;
    *fin = f;
}

/* Ajoute d[deb..fin) à la ligne logique ; au-delà de ICS_LIGNE_MAX octets, la suite est perdue. */
static void ajouter(Analyse *an, size_t deb, size_t fin)
{
    size_t n = fin - deb, place = ICS_LIGNE_MAX - an->l;
    if (n > place)
        n = place;
    memcpy(an->ligne + an->l, an->d + deb, n);
    an->l += n;
}

/*
 * Ligne logique suivante, dépliée, dans an->ligne : 1 ; 0 en fin de fichier ; -1 s'il faudrait
 * commencer une ligne de plus que ICS_LIGNES_MAX. Seules les lignes non pliées comptent (vides
 * comprises) : une pièce jointe en base64 pliée sur des milliers de lignes physiques n'en coûte
 * qu'une. Le travail reste linéaire : au-delà de ICS_LIGNE_MAX octets, une suite pliée ne coûte
 * que sa recherche de fin de ligne. Les lignes vides sont sautées ; une ligne pliée qui ne
 * prolonge rien est ignorée.
 */
static int lire_ligne(Analyse *an)
{
    int en_cours = 0;
    while (an->pos < an->n) {
        size_t deb, fin, suite;
        ligne_physique(an, &deb, &fin, &suite);
        int pliee = fin > deb && (an->d[deb] == ' ' || an->d[deb] == '\t');
        if (en_cours && !pliee)
            return 1;
        if (!pliee) {
            if (an->nb_lignes == ICS_LIGNES_MAX)
                return -1;
            an->nb_lignes++;
        }
        an->pos = suite;
        if (pliee) {
            if (en_cours)
                ajouter(an, deb + 1, fin);
        } else if (fin > deb) {
            an->l = 0;
            ajouter(an, deb, fin);
            en_cours = 1;
        }
    }
    return en_cours;
}

/* ---------- Découpage d'une ligne : NOM *(;PARAM=VALEUR *(,VALEUR)) : VALEUR ---------- */

typedef struct {
    const char *nom;    size_t l_nom;
    const char *params; size_t l_params;   /* du premier ';' au ':' exclu */
    const char *valeur; size_t l_valeur;
} Ligne;

/* Saute une valeur de paramètre qui commence en s[*i] ; 0 si un guillemet n'est pas fermé. */
static int sauter_valeur(const char *s, size_t n, size_t *i)
{
    if (*i < n && s[*i] == '"') {
        size_t j = *i + 1;
        while (j < n && s[j] != '"' && !est_controle((unsigned char)s[j]))
            j++;
        if (j >= n || s[j] != '"')
            return 0;
        *i = j + 1;
        return 1;
    }
    while (*i < n && !est_controle((unsigned char)s[*i]) && s[*i] != '"' && s[*i] != ';'
           && s[*i] != ':' && s[*i] != ',')
        (*i)++;
    return 1;
}

/* 0 si la ligne est mal formée (elle est alors ignorée). */
static int decouper(const char *s, size_t n, Ligne *li)
{
    size_t i = 0;
    while (i < n && est_nom((unsigned char)s[i]))
        i++;
    if (i == 0)
        return 0;
    li->nom = s;
    li->l_nom = i;
    li->params = s + i;
    while (i < n && s[i] == ';') {
        size_t debut = ++i;
        while (i < n && est_nom((unsigned char)s[i]))
            i++;
        if (i == debut || i >= n || s[i] != '=')
            return 0;
        i++;
        for (;;) {
            if (!sauter_valeur(s, n, &i))
                return 0;
            if (i < n && s[i] == ',') {
                i++;
                continue;
            }
            break;
        }
    }
    if (i >= n || s[i] != ':')
        return 0;
    li->l_params = (size_t)(s + i - li->params);
    li->valeur = s + i + 1;
    li->l_valeur = n - i - 1;
    return 1;
}

/* Première valeur du paramètre nom, sans guillemets ; 0 s'il est absent. Les paramètres ont
 * déjà été vérifiés par decouper. */
static int parametre(const Ligne *li, const char *nom, const char **v, size_t *l)
{
    const char *s = li->params;
    size_t n = li->l_params, i = 0;
    while (i < n && s[i] == ';') {
        size_t debut = ++i;
        while (i < n && est_nom((unsigned char)s[i]))
            i++;
        int voulu = egal_ci(s + debut, i - debut, nom);
        i++;                                   /* '=' */
        size_t dv = i;
        sauter_valeur(s, n, &i);
        if (voulu) {
            int guillemets = i - dv >= 2 && s[dv] == '"';
            *v = s + dv + guillemets;
            *l = i - dv - 2 * (size_t)guillemets;
            return 1;
        }
        while (i < n && s[i] == ',') {
            i++;
            sauter_valeur(s, n, &i);
        }
    }
    return 0;
}

/* ---------- Valeurs ---------- */

/*
 * Valeur TEXT : déséchappée (\\ \, \; \n \N ; un autre « \x » reste tel quel), UTF-8 invalide
 * remplacé par U+FFFD, caractères de contrôle (C0, DEL, C1) remplacés par une espace sauf \n et
 * \t si lignes. Résultat dans l'arène, sans NUL intérieur, de longueur *l. NULL si mémoire
 * insuffisante. Chaque octet lu donne au plus 3 octets (U+FFFD).
 */
static char *nettoyer(Arene *a, const char *v, size_t n, int lignes, size_t *l)
{
    if (n > (SIZE_MAX - 1) / 3)
        return NULL;
    char *sortie = arene_alloc(a, 3 * n + 1);
    if (sortie == NULL)
        return NULL;
    const unsigned char *s = (const unsigned char *)v;
    size_t j = 0;
    for (size_t i = 0; i < n;) {
        unsigned char c = s[i];
        if (c == '\\' && i + 1 < n) {
            unsigned char e = s[i + 1];
            if (e == '\\' || e == ',' || e == ';') {
                sortie[j++] = (char)e;
                i += 2;
                continue;
            }
            if (e == 'n' || e == 'N') {
                sortie[j++] = lignes ? '\n' : ' ';
                i += 2;
                continue;
            }
        }
        size_t lg = utf8_sequence_valide(s + i, n - i);
        if (lg == 0) {
            memcpy(sortie + j, "\xEF\xBF\xBD", 3);
            j += 3;
            i++;
            continue;
        }
        int controle = (lg == 1 && (c < 0x20 || c == 0x7F)) || (lg == 2 && c == 0xC2 && s[i + 1] < 0xA0);
        if (controle)
            sortie[j++] = lignes && (c == '\n' || c == '\t') ? (char)c : ' ';
        else {
            memcpy(sortie + j, s + i, lg);
            j += lg;
        }
        i += lg;
    }
    sortie[j] = '\0';
    *l = j;
    return sortie;
}

/* Texte sur une seule ligne, sans espaces autour, coupé à max points de code (0 : pas de coupe). */
static char *texte_ligne(Arene *a, const char *v, size_t n, size_t max, size_t *l)
{
    size_t lg;
    char *t = nettoyer(a, v, n, 0, &lg);
    if (t == NULL)
        return NULL;
    while (lg > 0 && t[0] == ' ') {
        t++;
        lg--;
    }
    if (max > 0) {
        size_t coupe = utf8_couper(t, max);
        if (coupe < lg)
            lg = coupe;
    }
    while (lg > 0 && t[lg - 1] == ' ')
        lg--;
    t[lg] = '\0';
    *l = lg;
    return t;
}

/* DATE (AAAAMMJJ) ou DATE-TIME (AAAAMMJJTHHMMSS, suivi de Z en UTC), années 1 à 9999 et seconde
 * 60 acceptées ; 0 si invalide. Ne touche pas à tzid. */
static int lire_date(const char *v, size_t n, Horodatage *h)
{
    if (n != 8 && n != 15 && n != 16)
        return 0;
    int annee = chiffres(v, 4), mois = chiffres(v + 4, 2), jour = chiffres(v + 6, 2);
    if (annee < 1 || mois < 0 || jour < 0 || !temps_date_valide(annee, mois, jour))
        return 0;
    int hh = 0, mm = 0, ss = 0, utc = 0;
    if (n > 8) {
        if (majuscule((unsigned char)v[8]) != 'T')
            return 0;
        hh = chiffres(v + 9, 2);
        mm = chiffres(v + 11, 2);
        ss = chiffres(v + 13, 2);
        if (hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 60)
            return 0;
        if (n == 16) {
            if (majuscule((unsigned char)v[15]) != 'Z')
                return 0;
            utc = 1;
        }
    }
    h->valide = 1;
    h->date_seule = n == 8;
    h->utc = utc;
    h->annee = annee;
    h->mois = mois;
    h->jour = jour;
    h->h = hh;
    h->mi = mm;
    h->s = ss;
    return 1;
}

/* Heure murale de h comptée comme si c'était de l'UTC. */
static int64_t secondes_locales(const Horodatage *h)
{
    return temps_jours_depuis_epoque(h->annee, h->mois, h->jour) * JOUR + h->h * 3600 + h->mi * 60 + h->s;
}

/* UTC-OFFSET : ±HHMM ou ±HHMMSS ; 0 si invalide. */
static int lire_decalage(const char *v, size_t n, int *d)
{
    if ((n != 5 && n != 7) || (v[0] != '+' && v[0] != '-'))
        return 0;
    int hh = chiffres(v + 1, 2), mm = chiffres(v + 3, 2), ss = n == 7 ? chiffres(v + 5, 2) : 0;
    if (hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 59)
        return 0;
    *d = (hh * 3600 + mm * 60 + ss) * (v[0] == '-' ? -1 : 1);
    return 1;
}

/*
 * DURATION : [+|-]P suivi de nW, ou de nD puis éventuellement T, ou de T ; après T, nH, nM, nS
 * dans cet ordre (au moins un). Lettres sans casse. 0 si invalide ou si le total déborde.
 */
static int lire_duree(const char *v, size_t n, int64_t *duree)
{
    size_t i = 0;
    int signe = 1;
    if (i < n && (v[i] == '+' || v[i] == '-'))
        signe = v[i++] == '-' ? -1 : 1;
    if (i >= n || majuscule((unsigned char)v[i]) != 'P')
        return 0;
    i++;
    int64_t total = 0;
    int temps = 0, rang = 0, composants = 0;   /* rang : W 1, D 2, H 3, M 4, S 5 */
    while (i < n) {
        if (majuscule((unsigned char)v[i]) == 'T') {
            if (temps)
                return 0;
            temps = 1;
            if (++i >= n)
                return 0;
            continue;
        }
        int64_t x = 0;
        size_t debut = i;
        while (i < n && est_chiffre(v[i])) {
            if (x > (INT64_MAX - 9) / 10)
                return 0;
            x = x * 10 + (v[i++] - '0');
        }
        if (i == debut || i >= n)
            return 0;
        int u = majuscule((unsigned char)v[i++]), r;
        int64_t unite;
        if (!temps && u == 'W')      { r = 1; unite = 7 * JOUR; }
        else if (!temps && u == 'D') { r = 2; unite = JOUR; }
        else if (temps && u == 'H')  { r = 3; unite = 3600; }
        else if (temps && u == 'M')  { r = 4; unite = 60; }
        else if (temps && u == 'S')  { r = 5; unite = 1; }
        else
            return 0;
        if (r <= rang || rang == 1)   /* ordre croissant ; une semaine ne se combine pas */
            return 0;
        rang = r;
        composants++;
        if (x > INT64_MAX / unite || total > INT64_MAX - x * unite)
            return 0;
        total += x * unite;
    }
    if (composants == 0 || (rang == 1 && temps))
        return 0;
    *duree = signe * total;
    return 1;
}

/* SEQUENCE : entier positif (signe + facultatif, espaces autour), plafonné à INT_MAX. */
static int lire_sequence(const char *v, size_t n, int *seq)
{
    v = rogner(v, &n);
    size_t i = 0;
    if (i < n && v[i] == '+')
        i++;
    if (i >= n)
        return 0;
    long long x = 0;
    for (; i < n; i++) {
        if (!est_chiffre(v[i]))
            return 0;
        if (x < INT_MAX)
            x = x * 10 + (v[i] - '0');
    }
    *seq = x > INT_MAX ? INT_MAX : (int)x;
    return 1;
}

/* ---------- RRULE des observances ---------- */

static const char *const JOURS_SEMAINE[7] = { "SU", "MO", "TU", "WE", "TH", "FR", "SA" };

/* Élément suivant d'une liste séparée par des virgules ; 0 quand il n'y en a plus. */
static int element(const char *v, size_t n, size_t *i, const char **e, size_t *l)
{
    if (*i > n)
        return 0;
    size_t debut = *i;
    while (*i < n && v[*i] != ',')
        (*i)++;
    *e = v + debut;
    *l = *i - debut;
    (*i)++;
    return 1;
}

/* Une partie NOM=VALEUR de la RRULE ; 0 si elle rend la règle inutilisable. */
static int partie_regle(const char *nom, size_t ln, const char *val, size_t lv, Regle *r, int *annuelle)
{
    const char *e;
    size_t le, i = 0;
    int x;
    if (egal_ci(nom, ln, "FREQ")) {
        *annuelle = egal_ci(val, lv, "YEARLY");
    } else if (egal_ci(nom, ln, "INTERVAL")) {
        return entier_court(val, lv, &x) && x == 1;
    } else if (egal_ci(nom, ln, "BYMONTH")) {
        while (element(val, lv, &i, &e, &le)) {
            if (!entier_court(e, le, &x) || x < 1 || x > 12)
                return 0;
            r->mois |= 1u << x;
        }
    } else if (egal_ci(nom, ln, "BYMONTHDAY")) {
        while (element(val, lv, &i, &e, &le)) {
            if (!entier_court(e, le, &x) || x == 0 || x < -31 || x > 31)
                return 0;
            if (x > 0)
                r->jours_pos |= (uint32_t)1 << x;
            else
                r->jours_neg |= (uint32_t)1 << -x;
        }
    } else if (egal_ci(nom, ln, "BYDAY")) {
        r->a_jours_sem = 1;
        while (element(val, lv, &i, &e, &le)) {
            if (le < 2)
                return 0;
            int ordinal = 0, jour = -1;
            if (le > 2 && (!entier_court(e, le - 2, &ordinal) || ordinal == 0 || ordinal < -53 || ordinal > 53))
                return 0;
            for (int k = 0; k < 7; k++)
                if (egal_ci(e + le - 2, 2, JOURS_SEMAINE[k]))
                    jour = k;
            if (jour < 0)
                return 0;
            /* Un rang au-delà de 5 ou de -5 ne désigne aucun jour du mois. */
            if (ordinal == 0)
                r->jours_sem[jour] |= 1u;
            else if (ordinal >= 1 && ordinal <= 5)
                r->jours_sem[jour] |= 1u << ordinal;
            else if (ordinal >= -5 && ordinal <= -1)
                r->jours_sem[jour] |= 1u << (5 - ordinal);
        }
    } else if (egal_ci(nom, ln, "UNTIL")) {
        Horodatage f;
        memset(&f, 0, sizeof f);
        if (!lire_date(val, lv, &f))
            return 0;
        r->a_fin = 1;
        r->fin_utc = f.utc;
        r->fin_annee = f.annee;
        r->fin = secondes_locales(&f) + (f.date_seule ? JOUR - 1 : 0);
    }
    return 1;   /* autres parties (COUNT, WKST…) ignorées */
}

static void lire_regle(const char *v, size_t n, Regle *r)
{
    memset(r, 0, sizeof *r);
    int annuelle = 0;
    size_t i = 0;
    while (i <= n) {
        size_t debut = i;
        while (i < n && v[i] != ';')
            i++;
        const char *partie = v + debut;
        size_t lp = i - debut;
        i++;
        if (lp == 0)
            continue;
        const char *egal = memchr(partie, '=', lp);
        if (egal == NULL)
            return;
        size_t ln = (size_t)(egal - partie);
        if (!partie_regle(partie, ln, egal + 1, lp - ln - 1, r, &annuelle))
            return;
    }
    /* Un BYDAY qui ne désigne aucun jour possible : la règle ne se déclenche jamais, comme si
     * elle était absente (cela évite aussi de parcourir des années pour rien). */
    unsigned jours = 0;
    for (int k = 0; k < 7; k++)
        jours |= r->jours_sem[k];
    r->utilisable = annuelle && (!r->a_jours_sem || jours != 0);
}

/* ---------- Fuseaux horaires ---------- */

/* 1 si le jour j (de 1 à dim, jour de semaine js) satisfait BYMONTHDAY et BYDAY. */
static int jour_correspond(const Observance *o, int j, int dim, int js)
{
    const Regle *r = &o->regle;
    int filtre = 0;
    if (r->jours_pos != 0 || r->jours_neg != 0) {
        filtre = 1;
        if (!((r->jours_pos >> j) & 1u) && !((r->jours_neg >> (dim - j + 1)) & 1u))
            return 0;
    }
    if (r->a_jours_sem) {
        filtre = 1;
        unsigned m = r->jours_sem[js];
        int rang = (j - 1) / 7 + 1, rang_fin = (dim - j) / 7 + 1;   /* 1 à 5 */
        if (!(m & 1u) && !((m >> rang) & 1u) && !((m >> (5 + rang_fin)) & 1u))
            return 0;
    }
    return filtre || j == o->debut.jour;
}

/* Dernière occurrence de la règle de o dans l'année y, au plus tard à t (heure locale), pas
 * avant le DTSTART ni après UNTIL ; 0 s'il n'y en a pas. */
static int occurrence_annee(const Observance *o, int y, int64_t t, int64_t *occ)
{
    const Regle *r = &o->regle;
    unsigned mois = r->mois != 0 ? r->mois : 1u << o->debut.mois;
    int64_t heure = o->debut.h * 3600 + o->debut.mi * 60 + o->debut.s;
    for (int m = 12; m >= 1; m--) {
        if (!((mois >> m) & 1u))
            continue;
        int dim = jours_dans_mois(y, m);
        int64_t premier = temps_jours_depuis_epoque(y, m, 1);
        int js1 = jour_semaine(premier);
        for (int j = dim; j >= 1; j--) {
            if (!jour_correspond(o, j, dim, (js1 + j - 1) % 7))
                continue;
            int64_t x = (premier + j - 1) * JOUR + heure;
            if (x < o->debut_local)
                return 0;   /* les suivantes sont plus anciennes encore */
            if (x > t)
                continue;
            if (r->a_fin && (r->fin_utc ? x - (o->a_de ? o->de : o->vers) : x) > r->fin)
                continue;
            *occ = x;
            return 1;
        }
    }
    return 0;
}

/* Dernière entrée en vigueur de o au plus tard à t (heure locale, dans l'année annee) : son
 * DTSTART ou une occurrence de sa règle ; 0 s'il n'y en a pas. */
static int derniere_entree(const Observance *o, int64_t t, int annee, int64_t *entree)
{
    int trouve = 0;
    if (o->debut_local <= t) {
        *entree = o->debut_local;
        trouve = 1;
    }
    if (!o->regle.utilisable)
        return trouve;
    int y = annee;
    if (o->regle.a_fin && o->regle.fin_annee + 1 < y)
        y = o->regle.fin_annee + 1;
    for (int k = 0; k <= ANNEES_RETOUR && y - k >= o->debut.annee; k++) {
        int64_t x = 0;
        if (occurrence_annee(o, y - k, t, &x)) {
            if (!trouve || x > *entree)
                *entree = x;
            return 1;
        }
    }
    return trouve;
}

/* TZOFFSETTO de l'observance en vigueur à t (heure locale) : la plus récemment entrée en
 * vigueur, STANDARD à égalité ; avant toutes, la première STANDARD (sinon la première). */
static int decalage_fuseau(const Fuseau *f, int64_t t, int annee)
{
    int choix = -1;
    int64_t meilleure = 0;
    for (int k = 0; k < f->nb_obs; k++) {
        int64_t e = 0;
        if (!derniere_entree(&f->obs[k], t, annee, &e))
            continue;
        if (choix < 0 || e > meilleure || (e == meilleure && f->obs[k].standard && !f->obs[choix].standard)) {
            choix = k;
            meilleure = e;
        }
    }
    if (choix < 0) {
        choix = 0;
        for (int k = f->nb_obs - 1; k >= 0; k--)
            if (f->obs[k].standard)
                choix = k;
    }
    return f->obs[choix].vers;
}

/* Secondes UTC de h, avec les VTIMEZONE du VCALENDAR en cours. */
static int64_t vers_utc(const Analyse *an, const Horodatage *h)
{
    static const char *const NOMS_UTC[] = { "UTC", "ETC/UTC", "GMT", "ETC/GMT" };
    int64_t t = secondes_locales(h);
    if (h->date_seule)
        return t - ICS_DECALAGE_TUNIS;
    if (h->utc)
        return t;
    if (h->tzid != NULL) {
        for (int k = 0; k < an->nb_fuseaux; k++) {
            const Fuseau *f = &an->fuseaux[k];
            if (f->tzid != NULL && f->l_tzid == h->l_tzid && memcmp(f->tzid, h->tzid, h->l_tzid) == 0) {
                if (f->nb_obs > 0)
                    return t - decalage_fuseau(f, t, h->annee);
                break;
            }
        }
        for (size_t k = 0; k < sizeof NOMS_UTC / sizeof NOMS_UTC[0]; k++)
            if (egal_ci(h->tzid, h->l_tzid, NOMS_UTC[k]))
                return t;
    }
    return t - ICS_DECALAGE_TUNIS;
}

/* ---------- Composants ---------- */

/* Convertit les heures des événements du VCALENDAR qui se termine, écarte ceux qui n'ont pas de
 * début utilisable, calcule leur type. */
static void resoudre_calendrier(Analyse *an)
{
    int64_t fin_max = temps_jours_depuis_epoque(10000, 1, 1) * JOUR;
    int annule_calendrier = an->methode_annule || an->annonce_annule;
    size_t j = an->debut_calendrier;
    for (size_t i = an->debut_calendrier; i < an->nb_evts; i++) {
        EvtBrut *b = &an->evts[i];
        EvenementIcs *e = &b->e;
        e->annule = b->statut_annule || annule_calendrier;
        if (b->debut.valide) {
            e->debut = vers_utc(an, &b->debut);
            e->journee = b->debut.date_seule;
            if (b->fin.valide)
                e->fin = vers_utc(an, &b->fin);
            else if (b->a_duree && b->duree <= fin_max - e->debut)
                e->fin = e->debut + (b->duree > 0 ? b->duree : 0);
            else
                e->fin = e->journee ? e->debut + JOUR : e->debut;
            /* Date seule : au moins la journée (debut <= an 9999, + 1 jour ne déborde pas). */
            if (e->fin <= e->debut)
                e->fin = e->journee ? e->debut + JOUR : e->debut;
        } else if (e->annule && e->uid[0] != '\0') {
            e->debut = e->fin = 0;
            e->journee = 0;
        } else {
            continue;
        }
        e->exception = b->a_occurrence;
        e->occurrence = b->occurrence.valide ? vers_utc(an, &b->occurrence) : 0;
        e->type = evenement_type(e->titre, e->description);
        if (j != i)
            an->evts[j] = *b;
        j++;
    }
    an->nb_evts = j;
    an->debut_calendrier = j;
}

static int ouvrir(Analyse *an, const char *nom, size_t n)
{
    if (an->profondeur == ICS_PROFONDEUR_MAX)
        return SM_ERR_LIMITE;
    int parent = an->profondeur > 0 ? an->pile[an->profondeur - 1].role : -1;
    int role = R_IGNORE;
    if (an->profondeur == 0) {
        if (egal_ci(nom, n, "VCALENDAR")) {
            role = R_CALENDRIER;
            an->a_methode = an->methode_annule = 0;
            an->nb_fuseaux = 0;
            an->debut_calendrier = an->nb_evts;
        }
    } else if (parent == R_CALENDRIER && egal_ci(nom, n, "VEVENT")) {
        if (an->nb_vevent == ICS_EVENEMENTS_MAX)
            return SM_ERR_LIMITE;
        an->nb_vevent++;
        role = R_EVENEMENT;
        memset(&an->courant, 0, sizeof an->courant);
        an->courant.e.titre = an->courant.e.lieu = an->courant.e.description = an->vide;
    } else if (parent == R_CALENDRIER && egal_ci(nom, n, "VTIMEZONE")) {
        if (an->nb_fuseaux < ICS_FUSEAUX_MAX) {
            role = R_FUSEAU;
            memset(&an->fuseaux[an->nb_fuseaux++], 0, sizeof an->fuseaux[0]);
        }
    } else if (parent == R_FUSEAU && (egal_ci(nom, n, "STANDARD") || egal_ci(nom, n, "DAYLIGHT"))) {
        role = R_OBSERVANCE;
        memset(&an->obs, 0, sizeof an->obs);
        an->obs.standard = egal_ci(nom, n, "STANDARD");
    }
    Niveau *niv = &an->pile[an->profondeur++];
    niv->role = role;
    niv->l_nom = n;
    for (size_t i = 0; i < n && i < NOM_MAX; i++)
        niv->nom[i] = (char)majuscule((unsigned char)nom[i]);
    return SM_OK;
}

static int meme_nom(const Niveau *niv, const char *nom, size_t n)
{
    if (n != niv->l_nom)
        return 0;
    for (size_t i = 0; i < n && i < NOM_MAX; i++)
        if (majuscule((unsigned char)nom[i]) != (unsigned char)niv->nom[i])
            return 0;
    return 1;
}

/* END:nom ferme le composant ouvert le plus proche de ce nom, et ceux qu'il contient encore
 * (qui sont alors écartés). Un END sans BEGIN correspondant est ignoré. */
static void fermer(Analyse *an, const char *nom, size_t n)
{
    for (int i = an->profondeur - 1; i >= 0; i--) {
        if (!meme_nom(&an->pile[i], nom, n))
            continue;
        int role = an->pile[i].role;
        an->profondeur = i;
        if (role == R_EVENEMENT && an->nb_evts < ICS_EVENEMENTS_MAX) {
            an->evts[an->nb_evts++] = an->courant;
        } else if (role == R_OBSERVANCE && an->obs.a_debut && an->obs.a_vers) {
            Fuseau *f = &an->fuseaux[an->nb_fuseaux - 1];   /* le VTIMEZONE parent, encore ouvert */
            if (f->nb_obs < ICS_OBSERVANCES_MAX) {
                an->obs.debut_local = secondes_locales(&an->obs.debut);
                f->obs[f->nb_obs++] = an->obs;
            }
        } else if (role == R_CALENDRIER) {
            resoudre_calendrier(an);
        }
        return;
    }
}

/* ---------- Propriétés ---------- */

/* DTSTART, DTEND ou RECURRENCE-ID d'un VEVENT ; une valeur invalide est ignorée. */
static int lire_instant(Analyse *an, const Ligne *li, Horodatage *h)
{
    Horodatage t;
    memset(&t, 0, sizeof t);
    if (!lire_date(li->valeur, li->l_valeur, &t))
        return SM_OK;
    const char *tz;
    size_t ltz;
    if (!t.utc && !t.date_seule && parametre(li, "TZID", &tz, &ltz)) {
        t.tzid = arene_strndup(an->a, tz, ltz);
        if (t.tzid == NULL)
            return SM_ERR_MEMOIRE;
        t.l_tzid = ltz;
    }
    *h = t;
    return SM_OK;
}

static int propriete_evenement(Analyse *an, const Ligne *li)
{
    EvtBrut *b = &an->courant;
    const char *v = li->valeur;
    size_t n = li->l_valeur, l;
    char *t;
    if (egal_ci(li->nom, li->l_nom, "UID") && !b->a_uid) {
        if ((t = texte_ligne(an->a, v, n, 0, &l)) == NULL)
            return SM_ERR_MEMOIRE;
        b->a_uid = 1;
        if (l < sizeof b->e.uid) {
            memcpy(b->e.uid, t, l + 1);
        } else {
            char hex[65];
            sha256_hex(t, l, hex);
            memcpy(b->e.uid, "sha256:", 7);
            memcpy(b->e.uid + 7, hex, sizeof hex);
        }
    } else if (egal_ci(li->nom, li->l_nom, "SUMMARY") && !b->a_titre) {
        if ((b->e.titre = texte_ligne(an->a, v, n, ICS_TEXTE_POINTS_MAX, &l)) == NULL)
            return SM_ERR_MEMOIRE;
        b->a_titre = 1;
    } else if (egal_ci(li->nom, li->l_nom, "LOCATION") && !b->a_lieu) {
        if ((b->e.lieu = texte_ligne(an->a, v, n, ICS_TEXTE_POINTS_MAX, &l)) == NULL)
            return SM_ERR_MEMOIRE;
        b->a_lieu = 1;
    } else if (egal_ci(li->nom, li->l_nom, "DESCRIPTION") && !b->a_description) {
        if ((b->e.description = nettoyer(an->a, v, n, 1, &l)) == NULL)
            return SM_ERR_MEMOIRE;
        b->a_description = 1;
    } else if (egal_ci(li->nom, li->l_nom, "DTSTART") && !b->debut.valide) {
        return lire_instant(an, li, &b->debut);
    } else if (egal_ci(li->nom, li->l_nom, "DTEND") && !b->fin.valide) {
        return lire_instant(an, li, &b->fin);
    } else if (egal_ci(li->nom, li->l_nom, "RECURRENCE-ID")) {
        b->a_occurrence = 1;
        if (!b->occurrence.valide)
            return lire_instant(an, li, &b->occurrence);
    } else if (egal_ci(li->nom, li->l_nom, "DURATION") && !b->a_duree) {
        b->a_duree = lire_duree(v, n, &b->duree);
    } else if (egal_ci(li->nom, li->l_nom, "STATUS") && !b->a_statut) {
        b->a_statut = 1;
        v = rogner(v, &n);
        b->statut_annule = egal_ci(v, n, "CANCELLED");
    } else if (egal_ci(li->nom, li->l_nom, "SEQUENCE") && !b->a_sequence) {
        b->a_sequence = lire_sequence(v, n, &b->e.sequence);
    }
    return SM_OK;
}

static void propriete_observance(Observance *o, const Ligne *li)
{
    const char *v = li->valeur;
    size_t n = li->l_valeur;
    if (egal_ci(li->nom, li->l_nom, "DTSTART") && !o->a_debut)
        o->a_debut = lire_date(v, n, &o->debut);
    else if (egal_ci(li->nom, li->l_nom, "TZOFFSETTO") && !o->a_vers)
        o->a_vers = lire_decalage(v, n, &o->vers);
    else if (egal_ci(li->nom, li->l_nom, "TZOFFSETFROM") && !o->a_de)
        o->a_de = lire_decalage(v, n, &o->de);
    else if (egal_ci(li->nom, li->l_nom, "RRULE") && !o->a_regle) {
        o->a_regle = 1;
        lire_regle(v, n, &o->regle);
    }
}

static int propriete(Analyse *an, const Ligne *li)
{
    if (an->profondeur == 0)
        return SM_OK;
    switch (an->pile[an->profondeur - 1].role) {
    case R_CALENDRIER:
        if (egal_ci(li->nom, li->l_nom, "METHOD") && !an->a_methode) {
            size_t n = li->l_valeur;
            const char *v = rogner(li->valeur, &n);
            an->a_methode = 1;
            an->methode_annule = egal_ci(v, n, "CANCEL");
        }
        return SM_OK;
    case R_EVENEMENT:
        return propriete_evenement(an, li);
    case R_FUSEAU:
        if (egal_ci(li->nom, li->l_nom, "TZID")) {
            Fuseau *f = &an->fuseaux[an->nb_fuseaux - 1];
            if (f->tzid == NULL) {
                if ((f->tzid = arene_strndup(an->a, li->valeur, li->l_valeur)) == NULL)
                    return SM_ERR_MEMOIRE;
                f->l_tzid = li->l_valeur;
            }
        }
        return SM_OK;
    case R_OBSERVANCE:
        propriete_observance(&an->obs, li);
        return SM_OK;
    default:
        return SM_OK;
    }
}

/* Nom de composant d'une ligne BEGIN/END (espaces autour retirés) ; 0 s'il est invalide. */
static int nom_composant(const Ligne *li, const char **nom, size_t *n)
{
    *n = li->l_valeur;
    *nom = rogner(li->valeur, n);
    if (*n == 0)
        return 0;
    for (size_t i = 0; i < *n; i++)
        if (!est_nom((unsigned char)(*nom)[i]))
            return 0;
    return 1;
}

static int traiter_ligne(Analyse *an)
{
    Ligne li;
    if (!decouper(an->ligne, an->l, &li))
        return SM_OK;
    int debut = egal_ci(li.nom, li.l_nom, "BEGIN");
    if (debut || egal_ci(li.nom, li.l_nom, "END")) {
        const char *nom;
        size_t n;
        if (!nom_composant(&li, &nom, &n))
            return SM_OK;
        if (debut)
            return ouvrir(an, nom, n);
        fermer(an, nom, n);
        return SM_OK;
    }
    return propriete(an, &li);
}

static int analyser(Analyse *an)
{
    if (lire_ligne(an) != 1)
        return SM_ERR_FORMAT;
    Ligne li;
    const char *nom;
    size_t n;
    if (!decouper(an->ligne, an->l, &li) || !egal_ci(li.nom, li.l_nom, "BEGIN")
        || !nom_composant(&li, &nom, &n) || !egal_ci(nom, n, "VCALENDAR"))
        return SM_ERR_FORMAT;
    int code = ouvrir(an, nom, n);
    while (code == SM_OK) {
        int r = lire_ligne(an);
        if (r == 0)
            break;
        code = r < 0 ? SM_ERR_LIMITE : traiter_ligne(an);
    }
    if (code != SM_ERR_MEMOIRE && an->profondeur > 0 && an->pile[0].role == R_CALENDRIER)
        resoudre_calendrier(an);   /* VCALENDAR non fermé : ses événements complets sont gardés */
    return code;
}

int ics_analyser(Arene *a, const unsigned char *d, size_t n, const char *methode_annoncee,
                 EvenementIcs **evts, size_t *nb)
{
    if (evts != NULL)
        *evts = NULL;
    if (nb != NULL)
        *nb = 0;
    if (a == NULL || evts == NULL || nb == NULL || (d == NULL && n > 0))
        return SM_ERR_ARGUMENT;

    Analyse *an = calloc(1, sizeof *an);
    if (an == NULL)
        return SM_ERR_MEMOIRE;
    an->a = a;
    an->d = d;
    an->n = n;
    if (n >= 3 && d[0] == 0xEF && d[1] == 0xBB && d[2] == 0xBF)
        an->pos = 3;
    if (methode_annoncee != NULL) {
        size_t l = strlen(methode_annoncee);
        const char *m = rogner(methode_annoncee, &l);
        an->annonce_annule = egal_ci(m, l, "CANCEL");
    }

    int code = (an->vide = arene_strdup(a, "")) == NULL ? SM_ERR_MEMOIRE : analyser(an);
    if ((code == SM_OK || code == SM_ERR_LIMITE) && an->nb_evts > 0) {
        EvenementIcs *t = arene_alloc_tableau(a, an->nb_evts, sizeof *t);
        if (t == NULL) {
            code = SM_ERR_MEMOIRE;
        } else {
            for (size_t i = 0; i < an->nb_evts; i++)
                t[i] = an->evts[i].e;
            *evts = t;
            *nb = an->nb_evts;
        }
    }
    free(an);
    return code;
}
