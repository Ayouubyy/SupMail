/* test_traitement.c — traitement d'un fichier du dépôt (enregistrement, doublon, quarantaine, reprise). */
#include "mini_test.h"
#include "outils_test.h"
#include "intake/traitement.h"
#include "storage/stockage.h"
#include "util/arene.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/journal.h"
#include "util/plateforme.h"

#include <stdlib.h>
#include <string.h>

/* Dossier de données neuf, avec sa base ouverte. */
typedef struct {
    char          *dossier;
    char          *bd;
    Stockage      *stockage;
    ContexteIntake ctx;
} Banc;

static void banc_ouvrir(Banc *b, const char *nom)
{
    journal_silencieux(1);
    b->dossier = mt_dossier_temp(nom);
    VERIFIER_EGAL_ENTIER(intake_preparer_dossiers(b->dossier), SM_OK);
    b->bd = pf_joindre(b->dossier, "supmail.db");
    b->stockage = NULL;
    VERIFIER_EGAL_ENTIER(stockage_ouvrir(&b->stockage, b->bd), SM_OK);
    intake_contexte_defaut(&b->ctx, b->dossier, b->stockage);
}

static void banc_fermer(Banc *b)
{
    stockage_fermer(b->stockage);
    free(b->bd);
    free(b->dossier);
}

/* Chemin <dossier>/<sous>/<nom> (à libérer). */
static char *chemin3(const char *dossier, const char *sous, const char *nom)
{
    char *d = pf_joindre(dossier, sous);
    char *r = pf_joindre(d, nom);
    free(d);
    return r;
}

static void deposer_fixture(Banc *b, const char *fixture, const char *nom)
{
    char *src = mt_chemin_fixture(fixture);
    char *dst = chemin3(b->dossier, "depot", nom);
    VERIFIER_EGAL_ENTIER(pf_copier_fichier(src, dst), SM_OK);
    free(src);
    free(dst);
}

static int present(Banc *b, const char *sous, const char *nom)
{
    char *c = chemin3(b->dossier, sous, nom);
    int r = pf_existe(c);
    free(c);
    return r;
}

/* Fiche du dernier e-mail enregistré (dans l'arène a), NULL s'il n'y en a pas. */
static FicheEmail *dernier(Banc *b, Arene *a, size_t *nb_total)
{
    ResumeEmail *r = NULL;
    size_t nb = 0;
    stockage_lister(b->stockage, 100, a, &r, &nb);
    if (nb_total != NULL)
        *nb_total = nb;
    if (nb == 0)
        return NULL;
    FicheEmail *f = NULL;
    stockage_obtenir(b->stockage, r[0].id, a, &f);
    return f;
}

static void ecrire_depot(Banc *b, const char *nom, const char *contenu)
{
    char *c = chemin3(b->dossier, "depot", nom);
    VERIFIER_EGAL_ENTIER(pf_ecrire_fichier(c, contenu, strlen(contenu)), SM_OK);
    free(c);
}

static void test_traitement_enregistre(void)
{
    Banc b;
    banc_ouvrir(&b, "tr_enregistre");
    deposer_fixture(&b, "04-pieces-jointes.eml", "a.eml");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "a.eml"), RES_ENREGISTRE);
    VERIFIER(!present(&b, "depot", "a.eml"));
    Arene *a = arene_creer(0);
    size_t nb = 0;
    FicheEmail *f = dernier(&b, a, &nb);
    VERIFIER_EGAL_ENTIER(nb, 1);
    if (f != NULL) {
        VERIFIER_EGAL_TEXTE(f->statut, "recu");
        VERIFIER_EGAL_ENTIER(f->nb_pieces, 2);
        VERIFIER_EGAL_TEXTE(f->message_id, "f04@supcom.tn");
        VERIFIER_EGAL_TEXTE(f->objet, "Emploi du temps");
        VERIFIER_EGAL_ENTIER(f->empreinte[0] != '\0', 1);
    }
    arene_liberer(a);
    banc_fermer(&b);
}

static void test_traitement_conserver(void)
{
    Banc b;
    banc_ouvrir(&b, "tr_conserver");
    b.ctx.conserver = 1;
    deposer_fixture(&b, "01-texte-simple.eml", "a.eml");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "a.eml"), RES_ENREGISTRE);
    VERIFIER(!present(&b, "depot", "a.eml"));
    VERIFIER(present(&b, "traites", "a.eml"));
    banc_fermer(&b);
}

