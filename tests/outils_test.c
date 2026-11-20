/* outils_test.c — aides partagées par les tests (voir outils_test.h). */
#include "outils_test.h"
#include "util/plateforme.h"

#include <stdio.h>
#include <stdlib.h>

char *mt_dossier_temp(const char *nom)
{
    static unsigned compteur = 0;
    const char *base = getenv("SUPMAIL_TMP");
    if (base == NULL || base[0] == '\0')
        base = "build/tmp";
    char feuille[256];
    snprintf(feuille, sizeof feuille, "%s-%u-%08x", nom, ++compteur, (unsigned)pf_aleatoire32());
    char *chemin = pf_joindre(base, feuille);
    if (chemin == NULL || pf_creer_dossiers(chemin) != 0) {
        fprintf(stderr, "mt_dossier_temp : impossible de créer %s\n", chemin ? chemin : feuille);
        exit(3);
    }
    return chemin;
}
