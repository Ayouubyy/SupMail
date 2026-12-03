/*
 * migrations.h — évolution du schéma de supmail.db, étape par étape.
 *
 * Interne au stockage SQLite : seuls stockage_sqlite.c et les tests l'incluent (le reste du
 * programme ne voit que stockage.h). La version du schéma est rangée dans PRAGMA user_version.
 *
 * Chaque étape fait passer la base de la version précédente à `version`. Pour ajouter une version,
 * il suffit d'ajouter { n, SCHEMA_Vn, completer } à la fin de la liste ETAPES de stockage_sqlite.c :
 * l'ouverture applique toute seule les étapes qui manquent.
 *
 * Une étape doit pouvoir être rejouée sur une base qui l'a déjà reçue (création concurrente d'une
 * base, voir test_stockage_creation_concurrente) : CREATE … IF NOT EXISTS, INSERT OR IGNORE. SQLite
 * n'a pas de « ADD COLUMN IF NOT EXISTS » : une étape qui ajoute des colonnes le fait dans sa
 * fonction `completer`, qui regarde d'abord si la colonne existe.
 */
#ifndef SUPMAIL_MIGRATIONS_H
#define SUPMAIL_MIGRATIONS_H

#include <stddef.h>

typedef struct sqlite3 sqlite3;

typedef struct {
    int         version;   /* version atteinte après cette étape (1, 2, 3…, croissantes) */
    const char *sql;       /* instructions de l'étape (sans PRAGMA user_version) */
    int       (*completer)(sqlite3 *bd);   /* facultatif (NULL) : appelée après sql, dans la même
                                              transaction ; renvoie SM_OK ou SM_ERR_BD */
} EtapeMigration;

/*
 * Amène la base à la version de la dernière étape.
 * - Déjà à jour : rien n'est écrit, aucun verrou d'écriture n'est pris.
 * - Sinon : BEGIN IMMEDIATE, puis user_version est RELUE sous ce verrou (un autre processus a pu
 *   créer ou migrer la base entre-temps), puis seules les étapes manquantes sont appliquées, chacune
 *   suivie de PRAGMA user_version, et tout est validé en une seule transaction.
 * SM_OK ; SM_ERR_BD si une étape échoue (rien n'est gardé) ou si la base vient d'une version plus
 * récente de SupMail.
 */
int migrations_appliquer(sqlite3 *bd, const EtapeMigration *etapes, size_t nb);

/* La table `table` a-t-elle une colonne `colonne` ? 1 oui, 0 non, -1 erreur. (Pour `completer`.) */
int migrations_colonne_existe(sqlite3 *bd, const char *table, const char *colonne);

#endif
