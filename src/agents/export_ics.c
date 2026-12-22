/* export_ics.c — écriture d'un calendrier iCalendar (voir export_ics.h). */
#include "agents/export_ics.h"

#include "agents/echeances.h"
#include "util/erreurs.h"
#include "util/temps.h"
#include "util/utf8.h"

#include <stdio.h>
#include <string.h>

#define AN_10000 253402300800LL   /* 10000-01-01T00:00:00Z */

/* Ajoute la ligne logique l (UTF-8 valide) à sortie, pliée, terminée par CRLF. */
static int plier(Chaine *sortie, const char *l, size_t n)
{
    size_t ligne = 0;
    for (size_t i = 0; i < n;) {
        size_t k = utf8_sequence_valide((const unsigned char *)l + i, n - i);
        if (k == 0)
            k = 1;   /* impossible : la ligne a été nettoyée */
        if (ligne + k > EXPORT_ICS_LIGNE_OCTETS) {
            if (chaine_ajouter(sortie, "\r\n ", 3) != SM_OK)
                return SM_ERR_MEMOIRE;
            ligne = 1;
        }
        if (chaine_ajouter(sortie, l + i, k) != SM_OK)
            return SM_ERR_MEMOIRE;
        ligne += k;
        i += k;
    }
    return chaine_ajouter(sortie, "\r\n", 2) == SM_OK ? SM_OK : SM_ERR_MEMOIRE;
}

/* Ajoute à l le texte t échappé (TEXT, RFC 5545 §3.3.11). */
static int echapper(Chaine *l, const char *t)
{
    const unsigned char *u = (const unsigned char *)t;
    size_t n = strlen(t);
    int code = SM_OK;
    for (size_t i = 0; code == SM_OK && i < n;) {
        unsigned char o = u[i];
        size_t k = utf8_sequence_valide(u + i, n - i);
        if (k == 0) {
            code = chaine_ajouter(l, "\xEF\xBF\xBD", 3);
            i++;
            continue;
        }
        if (o == '\\' || o == ';' || o == ',') {
            char e[2] = { '\\', (char)o };
            code = chaine_ajouter(l, e, 2);
        } else if (o == '\n') {
            code = chaine_ajouter(l, "\\n", 2);
        } else if (o == '\r') {
            /* CRLF → \n ; un CR seul disparaît. */
        } else if (o < 0x20 || o == 0x7F) {
            code = chaine_ajouter_octet(l, ' ');
        } else {
            code = chaine_ajouter(l, u + i, k);
        }
        i += k;
    }
    return code == SM_OK ? SM_OK : SM_ERR_MEMOIRE;
}

/* « NOM:valeur » ou « NOM:texte échappé », plié. */
static int propriete(Chaine *sortie, Chaine *l, const char *nom, const char *valeur, int texte)
{
    chaine_vider(l);
    if (chaine_ajouter_texte(l, nom) != SM_OK || chaine_ajouter_octet(l, ':') != SM_OK)
        return SM_ERR_MEMOIRE;
    int code = texte ? echapper(l, valeur) : (chaine_ajouter_texte(l, valeur) == SM_OK ? SM_OK : SM_ERR_MEMOIRE);
    return code == SM_OK ? plier(sortie, l->donnees, l->taille) : code;
}

/* « AAAAMMJJTHHMMSSZ » */
static void instant_utc(int64_t t, char sortie[17])
{
    char iso[21];
    temps_iso_utc(t, iso);
    snprintf(sortie, 17, "%.4s%.2s%.2sT%.2s%.2s%.2sZ", iso, iso + 5, iso + 8, iso + 11, iso + 14, iso + 17);
}

/* « AAAAMMJJ » du jour (depuis 1970) j. */
static void date_jour(int64_t j, char sortie[9])
{
    char iso[21];
    temps_iso_utc(j * 86400, iso);
    snprintf(sortie, 9, "%.4s%.2s%.2s", iso, iso + 5, iso + 8);
}

static int dans_les_bornes(int64_t t)
{
    return t >= 0 && t < AN_10000 - 86400;   /* marge : le lendemain d'une journée reste lisible */
}

