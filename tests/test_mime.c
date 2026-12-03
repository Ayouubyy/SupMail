/* test_mime.c — arbre MIME → structure Email. */
#include "mini_test.h"
#include "outils_test.h"
#include "mime/avertissements.h"
#include "mime/email.h"
#include "util/chaine.h"
#include "util/erreurs.h"

#include <string.h>

#define ENTETES_BASE "From: Scolarite <scolarite@supcom.tn>\r\nSubject: Test\r\n" \
                     "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\nMessage-ID: <t@supcom.tn>\r\n"

static Email *analyser(const char *s, size_t n, int *code)
{
    Email *e = NULL;
    *code = mime_analyser((const unsigned char *)s, n, &e);
    return e;
}

static void test_mime_texte_seul(void)
{
    const char *s = ENTETES_BASE "\r\nBonjour";
    int code;
    Email *e = analyser(s, strlen(s), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e == NULL)
        return;
    VERIFIER_EGAL_TEXTE(e->texte, "Bonjour");
    VERIFIER_EGAL_TEXTE(e->html, NULL);
    VERIFIER_EGAL_ENTIER(e->nb_pieces, 0);
    VERIFIER_EGAL_ENTIER(e->profondeur_max, 0);
    VERIFIER_EGAL_ENTIER(e->avertissements, 0);
    email_liberer(e);
}

static void test_mime_alternative(void)
{
    const char *s = ENTETES_BASE
        "Content-Type: multipart/alternative; boundary=\"alt\"\r\n\r\n"
        "--alt\r\nContent-Type: text/plain; charset=utf-8\r\n\r\nVersion texte\r\n"
        "--alt\r\nContent-Type: text/html; charset=utf-8\r\n\r\n<p>Version HTML</p>\r\n"
        "--alt--\r\n";
    int code;
    Email *e = analyser(s, strlen(s), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e == NULL)
        return;
    VERIFIER_EGAL_TEXTE(e->texte, "Version texte");
    VERIFIER_EGAL_TEXTE(e->html, "<p>Version HTML</p>");
    VERIFIER_EGAL_ENTIER(e->profondeur_max, 1);
    VERIFIER_EGAL_ENTIER(e->nb_pieces, 0);
    email_liberer(e);
}

static void test_mime_mixte_pieces(void)
{
    const char *s = ENTETES_BASE
        "Content-Type: multipart/mixed; boundary=mix\r\n\r\n"
        "preambule ignore\r\n"
        "--mix\r\nContent-Type: text/plain\r\n\r\nVoir PJ.\r\n"
        "--mix\r\nContent-Type: Application/PDF; name=\"emploi.pdf\"\r\n"
        "Content-Transfer-Encoding: BASE64\r\nContent-Disposition: attachment; filename=\"emploi.pdf\"\r\n\r\n"
        "JVBERi0xLjQKJSVFT0YK\r\n"
        "--mix\r\nContent-Type: image/png\r\nContent-Transfer-Encoding: base64\r\n"
        "Content-Disposition: attachment; filename=logo.png\r\n\r\niVBORw0KGgo=\r\n"
        "--mix--\r\nepilogue ignore\r\n";
    int code;
    Email *e = analyser(s, strlen(s), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e == NULL)
        return;
    VERIFIER_EGAL_TEXTE(e->texte, "Voir PJ.");
    VERIFIER_EGAL_ENTIER(e->nb_pieces, 2);
    if (e->nb_pieces == 2) {
        VERIFIER_EGAL_TEXTE(e->pieces[0].nom, "emploi.pdf");
        VERIFIER_EGAL_TEXTE(e->pieces[0].type_declare, "application/pdf");
        VERIFIER_EGAL_OCTETS(e->pieces[0].donnees, e->pieces[0].taille, "%PDF-1.4\n%%EOF\n", 15);
        VERIFIER_EGAL_TEXTE(e->pieces[1].nom, "logo.png");
        VERIFIER_EGAL_ENTIER(e->pieces[1].taille, 8);
        VERIFIER_EGAL_ENTIER(e->pieces[1].en_ligne, 0);
    }
    VERIFIER_EGAL_ENTIER(e->avertissements, 0);
    email_liberer(e);
}

