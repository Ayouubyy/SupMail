/* outils_test.h — aides partagées par les tests. */
#ifndef OUTILS_TEST_H
#define OUTILS_TEST_H

/* Crée un dossier neuf et vide sous $SUPMAIL_TMP (ou build/tmp) : <nom>-<n>-<aléa>.
 * Renvoie son chemin (à libérer avec free). */
char *mt_dossier_temp(const char *nom);

#endif
