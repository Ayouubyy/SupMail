/*
 * ressources_integrees.h — contenu des fichiers du tableau de bord, à l'usage de ressources.c.
 *
 * Le tableau est défini dans un fichier C produit à la compilation par outils/embarquer.c à partir
 * de src/web/static/ (voir le Makefile) : on modifie les fichiers de src/web/static/, jamais le
 * fichier produit. RESSOURCES_INTEGREES[0] est index.html (servi aussi pour « / »).
 */
#ifndef SUPMAIL_RESSOURCES_INTEGREES_H
#define SUPMAIL_RESSOURCES_INTEGREES_H

#include <stddef.h>

#include "web/ressources.h"

extern const Ressource RESSOURCES_INTEGREES[];
extern const size_t RESSOURCES_INTEGREES_NB;

#endif
