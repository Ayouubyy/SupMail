/* outils_test.h — aides partagées par les tests. */
#ifndef OUTILS_TEST_H
#define OUTILS_TEST_H

/* Crée un dossier neuf et vide sous $SUPMAIL_TMP (ou build/tmp) : <nom>-<n>-<aléa>.
 * Renvoie son chemin (à libérer avec free). */
char *mt_dossier_temp(const char *nom);

/* Ajoute à sortie un e-mail complet (From imbrique@supcom.tn, objet « Imbrique ») dont le
 * corps est fait de `niveaux` multiparts imbriqués, avec au fond une partie text/plain « fond ». */
#include "util/chaine.h"
void mt_message_imbrique(int niveaux, Chaine *sortie);

/* Analyse tests/fixtures/<nom> ; *code reçoit le code de mime_analyser. */
#include "mime/email.h"
Email *mt_charger_fixture(const char *nom, int *code);

/* Chemin tests/fixtures/<nom> (à libérer avec free). */
char *mt_chemin_fixture(const char *nom);

#endif
