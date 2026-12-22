/*
 * stockage_sqlite.c — implémentation de stockage.h avec SQLite.
 * Toutes les requêtes sont préparées avec des paramètres liés : aucun texte
 * venant d'un e-mail n'est jamais collé dans du SQL.
 */
#include "storage/stockage.h"
#include "cJSON.h"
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

/* v2 (phase 2, pare-feu) : réglages modifiables (§7.3, règle R4 pour les valeurs par défaut),
 * drapeau suspect des e-mails et colonnes des verdicts des pièces (ajoutées par completer_v2 si
 * elles manquent). Les valeurs par défaut sont figées ici : une migration ne change pas quand le
 * code évolue (test_stockage_reglages vérifie qu'elles égalent expediteur_config_defaut). */
static const char *const SCHEMA_V2 =
    "CREATE TABLE IF NOT EXISTS reglages ("
    "  cle    TEXT PRIMARY KEY,"
    "  valeur TEXT NOT NULL"
    ");"
    "INSERT OR IGNORE INTO reglages (cle, valeur) VALUES ('domaines_confiance', 'supcom.tn');"
    "INSERT OR IGNORE INTO reglages (cle, valeur) VALUES ('noms_proteges',"
    " 'SUP''COM\nScolarit\xC3\xA9\nScolarit\xC3\xA9 SUP''COM\nDirection SUP''COM\n"
    "Administration SUP''COM');";

#define CATEGORIES_SQL \
    "('COURS','DEVOIR','EXAMEN','ADMINISTRATION','CLUB','EVENEMENT','OPPORTUNITE','PERSONNEL'," \
    "'PUBLICITE','SUSPECT','INCONNU')"

/* v3 (phase 3, classement et tableau de bord) : tables du §9. Les colonnes ajoutées à emails
 * (empreinte du contenu, objet masqué, drapeau « ignorer ») le sont par completer_v3. Les règles
 * par défaut sont figées ici, dans l'ordre de regles_par_defaut() (test_stockage_regles_par_defaut
 * vérifie qu'elles restent d'accord). Une clé (UID, exception, occurrence) n'apparaît qu'une fois
 * par e-mail (index unique partiel) : une série et ses exceptions (RECURRENCE-ID) ont le même UID ;
 * un événement sans UID n'est pas concerné. */
static const char *const SCHEMA_V3 =
    "CREATE TABLE IF NOT EXISTS classifications ("
    "  email_id      INTEGER PRIMARY KEY REFERENCES emails(id) ON DELETE CASCADE,"
    "  categorie     TEXT NOT NULL CHECK (categorie IN " CATEGORIES_SQL "),"
    "  etiquettes    TEXT NOT NULL DEFAULT '[]',"
    "  confiance     REAL NOT NULL CHECK (confiance >= 0 AND confiance <= 1),"
    "  justification TEXT NOT NULL DEFAULT '',"
    "  source        TEXT NOT NULL CHECK (source IN ('regle','ia','utilisateur')),"
    "  maj_le        INTEGER NOT NULL"
    ");"
    "CREATE TABLE IF NOT EXISTS evenements ("
    "  id       INTEGER PRIMARY KEY,"
    "  email_id INTEGER NOT NULL REFERENCES emails(id) ON DELETE CASCADE,"
    "  uid      TEXT NOT NULL DEFAULT '',"
    "  titre    TEXT NOT NULL DEFAULT '',"
    "  debut    INTEGER NOT NULL,"
    "  fin      INTEGER,"
    "  journee  INTEGER NOT NULL DEFAULT 0 CHECK (journee IN (0, 1)),"
    "  lieu     TEXT,"
    "  type     TEXT NOT NULL CHECK (type IN ('examen','devoir','atelier','autre')),"
    "  priorite TEXT NOT NULL CHECK (priorite IN ('haute','normale','basse')),"
    "  source   TEXT NOT NULL CHECK (source IN ('ics','texte','utilisateur')),"
    "  sequence INTEGER NOT NULL DEFAULT 0,"
    "  annule   INTEGER NOT NULL DEFAULT 0 CHECK (annule IN (0, 1)),"
    "  maj_le   INTEGER NOT NULL,"
    "  exception  INTEGER NOT NULL DEFAULT 0 CHECK (exception IN (0, 1)),"
    "  occurrence INTEGER NOT NULL DEFAULT 0,"
    "  retenu     INTEGER NOT NULL DEFAULT 0 CHECK (retenu IN (0, 1))"
    ");"
    "CREATE UNIQUE INDEX IF NOT EXISTS idx_evenements_email_uid"
    "  ON evenements(email_id, uid, exception, occurrence) WHERE uid <> '';"
    "CREATE INDEX IF NOT EXISTS idx_evenements_uid ON evenements(uid) WHERE uid <> '';"
    "CREATE INDEX IF NOT EXISTS idx_evenements_debut ON evenements(debut);"
    "CREATE INDEX IF NOT EXISTS idx_evenements_email ON evenements(email_id);"
    "CREATE TABLE IF NOT EXISTS regles ("
    "  id           INTEGER PRIMARY KEY,"
    "  champ        TEXT NOT NULL CHECK (champ IN ('expediteur','domaine','mot_cle')),"
    "  valeur       TEXT NOT NULL,"
    "  categorie    TEXT NOT NULL CHECK (categorie IN " CATEGORIES_SQL "),"
    "  origine      TEXT NOT NULL CHECK (origine IN ('defaut','manuelle','apprise')),"
    "  utilisations INTEGER NOT NULL DEFAULT 0,"
    "  active       INTEGER NOT NULL DEFAULT 1 CHECK (active IN (0, 1)),"
    "  cree_le      INTEGER NOT NULL,"
    "  UNIQUE (champ, valeur, categorie)"
    ");"
    "CREATE TABLE IF NOT EXISTS corrections ("
    "  id       INTEGER PRIMARY KEY,"
    "  email_id INTEGER NOT NULL REFERENCES emails(id) ON DELETE CASCADE,"
    "  ancienne TEXT CHECK (ancienne IS NULL OR ancienne IN " CATEGORIES_SQL "),"
    "  nouvelle TEXT NOT NULL CHECK (nouvelle IN " CATEGORIES_SQL "),"
    "  date     INTEGER NOT NULL"
    ");"
    "CREATE INDEX IF NOT EXISTS idx_corrections_email ON corrections(email_id);"
    "CREATE TABLE IF NOT EXISTS cache_ia ("
    "  empreinte_prompt TEXT PRIMARY KEY,"
    "  reponse          TEXT NOT NULL,"
    "  date             INTEGER NOT NULL"
    ");"
    "CREATE INDEX IF NOT EXISTS idx_emails_statut ON emails(statut);"
    "INSERT OR IGNORE INTO regles (champ, valeur, categorie, origine, cree_le) VALUES"
    " ('expediteur', 'scolarite@supcom.tn', 'ADMINISTRATION', 'defaut', CAST(strftime('%s','now') AS INTEGER)),"
    " ('domaine', 'supcom.tn', 'INCONNU', 'defaut', CAST(strftime('%s','now') AS INTEGER)),"
    " ('mot_cle', 'GDG', 'CLUB', 'defaut', CAST(strftime('%s','now') AS INTEGER)),"
    " ('mot_cle', 'ENACTUS', 'CLUB', 'defaut', CAST(strftime('%s','now') AS INTEGER)),"
    " ('mot_cle', 'IEEE', 'CLUB', 'defaut', CAST(strftime('%s','now') AS INTEGER)),"
    " ('mot_cle', 'Junior Entreprise', 'CLUB', 'defaut', CAST(strftime('%s','now') AS INTEGER)),"
    " ('mot_cle', 'MLS', 'CLUB', 'defaut', CAST(strftime('%s','now') AS INTEGER)),"
    " ('mot_cle', 'SC', 'CLUB', 'defaut', CAST(strftime('%s','now') AS INTEGER));";

/* v4 (phase 5) : propositions de règles apprises (F16) ; index pour le résumé du jour. */
static const char *const SCHEMA_V4 =
    "CREATE INDEX IF NOT EXISTS idx_emails_reception ON emails(date_reception);";

typedef struct {
    const char *table, *colonne, *alter;
} ColonneAjoutee;

static const ColonneAjoutee COLONNES_V2[] = {
    { "emails", "suspect",
      "ALTER TABLE emails ADD COLUMN suspect INTEGER NOT NULL DEFAULT 0 CHECK (suspect IN (0, 1))" },
    { "pieces_jointes", "type_reel", "ALTER TABLE pieces_jointes ADD COLUMN type_reel TEXT" },
    { "pieces_jointes", "verdict",
      "ALTER TABLE pieces_jointes ADD COLUMN verdict TEXT NOT NULL DEFAULT 'non_analyse'" },
    { "pieces_jointes", "raison_rejet", "ALTER TABLE pieces_jointes ADD COLUMN raison_rejet TEXT" },
};

static const ColonneAjoutee COLONNES_V3[] = {
    { "emails", "empreinte_contenu", "ALTER TABLE emails ADD COLUMN empreinte_contenu TEXT" },
    { "emails", "objet_masque", "ALTER TABLE emails ADD COLUMN objet_masque TEXT" },
    { "emails", "ignore",
      "ALTER TABLE emails ADD COLUMN ignore INTEGER NOT NULL DEFAULT 0 CHECK (ignore IN (0, 1))" },
};

/* Une règle existante n'est pas une proposition. */
static const ColonneAjoutee COLONNES_V4[] = {
    { "regles", "proposee",
      "ALTER TABLE regles ADD COLUMN proposee INTEGER NOT NULL DEFAULT 0 CHECK (proposee IN (0, 1))" },
};

static int completer_v2(sqlite3 *bd);
static int completer_v3(sqlite3 *bd);
static int completer_v4(sqlite3 *bd);

/* Étapes du schéma, dans l'ordre (voir migrations.h). */
static const EtapeMigration ETAPES[] = {
    { 1, SCHEMA_V1, NULL },
    { 2, SCHEMA_V2, completer_v2 },
    { 3, SCHEMA_V3, completer_v3 },
    { 4, SCHEMA_V4, completer_v4 },
};

static int executer(sqlite3 *bd, const char *sql)
{
    return sqlite3_exec(bd, sql, NULL, NULL, NULL) == SQLITE_OK ? SM_OK : SM_ERR_BD;
}