/* Revue n°1 : la frontière externe est un préfixe de l'interne, et des lignes de délimitation ont des espaces finaux. */
static void test_mime_frontieres_prefixes(void)
{
    const char *s = ENTETES_BASE
        "Content-Type: multipart/mixed; boundary=\"=_a\"\r\n\r\n"
        "--=_a  \r\n"
        "Content-Type: multipart/alternative; boundary=\"=_a_1\"\r\n\r\n"
        "--=_a_1\r\nContent-Type: text/plain\r\n\r\nTexte interne\r\n"
        "--=_a_1 \r\nContent-Type: text/html\r\n\r\n<b>HTML interne</b>\r\n"
        "--=_a_1--\r\n"
        "--=_a\t\r\n"
        "Content-Type: application/pdf\r\nContent-Disposition: attachment; filename=a.pdf\r\n\r\nPDF\r\n"
        "--=_a--\r\n";
    int code;
    Email *e = analyser(s, strlen(s), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e == NULL)
        return;
    VERIFIER_EGAL_TEXTE(e->texte, "Texte interne");
    VERIFIER_EGAL_TEXTE(e->html, "<b>HTML interne</b>");
    VERIFIER_EGAL_ENTIER(e->nb_pieces, 1);
    if (e->nb_pieces == 1) {
        VERIFIER_EGAL_TEXTE(e->pieces[0].nom, "a.pdf");
        VERIFIER_EGAL_OCTETS(e->pieces[0].donnees, e->pieces[0].taille, "PDF", 3);
    }
    VERIFIER_EGAL_ENTIER(e->profondeur_max, 2);
    VERIFIER_EGAL_ENTIER(e->avertissements, 0);
    email_liberer(e);
}

static void test_mime_profondeur(void)
{
    Chaine c;
    chaine_init(&c);
    mt_message_imbrique(10, &c);
    int code;
    Email *e = analyser(c.donnees, c.taille, &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e != NULL) {
        VERIFIER_EGAL_ENTIER(e->profondeur_max, 10);
        VERIFIER_EGAL_TEXTE(e->texte, "fond");
    }
    email_liberer(e);

    chaine_vider(&c);
    mt_message_imbrique(11, &c);
    e = analyser(c.donnees, c.taille, &code);
    VERIFIER_EGAL_ENTIER(code, SM_ERR_PROFONDEUR);
    VERIFIER(e != NULL);
    if (e != NULL) {
        VERIFIER_EGAL_TEXTE(e->objet, "Imbrique");
        VERIFIER_EGAL_TEXTE(e->de_adresse, "imbrique@supcom.tn");
        VERIFIER_EGAL_ENTIER(e->nb_pieces, 0);
        VERIFIER_EGAL_TEXTE(e->texte, NULL);
    }
    email_liberer(e);
    chaine_liberer(&c);
}

static void construire_parties(Chaine *c, int nb)
{
    chaine_ajouter_texte(c, ENTETES_BASE "Content-Type: multipart/mixed; boundary=p\r\n\r\n");
    for (int i = 0; i < nb; i++)
        chaine_printf(c, "--p\r\nContent-Type: text/plain\r\n\r\npartie %d\r\n", i);
    chaine_ajouter_texte(c, "--p--\r\n");
}

static void test_mime_trop_de_parties(void)
{
    Chaine c;
    chaine_init(&c);
    construire_parties(&c, 500);
    int code;
    Email *e = analyser(c.donnees, c.taille, &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e != NULL) {
        VERIFIER_EGAL_ENTIER(e->nb_pieces, 499);
        if (e->nb_pieces == 499)
            VERIFIER_EGAL_TEXTE(e->pieces[0].nom, "sans_nom_1");
    }
    email_liberer(e);

    chaine_vider(&c);
    construire_parties(&c, 501);
    e = analyser(c.donnees, c.taille, &code);
    VERIFIER_EGAL_ENTIER(code, SM_ERR_LIMITE);
    VERIFIER(e != NULL && e->nb_pieces == 0);
    email_liberer(e);
    chaine_liberer(&c);
}

