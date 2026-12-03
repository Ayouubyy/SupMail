/* test_expediteur.c — vérification de l'expéditeur (§7.4) : Levenshtein, Authentication-Results,
 * domaines sosies, faux noms affichés. */
#include "mini_test.h"
#include "outils_test.h"
#include "mime/email.h"
#include "security/expediteur.h"
#include "security/levenshtein.h"
#include "security/rapport.h"
#include "util/erreurs.h"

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
    /* Seul le premier methodspec d'un segment compte ; arc, compauth… sont ignorés. */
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

    /* SPF et DKIM en échec sans DMARC : deux alertes moyennes. */
    verifier_eml("Authentication-Results: mx; spf=fail; dkim=fail\r\n"
                 "From: <x@supcom.tn>\r\n" SUITE_ENTETES, &r, &l);
    a = alerte(&l, "spf_echec");
    VERIFIER(a != NULL && a->gravite == GRAV_MOYENNE);
    a = alerte(&l, "dkim_echec");
    VERIFIER(a != NULL && a->gravite == GRAV_MOYENNE);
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

void suite_expediteur(void)
{
    LANCER(test_levenshtein_vecteurs);
    LANCER(test_levenshtein_plafond);
    LANCER(test_auth_forme_exchange);
    LANCER(test_auth_forme_rfc8601);
    LANCER(test_auth_commentaires_et_guillemets);
    LANCER(test_auth_plusieurs_resultats);
    LANCER(test_auth_valeurs_invalides);
    LANCER(test_auth_fixture_07);
    LANCER(test_auth_champ_le_plus_haut);
    LANCER(test_auth_champ_plie);
    LANCER(test_auth_gravites);
    LANCER(test_auth_absent);
    LANCER(test_domaine_confiance);
}
