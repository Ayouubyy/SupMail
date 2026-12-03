/* test_ics.c — lecture des invitations iCalendar (.ics). */
#include "mini_test.h"
#include "outils_test.h"
#include "agents/ics.h"
#include "mime/email.h"
#include "util/arene.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/sha256.h"
#include "util/temps.h"
#include "util/utf8.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Secondes UTC du moment donné (champs en UTC). */
static int64_t utc(int annee, int mois, int jour, int h, int mi, int s)
{
    return temps_jours_depuis_epoque(annee, mois, jour) * 86400 + h * 3600 + mi * 60 + s;
}

static int analyser(Arene *a, const char *texte, const char *methode, EvenementIcs **e, size_t *nb)
{
    return ics_analyser(a, (const unsigned char *)texte, strlen(texte), methode, e, nb);
}

/* Invitation telle qu'Outlook (Exchange) l'écrit : VTIMEZONE Windows sans heure d'été (STANDARD
 * et DAYLIGHT identiques, DTSTART en 1601), TZID entre guillemets, lignes pliées (dont une avec
 * deux espaces), paramètres LANGUAGE, propriétés X-MICROSOFT-*, rappel VALARM. */
static const char *const OUTLOOK =
    "BEGIN:VCALENDAR\r\n"
    "METHOD:REQUEST\r\n"
    "PRODID:Microsoft Exchange Server 2010\r\n"
    "VERSION:2.0\r\n"
    "BEGIN:VTIMEZONE\r\n"
    "TZID:W. Central Africa Standard Time\r\n"
    "BEGIN:STANDARD\r\n"
    "DTSTART:16010101T000000\r\n"
    "TZOFFSETFROM:+0100\r\n"
    "TZOFFSETTO:+0100\r\n"
    "END:STANDARD\r\n"
    "BEGIN:DAYLIGHT\r\n"
    "DTSTART:16010101T000000\r\n"
    "TZOFFSETFROM:+0100\r\n"
    "TZOFFSETTO:+0100\r\n"
    "END:DAYLIGHT\r\n"
    "END:VTIMEZONE\r\n"
    "BEGIN:VEVENT\r\n"
    "ORGANIZER;CN=\"Scolarité SUP'COM\":mailto:scolarite@supcom.tn\r\n"
    "ATTENDEE;ROLE=REQ-PARTICIPANT;PARTSTAT=NEEDS-ACTION;RSVP=TRUE;CN=Etudiant Ex\r\n"
    " emple:mailto:etudiant@supcom.tn\r\n"
    "DESCRIPTION;LANGUAGE=fr-FR:Bonjour\\,\\n\\nLe devoir surveillé de Réseaux aura\r\n"
    "  lieu en salle B12 (2e étage).\\n\\nCordialement\\,\\nLa scolarité\\n\r\n"
    "UID:040000008200E00074C5B7101A82E00800000000D0C4B3A2F16ADB01000000000000000\r\n"
    " 010000000A1B2C3D4E5F60718293A4B5C6D7E8F90\r\n"
    "SUMMARY;LANGUAGE=fr-FR:DS Réseaux – 2e année\r\n"
    "DTSTART;TZID=\"W. Central Africa Standard Time\":20261210T090000\r\n"
    "DTEND;TZID=\"W. Central Africa Standard Time\":20261210T103000\r\n"
    "CLASS:PUBLIC\r\n"
    "PRIORITY:5\r\n"
    "DTSTAMP:20261203T101500Z\r\n"
    "TRANSP:OPAQUE\r\n"
    "STATUS:CONFIRMED\r\n"
    "SEQUENCE:0\r\n"
    "LOCATION;LANGUAGE=fr-FR:Salle B12\r\n"
    "X-ALT-DESC;FMTTYPE=text/html:<html><body><p>Bonjour\\,</p><p>Le devoir surve\r\n"
    " illé de Réseaux aura lieu en salle B12.</p></body></html>\r\n"
    "X-MICROSOFT-CDO-APPT-SEQUENCE:0\r\n"
    "X-MICROSOFT-CDO-OWNERAPPTID:2120000000\r\n"
    "X-MICROSOFT-CDO-BUSYSTATUS:TENTATIVE\r\n"
    "X-MICROSOFT-CDO-INTENDEDSTATUS:BUSY\r\n"
    "X-MICROSOFT-CDO-ALLDAYEVENT:FALSE\r\n"
    "X-MICROSOFT-CDO-IMPORTANCE:1\r\n"
    "X-MICROSOFT-CDO-INSTTYPE:0\r\n"
    "X-MICROSOFT-DONOTFORWARDMEETING:FALSE\r\n"
    "X-MICROSOFT-DISALLOW-COUNTER:FALSE\r\n"
    "X-MICROSOFT-REQUESTEDATTENDANCEMODE:DEFAULT\r\n"
    "X-MICROSOFT-ISRESPONSEREQUESTED:TRUE\r\n"
    "BEGIN:VALARM\r\n"
    "DESCRIPTION:REMINDER\r\n"
    "TRIGGER;RELATED=START:-PT15M\r\n"
    "ACTION:DISPLAY\r\n"
    "END:VALARM\r\n"
    "END:VEVENT\r\n"
    "END:VCALENDAR\r\n";

