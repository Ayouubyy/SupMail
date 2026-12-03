/* test_quarantaine.c — copie nettoyée d'un e-mail mis en quarantaine (§9). */
#include "mini_test.h"
#include "outils_courriel.h"
#include "outils_test.h"
#include "intake/quarantaine.h"
#include "mime/email.h"
#include "security/securite.h"
#include "util/arene.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/plateforme.h"
#include "util/sha256.h"

#include <stdlib.h>
#include <string.h>

static const char PDF[] = "%PDF-1.4\n1 0 obj << >> endobj\ntrailer << >>\n%%EOF\n";
static const char EXE[] = "MZ\x90\x00\x03\x00\x00\x00\x04\x00\x00\x00\xFF\xFF\x00\x00 programme";
static const unsigned char PNG[] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n', 0, 0, 0, 13, 'I',
                                     'H', 'D', 'R', 0, 0, 0, 1, 0, 0, 0, 1, 8, 6, 0, 0, 0 };

/* L'original analysé, son rapport et la copie relue. */
typedef struct {
    Email          *e;
    Arene          *a;
    RapportSecurite r;
    Chaine          copie;
    Email          *relu;
} Banc;

static void banc_ouvrir(Banc *b, const char *brut, size_t n)
{
    memset(b, 0, sizeof *b);
    chaine_init(&b->copie);
    b->a = arene_creer(0);
    VERIFIER_EGAL_ENTIER(mime_analyser((const unsigned char *)brut, n, &b->e), SM_OK);
    if (b->e == NULL)
        return;
    VERIFIER_EGAL_ENTIER(securite_analyser(b->a, b->e, NULL, &b->r), SM_OK);
    VERIFIER_EGAL_ENTIER(quarantaine_copie(b->e, &b->r, &b->copie), SM_OK);
    VERIFIER_EGAL_ENTIER(mime_analyser((const unsigned char *)b->copie.donnees, b->copie.taille,
                                       &b->relu), SM_OK);
}

static void banc_fermer(Banc *b)
{
    email_liberer(b->relu);
    chaine_liberer(&b->copie);
    securite_liberer(&b->r);
    email_liberer(b->e);
    arene_liberer(b->a);
}

static const PieceJointe *piece(const Email *e, const char *nom)
{
    for (size_t i = 0; e != NULL && i < e->nb_pieces; i++)
        if (strcmp(e->pieces[i].nom, nom) == 0)
            return &e->pieces[i];
    return NULL;
}

static int contient(const void *d, size_t n, const void *motif, size_t m)
{
    const unsigned char *p = d;
    for (size_t i = 0; d != NULL && m <= n && i <= n - m; i++)
        if (memcmp(p + i, motif, m) == 0)
            return 1;
    return 0;
}

/* En-têtes d'origine, corps texte et HTML, pièces saines gardées ; la pièce bloquée est remplacée
 * par une note (nom, taille, SHA-256, raison) et ses octets ne sont plus nulle part. */
