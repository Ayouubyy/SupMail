/* test_adresses_dates.c — champ From et dates RFC 5322. */
#include "mini_test.h"
#include "mime/adresses.h"
#include "mime/avertissements.h"
#include "mime/dates.h"
#include "util/arene.h"
#include "util/erreurs.h"

static void verifier_from(const char *valeur, const char *nom, const char *adresse, const char *domaine,
                          unsigned av_attendus)
{
    Arene *a = arene_creer(0);
    Adresse r;
    unsigned av = 0;
    VERIFIER_EGAL_ENTIER(adresse_analyser_from(a, valeur, &r, &av), SM_OK);
    VERIFIER_EGAL_TEXTE(r.nom, nom);
    VERIFIER_EGAL_TEXTE(r.adresse, adresse);
    VERIFIER_EGAL_TEXTE(r.domaine, domaine);
    VERIFIER_EGAL_ENTIER(av, av_attendus);
    arene_liberer(a);
}

static void test_adresse_formes(void)
{
    verifier_from("\"Ben Salah, Amine\" <amine.bensalah@SupCom.TN>",
                  "Ben Salah, Amine", "amine.bensalah@supcom.tn", "supcom.tn", 0);
    verifier_from("scolarite@supcom.tn", "", "scolarite@supcom.tn", "supcom.tn", 0);
    verifier_from("scolarite@supcom.tn (Scolarit\xC3\xA9)", "Scolarit\xC3\xA9", "scolarite@supcom.tn",
                  "supcom.tn", 0);
    verifier_from("=?UTF-8?B?w4lxdWlwZQ==?= <club@gdg.tn>", "\xC3\x89quipe", "club@gdg.tn", "gdg.tn", 0);
    verifier_from("\"Prof \\\"X\\\"\" <x@supcom.tn>", "Prof \"X\"", "x@supcom.tn", "supcom.tn", 0);
    verifier_from("\"a <b>\" <c@d.tn>", "a <b>", "c@d.tn", "d.tn", 0);
    verifier_from("<x@y.tn>", "", "x@y.tn", "y.tn", 0);
    verifier_from("Scolarite SUP'COM <scolarite@supcom.tn>", "Scolarite SUP'COM", "scolarite@supcom.tn",
                  "supcom.tn", 0);
    verifier_from("\xC3\x89quipe GDG <gdg@supcom.tn>", "\xC3\x89quipe GDG", "gdg@supcom.tn", "supcom.tn", 0);
    verifier_from("Prenom.Nom@Example.COM", "", "Prenom.Nom@example.com", "example.com", 0);
}

static void test_adresse_plusieurs_et_invalide(void)
{
    verifier_from("a@b.tn, c@d.tn", "", "a@b.tn", "b.tn", AV_PLUSIEURS_FROM);
    Arene *a = arene_creer(0);
    Adresse r;
    unsigned av = 0;
    VERIFIER_EGAL_ENTIER(adresse_analyser_from(a, "Pas d'adresse", &r, &av), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(adresse_analyser_from(a, "", &r, &av), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(adresse_analyser_from(a, "<@>", &r, &av), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(adresse_analyser_from(a, "Nom <sans-arobase>", &r, &av), SM_ERR_FORMAT);
    arene_liberer(a);
}

static void verifier_date(const char *valeur, long long attendu)
{
    int64_t utc = -1;
    VERIFIER_EGAL_ENTIER(date_rfc5322(valeur, &utc), SM_OK);
    VERIFIER_EGAL_ENTIER(utc, attendu);
}

static void test_dates_formes(void)
{
    verifier_date("Thu, 19 Nov 2026 13:05:00 +0000", 1795093500);
    verifier_date("3 Dec 2026 09:00 +0100", 1796284800);
    verifier_date("Thu, 19 Nov 26 13:05:00 GMT", 1795093500);
    verifier_date("Thu, 19 Nov 2026 14:05:00 +0100 (CET)", 1795093500);
    verifier_date("Thu, 19 Nov 2026 08:05:00 EST", 1795093500);
    verifier_date("19 nov 2026 13:05:00 -0000", 1795093500);
    verifier_date("29 Feb 2024 00:00:00 +0000", 1709164800);
    verifier_date("Thu,19 Nov 2026 13:05:00 UT", 1795093500);
    verifier_date("  Thu, 19 Nov 2026 07:35:00 -0530  ", 1795093500);
}

/* PH1-date-sans-fuseau : une date sans fuseau est lue à l'heure de Tunis (+0100), d'où écrivent
 * les systèmes de SUP'COM, et non en UTC. */
static void test_dates_sans_fuseau(void)
{
    verifier_date("Thu, 19 Nov 2026 14:05:00", 1795093500);
    verifier_date("19 Nov 2026 14:05", 1795093500);
    verifier_date("Thu, 19 Nov 2026 14:05:00 (heure locale)", 1795093500);
    /* L'empreinte cherche aussi l'ancienne lecture (UTC) de ces dates-là seulement. */
    VERIFIER(date_rfc5322_sans_fuseau("Thu, 19 Nov 2026 14:05:00 (heure locale)"));
    VERIFIER(!date_rfc5322_sans_fuseau("Thu, 19 Nov 2026 13:05:00 -0000"));
    VERIFIER(!date_rfc5322_sans_fuseau("Thu, 19 Nov 2026 14:05:00 +0100"));
    VERIFIER(!date_rfc5322_sans_fuseau("Thu, 31 Nov 2026 14:05:00"));
}

static void test_dates_invalides(void)
{
    int64_t utc = 0;
    VERIFIER_EGAL_ENTIER(date_rfc5322("29 Feb 2026 00:00:00 +0000", &utc), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(date_rfc5322("32 Nov 2026 10:00 +0000", &utc), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(date_rfc5322("", &utc), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(date_rfc5322("demain", &utc), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(date_rfc5322("19 Foo 2026 10:00 +0000", &utc), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(date_rfc5322("19 Nov 2026 25:00 +0000", &utc), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(date_rfc5322("19 Nov 2026 10:00 +9999", &utc), SM_ERR_FORMAT);
}

/* Date d'un en-tête Received: (après le dernier « ; »), pour la date de réception des imports. */
static void test_dates_received(void)
{
    int64_t utc = -1;
    VERIFIER_EGAL_ENTIER(date_de_received("from mail.supcom.tn (10.0.0.5) by outlook.office365.com;"
                                          " Thu, 19 Nov 2026 13:05:02 +0000", &utc), SM_OK);
    VERIFIER_EGAL_ENTIER(utc, 1795093502);
    utc = -1;
    VERIFIER_EGAL_ENTIER(date_de_received("from a (using TLS; x) by b with ESMTPS id 1;\t"
                                          "Thu, 19 Nov 2026 14:05:02 +0100 (CET)", &utc), SM_OK);
    VERIFIER_EGAL_ENTIER(utc, 1795093502);
    VERIFIER_EGAL_ENTIER(date_de_received("from a by b", &utc), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(date_de_received("from a by b; hier", &utc), SM_ERR_FORMAT);
}

void suite_adresses_dates(void)
{
    LANCER(test_dates_received);
    LANCER(test_adresse_formes);
    LANCER(test_adresse_plusieurs_et_invalide);
    LANCER(test_dates_formes);
    LANCER(test_dates_sans_fuseau);
    LANCER(test_dates_invalides);
}
