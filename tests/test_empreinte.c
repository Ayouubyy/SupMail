/* test_empreinte.c — empreinte canonique des e-mails (dédoublonnage). */
#include "mini_test.h"
#include "outils_test.h"
#include "intake/empreinte.h"
#include "mime/email.h"
#include "util/erreurs.h"
#include "util/sha256.h"

#include <stdio.h>
#include <string.h>

static void empreinte_de(const char *s, char hex[65])
{
    Email *e = NULL;
    VERIFIER_EGAL_ENTIER(mime_analyser((const unsigned char *)s, strlen(s), &e), SM_OK);
    hex[0] = '\0';
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(empreinte_calculer(e, hex), SM_OK);
    email_liberer(e);
}

#define MESSAGE(id, objet, frontiere, pj1, pj2)                                          \
    "Message-ID: <" id ">\r\nDate: Thu, 19 Nov 2026 13:05:00 +0000\r\n"                    \
    "From: Nom <a@B.tn>\r\nSubject: " objet "\r\n"                                         \
    "Content-Type: multipart/mixed; boundary=" frontiere "\r\n\r\n"                        \
    "--" frontiere "\r\nContent-Type: text/plain\r\n\r\ncorps\r\n"                         \
    "--" frontiere "\r\nContent-Disposition: attachment; filename=" pj1 "\r\n\r\nabc\r\n"  \
    "--" frontiere "\r\nContent-Disposition: attachment; filename=" pj2 "\r\n\r\nxy\r\n"   \
    "--" frontiere "--\r\n"

static void test_empreinte_format_exact(void)
{
    const char *s = "Message-ID: <ABC@x>\r\nDate: Thu, 19 Nov 2026 13:05:00 +0000\r\n"
                    "From: Nom <a@B.tn>\r\nSubject: Salut\r\n"
                    "Content-Type: multipart/mixed; boundary=f\r\n\r\n"
                    "--f\r\nContent-Type: text/plain\r\n\r\ncorps\r\n"
                    "--f\r\nContent-Disposition: attachment; filename=b.txt\r\n\r\nabc\r\n--f--\r\n";
    char hex[65], attendu[65];
    empreinte_de(s, hex);
    /* v2 : la date est la date d'envoi analysée (secondes UTC), plus le texte brut de l'en-tête. */
    const char *canonique = "supmail-empreinte-v2\nabc@x\n1795093500\na@b.tn\nSalut\nb.txt\t3\n";
    sha256_hex(canonique, strlen(canonique), attendu);
    VERIFIER_EGAL_TEXTE(hex, attendu);
}

/* PH1-empreinte-champs-bruts : l'empreinte v1 (en-tête Date brut, objet tel quel, toutes les
 * pièces) reste calculable, pour que les lignes d'une base d'avant la v2 soient encore reconnues. */
static void test_empreinte_v1_format_exact(void)
{
    const char *s = "Message-ID: <ABC@x>\r\nDate: Thu, 19 Nov 2026 13:05:00 +0000\r\n"
                    "From: Nom <a@B.tn>\r\nSubject: Salut  toi\r\n"
                    "Content-Type: multipart/mixed; boundary=f\r\n\r\n"
                    "--f\r\nContent-Type: text/plain\r\n\r\ncorps\r\n"
                    "--f\r\nContent-Disposition: attachment; filename=b.txt\r\n\r\nabc\r\n"
                    "--f\r\nContent-Type: text/calendar; method=REQUEST\r\n"
                    "Content-Disposition: attachment; filename=invitation.ics\r\n\r\nBEGIN:VCALENDAR\r\n--f--\r\n";
    Email *e = NULL;
    VERIFIER_EGAL_ENTIER(mime_analyser((const unsigned char *)s, strlen(s), &e), SM_OK);
    char hex[65] = "", v2[65] = "", attendu[65];
    if (e != NULL) {
        VERIFIER_EGAL_ENTIER(empreinte_calculer_v1(e, hex), SM_OK);
        VERIFIER_EGAL_ENTIER(empreinte_calculer(e, v2), SM_OK);
    }
    email_liberer(e);
    const char *canonique = "supmail-empreinte-v1\nabc@x\nThu, 19 Nov 2026 13:05:00 +0000\na@b.tn\n"
                            "Salut  toi\nb.txt\t3\ninvitation.ics\t15\n";
    sha256_hex(canonique, strlen(canonique), attendu);
    VERIFIER_EGAL_TEXTE(hex, attendu);
    VERIFIER(strcmp(hex, v2) != 0);
}

