/* test_stockage.c — stockage SQLite (schéma v1). */
#include "mini_test.h"
#include "outils_test.h"
#include "sqlite3.h"
#include "storage/stockage.h"
#include "util/arene.h"
#include "util/erreurs.h"
#include "util/plateforme.h"

#include <stdlib.h>
#include <string.h>

static const PieceJointe PIECES[2] = {
    { "emploi.pdf", "application/pdf", NULL, 0, (const unsigned char *)"%PDF", 4 },
    { "logo.png", "image/png", "logo1", 1, (const unsigned char *)"PNG", 3 },
};
static const Alerte ALERTE = { "intake", "eml_mal_forme", "moyenne", "code=2" };

static EnregistrementEmail exemple(const char *message_id, const char *empreinte)
{
    EnregistrementEmail e;
    memset(&e, 0, sizeof e);
    e.message_id = message_id;
    e.empreinte = empreinte;
    e.expediteur = "scolarite@supcom.tn";
    e.expediteur_nom = "Scolarit\xC3\xA9";
    e.domaine = "supcom.tn";
    e.objet = "Changement de salle";
    e.extrait = "Bonjour, salle B12.";
    e.statut = "recu";
    e.date_envoi = 1795093500;
    e.date_reception = 1795093530;
    e.avertissements = 3;
    e.pieces = PIECES;
    e.nb_pieces = 2;
    return e;
}

/* Ouvre une base neuve dans un dossier temporaire ; *chemin reçoit son chemin (à libérer). */
static Stockage *ouvrir_neuf(const char *nom, char **chemin)
{
    char *d = mt_dossier_temp(nom);
    *chemin = pf_joindre(d, "supmail.db");
    free(d);
    Stockage *s = NULL;
    VERIFIER_EGAL_ENTIER(stockage_ouvrir(&s, *chemin), SM_OK);
    return s;
}

