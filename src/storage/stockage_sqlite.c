/*
 * stockage_sqlite.c — implémentation de stockage.h avec SQLite.
 * Toutes les requêtes sont préparées avec des paramètres liés : aucun texte
 * venant d'un e-mail n'est jamais collé dans du SQL.
 */
#include "storage/stockage.h"
#include "sqlite3.h"
#include "storage/migrations.h"
#include "util/erreurs.h"
#include "util/plateforme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct Stockage {
    sqlite3 *bd;
};

static const char *const SCHEMA_V1 =
    "CREATE TABLE IF NOT EXISTS emails ("
    "  id             INTEGER PRIMARY KEY,"
    "  message_id     TEXT    NOT NULL DEFAULT '',"
    "  empreinte      TEXT    NOT NULL,"
    "  expediteur     TEXT,"
    "  expediteur_nom TEXT,"
    "  domaine        TEXT,"
    "  objet          TEXT,"
    "  date_envoi     INTEGER,"
    "  date_reception INTEGER NOT NULL,"
    "  extrait        TEXT,"
    "  avertissements INTEGER NOT NULL DEFAULT 0,"
    "  statut         TEXT    NOT NULL CHECK (statut IN ('recu','traite','a_verifier','quarantaine')),"
    "  cree_le        INTEGER NOT NULL,"
    "  UNIQUE (message_id, empreinte)"
    ");"
    "CREATE TABLE IF NOT EXISTS pieces_jointes ("
    "  id           INTEGER PRIMARY KEY,"
    "  email_id     INTEGER NOT NULL REFERENCES emails(id) ON DELETE CASCADE,"
    "  nom          TEXT NOT NULL,"
    "  type_declare TEXT,"
    "  type_reel    TEXT,"
    "  taille       INTEGER NOT NULL,"
    "  verdict      TEXT NOT NULL DEFAULT 'non_analyse',"
    "  raison_rejet TEXT"
    ");"
    "CREATE TABLE IF NOT EXISTS alertes_securite ("
    "  id       INTEGER PRIMARY KEY,"
    "  email_id INTEGER REFERENCES emails(id) ON DELETE CASCADE,"
    "  couche   TEXT NOT NULL,"
    "  regle    TEXT NOT NULL,"
    "  gravite  TEXT NOT NULL CHECK (gravite IN ('basse','moyenne','haute')),"
    "  detail   TEXT,"
    "  date     INTEGER NOT NULL"
    ");"
    "CREATE INDEX IF NOT EXISTS idx_pj_email ON pieces_jointes(email_id);"
    "CREATE INDEX IF NOT EXISTS idx_alertes_email ON alertes_securite(email_id);";

/* Étapes du schéma, dans l'ordre (voir migrations.h). Phase 3 : ajouter { 2, SCHEMA_V2 }. */
static const EtapeMigration ETAPES[] = {
    { 1, SCHEMA_V1 },
};

static int executer(sqlite3 *bd, const char *sql)
{
    return sqlite3_exec(bd, sql, NULL, NULL, NULL) == SQLITE_OK ? SM_OK : SM_ERR_BD;
}

static int lire_entier(sqlite3 *bd, const char *sql, long long *valeur)
{
    sqlite3_stmt *st = NULL;
    int code = SM_ERR_BD;
    if (sqlite3_prepare_v2(bd, sql, -1, &st, NULL) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW) {
        *valeur = sqlite3_column_int64(st, 0);
        code = SM_OK;
    }
    sqlite3_finalize(st);
    return code;
}

int migrations_appliquer(sqlite3 *bd, const EtapeMigration *etapes, size_t nb)
{
    long long cible = nb > 0 ? etapes[nb - 1].version : 0;
    long long version = -1;
    if (lire_entier(bd, "PRAGMA user_version", &version) != SM_OK)
        return SM_ERR_BD;
    if (version == cible)
        return SM_OK;                        /* cas courant : rien à écrire */
    if (version > cible)
        return SM_ERR_BD;                    /* base créée par une version plus récente de SupMail */

    if (executer(bd, "BEGIN IMMEDIATE") != SM_OK)
        return SM_ERR_BD;
    /* Relue sous le verrou d'écriture : un autre processus a pu créer ou migrer la base entre la
     * première lecture et l'obtention du verrou (deux « supmail » lancés en même temps). */
    int code = lire_entier(bd, "PRAGMA user_version", &version);
    if (code == SM_OK && version > cible)
        code = SM_ERR_BD;
    for (size_t i = 0; code == SM_OK && i < nb; i++) {
        if (etapes[i].version <= version)
            continue;
        code = executer(bd, etapes[i].sql);
        if (code == SM_OK) {
            char pragma[48];   /* entier de notre propre table, jamais une donnée d'e-mail */
            snprintf(pragma, sizeof pragma, "PRAGMA user_version = %d", etapes[i].version);
            code = executer(bd, pragma);
        }
    }
    if (code == SM_OK)
        code = executer(bd, "COMMIT");
    if (code != SM_OK)
        executer(bd, "ROLLBACK");
    return code;
}