/* Termine une transaction : COMMIT si code vaut SM_OK, sinon ROLLBACK ; renvoie le code final. */
static int terminer(sqlite3 *bd, int code)
{
    if (code == SM_OK)
        code = executer(bd, "COMMIT");
    if (code != SM_OK)
        executer(bd, "ROLLBACK");
    return code;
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
        if (code == SM_OK && etapes[i].completer != NULL)
            code = etapes[i].completer(bd) == SM_OK ? SM_OK : SM_ERR_BD;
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

int migrations_colonne_existe(sqlite3 *bd, const char *table, const char *colonne)
{
    sqlite3_stmt *st = NULL;
    int existe = -1;
    if (sqlite3_prepare_v2(bd, "SELECT COUNT(*) FROM pragma_table_info(?) WHERE name = ?", -1, &st,
                           NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, table, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, colonne, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(st) == SQLITE_ROW)
            existe = sqlite3_column_int64(st, 0) > 0;
    }
    sqlite3_finalize(st);
    return existe;
}

/* Ajoute celles des colonnes qui manquent. */
static int ajouter_colonnes(sqlite3 *bd, const ColonneAjoutee *c, size_t nb)
{
    for (size_t i = 0; i < nb; i++) {
        int existe = migrations_colonne_existe(bd, c[i].table, c[i].colonne);
        if (existe < 0)
            return SM_ERR_BD;
        if (!existe && executer(bd, c[i].alter) != SM_OK)
            return SM_ERR_BD;
    }
    return SM_OK;
}

/* Ajoute les colonnes de la v2 qui manquent (une base v1 de la phase 1 les a déjà presque toutes
 * pour pieces_jointes ; une base recréée en même temps par un autre processus les a toutes).
 * Revue : les extraits d'une base de la phase 1 n'étaient ni nettoyés (texte caché compris) ni
 * masqués (§7.3, §9), et l'e-mail d'origine n'est plus là pour les refaire : ils sont vidés, dans
 * la transaction de la migration (statut inchangé). Une base sans la colonne emails.suspect vient
 * de la phase 1 ; une étape rejouée sur une base v2 ne touche donc à aucun extrait. */
static int completer_v2(sqlite3 *bd)
{
    int phase1 = migrations_colonne_existe(bd, "emails", "suspect");
    if (phase1 < 0)
        return SM_ERR_BD;
    phase1 = !phase1;
    if (ajouter_colonnes(bd, COLONNES_V2, sizeof COLONNES_V2 / sizeof COLONNES_V2[0]) != SM_OK)
        return SM_ERR_BD;
    if (phase1 && executer(bd, "UPDATE emails SET extrait = '' WHERE extrait IS NOT NULL AND extrait <> ''")
                      != SM_OK)
        return SM_ERR_BD;
    return SM_OK;
}

/* v3 : colonnes ajoutées aux e-mails (les anciens e-mails n'ont ni empreinte de contenu ni objet
 * masqué ; ils ne sont pas ignorés). */
static int completer_v3(sqlite3 *bd)
{
    return ajouter_colonnes(bd, COLONNES_V3, sizeof COLONNES_V3 / sizeof COLONNES_V3[0]);
}

static int completer_v4(sqlite3 *bd)
{
    return ajouter_colonnes(bd, COLONNES_V4, sizeof COLONNES_V4 / sizeof COLONNES_V4[0]);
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

/* Texte, ou NULL en base s'il est NULL ou vide. */
static void lier_texte_ou_null(sqlite3_stmt *st, int i, const char *s)
{
    lier_texte(st, i, (s != NULL && s[0] != '\0') ? s : NULL);
}

/* Longueur d'un texte rangé dans un tableau de n octets, sans lire au-delà même sans NUL. */
static size_t longueur_bornee(const char *t, size_t n)
{
    const char *fin = memchr(t, '\0', n);
    return fin != NULL ? (size_t)(fin - t) : n;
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

int stockage_empreinte_contenu(Stockage *s, const char *message_id, const char *empreinte,
                               char hex[65], int64_t *id)
{
    hex[0] = '\0';
    if (id != NULL)
        *id = 0;
    if (s == NULL || empreinte == NULL)
        return SM_ERR_ARGUMENT;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "SELECT id, empreinte_contenu FROM emails WHERE message_id = ? AND"
                                  " empreinte = ? LIMIT 1", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_text(st, 1, message_id ? message_id : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, empreinte, -1, SQLITE_TRANSIENT);
    int r = sqlite3_step(st);
    int code = r == SQLITE_DONE ? SM_ERR_INTROUVABLE : SM_ERR_BD;
    if (r == SQLITE_ROW) {
        if (id != NULL)
            *id = sqlite3_column_int64(st, 0);
        const unsigned char *t = sqlite3_column_text(st, 1);
        if (t == NULL || t[0] == '\0') {
            code = SM_ERR_INTROUVABLE;
        } else {
            snprintf(hex, 65, "%s", (const char *)t);
            code = SM_OK;
        }
    }
    sqlite3_finalize(st);
    return code;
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

/* Exécute une requête préparée de mise à jour ; *changes reçoit le nombre de lignes touchées. */
static int executer_maj(sqlite3 *bd, sqlite3_stmt *st, int *changes)
{
    int r = sqlite3_step(st);
    sqlite3_finalize(st);
    if (changes != NULL)
        *changes = r == SQLITE_DONE ? sqlite3_changes(bd) : 0;
    return r == SQLITE_DONE ? SM_OK : SM_ERR_BD;
}

static int inserer_email(sqlite3 *bd, const EnregistrementEmail *e, int64_t maintenant)
{
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd,
            "INSERT INTO emails (message_id, empreinte, expediteur, expediteur_nom, domaine, objet,"
            " date_envoi, date_reception, extrait, avertissements, statut, cree_le, suspect,"
            " empreinte_contenu, objet_masque)"
            " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)", -1, &st, NULL) != SQLITE_OK)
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
    sqlite3_bind_int(st, 13, e->suspect ? 1 : 0);
    lier_texte_ou_null(st, 14, e->empreinte_contenu);
    lier_texte_ou_null(st, 15, e->objet_masque);
    return executer_insertion(bd, st);
}

static int inserer_piece(sqlite3 *bd, int64_t id_email, const PieceJointe *p, const VerdictPiece *v)
{
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "INSERT INTO pieces_jointes (email_id, nom, type_declare, taille,"
                               " type_reel, verdict, raison_rejet) VALUES (?, ?, ?, ?, ?, ?, ?)",
                           -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id_email);
    lier_texte(st, 2, p->nom ? p->nom : "");
    lier_texte(st, 3, p->type_declare);
    sqlite3_bind_int64(st, 4, (sqlite3_int64)p->taille);
    if (v == NULL) {
        sqlite3_bind_null(st, 5);
        sqlite3_bind_text(st, 6, verdict_texte(VERDICT_NON_ANALYSE), -1, SQLITE_STATIC);
        sqlite3_bind_null(st, 7);
    } else {
        lier_texte(st, 5, v->type_reel);
        sqlite3_bind_text(st, 6, verdict_texte(v->verdict), -1, SQLITE_STATIC);
        size_t n = longueur_bornee(v->raison, sizeof v->raison);
        if (n == 0)
            sqlite3_bind_null(st, 7);
        else
            sqlite3_bind_text(st, 7, v->raison, (int)n, SQLITE_TRANSIENT);
    }
    return executer_insertion(bd, st);
}

/* id_email <= 0 : alerte sans e-mail (email_id NULL). */
static int inserer_alerte(sqlite3 *bd, int64_t id_email, const Alerte *al, int64_t maintenant)
{
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "INSERT INTO alertes_securite (email_id, couche, regle, gravite, detail, date)"
                               " VALUES (?, ?, ?, ?, ?, ?)", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    if (id_email > 0)
        sqlite3_bind_int64(st, 1, id_email);
    else
        sqlite3_bind_null(st, 1);
    lier_texte(st, 2, al->couche);
    lier_texte(st, 3, al->regle);
    lier_texte(st, 4, al->gravite);
    lier_texte(st, 5, al->detail);
    sqlite3_bind_int64(st, 6, maintenant);
    return executer_insertion(bd, st);
}

/* ---- Classification, événements (v3) ---- */

static int dans_liste(const char *s, const char *const *liste, size_t nb)
{
    if (s == NULL)
        return 0;
    for (size_t i = 0; i < nb; i++)
        if (strcmp(s, liste[i]) == 0)
            return 1;
    return 0;
}

static const char *const SOURCES_CLASSEMENT[] = { "regle", "ia", "utilisateur" };
static const char *const SOURCES_EVENEMENT[] = { "ics", "texte", "utilisateur" };
static const char *const STATUTS[] = { "recu", "traite", "a_verifier", "quarantaine" };
#define NB(t) (sizeof (t) / sizeof (t)[0])

#define STOCKAGE_EVENEMENTS_MAX  1000   /* événements d'un même e-mail */
#define STOCKAGE_ANNULATIONS_MAX 1000

static int classification_valide(const Classification *c, const char *source)
{
    return categorie_valide((int)c->categorie) && c->confiance >= 0.0f && c->confiance <= 1.0f
        && dans_liste(source, SOURCES_CLASSEMENT, NB(SOURCES_CLASSEMENT));
}

static int evenement_valide(const EnregistrementEvenement *ev)
{
    return (int)ev->type >= (int)EVT_EXAMEN && (int)ev->type <= (int)EVT_AUTRE
        && (int)ev->priorite >= (int)PRIO_HAUTE && (int)ev->priorite <= (int)PRIO_BASSE
        && dans_liste(ev->source, SOURCES_EVENEMENT, NB(SOURCES_EVENEMENT));
}

/* Étiquettes en tableau JSON (cJSON : guillemets, virgules et contrôles échappés). NULL si la
 * mémoire manque ; à libérer avec cJSON_free. */
static char *etiquettes_json(const Classification *c)
{
    cJSON *t = cJSON_CreateArray();
    if (t == NULL)
        return NULL;
    int nb = c->nb_etiquettes < 0 ? 0 : c->nb_etiquettes;
    if (nb > CLASSIFICATION_ETIQUETTES_MAX)
        nb = CLASSIFICATION_ETIQUETTES_MAX;
    for (int i = 0; i < nb; i++) {
        char e[CLASSIFICATION_ETIQUETTE_OCTETS + 1];
        size_t n = longueur_bornee(c->etiquettes[i], sizeof c->etiquettes[i]);
        memcpy(e, c->etiquettes[i], n);
        e[n] = '\0';
        cJSON *v = cJSON_CreateString(e);
        if (v == NULL || !cJSON_AddItemToArray(t, v)) {
            cJSON_Delete(v);
            cJSON_Delete(t);
            return NULL;
        }
    }
    char *json = cJSON_PrintUnformatted(t);
    cJSON_Delete(t);
    return json;
}

static int inserer_classification(sqlite3 *bd, int64_t id_email, const Classification *c,
                                  const char *source, int64_t maintenant)
{
    char *etiquettes = etiquettes_json(c);
    if (etiquettes == NULL)
        return SM_ERR_MEMOIRE;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "INSERT INTO classifications (email_id, categorie, etiquettes,"
                               " confiance, justification, source, maj_le) VALUES (?, ?, ?, ?, ?, ?, ?)",
                           -1, &st, NULL) != SQLITE_OK) {
        cJSON_free(etiquettes);
        return SM_ERR_BD;
    }
    sqlite3_bind_int64(st, 1, id_email);
    sqlite3_bind_text(st, 2, categorie_nom(c->categorie), -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 3, etiquettes, -1, SQLITE_TRANSIENT);
    /* Arrondi au millième : 0.72f se relit 0.72, pas 0.7200000286. */
    sqlite3_bind_double(st, 4, (double)(int)(c->confiance * 1000.0f + 0.5f) / 1000.0);
    sqlite3_bind_text(st, 5, c->justification,
                      (int)longueur_bornee(c->justification, sizeof c->justification), SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 6, source, -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 7, maintenant);
    cJSON_free(etiquettes);
    return executer_insertion(bd, st);
}

/* Expéditeur de l'e-mail en cours, ou NULL s'il n'en a pas (aucune annulation, aucune mise à jour). */
static const char *expediteur_connu(const EnregistrementEmail *e)
{
    return (e->expediteur != NULL && e->expediteur[0] != '\0') ? e->expediteur : NULL;
}

/* Clé d'un événement « ics » : UID, puis l'occurrence visée s'il s'agit d'une exception
 * (RECURRENCE-ID) ; occurrence vaut 0 hors exception. */
typedef struct {
    const char *uid;
    int         exception;
    int64_t     occurrence;
} CleEvenement;

static CleEvenement cle_evenement(const char *uid, int exception, int64_t occurrence)
{
    CleEvenement c = { uid, exception ? 1 : 0, exception ? occurrence : 0 };
    return c;
}

/* Un événement « ics » de même clé, d'un autre e-mail du même expéditeur, a-t-il une SEQUENCE plus
 * grande ? Ou l'étudiant a-t-il corrigé (source « utilisateur ») un événement actif de même clé ?
 * (Alors l'événement qui arrive est une version périmée : la correction de l'étudiant l'emporte.) */
static int version_plus_recente(sqlite3 *bd, int64_t id_email, const char *expediteur,
                                const CleEvenement *cle, int sequence, int *plus_recente)
{
    *plus_recente = 0;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "SELECT 1 FROM evenements v WHERE v.uid = ?1"
                               " AND v.exception = ?2 AND v.occurrence = ?3 AND v.email_id <> ?4"
                               " AND ((v.source = 'ics' AND v.sequence > ?5 AND v.retenu = 0)"
                               "      OR (v.source = 'utilisateur' AND v.annule = 0))"
                               " AND (SELECT expediteur FROM emails WHERE id = v.email_id) = ?6 COLLATE NOCASE"
                               " LIMIT 1", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_text(st, 1, cle->uid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 2, cle->exception);
    sqlite3_bind_int64(st, 3, cle->occurrence);
    sqlite3_bind_int64(st, 4, id_email);
    sqlite3_bind_int(st, 5, sequence);
    sqlite3_bind_text(st, 6, expediteur, -1, SQLITE_TRANSIENT);
    int r = sqlite3_step(st);
    sqlite3_finalize(st);
    if (r == SQLITE_ROW)
        *plus_recente = 1;
    return (r == SQLITE_ROW || r == SQLITE_DONE) ? SM_OK : SM_ERR_BD;
}

/* Annule les événements « ics » venus d'autres e-mails du même expéditeur : avec toute_serie, tous
 * ceux du UID (la série et ses exceptions) ; sinon ceux de la même clé seulement. Avec
 * sequence_max >= 0 (mise à jour), seulement ceux dont la SEQUENCE ne dépasse pas sequence_max ;
 * avec sequence_max < 0 (METHOD:CANCEL), aussi ceux que l'étudiant a corrigés (« utilisateur ») :
 * la correction résiste aux mises à jour (version_plus_recente), pas à l'annulation. */
static int annuler_cle(sqlite3 *bd, int64_t id_email, const char *expediteur, const CleEvenement *cle,
                       int toute_serie, long long sequence_max, int64_t maintenant)
{
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "UPDATE evenements SET annule = 1, retenu = 0, maj_le = ?1 WHERE uid = ?2"
                               " AND (source = 'ics' OR (source = 'utilisateur' AND ?4 < 0))"
                               " AND (annule = 0 OR retenu = 1) AND email_id <> ?3"
                               " AND (?4 < 0 OR sequence <= ?4)"
                               " AND (?5 = 1 OR (exception = ?6 AND occurrence = ?7))"
                               " AND (SELECT expediteur FROM emails WHERE id = evenements.email_id)"
                               " = ?8 COLLATE NOCASE", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, maintenant);
    sqlite3_bind_text(st, 2, cle->uid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, id_email);
    sqlite3_bind_int64(st, 4, sequence_max);
    sqlite3_bind_int(st, 5, toute_serie ? 1 : 0);
    sqlite3_bind_int(st, 6, cle->exception);
    sqlite3_bind_int64(st, 7, cle->occurrence);
    sqlite3_bind_text(st, 8, expediteur, -1, SQLITE_TRANSIENT);
    return executer_maj(bd, st, NULL);
}