#define ENTETES_EMPREINTE(date, objet)                                                     \
    "Message-ID: <pli@x>\r\nDate: " date "\r\nFrom: a@b.tn\r\nSubject: " objet "\r\n\r\ncorps"

/* Revue : le même e-mail venu de deux sources (macro, export OWA) peut avoir un en-tête Date ou
 * Subject plié ou espacé autrement, ou une date écrite dans un autre fuseau : même empreinte. */
static void test_empreinte_pliage_et_blancs(void)
{
    char h1[65], h2[65], h3[65], h4[65], h5[65];
    empreinte_de(ENTETES_EMPREINTE("Thu, 19 Nov 2026 13:05:00 +0000", "Rappel TP3 et DS"), h1);
    empreinte_de(ENTETES_EMPREINTE("Thu,\r\n 19 Nov 2026 14:05:00 +0100 (CET)", "Rappel  TP3\r\n\tet DS"), h2);
    empreinte_de(ENTETES_EMPREINTE("19 Nov 2026 13:05 GMT", " Rappel TP3 et  DS "), h3);
    VERIFIER_EGAL_TEXTE(h1, h2);
    VERIFIER_EGAL_TEXTE(h1, h3);
    /* Objet ou date vraiment différents : empreintes différentes. */
    empreinte_de(ENTETES_EMPREINTE("Thu, 19 Nov 2026 13:05:01 +0000", "Rappel TP3 et DS"), h4);
    empreinte_de(ENTETES_EMPREINTE("Thu, 19 Nov 2026 13:05:00 +0000", "Rappel TP3 et DS2"), h5);
    VERIFIER(strcmp(h1, h4) != 0);
    VERIFIER(strcmp(h1, h5) != 0);
    /* Date illisible : son texte (blancs réduits) départage encore deux e-mails. */
    char h6[65], h7[65], h8[65];
    empreinte_de(ENTETES_EMPREINTE("hier  soir", "x"), h6);
    empreinte_de(ENTETES_EMPREINTE("hier\r\n soir", "x"), h7);
    empreinte_de(ENTETES_EMPREINTE("demain", "x"), h8);
    VERIFIER_EGAL_TEXTE(h6, h7);
    VERIFIER(strcmp(h6, h8) != 0);
}

#define REUNION_M(methode, ics)                                                                 \
    "Message-ID: <reunion@x>\r\nDate: Thu, 19 Nov 2026 13:05:00 +0000\r\nFrom: a@b.tn\r\n"     \
    "Subject: Atelier\r\nContent-Type: multipart/mixed; boundary=f\r\n\r\n"                     \
    "--f\r\nContent-Type: text/plain\r\n\r\nVenez.\r\n"                                         \
    "--f\r\nContent-Type: text/calendar; method=" methode "; charset=utf-8\r\n"                 \
    "Content-Disposition: attachment; filename=\"invitation.ics\"\r\n\r\n" ics "\r\n--f--\r\n"
#define REUNION(ics) REUNION_M("REQUEST", ics)

/* Revue : la macro régénère invitation.ics à chaque capture (sa taille change si la réunion a été
 * acceptée entre-temps) ; elle ne compte pas dans la liste des pièces jointes de l'empreinte. */
static void test_empreinte_invitation_regeneree(void)
{
    char h1[65], h2[65];
    empreinte_de(REUNION("BEGIN:VCALENDAR\r\nEND:VCALENDAR"), h1);
    empreinte_de(REUNION("BEGIN:VCALENDAR\r\nX-ACCEPTEE:1\r\nEND:VCALENDAR"), h2);
    VERIFIER_EGAL_TEXTE(h1, h2);
}

