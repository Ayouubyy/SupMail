/* test_expediteur.c — vérification de l'expéditeur (§7.4) : Levenshtein, Authentication-Results,
 * domaines sosies, faux noms affichés. */
#include "mini_test.h"
#include "outils_test.h"
#include "mime/email.h"
#include "security/expediteur.h"
#include "security/levenshtein.h"
#include "security/rapport.h"
#include "util/erreurs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Outils ---- */

static Email *analyser(const char *eml)
{
    Email *e = NULL;
    int code = mime_analyser((const unsigned char *)eml, strlen(eml), &e);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    return e;
}

/* Vérifie l'e-mail avec la configuration par défaut ; *r et *l reçoivent le résultat. */
static int verifier_eml(const char *eml, ResultatExpediteur *r, ListeAlertes *l)
{
    alertes_init(l);
    memset(r, 0x5A, sizeof *r);   /* le résultat doit être entièrement rempli */
    Email *e = analyser(eml);
    if (e == NULL)
        return -1;
    int code = expediteur_verifier(e, NULL, r, l);
    email_liberer(e);
    return code;
}

/* Alerte de cette règle dans la liste, NULL s'il n'y en a pas. */
static const AlerteSecu *alerte(const ListeAlertes *l, const char *regle)
{
    for (size_t i = 0; i < l->nb; i++)
        if (strcmp(l->liste[i].regle, regle) == 0)
            return &l->liste[i];
    return NULL;
}

static void lire_auth(const char *valeur, ResultatExpediteur *r)
{
    memset(r, 0, sizeof *r);
    strcpy(r->spf, "x");
    strcpy(r->dkim, "x");
    strcpy(r->dmarc, "x");
    expediteur_lire_authentification(valeur, r);
}

#define SUITE_ENTETES "To: etudiant@supcom.tn\r\nSubject: Test\r\n" \
                      "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\nMessage-ID: <t@x>\r\n\r\nCorps\r\n"

/* ---- Levenshtein ---- */

static void test_levenshtein_vecteurs(void)
{
    VERIFIER_EGAL_ENTIER(levenshtein("", ""), 0);
    VERIFIER_EGAL_ENTIER(levenshtein("abc", ""), 3);
    VERIFIER_EGAL_ENTIER(levenshtein("", "abc"), 3);
    VERIFIER_EGAL_ENTIER(levenshtein("kitten", "sitting"), 3);
    VERIFIER_EGAL_ENTIER(levenshtein("sitting", "kitten"), 3);
    VERIFIER_EGAL_ENTIER(levenshtein("flaw", "lawn"), 2);
    VERIFIER_EGAL_ENTIER(levenshtein("supcom.tn", "supcom.tn"), 0);
    VERIFIER_EGAL_ENTIER(levenshtein("supcom.tn", "supc0m.tn"), 1);
    VERIFIER_EGAL_ENTIER(levenshtein("supcom.tn", "sup-com.tn"), 1);
    VERIFIER_EGAL_ENTIER(levenshtein("supcom.tn", "supcorn.tn"), 2);
    VERIFIER_EGAL_ENTIER(levenshtein("supcom.tn", "supcom-tn.com"), 5);
    VERIFIER_EGAL_ENTIER(levenshtein("supcom-tn.com", "supcom.tn"), 5);
    /* Octets, pas caractères : « é » vaut deux octets. */
    VERIFIER_EGAL_ENTIER(levenshtein("\xC3\xA9", "e"), 2);
    VERIFIER_EGAL_ENTIER(levenshtein(NULL, "ab"), 2);
    VERIFIER_EGAL_ENTIER(levenshtein("ab", NULL), 2);
    VERIFIER_EGAL_ENTIER(levenshtein(NULL, NULL), 0);
}

static void test_levenshtein_plafond(void)
{
    char a[301], b[301];
    memset(a, 'a', 300);
    a[300] = '\0';
    memcpy(b, a, sizeof b);
    VERIFIER_EGAL_ENTIER(levenshtein(a, ""), LEVENSHTEIN_MAX);
    VERIFIER_EGAL_ENTIER(levenshtein("", a), LEVENSHTEIN_MAX);
    /* Au-delà du plafond, les différences ne comptent pas. */
    b[280] = 'b';
    VERIFIER_EGAL_ENTIER(levenshtein(a, b), 0);
    b[10] = 'b';
    VERIFIER_EGAL_ENTIER(levenshtein(a, b), 1);
}

static void test_levenshtein_utf8(void)
{
    /* Un caractère compte pour 1, quel que soit le nombre de ses octets. */
    VERIFIER_EGAL_ENTIER(levenshtein_utf8("\xC3\xA9", "e"), 1);
    VERIFIER_EGAL_ENTIER(levenshtein_utf8("\xC3\xA9", "\xC3\xA8"), 1);    /* même octet de tête */
    VERIFIER_EGAL_ENTIER(levenshtein_utf8("supcom.tn", "sup\xE2\x81\xA5" "com.tn"), 1);   /* U+2065 */
    VERIFIER_EGAL_ENTIER(levenshtein_utf8("supcom.tn", "sup\xF0\x9D\x85\xB3" "com.tn"), 1);
    VERIFIER_EGAL_ENTIER(levenshtein_utf8("supcom.tn", "sup\xE2\x85\xBDom.tn"), 1);       /* ⅽ */
    VERIFIER_EGAL_ENTIER(levenshtein_utf8("supcom.tn", "supc\xE1\xB4\x8Fm.tn"), 1);       /* ᴏ */
    VERIFIER_EGAL_ENTIER(levenshtein_utf8("kitten", "sitting"), 3);
    VERIFIER_EGAL_ENTIER(levenshtein_utf8("", "\xE4\xB8\xAD\xE6\x96\x87"), 2);
    VERIFIER_EGAL_ENTIER(levenshtein_utf8(NULL, "\xF0\x9D\x85\xB3"), 1);
    VERIFIER_EGAL_ENTIER(levenshtein_utf8(NULL, NULL), 0);
    /* Octets invalides : un caractère chacun, distincts entre eux et de U+FFFD. */
    VERIFIER_EGAL_ENTIER(levenshtein_utf8("\xFF", "\xFE"), 1);
    VERIFIER_EGAL_ENTIER(levenshtein_utf8("\xFF", "\xEF\xBF\xBD"), 1);
    VERIFIER_EGAL_ENTIER(levenshtein_utf8("a\xC3", "a\xC3"), 0);
    VERIFIER_EGAL_ENTIER(levenshtein_utf8("\xE2\x81", "x"), 2);                           /* tronqué */
    /* Plafond en caractères : 300 « é » contre 300 « e ». */
    char a[601], b[301];
    for (size_t i = 0; i < 300; i++) {
        a[2 * i] = (char)0xC3;
        a[2 * i + 1] = (char)0xA9;
        b[i] = 'e';
    }
    a[600] = '\0';
    b[300] = '\0';
    VERIFIER_EGAL_ENTIER(levenshtein_utf8(a, b), LEVENSHTEIN_MAX);
    VERIFIER_EGAL_ENTIER(levenshtein_utf8(a, ""), LEVENSHTEIN_MAX);
}

/* ---- Authentication-Results : lecture d'un champ ---- */

static void test_auth_forme_exchange(void)
{
    /* Exchange Online n'écrit pas d'authserv-id. */
    ResultatExpediteur r;
    lire_auth("spf=pass (sender IP is 10.0.0.5) smtp.mailfrom=supcom.tn; dkim=pass (signature was "
              "verified) header.d=supcom.tn;dmarc=pass action=none header.from=supcom.tn;"
              "compauth=pass reason=100", &r);
    VERIFIER_EGAL_TEXTE(r.spf, "pass");
    VERIFIER_EGAL_TEXTE(r.dkim, "pass");
    VERIFIER_EGAL_TEXTE(r.dmarc, "pass");
}

static void test_auth_forme_rfc8601(void)
{
    ResultatExpediteur r;
    lire_auth("mx.google.com; dkim=pass header.i=@x.com header.s=s1 header.b=abc; spf=softfail "
              "(google.com: domain of x@y.com does not designate 1.2.3.4 as permitted sender) "
              "smtp.mailfrom=x@y.com; dmarc=fail (p=REJECT sp=REJECT dis=QUARANTINE) header.from=y.com",
              &r);
    VERIFIER_EGAL_TEXTE(r.dkim, "pass");
    VERIFIER_EGAL_TEXTE(r.spf, "softfail");
    VERIFIER_EGAL_TEXTE(r.dmarc, "fail");

    /* authserv-id suivi d'une version. */
    lire_auth("example.org 1; spf=fail smtp.mailfrom=example.net", &r);
    VERIFIER_EGAL_TEXTE(r.spf, "fail");
    VERIFIER_EGAL_TEXTE(r.dkim, "");
    VERIFIER_EGAL_TEXTE(r.dmarc, "");

    /* authserv-id entre guillemets. */
    lire_auth("\"mx; dmarc=pass\"; dmarc=fail", &r);
    VERIFIER_EGAL_TEXTE(r.dmarc, "fail");

    /* Aucun résultat. */
    lire_auth("example.org; none", &r);
    VERIFIER_EGAL_TEXTE(r.spf, "");
    VERIFIER_EGAL_TEXTE(r.dkim, "");
    VERIFIER_EGAL_TEXTE(r.dmarc, "");
}

static void test_auth_commentaires_et_guillemets(void)
{
    ResultatExpediteur r;
    /* Commentaires imbriqués, avec ; = et parenthèse échappée : rien de ce qu'ils contiennent ne compte. */
    lire_auth("mx.example.org (commentaire; dkim=pass (imbrique; spf=pass)); spf=fail "
              "(a \\) b; dmarc=pass) smtp.mailfrom=x", &r);
    VERIFIER_EGAL_TEXTE(r.spf, "fail");
    VERIFIER_EGAL_TEXTE(r.dkim, "");
    VERIFIER_EGAL_TEXTE(r.dmarc, "");

    /* Valeur entre guillemets qui contient ; et = */
    lire_auth("mx; spf=pass smtp.mailfrom=\"a;dmarc=pass\" reason=\"x \\\" ; dkim=pass\"", &r);
    VERIFIER_EGAL_TEXTE(r.spf, "pass");
    VERIFIER_EGAL_TEXTE(r.dkim, "");
    VERIFIER_EGAL_TEXTE(r.dmarc, "");

    /* Commentaires partout où CFWS est permis, casse quelconque, version de méthode. */
    lire_auth("MX.Example.Org (x);\t SPF (a) = (b) PASS ; DKIM/1=Fail header.d=x ; "
              "DMARC / 1 = None", &r);
    VERIFIER_EGAL_TEXTE(r.spf, "pass");
    VERIFIER_EGAL_TEXTE(r.dkim, "fail");
    VERIFIER_EGAL_TEXTE(r.dmarc, "none");

    /* Commentaire jamais fermé : le reste est un commentaire. */
    lire_auth("mx; spf=pass (non ferme; dmarc=fail", &r);
    VERIFIER_EGAL_TEXTE(r.spf, "pass");
    VERIFIER_EGAL_TEXTE(r.dmarc, "");

    /* Guillemets jamais fermés. */
    lire_auth("mx; dkim=pass header.b=\"abc; dmarc=fail", &r);
    VERIFIER_EGAL_TEXTE(r.dkim, "pass");
    VERIFIER_EGAL_TEXTE(r.dmarc, "");
}