static int inserer_evenement(sqlite3 *bd, int64_t id_email, const EnregistrementEvenement *ev,
                             int annule, int retenu, int64_t maintenant)
{
    CleEvenement cle = cle_evenement(ev->uid, ev->exception, ev->occurrence);
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "INSERT INTO evenements (email_id, uid, titre, debut, fin, journee,"
                               " lieu, type, priorite, source, sequence, annule, maj_le, exception,"
                               " occurrence, retenu) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                           -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id_email);
    sqlite3_bind_text(st, 2, ev->uid ? ev->uid : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, ev->titre ? ev->titre : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 4, ev->debut);
    if (ev->fin > ev->debut)
        sqlite3_bind_int64(st, 5, ev->fin);
    else
        sqlite3_bind_null(st, 5);
    sqlite3_bind_int(st, 6, ev->journee ? 1 : 0);
    lier_texte_ou_null(st, 7, ev->lieu);
    sqlite3_bind_text(st, 8, evenement_type_nom(ev->type), -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 9, priorite_nom(ev->priorite), -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 10, ev->source, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 11, ev->sequence);
    sqlite3_bind_int(st, 12, (annule || retenu) ? 1 : 0);
    sqlite3_bind_int64(st, 13, maintenant);
    sqlite3_bind_int(st, 14, cle.exception);
    sqlite3_bind_int64(st, 15, cle.occurrence);
    sqlite3_bind_int(st, 16, retenu ? 1 : 0);
    return executer_insertion(bd, st);
}

/* Clé (UID non vide, exception, occurrence) déjà vue parmi les événements 0..i-1 de l'e-mail ? */
static int cle_deja_vue(const EnregistrementEmail *e, size_t i)
{
    const EnregistrementEvenement *ev = &e->evenements[i];
    if (ev->uid == NULL || ev->uid[0] == '\0')
        return 0;
    CleEvenement c = cle_evenement(ev->uid, ev->exception, ev->occurrence);
    for (size_t j = 0; j < i; j++) {
        const EnregistrementEvenement *x = &e->evenements[j];
        CleEvenement d = cle_evenement(x->uid, x->exception, x->occurrence);
        if (d.uid != NULL && strcmp(d.uid, c.uid) == 0 && d.exception == c.exception
            && d.occurrence == c.occurrence)
            return 1;
    }
    return 0;
}

/* Règles de mise à jour d'un événement de l'e-mail id_email qui devient actif (« ics » avec UID,
 * expéditeur connu) : *perime = 1 si un autre e-mail du même expéditeur a une version de même clé
 * plus récente (les versions retenues ne comptent pas) ; sinon les versions de même clé dont la
 * SEQUENCE n'est pas plus grande sont annulées. */
static int appliquer_mise_a_jour(sqlite3 *bd, int64_t id_email, const char *expediteur,
                                 const char *uid, const char *source, int exception,
                                 int64_t occurrence, int sequence, int64_t maintenant, int *perime)
{
    *perime = 0;
    if (uid == NULL || uid[0] == '\0' || source == NULL || strcmp(source, "ics") != 0
        || expediteur == NULL || expediteur[0] == '\0')
        return SM_OK;
    CleEvenement cle = cle_evenement(uid, exception, occurrence);
    int code = version_plus_recente(bd, id_email, expediteur, &cle, sequence, perime);
    if (code == SM_OK && !*perime)
        code = annuler_cle(bd, id_email, expediteur, &cle, 0, sequence < 0 ? 0 : sequence, maintenant);
    return code;
}

/* Les événements de l'e-mail sont-ils retenus à l'enregistrement ? */
static int evenements_a_retenir(const EnregistrementEmail *e)
{
    return e->evenements_retenus || e->suspect
        || (e->classification != NULL && e->classification->categorie == CAT_SUSPECT);
}

static int enregistrer_evenements(sqlite3 *bd, int64_t id_email, const EnregistrementEmail *e,
                                  int64_t maintenant)
{
    const char *expediteur = expediteur_connu(e);
    int retenir = evenements_a_retenir(e);
    int code = SM_OK;
    for (size_t i = 0; code == SM_OK && i < e->nb_evenements; i++) {
        const EnregistrementEvenement *ev = &e->evenements[i];
        if (cle_deja_vue(e, i))
            continue;
        int perime = 0;
        /* Un événement retenu ne remplace rien : il ne sera comparé qu'une fois rendu actif. */
        if (!retenir)
            code = appliquer_mise_a_jour(bd, id_email, expediteur, ev->uid, ev->source, ev->exception,
                                         ev->occurrence, ev->sequence, maintenant, &perime);
        /* Annulé dès l'enregistrement : pas retenu, donc jamais réactivé. */
        if (code == SM_OK)
            code = inserer_evenement(bd, id_email, ev, perime || ev->annule, retenir && !ev->annule,
                                     maintenant);
    }
    /* Les annulations d'un e-mail dont les événements sont retenus ne sont ni appliquées ni
     * gardées. */
    for (size_t i = 0; code == SM_OK && !retenir && expediteur != NULL && i < e->nb_annulations; i++) {
        const AnnulationEvenement *an = &e->annulations[i];
        if (an->uid == NULL || an->uid[0] == '\0')
            continue;
        CleEvenement cle = cle_evenement(an->uid, an->exception, an->occurrence);
        /* Sans exception, toute la série ; sinon la seule occurrence visée. */
        code = annuler_cle(bd, id_email, expediteur, &cle, !cle.exception, -1, maintenant);
    }
    return code;
}

static int compter_utilisation(sqlite3 *bd, int64_t id_regle)
{
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "UPDATE regles SET utilisations = utilisations + 1 WHERE id = ?",
                           -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id_regle);
    return executer_maj(bd, st, NULL);
}

/* Vérifie avant toute écriture ce que les CHECK refuseraient sans dire pourquoi. */
static int enregistrement_valide(const EnregistrementEmail *e)
{
    if (e->classification != NULL
        && !classification_valide(e->classification,
                                  e->source_classification ? e->source_classification : "regle"))
        return 0;
    if (e->nb_evenements > STOCKAGE_EVENEMENTS_MAX || (e->nb_evenements > 0 && e->evenements == NULL))
        return 0;
    for (size_t i = 0; i < e->nb_evenements; i++)
        if (!evenement_valide(&e->evenements[i]))
            return 0;
    if (e->nb_annulations > STOCKAGE_ANNULATIONS_MAX || (e->nb_annulations > 0 && e->annulations == NULL))
        return 0;
    if (e->nb_regles_utilisees > 0 && e->regles_utilisees == NULL)
        return 0;
    return 1;
}