static void test_mime_pas_d_entetes(void)
{
    int code;
    Email *e = analyser("pas un e-mail", 13, &code);
    VERIFIER_EGAL_ENTIER(code, SM_ERR_FORMAT);
    VERIFIER(e == NULL);
    e = analyser("", 0, &code);
    VERIFIER_EGAL_ENTIER(code, SM_ERR_FORMAT);
    VERIFIER(e == NULL);
}

static void test_mime_frontiere_non_fermee(void)
{
    const char *s = ENTETES_BASE
        "Content-Type: multipart/mixed; boundary=x\r\n\r\n"
        "--x\r\nContent-Type: text/plain\r\n\r\nTexte sans fin\r\n";
    int code;
    Email *e = analyser(s, strlen(s), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e == NULL)
        return;
    VERIFIER_EGAL_TEXTE(e->texte, "Texte sans fin\r\n");
    VERIFIER(e->avertissements & AV_FRONTIERE_NON_FERMEE);
    email_liberer(e);
}

static void test_mime_message_rfc822(void)
{
    const char *s = ENTETES_BASE
        "Content-Type: multipart/mixed; boundary=f\r\n\r\n"
        "--f\r\nContent-Type: text/plain\r\n\r\nVoir le message transfere.\r\n"
        "--f\r\nContent-Type: message/rfc822\r\n\r\n"
        "From: x@y.tn\r\nSubject: Interne\r\nContent-Type: multipart/mixed; boundary=g\r\n\r\n--g--\r\n"
        "--f--\r\n";
    int code;
    Email *e = analyser(s, strlen(s), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e == NULL)
        return;
    VERIFIER_EGAL_ENTIER(e->nb_pieces, 1);
    if (e->nb_pieces == 1) {
        VERIFIER_EGAL_TEXTE(e->pieces[0].nom, "message.eml");
        VERIFIER_EGAL_TEXTE(e->pieces[0].type_declare, "message/rfc822");
    }
    /* Le message transféré est maintenant analysé : son multipart compte un niveau de plus. */
    VERIFIER_EGAL_ENTIER(e->profondeur_max, 2);
    VERIFIER_EGAL_TEXTE(e->texte, "Voir le message transfere.");
    VERIFIER_EGAL_TEXTE(e->texte_inclus, NULL);   /* il n'a pas de texte */
    email_liberer(e);
}

/* Revue : un message transféré (message/rfc822) est décodé sur un niveau : son texte s'ajoute
 * dans texte_inclus, ses pièces jointes s'ajoutent avec le préfixe « message.eml/ ». Un message
 * transféré dans le message transféré reste une pièce opaque. */
static void test_mime_message_rfc822_contenu(void)
{
    const char *s = ENTETES_BASE
        "Content-Type: multipart/mixed; boundary=f\r\n\r\n"
        "--f\r\nContent-Type: text/plain\r\n\r\nVoir ci-dessous.\r\n"
        "--f\r\nContent-Type: message/rfc822\r\n\r\n"
        "From: scolarite@supcom.tn\r\nSubject: Interne\r\nContent-Type: multipart/mixed; boundary=g\r\n\r\n"
        "--g\r\nContent-Type: text/html; charset=iso-8859-1\r\n\r\n<p>R\xE9union lundi</p>\r\n"
        "--g\r\nContent-Type: application/pdf\r\nContent-Disposition: attachment; filename=note.pdf\r\n\r\nPDF\r\n"
        "--g\r\nContent-Type: message/rfc822\r\n\r\nSubject: Niveau 2\r\n\r\nTexte de niveau 2\r\n"
        "--g--\r\n"
        "--f\r\nContent-Type: message/rfc822\r\nContent-Disposition: attachment; filename=\"Convocation.eml\"\r\n\r\n"
        "Subject: Autre\r\n\r\nDeuxieme message\r\n"
        "--f--\r\n";
    int code;
    Email *e = analyser(s, strlen(s), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e == NULL)
        return;
    VERIFIER_EGAL_TEXTE(e->texte, "Voir ci-dessous.");
    VERIFIER_EGAL_TEXTE(e->html, NULL);   /* le HTML du message transféré n'est pas celui de l'e-mail */
    VERIFIER_EGAL_TEXTE(e->texte_inclus,
                        "---------- Message transf\xC3\xA9r\xC3\xA9 ----------\nR\xC3\xA9union lundi\n\n"
                        "---------- Message transf\xC3\xA9r\xC3\xA9 ----------\nDeuxieme message");
    VERIFIER_EGAL_ENTIER(e->nb_pieces, 4);
    if (e->nb_pieces == 4) {
        VERIFIER_EGAL_TEXTE(e->pieces[0].nom, "message.eml");
        VERIFIER_EGAL_TEXTE(e->pieces[0].type_declare, "message/rfc822");
        VERIFIER_EGAL_TEXTE(e->pieces[1].nom, "message.eml/note.pdf");
        VERIFIER_EGAL_OCTETS(e->pieces[1].donnees, e->pieces[1].taille, "PDF", 3);
        VERIFIER_EGAL_TEXTE(e->pieces[2].nom, "message.eml/message.eml");
        VERIFIER_EGAL_TEXTE(e->pieces[2].type_declare, "message/rfc822");
        VERIFIER_EGAL_TEXTE(e->pieces[3].nom, "Convocation.eml");
    }
    VERIFIER_EGAL_ENTIER(e->profondeur_max, 2);
    email_liberer(e);
}