static void test_auth_plusieurs_resultats(void)
{
    ResultatExpediteur r;
    /* DKIM : une signature valide suffit, quel que soit l'ordre. */
    lire_auth("mx; dkim=fail header.d=a; dkim=pass header.d=b", &r);
    VERIFIER_EGAL_TEXTE(r.dkim, "pass");
    lire_auth("mx; dkim=pass header.d=b; dkim=fail header.d=a", &r);
    VERIFIER_EGAL_TEXTE(r.dkim, "pass");
    lire_auth("mx; dkim=neutral; dkim=fail", &r);
    VERIFIER_EGAL_TEXTE(r.dkim, "neutral");
    /* SPF et DMARC : un échec l'emporte. */
    lire_auth("mx; spf=pass; spf=fail; dmarc=pass; dmarc=fail", &r);
    VERIFIER_EGAL_TEXTE(r.spf, "fail");
    VERIFIER_EGAL_TEXTE(r.dmarc, "fail");
    lire_auth("mx; spf=softfail; spf=pass", &r);
    VERIFIER_EGAL_TEXTE(r.spf, "softfail");
    /* Seul le premier methodspec d'un segment compte ; arc… est ignoré. */
    lire_auth("mx; arc=pass; spf=pass dmarc=fail; smtp.spf=fail", &r);
    VERIFIER_EGAL_TEXTE(r.spf, "pass");
    VERIFIER_EGAL_TEXTE(r.dmarc, "");
}

static void test_auth_valeurs_invalides(void)
{
    ResultatExpediteur r;
    lire_auth(NULL, &r);
    VERIFIER_EGAL_TEXTE(r.spf, "");
    VERIFIER_EGAL_TEXTE(r.dkim, "");
    VERIFIER_EGAL_TEXTE(r.dmarc, "");
    lire_auth("", &r);
    VERIFIER_EGAL_TEXTE(r.spf, "");
    lire_auth("mx; spf=", &r);
    VERIFIER_EGAL_TEXTE(r.spf, "");
    lire_auth("mx; spf=;dkim=pass", &r);
    VERIFIER_EGAL_TEXTE(r.spf, "");
    VERIFIER_EGAL_TEXTE(r.dkim, "pass");
    lire_auth("mx; spf=pa$$", &r);
    VERIFIER_EGAL_TEXTE(r.spf, "");
    lire_auth("mx; spf=\"pass\"", &r);
    VERIFIER_EGAL_TEXTE(r.spf, "");
    lire_auth("mx; dmarc=abcdefghijklmnopqrstuvwxyz", &r);   /* plus de 15 caractères */
    VERIFIER_EGAL_TEXTE(r.dmarc, "");
    lire_auth("mx; dmarc=abcdefghijklmno", &r);              /* 15 : accepté */
    VERIFIER_EGAL_TEXTE(r.dmarc, "abcdefghijklmno");
    lire_auth(";;;==;=;spf;=;dkim", &r);
    VERIFIER_EGAL_TEXTE(r.spf, "");
    VERIFIER_EGAL_TEXTE(r.dkim, "");
    lire_auth(")))) spf=pass", &r);
    VERIFIER_EGAL_TEXTE(r.spf, "pass");

    /* Très longue valeur faite de parenthèses ouvrantes, puis de fermantes : pas de récursion. */
    size_t n = 60000;
    char *v = malloc(n + 1);
    if (v == NULL)
        return;
    memset(v, '(', n / 2);
    memset(v + n / 2, ')', n - n / 2);
    v[n] = '\0';
    lire_auth(v, &r);
    VERIFIER_EGAL_TEXTE(r.spf, "");
    memset(v, '\\', n);
    lire_auth(v, &r);
    VERIFIER_EGAL_TEXTE(r.spf, "");
    free(v);
}

/* ---- Authentication-Results dans un e-mail ---- */

static void test_auth_fixture_07(void)
{
    int code;
    Email *e = mt_charger_fixture("07-capture-macro-mail.eml", &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e == NULL)
        return;
    ResultatExpediteur r;
    ListeAlertes l;
    alertes_init(&l);
    VERIFIER_EGAL_ENTIER(expediteur_verifier(e, NULL, &r, &l), SM_OK);
    VERIFIER_EGAL_TEXTE(r.spf, "pass");
    VERIFIER_EGAL_TEXTE(r.dkim, "pass");
    VERIFIER_EGAL_TEXTE(r.dmarc, "pass");
    VERIFIER_EGAL_ENTIER(r.sosie, 0);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 0);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    alertes_liberer(&l);
    email_liberer(e);
}

static void test_auth_champ_le_plus_haut(void)
{
    /* Le champ du dessous a été écrit par l'expéditeur : il ne compte pas. */
    ResultatExpediteur r;
    ListeAlertes l;
    VERIFIER_EGAL_ENTIER(verifier_eml(
        "Authentication-Results: mx.supcom.tn; dmarc=fail header.from=supcom.tn\r\n"
        "Received: from x by y; Thu, 19 Nov 2026 13:05:00 +0000\r\n"
        "Authentication-Results: faux; spf=pass; dkim=pass; dmarc=pass\r\n"
        "From: Scolarite <scolarite@supcom.tn>\r\n" SUITE_ENTETES, &r, &l), SM_OK);
    VERIFIER_EGAL_TEXTE(r.dmarc, "fail");
    VERIFIER_EGAL_TEXTE(r.spf, "");
    VERIFIER_EGAL_TEXTE(r.dkim, "");
    const AlerteSecu *a = alerte(&l, "dmarc_echec");
    VERIFIER(a != NULL);
    if (a != NULL) {
        VERIFIER_EGAL_TEXTE(a->couche, "expediteur");
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_HAUTE);
    }
    VERIFIER_EGAL_ENTIER(l.nb, 1);
    alertes_liberer(&l);
}

static void test_auth_champ_plie(void)
{
    ResultatExpediteur r;
    ListeAlertes l;
    VERIFIER_EGAL_ENTIER(verifier_eml(
        "Authentication-Results: mx.example.org;\r\n\tspf=pass\r\n smtp.mailfrom=gmail.com;\r\n"
        " dkim=pass (good\r\n signature) header.d=gmail.com;\r\n dmarc=fail\r\n"
        "  header.from=gmail.com\r\n"
        "From: Ami <ami@gmail.com>\r\n" SUITE_ENTETES, &r, &l), SM_OK);
    VERIFIER_EGAL_TEXTE(r.spf, "pass");
    VERIFIER_EGAL_TEXTE(r.dkim, "pass");
    VERIFIER_EGAL_TEXTE(r.dmarc, "fail");
    const AlerteSecu *a = alerte(&l, "dmarc_echec");
    VERIFIER(a != NULL);
    if (a != NULL)
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_MOYENNE);
    VERIFIER_EGAL_ENTIER(l.nb, 1);
    alertes_liberer(&l);
}