int stockage_enregistrer(Stockage *s, const EnregistrementEmail *e, const Alerte *alertes,
                         size_t nb_alertes, int64_t *id)
{
    if (s == NULL || e == NULL || (nb_alertes > 0 && alertes == NULL))
        return SM_ERR_ARGUMENT;
    if (!enregistrement_valide(e))
        return SM_ERR_ARGUMENT;
    if (executer(s->bd, "BEGIN IMMEDIATE") != SM_OK)
        return SM_ERR_BD;
    int64_t maintenant = pf_maintenant();
    int code = inserer_email(s->bd, e, maintenant);
    int64_t id_email = code == SM_OK ? sqlite3_last_insert_rowid(s->bd) : 0;
    for (size_t i = 0; code == SM_OK && i < e->nb_pieces; i++)
        code = inserer_piece(s->bd, id_email, &e->pieces[i], e->verdicts ? &e->verdicts[i] : NULL);
    for (size_t i = 0; code == SM_OK && i < nb_alertes; i++)
        code = inserer_alerte(s->bd, id_email, &alertes[i], maintenant);
    if (code == SM_OK && e->classification != NULL)
        code = inserer_classification(s->bd, id_email, e->classification,
                                      e->source_classification ? e->source_classification : "regle",
                                      maintenant);
    if (code == SM_OK)
        code = enregistrer_evenements(s->bd, id_email, e, maintenant);
    for (size_t i = 0; code == SM_OK && i < e->nb_regles_utilisees; i++)
        code = compter_utilisation(s->bd, e->regles_utilisees[i]);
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

int stockage_ajouter_alerte(Stockage *s, const Alerte *al)
{
    if (s == NULL || al == NULL)
        return SM_ERR_ARGUMENT;
    int code = inserer_alerte(s->bd, 0, al, pf_maintenant());
    return code == SM_OK ? SM_OK : SM_ERR_BD;
}

/* ---- Lectures ---- */

/* Copie d'une colonne texte dans l'arène ("" si NULL). */
static char *colonne(Arene *a, sqlite3_stmt *st, int i)
{
    const unsigned char *t = sqlite3_column_text(st, i);
    return arene_strdup(a, t ? (const char *)t : "");
}

/* Classification lue aux colonnes col.. col+5 (categorie, etiquettes, confiance, justification,
 * source, maj_le) d'une jointure ; categorie NULL : e-mail jamais classé. */
static int lire_classification(Arene *a, sqlite3_stmt *st, int col, FicheClassification *c)
{
    memset(c, 0, sizeof *c);
    c->categorie = CAT_INCONNU;
    if (sqlite3_column_type(st, col) == SQLITE_NULL) {
        c->justification = arene_strdup(a, "");
        c->source = arene_strdup(a, "");
        return (c->justification && c->source) ? SM_OK : SM_ERR_MEMOIRE;
    }
    c->presente = 1;
    const unsigned char *nom = sqlite3_column_text(st, col);
    Categorie cat;
    if (nom != NULL && categorie_depuis_nom((const char *)nom, &cat) == SM_OK)
        c->categorie = cat;
    const unsigned char *json = sqlite3_column_text(st, col + 1);
    cJSON *t = json != NULL ? cJSON_Parse((const char *)json) : NULL;
    cJSON *v = NULL;
    cJSON_ArrayForEach(v, t) {
        if (c->nb_etiquettes >= CLASSIFICATION_ETIQUETTES_MAX)
            break;
        if (cJSON_IsString(v) && v->valuestring != NULL) {
            c->etiquettes[c->nb_etiquettes] = arene_strdup(a, v->valuestring);
            if (c->etiquettes[c->nb_etiquettes] == NULL) {
                cJSON_Delete(t);
                return SM_ERR_MEMOIRE;
            }
            c->nb_etiquettes++;
        }
    }
    cJSON_Delete(t);
    c->confiance = sqlite3_column_double(st, col + 2);
    c->justification = colonne(a, st, col + 3);
    c->source = colonne(a, st, col + 4);
    c->maj_le = sqlite3_column_int64(st, col + 5);
    return (c->justification && c->source) ? SM_OK : SM_ERR_MEMOIRE;
}

static TypeEvenement type_depuis_nom(const char *nom)
{
    for (int t = EVT_EXAMEN; t <= EVT_AUTRE; t++)
        if (nom != NULL && strcmp(nom, evenement_type_nom((TypeEvenement)t)) == 0)
            return (TypeEvenement)t;
    return EVT_AUTRE;
}

static Priorite priorite_depuis_nom(const char *nom)
{
    for (int p = PRIO_HAUTE; p <= PRIO_BASSE; p++)
        if (nom != NULL && strcmp(nom, priorite_nom((Priorite)p)) == 0)
            return (Priorite)p;
    return PRIO_BASSE;
}

#define COLONNES_EVENEMENT \
    "id, email_id, uid, titre, lieu, debut, fin, journee, type, priorite, source, sequence, annule," \
    " exception, occurrence, retenu"

static int lire_evenement(Arene *a, sqlite3_stmt *st, FicheEvenement *ev)
{
    ev->id = sqlite3_column_int64(st, 0);
    ev->email_id = sqlite3_column_int64(st, 1);
    ev->uid = colonne(a, st, 2);
    ev->titre = colonne(a, st, 3);
    ev->lieu = colonne(a, st, 4);
    ev->debut = sqlite3_column_int64(st, 5);
    ev->fin = sqlite3_column_type(st, 6) == SQLITE_NULL ? 0 : sqlite3_column_int64(st, 6);
    ev->journee = sqlite3_column_int(st, 7) != 0;
    ev->type = type_depuis_nom((const char *)sqlite3_column_text(st, 8));
    ev->priorite = priorite_depuis_nom((const char *)sqlite3_column_text(st, 9));
    ev->source = colonne(a, st, 10);
    ev->sequence = sqlite3_column_int(st, 11);
    ev->annule = sqlite3_column_int(st, 12) != 0;
    ev->exception = sqlite3_column_int(st, 13) != 0;
    ev->occurrence = sqlite3_column_int64(st, 14);
    ev->retenu = sqlite3_column_int(st, 15) != 0;
    return (ev->uid && ev->titre && ev->lieu && ev->source) ? SM_OK : SM_ERR_MEMOIRE;
}

/* Lit les lignes de st (déjà liée) en événements : au plus max. Finalise st. */
static int lire_evenements(Arene *a, sqlite3_stmt *st, size_t max, FicheEvenement **evts, size_t *nb)
{
    *evts = NULL;
    *nb = 0;
    FicheEvenement *t = NULL;
    size_t cap = 0, k = 0;
    int r, code = SM_OK;
    while (code == SM_OK && k < max && (r = sqlite3_step(st)) == SQLITE_ROW) {
        if (k == cap) {
            size_t nouvelle = cap == 0 ? 16 : cap * 2;
            if (nouvelle > max)
                nouvelle = max;
            FicheEvenement *n = arene_alloc_tableau(a, nouvelle, sizeof *n);
            if (n == NULL) {
                code = SM_ERR_MEMOIRE;
                break;
            }
            if (k > 0)
                memcpy(n, t, k * sizeof *n);
            t = n;
            cap = nouvelle;
        }
        code = lire_evenement(a, st, &t[k]);
        if (code == SM_OK)
            k++;
    }
    if (code == SM_OK && k < max && r != SQLITE_DONE)
        code = SM_ERR_BD;
    sqlite3_finalize(st);
    if (code != SM_OK)
        return code;
    *evts = t;
    *nb = k;
    return SM_OK;
}

static const char *const SQL_RESUME_COLONNES =
    "SELECT e.id, e.date_reception, e.expediteur, e.objet, e.statut,"
    " (SELECT COUNT(*) FROM pieces_jointes p WHERE p.email_id = e.id), e.suspect,"
    " e.expediteur_nom, e.ignore,"
    " (SELECT COUNT(*) FROM evenements v WHERE v.email_id = e.id AND v.annule = 0),"
    " c.categorie, c.etiquettes, c.confiance, c.justification, c.source, c.maj_le";

/* Filtre commun : ?1 statut (NULL : tous), ?2 catégorie (NULL : toutes), ?3 = 1 : les e-mails
 * jamais classés comptent aussi (filtre INCONNU). */
static const char *const SQL_FILTRE =
    " FROM emails e LEFT JOIN classifications c ON c.email_id = e.id"
    " WHERE (?1 IS NULL OR e.statut = ?1)"
    " AND (?2 IS NULL OR c.categorie = ?2 OR (?3 = 1 AND c.categorie IS NULL))";

static void lier_filtre(sqlite3_stmt *st, const char *statut, int categorie)
{
    lier_texte(st, 1, statut);
    if (categorie < 0)
        sqlite3_bind_null(st, 2);
    else
        sqlite3_bind_text(st, 2, categorie_nom((Categorie)categorie), -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 3, categorie == CAT_INCONNU);
}

static int compter_filtre(sqlite3 *bd, const char *statut, int categorie, int64_t *total)
{
    char sql[512];
    snprintf(sql, sizeof sql, "SELECT COUNT(*)%s", SQL_FILTRE);
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, sql, -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    lier_filtre(st, statut, categorie);
    int code = SM_ERR_BD;
    if (sqlite3_step(st) == SQLITE_ROW) {
        *total = sqlite3_column_int64(st, 0);
        code = SM_OK;
    }
    sqlite3_finalize(st);
    return code;
}

/* Recherche sans borne de limite (stockage_lister accepte plus de 1000 lignes). */
static int chercher(Stockage *s, const char *statut, int categorie, int64_t decalage, int64_t limite,
                    Arene *a, ResumeEmail **res, size_t *nb, int64_t *total_sortie)
{
    *res = NULL;
    *nb = 0;
    int64_t total = 0;
    int code = compter_filtre(s->bd, statut, categorie, &total);
    if (code != SM_OK)
        return code;
    if (total_sortie != NULL)
        *total_sortie = total;
    int64_t reste = total > decalage ? total - decalage : 0;
    if (reste > limite)
        reste = limite;
    if (reste == 0)
        return SM_OK;
    ResumeEmail *tab = arene_alloc_tableau(a, (size_t)reste, sizeof *tab);
    if (tab == NULL)
        return SM_ERR_MEMOIRE;
    char sql[1024];
    snprintf(sql, sizeof sql, "%s%s ORDER BY e.id DESC LIMIT ?4 OFFSET ?5", SQL_RESUME_COLONNES, SQL_FILTRE);
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, sql, -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    lier_filtre(st, statut, categorie);
    sqlite3_bind_int64(st, 4, reste);
    sqlite3_bind_int64(st, 5, decalage);
    size_t k = 0;
    int r = SQLITE_DONE;
    while (code == SM_OK && k < (size_t)reste && (r = sqlite3_step(st)) == SQLITE_ROW) {
        ResumeEmail *e = &tab[k];
        e->id = sqlite3_column_int64(st, 0);
        e->date_reception = sqlite3_column_int64(st, 1);
        e->expediteur = colonne(a, st, 2);
        e->objet = colonne(a, st, 3);
        e->statut = colonne(a, st, 4);
        e->nb_pieces = sqlite3_column_int(st, 5);
        e->suspect = sqlite3_column_int(st, 6) != 0;
        e->expediteur_nom = colonne(a, st, 7);
        e->ignore = sqlite3_column_int(st, 8) != 0;
        e->nb_evenements = (size_t)sqlite3_column_int64(st, 9);
        if (e->expediteur == NULL || e->objet == NULL || e->statut == NULL || e->expediteur_nom == NULL)
            code = SM_ERR_MEMOIRE;
        else
            code = lire_classification(a, st, 10, &e->classification);
        if (code == SM_OK)
            k++;
    }
    sqlite3_finalize(st);
    if (code != SM_OK)
        return code;
    if (r != SQLITE_DONE && r != SQLITE_ROW)
        return SM_ERR_BD;
    *res = tab;
    *nb = k;
    return SM_OK;
}

int stockage_lister(Stockage *s, int n, Arene *a, ResumeEmail **res, size_t *nb)
{
    *res = NULL;
    *nb = 0;
    if (n <= 0)
        return SM_OK;
    return chercher(s, NULL, -1, 0, n, a, res, nb, NULL);
}

int stockage_chercher(Stockage *s, const FiltreEmails *f, Arene *a, ResumeEmail **res, size_t *nb,
                      int64_t *total)
{
    if (res != NULL)
        *res = NULL;
    if (nb != NULL)
        *nb = 0;
    if (s == NULL || f == NULL || a == NULL || res == NULL || nb == NULL)
        return SM_ERR_ARGUMENT;
    if ((f->statut != NULL && !dans_liste(f->statut, STATUTS, NB(STATUTS)))
        || (f->categorie != -1 && !categorie_valide(f->categorie))
        || f->decalage < 0 || f->limite < 1 || f->limite > 1000)
        return SM_ERR_ARGUMENT;
    return chercher(s, f->statut, f->categorie, f->decalage, f->limite, a, res, nb, total);
}

int stockage_compter_categories(Stockage *s, int64_t depuis, int64_t comptes[CAT_NB])
{
    for (int i = 0; i < CAT_NB; i++)
        comptes[i] = 0;
    if (s == NULL)
        return SM_ERR_ARGUMENT;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "SELECT COALESCE(c.categorie, 'INCONNU'), COUNT(*) FROM emails e"
                                  " LEFT JOIN classifications c ON c.email_id = e.id"
                                  " WHERE e.date_reception > ? GROUP BY 1", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, depuis);
    int r;
    while ((r = sqlite3_step(st)) == SQLITE_ROW) {
        Categorie c;
        const unsigned char *nom = sqlite3_column_text(st, 0);
        if (nom == NULL || categorie_depuis_nom((const char *)nom, &c) != SM_OK)
            c = CAT_INCONNU;
        comptes[c] += sqlite3_column_int64(st, 1);
    }
    sqlite3_finalize(st);
    return r == SQLITE_DONE ? SM_OK : SM_ERR_BD;
}

int64_t stockage_fin_effective(const FicheEvenement *e)
{
    if (e == NULL)
        return 0;
    return e->fin <= e->debut && e->journee && e->debut <= INT64_MAX - 86400 ? e->debut + 86400 : e->fin;
}

int stockage_evenements_a_venir(Stockage *s, int64_t maintenant, int64_t horizon, Arene *a,
                                FicheEvenement **evts, size_t *nb)
{
    if (evts != NULL)
        *evts = NULL;
    if (nb != NULL)
        *nb = 0;
    if (s == NULL || a == NULL || evts == NULL || nb == NULL)
        return SM_ERR_ARGUMENT;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "SELECT " COLONNES_EVENEMENT " FROM evenements"
                                  " WHERE annule = 0 AND type IN ('examen', 'devoir') AND debut <= ?2"
                                  " AND ((fin IS NOT NULL AND fin > debut AND fin > ?1)"
                                  "      OR ((fin IS NULL OR fin <= debut)"
                                  "          AND (debut >= ?1 OR (journee = 1 AND debut > ?1 - 86400))))"
                                  " ORDER BY debut, id LIMIT 500", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, maintenant);
    sqlite3_bind_int64(st, 2, horizon);
    return lire_evenements(a, st, 500, evts, nb);
}

/* ---- Calendrier, résumé du jour, journal des alertes (phase 5) ---- */

int stockage_evenements_plage(Stockage *s, int64_t debut, int64_t fin, Arene *a, FicheEvenement **evts,
                              size_t *nb)
{
    if (evts != NULL)
        *evts = NULL;
    if (nb != NULL)
        *nb = 0;
    if (s == NULL || a == NULL || evts == NULL || nb == NULL || fin <= debut)
        return SM_ERR_ARGUMENT;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "SELECT " COLONNES_EVENEMENT " FROM evenements WHERE debut < ?2"
                                  " AND ((fin IS NOT NULL AND fin > debut AND fin > ?1)"
                                  "      OR ((fin IS NULL OR fin <= debut) AND debut >= ?1))"
                                  " ORDER BY debut, id LIMIT ?3", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, debut);
    sqlite3_bind_int64(st, 2, fin);
    sqlite3_bind_int(st, 3, STOCKAGE_PLAGE_MAX);
    return lire_evenements(a, st, STOCKAGE_PLAGE_MAX, evts, nb);
}

int stockage_evenements_actifs(Stockage *s, Arene *a, FicheEvenement **evts, size_t *nb)
{
    if (evts != NULL)
        *evts = NULL;
    if (nb != NULL)
        *nb = 0;
    if (s == NULL || a == NULL || evts == NULL || nb == NULL)
        return SM_ERR_ARGUMENT;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "SELECT " COLONNES_EVENEMENT " FROM evenements WHERE annule = 0"
                                  " ORDER BY debut, id LIMIT ?", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int(st, 1, STOCKAGE_PLAGE_MAX);
    return lire_evenements(a, st, STOCKAGE_PLAGE_MAX, evts, nb);
}

int stockage_obtenir_evenement(Stockage *s, int64_t id, Arene *a, FicheEvenement **ev)
{
    if (ev != NULL)
        *ev = NULL;
    if (s == NULL || a == NULL || ev == NULL)
        return SM_ERR_ARGUMENT;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "SELECT " COLONNES_EVENEMENT " FROM evenements WHERE id = ?", -1, &st, NULL)
        != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id);
    size_t nb = 0;
    int code = lire_evenements(a, st, 1, ev, &nb);
    if (code == SM_OK && nb == 0)
        code = SM_ERR_INTROUVABLE;
    return code;
}

int stockage_modifier_evenement(Stockage *s, int64_t id, const EnregistrementEvenement *ev)
{
    if (s == NULL || ev == NULL || ev->titre == NULL || (int)ev->priorite < (int)PRIO_HAUTE
        || (int)ev->priorite > (int)PRIO_BASSE)
        return SM_ERR_ARGUMENT;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "UPDATE evenements SET titre = ?2, lieu = ?3, debut = ?4, fin = ?5,"
                                  " journee = ?6, priorite = ?7, source = 'utilisateur', maj_le = ?8"
                                  " WHERE id = ?1", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id);
    sqlite3_bind_text(st, 2, ev->titre, -1, SQLITE_TRANSIENT);
    lier_texte_ou_null(st, 3, ev->lieu);
    sqlite3_bind_int64(st, 4, ev->debut);
    if (ev->fin > ev->debut)
        sqlite3_bind_int64(st, 5, ev->fin);
    else
        sqlite3_bind_null(st, 5);
    sqlite3_bind_int(st, 6, ev->journee ? 1 : 0);
    sqlite3_bind_text(st, 7, priorite_nom(ev->priorite), -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 8, pf_maintenant());
    int changes = 0;
    int code = executer_maj(s->bd, st, &changes);
    return code == SM_OK && changes == 0 ? SM_ERR_INTROUVABLE : code;
}

