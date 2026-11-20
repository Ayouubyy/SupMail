/* adresses.h — lecture du champ « From » (RFC 5322 §3.4). */
#ifndef SUPMAIL_ADRESSES_H
#define SUPMAIL_ADRESSES_H

#include "util/arene.h"

typedef struct {
    char *nom;       /* nom affiché, décodé en UTF-8, "" s'il n'y en a pas */
    char *adresse;   /* partie@domaine, domaine en minuscules */
    char *domaine;   /* en minuscules */
} Adresse;

/*
 * Lit la première adresse de la valeur brute d'un champ From.
 * Formes reconnues : « Nom <a@b> », « "Nom, Prénom" <a@b> », « a@b », « a@b (Nom) », « <a@b> ».
 * Plusieurs adresses : on garde la première et AV_PLUSIEURS_FROM est ajouté à *avert.
 * SM_ERR_FORMAT si aucune adresse partie@domaine n'est trouvée.
 */
int adresse_analyser_from(Arene *a, const char *valeur, Adresse *res, unsigned *avert);

#endif