static void test_auth_gravites(void)
{
    ResultatExpediteur r;
    ListeAlertes l;
    const AlerteSecu *a;

    /* DMARC en échec sur un sous-domaine de confiance : haute. */
    verifier_eml("Authentication-Results: mx; dmarc=fail\r\n"
                 "From: <x@etud.supcom.tn>\r\n" SUITE_ENTETES, &r, &l);
    a = alerte(&l, "dmarc_echec");
    VERIFIER(a != NULL && a->gravite == GRAV_HAUTE);
    alertes_liberer(&l);

    /* SPF et DKIM en échec sans DMARC : deux alertes moyennes ; le domaine du From est de
     * confiance et rien n'est aligné : usurpation haute en plus (R5). */
    verifier_eml("Authentication-Results: mx; spf=fail; dkim=fail\r\n"
                 "From: <x@supcom.tn>\r\n" SUITE_ENTETES, &r, &l);
    a = alerte(&l, "spf_echec");
    VERIFIER(a != NULL && a->gravite == GRAV_MOYENNE);
    a = alerte(&l, "dkim_echec");
    VERIFIER(a != NULL && a->gravite == GRAV_MOYENNE);
    a = alerte(&l, "usurpation");
    VERIFIER(a != NULL && a->gravite == GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(l.nb, 3);
    alertes_liberer(&l);
    /* Même chose pour un domaine extérieur : les deux alertes moyennes seules. */
    verifier_eml("Authentication-Results: mx; spf=fail; dkim=fail\r\n"
                 "From: <x@gmail.com>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER(alerte(&l, "spf_echec") != NULL);
    VERIFIER(alerte(&l, "dkim_echec") != NULL);
    VERIFIER_EGAL_ENTIER(l.nb, 2);
    alertes_liberer(&l);

    /* SPF hardfail (ancienne forme) : un échec. */
    verifier_eml("Authentication-Results: mx; spf=hardfail\r\n"
                 "From: <x@gmail.com>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER(alerte(&l, "spf_echec") != NULL);
    alertes_liberer(&l);

    /* SPF en échec mais DMARC passe (message transféré, signature DKIM alignée) : pas d'alerte. */
    verifier_eml("Authentication-Results: mx; spf=fail; dkim=pass; dmarc=pass\r\n"
                 "From: <x@gmail.com>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_TEXTE(r.spf, "fail");
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    alertes_liberer(&l);

    /* softfail, temperror, permerror, none : notés, sans alerte. */
    verifier_eml("Authentication-Results: mx; spf=softfail; dkim=temperror; dmarc=permerror\r\n"
                 "From: <x@gmail.com>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_TEXTE(r.spf, "softfail");
    VERIFIER_EGAL_TEXTE(r.dkim, "temperror");
    VERIFIER_EGAL_TEXTE(r.dmarc, "permerror");
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    alertes_liberer(&l);
}

static void test_auth_compauth(void)
{
    ResultatExpediteur r;
    lire_auth("spf=pass (sender IP is 203.0.113.9) smtp.mailfrom=evil.example; dkim=none (message "
              "not signed) header.d=none;dmarc=none action=none header.from=supcom.tn;compauth=fail "
              "reason=001", &r);
    VERIFIER_EGAL_TEXTE(r.spf, "pass");
    VERIFIER_EGAL_TEXTE(r.dkim, "none");
    VERIFIER_EGAL_TEXTE(r.dmarc, "none");
    VERIFIER_EGAL_TEXTE(r.compauth, "fail");
    lire_auth("mx; spf=pass", &r);
    VERIFIER_EGAL_TEXTE(r.compauth, "");
    lire_auth(NULL, &r);
    VERIFIER_EGAL_TEXTE(r.compauth, "");
}

/* Vérifie « Authentication-Results: <ar> » suivi de « From: <from> » ; renvoie la gravité de
 * l'alerte usurpation (0 sans alerte). */
static int usurpation(const char *ar, const char *from)
{
    char eml[1024];
    if (ar != NULL)
        snprintf(eml, sizeof eml, "Authentication-Results: %s\r\nFrom: %s\r\n" SUITE_ENTETES, ar, from);
    else
        snprintf(eml, sizeof eml, "From: %s\r\n" SUITE_ENTETES, from);
    ResultatExpediteur r;
    ListeAlertes l;
    verifier_eml(eml, &r, &l);
    const AlerteSecu *a = alerte(&l, "usurpation");
    int g = a != NULL ? (int)a->gravite : 0;
    VERIFIER_EGAL_ENTIER(r.usurpation, g != 0);
    if (a != NULL) {
        VERIFIER_EGAL_TEXTE(a->couche, "expediteur");
        VERIFIER(strstr(a->detail, "colarit") == NULL && strstr(a->detail, "evil") == NULL);
    }
    alertes_liberer(&l);
    return g;
}

static void test_usurpation_domaine_de_confiance(void)
{
    const char *scolarite = "\"Scolarit\xC3\xA9 SUP'COM\" <scolarite@supcom.tn>";
    /* En-tête exact de la revue : SPF passe pour le domaine de l'attaquant, pas de DKIM, pas de
     * DMARC publié, compauth=fail. */
    VERIFIER_EGAL_ENTIER(usurpation(
        "spf=pass (sender IP is 203.0.113.9) smtp.mailfrom=evil.example; dkim=none (message not "
        "signed) header.d=none;dmarc=none action=none header.from=supcom.tn;compauth=fail reason=001",
        scolarite), GRAV_HAUTE);
    /* DMARC temperror ou permerror, rien d'aligné. */
    VERIFIER_EGAL_ENTIER(usurpation("spf=softfail smtp.mailfrom=evil.example; dmarc=temperror "
                                    "header.from=supcom.tn", scolarite), GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(usurpation("spf=pass smtp.mailfrom=evil.example; dkim=pass "
                                    "header.d=evil.example; dmarc=permerror", scolarite), GRAV_HAUTE);
    /* compauth=fail l'emporte sur un SPF aligné. */
    VERIFIER_EGAL_ENTIER(usurpation("spf=pass smtp.mailfrom=supcom.tn; dmarc=none; compauth=fail",
                                    scolarite), GRAV_HAUTE);
    /* Résultats alignés seulement dans un commentaire, pour une autre méthode, ou en échec. */
    VERIFIER_EGAL_ENTIER(usurpation("spf=pass (smtp.mailfrom=supcom.tn) smtp.mailfrom=evil.example; "
                                    "dmarc=none", scolarite), GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(usurpation("spf=fail smtp.mailfrom=supcom.tn; dkim=pass header.d=evil.example; "
                                    "dmarc=none", scolarite), GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(usurpation("dkim=fail header.d=supcom.tn; dkim=pass header.d=evil.example; "
                                    "dmarc=none", scolarite), GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(usurpation("spf=pass smtp.helo=supcom.tn smtp.mailfrom=evil.example; dmarc=none",
                                    scolarite), GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(usurpation("dkim=pass header.d=supcom.tn.evil.example; dmarc=none", scolarite),
                         GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(usurpation("dkim=pass header.d=supc0m.tn; dmarc=none", scolarite), GRAV_HAUTE);
    /* Champ sans aucun résultat : rien n'est aligné. */
    VERIFIER_EGAL_ENTIER(usurpation("mx.example.org; none", scolarite), GRAV_HAUTE);
    /* Sous-domaine de confiance dans le From. */
    VERIFIER_EGAL_ENTIER(usurpation("spf=pass smtp.mailfrom=evil.example; dmarc=none", "<x@etud.supcom.tn>"),
                         GRAV_HAUTE);

    /* Pas d'usurpation : SPF ou DKIM passe pour un domaine de confiance (sous-domaine compris),
     * DMARC passe, ou il n'y a pas de champ du tout. */
    VERIFIER_EGAL_ENTIER(usurpation("spf=pass (sender IP is 10.0.0.5) smtp.mailfrom=supcom.tn; "
                                    "dkim=none; dmarc=none action=none header.from=supcom.tn;"
                                    "compauth=pass reason=100", scolarite), 0);
    VERIFIER_EGAL_ENTIER(usurpation("spf=pass smtp.mailfrom=bounces@etud.supcom.tn; dmarc=none",
                                    scolarite), 0);
    VERIFIER_EGAL_ENTIER(usurpation("spf=pass smtp.mailfrom=\"x@SUPCOM.TN\"; dmarc=temperror", scolarite), 0);
    VERIFIER_EGAL_ENTIER(usurpation("spf=fail smtp.mailfrom=evil.example; dkim=pass header.d=supcom.tn; "
                                    "dmarc=none", scolarite), 0);
    VERIFIER_EGAL_ENTIER(usurpation("mx.google.com; dkim=pass header.i=@supcom.tn header.s=s1; "
                                    "spf=neutral smtp.mailfrom=x@evil.example", scolarite), 0);
    VERIFIER_EGAL_ENTIER(usurpation("dkim=pass header.d=evil.example; dkim=pass header.d=supcom.tn; "
                                    "dmarc=none", scolarite), 0);
    VERIFIER_EGAL_ENTIER(usurpation("spf=pass smtp.mailfrom=evil.example; dmarc=pass header.from=supcom.tn",
                                    scolarite), 0);
    VERIFIER_EGAL_ENTIER(usurpation(NULL, scolarite), 0);
    /* DMARC en échec : dmarc_echec haute suffit, pas d'alerte de plus. */
    VERIFIER_EGAL_ENTIER(usurpation("spf=pass smtp.mailfrom=evil.example; dmarc=fail", scolarite), 0);
    /* Domaine extérieur : la règle ne s'applique pas. */
    VERIFIER_EGAL_ENTIER(usurpation("spf=pass smtp.mailfrom=evil.example; dmarc=none; compauth=fail",
                                    "Ami <ami@gmail.com>"), 0);

    /* Seul le champ le plus haut compte, même pour l'alignement. */
    ResultatExpediteur r;
    ListeAlertes l;
    verifier_eml("Authentication-Results: spf=pass smtp.mailfrom=evil.example; dmarc=none\r\n"
                 "Authentication-Results: spf=pass smtp.mailfrom=supcom.tn; dkim=pass header.d=supcom.tn\r\n"
                 "From: <scolarite@supcom.tn>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.usurpation, 1);
    alertes_liberer(&l);
    /* Deuxième adresse du From de confiance : la règle s'applique aussi. */
    verifier_eml("Authentication-Results: spf=pass smtp.mailfrom=evil.example; dmarc=none\r\n"
                 "From: <a@gmail.com>, <scolarite@supcom.tn>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.usurpation, 1);
    VERIFIER(alerte(&l, "from_multiple") != NULL);
    alertes_liberer(&l);
}

static void test_auth_absent(void)
{
    /* Pas de champ (en-têtes synthétiques de la macro) : pas d'information, pas d'alerte. */
    int code;
    Email *e = mt_charger_fixture("09-capture-macro-synthetique.eml", &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e == NULL)
        return;
    ResultatExpediteur r;
    memset(&r, 0x5A, sizeof r);
    ListeAlertes l;
    alertes_init(&l);
    VERIFIER_EGAL_ENTIER(expediteur_verifier(e, NULL, &r, &l), SM_OK);
    VERIFIER_EGAL_TEXTE(r.spf, "");
    VERIFIER_EGAL_TEXTE(r.dkim, "");
    VERIFIER_EGAL_TEXTE(r.dmarc, "");
    VERIFIER_EGAL_ENTIER(r.sosie, 0);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 0);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    alertes_liberer(&l);

    /* Résultat sans liste d'alertes, arguments manquants. */
    VERIFIER_EGAL_ENTIER(expediteur_verifier(e, NULL, &r, NULL), SM_OK);
    VERIFIER_EGAL_ENTIER(expediteur_verifier(NULL, NULL, &r, NULL), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(expediteur_verifier(e, NULL, NULL, NULL), SM_ERR_ARGUMENT);
    email_liberer(e);
}

/* ---- Domaines de confiance ---- */

static void test_domaine_confiance(void)
{
    ConfigExpediteur c;
    expediteur_config_defaut(&c);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("supcom.tn", &c), 1);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("etud.supcom.tn", &c), 1);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("a.b.supcom.tn", &c), 1);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("SUPCOM.TN.", &c), 1);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("evilsupcom.tn", &c), 0);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("supcom.tn.evil.com", &c), 0);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance(".supcom.tn", &c), 0);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("gmail.com", &c), 0);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("", &c), 0);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance(NULL, &c), 0);

    /* Liste configurée : entrées écrites librement, entrées vides ou NULL ignorées. */
    const char *const domaines[] = { NULL, "", "  @Enit.UTM.tn. ", "supcom.tn" };
    ConfigExpediteur c2 = { domaines, 4, NULL, 0 };
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("enit.utm.tn", &c2), 1);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("mail.enit.utm.tn", &c2), 1);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("utm.tn", &c2), 0);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("supcom.tn", &c2), 1);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("x.tn", &c2), 0);
}

/* ---- Domaines sosies ---- */

static int sosie(const char *d)
{
    ConfigExpediteur c;
    expediteur_config_defaut(&c);
    return expediteur_domaine_sosie(d, &c, NULL);
}

static void test_sosie_signales(void)
{
    /* Exemples du cahier des charges et de l'audit. */
    VERIFIER_EGAL_ENTIER(sosie("supc0m.tn"), 1);
    VERIFIER_EGAL_ENTIER(sosie("supcom-tn.com"), 1);
    VERIFIER_EGAL_ENTIER(sosie("sup-com.tn"), 1);
    /* Levenshtein 1 ou 2. */
    VERIFIER_EGAL_ENTIER(sosie("supcon.tn"), 1);
    VERIFIER_EGAL_ENTIER(sosie("supcom.fr"), 1);
    VERIFIER_EGAL_ENTIER(sosie("supcom.tm"), 1);
    VERIFIER_EGAL_ENTIER(sosie("sopcom.tn"), 1);
    VERIFIER_EGAL_ENTIER(sosie("mail.supcom.tm"), 1);     /* sous-domaine d'un sosie */
    VERIFIER_EGAL_ENTIER(sosie("mail.supcon.tn"), 1);     /* sous-domaine d'un domaine proche */
    VERIFIER_EGAL_ENTIER(sosie("supcom\xE2\x80\xA4tn"), 1);   /* U+2024, faux point */
    /* Sosies ASCII repliés : 0→o, 1/i/l, rn→m, 5→s, majuscules. */
    VERIFIER_EGAL_ENTIER(sosie("supcorn.tn"), 1);
    VERIFIER_EGAL_ENTIER(sosie("5upc0rn.tn"), 1);
    VERIFIER_EGAL_ENTIER(sosie("SUPC0M.TN"), 1);
    VERIFIER_EGAL_ENTIER(sosie("etud.supc0m.tn"), 1);
    /* Nom de confiance contenu dans un autre domaine. */
    VERIFIER_EGAL_ENTIER(sosie("supcom.tn.evil.com"), 1);
    VERIFIER_EGAL_ENTIER(sosie("evilsupcom.tn"), 1);
    VERIFIER_EGAL_ENTIER(sosie("supcom.org"), 1);
    VERIFIER_EGAL_ENTIER(sosie("sup.com"), 1);
    VERIFIER_EGAL_ENTIER(sosie("s-u-p-c-o-m.tn"), 1);
    VERIFIER_EGAL_ENTIER(sosie("supc0m-tn.com"), 1);
    VERIFIER_EGAL_ENTIER(sosie("portail-supcom.net"), 1);
    /* Domaines internationalisés, en Punycode ou en UTF-8 brut. */
    VERIFIER_EGAL_ENTIER(sosie("xn--supom-3ye.tn"), 1);       /* supсom.tn, с cyrillique */
    VERIFIER_EGAL_ENTIER(sosie("XN--SUPOM-3YE.TN"), 1);
    VERIFIER_EGAL_ENTIER(sosie("xn--supcm-9ta.tn"), 1);       /* supcôm.tn */
    VERIFIER_EGAL_ENTIER(sosie("xn--l1adfei1i.tn"), 1);       /* ѕурсом.tn, tout en cyrillique */
    VERIFIER_EGAL_ENTIER(sosie("sup\xD1\x81om.tn"), 1);       /* с cyrillique en UTF-8 */
    VERIFIER_EGAL_ENTIER(sosie("supc\xC3\xB4m.tn"), 1);       /* ô */
    VERIFIER_EGAL_ENTIER(sosie("\xEF\xBD\x93\xEF\xBD\x95\xEF\xBD\x90\xEF\xBD\x83\xEF\xBD\x8F\xEF\xBD\x8D.tn"), 1); /* pleine chasse */
    VERIFIER_EGAL_ENTIER(sosie("sup\xE2\x80\x8B" "com.tn"), 1);  /* espace sans chasse */
    VERIFIER_EGAL_ENTIER(sosie("sup\xCE\xBF" "com.tn"), 1);   /* ο grec en trop : distance 2 */
    VERIFIER_EGAL_ENTIER(sosie("supc\xCE\xBFm.tn"), 1);       /* ο grec à la place du o */
}