int stockage_compter_categories_entre(Stockage *s, int64_t debut, int64_t fin, int64_t comptes[CAT_NB])
{
    for (int i = 0; i < CAT_NB; i++)
        comptes[i] = 0;
    if (s == NULL)
        return SM_ERR_ARGUMENT;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "SELECT COALESCE(c.categorie, 'INCONNU'), COUNT(*) FROM emails e"
                                  " LEFT JOIN classifications c ON c.email_id = e.id"
                                  " WHERE e.date_reception >= ? AND e.date_reception < ? GROUP BY 1",
                           -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, debut);
    sqlite3_bind_int64(st, 2, fin);
    int r;
    while ((r = sqlite3_step(st)) == SQLITE_ROW) {
        Categorie c;
        const unsigned char *nom = sqlite3_column_text(st, 0);
        if (nom == NULL || categorie_depuis_nom((const char *)nom, &c) != SM_OK)
            c = CAT_INCONNU;
        comptes[c] += sqlite3_column_int64(st, 1);
    }
    sqlite3_finalize(st);
    return r == SQLITE_DONE ? SM_OK : SM_ERR_BD;
}

int stockage_lister_alertes(Stockage *s, int64_t decalage, int limite, Arene *a, AlerteJournal **t,
                            size_t *nb, int64_t *total)
{
    if (t != NULL)
        *t = NULL;
    if (nb != NULL)
        *nb = 0;
    if (s == NULL || a == NULL || t == NULL || nb == NULL || decalage < 0 || limite < 1 || limite > 1000)
        return SM_ERR_ARGUMENT;
    if (total != NULL) {
        long long n = 0;
        if (lire_entier(s->bd, "SELECT COUNT(*) FROM alertes_securite", &n) != SM_OK)
            return SM_ERR_BD;
        *total = n;
    }
    AlerteJournal *x = arene_alloc_tableau(a, (size_t)limite, sizeof *x);
    if (x == NULL)
        return SM_ERR_MEMOIRE;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "SELECT a.id, a.email_id, a.couche, a.regle, a.gravite, a.detail, a.date,"
                                  " e.objet FROM alertes_securite a LEFT JOIN emails e ON e.id = a.email_id"
                                  " ORDER BY a.id DESC LIMIT ? OFFSET ?", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int(st, 1, limite);
    sqlite3_bind_int64(st, 2, decalage);
    size_t k = 0;
    int r = SQLITE_DONE, code = SM_OK;
    while (k < (size_t)limite && (r = sqlite3_step(st)) == SQLITE_ROW) {
        AlerteJournal *l = &x[k];
        l->id = sqlite3_column_int64(st, 0);
        l->email_id = sqlite3_column_type(st, 1) == SQLITE_NULL ? 0 : sqlite3_column_int64(st, 1);
        l->couche = colonne(a, st, 2);
        l->regle = colonne(a, st, 3);
        l->gravite = colonne(a, st, 4);
        l->detail = colonne(a, st, 5);
        l->date = sqlite3_column_int64(st, 6);
        l->objet = l->email_id != 0 ? colonne(a, st, 7) : NULL;
        if (!l->couche || !l->regle || !l->gravite || !l->detail || (l->email_id != 0 && !l->objet)) {
            code = SM_ERR_MEMOIRE;
            break;
        }
        k++;
    }
    sqlite3_finalize(st);
    if (code != SM_OK)
        return code;
    if (r != SQLITE_ROW && r != SQLITE_DONE)
        return SM_ERR_BD;
    *t = x;
    *nb = k;
    return SM_OK;
}

/* ---- Rattrapage du classement ---- */

static int categorie_actuelle(sqlite3 *bd, int64_t id, int *connue, Categorie *c);

int stockage_non_classes(Stockage *s, int64_t apres, int n, Arene *a, EmailNonClasse **t, size_t *nb)
{
    if (t != NULL)
        *t = NULL;
    if (nb != NULL)
        *nb = 0;
    if (s == NULL || a == NULL || t == NULL || nb == NULL || n < 1 || n > 1000)
        return SM_ERR_ARGUMENT;
    EmailNonClasse *x = arene_alloc_tableau(a, (size_t)n, sizeof *x);
    if (x == NULL)
        return SM_ERR_MEMOIRE;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "SELECT e.id, e.expediteur, e.expediteur_nom, e.domaine, e.objet, e.extrait,"
                                  " e.statut, e.suspect FROM emails e WHERE e.id > ? AND NOT EXISTS"
                                  " (SELECT 1 FROM classifications c WHERE c.email_id = e.id)"
                                  " ORDER BY e.id LIMIT ?", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, apres);
    sqlite3_bind_int(st, 2, n);
    size_t k = 0;
    int r = SQLITE_DONE, code = SM_OK;
    while (k < (size_t)n && (r = sqlite3_step(st)) == SQLITE_ROW) {
        EmailNonClasse *e = &x[k];
        e->id = sqlite3_column_int64(st, 0);
        e->expediteur = colonne(a, st, 1);
        e->expediteur_nom = colonne(a, st, 2);
        e->domaine = colonne(a, st, 3);
        e->objet = colonne(a, st, 4);
        e->extrait = colonne(a, st, 5);
        e->statut = colonne(a, st, 6);
        e->suspect = sqlite3_column_int(st, 7) != 0;
        if (!e->expediteur || !e->expediteur_nom || !e->domaine || !e->objet || !e->extrait || !e->statut) {
            code = SM_ERR_MEMOIRE;
            break;
        }
        k++;
    }
    sqlite3_finalize(st);
    if (code != SM_OK)
        return code;
    if (r != SQLITE_ROW && r != SQLITE_DONE)
        return SM_ERR_BD;
    *t = x;
    *nb = k;
    return SM_OK;
}

int stockage_classer(Stockage *s, int64_t id, const Classification *c, const char *statut,
                     const int64_t *regles, size_t nb_regles)
{
    if (s == NULL || c == NULL || !classification_valide(c, "regle")
        || !dans_liste(statut, STATUTS, NB(STATUTS)) || (nb_regles > 0 && regles == NULL))
        return SM_ERR_ARGUMENT;
    if (executer(s->bd, "BEGIN IMMEDIATE") != SM_OK)
        return SM_ERR_BD;
    int64_t maintenant = pf_maintenant();
    int connue = 0;
    Categorie actuelle = CAT_INCONNU;
    int code = categorie_actuelle(s->bd, id, &connue, &actuelle);
    if (code == SM_OK && connue)
        code = SM_ERR_DOUBLON;
    if (code == SM_OK)
        code = inserer_classification(s->bd, id, c, "regle", maintenant);
    sqlite3_stmt *st = NULL;
    if (code == SM_OK) {
        if (sqlite3_prepare_v2(s->bd, "UPDATE emails SET statut = CASE WHEN statut IN ('quarantaine',"
                                      " 'a_verifier') THEN statut ELSE ?2 END WHERE id = ?1",
                               -1, &st, NULL) != SQLITE_OK) {
            code = SM_ERR_BD;
        } else {
            sqlite3_bind_int64(st, 1, id);
            sqlite3_bind_text(st, 2, statut, -1, SQLITE_TRANSIENT);
            code = executer_maj(s->bd, st, NULL);
        }
    }
    for (size_t i = 0; code == SM_OK && i < nb_regles; i++)
        code = compter_utilisation(s->bd, regles[i]);
    return terminer(s->bd, code);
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
    if (sqlite3_prepare_v2(bd, "SELECT nom, type_declare, verdict, taille, type_reel, raison_rejet"
                               " FROM pieces_jointes WHERE email_id = ? ORDER BY id", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id);
    size_t k = 0;
    while (k < f->nb_pieces && sqlite3_step(st) == SQLITE_ROW) {
        f->pieces[k].nom = colonne(a, st, 0);
        f->pieces[k].type_declare = colonne(a, st, 1);
        f->pieces[k].verdict = colonne(a, st, 2);
        f->pieces[k].taille = sqlite3_column_int64(st, 3);
        f->pieces[k].type_reel = colonne(a, st, 4);
        f->pieces[k].raison = colonne(a, st, 5);
        k++;
    }
    sqlite3_finalize(st);
    f->nb_pieces = k;
    return SM_OK;
}

static int lire_alertes(sqlite3 *bd, int64_t id, Arene *a, FicheAlerte **alertes, size_t *nb)
{
    *alertes = NULL;
    *nb = compter_lignes(bd, "SELECT COUNT(*) FROM alertes_securite WHERE email_id = ?", id);
    if (*nb == 0)
        return SM_OK;
    FicheAlerte *t = arene_alloc_tableau(a, *nb, sizeof *t);
    if (t == NULL) {
        *nb = 0;
        return SM_ERR_MEMOIRE;
    }
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "SELECT couche, regle, gravite, detail, date FROM alertes_securite"
                               " WHERE email_id = ? ORDER BY id", -1, &st, NULL) != SQLITE_OK) {
        *nb = 0;
        return SM_ERR_BD;
    }
    sqlite3_bind_int64(st, 1, id);
    size_t k = 0;
    while (k < *nb && sqlite3_step(st) == SQLITE_ROW) {
        t[k].couche = colonne(a, st, 0);
        t[k].regle = colonne(a, st, 1);
        t[k].gravite = colonne(a, st, 2);
        t[k].detail = colonne(a, st, 3);
        t[k].date = sqlite3_column_int64(st, 4);
        k++;
    }
    sqlite3_finalize(st);
    *alertes = t;
    *nb = k;
    return SM_OK;
}

int stockage_alertes_email(Stockage *s, int64_t id, Arene *a, FicheAlerte **alertes, size_t *nb)
{
    if (alertes != NULL)
        *alertes = NULL;
    if (nb != NULL)
        *nb = 0;
    if (s == NULL || a == NULL || alertes == NULL || nb == NULL)
        return SM_ERR_ARGUMENT;
    return lire_alertes(s->bd, id, a, alertes, nb);
}

int stockage_obtenir(Stockage *s, int64_t id, Arene *a, FicheEmail **fiche)
{
    *fiche = NULL;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd,
            "SELECT e.id, e.message_id, e.empreinte, e.expediteur, e.expediteur_nom, e.domaine,"
            " e.objet, e.date_envoi, e.date_reception, e.extrait, e.avertissements, e.statut,"
            " e.cree_le, e.suspect, e.ignore,"
            " c.categorie, c.etiquettes, c.confiance, c.justification, c.source, c.maj_le"
            " FROM emails e LEFT JOIN classifications c ON c.email_id = e.id WHERE e.id = ?",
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
    f->suspect = sqlite3_column_int(st, 13) != 0;
    f->ignore = sqlite3_column_int(st, 14) != 0;
    int code = lire_classification(a, st, 15, &f->classification);
    sqlite3_finalize(st);
    if (code == SM_OK && (f->message_id == NULL || f->empreinte == NULL || f->expediteur == NULL
                          || f->expediteur_nom == NULL || f->domaine == NULL || f->objet == NULL
                          || f->extrait == NULL || f->statut == NULL))
        code = SM_ERR_MEMOIRE;
    if (code == SM_OK)
        code = lire_pieces(s->bd, id, a, f);
    if (code == SM_OK)
        code = lire_alertes(s->bd, id, a, &f->alertes, &f->nb_alertes);
    if (code == SM_OK) {
        st = NULL;
        if (sqlite3_prepare_v2(s->bd, "SELECT " COLONNES_EVENEMENT " FROM evenements WHERE email_id = ?"
                                      " ORDER BY debut, id", -1, &st, NULL) != SQLITE_OK)
            code = SM_ERR_BD;
        else {
            sqlite3_bind_int64(st, 1, id);
            code = lire_evenements(a, st, STOCKAGE_EVENEMENTS_MAX, &f->evenements, &f->nb_evenements);
        }
    }
    if (code != SM_OK)
        return code;
    *fiche = f;
    return SM_OK;
}

int stockage_lire_reglage(Stockage *s, const char *cle, Arene *a, char **valeur)
{
    if (valeur != NULL)
        *valeur = NULL;
    if (s == NULL || cle == NULL || a == NULL || valeur == NULL)
        return SM_ERR_ARGUMENT;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "SELECT valeur FROM reglages WHERE cle = ?", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_text(st, 1, cle, -1, SQLITE_TRANSIENT);
    int r = sqlite3_step(st);
    int code = SM_OK;
    if (r == SQLITE_ROW) {
        *valeur = colonne(a, st, 0);
        if (*valeur == NULL)
            code = SM_ERR_MEMOIRE;
    } else {
        code = r == SQLITE_DONE ? SM_ERR_INTROUVABLE : SM_ERR_BD;
    }
    sqlite3_finalize(st);
    return code;
}

