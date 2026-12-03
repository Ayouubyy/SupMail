/* test_porte.c — porte d'entrée (cahier des charges §7.1) : pièces jointes et en-têtes requis. */
#include "mini_test.h"
#include "outils_test.h"
#include "mime/email.h"
#include "security/porte.h"
#include "security/rapport.h"
#include "util/chaine.h"
#include "util/erreurs.h"

#include <string.h>

#define FROM_OK  "From: Scolarite <scolarite@supcom.tn>\r\n"
#define DATE_OK  "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\n"
#define RECU_OK  "X-SupMail-Recu: Thu, 19 Nov 2026 13:05:30 +0000\r\n"
#define SUJET    "Subject: Test\r\n"
#define CORPS    "\r\nBonjour\r\n"

static Email *analyser(const char *s, size_t n)
{
    Email *e = NULL;
    int code = mime_analyser((const unsigned char *)s, n, &e);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    return e;
}

/* Lance la porte sur le texte s ; renvoie le nombre d'alertes et copie la liste dans *l. */
static size_t verifier_texte(const char *s, const ConfigPorte *c, ListeAlertes *l)
{
    alertes_init(l);
    Email *e = analyser(s, strlen(s));
    if (e == NULL)
        return (size_t)-1;
    VERIFIER_EGAL_ENTIER(porte_verifier(e, c, l), SM_OK);
    email_liberer(e);
    return l->nb;
}

/* 1 si la liste contient une alerte « porte » de cette règle, de gravité haute. */
static int contient(const ListeAlertes *l, const char *regle)
{
    for (size_t i = 0; i < l->nb; i++)
        if (strcmp(l->liste[i].regle, regle) == 0)
            return strcmp(l->liste[i].couche, "porte") == 0 && l->liste[i].gravite == GRAV_HAUTE;
    return 0;
}

/* E-mail complet de nb pièces jointes de 3 octets (base64), dont nb_en_ligne en ligne avec un
 * Content-ID (images intégrées). */
static void message_pieces(size_t nb, size_t nb_en_ligne, Chaine *s)
{
    chaine_ajouter_texte(s, FROM_OK SUJET DATE_OK
                         "Content-Type: multipart/mixed; boundary=\"b\"\r\n\r\n"
                         "--b\r\nContent-Type: text/plain\r\n\r\nCorps\r\n");
    for (size_t i = 0; i < nb; i++) {
        if (i < nb_en_ligne)
            chaine_printf(s, "--b\r\nContent-Type: image/png; name=\"i%zu.png\"\r\n"
                             "Content-Disposition: inline\r\nContent-ID: <i%zu@x>\r\n"
                             "Content-Transfer-Encoding: base64\r\n\r\nQUJD\r\n", i, i);
        else
            chaine_printf(s, "--b\r\nContent-Type: application/pdf\r\n"
                             "Content-Disposition: attachment; filename=\"p%zu.pdf\"\r\n"
                             "Content-Transfer-Encoding: base64\r\n\r\nQUJD\r\n", i);
    }
    chaine_ajouter_texte(s, "--b--\r\n");
}

/* ---- E-mails ordinaires ---- */

static void test_porte_email_ordinaire(void)
{
    ListeAlertes l;
    VERIFIER_EGAL_ENTIER(verifier_texte(FROM_OK SUJET DATE_OK CORPS, NULL, &l), 0);
    alertes_liberer(&l);

    Chaine s;
    chaine_init(&s);
    message_pieces(3, 1, &s);
    VERIFIER_EGAL_ENTIER(verifier_texte(s.donnees, NULL, &l), 0);
    alertes_liberer(&l);
    chaine_liberer(&s);
}