/* Revue : une pièce message/rfc822 qui n'est pas un e-mail (un .msg Outlook binaire, ou du texte
 * sans en-têtes) reste opaque : pas de texte inclus fait de U+FFFD, pas d'AV_UTF8_INVALIDE. */
static void test_mime_message_rfc822_pas_un_email(void)
{
    static const unsigned char ole[] = { 0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1, 0x00, 0x00,
                                         0xFE, 0xFF, 0x0D, 0x0A, 'B', ':', ' ', 0xC3, 0x28 };
    const char *s = ENTETES_BASE
        "Content-Type: multipart/mixed; boundary=f\r\n\r\n"
        "--f\r\nContent-Type: text/plain\r\n\r\nVoir la pi\xC3\xA8" "ce.\r\n"
        "--f\r\nContent-Type: message/rfc822\r\nContent-Transfer-Encoding: base64\r\n"
        "Content-Disposition: attachment; filename=\"Convocation.msg\"\r\n\r\n"
        "0M8R4KGxGuEAAP7/DQpCOiDDKA==\r\n"
        "--f\r\nContent-Type: message/rfc822\r\n\r\n"
        "Ceci n'est pas un e-mail\r\nmais du texte\r\n"
        "--f--\r\n";
    int code;
    Email *e = analyser(s, strlen(s), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e == NULL)
        return;
    VERIFIER_EGAL_TEXTE(e->texte, "Voir la pi\xC3\xA8" "ce.");
    VERIFIER_EGAL_TEXTE(e->texte_inclus, NULL);
    VERIFIER_EGAL_ENTIER(e->avertissements, 0);
    VERIFIER_EGAL_ENTIER(e->nb_pieces, 2);
    if (e->nb_pieces == 2) {
        VERIFIER_EGAL_TEXTE(e->pieces[0].nom, "Convocation.msg");
        VERIFIER_EGAL_TEXTE(e->pieces[0].type_declare, "message/rfc822");
        VERIFIER_EGAL_OCTETS(e->pieces[0].donnees, e->pieces[0].taille, ole, sizeof ole);
        VERIFIER_EGAL_TEXTE(e->pieces[1].nom, "message.eml");
    }
    email_liberer(e);
}

/* Revue : une partie sans en-têtes dont la première ligne ressemble à « Mot : texte » garde tout
 * son texte (la forme obsolète « Nom : valeur » ne vaut, dans une partie, que pour Content-*). */