static void test_traitement_doublon(void)
{
    Banc b;
    banc_ouvrir(&b, "tr_doublon");
    deposer_fixture(&b, "04-pieces-jointes.eml", "a.eml");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "a.eml"), RES_ENREGISTRE);
    deposer_fixture(&b, "04-pieces-jointes.eml", "b.eml");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "b.eml"), RES_DOUBLON);
    VERIFIER(!present(&b, "depot", "b.eml"));
    Arene *a = arene_creer(0);
    size_t nb = 0;
    dernier(&b, a, &nb);
    VERIFIER_EGAL_ENTIER(nb, 1);
    arene_liberer(a);
    banc_fermer(&b);
}

static void test_traitement_macro_puis_owa(void)
{
    Banc b;
    banc_ouvrir(&b, "tr_macro_owa");
    deposer_fixture(&b, "07-capture-macro-mail.eml", "a.eml");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "a.eml"), RES_ENREGISTRE);
    deposer_fixture(&b, "16-owa-meme-message.eml", "b.eml");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "b.eml"), RES_DOUBLON);
    banc_fermer(&b);
}

static void test_traitement_trop_gros(void)
{
    Banc b;
    banc_ouvrir(&b, "tr_trop_gros");
    b.ctx.taille_max = 100;
    deposer_fixture(&b, "04-pieces-jointes.eml", "a.eml");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "a.eml"), RES_QUARANTAINE);
    VERIFIER(!present(&b, "depot", "a.eml"));
    VERIFIER(present(&b, "quarantaine", "a.eml"));
    Arene *a = arene_creer(0);
    FicheEmail *f = dernier(&b, a, NULL);
    VERIFIER(f != NULL);
    if (f != NULL) {
        VERIFIER_EGAL_TEXTE(f->statut, "quarantaine");
        VERIFIER_EGAL_ENTIER(f->nb_alertes, 1);
        if (f->nb_alertes == 1) {
            VERIFIER_EGAL_TEXTE(f->alertes[0].couche, "intake");
            VERIFIER_EGAL_TEXTE(f->alertes[0].regle, "taille_email");
            VERIFIER_EGAL_TEXTE(f->alertes[0].gravite, "moyenne");
        }
    }
    arene_liberer(a);
    banc_fermer(&b);
}

static void test_traitement_mal_forme(void)
{
    Banc b;
    banc_ouvrir(&b, "tr_mal_forme");
    deposer_fixture(&b, "13-pas-d-entetes.eml", "a.eml");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "a.eml"), RES_QUARANTAINE);
    VERIFIER(present(&b, "quarantaine", "a.eml"));
    Arene *a = arene_creer(0);
    FicheEmail *f = dernier(&b, a, NULL);
    if (f != NULL && f->nb_alertes == 1)
        VERIFIER_EGAL_TEXTE(f->alertes[0].regle, "eml_mal_forme");
    else
        VERIFIER(0 && "alerte eml_mal_forme absente");
    arene_liberer(a);
    banc_fermer(&b);
}

static void test_traitement_trop_profond(void)
{
    Banc b;
    banc_ouvrir(&b, "tr_trop_profond");
    Chaine c;
    chaine_init(&c);
    mt_message_imbrique(11, &c);
    char *chemin = chemin3(b.dossier, "depot", "a.eml");
    pf_ecrire_fichier(chemin, c.donnees, c.taille);
    free(chemin);
    chaine_liberer(&c);
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "a.eml"), RES_QUARANTAINE);
    Arene *a = arene_creer(0);
    FicheEmail *f = dernier(&b, a, NULL);
    if (f != NULL) {
        VERIFIER_EGAL_TEXTE(f->objet, "Imbrique");
        VERIFIER_EGAL_TEXTE(f->statut, "quarantaine");
        if (f->nb_alertes == 1) {
            VERIFIER_EGAL_TEXTE(f->alertes[0].regle, "mime_trop_profond");
            VERIFIER_EGAL_TEXTE(f->alertes[0].gravite, "haute");
        }
    }
    VERIFIER(f != NULL && f->nb_alertes == 1);
    arene_liberer(a);
    banc_fermer(&b);
}

static void test_traitement_bd_verrouillee(void)
{
    Banc b;
    banc_ouvrir(&b, "tr_bd_verrou");
    stockage_definir_delai_attente(b.stockage, 50);
    deposer_fixture(&b, "01-texte-simple.eml", "a.eml");
    sqlite3 *autre = mt_bd_verrouiller(b.bd);
    VERIFIER(autre != NULL);
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "a.eml"), RES_REESSAYER);
    VERIFIER(present(&b, "depot", "a.eml"));
    mt_bd_liberer(autre);
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "a.eml"), RES_ENREGISTRE);
    VERIFIER(!present(&b, "depot", "a.eml"));
    banc_fermer(&b);
}

