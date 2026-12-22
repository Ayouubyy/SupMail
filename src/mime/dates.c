/* dates.c — lecture des dates d'e-mail (voir dates.h). */
#include "mime/dates.h"
#include "util/erreurs.h"
#include "util/temps.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define MOTS_MAX 8
#define LONGUEUR_MAX 256

static const char *const MOIS[12] = {
    "jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"
};
static const char *const JOURS[7] = { "mon", "tue", "wed", "thu", "fri", "sat", "sun" };

static int commence_par(const char *mot, const char *prefixe)
{
    for (; *prefixe != '\0'; prefixe++, mot++)
        if (tolower((unsigned char)*mot) != *prefixe)
            return 0;
    return 1;
}

static int est_nombre(const char *s, size_t min, size_t max)
{
    size_t n = strlen(s);
    if (n < min || n > max)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (!isdigit((unsigned char)s[i]))
            return 0;
    return 1;
}

/* Fuseau → décalage en minutes ; 0 si non reconnu. */
static int lire_fuseau(const char *z, int *minutes)
{
    if ((z[0] == '+' || z[0] == '-') && est_nombre(z + 1, 4, 4)) {
        int hh = (z[1] - '0') * 10 + (z[2] - '0');
        int mm = (z[3] - '0') * 10 + (z[4] - '0');
        if (hh > 23 || mm > 59)
            return 0;
        *minutes = (z[0] == '-' ? -1 : 1) * (hh * 60 + mm);
        return 1;
    }
    static const struct { const char *nom; int heures; } NOMMES[] = {
        { "ut", 0 }, { "gmt", 0 }, { "z", 0 }, { "utc", 0 },
        { "est", -5 }, { "edt", -4 }, { "cst", -6 }, { "cdt", -5 },
        { "mst", -7 }, { "mdt", -6 }, { "pst", -8 }, { "pdt", -7 },
    };
    char bas[8];
    size_t n = strlen(z);
    if (n == 0 || n >= sizeof bas)
        return 0;
    for (size_t i = 0; i <= n; i++)
        bas[i] = (char)tolower((unsigned char)z[i]);
    for (size_t i = 0; i < sizeof NOMMES / sizeof NOMMES[0]; i++)
        if (strcmp(bas, NOMMES[i].nom) == 0) {
            *minutes = NOMMES[i].heures * 60;
            return 1;
        }
    return 0;
}

/* *sans_fuseau : 1 si la date n'écrit pas de fuseau. */
static int analyser(const char *valeur, int64_t *utc, int *sans_fuseau)
{
    /* Copie de travail : commentaires retirés, virgules remplacées par des espaces. */
    char tampon[LONGUEUR_MAX];
    size_t n = 0;
    int profondeur = 0;
    for (const char *p = valeur; *p != '\0'; p++) {
        if (*p == '(') { profondeur++; continue; }
        if (*p == ')' && profondeur > 0) { profondeur--; continue; }
        if (profondeur > 0)
            continue;
        if (n + 1 >= sizeof tampon)
            return SM_ERR_FORMAT;
        tampon[n++] = *p == ',' ? ' ' : *p;
    }
    tampon[n] = '\0';

    /* Découpage en mots. */
    char *mots[MOTS_MAX];
    size_t nb = 0;
    for (char *p = tampon; *p != '\0';) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
            *p++ = '\0';
        if (*p == '\0')
            break;
        if (nb == MOTS_MAX)
            return SM_ERR_FORMAT;
        mots[nb++] = p;
        while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n')
            p++;
    }

    size_t i = 0;
    /* Jour de la semaine facultatif. */
    if (i < nb && isalpha((unsigned char)mots[i][0])) {
        int trouve = 0;
        for (int j = 0; j < 7 && !trouve; j++)
            trouve = commence_par(mots[i], JOURS[j]);
        if (!trouve)
            return SM_ERR_FORMAT;
        i++;
    }
    if (i + 4 > nb || !est_nombre(mots[i], 1, 2))
        return SM_ERR_FORMAT;
    int jour = (int)strtol(mots[i++], NULL, 10);

    int mois = 0;
    for (int j = 0; j < 12 && mois == 0; j++)
        if (strlen(mots[i]) >= 3 && commence_par(mots[i], MOIS[j]))
            mois = j + 1;
    if (mois == 0)
        return SM_ERR_FORMAT;
    i++;

    if (!est_nombre(mots[i], 2, 4))
        return SM_ERR_FORMAT;
    int annee = (int)strtol(mots[i], NULL, 10);
    size_t chiffres = strlen(mots[i++]);
    if (chiffres == 2)
        annee += annee < 50 ? 2000 : 1900;
    else if (chiffres == 3)
        annee += 1900;

    /* Heure : HH:MM ou HH:MM:SS. */
    int h = 0, m = 0, s = 0;
    const char *t = mots[i++];
    if (!(isdigit((unsigned char)t[0]) && isdigit((unsigned char)t[1]) && t[2] == ':'
          && isdigit((unsigned char)t[3]) && isdigit((unsigned char)t[4])))
        return SM_ERR_FORMAT;
    h = (t[0] - '0') * 10 + (t[1] - '0');
    m = (t[3] - '0') * 10 + (t[4] - '0');
    if (t[5] == ':') {
        if (!(isdigit((unsigned char)t[6]) && isdigit((unsigned char)t[7]) && t[8] == '\0'))
            return SM_ERR_FORMAT;
        s = (t[6] - '0') * 10 + (t[7] - '0');
    } else if (t[5] != '\0') {
        return SM_ERR_FORMAT;
    }
    if (h > 23 || m > 59 || s > 60)
        return SM_ERR_FORMAT;
    if (s == 60)
        s = 59;   /* seconde intercalaire */

    int decalage = 60;   /* sans fuseau : heure de Tunis, +0100 (PH1-date-sans-fuseau) */
    *sans_fuseau = i >= nb;
    if (i < nb && !lire_fuseau(mots[i++], &decalage))
        return SM_ERR_FORMAT;
    if (!temps_date_valide(annee, mois, jour))
        return SM_ERR_FORMAT;

    *utc = temps_jours_depuis_epoque(annee, mois, jour) * 86400 + h * 3600 + m * 60 + s
         - (int64_t)decalage * 60;
    return SM_OK;
}

int date_rfc5322(const char *valeur, int64_t *utc)
{
    int sans_fuseau;
    return analyser(valeur, utc, &sans_fuseau);
}

int date_rfc5322_sans_fuseau(const char *valeur)
{
    int64_t utc;
    int sans_fuseau = 0;
    return analyser(valeur, &utc, &sans_fuseau) == SM_OK && sans_fuseau;
}

int date_de_received(const char *valeur, int64_t *utc)
{
    const char *point_virgule = strrchr(valeur, ';');
    if (point_virgule == NULL)
        return SM_ERR_FORMAT;
    return date_rfc5322(point_virgule + 1, utc);
}
