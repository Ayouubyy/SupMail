/*
 * ressources.h — fichiers du tableau de bord (index.html, app.js, style.css),
 * intégrés au programme sous forme de chaînes C : supmail.exe reste un seul fichier.
 *
 * Chaque fichier est une liste de morceaux (une ligne chacun, liste terminée par
 * NULL) : ISO C ne garantit pas les littéraux de plus de 4095 caractères.
 * index.html contient RESSOURCE_MARQUE_JETON, que le serveur remplace par son jeton.
 */
#ifndef SUPMAIL_RESSOURCES_H
#define SUPMAIL_RESSOURCES_H

#include <stddef.h>

#include "util/chaine.h"

#define RESSOURCE_MARQUE_JETON "{{JETON}}"

typedef struct {
    const char        *chemin;     /* "/index.html", "/app.js", "/style.css" */
    const char        *type;       /* valeur de l'en-tête Content-Type */
    const char *const *morceaux;   /* contenu, liste terminée par NULL */
} Ressource;

size_t ressources_nombre(void);
const Ressource *ressource_numero(size_t i);            /* NULL si i >= ressources_nombre() */

/* Ressource dont le chemin vaut exactement les n octets de chemin (« / » désigne
 * « /index.html ») ; NULL sinon. chemin n'a pas besoin d'être terminé par NUL. */
const Ressource *ressource_trouver(const char *chemin, size_t n);

/* Ajoute le contenu de r à sortie, chaque RESSOURCE_MARQUE_JETON remplacée par jeton
 * (laissée telle quelle si jeton vaut NULL). SM_OK, SM_ERR_ARGUMENT ou SM_ERR_MEMOIRE. */
int ressource_assembler(const Ressource *r, const char *jeton, Chaine *sortie);

#endif
