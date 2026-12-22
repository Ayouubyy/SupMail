/*
 * test_capture_macro.c — contrat entre la macro Outlook (capture/SupMailCapture.bas) et l'analyseur.
 *
 * La macro VBA ne tourne pas ici. Ces tests analysent le texte exact qu'elle écrit dans les cas
 * ajoutés après la revue de la phase 1 : élément Outlook joint réécrit en message/rfc822 (ou gardé
 * en .msg s'il ne peut pas être rouvert), listes de destinataires plafonnées et pliées, élément
 * sans date de remise. Ils vérifient ce que supmail en tire (voir aussi tests/fixtures/README.md).
 */
#include "mini_test.h"
#include "mime/avertissements.h"
#include "mime/email.h"
#include "mime/entetes.h"
#include "util/chaine.h"
#include "util/erreurs.h"

#include <string.h>

/* Mêmes valeurs que DESTINATAIRES_MAX et DESTINATAIRES_OCTETS_MAX dans la macro. */
#define MACRO_DESTINATAIRES_MAX        200
#define MACRO_DESTINATAIRES_OCTETS_MAX 16384

#define FRONTIERE   "=_SupMail_0123456789abcdef"
#define FRONTIERE_I "=_SupMail_fedcba9876543210"

static Email *analyser(const char *s, size_t n, int *code)
{
    Email *e = NULL;
    *code = mime_analyser((const unsigned char *)s, n, &e);
    return e;
}

/* Élément Outlook joint (« Transférer comme pièce jointe ») tel que la macro l'écrit : le .msg est
 * rouvert et réécrit en RFC 822 par le même code que l'e-mail capturé (sans X-SupMail-Capture,
 * -Type ni -Recu), dans une partie message/rfc822 non encodée (8bit). Une pièce que le message joint
 * n'a pas pu exporter est signalée aux deux niveaux, nommée comme supmail nomme ses pièces. */