/* Les e-mails du corpus (macro, synthétiques, sans Message-ID…) passent tous la porte. */
static void test_porte_fixtures(void)
{
    static const char *const NOMS[] = {
        "01-texte-simple.eml", "02-latin1-qp.eml", "03-alternative.eml", "04-pieces-jointes.eml",
        "05-nom-rfc2231.eml", "06-image-en-ligne.eml", "07-capture-macro-mail.eml",
        "08-capture-macro-reunion.eml", "09-capture-macro-synthetique.eml",
        "10-fins-de-ligne-lf.eml", "11-sans-message-id.eml", "12-frontiere-non-fermee.eml",
        "14-base64-tronque.eml", "15-entetes-pliees-utf8.eml", "16-owa-meme-message.eml",
        "18-corps-indisponible.eml", "19-message-transfere.eml",
    };
    for (size_t i = 0; i < sizeof NOMS / sizeof NOMS[0]; i++) {
        int code;
        Email *e = mt_charger_fixture(NOMS[i], &code);
        VERIFIER_EGAL_ENTIER(code, SM_OK);
        if (e == NULL)
            continue;
        ListeAlertes l;
        alertes_init(&l);
        VERIFIER_EGAL_ENTIER(porte_verifier(e, NULL, &l), SM_OK);
        VERIFIER_EGAL_ENTIER(l.nb, 0);
        alertes_liberer(&l);
        email_liberer(e);
    }
}

/* ---- Taille des pièces jointes ---- */

/* La taille comparée est la taille décodée : « QUJDREVGR0hJSktM » (16 octets en base64) en fait 12. */
static void test_porte_pj_taille_decodee(void)
{
    const char *s = FROM_OK SUJET DATE_OK
        "Content-Type: multipart/mixed; boundary=b\r\n\r\n"
        "--b\r\nContent-Type: text/plain\r\n\r\nCorps\r\n"
        "--b\r\nContent-Type: application/pdf\r\nContent-Disposition: attachment; filename=a.pdf\r\n"
        "Content-Transfer-Encoding: base64\r\n\r\nQUJDREVGR0hJSktM\r\n--b--\r\n";
    ListeAlertes l;
    ConfigPorte c = { 12, 20 };
    VERIFIER_EGAL_ENTIER(verifier_texte(s, &c, &l), 0);
    alertes_liberer(&l);

    c.pj_max = 11;
    VERIFIER_EGAL_ENTIER(verifier_texte(s, &c, &l), 1);
    VERIFIER(contient(&l, "pj_trop_grosse"));
    alertes_liberer(&l);
}

