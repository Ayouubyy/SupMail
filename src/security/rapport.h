/*
 * rapport.h — alertes produites par les couches de sécurité (cahier des charges §7).
 *
 * Chaque couche ajoute ses alertes à une même liste. La gravité la plus haute
 * décide du sort de l'e-mail : « haute » → quarantaine, « moyenne » → à vérifier,
 * « basse » → simple information. Le détail ne contient jamais de donnée
 * personnelle (pas d'objet, d'adresse ni de nom) : il finit dans la base et
 * peut être affiché.
 */
#ifndef SUPMAIL_RAPPORT_H
#define SUPMAIL_RAPPORT_H

#include <stddef.h>

#include "util/format.h"

typedef enum { GRAV_BASSE = 1, GRAV_MOYENNE = 2, GRAV_HAUTE = 3 } Gravite;

typedef struct {
    const char *couche;     /* chaîne statique : "porte", "pj", "extraction", "expediteur", "masquage" */
    const char *regle;      /* chaîne statique : "double_extension", "zip_ratio"… */
    Gravite     gravite;
    char        detail[160];
} AlerteSecu;

typedef struct {
    AlerteSecu *liste;
    size_t      nb;
    size_t      cap;
} ListeAlertes;

void alertes_init(ListeAlertes *l);

/* Ajoute une alerte ; couche et regle doivent être des chaînes statiques. Le détail
 * est tronqué à 159 octets. SM_OK ou SM_ERR_MEMOIRE. */
int alertes_ajouter(ListeAlertes *l, const char *couche, const char *regle, Gravite g,
                    const char *fmt, ...) SM_FORMAT_PRINTF(5, 6);

/* Gravité la plus haute de la liste, 0 si elle est vide. */
Gravite alertes_max(const ListeAlertes *l);

void alertes_liberer(ListeAlertes *l);

/* "basse", "moyenne" ou "haute". */
const char *gravite_texte(Gravite g);

#endif