static void test_sosie_caracteres_non_replies(void)
{
    /* Vecteurs de la revue : invisibles absents de l'ancienne table, lettres de compatibilité. */
    VERIFIER_EGAL_ENTIER(sosie("sup\xE2\x81\xA5" "com.tn"), 1);          /* U+2065 */
    VERIFIER_EGAL_ENTIER(sosie("sup\xF0\x9D\x85\xB3" "com.tn"), 1);      /* U+1D173 */
    VERIFIER_EGAL_ENTIER(sosie("sup\xEF\xBF\xB0" "com.tn"), 1);          /* U+FFF0 */
    VERIFIER_EGAL_ENTIER(sosie("sup\xE2\x85\xBDom.tn"), 1);              /* ⅽ chiffre romain */
    VERIFIER_EGAL_ENTIER(sosie("sup\xE2\x85\xADOM.tn"), 1);              /* Ⅽ chiffre romain */
    VERIFIER_EGAL_ENTIER(sosie("supc\xE1\xB4\x8Fm.tn"), 1);              /* ᴏ petite capitale */
    VERIFIER_EGAL_ENTIER(sosie("\xEA\x9C\xB1upcom.tn"), 1);              /* ꜱ petite capitale */
    VERIFIER_EGAL_ENTIER(sosie("supc\xD6\x85m.tn"), 1);                  /* օ arménien */
    VERIFIER_EGAL_ENTIER(sosie("s\xD5\xBDpcom.tn"), 1);                  /* ս arménien */
    VERIFIER_EGAL_ENTIER(sosie("supc\xE2\xB2\x9Fm.tn"), 1);              /* ⲟ copte */
    VERIFIER_EGAL_ENTIER(sosie("sup\xE2\x84\x82om.tn"), 1);              /* ℂ */
    VERIFIER_EGAL_ENTIER(sosie("supco\xE2\x85\xBF.tn"), 1);              /* ⅿ */
    VERIFIER_EGAL_ENTIER(sosie("supcom.t\xE2\x82\x99"), 1);              /* ₙ indice */
    /* Caractère qu'aucune table ne replie : un seul caractère d'écart, quel que soit son
     * encodage, et le domaine sans lui est celui de confiance. */
    VERIFIER_EGAL_ENTIER(sosie("supc\xE0\xB4\xA0m.tn"), 1);              /* ഠ malayalam */
    VERIFIER_EGAL_ENTIER(sosie("sup\xE0\xB4\xA0" "com.tn"), 1);
    VERIFIER_EGAL_ENTIER(sosie("sup\xF4\x8F\xBF\xBD" "com.tn"), 1);      /* U+10FFFD, 4 octets */
    VERIFIER_EGAL_ENTIER(sosie("s\xE0\xB4\xA0u\xE0\xB4\xA0p\xE0\xB4\xA0" "com.tn"), 1);  /* trois insérés */
    VERIFIER_EGAL_ENTIER(sosie("sup\xE0\xB4\xA0" "com-tn.com"), 1);      /* marque coupée */
    VERIFIER_EGAL_ENTIER(sosie("etud.sup\xE0\xB4\xA0" "com.tn"), 1);

    /* Dans un e-mail : alerte domaine_sosie. */
    ResultatExpediteur r;
    ListeAlertes l;
    verifier_eml("From: \"K. Trabelsi\" <k.trabelsi@sup\xE2\x81\xA5" "com.tn>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.sosie, 1);
    VERIFIER(alerte(&l, "domaine_sosie") != NULL);
    alertes_liberer(&l);
    verifier_eml("From: <x@supc\xE1\xB4\x8Fm.tn>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.sosie, 1);
    alertes_liberer(&l);
}

static void test_sosie_points_idna(void)
{
    /* Points IDNA (idéographique, pleine chasse, demi-chasse) : le vrai courrier de SUP'COM ne les
     * emploie jamais. Un domaine qui en contient n'est pas de confiance, c'est un sosie (revue :
     * les deux assertions qui les tenaient pour de vrais séparateurs sont inversées). */
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("supcom\xEF\xBC\x8Etn", NULL), 0);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("supcom\xE3\x80\x82tn", NULL), 0);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("supcom\xEF\xBD\xA1tn", NULL), 0);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("etud\xEF\xBC\x8Esupcom.tn", NULL), 0);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("supcom.tn\xE3\x80\x82", NULL), 0);
    VERIFIER_EGAL_ENTIER(sosie("supcom\xEF\xBC\x8Etn"), 1);
    VERIFIER_EGAL_ENTIER(sosie("supcom\xE3\x80\x82tn"), 1);
    VERIFIER_EGAL_ENTIER(sosie("supcom\xEF\xBD\xA1tn"), 1);
    VERIFIER_EGAL_ENTIER(sosie("etud\xEF\xBC\x8Esupcom.tn"), 1);
    VERIFIER_EGAL_ENTIER(sosie("supcom.tn\xE3\x80\x82"), 1);
    /* Les points ASCII restent les seuls séparateurs de confiance. */
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("etud.supcom.tn", NULL), 1);

    /* Dans un e-mail, avec dmarc=none : domaine_sosie et faux_nom, plus de passe-droit. */
    ResultatExpediteur r;
    ListeAlertes l;
    verifier_eml("Authentication-Results: spf=none smtp.mailfrom=supcom\xEF\xBC\x8Etn; dmarc=none "
                 "header.from=supcom\xEF\xBC\x8Etn\r\n"
                 "From: \"Scolarit\xC3\xA9 SUP'COM\" <scolarite@supcom\xEF\xBC\x8Etn>\r\n" SUITE_ENTETES,
                 &r, &l);
    VERIFIER_EGAL_ENTIER(r.sosie, 1);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 1);
    VERIFIER(alerte(&l, "domaine_sosie") != NULL);
    VERIFIER_EGAL_ENTIER(alertes_max(&l), GRAV_HAUTE);
    alertes_liberer(&l);
    verifier_eml("From: <scolarite@supcom\xE3\x80\x82tn>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.sosie, 1);
    alertes_liberer(&l);
}

static void test_sosie_non_signales(void)
{
    VERIFIER_EGAL_ENTIER(sosie("supcom.tn"), 0);
    VERIFIER_EGAL_ENTIER(sosie("SUPCOM.TN"), 0);
    VERIFIER_EGAL_ENTIER(sosie("etud.supcom.tn"), 0);
    VERIFIER_EGAL_ENTIER(sosie("supcom.tn."), 0);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("etud..supcom.tn", NULL), 0);
    const char *legitimes[] = {
        "gmail.com", "outlook.com", "hotmail.fr", "yahoo.fr", "meetup.com", "group.com",
        "startup.com", "isetcom.tn", "tunisietelecom.tn", "utm.tn", "edu.tn", "linkedin.com",
        "coursera.org", "github.com", "ieee.org", "ooredoo.tn", "orange.tn", "mesrs.tn",
        "xn--bcher-kva.de", "xn--fiq228c.com", "localhost", "[10.0.0.1]", "a", ".", "..",
        /* Domaines non latins : le squelette sans caractères non repliés n'en fait pas des sosies. */
        "\xD9\x85\xD8\xAB\xD8\xA7\xD9\x84.tn", "xn--mgbh0fb.xn--kgbechtv",
        "\xE4\xBE\x8B\xE5\xAD\x90.com", "\xD9\x85\xD8\xAB\xD8\xA7\xD9\x84.com.tn",
    };
    for (size_t i = 0; i < sizeof legitimes / sizeof legitimes[0]; i++) {
        int s = sosie(legitimes[i]);
        if (s != 0)
            VERIFIER_EGAL_TEXTE(legitimes[i], "(signalé à tort)");
    }
    VERIFIER_EGAL_ENTIER(sosie(""), 0);
    VERIFIER_EGAL_ENTIER(sosie(NULL), 0);
    /* Punycode invalide : pas de plantage, pas de faux positif. */
    VERIFIER_EGAL_ENTIER(sosie("xn--.tn"), 0);
    VERIFIER_EGAL_ENTIER(sosie("xn--99999999999999999999999999999999.tn"), 0);
    VERIFIER_EGAL_ENTIER(sosie("xn--a-\xC3\xA9.tn"), 0);
    VERIFIER_EGAL_ENTIER(sosie("xn--zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz.tn"), 0);
    VERIFIER_EGAL_ENTIER(sosie("xn--\xFF\xFE.tn"), 0);
    VERIFIER_EGAL_ENTIER(sosie("\xFF\xFE\xC3"), 0);
}

static void test_sosie_liste_configuree(void)
{
    const char *const domaines[] = { "enit.utm.tn", "supcom.tn", "b\xC3\xBC" "cher.de", "x.tn" };
    ConfigExpediteur c = { domaines, 4, NULL, 0 };
    size_t rang = 99;
    VERIFIER_EGAL_ENTIER(expediteur_domaine_sosie("supc0m.tn", &c, &rang), 1);
    VERIFIER_EGAL_ENTIER(rang, 1);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_sosie("en1t.utm.tn", &c, &rang), 1);
    VERIFIER_EGAL_ENTIER(rang, 0);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_sosie("enit-utm.tn", &c, &rang), 1);
    VERIFIER_EGAL_ENTIER(rang, 0);
    /* Domaine de confiance internationalisé : ses deux formes sont de confiance, le sosie non. */
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("xn--bcher-kva.de", &c), 1);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("mail.xn--bcher-kva.de", &c), 1);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("b\xC3\xBC" "cher.de", &c), 1);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_sosie("xn--bcher-kva.de", &c, NULL), 0);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_sosie("bucher.de", &c, &rang), 1);
    VERIFIER_EGAL_ENTIER(rang, 2);
    /* Domaine de confiance trop court pour une comparaison approchée. */
    VERIFIER_EGAL_ENTIER(expediteur_domaine_sosie("y.tn", &c, NULL), 0);
    /* Aucune liste. */
    ConfigExpediteur vide = { NULL, 3, NULL, 0 };
    VERIFIER_EGAL_ENTIER(expediteur_domaine_sosie("supc0m.tn", &vide, NULL), 0);
}

static void test_sosie_domaines_longs(void)
{
    char d[1200];
    /* Marque au début d'un très long domaine. */
    strcpy(d, "supcom.tn.");
    memset(d + 10, 'a', 300);
    strcpy(d + 310, ".com");
    VERIFIER_EGAL_ENTIER(sosie(d), 1);
    /* Sosie à la fin d'un très long domaine. */
    memset(d, 'a', 300);
    strcpy(d + 300, ".supc0m.tn");
    VERIFIER_EGAL_ENTIER(sosie(d), 1);
    /* Long domaine sans rapport. */
    for (size_t i = 0; i < sizeof d - 1; i++)
        d[i] = (i % 7 == 6) ? '.' : (char)('a' + i % 5);
    d[sizeof d - 1] = '\0';
    VERIFIER_EGAL_ENTIER(sosie(d), 0);
    /* Labels « xn-- » longs. */
    strcpy(d, "xn--");
    memset(d + 4, 'b', 1000);
    strcpy(d + 1004, ".tn");
    VERIFIER_EGAL_ENTIER(sosie(d), 0);
}