int stockage_ecrire_reglage(Stockage *s, const char *cle, const char *valeur)
{
    if (s == NULL || cle == NULL || valeur == NULL)
        return SM_ERR_ARGUMENT;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "INSERT INTO reglages (cle, valeur) VALUES (?, ?)"
                                  " ON CONFLICT (cle) DO UPDATE SET valeur = excluded.valeur",
                           -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_text(st, 1, cle, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, valeur, -1, SQLITE_TRANSIENT);
    return executer_insertion(s->bd, st) == SM_OK ? SM_OK : SM_ERR_BD;
}


int stockage_ecrire_reglages(Stockage *s, const char *const *cles, const char *const *valeurs, size_t nb)
{
    if (s == NULL || (nb > 0 && (cles == NULL || valeurs == NULL)))
        return SM_ERR_ARGUMENT;
    for (size_t i = 0; i < nb; i++)
        if (cles[i] == NULL)
            return SM_ERR_ARGUMENT;
    if (nb == 0)
        return SM_OK;
    if (executer(s->bd, "BEGIN IMMEDIATE") != SM_OK)
        return SM_ERR_BD;
    int code = SM_OK;
    for (size_t i = 0; code == SM_OK && i < nb; i++) {
        sqlite3_stmt *st = NULL;
        const char *sql = valeurs[i] != NULL
            ? "INSERT INTO reglages (cle, valeur) VALUES (?1, ?2)"
              " ON CONFLICT (cle) DO UPDATE SET valeur = excluded.valeur"
            : "DELETE FROM reglages WHERE cle = ?1";
        if (sqlite3_prepare_v2(s->bd, sql, -1, &st, NULL) != SQLITE_OK) {
            code = SM_ERR_BD;
            break;
        }
        sqlite3_bind_text(st, 1, cles[i], -1, SQLITE_TRANSIENT);
        if (valeurs[i] != NULL)
            sqlite3_bind_text(st, 2, valeurs[i], -1, SQLITE_TRANSIENT);
        code = executer_maj(s->bd, st, NULL);
    }
    return terminer(s->bd, code);
}
/* ---- Actions de l'étudiant (F14, F15) ---- */

#define JUSTIFICATION_UTILISATEUR "cat\xC3\xA9gorie choisie par l'\xC3\xA9tudiant"

/* Lit la catégorie actuelle de l'e-mail id (NULL en base : *connue = 0). SM_ERR_INTROUVABLE si
 * l'e-mail n'existe pas. */
static int categorie_actuelle(sqlite3 *bd, int64_t id, int *connue, Categorie *c)
{
    *connue = 0;
    *c = CAT_INCONNU;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "SELECT c.categorie FROM emails e LEFT JOIN classifications c"
                               " ON c.email_id = e.id WHERE e.id = ?", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id);
    int r = sqlite3_step(st);
    int code = r == SQLITE_ROW ? SM_OK : r == SQLITE_DONE ? SM_ERR_INTROUVABLE : SM_ERR_BD;
    if (r == SQLITE_ROW && sqlite3_column_type(st, 0) != SQLITE_NULL) {
        const unsigned char *nom = sqlite3_column_text(st, 0);
        if (nom != NULL && categorie_depuis_nom((const char *)nom, c) == SM_OK)
            *connue = 1;
    }
    sqlite3_finalize(st);
    return code;
}

static int marquer_traite(sqlite3 *bd, int64_t id, int ignorer)
{
    sqlite3_stmt *st = NULL;
    const char *sql = ignorer
        ? "UPDATE emails SET ignore = 1, statut = CASE WHEN statut = 'quarantaine' THEN statut"
          " ELSE 'traite' END WHERE id = ?"
        : "UPDATE emails SET statut = CASE WHEN statut = 'quarantaine' THEN statut"
          " ELSE 'traite' END WHERE id = ?";
    if (sqlite3_prepare_v2(bd, sql, -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id);
    int changes = 0;
    int code = executer_maj(bd, st, &changes);
    if (code == SM_OK && changes == 0)
        code = SM_ERR_INTROUVABLE;
    return code;
}

/* Retient les événements actifs de l'e-mail id (l'étudiant l'a classé SUSPECT). Ceux qui étaient
 * déjà annulés (supprimés, remplacés) ne sont pas retenus : ils ne reviendront pas. */
static int retenir_evenements(sqlite3 *bd, int64_t id, int64_t maintenant)
{
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "UPDATE evenements SET annule = 1, retenu = 1, maj_le = ?1"
                               " WHERE email_id = ?2 AND annule = 0", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, maintenant);
    sqlite3_bind_int64(st, 2, id);
    return executer_maj(bd, st, NULL);
}

/* Les événements retenus de l'e-mail id peuvent-ils devenir actifs ? Non en quarantaine, ni pour
 * un e-mail classé SUSPECT (ou jamais classé et marqué suspect). *expediteur : adresse de
 * l'expéditeur (malloc, NULL si absente), à libérer. */
static int etat_activation(sqlite3 *bd, int64_t id, int *possible, char **expediteur)
{
    *possible = 0;
    *expediteur = NULL;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "SELECT e.statut = 'quarantaine', e.suspect, c.categorie, e.expediteur"
                               " FROM emails e LEFT JOIN classifications c ON c.email_id = e.id"
                               " WHERE e.id = ?", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id);
    int r = sqlite3_step(st);
    int code = r == SQLITE_ROW ? SM_OK : r == SQLITE_DONE ? SM_ERR_INTROUVABLE : SM_ERR_BD;
    if (r == SQLITE_ROW) {
        const unsigned char *cat = sqlite3_column_text(st, 2);
        int suspect = cat != NULL ? strcmp((const char *)cat, categorie_nom(CAT_SUSPECT)) == 0
                                  : sqlite3_column_int(st, 1) != 0;
        *possible = sqlite3_column_int(st, 0) == 0 && !suspect;
        const unsigned char *exp = sqlite3_column_text(st, 3);
        int n = sqlite3_column_bytes(st, 3);
        if (exp != NULL && n > 0) {
            *expediteur = malloc((size_t)n + 1);
            if (*expediteur == NULL)
                code = SM_ERR_MEMOIRE;
            else {
                memcpy(*expediteur, exp, (size_t)n);
                (*expediteur)[n] = '\0';
            }
        }
    }
    sqlite3_finalize(st);
    return code;
}

/* Rend actifs les événements retenus de l'e-mail id, dans l'ordre d'enregistrement, avec les
 * règles de mise à jour (appliquer_mise_a_jour) : comme s'ils arrivaient maintenant. Les
 * annulations que l'e-mail portait n'ont pas été gardées : elles ne sont pas rejouées. Rien si
 * l'e-mail est en quarantaine ou SUSPECT. */
static int rendre_actifs(sqlite3 *bd, int64_t id, int64_t maintenant)
{
    int possible = 0;
    char *expediteur = NULL;
    int code = etat_activation(bd, id, &possible, &expediteur);
    /* Chaque tour fait passer une ligne à retenu = 0 : au plus un tour par événement de l'e-mail. */
    while (code == SM_OK && possible) {
        sqlite3_stmt *st = NULL;
        if (sqlite3_prepare_v2(bd, "SELECT id, uid, source, sequence, exception, occurrence"
                                   " FROM evenements WHERE email_id = ? AND retenu = 1"
                                   " ORDER BY id LIMIT 1", -1, &st, NULL) != SQLITE_OK) {
            code = SM_ERR_BD;
            break;
        }
        sqlite3_bind_int64(st, 1, id);
        int r = sqlite3_step(st);
        if (r != SQLITE_ROW) {
            sqlite3_finalize(st);
            code = r == SQLITE_DONE ? SM_OK : SM_ERR_BD;
            break;
        }
        int64_t id_ev = sqlite3_column_int64(st, 0);
        int perime = 0;
        code = appliquer_mise_a_jour(bd, id, expediteur, (const char *)sqlite3_column_text(st, 1),
                                     (const char *)sqlite3_column_text(st, 2), sqlite3_column_int(st, 4),
                                     sqlite3_column_int64(st, 5), sqlite3_column_int(st, 3), maintenant,
                                     &perime);
        sqlite3_finalize(st);
        if (code != SM_OK)
            break;
        st = NULL;
        if (sqlite3_prepare_v2(bd, "UPDATE evenements SET annule = ?1, retenu = 0, maj_le = ?2"
                                   " WHERE id = ?3 AND retenu = 1", -1, &st, NULL) != SQLITE_OK) {
            code = SM_ERR_BD;
            break;
        }
        sqlite3_bind_int(st, 1, perime ? 1 : 0);
        sqlite3_bind_int64(st, 2, maintenant);
        sqlite3_bind_int64(st, 3, id_ev);
        int changes = 0;
        code = executer_maj(bd, st, &changes);
        if (code == SM_OK && changes != 1)
            code = SM_ERR_BD;
    }
    free(expediteur);
    return code;
}

/* ---- Règles apprises (F16) ---- */

/* E-mails de l'adresse ?1 (casse ignorée) que l'étudiant a fait passer à la catégorie ?2 et qui y
 * sont encore : classification « utilisateur » de cette catégorie, et une correction vers elle qui
 * changeait vraiment la catégorie. Les e-mails signalés par le pare-feu ne comptent pas. */
#define SQL_CORRECTIONS_IDENTIQUES \
    "SELECT COUNT(*) FROM emails e JOIN classifications c ON c.email_id = e.id" \
    " WHERE e.expediteur = ?1 COLLATE NOCASE AND e.suspect = 0 AND c.categorie = ?2" \
    " AND c.source = 'utilisateur' AND EXISTS (SELECT 1 FROM corrections k WHERE k.email_id = e.id" \
    " AND k.nouvelle = ?2 AND (k.ancienne IS NULL OR k.ancienne <> k.nouvelle))"

#define ADRESSE_OCTETS_MAX 254

/* Adresse utilisable comme valeur de règle apprise : un « @ », ni espace ni contrôle. */
static int adresse_apprenable(const unsigned char *a, int n)
{
    if (a == NULL || n <= 0 || n > ADRESSE_OCTETS_MAX)
        return 0;
    int arobase = 0;
    for (int i = 0; i < n; i++) {
        if (a[i] <= 0x20 || a[i] == 0x7F)
            return 0;
        arobase += a[i] == '@';
    }
    return arobase == 1 && a[0] != '@' && a[n - 1] != '@';
}

/* Après la correction de l'e-mail id vers nouvelle (dans la transaction de
 * stockage_corriger_categorie) : propose une règle expediteur → nouvelle au
 * STOCKAGE_SEUIL_APPRENTISSAGE-ième e-mail corrigé de la même façon (voir stockage.h). */