static void test_empreinte_frontieres_differentes(void)
{
    char h1[65], h2[65];
    empreinte_de(MESSAGE("id@x", "Objet", "AAA", "a.txt", "b.txt"), h1);
    empreinte_de(MESSAGE("id@x", "Objet", "ZZZ", "a.txt", "b.txt"), h2);
    VERIFIER_EGAL_TEXTE(h1, h2);
}

static void test_empreinte_ordre_pieces(void)
{
    char h1[65], h2[65];
    empreinte_de(MESSAGE("id@x", "Objet", "AAA", "a.txt", "b.txt"), h1);
    empreinte_de(MESSAGE("id@x", "Objet", "AAA", "b.txt", "a.txt"), h2);
    /* Noms échangés mais tailles aussi (abc / xy) : contenu différent → empreintes différentes. */
    VERIFIER(strcmp(h1, h2) != 0);
    const char *s1 = "Message-ID: <i@x>\r\nSubject: s\r\nContent-Type: multipart/mixed; boundary=f\r\n\r\n"
                     "--f\r\nContent-Disposition: attachment; filename=a\r\n\r\n1\r\n"
                     "--f\r\nContent-Disposition: attachment; filename=b\r\n\r\n22\r\n--f--\r\n";
    const char *s2 = "Message-ID: <i@x>\r\nSubject: s\r\nContent-Type: multipart/mixed; boundary=f\r\n\r\n"
                     "--f\r\nContent-Disposition: attachment; filename=b\r\n\r\n22\r\n"
                     "--f\r\nContent-Disposition: attachment; filename=a\r\n\r\n1\r\n--f--\r\n";
    empreinte_de(s1, h1);
    empreinte_de(s2, h2);
    VERIFIER_EGAL_TEXTE(h1, h2);
}

static void test_empreinte_objet_different(void)
{
    char h1[65], h2[65];
    empreinte_de(MESSAGE("id@x", "Objet", "AAA", "a.txt", "b.txt"), h1);
    empreinte_de(MESSAGE("id@x", "Autre", "AAA", "a.txt", "b.txt"), h2);
    VERIFIER(strcmp(h1, h2) != 0);
}

/* Revue n°5 : le même e-mail capturé par la macro et exporté d'Outlook Web. */
static void test_empreinte_macro_et_owa_identiques(void)
{
    int c1, c2;
    Email *macro = mt_charger_fixture("07-capture-macro-mail.eml", &c1);
    Email *owa = mt_charger_fixture("16-owa-meme-message.eml", &c2);
    VERIFIER_EGAL_ENTIER(c1, SM_OK);
    VERIFIER_EGAL_ENTIER(c2, SM_OK);
    char h1[65] = "", h2[65] = "x";
    if (macro != NULL && owa != NULL) {
        empreinte_calculer(macro, h1);
        empreinte_calculer(owa, h2);
    }
    VERIFIER_EGAL_TEXTE(h1, h2);
    email_liberer(macro);
    email_liberer(owa);
}

