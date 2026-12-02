/* avertissements.c — noms des avertissements (voir avertissements.h). */
#include "mime/avertissements.h"

static const char *const NOMS[] = {
    "AV_SANS_MESSAGE_ID",
    "AV_SANS_DATE",
    "AV_DATE_INVALIDE",
    "AV_CHARSET_INCONNU",
    "AV_UTF8_INVALIDE",
    "AV_FRONTIERE_NON_FERMEE",
    "AV_BASE64_INVALIDE",
    "AV_PLUSIEURS_FROM",
    "AV_ENTETES_SYNTHETIQUES",
    "AV_PJ_IGNOREE",
    "AV_CORPS_INDISPONIBLE",
    "AV_X_SUPMAIL_IGNORES",
};

void avertissements_texte(unsigned avertissements, Chaine *sortie)
{
    int premier = 1;
    for (unsigned i = 0; i < sizeof NOMS / sizeof NOMS[0]; i++) {
        if (!(avertissements & (1u << i)))
            continue;
        if (!premier)
            chaine_ajouter_octet(sortie, ',');
        chaine_ajouter_texte(sortie, NOMS[i]);
        premier = 0;
    }
    if (premier)
        chaine_ajouter_texte(sortie, "aucun");
}