static void test_capture_macro_element_inclus(void)
{
    const char *s =
        "From: \"Club Robotique\" <robotique@supcom.tn>\r\n"
        "To: \"Etudiant Test\" <etudiant@supcom.tn>\r\n"
        "Subject: TR: Convocation\r\n"
        "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\n"
        "Message-ID: <f-inclus@supcom.tn>\r\n"
        "X-SupMail-Entetes: synthetiques\r\n"
        "X-SupMail-PJ-Ignoree: Convocation.eml/video.mp4; raison=taille\r\n"
        "X-SupMail-Capture: 1\r\n"
        "X-SupMail-Type: mail\r\n"
        "X-SupMail-Recu: Thu, 19 Nov 2026 13:05:30 +0000\r\n"
        "MIME-Version: 1.0\r\n"
        "Content-Type: multipart/mixed; boundary=\"" FRONTIERE "\"\r\n"
        "\r\n"
        "--" FRONTIERE "\r\n"
        "Content-Type: multipart/alternative; boundary=\"" FRONTIERE "_alt\"\r\n"
        "\r\n"
        "--" FRONTIERE "_alt\r\n"
        "Content-Type: text/plain; charset=utf-8\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "Vm9pciBsZSBtZXNzYWdlIGNpLWpvaW50Lg0K\r\n"
        "--" FRONTIERE "_alt--\r\n"
        "\r\n"
        "--" FRONTIERE "\r\n"
        "Content-Type: message/rfc822\r\n"
        "Content-Disposition: attachment; filename=\"Convocation.eml\"\r\n"
        "Content-Transfer-Encoding: 8bit\r\n"
        "\r\n"
        "Received: from mail.supcom.tn (10.0.0.5) by outlook.office365.com; Wed, 18 Nov 2026 09:00:02 +0000\r\n"
        "From: Scolarite SUP'COM <scolarite@supcom.tn>\r\n"
        "To: robotique@supcom.tn\r\n"
        "Subject: Convocation\r\n"
        "Date: Wed, 18 Nov 2026 09:00:00 +0000\r\n"
        "Message-ID: <f-inclus-interne@supcom.tn>\r\n"
        "X-SupMail-Type-Origine: multipart/mixed; boundary=\"orig\"\r\n"
        "X-SupMail-PJ-Ignoree: Convocation.eml/video.mp4; raison=taille\r\n"
        "MIME-Version: 1.0\r\n"
        "Content-Type: multipart/mixed; boundary=\"" FRONTIERE_I "\"\r\n"
        "\r\n"
        "--" FRONTIERE_I "\r\n"
        "Content-Type: multipart/alternative; boundary=\"" FRONTIERE_I "_alt\"\r\n"
        "\r\n"
        "--" FRONTIERE_I "_alt\r\n"
        "Content-Type: text/plain; charset=utf-8\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "UsOpdW5pb24gbHVuZGkgw6AgMTBoLCBzYWxsZSBCMTIuDQo=\r\n"
        "--" FRONTIERE_I "_alt--\r\n"
        "\r\n"
        "--" FRONTIERE_I "\r\n"
        "Content-Type: application/pdf\r\n"
        "Content-Disposition: attachment; filename=\"convocation.pdf\"\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "JVBERi0xLjQKJSVFT0YK\r\n"
        "--" FRONTIERE_I "--\r\n"
        "--" FRONTIERE "--\r\n";
    int code;
    Email *e = analyser(s, strlen(s), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e == NULL)
        return;
    VERIFIER(e->texte != NULL && strstr(e->texte, "Voir le message ci-joint.") != NULL);
    VERIFIER_EGAL_TEXTE(e->texte_inclus,
                        MIME_SEPARATEUR_TRANSFERE "\nR\xC3\xA9union lundi \xC3\xA0 10h, salle B12.");
    VERIFIER_EGAL_ENTIER(e->nb_pieces, 2);
    if (e->nb_pieces == 2) {
        VERIFIER_EGAL_TEXTE(e->pieces[0].nom, "Convocation.eml");
        VERIFIER_EGAL_TEXTE(e->pieces[0].type_declare, "message/rfc822");
        VERIFIER_EGAL_ENTIER(e->pieces[0].en_ligne, 0);
        VERIFIER_EGAL_TEXTE(e->pieces[1].nom, "Convocation.eml/convocation.pdf");
        VERIFIER_EGAL_TEXTE(e->pieces[1].type_declare, "application/pdf");
        VERIFIER_EGAL_ENTIER(e->pieces[1].taille, 15);
    }
    VERIFIER_EGAL_ENTIER(e->date_reception, 1795093530);
    /* La pièce ignorée du message joint est vue sur l'e-mail capturé (en-tête de premier niveau). */
    VERIFIER_EGAL_ENTIER(e->avertissements, AV_ENTETES_SYNTHETIQUES | AV_PJ_IGNOREE);
    email_liberer(e);
}

/* Repli de la macro quand l'élément joint ne peut pas être rouvert (OpenSharedItem en échec, élément
 * qui n'est ni un e-mail ni une réunion, élément joint à un message joint) : le .msg reste une pièce
 * opaque annoncée en application/vnd.ms-outlook, encodée en base64, et rien n'est lu dedans. */