static int ecrire_evenement(Chaine *sortie, Chaine *l, const FicheEvenement *e, const char *dtstamp)
{
    char tampon[64];
    int code = plier(sortie, "BEGIN:VEVENT", 12);
    snprintf(tampon, sizeof tampon, "%lld@" EXPORT_ICS_DOMAINE_UID, (long long)e->id);
    if (code == SM_OK)
        code = propriete(sortie, l, "UID", tampon, 0);
    if (code == SM_OK)
        code = propriete(sortie, l, "DTSTAMP", dtstamp, 0);
    if (e->journee) {
        int64_t jd = (e->debut + TEMPS_DECALAGE_TUNIS) / 86400;
        int64_t jf = jd + 1;
        if (e->fin > e->debut) {
            int64_t f = (e->fin + TEMPS_DECALAGE_TUNIS + 86399) / 86400;   /* arrondi au jour suivant */
            if (f > jd)
                jf = f;
        }
        char d[9];
        date_jour(jd, d);
        if (code == SM_OK)
            code = propriete(sortie, l, "DTSTART;VALUE=DATE", d, 0);
        date_jour(jf, d);
        if (code == SM_OK)
            code = propriete(sortie, l, "DTEND;VALUE=DATE", d, 0);
    } else {
        char d[17];
        instant_utc(e->debut, d);
        if (code == SM_OK)
            code = propriete(sortie, l, "DTSTART", d, 0);
        if (code == SM_OK && e->fin > e->debut) {
            instant_utc(e->fin, d);
            code = propriete(sortie, l, "DTEND", d, 0);
        }
    }
    const char *titre = e->titre != NULL ? e->titre : "";
    if (code == SM_OK)
        code = propriete(sortie, l, "SUMMARY", titre, 1);
    if (code == SM_OK && e->lieu != NULL && e->lieu[0] != '\0')
        code = propriete(sortie, l, "LOCATION", e->lieu, 1);
    if (code == SM_OK && (e->type == EVT_EXAMEN || e->type == EVT_DEVOIR)) {
        code = plier(sortie, "BEGIN:VALARM", 12);
        if (code == SM_OK)
            code = plier(sortie, "ACTION:DISPLAY", 14);
        if (code == SM_OK)
            code = propriete(sortie, l, "DESCRIPTION", titre[0] != '\0' ? titre : "SupMail", 1);
        if (code == SM_OK)
            code = plier(sortie, "TRIGGER:-P1D", 12);
        if (code == SM_OK)
            code = plier(sortie, "END:VALARM", 10);
    }
    if (code == SM_OK)
        code = plier(sortie, "END:VEVENT", 10);
    return code;
}

int export_ics_ecrire(const FicheEvenement *evts, size_t nb, int64_t maintenant, Chaine *sortie)
{
    if (sortie == NULL || (evts == NULL && nb > 0))
        return SM_ERR_ARGUMENT;
    static const char *const ENTETE[] = { "BEGIN:VCALENDAR", "VERSION:2.0", "PRODID:-//SupMail//SupMail//FR",
                                          "CALSCALE:GREGORIAN", "METHOD:PUBLISH" };
    int code = SM_OK;
    for (size_t i = 0; code == SM_OK && i < sizeof ENTETE / sizeof ENTETE[0]; i++)
        code = plier(sortie, ENTETE[i], strlen(ENTETE[i]));
    char dtstamp[17];
    instant_utc(dans_les_bornes(maintenant) ? maintenant : 0, dtstamp);
    Chaine l;
    chaine_init(&l);
    for (size_t i = 0; code == SM_OK && i < nb; i++) {
        const FicheEvenement *e = &evts[i];
        if (e->annule || e->retenu || !dans_les_bornes(e->debut) || (e->fin != 0 && !dans_les_bornes(e->fin)))
            continue;
        code = ecrire_evenement(sortie, &l, e, dtstamp);
    }
    chaine_liberer(&l);
    if (code == SM_OK)
        code = plier(sortie, "END:VCALENDAR", 13);
    return code;
}
