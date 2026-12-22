/* outils_test.h — aides partagées par les tests. */
#ifndef OUTILS_TEST_H
#define OUTILS_TEST_H

/* Crée un dossier neuf et vide sous $SUPMAIL_TMP (ou build/tmp) : <nom>-<n>-<aléa>.
 * Renvoie son chemin (à libérer avec free). */
char *mt_dossier_temp(const char *nom);

/* Comme mt_dossier_temp, en chemin absolu (UTF-8) : pour les réglages qui en exigent un. */
char *mt_dossier_temp_absolu(const char *nom);

/* Ajoute à sortie un e-mail complet (From imbrique@supcom.tn, objet « Imbrique ») dont le
 * corps est fait de `niveaux` multiparts imbriqués, avec au fond une partie text/plain « fond ». */
#include "util/chaine.h"
void mt_message_imbrique(int niveaux, Chaine *sortie);

/* Analyse tests/fixtures/<nom> ; *code reçoit le code de mime_analyser. */
#include "mime/email.h"
Email *mt_charger_fixture(const char *nom, int *code);

/* Chemin tests/fixtures/<nom> (à libérer avec free). */
char *mt_chemin_fixture(const char *nom);

/* Ouvre une 2e connexion SQLite sur chemin et y prend un verrou exclusif (BEGIN EXCLUSIVE),
 * pour simuler une base occupée. mt_bd_liberer annule et ferme. */
typedef struct sqlite3 sqlite3;
sqlite3 *mt_bd_verrouiller(const char *chemin);
void mt_bd_liberer(sqlite3 *bd);

/* Recule la date de modification du fichier de `secondes` (comme une copie qui garde l'ancienne date). */
#include <stdint.h>
int mt_vieillir_fichier(const char *chemin, int64_t secondes);

/* Définit la variable d'environnement nom (valeur UTF-8) pour ce processus ; valeur NULL la retire.
 * Windows : _wputenv_s, donc visible par _wgetenv. Renvoie 0 si tout va bien. */
int mt_definir_env(const char *nom, const char *valeur);

/* POSIX : crée le lien symbolique lien → cible (cible peut ne pas exister). Windows : -1 (le test
 * concerné ne vaut que sous POSIX). */
int mt_lien_symbolique(const char *cible, const char *lien);

/* POSIX : crée le lien physique lien → cible (link). Windows : -1 (le test concerné ne vaut que
 * sous POSIX). */
int mt_lien_physique(const char *cible, const char *lien);

/* Met le fichier en lecture seule (attribut Windows / chmod 444). */
int mt_lecture_seule(const char *chemin);

/* Windows : ouvre le fichier en autorisant la lecture mais pas la suppression par d'autres,
 * comme un antivirus ou un éditeur. Renvoie NULL ailleurs (le test concerné ne vaut que sous Windows). */
void *mt_bloquer_suppression(const char *chemin);
void mt_debloquer(void *poignee);

/* Windows : ouvre le fichier sans aucun partage, pour qu'aucun autre ne puisse le lire (copie
 * impossible). Renvoie NULL ailleurs (sous POSIX, root lit tout : le test concerné est sauté).
 * Se libère avec mt_debloquer. */
void *mt_bloquer_lecture(const char *chemin);

#endif