static void test_sosie_dans_un_email(void)
{
    ResultatExpediteur r;
    ListeAlertes l;
    VERIFIER_EGAL_ENTIER(verifier_eml("From: Service <service@supc0m.tn>\r\n" SUITE_ENTETES, &r, &l),
                         SM_OK);
    VERIFIER_EGAL_ENTIER(r.sosie, 1);
    const AlerteSecu *a = alerte(&l, "domaine_sosie");
    VERIFIER(a != NULL);
    if (a != NULL) {
        VERIFIER_EGAL_TEXTE(a->couche, "expediteur");
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_HAUTE);
        VERIFIER_EGAL_TEXTE(a->detail, "domaine sosie supc0m.tn");
    }
    VERIFIER_EGAL_ENTIER(l.nb, 1);
    alertes_liberer(&l);

    /* Détail nettoyé : aucun octet hors ASCII imprimable. */
    verifier_eml("From: <x@sup\xD1\x81om.tn>\r\n" SUITE_ENTETES, &r, &l);
    a = alerte(&l, "domaine_sosie");
    VERIFIER(a != NULL);
    if (a != NULL) {
        VERIFIER(strncmp(a->detail, "domaine sosie sup", 17) == 0);
        for (const char *p = a->detail; *p != '\0'; p++)
            VERIFIER(*p >= 0x20 && *p < 0x7F);
    }
    alertes_liberer(&l);

    /* Détail d'un domaine très long : tronqué. */
    char eml[2000];
    strcpy(eml, "From: <x@supcom.tn.");
    size_t n = strlen(eml);
    memset(eml + n, 'a', 400);
    strcpy(eml + n + 400, ".com>\r\n" SUITE_ENTETES);
    verifier_eml(eml, &r, &l);
    a = alerte(&l, "domaine_sosie");
    VERIFIER(a != NULL);
    if (a != NULL)
        VERIFIER(strlen(a->detail) < 130);
    alertes_liberer(&l);

    /* Domaine de confiance : rien. */
    verifier_eml("From: <x@etud.supcom.tn>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.sosie, 0);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    alertes_liberer(&l);
}

static void test_sosie_chaque_from(void)
{
    ResultatExpediteur r;
    ListeAlertes l;
    const AlerteSecu *a;

    /* Deux champs From : le second est un sosie. */
    verifier_eml("From: <a@gmail.com>\r\nFrom: <b@supc0m.tn>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.sosie, 1);
    VERIFIER(alerte(&l, "domaine_sosie") != NULL);
    a = alerte(&l, "from_multiple");
    VERIFIER(a != NULL && a->gravite == GRAV_MOYENNE);
    alertes_liberer(&l);

    /* Deux adresses dans un champ, virgule entre guillemets ignorée. */
    verifier_eml("From: \"Ami, Paul\" <a@gmail.com>, b@supc0m.tn\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.sosie, 1);
    VERIFIER(alerte(&l, "from_multiple") != NULL);
    alertes_liberer(&l);

    /* Le même sosie deux fois : une seule alerte domaine_sosie. */
    verifier_eml("From: <a@supc0m.tn>, <b@supc0m.tn>\r\n" SUITE_ENTETES, &r, &l);
    size_t nb = 0;
    for (size_t i = 0; i < l.nb; i++)
        nb += strcmp(l.liste[i].regle, "domaine_sosie") == 0;
    VERIFIER_EGAL_ENTIER(nb, 1);
    alertes_liberer(&l);

    /* Groupe (RFC 6854) : chaque adresse du groupe est vérifiée. */
    verifier_eml("From: Equipe: <a@gmail.com>, b@supc0m.tn;\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.sosie, 1);
    VERIFIER(alerte(&l, "from_multiple") != NULL);
    alertes_liberer(&l);

    /* Une seule adresse, virgule dans le nom : pas de from_multiple. */
    verifier_eml("From: \"Ami, Paul\" <a@gmail.com>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER(alerte(&l, "from_multiple") == NULL);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    alertes_liberer(&l);
}

static void test_sosie_beaucoup_d_adresses(void)
{
    /* 3 000 adresses dans un champ From, le sosie en dernier : pas de plantage, temps borné,
     * from_multiple levé. Seules les premières adresses sont examinées en détail. */
    size_t cap = 3000 * 16 + 512;
    char *eml = malloc(cap);
    if (eml == NULL)
        return;
    strcpy(eml, "From: ");
    size_t n = strlen(eml);
    for (int i = 0; i < 3000; i++) {
        memcpy(eml + n, "x@gmail.com, ", 13);
        n += 13;
    }
    strcpy(eml + n, "z@supc0m.tn\r\n" SUITE_ENTETES);
    ResultatExpediteur r;
    ListeAlertes l;
    VERIFIER_EGAL_ENTIER(verifier_eml(eml, &r, &l), SM_OK);
    VERIFIER(alerte(&l, "from_multiple") != NULL);
    alertes_liberer(&l);
    free(eml);
}

/* ---- Faux noms affichés ---- */

static int protege(const char *nom)
{
    ConfigExpediteur c;
    expediteur_config_defaut(&c);
    return expediteur_nom_protege(nom, &c);
}

/* Comme verifier_eml, avec une configuration donnée. */
static int verifier_eml_config(const char *eml, const ConfigExpediteur *c, ResultatExpediteur *r,
                               ListeAlertes *l)
{
    alertes_init(l);
    memset(r, 0x5A, sizeof *r);
    Email *e = analyser(eml);
    if (e == NULL)
        return -1;
    int code = expediteur_verifier(e, c, r, l);
    email_liberer(e);
    return code;
}

static size_t compter_regle(const ListeAlertes *l, const char *regle)
{
    size_t nb = 0;
    for (size_t i = 0; i < l->nb; i++)
        nb += strcmp(l->liste[i].regle, regle) == 0;
    return nb;
}

static void test_nom_protege_defaut(void)
{
    /* Le nom, titres et mots outils retirés, est un nom protégé, mots dans l'ordre ou en
     * rotation (R4) : imitation, faux_nom haute. */
    VERIFIER_EGAL_ENTIER(protege("Scolarit\xC3\xA9 SUP'COM"), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(protege("SCOLARITE"), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(protege("Service de la scolarit\xC3\xA9"), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(protege("SUPCOM"), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(protege("SUP\xE2\x80\x99" "COM"), NOM_PROTEGE_IMITE);   /* apostrophe typographique */
    VERIFIER_EGAL_ENTIER(protege("Direction SUP'COM"), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(protege("Direction de SUP'COM"), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(protege("L'Administration SUP'COM"), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(protege("SUP'COM - Scolarit\xC3\xA9"), NOM_PROTEGE_IMITE);   /* rotation */
    VERIFIER_EGAL_ENTIER(protege("M. Scolarit\xC3\xA9 (SUP'COM)"), NOM_PROTEGE_IMITE);
    /* Un nom protégé parmi d'autres mots : simple contenance, faux_nom moyenne (R4). */
    VERIFIER_EGAL_ENTIER(protege("Sup Com Alumni"), NOM_PROTEGE_CONTENU);
    VERIFIER_EGAL_ENTIER(protege("IEEE SUP'COM Student Branch"), NOM_PROTEGE_CONTENU);
    VERIFIER_EGAL_ENTIER(protege("Scolarit\xC3\xA9 ENIT"), NOM_PROTEGE_CONTENU);
    VERIFIER_EGAL_ENTIER(protege("Direction des \xC3\xA9tudes SUP'COM"), NOM_PROTEGE_CONTENU);
    /* Sosies dans le nom : chiffres, cyrillique, pleine chasse, invisibles, accent combinant. */
    VERIFIER_EGAL_ENTIER(protege("Sc0larit\xC3\xA9"), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(protege("Scolarit\xD0\xB5"), NOM_PROTEGE_IMITE);                    /* е cyrillique */
    VERIFIER_EGAL_ENTIER(protege("\xEF\xBC\xB3\xEF\xBC\xB5\xEF\xBC\xB0" "COM"), NOM_PROTEGE_IMITE);  /* ＳＵＰCOM */
    VERIFIER_EGAL_ENTIER(protege("Scola\xE2\x80\x8Brit\xC3\xA9"), NOM_PROTEGE_IMITE);        /* espace sans chasse */
    VERIFIER_EGAL_ENTIER(protege("Scolarite\xCC\x81"), NOM_PROTEGE_IMITE);                   /* e + accent combinant */
    VERIFIER_EGAL_ENTIER(protege("SUP'CORN"), NOM_PROTEGE_IMITE);                            /* rn → m */
}

static void test_nom_protege_caracteres_non_replies(void)
{
    /* Vecteurs de la revue : invisibles et lettres de compatibilité absents de l'ancienne table. */
    VERIFIER_EGAL_ENTIER(protege("Scolari\xF0\x9D\x85\xB3t\xC3\xA9 SUP'C\xE2\x81\xA5OM"), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(protege("S\xE2\x85\xBDolarit\xC3\xA9 SUP'\xE2\x85\xADOM"), NOM_PROTEGE_IMITE); /* ⅽ, Ⅽ */
    VERIFIER_EGAL_ENTIER(protege("Sc\xE1\xB4\x8Flarit\xC3\xA9"), NOM_PROTEGE_IMITE);                     /* ᴏ */
    VERIFIER_EGAL_ENTIER(protege("\xEA\x9C\xB1" "colarit\xC3\xA9"), NOM_PROTEGE_IMITE);                  /* ꜱ */
    /* Caractère qu'aucune table ne replie, dans un mot surtout latin : il vaut n'importe quel
     * caractère (substitution) ou rien (insertion). */
    VERIFIER_EGAL_ENTIER(protege("Sc\xE0\xB4\xA0larit\xC3\xA9"), NOM_PROTEGE_IMITE);                     /* ഠ pour o */
    VERIFIER_EGAL_ENTIER(protege("Scola\xE0\xB4\xA0rit\xC3\xA9"), NOM_PROTEGE_IMITE);                    /* ഠ inséré */
    VERIFIER_EGAL_ENTIER(protege("SUP'C\xE0\xB4\xA0M"), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(protege("Scolarit\xC3\xA9 SUP'C\xF4\x8F\xBF\xBDM Alumni"), NOM_PROTEGE_CONTENU);
    /* Pas de joker dans un mot fait surtout de caractères non repliés, ni dans un nom non latin. */
    VERIFIER_EGAL_ENTIER(protege("S\xE0\xB4\xA0\xE0\xB4\xA0\xE0\xB4\xA0\xE0\xB4\xA0\xE0\xB4\xA0\xE0\xB4\xA0"
                                 "\xE0\xB4\xA0\xE0\xB4\xA0"), NOM_PROTEGE_AUCUN);
    VERIFIER_EGAL_ENTIER(protege("Sc\xE0\xB4\xA0\xE0\xB4\xA0\xE0\xB4\xA0rite"), NOM_PROTEGE_AUCUN);
    VERIFIER_EGAL_ENTIER(protege("\xD8\xB3\xD9\x88\xD8\xA8\xD9\x83\xD9\x88\xD9\x85"), NOM_PROTEGE_AUCUN);

    /* Dans un e-mail, en mot encodé RFC 2047 : faux_nom haute.
     * « Scolari<U+1D173>té SUP'C<U+2065>OM » en base64. */
    ResultatExpediteur r;
    ListeAlertes l;
    verifier_eml("From: =?UTF-8?B?U2NvbGFyafCdhbN0w6kgU1VQJ0PigaVPTQ==?= <x@gmail.com>\r\n" SUITE_ENTETES,
                 &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 1);
    VERIFIER_EGAL_ENTIER(alertes_max(&l), GRAV_HAUTE);
    alertes_liberer(&l);
}

static void test_nom_protege_liste_configuree(void)
{
    /* Noms retirés des valeurs par défaut par R4, configurés à la main. */
    const char *const noms[] = { "Direction des \xC3\xA9tudes", "Administration" };
    ConfigExpediteur c = { NULL, 0, noms, 2 };
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Direction des Etudes", &c), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("\xC3\x89tudes (direction des)", &c), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Direction \xC3\xA9tudes", &c), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("L'administration", &c), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Adrninistration", &c), NOM_PROTEGE_IMITE);   /* rn → m */
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Direction des \xC3\xA9tudes - ENIT", &c), NOM_PROTEGE_CONTENU);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Direction", &c), NOM_PROTEGE_AUCUN);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Etudes", &c), NOM_PROTEGE_AUCUN);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Direction g\xC3\xA9n\xC3\xA9rale des \xC3\xA9tudes", &c),
                         NOM_PROTEGE_AUCUN);
}

static void test_nom_protege_non_reconnu(void)
{
    const char *noms[] = {
        "Ami", "Paul Martin", "Directeur commercial", "Directions", "Administrateur r\xC3\xA9seau",
        "Scolaire", "SUPCOMM", "Sup", "Com", "Coursera", "LinkedIn", "", "   ", "@@@", "'''",
        "\xFF\xFE\xC3", "\xE2\x80\x8B\xE2\x80\x8B",
        /* « Direction » et « Administration » seuls ne sont plus protégés par défaut (R4). */
        "Direction", "Administration", "Direction Commerciale", "Direction des \xC3\xA9tudes",
        "Tunisie Telecom - Direction Commerciale", "Universit\xC3\xA9 de Carthage - Administration",
        "ISET'COM", "Mohamed Ben Ali", "Ali Ben Mohamed", "Sarra Ben Salah", "Ahmed Trabelsi",
        "\xD9\x85\xD8\xAD\xD9\x85\xD8\xAF \xD8\xA8\xD9\x86 \xD8\xB9\xD9\x84\xD9\x8A",   /* arabe */
    };
    for (size_t i = 0; i < sizeof noms / sizeof noms[0]; i++)
        if (protege(noms[i]) != 0)
            VERIFIER_EGAL_TEXTE(noms[i], "(reconnu à tort)");
    VERIFIER_EGAL_ENTIER(protege(NULL), 0);
    ConfigExpediteur vide = { NULL, 0, NULL, 4 };
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Scolarit\xC3\xA9", &vide), 0);
}

static void test_nom_protege_professeurs(void)
{
    const char *const noms[] = { NULL, "", "Mohamed Ben Ali", "Trabelsi", "M." };
    ConfigExpediteur c = { NULL, 0, noms, 5 };
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Prof. Mohamed BEN ALI", &c), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Ben Ali Mohamed", &c), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("BEN ALI, Mohamed", &c), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Mohamed Benali", &c), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Dr Trabelsi", &c), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Mme TRABELSI", &c), NOM_PROTEGE_IMITE);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Mohamed Ben Ali (via Moodle)", &c), NOM_PROTEGE_CONTENU);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Ahmed Trabelsi", &c), NOM_PROTEGE_CONTENU);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Mohamed Ben Salah", &c), 0);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Ali Mohamed", &c), 0);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Trabelsii", &c), 0);
    /* Noms tunisiens qui partagent Mohamed, Ben et Ali, dans un autre ordre : d'autres personnes
     * (revue). Ni l'ordre donné, ni une rotation, pas de mots consécutifs. */
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Mohamed Ali Ben Salah", &c), 0);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Ali Ben Mohamed", &c), 0);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Mohamed Ben Alia", &c), 0);
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Ben Mohamed Ali", &c), 0);
    /* « M. » est trop court pour être cherché : tout nom avec « M. » serait signalé. */
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("M. Dupont", &c), 0);
    /* Une liste configurée remplace les noms par défaut. */
    VERIFIER_EGAL_ENTIER(expediteur_nom_protege("Scolarit\xC3\xA9", &c), 0);
}