static void test_capture_macro_element_inclus_repli_msg(void)
{
    const char *s =
        "From: \"Club Robotique\" <robotique@supcom.tn>\r\n"
        "Subject: TR: Convocation\r\n"
        "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\n"
        "Message-ID: <f-repli@supcom.tn>\r\n"
        "X-SupMail-Entetes: synthetiques\r\n"
        "X-SupMail-Capture: 1\r\n"
        "X-SupMail-Type: mail\r\n"
        "X-SupMail-Recu: Thu, 19 Nov 2026 13:05:30 +0000\r\n"
        "MIME-Version: 1.0\r\n"
        "Content-Type: multipart/mixed; boundary=\"" FRONTIERE "\"\r\n"
        "\r\n"
        "--" FRONTIERE "\r\n"
        "Content-Type: multipart/alternative; boundary=\"" FRONTIERE "_alt\"\r\n"
        "\r\n"
        "--" FRONTIERE "_alt\r\n"
        "Content-Type: text/plain; charset=utf-8\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "Vm9pciBsZSBtZXNzYWdlIGNpLWpvaW50Lg0K\r\n"
        "--" FRONTIERE "_alt--\r\n"
        "\r\n"
        "--" FRONTIERE "\r\n"
        "Content-Type: application/vnd.ms-outlook\r\n"
        "Content-Disposition: attachment; filename=\"Convocation.msg\"\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "0M8R4KGxGuE=\r\n"
        "--" FRONTIERE "--\r\n";
    int code;
    Email *e = analyser(s, strlen(s), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e == NULL)
        return;
    VERIFIER(e->texte_inclus == NULL);
    VERIFIER_EGAL_ENTIER(e->nb_pieces, 1);
    if (e->nb_pieces == 1) {
        VERIFIER_EGAL_TEXTE(e->pieces[0].nom, "Convocation.msg");
        VERIFIER_EGAL_TEXTE(e->pieces[0].type_declare, "application/vnd.ms-outlook");
        VERIFIER_EGAL_OCTETS(e->pieces[0].donnees, e->pieces[0].taille,
                             "\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1", (size_t)8);
    }
    VERIFIER_EGAL_ENTIER(e->avertissements, AV_ENTETES_SYNTHETIQUES);
    email_liberer(e);
}

/* Ajoute à s une liste de destinataires construite comme ListeDestinataires : la ligne est pliée
 * après chaque virgule (",\r\n " compté avec l'adresse qui suit), et on s'arrête avant le
 * destinataire qui ferait passer MACRO_DESTINATAIRES_MAX adresses ou MACRO_DESTINATAIRES_OCTETS_MAX
 * octets. Renvoie la longueur de la liste. */
static size_t ajouter_liste(Chaine *s, const char *nom, const char *local)
{
    size_t debut = s->taille, n = 0;
    Chaine entree;
    chaine_init(&entree);
    while (n < MACRO_DESTINATAIRES_MAX) {
        chaine_vider(&entree);
        chaine_printf(&entree, "%s%s <%s.%03zu@etudiants.supcom.tn>", n > 0 ? ",\r\n " : "", nom,
                      local, n);
        if (entree.echec || s->taille - debut + entree.taille > MACRO_DESTINATAIRES_OCTETS_MAX)
            break;
        chaine_ajouter(s, entree.donnees, entree.taille);
        n++;
    }
    chaine_liberer(&entree);
    return s->taille - debut;
}

/* To et Cc reconstruits au plafond de la macro, puis X-SupMail-Destinataires: tronques. Même dans
 * le pire cas (noms d'affichage Exchange de 256 caractères non ASCII, donc mots encodés d'environ
 * 1 Ko, et adresses longues), la valeur dépliée reste sous ENTETES_LIGNE_MAX : l'e-mail est
 * enregistré au lieu de partir en quarantaine. */
