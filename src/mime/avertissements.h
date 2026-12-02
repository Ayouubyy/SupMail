/*
 * avertissements.h — anomalies relevées pendant l'analyse d'un e-mail.
 *
 * Un avertissement ne fait jamais rejeter un e-mail : il est enregistré avec
 * lui, et la phase 2 (couches de sécurité) décidera de ce qu'il signifie.
 */
#ifndef SUPMAIL_AVERTISSEMENTS_H
#define SUPMAIL_AVERTISSEMENTS_H

#include "util/chaine.h"

enum {
    AV_SANS_MESSAGE_ID      = 1u << 0,
    AV_SANS_DATE            = 1u << 1,
    AV_DATE_INVALIDE        = 1u << 2,
    AV_CHARSET_INCONNU      = 1u << 3,
    AV_UTF8_INVALIDE        = 1u << 4,
    AV_FRONTIERE_NON_FERMEE = 1u << 5,
    AV_BASE64_INVALIDE      = 1u << 6,
    AV_PLUSIEURS_FROM       = 1u << 7,
    AV_ENTETES_SYNTHETIQUES = 1u << 8,
    AV_PJ_IGNOREE           = 1u << 9,
    AV_CORPS_INDISPONIBLE   = 1u << 10,  /* X-SupMail-Corps: indisponible (corps chiffré, illisible pour Outlook) */
    AV_X_SUPMAIL_IGNORES    = 1u << 11   /* fichier importé qui portait des en-têtes X-SupMail-* (ignorés) */
};

/* Ajoute à sortie la liste "AV_SANS_DATE,AV_UTF8_INVALIDE" (ordre des bits), ou "aucun". */
void avertissements_texte(unsigned avertissements, Chaine *sortie);

#endif
