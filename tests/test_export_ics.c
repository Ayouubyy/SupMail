/* test_export_ics.c — écriture du calendrier .ics (RFC 5545, F13). */
#include "mini_test.h"
#include "agents/export_ics.h"
#include "agents/ics.h"
#include "util/arene.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/temps.h"
#include "util/utf8.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int64_t utc(int annee, int mois, int jour, int h, int mi)
{
    return temps_jours_depuis_epoque(annee, mois, jour) * 86400 + h * 3600 + mi * 60;
}

static FicheEvenement fiche(int64_t id, const char *titre, const char *lieu, int64_t debut, int64_t fin,
                            TypeEvenement type)
{
    FicheEvenement e;
    memset(&e, 0, sizeof e);
    e.id = id;
    e.email_id = 1;
    e.uid = (char *)"";
    e.titre = (char *)titre;
    e.lieu = (char *)lieu;
    e.debut = debut;
    e.fin = fin;
    e.type = type;
    e.priorite = PRIO_NORMALE;
    e.source = (char *)"ics";
    return e;
}

/* Écrit les événements ; renvoie le texte (NUL final) dans c. */
static void ecrire(const FicheEvenement *e, size_t nb, Chaine *c)
{
    chaine_init(c);
    VERIFIER_EGAL_ENTIER(export_ics_ecrire(e, nb, utc(2026, 12, 3, 8, 0), c), SM_OK);
    VERIFIER_EGAL_ENTIER(chaine_ajouter(c, "", 1), SM_OK);
}

/* Lignes physiques : CRLF partout, 75 octets au plus, une suite commence par une espace et jamais
 * au milieu d'une séquence UTF-8 ; chaque ligne est de l'UTF-8 valide. */
static void verifier_lignes(const char *t, size_t n)
{
    size_t debut = 0;
    while (debut < n) {
        const char *crlf = strstr(t + debut, "\r\n");
        VERIFIER(crlf != NULL);
        if (crlf == NULL)
            return;
        size_t fin = (size_t)(crlf - t);
        VERIFIER(fin - debut <= EXPORT_ICS_LIGNE_OCTETS);
        VERIFIER(memchr(t + debut, '\n', fin - debut) == NULL);
        VERIFIER(memchr(t + debut, '\r', fin - debut) == NULL);
        for (size_t i = debut; i < fin;) {
            size_t l = utf8_sequence_valide((const unsigned char *)t + i, fin - i);
            VERIFIER(l > 0);
            i += l > 0 ? l : 1;
        }
        debut = fin + 2;
    }
}

/* Texte déplié (suites rattachées), pour chercher une ligne logique. */
static void deplier(const char *t, Chaine *sortie)
{
    chaine_init(sortie);
    for (size_t i = 0; t[i] != '\0'; i++) {
        if (t[i] == '\r' && t[i + 1] == '\n' && t[i + 2] == ' ') {
            i += 2;
            continue;
        }
        chaine_ajouter_octet(sortie, (unsigned char)t[i]);
    }
    chaine_ajouter(sortie, "", 1);
}