/* Fixture 08 : la macro joint un VCALENDAR vide (aucun événement). */
static void test_ics_fixture_08_vide(void)
{
    int code;
    Email *e = mt_charger_fixture("08-capture-macro-reunion.eml", &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    VERIFIER(e != NULL && e->nb_pieces == 1);
    if (e == NULL || e->nb_pieces != 1) {
        email_liberer(e);
        return;
    }
    VERIFIER_EGAL_TEXTE(e->pieces[0].type_declare, "text/calendar");
    EvenementIcs *evts = (EvenementIcs *)1;
    size_t nb = 99;
    VERIFIER_EGAL_ENTIER(ics_analyser(e->arene, e->pieces[0].donnees, e->pieces[0].taille,
                                      "REQUEST", &evts, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 0);
    VERIFIER(evts == NULL);
    email_liberer(e);
}

static void test_ics_outlook_invitation(void)
{
    Arene *a = arene_creer(0);
    EvenementIcs *e = NULL;
    size_t nb = 0;
    VERIFIER_EGAL_ENTIER(analyser(a, OUTLOOK, "REQUEST", &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 1);
    if (nb == 1) {
        VERIFIER_EGAL_TEXTE(e[0].uid, "040000008200E00074C5B7101A82E00800000000D0C4B3A2F16ADB0100000000"
                                      "0000000010000000A1B2C3D4E5F60718293A4B5C6D7E8F90");
        VERIFIER_EGAL_TEXTE(e[0].titre, "DS Réseaux – 2e année");
        VERIFIER_EGAL_TEXTE(e[0].lieu, "Salle B12");
        VERIFIER_EGAL_TEXTE(e[0].description,
                            "Bonjour,\n\nLe devoir surveillé de Réseaux aura lieu en salle B12 "
                            "(2e étage).\n\nCordialement,\nLa scolarité\n");
        VERIFIER_EGAL_ENTIER(e[0].debut, utc(2026, 12, 10, 8, 0, 0));
        VERIFIER_EGAL_ENTIER(e[0].fin, utc(2026, 12, 10, 9, 30, 0));
        VERIFIER_EGAL_ENTIER(e[0].journee, 0);
        VERIFIER_EGAL_ENTIER(e[0].annule, 0);
        VERIFIER_EGAL_ENTIER(e[0].sequence, 0);
        VERIFIER_EGAL_ENTIER(e[0].type, EVT_EXAMEN);
    }
    arene_liberer(a);
}

/* Le même fichier en LF seul, et avec un TZID sans guillemets (autre forme vue chez Outlook). */
static void test_ics_outlook_lf_et_tzid_nu(void)
{
    Chaine c;
    chaine_init(&c);
    for (const char *p = OUTLOOK; *p != '\0'; p++)
        if (*p != '\r')
            chaine_ajouter_octet(&c, (unsigned char)*p);
    VERIFIER(!c.echec);
    Arene *a = arene_creer(0);
    EvenementIcs *e = NULL;
    size_t nb = 0;
    VERIFIER_EGAL_ENTIER(analyser(a, c.donnees, NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 1);
    if (nb == 1) {
        VERIFIER_EGAL_ENTIER(e[0].debut, utc(2026, 12, 10, 8, 0, 0));
        VERIFIER_EGAL_TEXTE(e[0].titre, "DS Réseaux – 2e année");
    }

    const char *nu =
        "BEGIN:VCALENDAR\r\n"
        "BEGIN:VTIMEZONE\r\nTZID:Arabic Standard Time\r\n"
        "BEGIN:STANDARD\r\nDTSTART:16010101T000000\r\nTZOFFSETFROM:+0300\r\nTZOFFSETTO:+0300\r\n"
        "END:STANDARD\r\nEND:VTIMEZONE\r\n"
        "BEGIN:VEVENT\r\nUID:nu\r\n"
        "DTSTART;TZID=Arabic Standard Time:20261210T090000\r\n"
        "END:VEVENT\r\nEND:VCALENDAR\r\n";
    VERIFIER_EGAL_ENTIER(analyser(a, nu, NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 1);
    if (nb == 1) {
        VERIFIER_EGAL_ENTIER(e[0].debut, utc(2026, 12, 10, 6, 0, 0));
        VERIFIER_EGAL_ENTIER(e[0].fin, e[0].debut);
        VERIFIER_EGAL_TEXTE(e[0].titre, "");
        VERIFIER_EGAL_TEXTE(e[0].lieu, "");
        VERIFIER_EGAL_TEXTE(e[0].description, "");
        VERIFIER_EGAL_ENTIER(e[0].type, EVT_AUTRE);
    }
    arene_liberer(a);
    chaine_liberer(&c);
}

#define CAL(corps) "BEGIN:VCALENDAR\r\n" corps "END:VCALENDAR\r\n"
#define EVT(corps) "BEGIN:VEVENT\r\n" corps "END:VEVENT\r\n"

/* Analyse un fichier qui doit donner exactement un événement ; renvoie NULL sinon. */
static EvenementIcs *un_evenement(Arene *a, const char *texte, const char *methode)
{
    EvenementIcs *e = NULL;
    size_t nb = 0;
    int code = analyser(a, texte, methode, &e, &nb);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 1);
    return code == SM_OK && nb == 1 ? e : NULL;
}

static void test_ics_utc_et_flottant(void)
{
    Arene *a = arene_creer(0);
    EvenementIcs *e = un_evenement(a, CAL(EVT("DTSTART:20261215T130000Z\r\nDTEND:20261215T150000Z\r\n")), NULL);
    if (e != NULL) {
        VERIFIER_EGAL_ENTIER(e->debut, utc(2026, 12, 15, 13, 0, 0));
        VERIFIER_EGAL_ENTIER(e->fin, utc(2026, 12, 15, 15, 0, 0));
        VERIFIER_EGAL_ENTIER(e->journee, 0);
    }
    /* Heure flottante : Africa/Tunis (UTC+1). */
    e = un_evenement(a, CAL(EVT("DTSTART:20261215T140000\r\n")), NULL);
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->debut, utc(2026, 12, 15, 13, 0, 0));
    /* Z l'emporte sur un TZID (qui ne doit pas s'y appliquer). */
    e = un_evenement(a, CAL(EVT("DTSTART;TZID=Romance Standard Time:20261215T130000Z\r\n")), NULL);
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->debut, utc(2026, 12, 15, 13, 0, 0));
    /* Minuscules acceptées (t, z). */
    e = un_evenement(a, CAL(EVT("dtstart:20261215t130000z\r\n")), NULL);
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->debut, utc(2026, 12, 15, 13, 0, 0));
    arene_liberer(a);
}

static void test_ics_date_seule(void)
{
    Arene *a = arene_creer(0);
    EvenementIcs *e = un_evenement(a, CAL(EVT("DTSTART;VALUE=DATE:20261220\r\nDTEND;VALUE=DATE:20261222\r\n")), NULL);
    if (e != NULL) {
        VERIFIER_EGAL_ENTIER(e->journee, 1);
        VERIFIER_EGAL_ENTIER(e->debut, utc(2026, 12, 19, 23, 0, 0));   /* minuit à Tunis */
        VERIFIER_EGAL_ENTIER(e->fin, utc(2026, 12, 21, 23, 0, 0));
    }
    /* Sans DTEND : un jour ; sans VALUE=DATE mais 8 chiffres : date seule aussi. */
    e = un_evenement(a, CAL(EVT("DTSTART:20261220\r\n")), NULL);
    if (e != NULL) {
        VERIFIER_EGAL_ENTIER(e->journee, 1);
        VERIFIER_EGAL_ENTIER(e->debut, utc(2026, 12, 19, 23, 0, 0));
        VERIFIER_EGAL_ENTIER(e->fin, utc(2026, 12, 20, 23, 0, 0));
    }
    /* Durée explicite. */
    e = un_evenement(a, CAL(EVT("DTSTART;VALUE=DATE:20261220\r\nDURATION:P3D\r\n")), NULL);
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->fin, utc(2026, 12, 22, 23, 0, 0));
    /* Fin qui n'est pas après le début (DTEND le même jour ou avant, durée nulle ou négative) :
     * la journée entière quand même, pour qu'une échéance du jour ne soit pas déjà passée à
     * minuit (décision R7). */
    static const char *const sans_duree[] = {
        "DTEND;VALUE=DATE:20261220\r\n", "DTEND;VALUE=DATE:20261201\r\n", "DURATION:PT0S\r\n",
        "DURATION:-P1D\r\n", "DTEND:20261219T200000Z\r\n",
    };
    for (size_t i = 0; i < sizeof sans_duree / sizeof sans_duree[0]; i++) {
        char texte[256];
        snprintf(texte, sizeof texte, CAL(EVT("DTSTART;VALUE=DATE:20261220\r\n%s")), sans_duree[i]);
        e = un_evenement(a, texte, NULL);
        if (e != NULL)
            VERIFIER_EGAL_ENTIER(e->fin, utc(2026, 12, 20, 23, 0, 0));
    }
    /* Fin dans la journée, après le début : gardée. */
    e = un_evenement(a, CAL(EVT("DTSTART;VALUE=DATE:20261220\r\nDTEND:20261220T120000Z\r\n")), NULL);
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->fin, utc(2026, 12, 20, 12, 0, 0));
    arene_liberer(a);
}

static void test_ics_tzid_sans_vtimezone(void)
{
    Arene *a = arene_creer(0);
    EvenementIcs *e = un_evenement(a, CAL(EVT("DTSTART;TZID=Pacific Standard Time:20261215T140000\r\n")), NULL);
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->debut, utc(2026, 12, 15, 13, 0, 0));   /* Tunis par défaut */
    e = un_evenement(a, CAL(EVT("DTSTART;TZID=UTC:20261215T140000\r\n")), NULL);
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->debut, utc(2026, 12, 15, 14, 0, 0));
    e = un_evenement(a, CAL(EVT("DTSTART;TZID=\"Etc/GMT\":20261215T140000\r\n")), NULL);
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->debut, utc(2026, 12, 15, 14, 0, 0));
    /* Un VTIMEZONE sans observance utilisable : Tunis. */
    e = un_evenement(a, CAL("BEGIN:VTIMEZONE\r\nTZID:Vide\r\nEND:VTIMEZONE\r\n"
                            EVT("DTSTART;TZID=Vide:20261215T140000\r\n")), NULL);
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->debut, utc(2026, 12, 15, 13, 0, 0));
    arene_liberer(a);
}

/* Fuseau avec heure d'été, comme Outlook l'écrit (RRULE annuelle, INTERVAL=1, DTSTART en 1601). */
#define ROMANCE \
    "BEGIN:VTIMEZONE\r\n" \
    "TZID:Romance Standard Time\r\n" \
    "BEGIN:STANDARD\r\n" \
    "DTSTART:16010101T030000\r\n" \
    "TZOFFSETFROM:+0200\r\n" \
    "TZOFFSETTO:+0100\r\n" \
    "RRULE:FREQ=YEARLY;INTERVAL=1;BYDAY=-1SU;BYMONTH=10\r\n" \
    "END:STANDARD\r\n" \
    "BEGIN:DAYLIGHT\r\n" \
    "DTSTART:16010101T020000\r\n" \
    "TZOFFSETFROM:+0100\r\n" \
    "TZOFFSETTO:+0200\r\n" \
    "RRULE:FREQ=YEARLY;INTERVAL=1;BYDAY=-1SU;BYMONTH=3\r\n" \
    "END:DAYLIGHT\r\n" \
    "END:VTIMEZONE\r\n"

#define EVT_TZ(tz, quand) EVT("DTSTART;TZID=" tz ":" quand "\r\n")