static int proposer_regle(sqlite3 *bd, int64_t id, Categorie nouvelle, int64_t maintenant)
{
    if (nouvelle == CAT_SUSPECT || nouvelle == CAT_INCONNU)
        return SM_OK;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "SELECT lower(expediteur), suspect FROM emails WHERE id = ?", -1, &st, NULL)
        != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id);
    int r = sqlite3_step(st);
    char adresse[ADRESSE_OCTETS_MAX + 1] = "";
    int ok = 0;
    if (r == SQLITE_ROW && sqlite3_column_int(st, 1) == 0) {
        const unsigned char *t = sqlite3_column_text(st, 0);
        int n = sqlite3_column_bytes(st, 0);
        if (adresse_apprenable(t, n)) {
            memcpy(adresse, t, (size_t)n);
            adresse[n] = '\0';
            ok = 1;
        }
    }
    sqlite3_finalize(st);
    if (r != SQLITE_ROW && r != SQLITE_DONE)
        return SM_ERR_BD;
    if (!ok)
        return SM_OK;
    const char *cat = categorie_nom(nouvelle);
    st = NULL;
    if (sqlite3_prepare_v2(bd, SQL_CORRECTIONS_IDENTIQUES, -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_text(st, 1, adresse, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, cat, -1, SQLITE_STATIC);
    r = sqlite3_step(st);
    long long n = r == SQLITE_ROW ? sqlite3_column_int64(st, 0) : 0;
    sqlite3_finalize(st);
    if (r != SQLITE_ROW)
        return SM_ERR_BD;
    if (n < STOCKAGE_SEUIL_APPRENTISSAGE)
        return SM_OK;
    /* Une seule fois : ni si la règle existe (proposée, acceptée ou écrite par l'étudiant), ni si
     * l'étudiant a refusé cette proposition. */
    char refus[ADRESSE_OCTETS_MAX + 64];
    snprintf(refus, sizeof refus, "%s %s", cat, adresse);
    st = NULL;
    if (sqlite3_prepare_v2(bd, "INSERT OR IGNORE INTO regles (champ, valeur, categorie, origine,"
                               " utilisations, active, proposee, cree_le)"
                               " SELECT 'expediteur', ?1, ?2, 'apprise', 0, 0, 1, ?3"
                               " WHERE NOT EXISTS (SELECT 1 FROM regles WHERE champ = 'expediteur'"
                               "   AND valeur = ?1 COLLATE NOCASE AND categorie = ?2)"
                               " AND NOT EXISTS (SELECT 1 FROM reglages WHERE cle = ?4"
                               "   AND instr(char(10) || valeur || char(10), char(10) || ?5 || char(10)) > 0)",
                           -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_text(st, 1, adresse, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, cat, -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 3, maintenant);
    sqlite3_bind_text(st, 4, STOCKAGE_REGLES_REFUSEES, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 5, refus, -1, SQLITE_TRANSIENT);
    return executer_maj(bd, st, NULL);
}

int stockage_corriger_categorie(Stockage *s, int64_t id, Categorie nouvelle)
{
    if (s == NULL)
        return SM_ERR_ARGUMENT;
    if (!categorie_valide((int)nouvelle) || nouvelle == CAT_INCONNU)
        return SM_ERR_ARGUMENT;
    if (executer(s->bd, "BEGIN IMMEDIATE") != SM_OK)
        return SM_ERR_BD;
    int64_t maintenant = pf_maintenant();
    int connue = 0;
    Categorie ancienne = CAT_INCONNU;
    int code = categorie_actuelle(s->bd, id, &connue, &ancienne);
    sqlite3_stmt *st = NULL;
    if (code == SM_OK) {
        if (sqlite3_prepare_v2(s->bd, "INSERT INTO classifications (email_id, categorie, etiquettes,"
                                      " confiance, justification, source, maj_le)"
                                      " VALUES (?, ?, '[]', 1.0, ?, 'utilisateur', ?)"
                                      " ON CONFLICT (email_id) DO UPDATE SET categorie = excluded.categorie,"
                                      " confiance = 1.0, justification = excluded.justification,"
                                      " source = 'utilisateur', maj_le = excluded.maj_le",
                               -1, &st, NULL) != SQLITE_OK) {
            code = SM_ERR_BD;
        } else {
            sqlite3_bind_int64(st, 1, id);
            sqlite3_bind_text(st, 2, categorie_nom(nouvelle), -1, SQLITE_STATIC);
            sqlite3_bind_text(st, 3, JUSTIFICATION_UTILISATEUR, -1, SQLITE_STATIC);
            sqlite3_bind_int64(st, 4, maintenant);
            code = executer_insertion(s->bd, st);
        }
    }
    if (code == SM_OK) {
        st = NULL;
        if (sqlite3_prepare_v2(s->bd, "INSERT INTO corrections (email_id, ancienne, nouvelle, date)"
                                      " VALUES (?, ?, ?, ?)", -1, &st, NULL) != SQLITE_OK) {
            code = SM_ERR_BD;
        } else {
            sqlite3_bind_int64(st, 1, id);
            if (connue)
                sqlite3_bind_text(st, 2, categorie_nom(ancienne), -1, SQLITE_STATIC);
            else
                sqlite3_bind_null(st, 2);
            sqlite3_bind_text(st, 3, categorie_nom(nouvelle), -1, SQLITE_STATIC);
            sqlite3_bind_int64(st, 4, maintenant);
            code = executer_insertion(s->bd, st);
        }
    }
    if (code == SM_OK)
        code = marquer_traite(s->bd, id, 0);
    /* SUSPECT : les événements actifs sont retenus ; une autre catégorie rend actifs ceux qui
     * l'étaient. */
    if (code == SM_OK)
        code = nouvelle == CAT_SUSPECT ? retenir_evenements(s->bd, id, maintenant)
                                       : rendre_actifs(s->bd, id, maintenant);
    if (code == SM_OK)
        code = proposer_regle(s->bd, id, nouvelle, maintenant);
    if (code == SM_OK)
        code = executer(s->bd, "COMMIT");
    if (code != SM_OK) {
        executer(s->bd, "ROLLBACK");
        return code == SM_ERR_INTROUVABLE ? code : (code == SM_ERR_DOUBLON ? SM_ERR_BD : code);
    }
    return SM_OK;
}

int stockage_confirmer(Stockage *s, int64_t id)
{
    if (s == NULL)
        return SM_ERR_ARGUMENT;
    if (executer(s->bd, "BEGIN IMMEDIATE") != SM_OK)
        return SM_ERR_BD;
    int code = marquer_traite(s->bd, id, 0);
    if (code == SM_OK)
        code = rendre_actifs(s->bd, id, pf_maintenant());
    if (code == SM_OK)
        code = executer(s->bd, "COMMIT");
    if (code != SM_OK)
        executer(s->bd, "ROLLBACK");
    return code;
}

int stockage_ignorer(Stockage *s, int64_t id)
{
    return s != NULL ? marquer_traite(s->bd, id, 1) : SM_ERR_ARGUMENT;
}

int stockage_supprimer_evenement(Stockage *s, int64_t id_evenement)
{
    if (s == NULL)
        return SM_ERR_ARGUMENT;
    sqlite3_stmt *st = NULL;
    /* Un événement retenu supprimé ne redevient jamais actif. */
    if (sqlite3_prepare_v2(s->bd, "UPDATE evenements SET annule = 1, retenu = 0,"
                                  " maj_le = CASE WHEN annule = 1 AND retenu = 0 THEN maj_le ELSE ? END"
                                  " WHERE id = ?",
                           -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, pf_maintenant());
    sqlite3_bind_int64(st, 2, id_evenement);
    int changes = 0;
    int code = executer_maj(s->bd, st, &changes);
    if (code == SM_OK && changes == 0)
        code = SM_ERR_INTROUVABLE;
    return code;
}

int stockage_corrections_recentes(Stockage *s, int n, Arene *a, CorrectionRecente **c, size_t *nb)
{
    if (c != NULL)
        *c = NULL;
    if (nb != NULL)
        *nb = 0;
    if (s == NULL || a == NULL || c == NULL || nb == NULL || n < 0 || n > 1000)
        return SM_ERR_ARGUMENT;
    if (n == 0)
        return SM_OK;
    CorrectionRecente *t = arene_alloc_tableau(a, (size_t)n, sizeof *t);
    if (t == NULL)
        return SM_ERR_MEMOIRE;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "SELECT c.id, c.email_id, c.date, c.ancienne, c.nouvelle, e.objet_masque"
                                  " FROM corrections c JOIN emails e ON e.id = c.email_id"
                                  " WHERE COALESCE(e.objet_masque, '') <> '' AND e.suspect = 0"
                                  " ORDER BY c.id DESC LIMIT ?", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int(st, 1, n);
    size_t k = 0;
    int r = SQLITE_DONE;
    int code = SM_OK;
    while (k < (size_t)n && (r = sqlite3_step(st)) == SQLITE_ROW) {
        CorrectionRecente *x = &t[k];
        x->id = sqlite3_column_int64(st, 0);
        x->email_id = sqlite3_column_int64(st, 1);
        x->date = sqlite3_column_int64(st, 2);
        const unsigned char *ancienne = sqlite3_column_text(st, 3);
        x->ancienne = CAT_INCONNU;
        x->ancienne_connue = ancienne != NULL
                          && categorie_depuis_nom((const char *)ancienne, &x->ancienne) == SM_OK;
        const unsigned char *nouvelle = sqlite3_column_text(st, 4);
        if (nouvelle == NULL || categorie_depuis_nom((const char *)nouvelle, &x->nouvelle) != SM_OK)
            x->nouvelle = CAT_INCONNU;
        x->objet_masque = colonne(a, st, 5);
        if (x->objet_masque == NULL) {
            code = SM_ERR_MEMOIRE;
            break;
        }
        k++;
    }
    sqlite3_finalize(st);
    if (code != SM_OK)
        return code;
    if (r != SQLITE_DONE && r != SQLITE_ROW)
        return SM_ERR_BD;
    *c = t;
    *nb = k;
    return SM_OK;
}

/* ---- Règles ---- */

#define COLONNES_REGLE "id, champ, valeur, categorie, origine, utilisations, active, proposee"

/* Lit une ligne COLONNES_REGLE (colonne 8, si demandée : nombre de corrections). */
static int lire_regle(Arene *a, sqlite3_stmt *st, int avec_corrections, RegleStockee *x)
{
    memset(x, 0, sizeof *x);
    x->id = sqlite3_column_int64(st, 0);
    x->champ = colonne(a, st, 1);
    x->valeur = colonne(a, st, 2);
    const unsigned char *cat = sqlite3_column_text(st, 3);
    if (cat == NULL || categorie_depuis_nom((const char *)cat, &x->categorie) != SM_OK)
        x->categorie = CAT_INCONNU;
    x->origine = colonne(a, st, 4);
    x->utilisations = sqlite3_column_int64(st, 5);
    x->active = sqlite3_column_int(st, 6) != 0;
    x->proposee = sqlite3_column_int(st, 7) != 0;
    if (avec_corrections)
        x->corrections = sqlite3_column_int64(st, 8);
    return (x->champ && x->valeur && x->origine) ? SM_OK : SM_ERR_MEMOIRE;
}

/* Lit au plus total règles de st (déjà liée), puis finalise st. */
static int lire_regles(Arene *a, sqlite3_stmt *st, long long total, int avec_corrections, RegleStockee **r,
                       size_t *nb)
{
    RegleStockee *t = total > 0 ? arene_alloc_tableau(a, (size_t)total, sizeof *t) : NULL;
    if (total > 0 && t == NULL) {
        sqlite3_finalize(st);
        return SM_ERR_MEMOIRE;
    }
    size_t k = 0;
    int code = SM_OK, rc = SQLITE_DONE;
    while (k < (size_t)total && (rc = sqlite3_step(st)) == SQLITE_ROW) {
        code = lire_regle(a, st, avec_corrections, &t[k]);
        if (code != SM_OK)
            break;
        k++;
    }
    sqlite3_finalize(st);
    if (code != SM_OK)
        return code;
    if (rc != SQLITE_ROW && rc != SQLITE_DONE)
        return SM_ERR_BD;
    *r = t;
    *nb = k;
    return SM_OK;
}

int stockage_lister_regles(Stockage *s, int actives_seulement, Arene *a, RegleStockee **r, size_t *nb)
{
    if (r != NULL)
        *r = NULL;
    if (nb != NULL)
        *nb = 0;
    if (s == NULL || a == NULL || r == NULL || nb == NULL)
        return SM_ERR_ARGUMENT;
    const char *sql = actives_seulement
        ? "SELECT COUNT(*) FROM regles WHERE active = 1"
        : "SELECT COUNT(*) FROM regles";
    long long total = 0;
    if (lire_entier(s->bd, sql, &total) != SM_OK)
        return SM_ERR_BD;
    if (total <= 0)
        return SM_OK;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, actives_seulement
                ? "SELECT " COLONNES_REGLE " FROM regles WHERE active = 1 ORDER BY id"
                : "SELECT " COLONNES_REGLE " FROM regles ORDER BY id", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    return lire_regles(a, st, total, 0, r, nb);
}

int stockage_regles_proposees(Stockage *s, Arene *a, RegleStockee **r, size_t *nb)
{
    if (r != NULL)
        *r = NULL;
    if (nb != NULL)
        *nb = 0;
    if (s == NULL || a == NULL || r == NULL || nb == NULL)
        return SM_ERR_ARGUMENT;
    long long total = 0;
    if (lire_entier(s->bd, "SELECT COUNT(*) FROM regles WHERE proposee = 1", &total) != SM_OK)
        return SM_ERR_BD;
    if (total <= 0)
        return SM_OK;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "SELECT " COLONNES_REGLE ", (SELECT COUNT(*) FROM emails e"
                                  " JOIN classifications c ON c.email_id = e.id"
                                  " WHERE e.expediteur = r.valeur COLLATE NOCASE AND e.suspect = 0"
                                  " AND c.categorie = r.categorie AND c.source = 'utilisateur'"
                                  " AND EXISTS (SELECT 1 FROM corrections k WHERE k.email_id = e.id"
                                  " AND k.nouvelle = r.categorie"
                                  " AND (k.ancienne IS NULL OR k.ancienne <> k.nouvelle)))"
                                  " FROM regles r WHERE proposee = 1 ORDER BY id", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    return lire_regles(a, st, total, 1, r, nb);
}

int stockage_obtenir_regle(Stockage *s, int64_t id, Arene *a, RegleStockee **r)
{
    if (r != NULL)
        *r = NULL;
    if (s == NULL || a == NULL || r == NULL)
        return SM_ERR_ARGUMENT;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "SELECT " COLONNES_REGLE " FROM regles WHERE id = ?", -1, &st, NULL)
        != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id);
    RegleStockee *t = NULL;
    size_t nb = 0;
    int code = lire_regles(a, st, 1, 0, &t, &nb);
    if (code != SM_OK)
        return code;
    if (nb == 0)
        return SM_ERR_INTROUVABLE;
    *r = t;
    return SM_OK;
}

static const char *const CHAMPS_REGLE[] = { REGLE_CHAMP_EXPEDITEUR, REGLE_CHAMP_DOMAINE, REGLE_CHAMP_MOT_CLE };

static int valeur_regle_valide(const char *v)
{
    return v != NULL && v[0] != '\0' && strlen(v) <= STOCKAGE_REGLE_VALEUR_MAX;
}

/* Une autre règle (id <> exclure) du même champ, de même valeur (casse ignorée), de même catégorie ? */
static int regle_en_double(sqlite3 *bd, const char *champ, const char *valeur, const char *categorie,
                           int64_t exclure, int *double_)
{
    *double_ = 0;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "SELECT 1 FROM regles WHERE champ = ?1 AND valeur = ?2 COLLATE NOCASE"
                               " AND categorie = ?3 AND id <> ?4 LIMIT 1", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_text(st, 1, champ, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, valeur, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, categorie, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 4, exclure);
    int r = sqlite3_step(st);
    sqlite3_finalize(st);
    *double_ = r == SQLITE_ROW;
    return (r == SQLITE_ROW || r == SQLITE_DONE) ? SM_OK : SM_ERR_BD;
}

/* Si la règle id est une règle expediteur active, désactive les autres règles expediteur actives de
 * la même adresse (casse ignorée) : à score égal, la catégorie qui vient d'abord dans l'énumération
 * l'emporterait et la règle qu'on vient d'activer ne servirait jamais. Dans la transaction appelante. */
static int expediteur_seul_actif(sqlite3 *bd, int64_t id)
{
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "UPDATE regles SET active = 0 WHERE champ = 'expediteur' AND active = 1"
                               " AND id <> ?1 AND valeur = (SELECT valeur FROM regles WHERE id = ?1"
                               " AND champ = 'expediteur' AND active = 1) COLLATE NOCASE",
                           -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id);
    return executer_maj(bd, st, NULL);
}

int stockage_ajouter_regle(Stockage *s, const RegleClassement *r, int64_t *id)
{
    if (s == NULL || r == NULL || !dans_liste(r->champ, CHAMPS_REGLE, NB(CHAMPS_REGLE))
        || !valeur_regle_valide(r->valeur) || !categorie_valide((int)r->categorie))
        return SM_ERR_ARGUMENT;
    if (executer(s->bd, "BEGIN IMMEDIATE") != SM_OK)
        return SM_ERR_BD;
    int doublon = 0;
    int code = regle_en_double(s->bd, r->champ, r->valeur, categorie_nom(r->categorie), 0, &doublon);
    if (code == SM_OK && doublon)
        code = SM_ERR_DOUBLON;
    sqlite3_stmt *st = NULL;
    if (code == SM_OK) {
        if (sqlite3_prepare_v2(s->bd, "INSERT INTO regles (champ, valeur, categorie, origine, utilisations,"
                                      " active, proposee, cree_le) VALUES (?, ?, ?, 'manuelle', 0, 1, 0, ?)",
                               -1, &st, NULL) != SQLITE_OK) {
            code = SM_ERR_BD;
        } else {
            sqlite3_bind_text(st, 1, r->champ, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 2, r->valeur, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 3, categorie_nom(r->categorie), -1, SQLITE_STATIC);
            sqlite3_bind_int64(st, 4, pf_maintenant());
            code = executer_insertion(s->bd, st);
        }
    }
    int64_t nouveau = code == SM_OK ? sqlite3_last_insert_rowid(s->bd) : 0;
    if (code == SM_OK)
        code = expediteur_seul_actif(s->bd, nouveau);
    code = terminer(s->bd, code);
    if (code == SM_OK && id != NULL)
        *id = nouveau;
    return code;
}

/* Copie malloc d'un texte (NULL si la mémoire manque). */
static char *strdup_ou_null(const char *t)
{
    size_t n = strlen(t) + 1;
    char *c = malloc(n);
    if (c != NULL)
        memcpy(c, t, n);
    return c;
}

/* Champ, valeur et catégorie actuels de la règle id (malloc, à libérer). */
static int regle_actuelle(sqlite3 *bd, int64_t id, char **champ, char **valeur, char **categorie,
                          int *proposee)
{
    *champ = *valeur = *categorie = NULL;
    *proposee = 0;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(bd, "SELECT champ, valeur, categorie, proposee FROM regles WHERE id = ?", -1, &st,
                           NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id);
    int r = sqlite3_step(st);
    int code = r == SQLITE_ROW ? SM_OK : r == SQLITE_DONE ? SM_ERR_INTROUVABLE : SM_ERR_BD;
    if (r == SQLITE_ROW) {
        char **sorties[3] = { champ, valeur, categorie };
        for (int i = 0; i < 3 && code == SM_OK; i++) {
            const unsigned char *t = sqlite3_column_text(st, i);
            *sorties[i] = strdup_ou_null(t != NULL ? (const char *)t : "");
            if (*sorties[i] == NULL)
                code = SM_ERR_MEMOIRE;
        }
        *proposee = sqlite3_column_int(st, 3) != 0;
    }
    sqlite3_finalize(st);
    if (code != SM_OK) {
        free(*champ);
        free(*valeur);
        free(*categorie);
        *champ = *valeur = *categorie = NULL;
    }
    return code;
}

int stockage_modifier_regle(Stockage *s, int64_t id, const char *valeur, int categorie, int active)
{
    if (s == NULL || (valeur != NULL && !valeur_regle_valide(valeur))
        || (categorie != -1 && !categorie_valide(categorie)) || active < -1 || active > 1)
        return SM_ERR_ARGUMENT;
    if (executer(s->bd, "BEGIN IMMEDIATE") != SM_OK)
        return SM_ERR_BD;
    char *champ = NULL, *ancienne_valeur = NULL, *ancienne_cat = NULL;
    int proposee = 0;
    int code = regle_actuelle(s->bd, id, &champ, &ancienne_valeur, &ancienne_cat, &proposee);
    const char *cat = categorie != -1 ? categorie_nom((Categorie)categorie) : ancienne_cat;
    int doublon = 0;
    if (code == SM_OK)
        code = regle_en_double(s->bd, champ, valeur != NULL ? valeur : ancienne_valeur, cat, id, &doublon);
    if (code == SM_OK && doublon)
        code = SM_ERR_DOUBLON;
    sqlite3_stmt *st = NULL;
    if (code == SM_OK) {
        if (sqlite3_prepare_v2(s->bd, "UPDATE regles SET valeur = COALESCE(?2, valeur),"
                                      " categorie = COALESCE(?3, categorie), active = COALESCE(?4, active),"
                                      " proposee = 0, origine = CASE WHEN (?2 IS NOT NULL AND ?2 <> valeur)"
                                      " OR (?3 IS NOT NULL AND ?3 <> categorie) THEN 'manuelle' ELSE origine END"
                                      " WHERE id = ?1", -1, &st, NULL) != SQLITE_OK) {
            code = SM_ERR_BD;
        } else {
            sqlite3_bind_int64(st, 1, id);
            lier_texte(st, 2, valeur);
            lier_texte(st, 3, categorie != -1 ? cat : NULL);
            if (active != -1)
                sqlite3_bind_int(st, 4, active);
            else
                sqlite3_bind_null(st, 4);
            code = executer_maj(s->bd, st, NULL);
        }
    }
    if (code == SM_OK)
        code = expediteur_seul_actif(s->bd, id);
    free(champ);
    free(ancienne_valeur);
    free(ancienne_cat);
    return terminer(s->bd, code);
}

int stockage_supprimer_regle(Stockage *s, int64_t id)
{
    if (s == NULL)
        return SM_ERR_ARGUMENT;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "DELETE FROM regles WHERE id = ?", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_int64(st, 1, id);
    int changes = 0;
    int code = executer_maj(s->bd, st, &changes);
    return code == SM_OK && changes == 0 ? SM_ERR_INTROUVABLE : code;
}

int stockage_activer_regle(Stockage *s, int64_t id)
{
    if (s == NULL)
        return SM_ERR_ARGUMENT;
    if (executer(s->bd, "BEGIN IMMEDIATE") != SM_OK)
        return SM_ERR_BD;
    sqlite3_stmt *st = NULL;
    int changes = 0;
    int code = sqlite3_prepare_v2(s->bd, "UPDATE regles SET active = 1, proposee = 0 WHERE id = ?", -1, &st, NULL)
                       == SQLITE_OK ? SM_OK : SM_ERR_BD;
    if (code == SM_OK) {
        sqlite3_bind_int64(st, 1, id);
        code = executer_maj(s->bd, st, &changes);
    }
    if (code == SM_OK && changes == 0)
        code = SM_ERR_INTROUVABLE;
    if (code == SM_OK)
        code = expediteur_seul_actif(s->bd, id);
    return terminer(s->bd, code);
}

int stockage_refuser_regle(Stockage *s, int64_t id)
{
    if (s == NULL)
        return SM_ERR_ARGUMENT;
    if (executer(s->bd, "BEGIN IMMEDIATE") != SM_OK)
        return SM_ERR_BD;
    char *champ = NULL, *valeur = NULL, *cat = NULL;
    int proposee = 0;
    int code = regle_actuelle(s->bd, id, &champ, &valeur, &cat, &proposee);
    if (code == SM_OK && !proposee)
        code = SM_ERR_ARGUMENT;
    sqlite3_stmt *st = NULL;
    if (code == SM_OK) {
        if (sqlite3_prepare_v2(s->bd, "DELETE FROM regles WHERE id = ?", -1, &st, NULL) != SQLITE_OK) {
            code = SM_ERR_BD;
        } else {
            sqlite3_bind_int64(st, 1, id);
            code = executer_maj(s->bd, st, NULL);
        }
    }
    /* shortcut: la liste des refus grandit d'une ligne par refus, sans borne ; à purger si un
     * étudiant en accumule des milliers. */
    if (code == SM_OK) {
        st = NULL;
        if (sqlite3_prepare_v2(s->bd, "INSERT INTO reglages (cle, valeur) VALUES (?1, ?2 || ' ' || ?3)"
                                      " ON CONFLICT (cle) DO UPDATE SET valeur ="
                                      " CASE WHEN valeur = '' THEN excluded.valeur"
                                      " ELSE valeur || char(10) || excluded.valeur END",
                               -1, &st, NULL) != SQLITE_OK) {
            code = SM_ERR_BD;
        } else {
            sqlite3_bind_text(st, 1, STOCKAGE_REGLES_REFUSEES, -1, SQLITE_STATIC);
            sqlite3_bind_text(st, 2, cat, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 3, valeur, -1, SQLITE_TRANSIENT);
            code = executer_maj(s->bd, st, NULL);
        }
    }
    free(champ);
    free(valeur);
    free(cat);
    return terminer(s->bd, code);
}

/* ---- Cache de l'IA ---- */

static int cle_cache_valide(const char *cle)
{
    if (cle == NULL)
        return 0;
    size_t n = 0;
    for (; cle[n] != '\0'; n++) {
        if (n >= STOCKAGE_CACHE_CLE_MAX)
            return 0;
        char c = cle[n];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return 0;
    }
    return n > 0;
}

int stockage_cache_ia_lire(Stockage *s, const char *cle, Arene *a, char **json)
{
    if (json != NULL)
        *json = NULL;
    if (s == NULL || a == NULL || json == NULL || !cle_cache_valide(cle))
        return SM_ERR_ARGUMENT;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "SELECT reponse FROM cache_ia WHERE empreinte_prompt = ?", -1, &st,
                           NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_text(st, 1, cle, -1, SQLITE_TRANSIENT);
    int r = sqlite3_step(st);
    int code = r == SQLITE_DONE ? SM_ERR_INTROUVABLE : SM_ERR_BD;
    if (r == SQLITE_ROW) {
        *json = colonne(a, st, 0);
        code = *json != NULL ? SM_OK : SM_ERR_MEMOIRE;
    }
    sqlite3_finalize(st);
    return code;
}

int stockage_cache_ia_ecrire(Stockage *s, const char *cle, const char *json)
{
    if (s == NULL || !cle_cache_valide(cle) || json == NULL)
        return SM_ERR_ARGUMENT;
    size_t n = strlen(json);
    if (n == 0 || n > STOCKAGE_CACHE_REPONSE_MAX)
        return SM_ERR_ARGUMENT;
    const char *fin = NULL;
    cJSON *v = cJSON_ParseWithLengthOpts(json, n, &fin, 0);
    int valide = v != NULL && (cJSON_IsObject(v) || cJSON_IsArray(v));
    cJSON_Delete(v);
    /* Rien d'autre que des blancs après la valeur (« {} {} » est refusé). */
    for (; valide && fin != NULL && fin < json + n; fin++)
        if (*fin != ' ' && *fin != '\t' && *fin != '\r' && *fin != '\n')
            valide = 0;
    if (!valide)
        return SM_ERR_ARGUMENT;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(s->bd, "INSERT INTO cache_ia (empreinte_prompt, reponse, date) VALUES (?, ?, ?)"
                                  " ON CONFLICT (empreinte_prompt) DO UPDATE SET reponse = excluded.reponse,"
                                  " date = excluded.date", -1, &st, NULL) != SQLITE_OK)
        return SM_ERR_BD;
    sqlite3_bind_text(st, 1, cle, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, json, (int)n, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, pf_maintenant());
    return executer_insertion(s->bd, st) == SM_OK ? SM_OK : SM_ERR_BD;
}
