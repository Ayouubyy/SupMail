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

static void test_sosie_non_signales(void)
{
    VERIFIER_EGAL_ENTIER(sosie("supcom.tn"), 0);
    VERIFIER_EGAL_ENTIER(sosie("SUPCOM.TN"), 0);
    VERIFIER_EGAL_ENTIER(sosie("etud.supcom.tn"), 0);
    VERIFIER_EGAL_ENTIER(sosie("supcom.tn."), 0);
    /* Points IDNA (idéographique, pleine chasse) : de vrais séparateurs de labels. */
    VERIFIER_EGAL_ENTIER(sosie("supcom.tn\xE3\x80\x82"), 0);
    VERIFIER_EGAL_ENTIER(sosie("etud\xEF\xBC\x8Esupcom.tn"), 0);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("etud\xEF\xBC\x8Esupcom.tn", NULL), 1);
    VERIFIER_EGAL_ENTIER(expediteur_domaine_confiance("etud..supcom.tn", NULL), 0);
    const char *legitimes[] = {
        "gmail.com", "outlook.com", "hotmail.fr", "yahoo.fr", "meetup.com", "group.com",
        "startup.com", "isetcom.tn", "tunisietelecom.tn", "utm.tn", "edu.tn", "linkedin.com",
        "coursera.org", "github.com", "ieee.org", "ooredoo.tn", "orange.tn", "mesrs.tn",
        "xn--bcher-kva.de", "xn--fiq228c.com", "localhost", "[10.0.0.1]", "a", ".", "..",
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
    LANCER(test_sosie_signales);
    LANCER(test_sosie_non_signales);
    LANCER(test_sosie_liste_configuree);
    LANCER(test_sosie_domaines_longs);
    LANCER(test_sosie_dans_un_email);
    LANCER(test_sosie_chaque_from);
    LANCER(test_sosie_beaucoup_d_adresses);
}