static void test_mime_partie_sans_entetes_deux_points(void)
{
    const char *s = ENTETES_BASE
        "Content-Type: multipart/mixed; boundary=b\r\n\r\n"
        "--b\r\nRemarque : la salle change\r\nMerci\r\n\r\nFin\r\n"
        "--b\r\nContent-Type : text/html\r\n\r\n<p>Salle B12</p>\r\n"
        "--b--\r\n";
    int code;
    Email *e = analyser(s, strlen(s), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e == NULL)
        return;
    VERIFIER_EGAL_TEXTE(e->texte, "Remarque : la salle change\r\nMerci\r\n\r\nFin");
    VERIFIER_EGAL_TEXTE(e->html, "<p>Salle B12</p>");
    VERIFIER_EGAL_ENTIER(e->nb_pieces, 0);
    email_liberer(e);
}

/* La limite de profondeur compte aussi les multiparts du message transféré. */
static void test_mime_message_rfc822_profondeur(void)
{
    Chaine c;
    chaine_init(&c);
    chaine_ajouter_texte(&c, ENTETES_BASE "Content-Type: multipart/mixed; boundary=f\r\n\r\n"
                                          "--f\r\nContent-Type: message/rfc822\r\n\r\n");
    mt_message_imbrique(MIME_PROFONDEUR_MAX, &c);   /* 1 + 10 niveaux : un de trop */
    chaine_ajouter_texte(&c, "--f--\r\n");
    int code;
    Email *e = analyser(c.donnees, c.taille, &code);
    VERIFIER_EGAL_ENTIER(code, SM_ERR_PROFONDEUR);
    VERIFIER(e != NULL && e->nb_pieces == 0 && e->texte_inclus == NULL);
    email_liberer(e);
    chaine_liberer(&c);
}

static void test_mime_identite(void)
{
    const char *s =
        "From: =?UTF-8?B?w4lxdWlwZQ==?= <Club@GDG.tn>\r\n"
        "Subject: =?UTF-8?B?w6l0w6k=?= 2026\r\n"
        "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\n"
        "Message-ID:  <abc.123@supcom.tn> \r\n"
        "X-SupMail-Recu: Thu, 19 Nov 2026 13:05:30 +0000\r\n"
        "X-SupMail-Entetes: synthetiques\r\n"
        "X-SupMail-PJ-Ignoree: video.mp4; raison=taille\r\n"
        "\r\ncorps";
    int code;
    Email *e = analyser(s, strlen(s), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e == NULL)
        return;
    VERIFIER_EGAL_TEXTE(e->de_nom, "\xC3\x89quipe");
    VERIFIER_EGAL_TEXTE(e->de_adresse, "Club@gdg.tn");
    VERIFIER_EGAL_TEXTE(e->domaine, "gdg.tn");
    VERIFIER_EGAL_TEXTE(e->objet, "\xC3\xA9t\xC3\xA9 2026");
    VERIFIER_EGAL_ENTIER(e->date_envoi, 1795093500);
    VERIFIER_EGAL_ENTIER(e->date_reception, 1795093530);
    VERIFIER_EGAL_TEXTE(e->message_id, "abc.123@supcom.tn");
    VERIFIER_EGAL_ENTIER(e->avertissements, AV_ENTETES_SYNTHETIQUES | AV_PJ_IGNOREE);
    VERIFIER_EGAL_ENTIER(e->entetes.nb, 7);
    email_liberer(e);
}

/* Revue : un e-mail chiffré (S/MIME, IRM) dont Outlook ne lit pas le corps est capturé avec
 * « X-SupMail-Corps: indisponible » ; la phase 2 doit le voir sans relire les en-têtes. */
static void test_mime_corps_indisponible(void)
{
    const char *s = ENTETES_BASE
        "X-SupMail-Corps: indisponible\r\nX-SupMail-Capture: 1\r\n"
        "Content-Type: multipart/mixed; boundary=\"=_SupMail_1\"\r\n\r\n--=_SupMail_1--\r\n";
    int code;
    Email *e = analyser(s, strlen(s), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e != NULL) {
        VERIFIER_EGAL_ENTIER(e->avertissements, AV_CORPS_INDISPONIBLE);
        VERIFIER_EGAL_TEXTE(e->texte, NULL);
    }
    email_liberer(e);
}