/* Seuil par défaut : 20 Mio passe, un octet de plus ne passe pas. Les octets ne sont pas lus. */
static void test_porte_pj_seuil_defaut(void)
{
    char adresse[] = "scolarite@supcom.tn";
    char nom[] = "cours.pdf";
    PieceJointe p[3];
    memset(p, 0, sizeof p);
    for (size_t i = 0; i < 3; i++) {
        p[i].nom = nom;
        p[i].taille = 100;
    }
    Email e;
    memset(&e, 0, sizeof e);
    e.de_adresse = adresse;
    e.date_envoi = 1795093500;
    e.pieces = p;
    e.nb_pieces = 3;

    VERIFIER_EGAL_ENTIER(PORTE_PJ_MAX_DEFAUT, 20u * 1024u * 1024u);
    VERIFIER_EGAL_ENTIER(PORTE_NB_PJ_MAX_DEFAUT, 20);
    ConfigPorte c = { PORTE_PJ_MAX_DEFAUT, PORTE_NB_PJ_MAX_DEFAUT };

    p[1].taille = 20u * 1024u * 1024u;
    ListeAlertes l;
    alertes_init(&l);
    VERIFIER_EGAL_ENTIER(porte_verifier(&e, &c, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(porte_verifier(&e, NULL, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(l.nb, 0);

    p[1].taille = 20u * 1024u * 1024u + 1u;
    p[2].taille = 30u * 1024u * 1024u;
    VERIFIER_EGAL_ENTIER(porte_verifier(&e, &c, &l), SM_OK);
    /* Une seule alerte pour toutes les pièces trop grosses ; elle nomme la plus grosse par son rang. */
    VERIFIER_EGAL_ENTIER(l.nb, 1);
    VERIFIER(contient(&l, "pj_trop_grosse"));
    if (l.nb == 1) {
        VERIFIER(strstr(l.liste[0].detail, "2 pieces") != NULL);
        VERIFIER(strstr(l.liste[0].detail, "piece 3") != NULL);
        VERIFIER(strstr(l.liste[0].detail, "31457280") != NULL);
        VERIFIER(strstr(l.liste[0].detail, "20971520") != NULL);
        VERIFIER(strstr(l.liste[0].detail, "cours") == NULL);
    }
    alertes_liberer(&l);

    /* La config NULL prend les valeurs par défaut. */
    VERIFIER_EGAL_ENTIER(porte_verifier(&e, NULL, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(l.nb, 1);
    alertes_liberer(&l);
}

/* ---- Nombre de pièces jointes ---- */

static void test_porte_nombre_pj(void)
{
    ListeAlertes l;
    Chaine s;
    chaine_init(&s);
    message_pieces(20, 0, &s);
    VERIFIER_EGAL_ENTIER(verifier_texte(s.donnees, NULL, &l), 0);
    alertes_liberer(&l);

    chaine_vider(&s);
    message_pieces(21, 0, &s);
    VERIFIER_EGAL_ENTIER(verifier_texte(s.donnees, NULL, &l), 1);
    VERIFIER(contient(&l, "trop_de_pj"));
    if (l.nb == 1)
        VERIFIER(strstr(l.liste[0].detail, "21") != NULL);
    alertes_liberer(&l);
    chaine_liberer(&s);
}

/* Les images en ligne (avec Content-ID) comptent aussi : sinon il suffirait d'en ajouter un
 * à chaque pièce pour passer la limite. */
static void test_porte_nombre_pj_en_ligne(void)
{
    ListeAlertes l;
    Chaine s;
    chaine_init(&s);
    message_pieces(25, 24, &s);
    VERIFIER_EGAL_ENTIER(verifier_texte(s.donnees, NULL, &l), 1);
    VERIFIER(contient(&l, "trop_de_pj"));
    if (l.nb == 1) {
        VERIFIER(strstr(l.liste[0].detail, "25") != NULL);
        VERIFIER(strstr(l.liste[0].detail, "24 en ligne") != NULL);
    }
    alertes_liberer(&l);

    /* Limite configurée. */
    ConfigPorte c = { PORTE_PJ_MAX_DEFAUT, 2 };
    chaine_vider(&s);
    message_pieces(3, 3, &s);
    VERIFIER_EGAL_ENTIER(verifier_texte(s.donnees, &c, &l), 1);
    VERIFIER(contient(&l, "trop_de_pj"));
    alertes_liberer(&l);
    chaine_liberer(&s);
}

/* Les pièces d'un message transféré comptent avec le message lui-même. */
static void test_porte_nombre_pj_message_transfere(void)
{
    Chaine s;
    chaine_init(&s);
    chaine_ajouter_texte(&s, FROM_OK SUJET DATE_OK
                         "Content-Type: multipart/mixed; boundary=\"ext\"\r\n\r\n"
                         "--ext\r\nContent-Type: text/plain\r\n\r\nVoir le message joint\r\n"
                         "--ext\r\nContent-Type: message/rfc822\r\n\r\n"
                         "From: Autre <autre@supcom.tn>\r\nSubject: Joint\r\n"
                         "Content-Type: multipart/mixed; boundary=\"int\"\r\n\r\n"
                         "--int\r\nContent-Type: text/plain\r\n\r\nInterne\r\n");
    for (int i = 0; i < 3; i++)
        chaine_printf(&s, "--int\r\nContent-Type: application/pdf\r\n"
                          "Content-Disposition: attachment; filename=\"j%d.pdf\"\r\n\r\nx\r\n", i);
    chaine_ajouter_texte(&s, "--int--\r\n\r\n--ext--\r\n");
    ConfigPorte c = { PORTE_PJ_MAX_DEFAUT, 3 };
    ListeAlertes l;
    /* message.eml + 3 pièces = 4 > 3 */
    VERIFIER_EGAL_ENTIER(verifier_texte(s.donnees, &c, &l), 1);
    VERIFIER(contient(&l, "trop_de_pj"));
    alertes_liberer(&l);
    chaine_liberer(&s);
}

/* ---- En-têtes requis ---- */

static void verifier_entetes(const char *s, int bloque)
{
    ListeAlertes l;
    size_t nb = verifier_texte(s, NULL, &l);
    VERIFIER_EGAL_ENTIER(nb, bloque ? 1 : 0);
    if (bloque)
        VERIFIER(contient(&l, "entetes_manquants"));
    alertes_liberer(&l);
}

static void test_porte_from_requis(void)
{
    verifier_entetes(SUJET DATE_OK CORPS, 1);                                   /* pas de From */
    verifier_entetes("From: Scolarite\r\n" SUJET DATE_OK CORPS, 1);             /* From sans adresse */
    verifier_entetes("From: \"Scolarite\" <>\r\n" SUJET DATE_OK CORPS, 1);      /* adresse vide */
    verifier_entetes("From: <scolarite@>\r\n" SUJET DATE_OK CORPS, 1);          /* adresse invalide */
    verifier_entetes("From: scolarite@supcom.tn\r\n" SUJET DATE_OK CORPS, 0);
}

static void test_porte_date_requise(void)
{
    verifier_entetes(FROM_OK SUJET CORPS, 1);                                   /* ni Date ni Recu */
    verifier_entetes(FROM_OK SUJET "Date:\r\n" CORPS, 1);                       /* Date vide */
    verifier_entetes(FROM_OK SUJET RECU_OK CORPS, 0);                           /* Recu de la macro */
    verifier_entetes(FROM_OK SUJET "Date: hier soir\r\n" CORPS, 0);             /* Date présente, illisible */
    verifier_entetes(FROM_OK SUJET DATE_OK CORPS, 0);
}

/* Message-ID n'est pas exigé (Exchange interne, fixture 11). */
static void test_porte_message_id_facultatif(void)
{
    verifier_entetes(FROM_OK SUJET DATE_OK CORPS, 0);
    verifier_entetes(FROM_OK SUJET DATE_OK "Message-ID: <a@supcom.tn>\r\n" CORPS, 0);
}

/* Une copie importée ne croit pas ses en-têtes X-SupMail-* : X-SupMail-Recu n'y remplace pas Date. */
static void test_porte_import_recu_ignore(void)
{
    verifier_entetes(MIME_MARQUE_IMPORT FROM_OK SUJET RECU_OK CORPS, 1);
    verifier_entetes(MIME_MARQUE_IMPORT FROM_OK SUJET DATE_OK CORPS, 0);
}

/* En-têtes reconstruits par la macro (pas d'en-têtes de transport dans Outlook) : un expéditeur
 * Exchange sans adresse SMTP donne « From: "Nom" <> ». Ils passent toujours ; pas dans une copie
 * importée, où X-SupMail-Entetes est ignoré. */
static void test_porte_entetes_synthetiques(void)
{
    const char *synth = "From: \"Direction\" <>\r\n" SUJET
                        "X-SupMail-Entetes: synthetiques\r\n"
                        "X-SupMail-Expediteur: sans-adresse-smtp\r\n" RECU_OK CORPS;
    verifier_entetes(synth, 0);

    Chaine s;
    chaine_init(&s);
    chaine_ajouter_texte(&s, MIME_MARQUE_IMPORT);
    chaine_ajouter_texte(&s, synth);
    verifier_entetes(s.donnees, 1);
    chaine_liberer(&s);
}

/* Le détail dit ce qui manque, sans rien recopier de l'e-mail. */
static void test_porte_detail_entetes(void)
{
    ListeAlertes l;
    VERIFIER_EGAL_ENTIER(verifier_texte("From: Mohamed Ben Salah\r\n" SUJET CORPS, NULL, &l), 1);
    if (l.nb == 1) {
        VERIFIER(strstr(l.liste[0].detail, "From") != NULL);
        VERIFIER(strstr(l.liste[0].detail, "Date") != NULL);
        VERIFIER(strstr(l.liste[0].detail, "Mohamed") == NULL);
    }
    alertes_liberer(&l);

    VERIFIER_EGAL_ENTIER(verifier_texte(FROM_OK SUJET CORPS, NULL, &l), 1);
    if (l.nb == 1) {
        VERIFIER(strstr(l.liste[0].detail, "From") == NULL);
        VERIFIER(strstr(l.liste[0].detail, "Date") != NULL);
        VERIFIER(strstr(l.liste[0].detail, "scolarite") == NULL);
    }
    alertes_liberer(&l);
}

/* ---- Ensemble ---- */

/* Les trois règles s'ajoutent, dans l'ordre : taille, nombre, en-têtes. Les alertes déjà
 * présentes dans la liste sont gardées. */
static void test_porte_toutes_les_regles(void)
{
    Chaine s;
    chaine_init(&s);
    chaine_ajouter_texte(&s, "From: inconnu\r\nSubject: x\r\n"
                             "Content-Type: multipart/mixed; boundary=b\r\n\r\n");
    for (int i = 0; i < 3; i++)
        chaine_printf(&s, "--b\r\nContent-Disposition: attachment; filename=\"%d.bin\"\r\n\r\n"
                          "0123456789\r\n", i);
    chaine_ajouter_texte(&s, "--b--\r\n");

    ListeAlertes l;
    alertes_init(&l);
    VERIFIER_EGAL_ENTIER(alertes_ajouter(&l, "autre", "deja_la", GRAV_BASSE, "x"), SM_OK);
    Email *e = analyser(s.donnees, s.taille);
    if (e != NULL) {
        ConfigPorte c = { 5, 2 };
        VERIFIER_EGAL_ENTIER(porte_verifier(e, &c, &l), SM_OK);
        VERIFIER_EGAL_ENTIER(l.nb, 4);
        if (l.nb == 4) {
            VERIFIER_EGAL_TEXTE(l.liste[0].regle, "deja_la");
            VERIFIER_EGAL_TEXTE(l.liste[1].regle, "pj_trop_grosse");
            VERIFIER_EGAL_TEXTE(l.liste[2].regle, "trop_de_pj");
            VERIFIER_EGAL_TEXTE(l.liste[3].regle, "entetes_manquants");
            for (size_t i = 1; i < 4; i++) {
                VERIFIER_EGAL_TEXTE(l.liste[i].couche, "porte");
                VERIFIER_EGAL_ENTIER(l.liste[i].gravite, GRAV_HAUTE);
            }
        }
        VERIFIER_EGAL_ENTIER(alertes_max(&l), GRAV_HAUTE);
        email_liberer(e);
    }
    alertes_liberer(&l);
    chaine_liberer(&s);
}

/* Email vide (tous les champs à zéro) : pas de plantage, en-têtes manquants. Arguments NULL refusés. */
static void test_porte_entrees_limites(void)
{
    Email e;
    memset(&e, 0, sizeof e);
    ListeAlertes l;
    alertes_init(&l);
    VERIFIER_EGAL_ENTIER(porte_verifier(&e, NULL, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(l.nb, 1);
    VERIFIER(contient(&l, "entetes_manquants"));

    /* nb_pieces sans tableau : compté, mais aucune taille lue. */
    char adresse[] = "a@supcom.tn";
    e.de_adresse = adresse;
    e.date_envoi = 1;
    e.nb_pieces = 30;
    alertes_liberer(&l);
    VERIFIER_EGAL_ENTIER(porte_verifier(&e, NULL, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(l.nb, 1);
    VERIFIER(contient(&l, "trop_de_pj"));
    alertes_liberer(&l);

    VERIFIER_EGAL_ENTIER(porte_verifier(NULL, NULL, &l), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(porte_verifier(&e, NULL, NULL), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
}

void suite_porte(void)
{
    LANCER(test_porte_email_ordinaire);
    LANCER(test_porte_fixtures);
    LANCER(test_porte_pj_taille_decodee);
    LANCER(test_porte_pj_seuil_defaut);
    LANCER(test_porte_nombre_pj);
    LANCER(test_porte_nombre_pj_en_ligne);
    LANCER(test_porte_nombre_pj_message_transfere);
    LANCER(test_porte_from_requis);
    LANCER(test_porte_date_requise);
    LANCER(test_porte_message_id_facultatif);
    LANCER(test_porte_import_recu_ignore);
    LANCER(test_porte_entetes_synthetiques);
    LANCER(test_porte_detail_entetes);
    LANCER(test_porte_toutes_les_regles);
    LANCER(test_porte_entrees_limites);
}
