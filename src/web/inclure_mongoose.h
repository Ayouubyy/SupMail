/*
 * inclure_mongoose.h — à inclure à la place de mongoose.h.
 *
 * Sous Windows, mongoose.h remplace snprintf et vsnprintf par _snprintf et _vsnprintf, qui ne
 * terminent pas la chaîne quand elle est coupée, et strdup par _strdup : ces remplacements
 * sont annulés ici, pour le fichier qui l'inclut.
 *
 * mongoose_rendre_muet() coupe tout ce que mongoose écrit sur la sortie standard (journal par
 * défaut au niveau DEBUG, et vidage hexadécimal des requêtes illisibles, qui pourraient
 * contenir des données personnelles). À appeler avant de créer une boucle d'événements.
 */
#ifndef SUPMAIL_INCLURE_MONGOOSE_H
#define SUPMAIL_INCLURE_MONGOOSE_H

#include "mongoose.h"

#undef snprintf
#undef vsnprintf
#undef strdup

static inline void mongoose_ecrire_rien(char c, void *param)
{
    (void)c;
    (void)param;
}

static inline void mongoose_rendre_muet(void)
{
    mg_log_set(MG_LL_NONE);
    mg_log_set_fn(mongoose_ecrire_rien, NULL);
}

#endif