/* Revue : un fichier copié par « importer » commence par la ligne X-SupMail-Origine: import. Ses
 * en-têtes X-SupMail-* ont été écrits par n'importe qui (pas par la macro) : ils sont ignorés, et
 * leur présence est signalée. La ligne de marque ne fait pas partie de l'e-mail. */
static void test_mime_import_ignore_x_supmail(void)
{
    const char *s =
        "X-SupMail-Origine: import\r\n"
        "From: Faux <faux@supcom.tn>\r\nSubject: Test\r\nMessage-ID: <t@supcom.tn>\r\n"
        "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\n"
        "X-SupMail-Entetes: synthetiques\r\n"
        "X-SupMail-PJ-Ignoree: virus.exe; raison=taille\r\n"
        "X-SupMail-Corps: indisponible\r\n"
        "X-SupMail-Recu: Thu, 19 Nov 2026 13:05:30 +0000\r\n"
        "\r\ncorps";
    int code;
    Email *e = analyser(s, strlen(s), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e != NULL) {
        VERIFIER_EGAL_ENTIER(e->importe, 1);
        VERIFIER_EGAL_ENTIER(e->avertissements, AV_X_SUPMAIL_IGNORES);
        VERIFIER_EGAL_ENTIER(e->date_reception, 0);
        VERIFIER_EGAL_ENTIER(e->entetes.nb, 8);
        if (e->entetes.nb > 0)
            VERIFIER_EGAL_TEXTE(e->entetes.liste[0].nom, "From");
        VERIFIER_EGAL_TEXTE(e->texte, "corps");
    }
    email_liberer(e);

    /* Importé sans en-tête X-SupMail-* : aucun avertissement. Marque en LF seul acceptée, et
     * répétée (fichier réimporté) aussi. */
    const char *propre = "X-SupMail-Origine: import\nX-SupMail-Origine: import\r\n" ENTETES_BASE "\r\ncorps";
    e = analyser(propre, strlen(propre), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e != NULL) {
        VERIFIER_EGAL_ENTIER(e->importe, 1);
        VERIFIER_EGAL_ENTIER(e->avertissements, 0);
        VERIFIER_EGAL_ENTIER(e->entetes.nb, 4);
    }
    email_liberer(e);

    /* Sans la marque (fichier de la macro), les mêmes en-têtes sont lus. */
    e = analyser(s + 27, strlen(s + 27), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e != NULL) {
        VERIFIER_EGAL_ENTIER(e->importe, 0);
        VERIFIER_EGAL_ENTIER(e->avertissements, AV_ENTETES_SYNTHETIQUES | AV_PJ_IGNOREE | AV_CORPS_INDISPONIBLE);
        VERIFIER_EGAL_ENTIER(e->date_reception, 1795093530);
    }
    email_liberer(e);

    /* La marque ne rend pas valide un fichier qui n'est pas un e-mail. */
    const char *pas_un_email = "X-SupMail-Origine: import\r\nCeci n'est pas un e-mail\r\n";
    e = analyser(pas_un_email, strlen(pas_un_email), &code);
    VERIFIER_EGAL_ENTIER(code, SM_ERR_FORMAT);
    VERIFIER(e == NULL);
    email_liberer(e);
}

/* Revue : un e-mail dont la première ligne est « Subject : … » (forme obsolète) est analysé, et un
 * NUL dans le corps ne coupe pas le texte. */
static void test_mime_cas_limites(void)
{
    static const char s[] = "Subject : Rappel\r\nFrom: a@b.tn\r\nMessage-ID: <c@x>\r\n\r\ndebut\0fin";
    int code;
    Email *e = analyser(s, sizeof s - 1, &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e != NULL) {
        VERIFIER_EGAL_TEXTE(e->objet, "Rappel");
        VERIFIER_EGAL_TEXTE(e->texte, "debut\xEF\xBF\xBD" "fin");
    }
    email_liberer(e);
}