static long long compter(const char *chemin, const char *sql)
{
    sqlite3 *bd = NULL;
    long long n = -1;
    if (sqlite3_open(chemin, &bd) == SQLITE_OK) {
        sqlite3_stmt *st = NULL;
        if (sqlite3_prepare_v2(bd, sql, -1, &st, NULL) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW)
            n = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    sqlite3_close(bd);
    return n;
}

static void test_stockage_schema(void)
{
    char *chemin;
    Stockage *s = ouvrir_neuf("bd_schema", &chemin);
    stockage_fermer(s);
    VERIFIER_EGAL_ENTIER(compter(chemin, "PRAGMA user_version"), 1);
    VERIFIER_EGAL_ENTIER(compter(chemin, "SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND "
                                         "name IN ('emails','pieces_jointes','alertes_securite')"), 3);
    free(chemin);
}

static void test_stockage_aller_retour(void)
{
    char *chemin;
    Stockage *s = ouvrir_neuf("bd_aller_retour", &chemin);
    EnregistrementEmail e = exemple("f01@supcom.tn", "aaaa");
    int64_t id = 0;
    VERIFIER_EGAL_ENTIER(stockage_enregistrer(s, &e, &ALERTE, 1, &id), SM_OK);
    VERIFIER(id > 0);

    Arene *a = arene_creer(0);
    FicheEmail *f = NULL;
    VERIFIER_EGAL_ENTIER(stockage_obtenir(s, id, a, &f), SM_OK);
    if (f != NULL) {
        VERIFIER_EGAL_ENTIER(f->id, id);
        VERIFIER_EGAL_TEXTE(f->message_id, "f01@supcom.tn");
        VERIFIER_EGAL_TEXTE(f->empreinte, "aaaa");
        VERIFIER_EGAL_TEXTE(f->expediteur, "scolarite@supcom.tn");
        VERIFIER_EGAL_TEXTE(f->expediteur_nom, "Scolarit\xC3\xA9");
        VERIFIER_EGAL_TEXTE(f->domaine, "supcom.tn");
        VERIFIER_EGAL_TEXTE(f->objet, "Changement de salle");
        VERIFIER_EGAL_TEXTE(f->extrait, "Bonjour, salle B12.");
        VERIFIER_EGAL_TEXTE(f->statut, "recu");
        VERIFIER_EGAL_ENTIER(f->date_envoi, 1795093500);
        VERIFIER_EGAL_ENTIER(f->date_reception, 1795093530);
        VERIFIER_EGAL_ENTIER(f->avertissements, 3);
        VERIFIER(f->cree_le > 1700000000);
        VERIFIER_EGAL_ENTIER(f->nb_pieces, 2);
        if (f->nb_pieces == 2) {
            VERIFIER_EGAL_TEXTE(f->pieces[0].nom, "emploi.pdf");
            VERIFIER_EGAL_TEXTE(f->pieces[0].type_declare, "application/pdf");
            VERIFIER_EGAL_ENTIER(f->pieces[0].taille, 4);
            VERIFIER_EGAL_TEXTE(f->pieces[0].verdict, "non_analyse");
            VERIFIER_EGAL_TEXTE(f->pieces[1].nom, "logo.png");
        }
        VERIFIER_EGAL_ENTIER(f->nb_alertes, 1);
        if (f->nb_alertes == 1) {
            VERIFIER_EGAL_TEXTE(f->alertes[0].couche, "intake");
            VERIFIER_EGAL_TEXTE(f->alertes[0].regle, "eml_mal_forme");
            VERIFIER_EGAL_TEXTE(f->alertes[0].gravite, "moyenne");
            VERIFIER_EGAL_TEXTE(f->alertes[0].detail, "code=2");
        }
    }
    arene_liberer(a);
    stockage_fermer(s);
    free(chemin);
}

static void test_stockage_existe_et_doublon(void)
{
    char *chemin;
    Stockage *s = ouvrir_neuf("bd_doublon", &chemin);
    EnregistrementEmail e = exemple("f01@supcom.tn", "aaaa");
    int64_t id;
    int existe = -1;
    VERIFIER_EGAL_ENTIER(stockage_existe(s, "f01@supcom.tn", "aaaa", &existe), SM_OK);
    VERIFIER_EGAL_ENTIER(existe, 0);
    VERIFIER_EGAL_ENTIER(stockage_enregistrer(s, &e, NULL, 0, &id), SM_OK);
    stockage_existe(s, "f01@supcom.tn", "aaaa", &existe);
    VERIFIER_EGAL_ENTIER(existe, 1);
    stockage_existe(s, "f01@supcom.tn", "bbbb", &existe);
    VERIFIER_EGAL_ENTIER(existe, 0);
    VERIFIER_EGAL_ENTIER(stockage_enregistrer(s, &e, NULL, 0, &id), SM_ERR_DOUBLON);
    stockage_fermer(s);
    VERIFIER_EGAL_ENTIER(compter(chemin, "SELECT COUNT(*) FROM emails"), 1);
    VERIFIER_EGAL_ENTIER(compter(chemin, "SELECT COUNT(*) FROM pieces_jointes"), 2);
    free(chemin);
}

static void test_stockage_message_id_vide(void)
{
    char *chemin;
    Stockage *s = ouvrir_neuf("bd_sans_id", &chemin);
    EnregistrementEmail e1 = exemple(NULL, "aaaa");
    EnregistrementEmail e2 = exemple(NULL, "bbbb");
    int64_t id;
    VERIFIER_EGAL_ENTIER(stockage_enregistrer(s, &e1, NULL, 0, &id), SM_OK);
    VERIFIER_EGAL_ENTIER(stockage_enregistrer(s, &e2, NULL, 0, &id), SM_OK);
    VERIFIER_EGAL_ENTIER(stockage_enregistrer(s, &e1, NULL, 0, &id), SM_ERR_DOUBLON);
    int existe = 0;
    stockage_existe(s, NULL, "aaaa", &existe);
    VERIFIER_EGAL_ENTIER(existe, 1);
    stockage_fermer(s);
    VERIFIER_EGAL_ENTIER(compter(chemin, "SELECT COUNT(*) FROM emails WHERE message_id = ''"), 2);
    free(chemin);
}

static void test_stockage_lister_ordre(void)
{
    char *chemin;
    Stockage *s = ouvrir_neuf("bd_lister", &chemin);
    EnregistrementEmail e = exemple("a@x", "1");
    int64_t id;
    stockage_enregistrer(s, &e, NULL, 0, &id);
    e = exemple("b@x", "2");
    e.nb_pieces = 0;
    stockage_enregistrer(s, &e, NULL, 0, &id);
    e = exemple("c@x", "3");
    e.nb_pieces = 1;
    e.statut = "quarantaine";
    stockage_enregistrer(s, &e, NULL, 0, &id);

    Arene *a = arene_creer(0);
    ResumeEmail *r = NULL;
    size_t nb = 0;
    VERIFIER_EGAL_ENTIER(stockage_lister(s, 2, a, &r, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 2);
    if (nb == 2) {
        VERIFIER_EGAL_ENTIER(r[0].id, 3);
        VERIFIER_EGAL_ENTIER(r[0].nb_pieces, 1);
        VERIFIER_EGAL_TEXTE(r[0].statut, "quarantaine");
        VERIFIER_EGAL_TEXTE(r[0].objet, "Changement de salle");
        VERIFIER_EGAL_TEXTE(r[0].expediteur, "scolarite@supcom.tn");
        VERIFIER_EGAL_ENTIER(r[0].date_reception, 1795093530);
        VERIFIER_EGAL_ENTIER(r[1].id, 2);
        VERIFIER_EGAL_ENTIER(r[1].nb_pieces, 0);
    }
    arene_liberer(a);
    stockage_fermer(s);
    free(chemin);
}

static void test_stockage_introuvable(void)
{
    char *chemin;
    Stockage *s = ouvrir_neuf("bd_introuvable", &chemin);
    Arene *a = arene_creer(0);
    FicheEmail *f = NULL;
    VERIFIER_EGAL_ENTIER(stockage_obtenir(s, 9999, a, &f), SM_ERR_INTROUVABLE);
    arene_liberer(a);
    stockage_fermer(s);
    free(chemin);
}

static void test_stockage_atomicite(void)
{
    char *chemin;
    Stockage *s = ouvrir_neuf("bd_atomicite", &chemin);
    EnregistrementEmail e = exemple("a@x", "1");
    e.statut = "xyz";   /* refusé par la contrainte CHECK */
    int64_t id;
    VERIFIER_EGAL_ENTIER(stockage_enregistrer(s, &e, &ALERTE, 1, &id), SM_ERR_BD);
    /* La base reste utilisable après l'échec. */
    e.statut = "recu";
    VERIFIER_EGAL_ENTIER(stockage_enregistrer(s, &e, NULL, 0, &id), SM_OK);
    stockage_fermer(s);
    VERIFIER_EGAL_ENTIER(compter(chemin, "SELECT COUNT(*) FROM emails"), 1);
    VERIFIER_EGAL_ENTIER(compter(chemin, "SELECT COUNT(*) FROM pieces_jointes"), 2);
    VERIFIER_EGAL_ENTIER(compter(chemin, "SELECT COUNT(*) FROM alertes_securite"), 0);
    free(chemin);
}

static void test_stockage_reouverture(void)
{
    char *chemin;
    Stockage *s = ouvrir_neuf("bd_reouverture", &chemin);
    EnregistrementEmail e = exemple("a@x", "1");
    int64_t id;
    stockage_enregistrer(s, &e, NULL, 0, &id);
    stockage_fermer(s);
    s = NULL;
    VERIFIER_EGAL_ENTIER(stockage_ouvrir(&s, chemin), SM_OK);
    int existe = 0;
    stockage_existe(s, "a@x", "1", &existe);
    VERIFIER_EGAL_ENTIER(existe, 1);
    stockage_fermer(s);
    free(chemin);
}

static void test_stockage_version_future(void)
{
    char *chemin;
    Stockage *s = ouvrir_neuf("bd_future", &chemin);
    stockage_fermer(s);
    sqlite3 *bd = NULL;
    sqlite3_open(chemin, &bd);
    sqlite3_exec(bd, "PRAGMA user_version = 2", NULL, NULL, NULL);
    sqlite3_close(bd);
    s = NULL;
    VERIFIER_EGAL_ENTIER(stockage_ouvrir(&s, chemin), SM_ERR_BD);
    VERIFIER(s == NULL);
    free(chemin);
}

static void test_stockage_verrou_delai(void)
{
    char *chemin;
    Stockage *s = ouvrir_neuf("bd_verrou", &chemin);
    stockage_definir_delai_attente(s, 50);
    sqlite3 *autre = mt_bd_verrouiller(chemin);
    VERIFIER(autre != NULL);
    EnregistrementEmail e = exemple("a@x", "1");
    int64_t id;
    VERIFIER_EGAL_ENTIER(stockage_enregistrer(s, &e, NULL, 0, &id), SM_ERR_BD);
    mt_bd_liberer(autre);
    VERIFIER_EGAL_ENTIER(stockage_enregistrer(s, &e, NULL, 0, &id), SM_OK);
    stockage_fermer(s);
    free(chemin);
}

void suite_stockage(void)
{
    LANCER(test_stockage_schema);
    LANCER(test_stockage_aller_retour);
    LANCER(test_stockage_existe_et_doublon);
    LANCER(test_stockage_message_id_vide);
    LANCER(test_stockage_lister_ordre);
    LANCER(test_stockage_introuvable);
    LANCER(test_stockage_atomicite);
    LANCER(test_stockage_reouverture);
    LANCER(test_stockage_version_future);
    LANCER(test_stockage_verrou_delai);
}