static void test_capture_macro_destinataires_plafond(void)
{
    /* 384 « é » : 768 octets UTF-8, 1024 caractères en base64. */
    Chaine nom_long, local_long, s;
    chaine_init(&nom_long);
    chaine_init(&local_long);
    chaine_init(&s);
    chaine_ajouter_texte(&nom_long, "=?UTF-8?B?");
    for (int i = 0; i < 128; i++)
        chaine_ajouter_texte(&nom_long, "w6nDqcOp");
    chaine_ajouter_texte(&nom_long, "?=");
    for (int i = 0; i < 60; i++)
        chaine_ajouter_texte(&local_long, "x");

    chaine_ajouter_texte(&s, "From: \"Scolarite\" <scolarite@supcom.tn>\r\nTo: ");
    size_t lg_to = ajouter_liste(&s, nom_long.donnees, local_long.donnees);
    chaine_ajouter_texte(&s, "\r\nCc: ");
    size_t lg_cc = ajouter_liste(&s, "\"Etudiant\"", "etudiant");
    chaine_ajouter_texte(&s,
        "\r\nSubject: Liste longue\r\n"
        "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\n"
        "Message-ID: <f-liste@supcom.tn>\r\n"
        "X-SupMail-Entetes: synthetiques\r\n"
        "X-SupMail-Destinataires: tronques\r\n"
        "X-SupMail-Capture: 1\r\n"
        "X-SupMail-Type: mail\r\n"
        "X-SupMail-Recu: Thu, 19 Nov 2026 13:05:30 +0000\r\n"
        "MIME-Version: 1.0\r\n"
        "Content-Type: multipart/mixed; boundary=\"" FRONTIERE "\"\r\n"
        "\r\n"
        "--" FRONTIERE "\r\n"
        "Content-Type: multipart/alternative; boundary=\"" FRONTIERE "_alt\"\r\n"
        "\r\n"
        "--" FRONTIERE "_alt\r\n"
        "Content-Type: text/plain; charset=utf-8\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "TGlzdGUgbG9uZ3VlLg0K\r\n"
        "--" FRONTIERE "_alt--\r\n"
        "\r\n"
        "--" FRONTIERE "--\r\n");
    VERIFIER(!s.echec && !nom_long.echec && !local_long.echec);
    /* Jamais au-delà du plafond, même d'un destinataire : la marge sous ENTETES_LIGNE_MAX ne dépend
     * pas de la longueur d'un nom ou d'une adresse. */
    VERIFIER(lg_to > 0 && lg_to <= MACRO_DESTINATAIRES_OCTETS_MAX);
    VERIFIER(lg_cc > 0 && lg_cc <= MACRO_DESTINATAIRES_OCTETS_MAX);
    VERIFIER(MACRO_DESTINATAIRES_OCTETS_MAX < ENTETES_LIGNE_MAX);

    int code;
    Email *e = analyser(s.donnees, s.taille, &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e != NULL) {
        VERIFIER_EGAL_TEXTE(e->de_adresse, "scolarite@supcom.tn");
        VERIFIER_EGAL_TEXTE(e->objet, "Liste longue");
        VERIFIER_EGAL_ENTIER(e->avertissements, AV_ENTETES_SYNTHETIQUES);
        email_liberer(e);
    }
    chaine_liberer(&s);
    chaine_liberer(&local_long);
    chaine_liberer(&nom_long);
}

/* Élément sans date de remise ni d'envoi (brouillon exporté par « Exporter la sélection » :
 * Outlook met l'an 4501 pour « aucune date ») : la macro n'écrit ni Date ni X-SupMail-Recu au lieu
 * d'une date en 4500. L'intake prend alors l'heure courante comme date de réception. */
static void test_capture_macro_sans_date(void)
{
    const char *s =
        "From: \"Etudiant Test\" <etudiant@supcom.tn>\r\n"
        "Subject: Brouillon\r\n"
        "X-SupMail-Entetes: synthetiques\r\n"
        "X-SupMail-Capture: 1\r\n"
        "X-SupMail-Type: mail\r\n"
        "MIME-Version: 1.0\r\n"
        "Content-Type: multipart/mixed; boundary=\"" FRONTIERE "\"\r\n"
        "\r\n"
        "--" FRONTIERE "\r\n"
        "Content-Type: multipart/alternative; boundary=\"" FRONTIERE "_alt\"\r\n"
        "\r\n"
        "--" FRONTIERE "_alt\r\n"
        "Content-Type: text/plain; charset=utf-8\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "QnJvdWlsbG9uIHNhbnMgZGF0ZS4NCg==\r\n"
        "--" FRONTIERE "_alt--\r\n"
        "\r\n"
        "--" FRONTIERE "--\r\n";
    int code;
    Email *e = analyser(s, strlen(s), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e == NULL)
        return;
    VERIFIER_EGAL_ENTIER(e->date_envoi, 0);
    VERIFIER_EGAL_ENTIER(e->date_reception, 0);
    VERIFIER_EGAL_ENTIER(e->avertissements, AV_SANS_MESSAGE_ID | AV_SANS_DATE | AV_ENTETES_SYNTHETIQUES);
    email_liberer(e);
}