static void test_traitement_extrait_et_date(void)
{
    Banc b;
    banc_ouvrir(&b, "tr_extrait");
    deposer_fixture(&b, "06-image-en-ligne.eml", "a.eml");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "a.eml"), RES_ENREGISTRE);
    Arene *a = arene_creer(0);
    FicheEmail *f = dernier(&b, a, NULL);
    if (f != NULL) {
        VERIFIER(f->extrait[0] != '\0');
        VERIFIER(strchr(f->extrait, '<') == NULL);
    }
    /* Sans X-SupMail-Recu ni Received:, la date de réception est celle de l'en-tête Date
     * (19 nov. 2026 13:05:00 UTC), plus « maintenant » (revue : historique importé). */
    deposer_fixture(&b, "01-texte-simple.eml", "b.eml");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "b.eml"), RES_ENREGISTRE);
    f = dernier(&b, a, NULL);
    if (f != NULL)
        VERIFIER_EGAL_ENTIER(f->date_reception, 1795093500);
    arene_liberer(a);
    banc_fermer(&b);
}

/* Revue : un historique importé garde sa vraie date de réception. Ordre : X-SupMail-Recu (fichier de
 * la macro), puis le Received: le plus haut (posé par le serveur du destinataire), puis Date, puis
 * maintenant. Une date dans le futur (horloge fausse, en-tête forgé) est ramenée à maintenant. */
static void test_traitement_date_reception(void)
{
    Banc b;
    banc_ouvrir(&b, "tr_date_reception");
    Arene *a = arene_creer(0);

    deposer_fixture(&b, "07-capture-macro-mail.eml", "a.eml");     /* X-SupMail-Recu 13:05:30 */
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "a.eml"), RES_ENREGISTRE);
    FicheEmail *f = dernier(&b, a, NULL);
    VERIFIER(f != NULL && f->date_reception == 1795093530);

    ecrire_depot(&b, "b.eml", "Received: from x by y; Thu, 19 Nov 2026 13:05:09 +0000\r\n"
                              "Received: from w by x; Thu, 19 Nov 2026 13:05:01 +0000\r\n"
                              "From: a@supcom.tn\r\nMessage-ID: <b@x>\r\n"
                              "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\n\r\nb");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "b.eml"), RES_ENREGISTRE);
    f = dernier(&b, a, NULL);
    VERIFIER(f != NULL && f->date_reception == 1795093509);

    ecrire_depot(&b, "c.eml", "Received: illisible\r\nFrom: a@supcom.tn\r\nMessage-ID: <c@x>\r\n"
                              "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\n\r\nc");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "c.eml"), RES_ENREGISTRE);
    f = dernier(&b, a, NULL);
    VERIFIER(f != NULL && f->date_reception == 1795093500);

    ecrire_depot(&b, "d.eml", "From: a@supcom.tn\r\nMessage-ID: <d@x>\r\n"
                              "Date: Thu, 19 Nov 2099 13:05:00 +0000\r\n\r\nd");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "d.eml"), RES_ENREGISTRE);
    f = dernier(&b, a, NULL);
    VERIFIER(f != NULL && pf_maintenant() - f->date_reception >= 0 && pf_maintenant() - f->date_reception <= 5);

    ecrire_depot(&b, "e.eml", "From: a@supcom.tn\r\nMessage-ID: <e@x>\r\n\r\ne");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "e.eml"), RES_ENREGISTRE);
    f = dernier(&b, a, NULL);
    VERIFIER(f != NULL && pf_maintenant() - f->date_reception >= 0 && pf_maintenant() - f->date_reception <= 5);

    arene_liberer(a);
    banc_fermer(&b);
}

/* Revue finale n°2 : deux e-mails sans Message-ID, mêmes en-têtes, corps différents → deux lignes. */
static void test_traitement_sans_message_id_distincts(void)
{
    Banc b;
    banc_ouvrir(&b, "tr_sans_id");
    ecrire_depot(&b, "a.eml", "From: scolarite@supcom.tn\r\nSubject: Rappel\r\n"
                              "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\n\r\nExamen lundi");
    ecrire_depot(&b, "b.eml", "From: scolarite@supcom.tn\r\nSubject: Rappel\r\n"
                              "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\n\r\nExamen annul\xC3\xA9");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "a.eml"), RES_ENREGISTRE);
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "b.eml"), RES_ENREGISTRE);
    Arene *a = arene_creer(0);
    size_t nb = 0;
    dernier(&b, a, &nb);
    VERIFIER_EGAL_ENTIER(nb, 2);
    arene_liberer(a);
    banc_fermer(&b);
}