static void test_quarantaine_copie_nettoyee(void)
{
    MtPiece p[3] = {
        { "emploi.pdf", "application/pdf", PDF, sizeof PDF - 1 },
        { "devoir.pdf.exe", "application/octet-stream", EXE, sizeof EXE - 1 },
        { "logo.png", "image/png", PNG, sizeof PNG },
    };
    Chaine brut;
    chaine_init(&brut);
    VERIFIER_EGAL_ENTIER(mt_courriel(&brut, MT_ENTETES_SCOLARITE "X-Divers: garde\r\n",
                                     "Bonjour, voici le devoir.", "<p>Bonjour, voici le devoir.</p>",
                                     p, 3), 0);
    Banc b;
    banc_ouvrir(&b, brut.donnees, brut.taille);
    VERIFIER_EGAL_TEXTE(b.r.statut, "quarantaine");
    VERIFIER(b.relu != NULL);
    if (b.relu != NULL) {
        VERIFIER_EGAL_TEXTE(entetes_trouver(&b.relu->entetes, "Subject"), "Essai");
        VERIFIER_EGAL_TEXTE(entetes_trouver(&b.relu->entetes, "Message-ID"), "<essai@supcom.tn>");
        VERIFIER_EGAL_TEXTE(entetes_trouver(&b.relu->entetes, "X-Divers"), "garde");
        VERIFIER_EGAL_TEXTE(entetes_trouver(&b.relu->entetes, "Date"), "Tue, 01 Dec 2026 10:00:00 +0100");
        VERIFIER(entetes_trouver(&b.relu->entetes, "X-SupMail-Quarantaine") != NULL);
        VERIFIER_EGAL_TEXTE(b.relu->de_adresse, "scolarite@supcom.tn");
        VERIFIER_EGAL_TEXTE(b.relu->texte, b.e->texte);
        VERIFIER_EGAL_TEXTE(b.relu->html, b.e->html);
        const PieceJointe *pdf = piece(b.relu, "emploi.pdf");
        VERIFIER(pdf != NULL);
        if (pdf != NULL)
            VERIFIER_EGAL_OCTETS(pdf->donnees, pdf->taille, PDF, sizeof PDF - 1);
        const PieceJointe *png = piece(b.relu, "logo.png");
        VERIFIER(png != NULL && strcmp(png->type_declare, "image/png") == 0);
        VERIFIER(piece(b.relu, "devoir.pdf.exe") == NULL);
        const PieceJointe *note = piece(b.relu, "devoir.pdf.exe.supmail-retiree.txt");
        VERIFIER(note != NULL);
        if (note != NULL) {
            char hex[65];
            sha256_hex(EXE, sizeof EXE - 1, hex);
            VERIFIER(contient(note->donnees, note->taille, hex, 64));
            VERIFIER(contient(note->donnees, note->taille, "double extension", 16));
            VERIFIER(contient(note->donnees, note->taille, "devoir.pdf.exe", 14));
        }
        for (size_t i = 0; i < b.relu->nb_pieces; i++)
            VERIFIER(!contient(b.relu->pieces[i].donnees, b.relu->pieces[i].taille, "programme", 9));
        VERIFIER_EGAL_ENTIER(b.relu->nb_pieces, 3);
    }
    VERIFIER(!contient(b.copie.donnees, b.copie.taille, "programme", 9));
    /* La copie, relue par le pare-feu, ne contient plus rien qui la bloque. */
    if (b.relu != NULL) {
        RapportSecurite r2;
        Arene *a2 = arene_creer(0);
        VERIFIER_EGAL_ENTIER(securite_analyser(a2, b.relu, NULL, &r2), SM_OK);
        for (size_t i = 0; i < r2.alertes.nb; i++)
            VERIFIER(strcmp(r2.alertes.liste[i].couche, "pj") != 0);
        securite_liberer(&r2);
        arene_liberer(a2);
    }
    banc_fermer(&b);
    chaine_liberer(&brut);
}

/* Un message transféré qui porte une pièce bloquée est retiré en entier : ses pièces ne sont pas
 * réécrites à part (elles voyagent dans leur message). */
