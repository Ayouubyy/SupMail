/*
 * migrations.h — évolution du schéma de supmail.db, étape par étape.
 *
 * Interne au stockage SQLite : seuls stockage_sqlite.c et les tests l'incluent (le reste du
 * programme ne voit que stockage.h). La version du schéma est rangée dans PRAGMA user_version.
 *
 * Chaque étape fait passer la base de la version précédente à `version`. Pour ajouter la v2
 * (phase 3), il suffit d'ajouter { 2, SCHEMA_V2 } à la fin de la liste ETAPES de
 * stockage_sqlite.c : l'ouverture applique toute seule les étapes qui manquent.
 */
#ifndef SUPMAIL_MIGRATIONS_H
#define SUPMAIL_MIGRATIONS_H

#include <stddef.h>

typedef struct sqlite3 sqlite3;

typedef struct {
    int         version;   /* version atteinte après cette étape (1, 2, 3…, croissantes) */
    const char *sql;       /* instructions de l'étape (sans PRAGMA user_version) */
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

#endif