int stockage_ouvrir(Stockage **s, const char *chemin_bd)
{
    *s = NULL;
    sqlite3 *bd = NULL;
    if (sqlite3_open_v2(chemin_bd, &bd, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) != SQLITE_OK) {
        sqlite3_close(bd);
        return SM_ERR_BD;
    }
    sqlite3_busy_timeout(bd, 5000);
    int code = executer(bd, "PRAGMA foreign_keys = ON");
    if (code == SM_OK)
        code = executer(bd, "PRAGMA journal_mode = WAL");
    if (code == SM_OK)
        code = migrations_appliquer(bd, ETAPES, sizeof ETAPES / sizeof ETAPES[0]);
    if (code != SM_OK) {
        sqlite3_close(bd);
        return code;
    }
    Stockage *st = malloc(sizeof *st);
    if (st == NULL) {
        sqlite3_close(bd);
        return SM_ERR_MEMOIRE;
    }
    st->bd = bd;
    *s = st;
    return SM_OK;
}

void stockage_fermer(Stockage *s)
{
    if (s == NULL)
        return;
    sqlite3_close(s->bd);
    free(s);
}

void stockage_definir_delai_attente(Stockage *s, int ms)
{
    sqlite3_busy_timeout(s->bd, ms);
}

static void lier_texte(sqlite3_stmt *st, int i, const char *s)
{
    if (s == NULL)
        sqlite3_bind_null(st, i);
    else
        sqlite3_bind_text(st, i, s, -1, SQLITE_TRANSIENT);
}

int stockage_existe(Stockage *s, const char *message_id, const char *empreinte, int *existe)
{
    *existe = 0;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "SELECT 1 FROM emails WHERE message_id = ? AND empreinte = ? LIMIT 1",
                           -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_text(st, 1, message_id ? message_id : "", -1, SQLITE_TRANSIENT);
    lier_texte(st, 2, empreinte);
    int r = sqlite3_step(st);
    sqlite3_finalize(st);
    if (r == SQLITE_ROW)
        *existe = 1;
    return (r == SQLITE_ROW || r == SQLITE_DONE) ? SM_OK : SM_ERR_BD;
}

/* Exécute une requête préparée d'insertion ; SM_ERR_DOUBLON sur contrainte UNIQUE. */
static int executer_insertion(sqlite3 *bd, sqlite3_stmt *st)
{
    int r = sqlite3_step(st);
    sqlite3_finalize(st);
    if (r == SQLITE_DONE)
        return SM_OK;
    if (sqlite3_extended_errcode(bd) == SQLITE_CONSTRAINT_UNIQUE)
        return SM_ERR_DOUBLON;
    return SM_ERR_BD;
}

static int inserer_email(sqlite3 *bd, const EnregistrementEmail *e, int64_t maintenant)
{
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd,
            "INSERT INTO emails (message_id, empreinte, expediteur, expediteur_nom, domaine, objet,"
            " date_envoi, date_reception, extrait, avertissements, statut, cree_le)"
            " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_text(st, 1, e->message_id ? e->message_id : "", -1, SQLITE_TRANSIENT);
    lier_texte(st, 2, e->empreinte);
    lier_texte(st, 3, e->expediteur);
    lier_texte(st, 4, e->expediteur_nom);
    lier_texte(st, 5, e->domaine);
    lier_texte(st, 6, e->objet);
    sqlite3_bind_int64(st, 7, e->date_envoi);
    sqlite3_bind_int64(st, 8, e->date_reception);
    lier_texte(st, 9, e->extrait);
    sqlite3_bind_int64(st, 10, e->avertissements);
    lier_texte(st, 11, e->statut);
    sqlite3_bind_int64(st, 12, maintenant);
    return executer_insertion(bd, st);
}