static void test_quarantaine_message_transfere(void)
{
    Chaine fwd;
    chaine_init(&fwd);
    MtPiece dedans[2] = {
        { "devoir.pdf.exe", "application/octet-stream", EXE, sizeof EXE - 1 },
        { "sujet.pdf", "application/pdf", PDF, sizeof PDF - 1 },
    };
    VERIFIER_EGAL_ENTIER(mt_courriel(&fwd, "From: a@supcom.tn\r\nSubject: Devoir\r\n"
                                           "Date: Mon, 30 Nov 2026 09:00:00 +0100\r\n",
                                     "Le devoir.", NULL, dedans, 2), 0);
    Chaine sain;
    chaine_init(&sain);
    VERIFIER_EGAL_ENTIER(mt_courriel(&sain, "From: b@supcom.tn\r\nSubject: Info\r\n"
                                            "Date: Mon, 30 Nov 2026 09:00:00 +0100\r\n",
                                     "Rien de grave.", NULL, dedans + 1, 1), 0);
    /* Épilogue qui serait lu comme une frontière si la copie prenait celle-ci. */
    chaine_ajouter_texte(&sain, "--=_SupMail_quarantaine_0\r\n");
    MtPiece p[2] = {
        { "devoir.eml", "message/rfc822", fwd.donnees, fwd.taille },
        { "info.eml", "message/rfc822", sain.donnees, sain.taille },
    };
    Chaine brut;
    chaine_init(&brut);
    VERIFIER_EGAL_ENTIER(mt_courriel(&brut, MT_ENTETES_SCOLARITE, "Transferts.", NULL, p, 2), 0);
    Banc b;
    banc_ouvrir(&b, brut.donnees, brut.taille);
    if (b.relu != NULL) {
        VERIFIER(piece(b.relu, "devoir.eml") == NULL);
        VERIFIER(piece(b.relu, "devoir.eml/devoir.pdf.exe") == NULL);
        VERIFIER(piece(b.relu, "devoir.eml/sujet.pdf") == NULL);
        VERIFIER(piece(b.relu, "devoir.eml.supmail-retiree.txt") != NULL);
        /* Le message sain est gardé tel quel, et relu avec sa pièce, malgré la frontière qu'il
         * contient. */
        const PieceJointe *info = piece(b.relu, "info.eml");
        VERIFIER(info != NULL);
        if (info != NULL)
            VERIFIER_EGAL_OCTETS(info->donnees, info->taille, piece(b.e, "info.eml")->donnees,
                                 piece(b.e, "info.eml")->taille);
        VERIFIER(piece(b.relu, "info.eml/sujet.pdf") != NULL);
        VERIFIER_EGAL_ENTIER(b.relu->nb_pieces, 3);
    }
    VERIFIER(!contient(b.copie.donnees, b.copie.taille, "programme", 9));
    banc_fermer(&b);
    chaine_liberer(&brut);
    chaine_liberer(&sain);
    chaine_liberer(&fwd);
}

/* Rien de ce qui vient de l'e-mail ne peut casser la structure de la copie : un nom de pièce avec
 * fin de ligne, un type ou un Content-ID farfelus ; un objet très long est replié. */
static void test_quarantaine_entetes_surs(void)
{
    Chaine objet;
    chaine_init(&objet);
    chaine_ajouter_texte(&objet, "Subject:");
    for (int i = 0; i < 600; i++)
        chaine_ajouter_texte(&objet, " mot");
    chaine_ajouter_texte(&objet, "\r\n");
    Chaine brut;
    chaine_init(&brut);
    chaine_ajouter_texte(&brut, "From: scolarite@supcom.tn\r\nDate: Tue, 01 Dec 2026 10:00:00 +0100\r\n");
    chaine_ajouter(&brut, objet.donnees, objet.taille);
    chaine_ajouter_texte(&brut,
        "MIME-Version: 1.0\r\nContent-Type: multipart/mixed; boundary=\"b\"\r\n\r\n"
        "--b\r\nContent-Type: text/plain\r\n\r\nBonjour.\r\n"
        "--b\r\nContent-Type: application/pdf\r\n"
        "Content-Disposition: attachment; filename=\"=?utf-8?Q?a=0D=0AX-Pirate:_1.pdf?=\"\r\n\r\n"
        "%PDF-1.4\r\n"
        "--b\r\nContent-Type: image/png\"; x=\"y\r\nContent-ID: <a b\"c@x>\r\n"
        "Content-Disposition: inline; filename=\"i.png\"\r\n\r\nPNG\r\n"
        "--b--\r\n");
    Banc b;
    banc_ouvrir(&b, brut.donnees, brut.taille);
    if (b.relu != NULL) {
        VERIFIER(entetes_trouver(&b.relu->entetes, "X-Pirate") == NULL);
        VERIFIER_EGAL_TEXTE(b.relu->objet, b.e->objet);
        VERIFIER_EGAL_ENTIER(b.relu->nb_pieces, 2);
        if (b.relu->nb_pieces == 2 && b.e->nb_pieces == 2) {
            VERIFIER_EGAL_TEXTE(b.relu->pieces[0].nom, b.e->pieces[0].nom);
            VERIFIER(strchr(b.relu->pieces[1].type_declare, '"') == NULL);
            VERIFIER(b.relu->pieces[1].content_id == NULL
                     || strchr(b.relu->pieces[1].content_id, '"') == NULL);
        }
    }
    /* Aucune ligne de la copie ne dépasse 998 octets. */
    size_t debut = 0;
    for (size_t i = 0; i < b.copie.taille; i++)
        if (b.copie.donnees[i] == '\n') {
            VERIFIER(i - debut <= 999);
            debut = i + 1;
        }
    banc_fermer(&b);
    chaine_liberer(&brut);
    chaine_liberer(&objet);
}

