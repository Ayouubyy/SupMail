/* test_ressources.c — fichiers du tableau de bord intégrés au programme. */
#include "mini_test.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/utf8.h"
#include "web/ressources.h"

#include <string.h>

static int commence_par(const char *s, const char *prefixe)
{
    return strncmp(s, prefixe, strlen(prefixe)) == 0;
}

static void test_ressources_les_trois_fichiers(void)
{
    VERIFIER_EGAL_ENTIER(ressources_nombre(), 3);
    const Ressource *index = ressource_trouver("/index.html", 11);
    const Ressource *js = ressource_trouver("/app.js", 7);
    const Ressource *css = ressource_trouver("/style.css", 10);
    VERIFIER(index != NULL && js != NULL && css != NULL);
    if (index == NULL || js == NULL || css == NULL)
        return;
    VERIFIER_EGAL_TEXTE(index->type, "text/html; charset=utf-8");
    VERIFIER_EGAL_TEXTE(js->type, "text/javascript; charset=utf-8");
    VERIFIER_EGAL_TEXTE(css->type, "text/css; charset=utf-8");
    VERIFIER(ressource_numero(0) != NULL);
    VERIFIER(ressource_numero(3) == NULL);
    VERIFIER(ressource_numero((size_t)-1) == NULL);
}

static void test_ressources_chemins_exacts(void)
{
    const Ressource *index = ressource_trouver("/index.html", 11);
    VERIFIER(ressource_trouver("/", 1) == index);
    VERIFIER(ressource_trouver("/app.js", 4) == NULL);            /* « /app » seulement */
    VERIFIER(ressource_trouver("/app.jsx", 8) == NULL);
    VERIFIER(ressource_trouver("/index.html/", 12) == NULL);
    VERIFIER(ressource_trouver("/INDEX.HTML", 11) == NULL);
    VERIFIER(ressource_trouver("index.html", 10) == NULL);
    VERIFIER(ressource_trouver("/../index.html", 14) == NULL);
    VERIFIER(ressource_trouver("", 0) == NULL);
    VERIFIER(ressource_trouver(NULL, 0) == NULL);
    /* Un NUL dans le chemin ne doit pas le raccourcir. */
    VERIFIER(ressource_trouver("/app.js\0x", 9) == NULL);
}

static void test_ressources_jeton_dans_index(void)
{
    Chaine c;
    chaine_init(&c);
    VERIFIER_EGAL_ENTIER(ressource_assembler(ressource_trouver("/", 1), "0123abcd", &c), SM_OK);
    VERIFIER(strstr(c.donnees, "<meta name=\"jeton\" content=\"0123abcd\">") != NULL);
    VERIFIER(strstr(c.donnees, RESSOURCE_MARQUE_JETON) == NULL);
    VERIFIER(strstr(c.donnees, "<html lang=\"fr\">") != NULL);
    VERIFIER(strstr(c.donnees, "<meta charset=\"utf-8\">") != NULL);
    VERIFIER(strstr(c.donnees, "src=\"/app.js\"") != NULL);
    VERIFIER(strstr(c.donnees, "href=\"/style.css\"") != NULL);
    VERIFIER(commence_par(c.donnees, "<!DOCTYPE html>"));
    chaine_liberer(&c);

    /* Sans jeton, la marque reste telle quelle (le serveur fournit toujours un jeton). */
    chaine_init(&c);
    VERIFIER_EGAL_ENTIER(ressource_assembler(ressource_trouver("/", 1), NULL, &c), SM_OK);
    VERIFIER(strstr(c.donnees, RESSOURCE_MARQUE_JETON) != NULL);
    chaine_liberer(&c);

    chaine_init(&c);
    VERIFIER_EGAL_ENTIER(ressource_assembler(NULL, "x", &c), SM_ERR_ARGUMENT);
    chaine_liberer(&c);
}

/* La politique CSP du serveur interdit tout script ou style en ligne, et le front-end
 * n'insère les données qu'avec textContent : on le vérifie sur le contenu livré. */
static void test_ressources_compatibles_csp(void)
{
    for (size_t i = 0; i < ressources_nombre(); i++) {
        const Ressource *r = ressource_numero(i);
        Chaine c;
        chaine_init(&c);
        VERIFIER_EGAL_ENTIER(ressource_assembler(r, "jeton", &c), SM_OK);
        VERIFIER(c.taille > 0);
        VERIFIER(strlen(c.donnees) == c.taille);
        VERIFIER(strstr(c.donnees, "<script>") == NULL);
        VERIFIER(strstr(c.donnees, "style=") == NULL);
        VERIFIER(strstr(c.donnees, "javascript:") == NULL);
        VERIFIER(strstr(c.donnees, "innerHTML") == NULL);
        VERIFIER(strstr(c.donnees, "outerHTML") == NULL);
        VERIFIER(strstr(c.donnees, "insertAdjacentHTML") == NULL);
        VERIFIER(strstr(c.donnees, "document.write") == NULL);
        VERIFIER(strstr(c.donnees, "eval(") == NULL);
        VERIFIER(strstr(c.donnees, "src=\"http") == NULL);   /* rien de distant */
        VERIFIER(strstr(c.donnees, "href=\"http") == NULL);
        VERIFIER(strstr(c.donnees, "url(http") == NULL);
        size_t pos = 0;
        while (pos < c.taille) {
            size_t n = utf8_sequence_valide((const unsigned char *)c.donnees + pos, c.taille - pos);
            VERIFIER(n > 0);
            if (n == 0)
                break;
            pos += n;
        }
        chaine_liberer(&c);
    }
}

void suite_ressources(void)
{
    LANCER(test_ressources_les_trois_fichiers);
    LANCER(test_ressources_chemins_exacts);
    LANCER(test_ressources_jeton_dans_index);
    LANCER(test_ressources_compatibles_csp);
}