static int inserer_piece(sqlite3 *bd, int64_t id_email, const PieceJointe *p)
{
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "INSERT INTO pieces_jointes (email_id, nom, type_declare, taille) VALUES (?, ?, ?, ?)",
                           -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id_email);
    lier_texte(st, 2, p->nom ? p->nom : "");
    lier_texte(st, 3, p->type_declare);
    sqlite3_bind_int64(st, 4, (sqlite3_int64)p->taille);
    return executer_insertion(bd, st);
}

static int inserer_alerte(sqlite3 *bd, int64_t id_email, const Alerte *al, int64_t maintenant)
{
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "INSERT INTO alertes_securite (email_id, couche, regle, gravite, detail, date)"
                               " VALUES (?, ?, ?, ?, ?, ?)", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id_email);
    lier_texte(st, 2, al->couche);
    lier_texte(st, 3, al->regle);
    lier_texte(st, 4, al->gravite);
    lier_texte(st, 5, al->detail);
    sqlite3_bind_int64(st, 6, maintenant);
    return executer_insertion(bd, st);
}

int stockage_enregistrer(Stockage *s, const EnregistrementEmail *e, const Alerte *alertes,
                         size_t nb_alertes, int64_t *id)
{
    if (executer(s->bd, "BEGIN IMMEDIATE") != SM_OK)
        return SM_ERR_BD;
    int64_t maintenant = pf_maintenant();
    int code = inserer_email(s->bd, e, maintenant);
    int64_t id_email = code == SM_OK ? sqlite3_last_insert_rowid(s->bd) : 0;
    for (size_t i = 0; code == SM_OK && i < e->nb_pieces; i++)
        code = inserer_piece(s->bd, id_email, &e->pieces[i]);
    for (size_t i = 0; code == SM_OK && i < nb_alertes; i++)
        code = inserer_alerte(s->bd, id_email, &alertes[i], maintenant);
    if (code == SM_OK)
        code = executer(s->bd, "COMMIT");
    if (code != SM_OK) {
        executer(s->bd, "ROLLBACK");
        return code;
    }
    if (id != NULL)
        *id = id_email;
    return SM_OK;
}

/* Copie d'une colonne texte dans l'arène ("" si NULL). */
static char *colonne(Arene *a, sqlite3_stmt *st, int i)
{
    const unsigned char *t = sqlite3_column_text(st, i);
    return arene_strdup(a, t ? (const char *)t : "");
}

int stockage_lister(Stockage *s, int n, Arene *a, ResumeEmail **res, size_t *nb)
{
    *res = NULL;
    *nb = 0;
    if (n <= 0)
        return SM_OK;
    ResumeEmail *tab = arene_alloc_tableau(a, (size_t)n, sizeof *tab);
    if (tab == NULL)
        return SM_ERR_MEMOIRE;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd,
            "SELECT e.id, e.date_reception, e.expediteur, e.objet, e.statut,"
            " (SELECT COUNT(*) FROM pieces_jointes p WHERE p.email_id = e.id)"
            " FROM emails e ORDER BY e.id DESC LIMIT ?", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int(st, 1, n);
    size_t k = 0;
    int r;
    while ((r = sqlite3_step(st)) == SQLITE_ROW && k < (size_t)n) {
        tab[k].id = sqlite3_column_int64(st, 0);
        tab[k].date_reception = sqlite3_column_int64(st, 1);
        tab[k].expediteur = colonne(a, st, 2);
        tab[k].objet = colonne(a, st, 3);
        tab[k].statut = colonne(a, st, 4);
        tab[k].nb_pieces = sqlite3_column_int(st, 5);
        k++;
    }
    sqlite3_finalize(st);
    if (r != SQLITE_DONE && r != SQLITE_ROW)
        return SM_ERR_BD;
    *res = tab;
    *nb = k;
    return SM_OK;
}

/* Compte les lignes d'une table liée à l'e-mail. */
static size_t compter_lignes(sqlite3 *bd, const char *sql, int64_t id)
{
    sqlite3_stmt *st = NULL;
    size_t n = 0;
    if (sqlite3_prepare_v2(bd, sql, -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, id);
        if (sqlite3_step(st) == SQLITE_ROW)
            n = (size_t)sqlite3_column_int64(st, 0);
    }
    sqlite3_finalize(st);
    return n;
}

