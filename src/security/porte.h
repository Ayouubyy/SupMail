/*
 * porte.h — porte d'entrée (cahier des charges §7.1), couche « porte ».
 *
 * Contrôles faits sur l'e-mail déjà analysé (la taille du fichier, 25 Mo, et la profondeur MIME,
 * 10 niveaux, sont vérifiées avant, dans traitement.c et mime.c) :
 *   - « pj_trop_grosse » (haute) : une pièce jointe dont la taille décodée dépasse pj_max ;
 *   - « trop_de_pj » (haute) : plus de nb_pj_max pièces jointes, images en ligne comprises (sinon
 *     un Content-ID suffirait à passer la limite) et pièces des messages transférés comprises ;
 *   - « entetes_manquants » (haute) : pas de From avec une adresse lisible (Email.de_adresse vide),
 *     ou ni Date (lisible ou non, mais non vide) ni X-SupMail-Recu (fichier de la macro seulement :
 *     une copie importée ne le croit pas). Message-ID n'est pas exigé (courrier interne Exchange).
 *     Les en-têtes reconstruits par la macro (AV_ENTETES_SYNTHETIQUES) passent toujours : un
 *     expéditeur Exchange sans adresse SMTP y donne « From: "Nom" <> ».
 *
 * Chaque règle ajoute au plus une alerte. Le détail ne donne que des rangs, des nombres et des noms
 * d'en-têtes : jamais un nom de pièce, une adresse ou un objet.
 */
#ifndef SUPMAIL_PORTE_H
#define SUPMAIL_PORTE_H

#include <stddef.h>
#include <stdint.h>

#include "mime/email.h"
#include "security/rapport.h"

#define PORTE_PJ_MAX_DEFAUT    ((uint64_t)20 * 1024 * 1024)  /* 20 Mio par pièce jointe */
#define PORTE_NB_PJ_MAX_DEFAUT ((size_t)20)                  /* pièces jointes par e-mail */

typedef struct {
    uint64_t pj_max;      /* taille décodée maximale d'une pièce jointe, en octets */
    size_t   nb_pj_max;   /* nombre maximal de pièces jointes */
} ConfigPorte;

/*
 * Vérifie e et ajoute à alertes une alerte par règle enfreinte (couche "porte", gravité haute).
 * c NULL : valeurs par défaut (PORTE_PJ_MAX_DEFAUT, PORTE_NB_PJ_MAX_DEFAUT) ; sinon les valeurs
 * sont prises telles quelles (nb_pj_max = 0 : aucune pièce jointe admise).
 * SM_OK (alertes éventuellement ajoutées), SM_ERR_ARGUMENT (e ou alertes NULL), SM_ERR_MEMOIRE.
 */
int porte_verifier(const Email *e, const ConfigPorte *c, ListeAlertes *alertes);

#endif
