/*
 * ressources.c — fichiers du tableau de bord intégrés (voir ressources.h).
 *
 * Les fichiers eux-mêmes sont dans src/web/static/ (index.html, app.js, style.css) ; make les
 * transforme en chaînes C (outils/embarquer.c → ressources_integrees.h). Règles à garder en
 * les modifiant :
 *   - aucun script ni style en ligne (la politique CSP du serveur les bloque) ;
 *   - les données des e-mails ne sont insérées qu'avec textContent, jamais innerHTML ;
 *   - toute requête vers /api/ porte le jeton (meta « jeton ») dans X-SupMail-Jeton ;
 *   - rien de distant (ni police, ni image, ni script).
 * tests/test_ressources.c vérifie ces règles sur le contenu livré.
 */
#include "web/ressources.h"
#include "web/ressources_integrees.h"
#include "util/erreurs.h"

#include <string.h>

size_t ressources_nombre(void)
{
    return RESSOURCES_INTEGREES_NB;
}

const Ressource *ressource_numero(size_t i)
{
    return i < RESSOURCES_INTEGREES_NB ? &RESSOURCES_INTEGREES[i] : NULL;
}

const Ressource *ressource_trouver(const char *chemin, size_t n)
{
    if (chemin == NULL || RESSOURCES_INTEGREES_NB == 0)
        return NULL;
    if (n == 1 && chemin[0] == '/')
        return &RESSOURCES_INTEGREES[0];
    for (size_t i = 0; i < RESSOURCES_INTEGREES_NB; i++) {
        const char *c = RESSOURCES_INTEGREES[i].chemin;
        if (strlen(c) == n && memcmp(c, chemin, n) == 0)
            return &RESSOURCES_INTEGREES[i];
    }
    return NULL;
}

int ressource_assembler(const Ressource *r, const char *jeton, Chaine *sortie)
{
    if (r == NULL || sortie == NULL)
        return SM_ERR_ARGUMENT;
    const size_t n_marque = strlen(RESSOURCE_MARQUE_JETON);
    for (const char *const *m = r->morceaux; *m != NULL; m++) {
        const char *s = *m;
        const char *marque;
        while (jeton != NULL && (marque = strstr(s, RESSOURCE_MARQUE_JETON)) != NULL) {
            chaine_ajouter(sortie, s, (size_t)(marque - s));
            chaine_ajouter_texte(sortie, jeton);
            s = marque + n_marque;
        }
        chaine_ajouter_texte(sortie, s);
    }
    return sortie->echec ? SM_ERR_MEMOIRE : SM_OK;
}
