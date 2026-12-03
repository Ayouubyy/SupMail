/*
 * ressources.c — fichiers du tableau de bord intégrés (voir ressources.h).
 *
 * Page provisoire : la vraie interface (blocs Nouveautés, À faire, À vérifier,
 * Quarantaine) arrive au tour 2 de la phase 3. Règles à garder en l'écrivant :
 *   - aucun script ni style en ligne (la politique CSP du serveur les bloque) ;
 *   - les données des e-mails ne sont insérées qu'avec textContent, jamais innerHTML ;
 *   - toute requête vers /api/ porte le jeton (meta « jeton ») dans X-SupMail-Jeton ;
 *   - rien de distant (ni police, ni image, ni script).
 * Accents : en séquences \xC3\x.. (couper la chaîne si un chiffre hexadécimal suit).
 */
#include "web/ressources.h"
#include "util/erreurs.h"

#include <string.h>

static const char *const INDEX_HTML[] = {
    "<!DOCTYPE html>\n",
    "<html lang=\"fr\">\n",
    "<head>\n",
    "<meta charset=\"utf-8\">\n",
    "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n",
    "<meta name=\"jeton\" content=\"" RESSOURCE_MARQUE_JETON "\">\n",
    "<title>SupMail \xE2\x80\x93 tableau de bord</title>\n",
    "<link rel=\"stylesheet\" href=\"/style.css\">\n",
    "<script src=\"/app.js\" defer></script>\n",
    "</head>\n",
    "<body>\n",
    "<header><h1>SupMail</h1></header>\n",
    "<main>\n",
    "<p id=\"etat\">Le tableau de bord arrive bient\xC3\xB4t.</p>\n",
    "</main>\n",
    "</body>\n",
    "</html>\n",
    NULL
};

static const char *const APP_JS[] = {
    "\"use strict\";\n",
    "(function () {\n",
    "  var meta = document.querySelector('meta[name=\"jeton\"]');\n",
    "  var jeton = meta ? meta.getAttribute(\"content\") : \"\";\n",
    "  function api(methode, chemin, corps) {\n",
    "    var options = { method: methode, headers: { \"X-SupMail-Jeton\": jeton } };\n",
    "    if (corps !== undefined) {\n",
    "      options.headers[\"Content-Type\"] = \"application/json\";\n",
    "      options.body = JSON.stringify(corps);\n",
    "    }\n",
    "    return fetch(chemin, options).then(function (reponse) {\n",
    "      if (!reponse.ok) { throw new Error(\"HTTP \" + reponse.status); }\n",
    "      return reponse.json();\n",
    "    });\n",
    "  }\n",
    "  window.supmail = { api: api };\n",
    "})();\n",
    NULL
};

static const char *const STYLE_CSS[] = {
    "body { font-family: system-ui, sans-serif; margin: 2rem; color: #1b1b1b; background: #fafafa; }\n",
    "h1 { font-size: 1.5rem; }\n",
    NULL
};

static const Ressource RESSOURCES[] = {
    { "/index.html", "text/html; charset=utf-8",       INDEX_HTML },
    { "/app.js",     "text/javascript; charset=utf-8", APP_JS },
    { "/style.css",  "text/css; charset=utf-8",        STYLE_CSS },
};

#define NB_RESSOURCES (sizeof RESSOURCES / sizeof RESSOURCES[0])

size_t ressources_nombre(void)
{
    return NB_RESSOURCES;
}

const Ressource *ressource_numero(size_t i)
{
    return i < NB_RESSOURCES ? &RESSOURCES[i] : NULL;
}

const Ressource *ressource_trouver(const char *chemin, size_t n)
{
    if (chemin == NULL)
        return NULL;
    if (n == 1 && chemin[0] == '/')
        return &RESSOURCES[0];
    for (size_t i = 0; i < NB_RESSOURCES; i++)
        if (strlen(RESSOURCES[i].chemin) == n && memcmp(RESSOURCES[i].chemin, chemin, n) == 0)
            return &RESSOURCES[i];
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