/* Revue finale n°6 : un fichier en lecture seule (copié avec son attribut) est bien retiré après traitement. */
static void test_traitement_fichier_lecture_seule(void)
{
    Banc b;
    banc_ouvrir(&b, "tr_lecture_seule");
    deposer_fixture(&b, "04-pieces-jointes.eml", "a.eml");
    char *c = chemin3(b.dossier, "depot", "a.eml");
    VERIFIER_EGAL_ENTIER(mt_lecture_seule(c), 0);
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "a.eml"), RES_ENREGISTRE);
    VERIFIER(!present(&b, "depot", "a.eml"));
    free(c);
    banc_fermer(&b);
}

/* Revue finale n°6 : un doublon qu'on ne peut pas supprimer (fichier ouvert ailleurs) passe par la
 * reprise progressive au lieu d'être relu à chaque passe. Le blocage n'existe que sous Windows. */
static void test_traitement_doublon_non_supprimable(void)
{
#if defined(_WIN32)
    Banc b;
    banc_ouvrir(&b, "tr_doublon_bloque");
    deposer_fixture(&b, "04-pieces-jointes.eml", "a.eml");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "a.eml"), RES_ENREGISTRE);
    deposer_fixture(&b, "04-pieces-jointes.eml", "b.eml");
    char *c = chemin3(b.dossier, "depot", "b.eml");
    void *bloc = mt_bloquer_suppression(c);
    VERIFIER(bloc != NULL);
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "b.eml"), RES_REESSAYER);
    VERIFIER(present(&b, "depot", "b.eml"));
    mt_debloquer(bloc);
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "b.eml"), RES_DOUBLON);
    VERIFIER(!present(&b, "depot", "b.eml"));
    free(c);
    banc_fermer(&b);
#endif
}

/* Revue : supmail.log doit rester lisible dans PowerShell 5.1 et cmd, qui ne lisent pas l'UTF-8
 * sans BOM : les lignes du journal sont en ASCII (« -> » et non « → »). */
static void test_traitement_journal_ascii(void)
{
    Banc b;
    banc_ouvrir(&b, "tr_journal");
    char *log = pf_joindre(b.dossier, "supmail.log");
    VERIFIER_EGAL_ENTIER(journal_ouvrir(log), SM_OK);
    deposer_fixture(&b, "01-texte-simple.eml", "a.eml");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "a.eml"), RES_ENREGISTRE);
    deposer_fixture(&b, "01-texte-simple.eml", "b.eml");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "b.eml"), RES_DOUBLON);
    deposer_fixture(&b, "13-pas-d-entetes.eml", "c.eml");
    VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "c.eml"), RES_QUARANTAINE);
    journal_fermer();

    unsigned char *o = NULL;
    size_t n = 0;
    VERIFIER_EGAL_ENTIER(pf_lire_fichier(log, 1 << 20, &o, &n), SM_OK);
    size_t non_ascii = 0;
    for (size_t i = 0; i < n; i++)
        non_ascii += o[i] >= 0x80;
    VERIFIER_EGAL_ENTIER(non_ascii, 0);
    VERIFIER(o != NULL && strstr((const char *)o, " a.eml -> enregistre\n") != NULL);
    VERIFIER(o != NULL && strstr((const char *)o, " b.eml -> doublon\n") != NULL);
    VERIFIER(o != NULL && strstr((const char *)o, " c.eml -> quarantaine (eml_mal_forme)\n") != NULL);
    free(o);
    free(log);
    banc_fermer(&b);
}

void suite_traitement(void)
{
    LANCER(test_traitement_journal_ascii);
    LANCER(test_traitement_sans_message_id_distincts);
    LANCER(test_traitement_fichier_lecture_seule);
    LANCER(test_traitement_doublon_non_supprimable);
    LANCER(test_traitement_enregistre);
    LANCER(test_traitement_conserver);
    LANCER(test_traitement_doublon);
    LANCER(test_traitement_macro_puis_owa);
    LANCER(test_traitement_trop_gros);
    LANCER(test_traitement_mal_forme);
    LANCER(test_traitement_trop_profond);
    LANCER(test_traitement_bd_verrouillee);
    LANCER(test_traitement_extrait_et_date);
    LANCER(test_traitement_date_reception);
}