static void test_ics_fuseau_heure_ete(void)
{
    Arene *a = arene_creer(0);
    EvenementIcs *e = NULL;
    size_t nb = 0;
    const char *texte = CAL(ROMANCE
                            EVT_TZ("Romance Standard Time", "20260715T100000")
                            EVT_TZ("Romance Standard Time", "20260115T100000")
                            EVT_TZ("Romance Standard Time", "20260329T013000")
                            EVT_TZ("Romance Standard Time", "20260329T033000")
                            EVT_TZ("Romance Standard Time", "20261025T013000")
                            EVT_TZ("Romance Standard Time", "20261025T040000"));
    VERIFIER_EGAL_ENTIER(analyser(a, texte, NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 6);
    if (nb == 6) {
        VERIFIER_EGAL_ENTIER(e[0].debut, utc(2026, 7, 15, 8, 0, 0));     /* été : +2 */
        VERIFIER_EGAL_ENTIER(e[1].debut, utc(2026, 1, 15, 9, 0, 0));     /* hiver : +1 */
        VERIFIER_EGAL_ENTIER(e[2].debut, utc(2026, 3, 29, 0, 30, 0));    /* avant 2 h le 29 mars */
        VERIFIER_EGAL_ENTIER(e[3].debut, utc(2026, 3, 29, 1, 30, 0));    /* après */
        VERIFIER_EGAL_ENTIER(e[4].debut, utc(2026, 10, 24, 23, 30, 0));  /* avant 3 h le 25 octobre */
        VERIFIER_EGAL_ENTIER(e[5].debut, utc(2026, 10, 25, 3, 0, 0));
    }

    /* Règle « deuxième dimanche » écrite avec BYMONTHDAY, et « premier dimanche » (1SU). */
    texte = CAL("BEGIN:VTIMEZONE\r\nTZID:Test/Deuxieme-Dimanche\r\n"
                "BEGIN:DAYLIGHT\r\nDTSTART:20070311T020000\r\n"
                "RRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=SU;BYMONTHDAY=8,9,10,11,12,13,14\r\n"
                "TZOFFSETFROM:-0500\r\nTZOFFSETTO:-0400\r\nEND:DAYLIGHT\r\n"
                "BEGIN:STANDARD\r\nDTSTART:20071104T020000\r\n"
                "RRULE:FREQ=YEARLY;BYMONTH=11;BYDAY=1SU\r\n"
                "TZOFFSETFROM:-0400\r\nTZOFFSETTO:-0500\r\nEND:STANDARD\r\n"
                "END:VTIMEZONE\r\n"
                EVT_TZ("Test/Deuxieme-Dimanche", "20260308T030000")
                EVT_TZ("Test/Deuxieme-Dimanche", "20260307T120000")
                EVT_TZ("Test/Deuxieme-Dimanche", "20261101T013000")
                EVT_TZ("Test/Deuxieme-Dimanche", "20261101T030000"));
    VERIFIER_EGAL_ENTIER(analyser(a, texte, NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 4);
    if (nb == 4) {
        VERIFIER_EGAL_ENTIER(e[0].debut, utc(2026, 3, 8, 7, 0, 0));
        VERIFIER_EGAL_ENTIER(e[1].debut, utc(2026, 3, 7, 17, 0, 0));
        VERIFIER_EGAL_ENTIER(e[2].debut, utc(2026, 11, 1, 5, 30, 0));
        VERIFIER_EGAL_ENTIER(e[3].debut, utc(2026, 11, 1, 8, 0, 0));
    }

    /* Observances sans RRULE : celle dont le DTSTART est le plus récent l'emporte ; avant toutes,
     * la première STANDARD. */
    texte = CAL("BEGIN:VTIMEZONE\r\nTZID:Test/Historique\r\n"
                "BEGIN:STANDARD\r\nDTSTART:19700101T000000\r\nTZOFFSETTO:+0100\r\nEND:STANDARD\r\n"
                "BEGIN:STANDARD\r\nDTSTART:20300101T000000\r\nTZOFFSETTO:+0300\r\nEND:STANDARD\r\n"
                "END:VTIMEZONE\r\n"
                EVT_TZ("Test/Historique", "20260601T120000")
                EVT_TZ("Test/Historique", "20310601T120000")
                EVT_TZ("Test/Historique", "19600601T120000"));
    VERIFIER_EGAL_ENTIER(analyser(a, texte, NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 3);
    if (nb == 3) {
        VERIFIER_EGAL_ENTIER(e[0].debut, utc(2026, 6, 1, 11, 0, 0));
        VERIFIER_EGAL_ENTIER(e[1].debut, utc(2031, 6, 1, 9, 0, 0));
        VERIFIER_EGAL_ENTIER(e[2].debut, utc(1960, 6, 1, 11, 0, 0));
    }
    arene_liberer(a);
}

/* Fuseau historique (la Tunisie a eu une heure d'été de 2006 à 2008) : UNTIL arrête les règles. */
static void test_ics_fuseau_until(void)
{
    Arene *a = arene_creer(0);
    EvenementIcs *e = NULL;
    size_t nb = 0;
    const char *texte = CAL(
        "BEGIN:VTIMEZONE\r\nTZID:Test/Tunis-2006\r\n"
        "BEGIN:STANDARD\r\nDTSTART:19700101T000000\r\nTZOFFSETFROM:+0100\r\nTZOFFSETTO:+0100\r\nEND:STANDARD\r\n"
        "BEGIN:DAYLIGHT\r\nDTSTART:20060326T020000\r\nTZOFFSETFROM:+0100\r\nTZOFFSETTO:+0200\r\n"
        "RRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=-1SU;UNTIL=20080330T010000Z\r\nEND:DAYLIGHT\r\n"
        "BEGIN:STANDARD\r\nDTSTART:20061029T030000\r\nTZOFFSETFROM:+0200\r\nTZOFFSETTO:+0100\r\n"
        "RRULE:FREQ=YEARLY;BYMONTH=10;BYDAY=-1SU;UNTIL=20081026T010000Z\r\nEND:STANDARD\r\n"
        "END:VTIMEZONE\r\n"
        EVT_TZ("Test/Tunis-2006", "20080715T120000")
        EVT_TZ("Test/Tunis-2006", "20081215T120000")
        EVT_TZ("Test/Tunis-2006", "20260715T120000")
        EVT_TZ("Test/Tunis-2006", "20050715T120000")
        EVT_TZ("Test/Tunis-2006", "20090715T120000"));
    VERIFIER_EGAL_ENTIER(analyser(a, texte, NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 5);
    if (nb == 5) {
        VERIFIER_EGAL_ENTIER(e[0].debut, utc(2008, 7, 15, 10, 0, 0));    /* été 2008 : +2 */
        VERIFIER_EGAL_ENTIER(e[1].debut, utc(2008, 12, 15, 11, 0, 0));
        VERIFIER_EGAL_ENTIER(e[2].debut, utc(2026, 7, 15, 11, 0, 0));    /* plus d'heure d'été */
        VERIFIER_EGAL_ENTIER(e[3].debut, utc(2005, 7, 15, 11, 0, 0));    /* pas encore */
        VERIFIER_EGAL_ENTIER(e[4].debut, utc(2009, 7, 15, 11, 0, 0));    /* 29 mars 2009 après UNTIL */
    }

    /* Heure d'hiver dès le dernier dimanche d'octobre ; « été » selon la règle essayée, qui donne
     * le 6 décembre 2026 si elle est comprise. Le 15 décembre est donc à +2 avec une règle
     * comprise, à +1 avec une règle ignorée (seul compte alors le DTSTART de 1980). */
    static const struct { const char *regle; int comprise; } regles[] = {
        { "FREQ=YEARLY;BYMONTH=12;BYDAY=1SU", 1 },
        { "freq=yearly;interval=1;bymonth=12;byday=+1su;wkst=MO;", 1 },
        { "FREQ=YEARLY;BYMONTH=12;BYDAY=SU;BYMONTHDAY=-31,2,3,4,5,6,7", 1 },
        { "FREQ=YEARLY;BYMONTH=11,12;BYDAY=1SU", 1 },
        { "FREQ=YEARLY;BYMONTH=12;BYDAY=1SU;UNTIL=20201231T000000Z", 0 },   /* terminée */
        { "FREQ=MONTHLY;BYMONTH=12;BYDAY=1SU", 0 },
        { "FREQ=YEARLY;INTERVAL=2;BYMONTH=12;BYDAY=1SU", 0 },
        { "FREQ=YEARLY;BYMONTH=12;BYDAY=1XX", 0 },
        { "FREQ=YEARLY;BYMONTH=12;BYDAY=0SU", 0 },
        { "FREQ=YEARLY;BYMONTH=12;BYDAY=S", 0 },
        { "FREQ=YEARLY;BYMONTH=13;BYDAY=1SU", 0 },
        { "FREQ=YEARLY;BYMONTH;BYDAY=1SU", 0 },
        { "FREQ=YEARLY;BYMONTH=12,,11;BYDAY=1SU", 0 },
        { "FREQ=YEARLY;BYMONTH=12;BYMONTHDAY=0", 0 },
        { "FREQ=YEARLY;BYMONTH=12;BYMONTHDAY=1234", 0 },
        { "FREQ=YEARLY;BYMONTH=12;BYDAY=1SU;UNTIL=2026", 0 },
        { "BYMONTH=12;BYDAY=1SU", 0 },
        { "", 0 },
    };
    for (size_t i = 0; i < sizeof regles / sizeof regles[0]; i++) {
        char t[1024];
        snprintf(t, sizeof t, CAL("BEGIN:VTIMEZONE\r\nTZID:R\r\n"
                                  "BEGIN:STANDARD\r\nDTSTART:19700101T030000\r\nTZOFFSETTO:+0100\r\n"
                                  "RRULE:FREQ=YEARLY;BYMONTH=10;BYDAY=-1SU\r\nEND:STANDARD\r\n"
                                  "BEGIN:DAYLIGHT\r\nDTSTART:19800101T020000\r\nTZOFFSETTO:+0200\r\n"
                                  "RRULE:%s\r\nEND:DAYLIGHT\r\nEND:VTIMEZONE\r\n"
                                  EVT_TZ("R", "20261215T120000")), regles[i].regle);
        EvenementIcs *u = un_evenement(a, t, NULL);
        int64_t attendu = utc(2026, 12, 15, regles[i].comprise ? 10 : 11, 0, 0);
        if (u != NULL && u->debut != attendu)
            VERIFIER_EGAL_TEXTE(regles[i].regle, regles[i].comprise ? "(règle ignorée)" : "(règle utilisée)");
    }
    arene_liberer(a);
}

/* METHOD et VTIMEZONE placés après les VEVENT valent quand même (le fichier est lu en entier). */
static void test_ics_ordre_libre(void)
{
    Arene *a = arene_creer(0);
    EvenementIcs *e = un_evenement(a, CAL(EVT("UID:tard\r\nDTSTART;TZID=Z9:20261210T120000\r\n")
                                          "BEGIN:VTIMEZONE\r\nTZID:Z9\r\nBEGIN:STANDARD\r\n"
                                          "DTSTART:19700101T000000\r\nTZOFFSETTO:-0300\r\nEND:STANDARD\r\n"
                                          "END:VTIMEZONE\r\nMETHOD:CANCEL\r\nMETHOD:REQUEST\r\n"), NULL);
    if (e != NULL) {
        VERIFIER_EGAL_ENTIER(e->debut, utc(2026, 12, 10, 15, 0, 0));
        VERIFIER_EGAL_ENTIER(e->annule, 1);   /* le premier METHOD l'emporte */
    }
    /* VCALENDAR jamais fermé : ses événements complets restent, avec son fuseau. */
    e = un_evenement(a, "BEGIN:VCALENDAR\r\nBEGIN:VTIMEZONE\r\nTZID:Z9\r\nBEGIN:STANDARD\r\n"
                        "DTSTART:19700101T000000\r\nTZOFFSETTO:-0300\r\nEND:STANDARD\r\nEND:VTIMEZONE\r\n"
                        EVT("DTSTART;TZID=Z9:20261210T120000\r\n"), NULL);
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->debut, utc(2026, 12, 10, 15, 0, 0));
    arene_liberer(a);
}

/* Invitation Google Agenda (club étudiant) : fuseau IANA Africa/Tunis, ATTENDEE plié au milieu
 * d'un paramètre, lieu avec virgule échappée, description longue pliée. */
static void test_ics_google_invitation(void)
{
    static const char google[] =
        "BEGIN:VCALENDAR\r\n"
        "PRODID:-//Google Inc//Google Calendar 70.9054//EN\r\n"
        "VERSION:2.0\r\n"
        "CALSCALE:GREGORIAN\r\n"
        "METHOD:REQUEST\r\n"
        "BEGIN:VTIMEZONE\r\n"
        "TZID:Africa/Tunis\r\n"
        "X-LIC-LOCATION:Africa/Tunis\r\n"
        "BEGIN:STANDARD\r\n"
        "TZOFFSETFROM:+0100\r\n"
        "TZOFFSETTO:+0100\r\n"
        "TZNAME:CET\r\n"
        "DTSTART:19700101T000000\r\n"
        "END:STANDARD\r\n"
        "END:VTIMEZONE\r\n"
        "BEGIN:VEVENT\r\n"
        "DTSTART;TZID=Africa/Tunis:20261215T140000\r\n"
        "DTEND;TZID=Africa/Tunis:20261215T170000\r\n"
        "DTSTAMP:20261203T091500Z\r\n"
        "ORGANIZER;CN=Club GDG SUP'COM:mailto:gdg@supcom.tn\r\n"
        "UID:3k1v7q9a8b2c4d6e8f0g1h2i3j@google.com\r\n"
        "ATTENDEE;CUTYPE=INDIVIDUAL;ROLE=REQ-PARTICIPANT;PARTSTAT=NEEDS-ACTION;RSVP=\r\n"
        " TRUE;CN=etudiant@supcom.tn;X-NUM-GUESTS=0:mailto:etudiant@supcom.tn\r\n"
        "CREATED:20261203T091400Z\r\n"
        "DESCRIPTION:Atelier Flutter : apportez votre ordinateur portable.\\n\\nRejoi\r\n"
        " ndre avec Google Meet : https://meet.google.com/abc-defg-hij\r\n"
        "LAST-MODIFIED:20261203T091500Z\r\n"
        "LOCATION:Amphi A\\, SUP'COM\r\n"
        "SEQUENCE:0\r\n"
        "STATUS:CONFIRMED\r\n"
        "SUMMARY:Atelier Flutter – Club GDG\r\n"
        "TRANSP:OPAQUE\r\n"
        "END:VEVENT\r\n"
        "END:VCALENDAR\r\n";
    Arene *a = arene_creer(0);
    EvenementIcs *e = un_evenement(a, google, "REQUEST");
    if (e != NULL) {
        VERIFIER_EGAL_TEXTE(e->uid, "3k1v7q9a8b2c4d6e8f0g1h2i3j@google.com");
        VERIFIER_EGAL_TEXTE(e->titre, "Atelier Flutter – Club GDG");
        VERIFIER_EGAL_TEXTE(e->lieu, "Amphi A, SUP'COM");
        VERIFIER_EGAL_TEXTE(e->description, "Atelier Flutter : apportez votre ordinateur portable.\n\n"
                                            "Rejoindre avec Google Meet : https://meet.google.com/abc-defg-hij");
        VERIFIER_EGAL_ENTIER(e->debut, utc(2026, 12, 15, 13, 0, 0));
        VERIFIER_EGAL_ENTIER(e->fin, utc(2026, 12, 15, 16, 0, 0));
        VERIFIER_EGAL_ENTIER(e->annule, 0);
        VERIFIER_EGAL_ENTIER(e->type, EVT_ATELIER);
    }
    arene_liberer(a);
}

/* Un VTIMEZONE ne vaut que dans son VCALENDAR ; METHOD aussi. */
static void test_ics_plusieurs_calendriers(void)
{
    Arene *a = arene_creer(0);
    EvenementIcs *e = NULL;
    size_t nb = 0;
    const char *texte =
        CAL("METHOD:CANCEL\r\n"
            "BEGIN:VTIMEZONE\r\nTZID:Z1\r\nBEGIN:STANDARD\r\nDTSTART:19700101T000000\r\n"
            "TZOFFSETTO:+0300\r\nEND:STANDARD\r\nEND:VTIMEZONE\r\n"
            EVT("UID:a\r\nDTSTART;TZID=Z1:20261210T120000\r\n"))
        CAL("METHOD:REQUEST\r\n"
            EVT("UID:b\r\nDTSTART;TZID=Z1:20261210T120000\r\n"));
    VERIFIER_EGAL_ENTIER(analyser(a, texte, NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 2);
    if (nb == 2) {
        VERIFIER_EGAL_TEXTE(e[0].uid, "a");
        VERIFIER_EGAL_ENTIER(e[0].annule, 1);
        VERIFIER_EGAL_ENTIER(e[0].debut, utc(2026, 12, 10, 9, 0, 0));
        VERIFIER_EGAL_TEXTE(e[1].uid, "b");
        VERIFIER_EGAL_ENTIER(e[1].annule, 0);
        VERIFIER_EGAL_ENTIER(e[1].debut, utc(2026, 12, 10, 11, 0, 0));
    }
    arene_liberer(a);
}

static void test_ics_annulation(void)
{
    Arene *a = arene_creer(0);
    EvenementIcs *e = un_evenement(a, CAL("METHOD:CANCEL\r\n"
        EVT("UID:abc@supcom.tn\r\nSEQUENCE:2\r\nSTATUS:CANCELLED\r\n"
            "SUMMARY:Annulé : Atelier GDG\r\nDTSTART:20261210T140000Z\r\n")), NULL);
    if (e != NULL) {
        VERIFIER_EGAL_ENTIER(e->annule, 1);
        VERIFIER_EGAL_ENTIER(e->sequence, 2);
        VERIFIER_EGAL_ENTIER(e->type, EVT_ATELIER);
        VERIFIER_EGAL_TEXTE(e->uid, "abc@supcom.tn");
    }
    /* STATUS seul. */
    e = un_evenement(a, CAL("METHOD:REQUEST\r\n" EVT("UID:x\r\nSTATUS:cancelled\r\nDTSTART:20261210T140000Z\r\n")), NULL);
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->annule, 1);
    /* METHOD en minuscules. */
    e = un_evenement(a, CAL("METHOD:cancel\r\n" EVT("UID:x\r\nDTSTART:20261210T140000Z\r\n")), NULL);
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->annule, 1);
    /* Méthode annoncée par le Content-Type, le fichier dit REQUEST. */
    e = un_evenement(a, CAL("METHOD:REQUEST\r\n" EVT("UID:x\r\nDTSTART:20261210T140000Z\r\n")), " Cancel ");
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->annule, 1);
    e = un_evenement(a, CAL("METHOD:REQUEST\r\n" EVT("UID:x\r\nDTSTART:20261210T140000Z\r\n")), "REQUEST");
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->annule, 0);
    e = un_evenement(a, CAL(EVT("UID:x\r\nSTATUS:CONFIRMED\r\nDTSTART:20261210T140000Z\r\n")), NULL);
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->annule, 0);
    /* Annulation sans DTSTART : gardée (UID connu), debut = fin = 0. */
    e = un_evenement(a, CAL("METHOD:CANCEL\r\n" EVT("UID:sans-date\r\n")), NULL);
    if (e != NULL) {
        VERIFIER_EGAL_TEXTE(e->uid, "sans-date");
        VERIFIER_EGAL_ENTIER(e->annule, 1);
        VERIFIER_EGAL_ENTIER(e->debut, 0);
        VERIFIER_EGAL_ENTIER(e->fin, 0);
    }
    /* Sans DTSTART et non annulé, ou annulé sans UID : écarté. */
    size_t nb = 9;
    VERIFIER_EGAL_ENTIER(analyser(a, CAL(EVT("UID:x\r\nSUMMARY:Sans date\r\n")), NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 0);
    VERIFIER_EGAL_ENTIER(analyser(a, CAL("METHOD:CANCEL\r\n" EVT("SUMMARY:Sans UID\r\n")), NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 0);
    arene_liberer(a);
}

/* fin attendue pour un DTSTART à 2026-12-10T08:00:00Z suivi de la ligne donnée. */
static int64_t fin_avec(Arene *a, const char *ligne)
{
    char texte[512];
    snprintf(texte, sizeof texte, "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nDTSTART:20261210T080000Z\r\n"
                                  "%s\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n", ligne);
    EvenementIcs *e = un_evenement(a, texte, NULL);
    return e != NULL ? e->fin - e->debut : -1;
}

static void test_ics_duree(void)
{
    Arene *a = arene_creer(0);
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DURATION:PT1H30M"), 5400);
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DURATION:P1D"), 86400);
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DURATION:P2W"), 14 * 86400);
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DURATION:PT45S"), 45);
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DURATION:P1DT2H"), 93600);
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DURATION:+PT10M"), 600);
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DURATION:PT1H0M30S"), 3630);
    /* Invalides ou négatives : fin = debut. */
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DURATION:-PT1H"), 0);
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DURATION:P"), 0);
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DURATION:PT"), 0);
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DURATION:P1H"), 0);
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DURATION:PT1H2D"), 0);
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DURATION:PT1H30"), 0);
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DURATION:1H"), 0);
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DURATION:PT99999999999999999999999H"), 0);
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DURATION:P999999999W"), 0);
    /* DTEND l'emporte sur DURATION ; un DTEND antérieur donne fin = debut. */
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DTEND:20261210T090000Z\r\nDURATION:PT5H"), 3600);
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DURATION:PT5H\r\nDTEND:20261210T090000Z"), 3600);
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DTEND:20261210T070000Z"), 0);
    /* DTEND invalide : ignoré, la durée s'applique. */
    VERIFIER_EGAL_ENTIER(fin_avec(a, "DTEND:20261310T090000Z\r\nDURATION:PT2H"), 7200);
    arene_liberer(a);
}

/* 1 si s est de l'UTF-8 valide sans caractère de contrôle (sauf \n et \t si autorises). */
static int texte_propre(const char *s, int autorises)
{
    const unsigned char *p = (const unsigned char *)s;
    size_t n = strlen(s);
    for (size_t i = 0; i < n;) {
        size_t l = utf8_sequence_valide(p + i, n - i);
        if (l == 0)
            return 0;
        if (l == 1 && (p[i] < 0x20 || p[i] == 0x7F) && !(autorises && (p[i] == '\n' || p[i] == '\t')))
            return 0;
        if (l == 2 && p[i] == 0xC2 && p[i + 1] < 0xA0)
            return 0;   /* C1 : U+0080 à U+009F */
        i += l;
    }
    return 1;
}

static void test_ics_echappements(void)
{
    Arene *a = arene_creer(0);
    EvenementIcs *e = un_evenement(a, CAL(EVT(
        "DTSTART:20261210T080000Z\r\n"
        "SUMMARY:a\\\\b\\,c\\;d\\ne\\Nf\\xg\\\r\n"
        "LOCATION:  Amphi\\, bloc A  \r\n"
        "DESCRIPTION:l1\\nl2\tcol\\\\n\r\n")), NULL);
    if (e != NULL) {
        VERIFIER_EGAL_TEXTE(e->titre, "a\\b,c;d e f\\xg\\");
        VERIFIER_EGAL_TEXTE(e->lieu, "Amphi, bloc A");
        VERIFIER_EGAL_TEXTE(e->description, "l1\nl2\tcol\\n");
    }
    /* Contrôles, C1, UTF-8 invalide et NUL : jamais recopiés tels quels. */
    static const char brut[] =
        "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nDTSTART:20261210T080000Z\r\n"
        "SUMMARY:  Ex\x01" "amen \xC3\x28 \xFF" " fin\x7F\xC2\x85" "!  \r\n"
        "LOCATION:B\0" "12\r\n"
        "DESCRIPTION:x\x1B[31my\rz\\nw\0" "v\r\n"
        "UID:u\0" "id\r\n"
        "END:VEVENT\r\nEND:VCALENDAR\r\n";
    EvenementIcs *evts = NULL;
    size_t nb = 0;
    VERIFIER_EGAL_ENTIER(ics_analyser(a, (const unsigned char *)brut, sizeof brut - 1, NULL, &evts, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 1);
    if (nb == 1) {
        VERIFIER_EGAL_TEXTE(evts[0].titre, "Ex amen \xEF\xBF\xBD( \xEF\xBF\xBD fin  !");
        VERIFIER_EGAL_TEXTE(evts[0].lieu, "B 12");
        VERIFIER_EGAL_TEXTE(evts[0].description, "x [31my z\nw v");
        VERIFIER_EGAL_TEXTE(evts[0].uid, "u id");
        VERIFIER(texte_propre(evts[0].titre, 0));
        VERIFIER(texte_propre(evts[0].description, 1));
    }
    arene_liberer(a);
}

static void test_ics_pliage(void)
{
    Arene *a = arene_creer(0);
    /* Espace ou tabulation en début de ligne : suite de la ligne précédente (un seul blanc retiré). */
    EvenementIcs *e = un_evenement(a, CAL(EVT(
        "DTSTART:20261210T08\r\n 0000Z\r\n"
        "SUMMARY:Exa\r\n men\r\n\t final\r\n"
        "LOCATION:R\xC3\r\n \xA9seau\r\n")), NULL);   /* séquence UTF-8 coupée par le pliage */
    if (e != NULL) {
        VERIFIER_EGAL_ENTIER(e->debut, utc(2026, 12, 10, 8, 0, 0));
        VERIFIER_EGAL_TEXTE(e->titre, "Examen final");
        VERIFIER_EGAL_TEXTE(e->lieu, "Réseau");
    }
    /* Pliage en plein nom de propriété et de paramètre, fins de ligne LF. */
    e = un_evenement(a, "BEGIN:VCALENDAR\nBEGIN:VEVENT\nDTST\n ART;VAL\n UE=DATE:2026\n 1220\nEND:VEVENT\nEND:VCALENDAR\n", NULL);
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->journee, 1);
    /* BOM, lignes vides, pas de fin de ligne finale, BEGIN en minuscules. */
    e = un_evenement(a, "\xEF\xBB\xBF\r\n\r\nbegin:vcalendar\r\n\r\nBEGIN:VEVENT\r\nDTSTART:20261210T080000Z\r\n"
                        "END:VEVENT\r\nEND:VCALENDAR", NULL);
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->debut, utc(2026, 12, 10, 8, 0, 0));
    arene_liberer(a);
}

