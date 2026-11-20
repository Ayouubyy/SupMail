/* erreurs.c — noms des codes de retour. */
#include "util/erreurs.h"

#include <stddef.h>

static const char *const NOMS[] = {
    "SM_OK",
    "SM_ERR_MEMOIRE",
    "SM_ERR_FORMAT",
    "SM_ERR_PROFONDEUR",
    "SM_ERR_LIMITE",
    "SM_ERR_TAILLE",
    "SM_ERR_ES",
    "SM_ERR_BD",
    "SM_ERR_DOUBLON",
    "SM_ERR_VERROU",
    "SM_ERR_INTROUVABLE",
    "SM_ERR_ARGUMENT",
};

const char *sm_code_texte(int code)
{
    if (code < 0 || (size_t)code >= sizeof NOMS / sizeof NOMS[0])
        return "SM_INCONNU";
    return NOMS[code];
}
