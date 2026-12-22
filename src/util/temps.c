/* temps.c — calculs de dates (voir temps.h). Algorithmes de Howard Hinnant. */
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L   /* pour localtime_r */
#endif

#include "util/temps.h"

#include <stdio.h>
#include <time.h>

int64_t temps_jours_depuis_epoque(int annee, int mois, int jour)
{
    int64_t a = annee - (mois <= 2);
    int64_t ere = (a >= 0 ? a : a - 399) / 400;
    int64_t annee_ere = a - ere * 400;                                    /* [0, 399] */
    int64_t jour_annee = (153 * (mois + (mois > 2 ? -3 : 9)) + 2) / 5 + jour - 1;
    int64_t jour_ere = annee_ere * 365 + annee_ere / 4 - annee_ere / 100 + jour_annee;
    return ere * 146097 + jour_ere - 719468;
}

static int bissextile(int annee)
{
    return (annee % 4 == 0 && annee % 100 != 0) || annee % 400 == 0;
}

int temps_date_valide(int annee, int mois, int jour)
{
    static const int JOURS[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (mois < 1 || mois > 12 || jour < 1)
        return 0;
    int max = JOURS[mois - 1] + (mois == 2 && bissextile(annee));
    return jour <= max;
}

/* Inverse de temps_jours_depuis_epoque. */
static void date_depuis_jours(int64_t z, int *annee, int *mois, int *jour)
{
    z += 719468;
    int64_t ere = (z >= 0 ? z : z - 146096) / 146097;
    int64_t jour_ere = z - ere * 146097;
    int64_t annee_ere = (jour_ere - jour_ere / 1460 + jour_ere / 36524 - jour_ere / 146096) / 365;
    int64_t jour_annee = jour_ere - (365 * annee_ere + annee_ere / 4 - annee_ere / 100);
    int64_t mp = (5 * jour_annee + 2) / 153;
    *jour = (int)(jour_annee - (153 * mp + 2) / 5 + 1);
    *mois = (int)(mp < 10 ? mp + 3 : mp - 9);
    *annee = (int)(annee_ere + ere * 400 + (*mois <= 2));
}

void temps_iso_utc(int64_t utc, char sortie[21])
{
    int64_t jours = utc >= 0 ? utc / 86400 : -((-utc + 86399) / 86400);
    int64_t secondes = utc - jours * 86400;
    int annee, mois, jour;
    date_depuis_jours(jours, &annee, &mois, &jour);
    /* Tampon large puis copie : le compilateur ne peut pas prouver les bornes des champs. */
    char tampon[64];
    snprintf(tampon, sizeof tampon, "%04d-%02d-%02dT%02d:%02d:%02dZ", annee, mois, jour,
             (int)(secondes / 3600), (int)(secondes / 60 % 60), (int)(secondes % 60));
    snprintf(sortie, 21, "%.20s", tampon);
}

void temps_local_court(int64_t utc, char sortie[17])
{
    time_t t = (time_t)utc;
    struct tm tm_local;
#if defined(_WIN32)
    if (localtime_s(&tm_local, &t) != 0) {
#else
    if (localtime_r(&t, &tm_local) == NULL) {
#endif
        snprintf(sortie, 17, "0000-00-00 00:00");
        return;
    }
    char tampon[64];
    snprintf(tampon, sizeof tampon, "%04d-%02d-%02d %02d:%02d", tm_local.tm_year + 1900,
             tm_local.tm_mon + 1, tm_local.tm_mday, tm_local.tm_hour, tm_local.tm_min);
    snprintf(sortie, 17, "%.16s", tampon);
}

int64_t temps_minuit_tunis(int64_t utc)
{
    int64_t t = utc + TEMPS_DECALAGE_TUNIS;
    int64_t jours = t >= 0 ? t / 86400 : -((-t + 86399) / 86400);
    return jours * 86400 - TEMPS_DECALAGE_TUNIS;
}

int temps_jour_tunis(const char *s, int64_t *minuit)
{
    if (s == NULL)
        return 0;
    for (int i = 0; i < 10; i++) {
        int tiret = i == 4 || i == 7;
        if (tiret ? s[i] != '-' : (s[i] < '0' || s[i] > '9'))
            return 0;
    }
    if (s[10] != '\0' || s[0] == '0')
        return 0;
    int annee = (s[0] - '0') * 1000 + (s[1] - '0') * 100 + (s[2] - '0') * 10 + (s[3] - '0');
    int mois = (s[5] - '0') * 10 + (s[6] - '0');
    int jour = (s[8] - '0') * 10 + (s[9] - '0');
    if (!temps_date_valide(annee, mois, jour))
        return 0;
    *minuit = temps_jours_depuis_epoque(annee, mois, jour) * 86400 - TEMPS_DECALAGE_TUNIS;
    return 1;
}