static void test_ics_structure(void)
{
    Arene *a = arene_creer(0);
    EvenementIcs *e = NULL;
    size_t nb = 0;
    /* VEVENT jamais fermé : écarté. */
    VERIFIER_EGAL_ENTIER(analyser(a, "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nDTSTART:20261210T080000Z\r\n", NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 0);
    /* END:VCALENDAR alors que le VEVENT est ouvert : écarté. */
    VERIFIER_EGAL_ENTIER(analyser(a, CAL("BEGIN:VEVENT\r\nDTSTART:20261210T080000Z\r\n"), NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 0);
    /* VALARM jamais fermé : END:VEVENT ferme les deux ; les propriétés du VALARM restent ignorées. */
    e = un_evenement(a, CAL("BEGIN:VEVENT\r\nDTSTART:20261210T080000Z\r\nBEGIN:VALARM\r\n"
                            "SUMMARY:Rappel\r\nDURATION:PT15M\r\nEND:VEVENT\r\n"), NULL);
    if (e != NULL) {
        VERIFIER_EGAL_TEXTE(e->titre, "");
        VERIFIER_EGAL_ENTIER(e->fin, e->debut);
    }
    /* END sans BEGIN correspondant : ignoré. */
    e = un_evenement(a, CAL("END:VALARM\r\n" EVT("END:VTODO\r\nDTSTART:20261210T080000Z\r\n")), NULL);
    VERIFIER(e != NULL);
    /* VEVENT imbriqué dans un VEVENT, VEVENT hors VCALENDAR, VTODO : ignorés. */
    VERIFIER_EGAL_ENTIER(analyser(a, CAL("BEGIN:VTODO\r\n" EVT("DTSTART:20261210T080000Z\r\n") "END:VTODO\r\n")
                                  EVT("DTSTART:20261210T080000Z\r\n"), NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 0);
    e = un_evenement(a, CAL("BEGIN:VEVENT\r\nDTSTART:20261210T080000Z\r\n"
                            EVT("DTSTART:20261211T080000Z\r\nSUMMARY:interne\r\n")
                            "SUMMARY:externe\r\nEND:VEVENT\r\n"), NULL);
    if (e != NULL) {
        VERIFIER_EGAL_TEXTE(e->titre, "externe");
        VERIFIER_EGAL_ENTIER(e->debut, utc(2026, 12, 10, 8, 0, 0));
    }
    /* Lignes mal formées ignorées ; la première propriété valide l'emporte. */
    e = un_evenement(a, CAL(EVT("DTSTART:20261210T080000Z\r\n"
                                "SUMMARY;LANGUAGE=\"fr:Guillemet non ferme\r\n"
                                "SUMMARY sans deux-points\r\n"
                                ";SUMMARY:sans nom\r\n"
                                "SUMMARY;LANGUAGE=fr\"x:param avec guillemet\r\n"
                                "SUMMARY;=fr:param sans nom\r\n"
                                "SUMMARY:Bon titre\r\n"
                                "SUMMARY:Second titre\r\n"
                                "DTSTART:20261211T080000Z\r\n")), NULL);
    if (e != NULL) {
        VERIFIER_EGAL_TEXTE(e->titre, "Bon titre");
        VERIFIER_EGAL_ENTIER(e->debut, utc(2026, 12, 10, 8, 0, 0));
    }
    /* Paramètre entre guillemets contenant « : » et « ; », valeurs multiples. */
    e = un_evenement(a, CAL(EVT("DTSTART:20261210T080000Z\r\n"
                                "SUMMARY;ALTREP=\"cid:a;b:c\";X-A=1,\"2:3\",4:Titre : ok\r\n")), NULL);
    if (e != NULL)
        VERIFIER_EGAL_TEXTE(e->titre, "Titre : ok");
    arene_liberer(a);
}

static void test_ics_format(void)
{
    Arene *a = arene_creer(0);
    EvenementIcs *e = (EvenementIcs *)1;
    size_t nb = 5;
    VERIFIER_EGAL_ENTIER(analyser(a, "", NULL, &e, &nb), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(nb, 0);
    VERIFIER(e == NULL);
    VERIFIER_EGAL_ENTIER(analyser(a, "\r\n\r\n", NULL, &e, &nb), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(analyser(a, "Bonjour\r\nBEGIN:VCALENDAR\r\nEND:VCALENDAR\r\n", NULL, &e, &nb), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(analyser(a, "BEGIN:VEVENT\r\nEND:VEVENT\r\n", NULL, &e, &nb), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(analyser(a, "BEGIN:VCALENDARX\r\n", NULL, &e, &nb), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(ics_analyser(a, NULL, 0, NULL, &e, &nb), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(ics_analyser(a, NULL, 3, NULL, &e, &nb), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(ics_analyser(NULL, (const unsigned char *)"x", 1, NULL, &e, &nb), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(ics_analyser(a, (const unsigned char *)"x", 1, NULL, NULL, &nb), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(ics_analyser(a, (const unsigned char *)"x", 1, NULL, &e, NULL), SM_ERR_ARGUMENT);
    /* Hors d'un VCALENDAR, rien n'est lu (ce n'est pas une erreur). */
    VERIFIER_EGAL_ENTIER(analyser(a, CAL("") "bruit\r\n" EVT("DTSTART:20261210T080000Z\r\n"), NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 0);
    arene_liberer(a);
}

static void test_ics_dates_invalides(void)
{
    static const char *const invalides[] = {
        "20261332T080000Z", "20260229T080000Z", "20261210T250000Z", "20261210T086000Z",
        "20261210T080000Zx", "2026121", "20261210T0800Z", "20261210X080000", "2026-12-10",
        "", "202612100", "+0261210T080000Z", "20261210T08 000Z", "00001210T080000Z", NULL
    };
    Arene *a = arene_creer(0);
    for (size_t i = 0; invalides[i] != NULL; i++) {
        char texte[256];
        snprintf(texte, sizeof texte, CAL(EVT("UID:x\r\nDTSTART:%s\r\n")), invalides[i]);
        EvenementIcs *e = NULL;
        size_t nb = 9;
        VERIFIER_EGAL_ENTIER(analyser(a, texte, NULL, &e, &nb), SM_OK);
        if (nb != 0)
            VERIFIER_EGAL_TEXTE(invalides[i], "(date acceptée)");
    }
    /* Les extrêmes valides passent. */
    EvenementIcs *e = un_evenement(a, CAL(EVT("DTSTART:99991231T235960Z\r\n")), NULL);
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->debut, utc(9999, 12, 31, 23, 59, 60));
    e = un_evenement(a, CAL(EVT("DTSTART:00010101T000000Z\r\n")), NULL);
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(e->debut, utc(1, 1, 1, 0, 0, 0));
    arene_liberer(a);
}

static void test_ics_sequence(void)
{
    static const struct { const char *valeur; int attendu; } cas[] = {
        { "3", 3 }, { " 12 ", 12 }, { "+4", 4 }, { "-4", 0 }, { "abc", 0 }, { "", 0 },
        { "7x", 0 }, { "2147483647", INT_MAX }, { "99999999999999999999999", INT_MAX },
    };
    Arene *a = arene_creer(0);
    for (size_t i = 0; i < sizeof cas / sizeof cas[0]; i++) {
        char texte[256];
        snprintf(texte, sizeof texte, CAL(EVT("DTSTART:20261210T080000Z\r\nSEQUENCE:%s\r\n")), cas[i].valeur);
        EvenementIcs *e = un_evenement(a, texte, NULL);
        if (e != NULL)
            VERIFIER_EGAL_ENTIER(e->sequence, cas[i].attendu);
    }
    arene_liberer(a);
}

/* RECURRENCE-ID : un VEVENT d'exception (même UID que la série) dit quelle occurrence il remplace
 * ou annule ; l'instant est converti comme DTSTART (Z, TZID, heure flottante, date seule). */
static void test_ics_recurrence_id(void)
{
    Arene *a = arene_creer(0);
    EvenementIcs *e = NULL;
    size_t nb = 0;
    VERIFIER_EGAL_ENTIER(analyser(a, CAL("METHOD:REQUEST\r\n"
        EVT("UID:serie\r\nSUMMARY:TP\r\nDTSTART:20261207T080000Z\r\nRRULE:FREQ=WEEKLY;COUNT=10\r\n")
        EVT("UID:serie\r\nRECURRENCE-ID:20261214T080000Z\r\nDTSTART:20261215T080000Z\r\n")
        EVT("UID:serie\r\nRECURRENCE-ID;TZID=W. Central Africa Standard Time:20261221T090000\r\n"
            "DTSTART:20261222T080000Z\r\n")
        EVT("UID:serie\r\nRECURRENCE-ID;VALUE=DATE:20261228\r\nDTSTART;VALUE=DATE:20261229\r\n")
        EVT("UID:serie\r\nRECURRENCE-ID:n'importe quoi\r\nDTSTART:20261230T080000Z\r\n")
        EVT("UID:serie\r\nRECURRENCE-ID:x\r\nRECURRENCE-ID:20270104T080000Z\r\n"
            "RECURRENCE-ID:20270111T080000Z\r\nDTSTART:20270105T080000Z\r\n")),
        NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 6);
    if (nb == 6) {
        VERIFIER_EGAL_ENTIER(e[0].exception, 0);              /* la série elle-même */
        VERIFIER_EGAL_ENTIER(e[0].occurrence, 0);
        VERIFIER_EGAL_ENTIER(e[1].exception, 1);
        VERIFIER_EGAL_ENTIER(e[1].occurrence, utc(2026, 12, 14, 8, 0, 0));
        VERIFIER_EGAL_ENTIER(e[1].debut, utc(2026, 12, 15, 8, 0, 0));
        VERIFIER_EGAL_ENTIER(e[2].occurrence, utc(2026, 12, 21, 8, 0, 0));   /* TZID : Tunis */
        VERIFIER_EGAL_ENTIER(e[3].exception, 1);
        VERIFIER_EGAL_ENTIER(e[3].occurrence, utc(2026, 12, 27, 23, 0, 0)); /* minuit à Tunis */
        VERIFIER_EGAL_ENTIER(e[4].exception, 1);              /* illisible : exception quand même */
        VERIFIER_EGAL_ENTIER(e[4].occurrence, 0);
        VERIFIER_EGAL_ENTIER(e[5].occurrence, utc(2027, 1, 4, 8, 0, 0));    /* la première valide */
    }
    /* Annulation d'une seule occurrence, sans DTSTART : gardée (UID connu). */
    EvenementIcs *x = un_evenement(a, CAL("METHOD:CANCEL\r\n"
        EVT("UID:serie\r\nRECURRENCE-ID:20261228T080000Z\r\nSTATUS:CANCELLED\r\n")), NULL);
    if (x != NULL) {
        VERIFIER_EGAL_ENTIER(x->annule, 1);
        VERIFIER_EGAL_ENTIER(x->exception, 1);
        VERIFIER_EGAL_ENTIER(x->occurrence, utc(2026, 12, 28, 8, 0, 0));
    }
    arene_liberer(a);
}

/* Fichier de n VEVENT (UID 0 à n-1), suivi de bourrage lignes X-PAD. */
static void construire(Chaine *c, int n, int bourrage, int fermer)
{
    chaine_vider(c);
    chaine_ajouter_texte(c, "BEGIN:VCALENDAR\r\n");
    for (int i = 0; i < n; i++)
        chaine_printf(c, "BEGIN:VEVENT\r\nUID:%d\r\nDTSTART:20261210T080000Z\r\nEND:VEVENT\r\n", i);
    for (int i = 0; i < bourrage; i++)
        chaine_ajouter_texte(c, "X-PAD:x\r\n");
    if (fermer)
        chaine_ajouter_texte(c, "END:VCALENDAR\r\n");
}

static void test_ics_limites_nombre(void)
{
    Arene *a = arene_creer(0);
    Chaine c;
    chaine_init(&c);
    EvenementIcs *e = NULL;
    size_t nb = 0;

    construire(&c, ICS_EVENEMENTS_MAX, 0, 1);
    VERIFIER_EGAL_ENTIER(analyser(a, c.donnees, NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, ICS_EVENEMENTS_MAX);

    construire(&c, ICS_EVENEMENTS_MAX + 1, 0, 1);
    VERIFIER_EGAL_ENTIER(analyser(a, c.donnees, NULL, &e, &nb), SM_ERR_LIMITE);
    VERIFIER_EGAL_ENTIER(nb, ICS_EVENEMENTS_MAX);
    if (nb == ICS_EVENEMENTS_MAX)
        VERIFIER_EGAL_TEXTE(e[nb - 1].uid, "49");

    /* 1 + 4 + bourrage + 1 lignes : exactement ICS_LIGNES_MAX passe, une de plus non. */
    construire(&c, 1, ICS_LIGNES_MAX - 6, 1);
    VERIFIER_EGAL_ENTIER(analyser(a, c.donnees, NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 1);
    construire(&c, 1, ICS_LIGNES_MAX - 5, 1);
    VERIFIER_EGAL_ENTIER(analyser(a, c.donnees, NULL, &e, &nb), SM_ERR_LIMITE);
    VERIFIER_EGAL_ENTIER(nb, 1);   /* l'événement complet lu avant reste */

    /* La limite compte les lignes dépliées : une pièce jointe en base64 (Outlook l'écrit dans
     * ATTACH, pliée tous les 75 octets) ou une longue X-ALT-DESC tiennent sur bien plus de
     * ICS_LIGNES_MAX lignes physiques, avant DTSTART, sans faire perdre l'événement. */
    chaine_vider(&c);
    chaine_ajouter_texte(&c, "BEGIN:VCALENDAR\r\nMETHOD:REQUEST\r\nBEGIN:VEVENT\r\nUID:affiche\r\n"
                             "ATTACH;ENCODING=BASE64;VALUE=BINARY;X-FILENAME=affiche.pdf:JVBERi0xLjcK");
    for (int i = 0; i < 2 * ICS_LIGNES_MAX; i++)
        chaine_ajouter_texte(&c, "\r\n QUJDREVGR0hJSktMTU5PUFFSU1RVVldYWVphYmNkZWZnaGlqa2xtbm9wcXJzdHV2d3h5ejAx");
    chaine_ajouter_texte(&c, "\r\nX-ALT-DESC;FMTTYPE=text/html:<html>");
    for (int i = 0; i < ICS_LIGNES_MAX; i++)
        chaine_ajouter_texte(&c, "\r\n <tr><td>ligne</td></tr>");
    chaine_ajouter_texte(&c, "</html>\r\nDTSTART:20261210T080000Z\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n");
    VERIFIER(!c.echec);
    VERIFIER_EGAL_ENTIER(analyser(a, c.donnees, NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 1);
    if (nb == 1) {
        VERIFIER_EGAL_TEXTE(e[0].uid, "affiche");
        VERIFIER_EGAL_ENTIER(e[0].debut, utc(2026, 12, 10, 8, 0, 0));
    }

    /* Événement coupé par la limite : écarté. */
    construire(&c, 0, ICS_LIGNES_MAX - 3, 0);
    chaine_ajouter_texte(&c, "BEGIN:VEVENT\r\nUID:coupe\r\nDTSTART:20261210T080000Z\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n");
    VERIFIER_EGAL_ENTIER(analyser(a, c.donnees, NULL, &e, &nb), SM_ERR_LIMITE);
    VERIFIER_EGAL_ENTIER(nb, 0);

    /* Imbrication trop profonde. */
    chaine_vider(&c);
    chaine_ajouter_texte(&c, "BEGIN:VCALENDAR\r\n");
    chaine_ajouter_texte(&c, EVT("UID:avant\r\nDTSTART:20261210T080000Z\r\n"));
    for (int i = 1; i < ICS_PROFONDEUR_MAX; i++)
        chaine_printf(&c, "BEGIN:X-NIVEAU-%d\r\n", i);
    VERIFIER_EGAL_ENTIER(analyser(a, c.donnees, NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 1);
    chaine_ajouter_texte(&c, "BEGIN:X-TROP\r\n");
    VERIFIER_EGAL_ENTIER(analyser(a, c.donnees, NULL, &e, &nb), SM_ERR_LIMITE);
    VERIFIER_EGAL_ENTIER(nb, 1);

    /* Trop de fuseaux et d'observances : les suivants sont ignorés, sans erreur. F0 a 20
     * observances, F1 à F19 une seule (UTC+0) ; le tout tient dans ICS_LIGNES_MAX lignes. */
    chaine_vider(&c);
    chaine_ajouter_texte(&c, "BEGIN:VCALENDAR\r\n");
    for (int i = 0; i < ICS_FUSEAUX_MAX + 4; i++) {
        chaine_printf(&c, "BEGIN:VTIMEZONE\r\nTZID:F%d\r\n", i);
        for (int j = 0; j < (i == 0 ? ICS_OBSERVANCES_MAX + 4 : 1); j++)
            chaine_printf(&c, "BEGIN:STANDARD\r\nDTSTART:%04d0101T000000\r\nTZOFFSETTO:+0%d00\r\nEND:STANDARD\r\n",
                          1970 + j, j % 10);
        chaine_ajouter_texte(&c, "END:VTIMEZONE\r\n");
    }
    chaine_ajouter_texte(&c, EVT("DTSTART;TZID=F0:20261210T080000\r\n")
                             EVT("DTSTART;TZID=F15:20261210T080000\r\n")
                             EVT("DTSTART;TZID=F16:20261210T080000\r\n") "END:VCALENDAR\r\n");
    VERIFIER(!c.echec);
    VERIFIER_EGAL_ENTIER(analyser(a, c.donnees, NULL, &e, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 3);
    if (nb == 3) {
        /* F0 : seules les 16 premières observances (1970 à 1985) comptent → +0500 (1985 : j = 15). */
        VERIFIER_EGAL_ENTIER(e[0].debut, utc(2026, 12, 10, 3, 0, 0));
        VERIFIER_EGAL_ENTIER(e[1].debut, utc(2026, 12, 10, 8, 0, 0));   /* F15, le 16e : gardé */
        VERIFIER_EGAL_ENTIER(e[2].debut, utc(2026, 12, 10, 7, 0, 0));   /* F16 ignoré : Tunis */
    }
    chaine_liberer(&c);
    arene_liberer(a);
}

static void test_ics_limites_longueur(void)
{
    Arene *a = arene_creer(0);
    Chaine c;
    chaine_init(&c);
    EvenementIcs *e = NULL;

    /* Titre de 20 000 octets sur une seule ligne, description pliée de 30 000 octets. */
    chaine_ajouter_texte(&c, "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nDTSTART:20261210T080000Z\r\nSUMMARY:");
    for (int i = 0; i < 20000; i++)
        chaine_ajouter_octet(&c, 'x');
    chaine_ajouter_texte(&c, "\r\nDESCRIPTION:");
    for (int i = 0; i < 400; i++)
        chaine_ajouter_texte(&c, "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuv\r\n ");
    chaine_ajouter_texte(&c, "fin\r\nLOCATION:");
    for (int i = 0; i < 300; i++)
        chaine_ajouter_texte(&c, "é");
    chaine_ajouter_texte(&c, "\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n");
    VERIFIER(!c.echec);
    e = un_evenement(a, c.donnees, NULL);
    if (e != NULL) {
        VERIFIER_EGAL_ENTIER(strlen(e->titre), ICS_TEXTE_POINTS_MAX);
        VERIFIER_EGAL_ENTIER(strlen(e->description), ICS_LIGNE_MAX - strlen("DESCRIPTION:"));
        VERIFIER_EGAL_ENTIER(utf8_compter_points(e->lieu), ICS_TEXTE_POINTS_MAX);
        VERIFIER_EGAL_ENTIER(strlen(e->lieu), 2 * ICS_TEXTE_POINTS_MAX);
    }

    /* UID de plus de 255 octets : remplacé par son empreinte. */
    char uid[301];
    memset(uid, 'u', 300);
    uid[300] = '\0';
    chaine_vider(&c);
    chaine_printf(&c, CAL(EVT("UID:%s\r\nDTSTART:20261210T080000Z\r\n")), uid);
    e = un_evenement(a, c.donnees, NULL);
    if (e != NULL) {
        char hex[65], attendu[80];
        sha256_hex(uid, 300, hex);
        snprintf(attendu, sizeof attendu, "sha256:%s", hex);
        VERIFIER_EGAL_TEXTE(e->uid, attendu);
    }
    /* Exactement 255 octets : gardé tel quel. */
    uid[255] = '\0';
    chaine_vider(&c);
    chaine_printf(&c, CAL(EVT("UID:%s\r\nDTSTART:20261210T080000Z\r\n")), uid);
    e = un_evenement(a, c.donnees, NULL);
    if (e != NULL)
        VERIFIER_EGAL_TEXTE(e->uid, uid);

    /* Titre coupé sans casser de séquence : 300 « é ». */
    chaine_vider(&c);
    chaine_ajouter_texte(&c, "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nDTSTART:20261210T080000Z\r\nSUMMARY:");
    for (int i = 0; i < 300; i++)
        chaine_ajouter_texte(&c, "é");
    chaine_ajouter_texte(&c, "\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n");
    e = un_evenement(a, c.donnees, NULL);
    if (e != NULL) {
        VERIFIER_EGAL_ENTIER(utf8_compter_points(e->titre), ICS_TEXTE_POINTS_MAX);
        VERIFIER(texte_propre(e->titre, 0));
    }
    chaine_liberer(&c);
    arene_liberer(a);
}

/* Vérifie les promesses de ics.h sur un résultat quelconque. */
static int resultat_coherent(int code, const EvenementIcs *e, size_t nb)
{
    if (code != SM_OK && code != SM_ERR_LIMITE && code != SM_ERR_FORMAT && code != SM_ERR_MEMOIRE)
        return 0;
    if (nb > ICS_EVENEMENTS_MAX || (nb > 0 && e == NULL) || (nb == 0 && e != NULL))
        return 0;
    for (size_t i = 0; i < nb; i++) {
        if (e[i].titre == NULL || e[i].lieu == NULL || e[i].description == NULL)
            return 0;
        if (memchr(e[i].uid, '\0', sizeof e[i].uid) == NULL)
            return 0;
        if (!texte_propre(e[i].titre, 0) || !texte_propre(e[i].lieu, 0)
            || !texte_propre(e[i].description, 1) || !texte_propre(e[i].uid, 0))
            return 0;
        if (e[i].fin < e[i].debut || (unsigned)e[i].type > EVT_AUTRE || e[i].sequence < 0)
            return 0;
    }
    return 1;
}

static uint32_t graine = 4242;

static uint32_t aleatoire(void)
{
    graine = graine * 1103515245u + 12345u;
    return graine >> 8;
}

/* Toutes les troncatures de l'invitation Outlook, puis des mutations aléatoires (graine fixe).
 * ASan, UBSan et Valgrind font la vraie vérification dans « make test-linux ». */
static void test_ics_robustesse(void)
{
    size_t n = strlen(OUTLOOK);
    int incoherents = 0;
    for (size_t t = 0; t <= n; t++) {
        Arene *a = arene_creer(0);
        EvenementIcs *e = NULL;
        size_t nb = 0;
        int code = ics_analyser(a, (const unsigned char *)OUTLOOK, t, "REQUEST", &e, &nb);
        incoherents += !resultat_coherent(code, e, nb);
        arene_liberer(a);
    }
    const char *env = getenv("SUPMAIL_STRESS");
    long mutations = env ? strtol(env, NULL, 10) : 2000;
    unsigned char *copie = malloc(n);
    VERIFIER(copie != NULL);
    static const unsigned char speciaux[] = { '\r', '\n', ' ', ':', ';', '"', '\\', ',', '=', 0, 0xC3, 0xFF };
    for (long m = 0; copie != NULL && m < mutations; m++) {
        memcpy(copie, OUTLOOK, n);
        int nb_changements = 1 + (int)(aleatoire() % 8);
        for (int k = 0; k < nb_changements; k++) {
            size_t pos = aleatoire() % n;
            copie[pos] = aleatoire() % 2 ? speciaux[aleatoire() % sizeof speciaux] : (unsigned char)aleatoire();
        }
        Arene *a = arene_creer(0);
        EvenementIcs *e = NULL;
        size_t nb = 0;
        int code = ics_analyser(a, copie, n - aleatoire() % 16, (aleatoire() % 2) ? "CANCEL" : NULL, &e, &nb);
        incoherents += !resultat_coherent(code, e, nb);
        arene_liberer(a);
    }
    free(copie);
    VERIFIER_EGAL_ENTIER(incoherents, 0);
}

void suite_ics(void)
{
    LANCER(test_ics_fixture_08_vide);
    LANCER(test_ics_outlook_invitation);
    LANCER(test_ics_outlook_lf_et_tzid_nu);
    LANCER(test_ics_utc_et_flottant);
    LANCER(test_ics_date_seule);
    LANCER(test_ics_tzid_sans_vtimezone);
    LANCER(test_ics_fuseau_heure_ete);
    LANCER(test_ics_fuseau_until);
    LANCER(test_ics_ordre_libre);
    LANCER(test_ics_google_invitation);
    LANCER(test_ics_plusieurs_calendriers);
    LANCER(test_ics_annulation);
    LANCER(test_ics_duree);
    LANCER(test_ics_echappements);
    LANCER(test_ics_pliage);
    LANCER(test_ics_structure);
    LANCER(test_ics_format);
    LANCER(test_ics_dates_invalides);
    LANCER(test_ics_sequence);
    LANCER(test_ics_recurrence_id);
    LANCER(test_ics_limites_nombre);
    LANCER(test_ics_limites_longueur);
    LANCER(test_ics_robustesse);
}