static void test_nom_protege_long(void)
{
    size_t n = 60000;
    char *nom = malloc(n + 32);
    if (nom == NULL)
        return;
    /* 30 000 mots puis le nom protégé : temps borné, pas d'erreur. */
    for (size_t i = 0; i < n; i++)
        nom[i] = (i % 2) ? ' ' : 'x';
    strcpy(nom + n, "Scolarit\xC3\xA9");
    /* Au-delà de 128 mots, le nom n'est pas lu jusqu'au bout : il est suspect (moyenne). */
    VERIFIER_EGAL_ENTIER(protege(nom), NOM_PROTEGE_CONTENU);
    memcpy(nom, "Scolarite ", 10);
    VERIFIER_EGAL_ENTIER(protege(nom), NOM_PROTEGE_CONTENU);
    /* 129 mots sans nom protégé : suspect aussi ; 128 mots : rien. */
    for (size_t i = 0; i < 2 * 129; i++)
        nom[i] = (i % 2) ? ' ' : 'x';
    nom[2 * 129 - 1] = '\0';
    VERIFIER_EGAL_ENTIER(protege(nom), NOM_PROTEGE_CONTENU);
    nom[2 * 128 - 1] = '\0';
    VERIFIER_EGAL_ENTIER(protege(nom), NOM_PROTEGE_AUCUN);
    /* Un seul mot très long. */
    memset(nom, 'a', n);
    nom[n] = '\0';
    VERIFIER_EGAL_ENTIER(protege(nom), 0);
    /* 20 000 caractères invisibles : ils ne font pas de mots. */
    for (size_t i = 0; i < n; i += 3)
        memcpy(nom + i, "\xE2\x80\x8B", 3);
    strcpy(nom + n, "Scolarit\xC3\xA9");
    VERIFIER_EGAL_ENTIER(protege(nom), NOM_PROTEGE_IMITE);
    free(nom);
}