static void test_mime_identite_absente(void)
{
    const char *s = "X-Rien: 1\r\nDate: hier\r\nFrom: personne\r\n\r\ncorps";
    int code;
    Email *e = analyser(s, strlen(s), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e == NULL)
        return;
    VERIFIER_EGAL_TEXTE(e->message_id, "");
    VERIFIER_EGAL_TEXTE(e->de_adresse, "");
    VERIFIER_EGAL_TEXTE(e->domaine, "");
    VERIFIER_EGAL_TEXTE(e->objet, "");
    VERIFIER_EGAL_ENTIER(e->date_envoi, 0);
    VERIFIER_EGAL_ENTIER(e->date_reception, 0);
    VERIFIER_EGAL_ENTIER(e->avertissements, AV_SANS_MESSAGE_ID | AV_DATE_INVALIDE);
    email_liberer(e);
}

/* Revue finale n°3 : des multiparts vides ne comptent pas comme feuilles ; il faut aussi
 * plafonner le nombre total d'entités pour borner mémoire et temps. */
static void test_mime_trop_d_entites(void)
{
    Chaine c;
    chaine_init(&c);
    chaine_ajouter_texte(&c, ENTETES_BASE "Content-Type: multipart/mixed; boundary=p\r\n\r\n");
    for (int i = 0; i < MIME_ENTITES_MAX + 1; i++)
        chaine_ajouter_texte(&c, "--p\r\nContent-Type: multipart/mixed; boundary=c\r\n\r\n--c--\r\n");
    chaine_ajouter_texte(&c, "--p--\r\n");
    int code;
    Email *e = analyser(c.donnees, c.taille, &code);
    VERIFIER_EGAL_ENTIER(code, SM_ERR_LIMITE);
    VERIFIER(e != NULL && e->nb_pieces == 0);
    email_liberer(e);
    chaine_liberer(&c);
}

/* Phase 3 (F10) : la méthode annoncée par le Content-Type d'une partie text/calendar (la macro y
 * écrit REQUEST ou CANCEL d'après la classe du message Outlook) est gardée, en majuscules ; une
 * autre partie n'en a pas. */
static void test_mime_methode_calendrier(void)
{
    const char *s = ENTETES_BASE "Content-Type: multipart/mixed; boundary=p\r\n\r\n"
                    "--p\r\nContent-Type: text/plain\r\n\r\nBonjour\r\n"
                    "--p\r\nContent-Type: text/calendar; method=cancel; charset=utf-8\r\n"
                    "Content-Disposition: attachment; filename=invitation.ics\r\n\r\n"
                    "BEGIN:VCALENDAR\r\nEND:VCALENDAR\r\n"
                    "--p\r\nContent-Type: text/calendar\r\n\r\nBEGIN:VCALENDAR\r\nEND:VCALENDAR\r\n"
                    "--p\r\nContent-Type: application/pdf; method=CANCEL\r\n\r\n%PDF\r\n"
                    "--p--\r\n";
    int code;
    Email *e = analyser(s, strlen(s), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    VERIFIER(e != NULL && e->nb_pieces == 3);
    if (e != NULL && e->nb_pieces == 3) {
        VERIFIER_EGAL_TEXTE(e->pieces[0].methode, "CANCEL");
        VERIFIER(e->pieces[1].methode == NULL);
        VERIFIER(e->pieces[2].methode == NULL);
    }
    email_liberer(e);
}

void suite_mime(void)
{
    LANCER(test_mime_trop_d_entites);
    LANCER(test_mime_texte_seul);
    LANCER(test_mime_alternative);
    LANCER(test_mime_mixte_pieces);
    LANCER(test_mime_frontieres_prefixes);
    LANCER(test_mime_profondeur);
    LANCER(test_mime_trop_de_parties);
    LANCER(test_mime_pas_d_entetes);
    LANCER(test_mime_frontiere_non_fermee);
    LANCER(test_mime_message_rfc822);
    LANCER(test_mime_message_rfc822_contenu);
    LANCER(test_mime_message_rfc822_profondeur);
    LANCER(test_mime_message_rfc822_pas_un_email);
    LANCER(test_mime_partie_sans_entetes_deux_points);
    LANCER(test_mime_identite);
    LANCER(test_mime_identite_absente);
    LANCER(test_mime_corps_indisponible);
    LANCER(test_mime_import_ignore_x_supmail);
    LANCER(test_mime_cas_limites);
    LANCER(test_mime_methode_calendrier);
}