static void test_export_ics_structure(void)
{
    FicheEvenement e[2] = {
        fiche(7, "DS Analyse", "Salle B12", utc(2026, 12, 10, 8, 30), utc(2026, 12, 10, 10, 0), EVT_EXAMEN),
        fiche(9, "R\xC3\xA9union du club", "", utc(2026, 12, 11, 17, 0), 0, EVT_AUTRE),
    };
    Chaine c;
    ecrire(e, 2, &c);
    const char *t = c.donnees;
    verifier_lignes(t, c.taille - 1);
    VERIFIER(strncmp(t, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//SupMail//SupMail//FR\r\n", 61) == 0);
    VERIFIER(strstr(t, "\r\nMETHOD:PUBLISH\r\n") != NULL);
    VERIFIER(strstr(t, "\r\nCALSCALE:GREGORIAN\r\n") != NULL);
    size_t n = strlen(t);
    VERIFIER(n > 15 && strcmp(t + n - 15, "END:VCALENDAR\r\n") == 0);
    VERIFIER(strstr(t, "\r\nUID:7@supmail.local\r\n") != NULL);
    VERIFIER(strstr(t, "\r\nUID:9@supmail.local\r\n") != NULL);
    VERIFIER(strstr(t, "\r\nDTSTAMP:20261203T080000Z\r\n") != NULL);
    VERIFIER(strstr(t, "\r\nDTSTART:20261210T083000Z\r\nDTEND:20261210T100000Z\r\n") != NULL);
    VERIFIER(strstr(t, "\r\nSUMMARY:DS Analyse\r\nLOCATION:Salle B12\r\n") != NULL);
    /* Examen : un rappel la veille ; l'autre événement n'en a pas, ni lieu, ni fin. */
    VERIFIER(strstr(t, "BEGIN:VALARM\r\nACTION:DISPLAY\r\nDESCRIPTION:DS Analyse\r\nTRIGGER:-P1D\r\n"
                       "END:VALARM\r\n") != NULL);
    const char *e9 = strstr(t, "UID:9@");
    VERIFIER(e9 != NULL);
    if (e9 != NULL) {
        const char *fin9 = strstr(e9, "END:VEVENT");
        VERIFIER(fin9 != NULL);
        const char *alarme = strstr(e9, "VALARM");
        VERIFIER(alarme == NULL || alarme > fin9);
        const char *lieu = strstr(e9, "LOCATION");
        VERIFIER(lieu == NULL || lieu > fin9);
        const char *dtend = strstr(e9, "DTEND");
        VERIFIER(dtend == NULL || dtend > fin9);
    }
    chaine_liberer(&c);
}

/* Journée entière : VALUE=DATE, jours de Tunis ; DTEND exclu (le lendemain sans fin). */
static void test_export_ics_journee(void)
{
    int64_t minuit = utc(2026, 12, 14, 0, 0) - TEMPS_DECALAGE_TUNIS;   /* 14 décembre à Tunis */
    FicheEvenement e[3] = {
        fiche(1, "Rendu TP", "", minuit, minuit + 86400, EVT_DEVOIR),
        fiche(2, "Semaine d'examens", "", minuit, minuit + 5 * 86400, EVT_EXAMEN),
        fiche(3, "Sans fin", "", minuit, 0, EVT_AUTRE),
    };
    for (int i = 0; i < 3; i++)
        e[i].journee = 1;
    Chaine c;
    ecrire(e, 3, &c);
    const char *t = c.donnees;
    VERIFIER(strstr(t, "UID:1@supmail.local\r\nDTSTAMP:20261203T080000Z\r\n"
                       "DTSTART;VALUE=DATE:20261214\r\nDTEND;VALUE=DATE:20261215\r\n") != NULL);
    VERIFIER(strstr(t, "DTSTART;VALUE=DATE:20261214\r\nDTEND;VALUE=DATE:20261219\r\n") != NULL);
    const char *e3 = strstr(t, "UID:3@");
    VERIFIER(e3 != NULL && strstr(e3, "DTSTART;VALUE=DATE:20261214\r\nDTEND;VALUE=DATE:20261215\r\n") != NULL);
    VERIFIER(strstr(t, "TRIGGER:-P1D") != NULL);
    chaine_liberer(&c);
}

/* Échappement TEXT : \ ; , et sauts de ligne ; contrôles remplacés ; UTF-8 invalide remplacé. */
static void test_export_ics_echappement(void)
{
    FicheEvenement e = fiche(4, "a\\b;c,d\r\ne\nf\tg\x01h\xFFi", "Amphi; B, 2", utc(2026, 12, 10, 8, 0), 0,
                             EVT_AUTRE);
    Chaine c;
    ecrire(&e, 1, &c);
    verifier_lignes(c.donnees, c.taille - 1);
    VERIFIER(strstr(c.donnees, "\r\nSUMMARY:a\\\\b\\;c\\,d\\ne\\nf g h\xEF\xBF\xBDi\r\n") != NULL);
    VERIFIER(strstr(c.donnees, "\r\nLOCATION:Amphi\\; B\\, 2\r\n") != NULL);
    chaine_liberer(&c);
}

/* Pliage à 75 octets sans jamais couper une séquence UTF-8, quelle que soit la position. */
static void test_export_ics_pliage(void)
{
    for (int decalage = 0; decalage < 4; decalage++) {
        char titre[600];
        size_t k = 0;
        for (int i = 0; i < decalage; i++)
            titre[k++] = 'x';
        while (k + 4 < sizeof titre - 1) {
            memcpy(titre + k, "\xC3\xA9", 2);              /* é : 2 octets */
            memcpy(titre + k + 2, "\xE2\x82\xAC", 3);      /* € : 3 octets */
            k += 5;
            if (k + 5 < sizeof titre - 1) {
                memcpy(titre + k, "\xF0\x9F\x93\x85", 4);  /* 📅 : 4 octets */
                k += 4;
            }
        }
        titre[k] = '\0';
        FicheEvenement e = fiche(5, titre, titre, utc(2026, 12, 10, 8, 0), 0, EVT_DEVOIR);
        Chaine c;
        ecrire(&e, 1, &c);
        verifier_lignes(c.donnees, c.taille - 1);
        Chaine d;
        deplier(c.donnees, &d);
        char attendu[700];
        snprintf(attendu, sizeof attendu, "\r\nSUMMARY:%s\r\n", titre);
        VERIFIER(strstr(d.donnees, attendu) != NULL);
        snprintf(attendu, sizeof attendu, "\r\nDESCRIPTION:%s\r\n", titre);
        VERIFIER(strstr(d.donnees, attendu) != NULL);
        chaine_liberer(&d);
        chaine_liberer(&c);
    }
}

/* Relu par le lecteur .ics du projet : mêmes événements, mêmes dates, mêmes textes. */
static void test_export_ics_relecture(void)
{
    int64_t minuit = utc(2026, 12, 20, 0, 0) - TEMPS_DECALAGE_TUNIS;
    FicheEvenement e[4] = {
        fiche(11, "DS d'\xC3\xA9lectronique ; partie 1, \\ fin", "Amphi \xC3\xA9t\xC3\xA9", utc(2026, 12, 10, 8, 30),
              utc(2026, 12, 10, 10, 0), EVT_EXAMEN),
        fiche(12, "Rendu", "", minuit, minuit + 86400, EVT_DEVOIR),
        fiche(13, "Annul\xC3\xA9", "", utc(2026, 12, 12, 8, 0), 0, EVT_AUTRE),
        fiche(14, "Ponctuel", "", utc(2026, 12, 13, 9, 15), 0, EVT_ATELIER),
    };
    e[1].journee = 1;
    e[2].annule = 1;   /* jamais exporté */
    Chaine c;
    ecrire(e, 4, &c);
    Arene *a = arene_creer(0);
    EvenementIcs *lus = NULL;
    size_t nb = 0;
    VERIFIER_EGAL_ENTIER(ics_analyser(a, (const unsigned char *)c.donnees, c.taille - 1, NULL, &lus, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 3);
    if (nb == 3) {
        VERIFIER_EGAL_TEXTE(lus[0].uid, "11@supmail.local");
        VERIFIER_EGAL_TEXTE(lus[0].titre, e[0].titre);
        VERIFIER_EGAL_TEXTE(lus[0].lieu, e[0].lieu);
        VERIFIER_EGAL_ENTIER(lus[0].debut, e[0].debut);
        VERIFIER_EGAL_ENTIER(lus[0].fin, e[0].fin);
        VERIFIER_EGAL_ENTIER(lus[0].journee, 0);
        VERIFIER_EGAL_ENTIER(lus[0].annule, 0);
        VERIFIER_EGAL_TEXTE(lus[1].uid, "12@supmail.local");
        VERIFIER_EGAL_ENTIER(lus[1].journee, 1);
        VERIFIER_EGAL_ENTIER(lus[1].debut, minuit);
        VERIFIER_EGAL_ENTIER(lus[1].fin, minuit + 86400);
        VERIFIER_EGAL_TEXTE(lus[2].uid, "14@supmail.local");
        VERIFIER_EGAL_ENTIER(lus[2].debut, e[3].debut);
        VERIFIER_EGAL_ENTIER(lus[2].fin, e[3].debut);
    }
    arene_liberer(a);
    chaine_liberer(&c);
}

/* Calendrier vide, arguments, dates hors de 1970–9999 (ignorées). */
static void test_export_ics_limites(void)
{
    Chaine c;
    ecrire(NULL, 0, &c);
    VERIFIER_EGAL_TEXTE(c.donnees, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//SupMail//SupMail//FR\r\n"
                                   "CALSCALE:GREGORIAN\r\nMETHOD:PUBLISH\r\nEND:VCALENDAR\r\n");
    chaine_liberer(&c);
    FicheEvenement e[2] = { fiche(1, "Avant 1970", "", -86400, 0, EVT_AUTRE),
                            fiche(2, "Apr\xC3\xA8s 9999", "", 253402300800LL, 0, EVT_AUTRE) };
    ecrire(e, 2, &c);
    VERIFIER(strstr(c.donnees, "BEGIN:VEVENT") == NULL);
    chaine_liberer(&c);
    chaine_init(&c);
    VERIFIER_EGAL_ENTIER(export_ics_ecrire(NULL, 1, 0, &c), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(export_ics_ecrire(e, 1, 0, NULL), SM_ERR_ARGUMENT);
    chaine_liberer(&c);
}

void suite_export_ics(void)
{
    LANCER(test_export_ics_structure);
    LANCER(test_export_ics_journee);
    LANCER(test_export_ics_echappement);
    LANCER(test_export_ics_pliage);
    LANCER(test_export_ics_relecture);
    LANCER(test_export_ics_limites);
}