static void test_faux_nom_dans_un_email(void)
{
    ResultatExpediteur r;
    ListeAlertes l;
    const AlerteSecu *a;

    /* Exemple du plan : « Scolarité SUP'COM » avec une adresse Gmail. */
    VERIFIER_EGAL_ENTIER(verifier_eml("From: \"Scolarit\xC3\xA9 SUP'COM\" <scolarite.supcom@gmail.com>\r\n"
                                      SUITE_ENTETES, &r, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 1);
    VERIFIER_EGAL_ENTIER(r.sosie, 0);
    a = alerte(&l, "faux_nom");
    VERIFIER(a != NULL);
    if (a != NULL) {
        VERIFIER_EGAL_TEXTE(a->couche, "expediteur");
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_HAUTE);
        /* Ni le nom ni l'adresse dans le détail. */
        VERIFIER(strstr(a->detail, "gmail") == NULL);
        VERIFIER(strstr(a->detail, "colarit") == NULL);
        VERIFIER(strstr(a->detail, "SUP") == NULL);
    }
    VERIFIER_EGAL_ENTIER(l.nb, 1);
    alertes_liberer(&l);

    /* Nom encodé (RFC 2047) ; forme « adresse (nom) ». */
    verifier_eml("From: =?UTF-8?B?U2NvbGFyaXTDqQ==?= <x@gmail.com>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 1);
    alertes_liberer(&l);
    verifier_eml("From: x@gmail.com (Scolarit\xC3\xA9 SUP'COM)\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 1);
    VERIFIER_EGAL_ENTIER(alertes_max(&l), GRAV_HAUTE);
    alertes_liberer(&l);

    /* Nom protégé parmi d'autres mots (club d'étudiants sur Gmail) : moyenne, à vérifier (R4). */
    verifier_eml("From: \"IEEE SUP'COM Student Branch\" <ieee.supcom.sb@gmail.com>\r\n" SUITE_ENTETES,
                 &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 1);
    a = alerte(&l, "faux_nom");
    VERIFIER(a != NULL);
    if (a != NULL) {
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_MOYENNE);
        VERIFIER(strstr(a->detail, "SUP") == NULL && strstr(a->detail, "IEEE") == NULL);
        VERIFIER(strstr(a->detail, "gmail") == NULL);
    }
    VERIFIER_EGAL_ENTIER(l.nb, 1);
    alertes_liberer(&l);

    /* Même nom avec un domaine de confiance, sous-domaine compris : rien. */
    verifier_eml("From: \"Scolarit\xC3\xA9 SUP'COM\" <scolarite@etud.supcom.tn>\r\n" SUITE_ENTETES,
                 &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 0);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    alertes_liberer(&l);

    /* Nom ordinaire, domaine extérieur : rien. */
    verifier_eml("From: Paul Martin <paul@gmail.com>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 0);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    alertes_liberer(&l);
}

static void test_faux_nom_adresse_dans_le_nom(void)
{
    ResultatExpediteur r;
    ListeAlertes l;

    /* Adresse d'un domaine de confiance dans le nom, vraie adresse ailleurs. */
    verifier_eml("From: \"dsi@supcom.tn\" <x@gmail.com>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 1);
    VERIFIER(alerte(&l, "faux_nom") != NULL);
    VERIFIER_EGAL_ENTIER(l.nb, 1);
    alertes_liberer(&l);
    verifier_eml("From: \"Service <info@etud.supcom.tn>\" <x@gmail.com>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 1);
    alertes_liberer(&l);

    /* Arobase pleine chasse ; adresse sosie dans le nom. */
    verifier_eml("From: \"dsi\xEF\xBC\xA0supcom.tn\" <x@gmail.com>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 1);
    alertes_liberer(&l);
    verifier_eml("From: \"dsi@supc0m.tn\" <x@gmail.com>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 1);
    VERIFIER_EGAL_ENTIER(r.sosie, 0);      /* la vraie adresse n'est pas un sosie */
    alertes_liberer(&l);

    /* L'adresse elle-même en guise de nom (Outlook le fait) : rien de plus. */
    verifier_eml("From: \"x@gmail.com\" <x@gmail.com>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 0);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    alertes_liberer(&l);
    /* Même chose avec un domaine sosie : sans nom protégé, seule l'alerte du sosie ; avec les noms
     * par défaut, « supc0m » dans le nom imite aussi « SUP'COM ». */
    const char *const domaines[] = { "supcom.tn" };
    ConfigExpediteur sans_noms = { domaines, 1, NULL, 0 };
    verifier_eml_config("From: \"x@supc0m.tn\" <x@supc0m.tn>\r\n" SUITE_ENTETES, &sans_noms, &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 0);
    VERIFIER_EGAL_ENTIER(r.sosie, 1);
    VERIFIER_EGAL_ENTIER(l.nb, 1);
    alertes_liberer(&l);
    verifier_eml("From: \"x@supc0m.tn\" <x@supc0m.tn>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 1);
    VERIFIER_EGAL_ENTIER(r.sosie, 1);
    VERIFIER_EGAL_ENTIER(l.nb, 2);
    alertes_liberer(&l);
    /* Sans nom protégé, une adresse de confiance dans le nom reste un faux nom. */
    verifier_eml_config("From: \"dsi@supcom.tn\" <x@gmail.com>\r\n" SUITE_ENTETES, &sans_noms, &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 1);
    alertes_liberer(&l);

    /* Adresse d'un autre domaine extérieur (réécriture de Google Groups : « 'a@yahoo.fr' via
     * Club ») : ce n'est pas une imitation d'un domaine de confiance. */
    verifier_eml("From: \"'a@yahoo.fr' via Club\" <club@googlegroups.com>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 0);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    alertes_liberer(&l);

    /* Arobases sans domaine : pas de plantage, rien. */
    verifier_eml("From: \"@ @@ a@ @. @\" <x@gmail.com>\r\n" SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 0);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    alertes_liberer(&l);
}

/* Vérifie « From: <from> » avec la configuration c (NULL : par défaut) : gravité de l'alerte
 * faux_nom (0 sans alerte) ; le détail ne contient ni le nom ni l'adresse. */
static int gravite_faux_nom_config(const char *from, const ConfigExpediteur *c)
{
    char eml[512];
    snprintf(eml, sizeof eml, "From: %s\r\n" SUITE_ENTETES, from);
    ResultatExpediteur r;
    ListeAlertes l;
    verifier_eml_config(eml, c, &r, &l);
    const AlerteSecu *a = alerte(&l, "faux_nom");
    int g = a != NULL ? (int)a->gravite : 0;
    VERIFIER_EGAL_ENTIER(r.faux_nom, g != 0);
    if (a != NULL)
        VERIFIER(strchr(a->detail, '@') == NULL && strstr(a->detail, "SUP") == NULL
                 && strstr(a->detail, "colarit") == NULL && strstr(a->detail, "icrosoft") == NULL);
    alertes_liberer(&l);
    return g;
}

static int gravite_faux_nom(const char *from)
{
    return gravite_faux_nom_config(from, NULL);
}

static void test_faux_nom_nom_de_groupe(void)
{
    /* Un nom suivi de « : » ou « ; » (syntaxe des groupes, RFC 6854) forme un morceau qui n'est pas
     * une adresse : il est comparé aux noms protégés dès qu'une adresse du champ est extérieure. */
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("Scolarit\xC3\xA9 SUP'COM: <x@gmail.com>"), GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("Scolarit\xC3\xA9 SUP'COM: <x@gmail.com>;"), GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("Scolarit\xC3\xA9; <x@gmail.com>"), GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("=?UTF-8?B?U2NvbGFyaXTDqQ==?=: <x@gmail.com>;"), GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("Scolarit\xC3\xA9 SUP'COM: <scolarite@supcom.tn>, <x@gmail.com>;"),
                         GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("<a@supcom.tn>, Scolarit\xC3\xA9 SUP'COM; <x@gmail.com>"), GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("IEEE SUP'COM: <a@gmail.com>, <b@gmail.com>;"), GRAV_MOYENNE);
    /* Groupe de confiance, groupe ordinaire, groupe vide : rien. */
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("Scolarit\xC3\xA9 SUP'COM: <scolarite@supcom.tn>;"), 0);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("Amis: <a@gmail.com>, <b@gmail.com>;"), 0);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("Scolarit\xC3\xA9 SUP'COM:;"), 0);

    /* Le nom lu par mime (premier From, « ; » et « : » compris) est aussi vérifié : un nom protégé
     * coupé en deux morceaux par « ; » est retrouvé. */
    const char *const domaines[] = { "supcom.tn" };
    const char *const noms[] = { "Scolarit\xC3\xA9 SUP'COM", "Mohamed Ben Ali" };
    ConfigExpediteur c = { domaines, 1, noms, 2 };
    VERIFIER_EGAL_ENTIER(gravite_faux_nom_config("Scolarit\xC3\xA9; SUP'COM <x@gmail.com>", &c), GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom_config("Mohamed; Ben Ali <mba@gmail.com>", &c), GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom_config("Pr Mohamed Ben Ali: <mba@gmail.com>;", &c), GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom_config("Mohamed; Ben Ali <mba@supcom.tn>", &c), 0);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom_config("Ahmed; Ben Salah <abs@gmail.com>", &c), 0);
}

static void test_faux_nom_adresse_exterieure(void)
{
    /* Audit 7.4 : une adresse d'un autre domaine dans le nom affiché est signalée (moyenne) ;
     * celle d'un domaine de confiance ou sosie reste une imitation (haute). */
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"no-reply@microsoftonline.com\" <helpdesk@evil.example>"),
                         GRAV_MOYENNE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"security@microsoft.com\" <x@evil.example>"), GRAV_MOYENNE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"PayPal <service@paypal.com>\" <x@evil.example>"), GRAV_MOYENNE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"Support (support\xEF\xBC\xA0" "apple.com)\" <x@evil.example>"),
                         GRAV_MOYENNE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"dsi@supcom.tn\" <x@evil.example>"), GRAV_HAUTE);
    /* Pas une autre adresse : même domaine, sous-domaine ou domaine parent, pas de domaine. */
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"x@gmail.com\" <x@gmail.com>"), 0);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"noreply@github.com\" <notifications@github.com>"), 0);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"info@company.tn\" <news@mail.company.tn>"), 0);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"news@mail.company.tn\" <info@company.tn>"), 0);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"Ahmed @ home\" <a@gmail.com>"), 0);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"a@b\" <x@gmail.com>"), 0);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"a@.com\" <x@gmail.com>"), 0);
    /* Réécriture d'une liste de diffusion connue : l'adresse d'origine n'est pas signalée. */
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"'jobs@company.tn' via Offres\" <offres@googlegroups.com>"), 0);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"'a@yahoo.fr' via Club\" <club@groups.io>"), 0);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"'a@yahoo.fr' via Club\" <club@lists.example.org>"), 0);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"'a@yahoo.fr' VIA Club\" <club@ma-liste.googlegroups.com>"), 0);
    /* … mais seulement d'une liste connue, et sous la forme « 'X' via Liste ». */
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"'a@yahoo.fr' via Club\" <club@evil.example>"), GRAV_MOYENNE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"a@yahoo.fr\" <club@googlegroups.com>"), GRAV_MOYENNE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"'a@yahoo.fr' via Club\" <club@googlegroups.com.evil.example>"),
                         GRAV_MOYENNE);
}

static void test_faux_nom_liste_de_diffusion(void)
{
    /* R4 : « 'X' via <liste> » d'une liste connue (googlegroups.com, groups.io, lists.*) est au
     * plus moyenne, même quand X imite un expéditeur de confiance. */
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"'Scolarit\xC3\xA9 SUP'COM' via Promo 2027\" "
                                          "<promo2027@googlegroups.com>"), GRAV_MOYENNE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"'dsi@supcom.tn' via Promo 2027\" <promo2027@googlegroups.com>"),
                         GRAV_MOYENNE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"'dsi@supc0m.tn' via Promo\" <promo@googlegroups.com>"),
                         GRAV_MOYENNE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"'Scolarit\xC3\xA9 SUP'COM' via Promo\" <promo@groups.io>"),
                         GRAV_MOYENNE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"'Scolarit\xC3\xA9' via INDP3\" <indp3@lists.example.org>"),
                         GRAV_MOYENNE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"'Ahmed Ben Salah' via Promo 2027\" <promo2027@googlegroups.com>"),
                         0);
    /* Hors liste connue, ou sans « via » : imitation, haute. */
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"'dsi@supcom.tn' via Promo\" <promo@evil.example>"), GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"Scolarit\xC3\xA9 SUP'COM\" <scolarite@googlegroups.com>"),
                         GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(gravite_faux_nom("\"dsi@supcom.tn\" <promo@googlegroups.com>"), GRAV_HAUTE);
}

static void test_faux_nom_plusieurs_adresses(void)
{
    ResultatExpediteur r;
    ListeAlertes l;

    /* La deuxième et la troisième adresse sont fautives : une seule alerte faux_nom. */
    verifier_eml("From: <a@supcom.tn>, Scolarit\xC3\xA9 <b@gmail.com>, Direction <c@yahoo.fr>\r\n"
                 SUITE_ENTETES, &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 1);
    VERIFIER_EGAL_ENTIER(compter_regle(&l, "faux_nom"), 1);
    VERIFIER(alerte(&l, "from_multiple") != NULL);
    alertes_liberer(&l);

    /* Professeur configuré. */
    const char *const domaines[] = { "supcom.tn" };
    const char *const noms[] = { "Mohamed Ben Ali" };
    ConfigExpediteur c = { domaines, 1, noms, 1 };
    verifier_eml_config("From: Prof Mohamed Ben Ali <mba@gmail.com>\r\n" SUITE_ENTETES, &c, &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 1);
    alertes_liberer(&l);
    verifier_eml_config("From: Prof Mohamed Ben Ali <mba@supcom.tn>\r\n" SUITE_ENTETES, &c, &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 0);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    alertes_liberer(&l);
    /* Faux nom et domaine sosie : deux alertes. */
    verifier_eml_config("From: Ben Ali Mohamed <mba@supc0m.tn>\r\n" SUITE_ENTETES, &c, &r, &l);
    VERIFIER_EGAL_ENTIER(r.faux_nom, 1);
    VERIFIER_EGAL_ENTIER(r.sosie, 1);
    VERIFIER(alerte(&l, "faux_nom") != NULL);
    VERIFIER(alerte(&l, "domaine_sosie") != NULL);
    VERIFIER_EGAL_ENTIER(l.nb, 2);
    alertes_liberer(&l);
}

static void test_expediteur_fixtures(void)
{
    /* Les e-mails de test viennent tous de supcom.tn : aucune alerte de la couche. */
    const char *fixtures[] = {
        "01-texte-simple.eml", "02-latin1-qp.eml", "03-alternative.eml", "04-pieces-jointes.eml",
        "05-nom-rfc2231.eml", "06-image-en-ligne.eml", "07-capture-macro-mail.eml",
        "08-capture-macro-reunion.eml", "09-capture-macro-synthetique.eml",
        "10-fins-de-ligne-lf.eml", "11-sans-message-id.eml", "12-frontiere-non-fermee.eml",
        "14-base64-tronque.eml", "15-entetes-pliees-utf8.eml", "16-owa-meme-message.eml",
        "18-corps-indisponible.eml", "19-message-transfere.eml",
    };
    for (size_t i = 0; i < sizeof fixtures / sizeof fixtures[0]; i++) {
        int code;
        Email *e = mt_charger_fixture(fixtures[i], &code);
        if (e == NULL) {
            VERIFIER_EGAL_TEXTE(fixtures[i], "(illisible)");
            continue;
        }
        ResultatExpediteur r;
        ListeAlertes l;
        alertes_init(&l);
        VERIFIER_EGAL_ENTIER(expediteur_verifier(e, NULL, &r, &l), SM_OK);
        if (l.nb != 0)
            VERIFIER_EGAL_TEXTE(fixtures[i], l.liste[0].regle);
        alertes_liberer(&l);
        email_liberer(e);
    }
}

/* Expéditeur extérieur ordinaire et gravité maximale attendue (0 : aucune alerte). */
typedef struct {
    const char *from;
    int         gravite_max;
} CasExterieur;

static void verifier_cas_exterieurs(const CasExterieur *cas, size_t nb, const ConfigExpediteur *c)
{
    for (size_t i = 0; i < nb; i++) {
        char eml[512];
        snprintf(eml, sizeof eml, "From: %s\r\n" SUITE_ENTETES, cas[i].from);
        ResultatExpediteur r;
        ListeAlertes l;
        if (verifier_eml_config(eml, c, &r, &l) != SM_OK)
            VERIFIER_EGAL_TEXTE(cas[i].from, "(erreur)");
        else if ((int)alertes_max(&l) != cas[i].gravite_max)
            VERIFIER_EGAL_TEXTE(cas[i].from, cas[i].gravite_max == 0 ? "(aucune alerte attendue)"
                                             : "(autre gravité attendue)");
        alertes_liberer(&l);
    }
}