static int lire_pieces(sqlite3 *bd, int64_t id, Arene *a, FicheEmail *f)
{
    f->nb_pieces = compter_lignes(bd, "SELECT COUNT(*) FROM pieces_jointes WHERE email_id = ?", id);
    if (f->nb_pieces == 0)
        return SM_OK;
    f->pieces = arene_alloc_tableau(a, f->nb_pieces, sizeof *f->pieces);
    if (f->pieces == NULL)
        return SM_ERR_MEMOIRE;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "SELECT nom, type_declare, verdict, taille FROM pieces_jointes"
                               " WHERE email_id = ? ORDER BY id", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id);
    size_t k = 0;
    while (k < f->nb_pieces && sqlite3_step(st) == SQLITE_ROW) {
        f->pieces[k].nom = colonne(a, st, 0);
        f->pieces[k].type_declare = colonne(a, st, 1);
        f->pieces[k].verdict = colonne(a, st, 2);
        f->pieces[k].taille = sqlite3_column_int64(st, 3);
        k++;
    }
    sqlite3_finalize(st);
    f->nb_pieces = k;
    return SM_OK;
}

static int lire_alertes(sqlite3 *bd, int64_t id, Arene *a, FicheEmail *f)
{
    f->nb_alertes = compter_lignes(bd, "SELECT COUNT(*) FROM alertes_securite WHERE email_id = ?", id);
    if (f->nb_alertes == 0)
        return SM_OK;
    f->alertes = arene_alloc_tableau(a, f->nb_alertes, sizeof *f->alertes);
    if (f->alertes == NULL)
        return SM_ERR_MEMOIRE;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "SELECT couche, regle, gravite, detail, date FROM alertes_securite"
                               " WHERE email_id = ? ORDER BY id", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id);
    size_t k = 0;
    while (k < f->nb_alertes && sqlite3_step(st) == SQLITE_ROW) {
        f->alertes[k].couche = colonne(a, st, 0);
        f->alertes[k].regle = colonne(a, st, 1);
        f->alertes[k].gravite = colonne(a, st, 2);
        f->alertes[k].detail = colonne(a, st, 3);
        f->alertes[k].date = sqlite3_column_int64(st, 4);
        k++;
    }
    sqlite3_finalize(st);
    f->nb_alertes = k;
    return SM_OK;
}

int stockage_obtenir(Stockage *s, int64_t id, Arene *a, FicheEmail **fiche)
{
    *fiche = NULL;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd,
            "SELECT id, message_id, empreinte, expediteur, expediteur_nom, domaine, objet, date_envoi,"
            " date_reception, extrait, avertissements, statut, cree_le FROM emails WHERE id = ?",
            -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id);
    int r = sqlite3_step(st);
    if (r != SQLITE_ROW) {
        sqlite3_finalize(st);
        return r == SQLITE_DONE ? SM_ERR_INTROUVABLE : SM_ERR_BD;
    }
    FicheEmail *f = arene_alloc(a, sizeof *f);
    if (f == NULL) {
        sqlite3_finalize(st);
        return SM_ERR_MEMOIRE;
    }
    f->id = sqlite3_column_int64(st, 0);
    f->message_id = colonne(a, st, 1);
    f->empreinte = colonne(a, st, 2);
    f->expediteur = colonne(a, st, 3);
    f->expediteur_nom = colonne(a, st, 4);
    f->domaine = colonne(a, st, 5);
    f->objet = colonne(a, st, 6);
    f->date_envoi = sqlite3_column_int64(st, 7);
    f->date_reception = sqlite3_column_int64(st, 8);
    f->extrait = colonne(a, st, 9);
    f->avertissements = (unsigned)sqlite3_column_int64(st, 10);
    f->statut = colonne(a, st, 11);
    f->cree_le = sqlite3_column_int64(st, 12);
    sqlite3_finalize(st);

    int code = lire_pieces(s->bd, id, a, f);
    if (code == SM_OK)
        code = lire_alertes(s->bd, id, a, f);
    if (code != SM_OK)
        return code;
    *fiche = f;
    return SM_OK;
}