static void test_empreinte_brute_et_trop_gros(void)
{
    char hex[65], attendu[65];
    empreinte_trop_gros("x.eml", 31457280, hex);
    sha256_hex("trop-gros\nx.eml\n31457280", 24, attendu);
    VERIFIER_EGAL_TEXTE(hex, attendu);
    empreinte_brute((const unsigned char *)"abc", 3, hex);
    VERIFIER_EGAL_TEXTE(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

/* Revue finale n°2 : sans Message-ID, deux e-mails aux mêmes en-têtes mais au contenu
 * différent ne doivent pas avoir la même empreinte (le second serait supprimé comme doublon). */
static void test_empreinte_sans_message_id_contenu(void)
{
    char h1[65], h2[65], h3[65];
    empreinte_de("From: scolarite@supcom.tn\r\nSubject: Rappel\r\n"
                 "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\n\r\nExamen lundi", h1);
    empreinte_de("From: scolarite@supcom.tn\r\nSubject: Rappel\r\n"
                 "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\n\r\nExamen annul\xC3\xA9", h2);
    empreinte_de("From: scolarite@supcom.tn\r\nSubject: Rappel\r\n"
                 "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\n\r\nExamen lundi", h3);
    VERIFIER(strcmp(h1, h2) != 0);
    VERIFIER_EGAL_TEXTE(h1, h3);   /* le même fichier redéposé reste un doublon */

    char h4[65], h5[65];
    empreinte_de("X-A: 1\r\n\r\npremier", h4);
    empreinte_de("X-A: 1\r\n\r\nsecond", h5);
    VERIFIER(strcmp(h4, h5) != 0);
}

/* ---- Empreinte du contenu (doublon au contenu différent, PH1-dedup-before-security) ---- */

static void contenu_de(const char *s, char hex[65])
{
    Email *e = NULL;
    VERIFIER_EGAL_ENTIER(mime_analyser((const unsigned char *)s, strlen(s), &e), SM_OK);
    hex[0] = '\0';
    if (e != NULL)
        VERIFIER_EGAL_ENTIER(empreinte_contenu(e, hex), SM_OK);
    email_liberer(e);
}

#define AVEC_CORPS(texte, html, pj)                                                              \
    "Message-ID: <diffusion@supcom.tn>\r\nDate: Thu, 19 Nov 2026 13:05:00 +0000\r\n"             \
    "From: scolarite@supcom.tn\r\nSubject: Rappel\r\n"                                           \
    "Content-Type: multipart/mixed; boundary=f\r\n\r\n"                                          \
    "--f\r\nContent-Type: multipart/alternative; boundary=g\r\n\r\n"                             \
    "--g\r\nContent-Type: text/plain; charset=utf-8\r\n\r\n" texte "\r\n"                        \
    "--g\r\nContent-Type: text/html; charset=utf-8\r\n\r\n" html "\r\n--g--\r\n"                 \
    "--f\r\nContent-Type: application/pdf\r\nContent-Disposition: attachment; filename=c.pdf\r\n\r\n" \
    pj "\r\n--f--\r\n"

/* Une copie forgée d'une diffusion déjà enregistrée garde Message-ID, date, expéditeur, objet et
 * noms et tailles des pièces : même empreinte, mais l'empreinte du contenu change dès que le
 * texte, le HTML ou les octets d'une pièce changent. */
static void test_empreinte_contenu_differe(void)
{
    char e1[65], e2[65], e3[65], e4[65];
    char c1[65], c2[65], c3[65], c4[65], c5[65];
    const char *ref = AVEC_CORPS("Examen lundi.", "<p>Examen lundi.</p>", "%PDF-1");
    const char *html = AVEC_CORPS("Examen lundi.", "<p>Examen lundi. <a href=x>Payez ici</a></p>", "%PDF-1");
    const char *texte = AVEC_CORPS("Examen mardi.", "<p>Examen lundi.</p>", "%PDF-1");
    const char *pj = AVEC_CORPS("Examen lundi.", "<p>Examen lundi.</p>", "%PDF-2");
    empreinte_de(ref, e1);
    empreinte_de(html, e2);
    empreinte_de(texte, e3);
    empreinte_de(pj, e4);
    VERIFIER_EGAL_TEXTE(e1, e2);
    VERIFIER_EGAL_TEXTE(e1, e3);
    VERIFIER_EGAL_TEXTE(e1, e4);
    contenu_de(ref, c1);
    contenu_de(html, c2);
    contenu_de(texte, c3);
    contenu_de(pj, c4);
    contenu_de(ref, c5);
    VERIFIER_EGAL_ENTIER(strlen(c1), 64);
    VERIFIER(strcmp(c1, c2) != 0);
    VERIFIER(strcmp(c1, c3) != 0);
    VERIFIER(strcmp(c1, c4) != 0);
    VERIFIER_EGAL_TEXTE(c1, c5);
    VERIFIER(strcmp(c1, e1) != 0);
}

/* Le même e-mail venu de la macro et d'Outlook Web : corps réencodés (base64 / quoted-printable,
 * entités HTML, blancs et fins de ligne), mêmes octets de pièces : même empreinte du contenu. */
static void test_empreinte_contenu_macro_et_owa(void)
{
    int c1, c2;
    Email *macro = mt_charger_fixture("07-capture-macro-mail.eml", &c1);
    Email *owa = mt_charger_fixture("16-owa-meme-message.eml", &c2);
    char h1[65] = "", h2[65] = "x";
    if (macro != NULL && owa != NULL) {
        VERIFIER_EGAL_ENTIER(empreinte_contenu(macro, h1), SM_OK);
        VERIFIER_EGAL_ENTIER(empreinte_contenu(owa, h2), SM_OK);
    }
    VERIFIER_EGAL_TEXTE(h1, h2);
    email_liberer(macro);
    email_liberer(owa);

    /* Blancs : espaces, sauts de ligne et espaces insécables réduits. */
    char a[65], b[65];
    contenu_de(AVEC_CORPS("Examen  lundi.\r\n", "<p>Examen&nbsp;lundi.</p>", "%PDF-1"), a);
    contenu_de(AVEC_CORPS("Examen\xC2\xA0lundi.", "<html><body><p>Examen lundi.</p></body></html>", "%PDF-1"), b);
    VERIFIER_EGAL_TEXTE(a, b);
}

/* Les octets de l'invitation.ics que la macro régénère à chaque capture ne comptent pas dans le
 * contenu : seuls les champs utiles de ses réunions comptent (test suivant). */
static void test_empreinte_contenu_invitation_regeneree(void)
{
    char h1[65], h2[65];
    contenu_de(REUNION("BEGIN:VCALENDAR\r\nEND:VCALENDAR"), h1);
    contenu_de(REUNION("BEGIN:VCALENDAR\r\nX-ACCEPTEE:1\r\nEND:VCALENDAR"), h2);
    VERIFIER_EGAL_TEXTE(h1, h2);
}

#define VCAL_DS(uid, titre, lieu, sequence, lignes)                                             \
    "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nBEGIN:VEVENT\r\nUID:" uid "\r\nSUMMARY:" titre "\r\n"     \
    "LOCATION:" lieu "\r\nSEQUENCE:" sequence "\r\n" lignes "END:VEVENT\r\nEND:VCALENDAR"
#define DS(lignes) VCAL_DS("ds-uid", "DS signal", "Amphi A", "0", lignes)
#define HEURES_DS  "DTSTART:20261210T080000Z\r\nDTEND:20261210T100000Z\r\n"

/* Revue p3-core : une copie forgée d'une convocation qui ne change que la réunion (heure, lieu…)
 * dans invitation.ics garde la même empreinte, mais pas la même empreinte du contenu : elle n'est
 * pas écartée comme doublon. Une recapture où seule la réponse de l'étudiant (PARTSTAT) ou une
 * propriété non lue a changé reste un doublon. */
static void test_empreinte_contenu_invitation_reunion(void)
{
    const char *ref = REUNION(DS(HEURES_DS "ATTENDEE;PARTSTAT=NEEDS-ACTION:mailto:e@supcom.tn\r\n"));
    char k_ref[65], c_ref[65], k[65], c[65];
    empreinte_de(ref, k_ref);
    contenu_de(ref, c_ref);
    contenu_de(REUNION(DS(HEURES_DS "ATTENDEE;PARTSTAT=ACCEPTED:mailto:e@supcom.tn\r\n"
                          "X-MICROSOFT-CDO-BUSYSTATUS:BUSY\r\nDTSTAMP:20261120T090000Z\r\n")), c);
    VERIFIER_EGAL_TEXTE(c, c_ref);

    static const char *const forges[] = {
        REUNION(DS("DTSTART:20261205T080000Z\r\nDTEND:20261210T100000Z\r\n")),     /* début */
        REUNION(DS("DTSTART:20261210T080000Z\r\nDTEND:20261210T120000Z\r\n")),     /* fin */
        REUNION(VCAL_DS("ds-uid", "DS signal", "Salle B12", "0", HEURES_DS)),      /* lieu */
        REUNION(VCAL_DS("ds-uid", "DS signal (report\xC3\xA9)", "Amphi A", "0", HEURES_DS)),
        REUNION(VCAL_DS("ds-uid", "DS signal", "Amphi A", "1", HEURES_DS)),        /* SEQUENCE */
        REUNION(VCAL_DS("autre-uid", "DS signal", "Amphi A", "0", HEURES_DS)),     /* UID */
        REUNION(DS(HEURES_DS "STATUS:CANCELLED\r\n")),
        REUNION(DS(HEURES_DS "RECURRENCE-ID:20261210T080000Z\r\n")),
        REUNION(DS("DTSTART;VALUE=DATE:20261210\r\n")),                            /* journée */
        REUNION_M("CANCEL", DS(HEURES_DS)),                                        /* méthode annoncée */
        REUNION("BEGIN:VCALENDAR\r\nEND:VCALENDAR"),                               /* réunion retirée */
    };
    for (size_t i = 0; i < sizeof forges / sizeof forges[0]; i++) {
        empreinte_de(forges[i], k);
        contenu_de(forges[i], c);
        VERIFIER_EGAL_TEXTE(k, k_ref);
        /* En cas d'échec, « obtenu » donne le numéro de la copie forgée. */
        VERIFIER_EGAL_ENTIER(strcmp(c, c_ref) != 0 ? -1 : (long long)i, -1);
    }
    /* Invitation illisible : pas le même contenu qu'un calendrier vide. */
    char vide[65];
    contenu_de(REUNION("BEGIN:VCALENDAR\r\nEND:VCALENDAR"), vide);
    contenu_de(REUNION("ceci n'est pas un calendrier"), c);
    VERIFIER(strcmp(c, vide) != 0);
}

/* Clé d'une copie au contenu différent : SHA-256 de "supmail-variante-v1\n" empreinte "\n"
 * contenu ; elle change avec l'un comme avec l'autre et ne vaut ni l'un ni l'autre. */
static void test_empreinte_variante(void)
{
    const char *e = "1111111111111111111111111111111111111111111111111111111111111111";
    const char *c1 = "2222222222222222222222222222222222222222222222222222222222222222";
    const char *c2 = "3333333333333333333333333333333333333333333333333333333333333333";
    char v1[65], v2[65], v3[65], v4[65], attendu[65];
    empreinte_variante(e, c1, v1);
    empreinte_variante(e, c2, v2);
    empreinte_variante(c2, c1, v3);
    empreinte_variante(e, c1, v4);
    VERIFIER_EGAL_ENTIER(strlen(v1), 64);
    VERIFIER(strcmp(v1, v2) != 0);
    VERIFIER(strcmp(v1, v3) != 0);
    VERIFIER_EGAL_TEXTE(v1, v4);
    VERIFIER(strcmp(v1, e) != 0 && strcmp(v1, c1) != 0);
    char texte[256];
    snprintf(texte, sizeof texte, "supmail-variante-v1\n%s\n%s", e, c1);
    sha256_hex(texte, strlen(texte), attendu);
    VERIFIER_EGAL_TEXTE(v1, attendu);
}

void suite_empreinte(void)
{
    LANCER(test_empreinte_variante);
    LANCER(test_empreinte_contenu_differe);
    LANCER(test_empreinte_contenu_macro_et_owa);
    LANCER(test_empreinte_contenu_invitation_regeneree);
    LANCER(test_empreinte_contenu_invitation_reunion);
    LANCER(test_empreinte_sans_message_id_contenu);
    LANCER(test_empreinte_format_exact);
    LANCER(test_empreinte_v1_format_exact);
    LANCER(test_empreinte_pliage_et_blancs);
    LANCER(test_empreinte_invitation_regeneree);
    LANCER(test_empreinte_frontieres_differentes);
    LANCER(test_empreinte_ordre_pieces);
    LANCER(test_empreinte_objet_different);
    LANCER(test_empreinte_macro_et_owa_identiques);
    LANCER(test_empreinte_brute_et_trop_gros);
}