static void test_expediteur_faux_positifs_exterieurs(void)
{
    /* Courrier ordinaire d'expéditeurs extérieurs (revue) : jamais en quarantaine. Un nom protégé
     * parmi d'autres mots reste « à vérifier » (moyenne, R4). */
    static const CasExterieur defaut[] = {
        /* Clubs d'étudiants sur Gmail */
        { "\"IEEE SUP'COM Student Branch\" <ieee.supcom.sb@gmail.com>", GRAV_MOYENNE },
        { "\"Enactus SUP'COM\" <enactus.supcom@gmail.com>", GRAV_MOYENNE },
        { "\"Club Robotique SUP'COM (CRS)\" <crs.supcom@gmail.com>", GRAV_MOYENNE },
        { "\"Microsoft Tech Club SUPCOM\" <mtc.supcom@gmail.com>", GRAV_MOYENNE },
        { "\"Club Radio\" <club.radio.supcom@gmail.com>", 0 },
        /* Opérateurs tunisiens */
        { "\"Tunisie Telecom - Direction Commerciale\" <info@tunisietelecom.tn>", 0 },
        { "\"Ooredoo Tunisie\" <noreply@ooredoo.tn>", 0 },
        { "\"Orange Tunisie - Service Clients\" <service.clients@orange.tn>", 0 },
        /* Universités et institutions */
        { "\"Universit\xC3\xA9 de Carthage - Administration\" <contact@ucar.rnu.tn>", 0 },
        { "\"Direction des Etudes - INSAT\" <de@insat.rnu.tn>", 0 },
        { "\"Direction G\xC3\xA9n\xC3\xA9rale des \xC3\x89tudes Technologiques\" <contact@dgset.rnu.tn>", 0 },
        { "\"ISET'COM\" <contact@isetcom.tn>", 0 },
        { "\"Administration ENIT\" <admin@enit.utm.tn>", 0 },
        { "\"Scolarit\xC3\xA9 ENIT\" <scolarite@enit.utm.tn>", GRAV_MOYENNE },
        { "\"Minist\xC3\xA8re de l'Enseignement Sup\xC3\xA9rieur\" <contact@mes.tn>", 0 },
        /* Noms tunisiens courants */
        { "Mohamed Ben Ali <m.benali@gmail.com>", 0 },
        { "\"Ahmed Trabelsi\" <ahmed.trabelsi@yahoo.fr>", 0 },
        { "\"Sarra Ben Salah\" <sarra.bensalah@outlook.com>", 0 },
        { "\"Mohamed Amine Ben Mohamed\" <ma.benmohamed@gmail.com>", 0 },
        { "\"Fatma Zahra Jlassi\" <fz.jlassi@hotmail.fr>", 0 },
        { "\"Ali Ben Ali\" <ali.benali@gmail.com>", 0 },
        /* Réécritures de Google Groups (listes de promotion) : au plus moyenne (R4) */
        { "\"'Scolarit\xC3\xA9 SUP'COM' via Promo 2027\" <promo2027@googlegroups.com>", GRAV_MOYENNE },
        { "\"'dsi@supcom.tn' via Promo 2027\" <promo2027@googlegroups.com>", GRAV_MOYENNE },
        { "\"'Ahmed Ben Ali' via INDP2 SUP'COM\" <indp2-supcom@googlegroups.com>", GRAV_MOYENNE },
        { "\"'Ahmed Ben Salah' via Promo 2027\" <promo2027@googlegroups.com>", 0 },
        { "\"'ahmed@gmail.com' via Club Robotique\" <club-robotique@googlegroups.com>", 0 },
        /* Services en ligne */
        { "\"noreply@github.com\" <notifications@github.com>", 0 },
        { "Coursera <no-reply@m.mail.coursera.org>", 0 },
        { "\"Google Classroom\" <no-reply@classroom.google.com>", 0 },
        { "\"Ahmed Ben Salah (via Google Classroom)\" <no-reply@classroom.google.com>", 0 },
    };
    verifier_cas_exterieurs(defaut, sizeof defaut / sizeof defaut[0], NULL);

    /* Professeur configuré : les homonymes partiels ne sont pas signalés. */
    const char *const domaines[] = { "supcom.tn" };
    const char *const noms[] = { "Mohamed Ben Ali" };
    ConfigExpediteur c = { domaines, 1, noms, 1 };
    static const CasExterieur profs[] = {
        { "Mohamed Ali Ben Salah <ma.bensalah@gmail.com>", 0 },
        { "Ali Ben Mohamed <abm@gmail.com>", 0 },
        { "\"Mohamed Ben Salah\" <mbs@gmail.com>", 0 },
        { "\"Ben Mohamed Ali\" <bma@gmail.com>", 0 },
        { "\"Mohamed Ali\" <m.ali@gmail.com>", 0 },
        { "\"Pr Mohamed Ben Ali\" <mba.prof@gmail.com>", GRAV_HAUTE },
    };
    verifier_cas_exterieurs(profs, sizeof profs / sizeof profs[0], &c);
}

static void test_confiance_idn(void)
{
    /* Domaine de confiance à plusieurs caractères non ASCII (中文.com), dans ses deux formes. */
    const char *const unicode[] = { "\xE4\xB8\xAD\xE6\x96\x87.com" };
    const char *const ascii[] = { "xn--fiq228c.com" };
    ConfigExpediteur cu = { unicode, 1, NULL, 0 };
    ConfigExpediteur ca = { ascii, 1, NULL, 0 };
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("xn--fiq228c.com", &cu), 1);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("XN--FIQ228C.COM", &cu), 1);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("mail.xn--fiq228c.com", &cu), 1);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("\xE4\xB8\xAD\xE6\x96\x87.com", &ca), 1);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("xn--fiq228c.org", &cu), 0);
    size_t rang = 9;
    VERIFIER_EGAL_ENTIER(expediteur_domaine_sosie("xn--fiq228c.com.evil.net", &cu, &rang), 1);
    VERIFIER_EGAL_ENTIER(rang, 0);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_sosie("xn--fiq228c.com", &cu, NULL), 0);
}

/* ---- Entrées hostiles ---- */

static uint32_t graine_exp = 4242;

static uint32_t alea(void)
{
    graine_exp = graine_exp * 1103515245u + 12345u;
    return graine_exp >> 8;
}

/* Chaîne de lg octets, dans un tampon de taille exacte (ASan voit tout dépassement), faite de
 * morceaux qui intéressent les lecteurs : xn--, points IDNA, arobases, guillemets, commentaires,
 * octets UTF-8 tronqués… */
static char *chaine_hostile(size_t lg)
{
    static const char *const morceaux[] = {
        "xn--", "XN--", "-", ".", "\xE3\x80\x82", "\xEF\xBC\x8E", "@", "\xEF\xBC\xA0", "\"", "\\",
        "(", ")", "<", ">", ",", ";", ":", "[", "]", " ", "supcom", "supc0m", "tn", "rn", "cl",
        "9", "z", "a", "\xC3\xA9", "\xD1\x81", "\xE2\x80\x8B", "\xCC\x81", "\xFF", "\xC3", "\xEF",
        "\xF0\x9D\x90\x80", "spf=", "dkim=", "dmarc=", "fail", "pass", "=?UTF-8?B?", "?=",
        "Scolarit\xC3\xA9", "SUP'COM", "Ben", "Ali",
    };
    char *s = malloc(lg + 1);
    if (s == NULL)
        return NULL;
    size_t n = 0;
    while (n < lg) {
        const char *m = morceaux[alea() % (sizeof morceaux / sizeof morceaux[0])];
        size_t k = strlen(m);
        if (k > lg - n)
            k = lg - n;
        memcpy(s + n, m, k);
        n += k;
    }
    s[lg] = '\0';
    return s;
}

static void test_expediteur_entrees_hostiles(void)
{
    graine_exp = 4242;
    const char *const domaines[] = { "supcom.tn", "b\xC3\xBC" "cher.de", "xn--fiq228c.com", "x.tn" };
    const char *const noms[] = { "Mohamed Ben Ali", "SUP'COM" };
    ConfigExpediteur c = { domaines, 4, noms, 2 };
    size_t inattendus = 0;
    for (int i = 0; i < 3000; i++) {
        char *s = chaine_hostile(alea() % 160);
        if (s == NULL)
            return;
        int v = expediteur_domaine_sosie(s, &c, NULL);
        inattendus += v < 0 || v > 1;
        v = expediteur_domaine_confiance(s, &c);
        inattendus += v < 0 || v > 1;
        v = expediteur_nom_protege(s, &c);
        inattendus += v < 0 || v > NOM_PROTEGE_IMITE;
        ResultatExpediteur r;
        expediteur_lire_authentification(s, &r);

        /* Dans un e-mail : champs Authentication-Results et From hostiles. */
        Chaine eml;
        chaine_init(&eml);
        chaine_printf(&eml, "Authentication-Results: %s\r\nFrom: %s\r\nFrom: x <a@%s>\r\n" SUITE_ENTETES,
                      s, s, s);
        Email *e = NULL;
        if (!eml.echec && mime_analyser((const unsigned char *)eml.donnees, eml.taille, &e) == SM_OK) {
            ListeAlertes l;
            alertes_init(&l);
            inattendus += expediteur_verifier(e, &c, &r, &l) != SM_OK;
            for (size_t k = 0; k < l.nb; k++)
                for (const char *p = l.liste[k].detail; *p != '\0'; p++)
                    inattendus += (unsigned char)*p < 0x20;
            alertes_liberer(&l);
        }
        email_liberer(e);
        chaine_liberer(&eml);
        free(s);
    }
    VERIFIER_EGAL_ENTIER(inattendus, 0);
}

void suite_expediteur(void)
{
    LANCER(test_levenshtein_vecteurs);
    LANCER(test_levenshtein_plafond);
    LANCER(test_levenshtein_utf8);
    LANCER(test_auth_forme_exchange);
    LANCER(test_auth_forme_rfc8601);
    LANCER(test_auth_commentaires_et_guillemets);
    LANCER(test_auth_plusieurs_resultats);
    LANCER(test_auth_valeurs_invalides);
    LANCER(test_auth_fixture_07);
    LANCER(test_auth_champ_le_plus_haut);
    LANCER(test_auth_champ_plie);
    LANCER(test_auth_gravites);
    LANCER(test_auth_compauth);
    LANCER(test_usurpation_domaine_de_confiance);
    LANCER(test_auth_absent);
    LANCER(test_domaine_confiance);
    LANCER(test_sosie_signales);
    LANCER(test_sosie_caracteres_non_replies);
    LANCER(test_sosie_points_idna);
    LANCER(test_sosie_non_signales);
    LANCER(test_sosie_liste_configuree);
    LANCER(test_sosie_domaines_longs);
    LANCER(test_sosie_dans_un_email);
    LANCER(test_sosie_chaque_from);
    LANCER(test_sosie_beaucoup_d_adresses);
    LANCER(test_nom_protege_defaut);
    LANCER(test_nom_protege_caracteres_non_replies);
    LANCER(test_nom_protege_liste_configuree);
    LANCER(test_nom_protege_non_reconnu);
    LANCER(test_nom_protege_professeurs);
    LANCER(test_nom_protege_long);
    LANCER(test_faux_nom_dans_un_email);
    LANCER(test_faux_nom_adresse_dans_le_nom);
    LANCER(test_faux_nom_adresse_exterieure);
    LANCER(test_faux_nom_liste_de_diffusion);
    LANCER(test_faux_nom_nom_de_groupe);
    LANCER(test_faux_nom_plusieurs_adresses);
    LANCER(test_expediteur_fixtures);
    LANCER(test_expediteur_faux_positifs_exterieurs);
    LANCER(test_confiance_idn);
    LANCER(test_expediteur_entrees_hostiles);
}