/* Contrat d'analyse seulement : le bloc ci-dessous, déjà nettoyé, donne SM_OK. Ce test ne voit
 * pas la règle de NettoyerEntetes (lignes vides ou blanches et bannière « Microsoft Mail Internet
 * Headers Version 2.0 » retirées avant le premier champ, « From : » remis en « From: »,
 * X-SupMail-Recu forgé retiré) : elle est vérifiée sous VBScript par tests/macro/verifier-macro.ps1
 * (cas « en-tetes nettoyes », même sortie que les premières lignes d'ici), lancé à la main sous
 * Windows, pas par make test. La macro ajoute ensuite ses propres lignes, puis le corps. */
static void test_capture_macro_entetes_banniere(void)
{
    const char *s =
        "Received: from mx.supcom.tn (10.0.0.5) by srv.supcom.tn; Thu, 19 Nov 2026\r\n"
        " 13:05:02 +0000\r\n"
        "From: Scolarite SUP'COM <scolarite@supcom.tn>\r\n"
        "To: etudiant@supcom.tn\r\n"
        "Subject: Convocation\r\n"
        "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\n"
        "Message-ID: <f-banniere@supcom.tn>\r\n"
        "X-SupMail-Type-Origine: multipart/mixed; boundary=\"orig\"\r\n"
        "X-SupMail-Capture: 1\r\n"
        "X-SupMail-Type: mail\r\n"
        "X-SupMail-Recu: Thu, 19 Nov 2026 13:05:30 +0000\r\n"
        "MIME-Version: 1.0\r\n"
        "Content-Type: multipart/mixed; boundary=\"" FRONTIERE "\"\r\n"
        "\r\n"
        "--" FRONTIERE "\r\n"
        "Content-Type: multipart/alternative; boundary=\"" FRONTIERE "_alt\"\r\n"
        "\r\n"
        "--" FRONTIERE "_alt\r\n"
        "Content-Type: text/plain; charset=utf-8\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "UsOpdW5pb24gbHVuZGkgw6AgMTBoLCBzYWxsZSBCMTIuDQo=\r\n"
        "--" FRONTIERE "_alt--\r\n"
        "\r\n"
        "--" FRONTIERE "--\r\n";
    int code;
    Email *e = analyser(s, strlen(s), &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (e == NULL)
        return;
    VERIFIER_EGAL_TEXTE(e->de_adresse, "scolarite@supcom.tn");
    VERIFIER_EGAL_TEXTE(e->objet, "Convocation");
    VERIFIER_EGAL_ENTIER(e->date_envoi, 1795093500);
    VERIFIER_EGAL_ENTIER(e->date_reception, 1795093530);
    VERIFIER(e->texte != NULL && strstr(e->texte, "salle B12") != NULL);
    VERIFIER_EGAL_ENTIER(e->avertissements, 0);
    email_liberer(e);
}

void suite_capture_macro(void)
{
    LANCER(test_capture_macro_entetes_banniere);
    LANCER(test_capture_macro_element_inclus);
    LANCER(test_capture_macro_element_inclus_repli_msg);
    LANCER(test_capture_macro_destinataires_plafond);
    LANCER(test_capture_macro_sans_date);
}