/* Copie d'un fichier importé : la marque d'import est gardée en tête (ses en-têtes X-SupMail-*
 * ne deviennent pas crédibles si la copie revient dans depot/). */
static void test_quarantaine_import(void)
{
    Chaine brut;
    chaine_init(&brut);
    chaine_ajouter_texte(&brut, MIME_MARQUE_IMPORT "From: x@supc0m.tn\r\n"
                                "Date: Tue, 01 Dec 2026 10:00:00 +0100\r\n"
                                "X-SupMail-Recu: Tue, 01 Dec 2026 10:00:00 +0100\r\n"
                                "Subject: Import\r\n\r\nBonjour.\r\n");
    Banc b;
    banc_ouvrir(&b, brut.donnees, brut.taille);
    VERIFIER_EGAL_TEXTE(b.r.statut, "quarantaine");
    VERIFIER(b.copie.taille > strlen(MIME_MARQUE_IMPORT)
             && memcmp(b.copie.donnees, MIME_MARQUE_IMPORT, strlen(MIME_MARQUE_IMPORT)) == 0);
    if (b.relu != NULL) {
        VERIFIER_EGAL_ENTIER(b.relu->importe, 1);
        VERIFIER_EGAL_TEXTE(b.relu->texte, b.e->texte);
    }
    banc_fermer(&b);
    chaine_liberer(&brut);
}

/* quarantaine_ecrire écrit la copie dans un fichier (créé ou remplacé). */
static void test_quarantaine_ecrire(void)
{
    MtPiece p[1] = { { "devoir.pdf.exe", "application/octet-stream", EXE, sizeof EXE - 1 } };
    Chaine brut;
    chaine_init(&brut);
    VERIFIER_EGAL_ENTIER(mt_courriel(&brut, MT_ENTETES_SCOLARITE, "Bonjour.", NULL, p, 1), 0);
    Banc b;
    banc_ouvrir(&b, brut.donnees, brut.taille);
    char *d = mt_dossier_temp("quarantaine_ecrire");
    char *chemin = pf_joindre(d, "copie.eml");
    VERIFIER_EGAL_ENTIER(pf_ecrire_fichier(chemin, "ancien", 6), SM_OK);
    VERIFIER_EGAL_ENTIER(quarantaine_ecrire(chemin, b.e, &b.r), SM_OK);
    unsigned char *lu = NULL;
    size_t n = 0;
    VERIFIER_EGAL_ENTIER(pf_lire_fichier(chemin, 1u << 20, &lu, &n), SM_OK);
    VERIFIER_EGAL_OCTETS(lu, n, b.copie.donnees, b.copie.taille);
    free(lu);
    VERIFIER_EGAL_ENTIER(quarantaine_copie(NULL, &b.r, &b.copie), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(quarantaine_copie(b.e, NULL, &b.copie), SM_ERR_ARGUMENT);
    free(chemin);
    free(d);
    banc_fermer(&b);
    chaine_liberer(&brut);
}

void suite_quarantaine(void)
{
    LANCER(test_quarantaine_copie_nettoyee);
    LANCER(test_quarantaine_message_transfere);
    LANCER(test_quarantaine_entetes_surs);
    LANCER(test_quarantaine_import);
    LANCER(test_quarantaine_ecrire);
}
