/* test_ressources.c — fichiers du tableau de bord intégrés au programme. */
#include "mini_test.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/plateforme.h"
#include "util/utf8.h"
#include "web/ressources.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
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

/* ---- Compatibilité avec la politique CSP du serveur ----
 * (default-src 'self' ; script-src 'self' ; style-src 'self' ; img-src 'self')
 * Refusé, casse ignorée et quelle que soit la forme des guillemets :
 *   - HTML : élément <style> ; attribut style ; attribut on… (gestionnaire d'événement) ;
 *     <script> sans src, ou suivi d'autre chose que </script> ; srcset ; valeur de src, href,
 *     action, formaction, poster, data, background ou xlink:href qui ne commence pas par un
 *     seul « / » (« # » admis pour href) ; balise ou guillemet jamais fermés ;
 *   - CSS : valeur de url(…) ou de @import qui ne commence pas par un seul « / » ;
 *   - JavaScript : chaîne qui commence par http:, https:, ws:, wss: ou « // » ; constructeur
 *     Function (une forme d'eval).
 * Les commentaires HTML sont sautés. Contrôle volontairement plus strict que la CSP. */

static int min_ascii(int o)
{
    return o >= 'A' && o <= 'Z' ? o - 'A' + 'a' : o;
}

/* Les n premiers octets de a valent mot (en minuscules), casse ignorée. */
static int debut_vaut(const char *a, size_t n, const char *mot)
{
    size_t m = strlen(mot);
    if (n < m)
        return 0;
    for (size_t i = 0; i < m; i++)
        if (min_ascii((unsigned char)a[i]) != (unsigned char)mot[i])
            return 0;
    return 1;
}

static int nom_vaut(const char *a, size_t n, const char *mot)
{
    return n == strlen(mot) && debut_vaut(a, n, mot);
}

static int espace(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

/* Valeur d'adresse locale : un seul « / » au début (ni « // » ni « /\ »), ou « # » si diese. */
static int valeur_locale(const char *v, size_t n, int diese)
{
    if (n >= 1 && v[0] == '#')
        return diese;
    return n >= 1 && v[0] == '/' && (n == 1 || (v[1] != '/' && v[1] != '\\'));
}

/* Saute espaces et guillemet ouvrant éventuel ; renvoie la position de la valeur. */
static size_t debut_valeur(const char *t, size_t n, size_t i)
{
    while (i < n && espace(t[i]))
        i++;
    if (i < n && (t[i] == '"' || t[i] == '\''))
        i++;
    return i;
}

static int html_compatible(const char *t, size_t n)
{
    static const char *const ADRESSES[] = { "src", "href", "action", "formaction", "poster", "data",
                                            "background", "xlink:href" };
    size_t i = 0;
    while (i < n) {
        if (t[i] != '<') {
            i++;
            continue;
        }
        if (debut_vaut(t + i, n - i, "<!--")) {
            const char *fin = strstr(t + i + 4, "-->");      /* t est terminé par NUL */
            if (fin == NULL || (size_t)(fin - t) + 3 > n)
                return 0;
            i = (size_t)(fin - t) + 3;
            continue;
        }
        size_t j = i + 1;
        if (j < n && (t[j] == '!' || t[j] == '?')) {            /* <!DOCTYPE …> */
            while (j < n && t[j] != '>')
                j++;
            if (j >= n)
                return 0;
            i = j + 1;
            continue;
        }
        int fermante = j < n && t[j] == '/';
        if (fermante)
            j++;
        size_t nom = j;
        while (j < n && ((t[j] >= 'a' && t[j] <= 'z') || (t[j] >= 'A' && t[j] <= 'Z') ||
                         (t[j] >= '0' && t[j] <= '9') || t[j] == '-'))
            j++;
        size_t n_nom = j - nom;
        if (n_nom == 0) {                                        /* « < » dans le texte */
            i++;
            continue;
        }
        if (nom_vaut(t + nom, n_nom, "style"))
            return 0;
        int script = !fermante && nom_vaut(t + nom, n_nom, "script");
        int src_locale = 0;
        while (j < n && t[j] != '>') {
            if (espace(t[j]) || t[j] == '/') {
                j++;
                continue;
            }
            size_t avant = j, attr = j;
            while (j < n && !espace(t[j]) && t[j] != '=' && t[j] != '>' && t[j] != '/')
                j++;
            size_t n_attr = j - attr;
            while (j < n && espace(t[j]))
                j++;
            const char *val = NULL;
            size_t n_val = 0;
            if (j < n && t[j] == '=') {
                j++;
                while (j < n && espace(t[j]))
                    j++;
                if (j < n && (t[j] == '"' || t[j] == '\'')) {
                    char guillemet = t[j++];
                    val = t + j;
                    while (j < n && t[j] != guillemet)
                        j++;
                    if (j >= n)
                        return 0;
                    n_val = (size_t)(t + j - val);
                    j++;
                } else {
                    val = t + j;
                    while (j < n && !espace(t[j]) && t[j] != '>')
                        j++;
                    n_val = (size_t)(t + j - val);
                }
            }
            if (n_attr == 0) {                                   /* « = » isolé */
                if (j == avant)
                    j++;
                continue;
            }
            if (debut_vaut(t + attr, n_attr, "on") || nom_vaut(t + attr, n_attr, "style") ||
                nom_vaut(t + attr, n_attr, "srcset"))
                return 0;
            for (size_t k = 0; k < sizeof ADRESSES / sizeof ADRESSES[0]; k++) {
                if (!nom_vaut(t + attr, n_attr, ADRESSES[k]))
                    continue;
                if (val == NULL || !valeur_locale(val, n_val, strcmp(ADRESSES[k], "href") == 0))
                    return 0;
                if (k == 0)
                    src_locale = 1;
            }
        }
        if (j >= n)
            return 0;                                            /* balise jamais fermée */
        j++;
        if (script) {
            if (!src_locale || !debut_vaut(t + j, n - j, "</script>"))
                return 0;
            j += strlen("</script>");
        }
        i = j;
    }
    return 1;
}

static int css_compatible(const char *t, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        size_t v;
        if (debut_vaut(t + i, n - i, "url("))
            v = debut_valeur(t, n, i + 4);
        else if (debut_vaut(t + i, n - i, "@import"))
            v = debut_valeur(t, n, i + 7);
        else
            continue;
        if (debut_vaut(t + v, n - v, "url("))
            continue;                                            /* @import url(…) : vu ensuite */
        if (!valeur_locale(t + v, n - v, 0))
            return 0;
    }
    return 1;
}

static int js_compatible(const char *t, size_t n)
{
    static const char *const DISTANT[] = { "http:", "https:", "ws:", "wss:", "//" };
    for (size_t i = 0; i < n; i++) {
        /* Constructeur Function (une forme d'eval), pas le mot-clé function. */
        if (n - i >= 9 && memcmp(t + i, "Function(", 9) == 0 &&
            (i == 0 || !(isalnum((unsigned char)t[i - 1]) || t[i - 1] == '_' || t[i - 1] == '$')))
            return 0;
        if (t[i] != '"' && t[i] != '\'' && t[i] != '`')
            continue;
        for (size_t k = 0; k < sizeof DISTANT / sizeof DISTANT[0]; k++)
            if (debut_vaut(t + i + 1, n - i - 1, DISTANT[k]))
                return 0;
    }
    return 1;
}

static int compatible_csp(const char *type, const char *t, size_t n)
{
    if (debut_vaut(type, strlen(type), "text/html"))
        return html_compatible(t, n);
    if (debut_vaut(type, strlen(type), "text/css"))
        return css_compatible(t, n);
    if (debut_vaut(type, strlen(type), "text/javascript"))
        return js_compatible(t, n);
    return 0;
}

#define HTML "text/html; charset=utf-8"
#define CSS  "text/css; charset=utf-8"
#define JS   "text/javascript; charset=utf-8"

/* Le contrôle lui-même : ce que la politique CSP bloquerait est refusé, quelle que soit
 * l'écriture ; le reste passe. */
static void test_ressources_controle_csp(void)
{
    static const struct { const char *type, *texte; } refuses[] = {
        { HTML, "<style>body{color:red}</style>\n" },
        { HTML, "<STYLE type=\"text/css\">p{}</STYLE>\n" },
        { HTML, "<script type=\"module\">init()</script>\n" },
        { HTML, "<script>init()</script>\n" },
        { HTML, "<script src=\"/app.js\">init()</script>\n" },          /* src et contenu */
        { HTML, "<script defer></script>\n" },                          /* sans src */
        { HTML, "<button onclick=\"confirmer()\">OK</button>\n" },
        { HTML, "<body onload=demarrer()>\n" },
        { HTML, "<img src=\"/a.png\" ONERROR='x()'>\n" },
        { HTML, "<p style=\"color:red\">x</p>\n" },
        { HTML, "<P STYLE=color:red>x</P>\n" },
        { HTML, "<script src=\"//cdn.exemple/x.js\"></script>\n" },     /* relative au protocole */
        { HTML, "<script src='https://cdn.exemple/x.js'></script>\n" },
        { HTML, "<script src=http://cdn.exemple/x.js></script>\n" },
        { HTML, "<script SRC = \"HTTPS://cdn.exemple/x.js\"></script>\n" },
        { HTML, "<link rel=\"stylesheet\" href=\"//cdn.exemple/x.css\">\n" },
        { HTML, "<link rel=stylesheet href=https://cdn.exemple/x.css>\n" },
        { HTML, "<img src=\"/\\cdn.exemple/x.png\">\n" },               /* « /\ » vaut « // » */
        { HTML, "<img src=\"img.png\">\n" },                            /* chemin sans « / » */
        { HTML, "<iframe src=\"data:text/html,x\"></iframe>\n" },
        { HTML, "<form action=\"https://piege.exemple/\"></form>\n" },
        { HTML, "<a href=\"javascript:void(0)\">x</a>\n" },
        { HTML, "<img src=\"/a.png\n" },                                /* balise jamais fermée */
        { HTML, "<p =\"x\"><style>p{}</style>\n" },                     /* « = » sans nom */
        { CSS,  "body { background: url(http://cdn.exemple/fond.png); }\n" },
        { CSS,  "body { background: url( '//cdn.exemple/fond.png' ); }\n" },
        { CSS,  "body { background: URL(\"HTTPS://cdn.exemple/fond.png\"); }\n" },
        { CSS,  "body { background: url(fond.png); }\n" },
        { CSS,  "@import \"https://cdn.exemple/x.css\";\n" },
        { CSS,  "@import url(//cdn.exemple/x.css);\n" },
        { JS,   "fetch(\"https://piege.exemple/x\");\n" },
        { JS,   "var u = '//cdn.exemple/x.js';\n" },
        { JS,   "new WebSocket(`ws://127.0.0.1:1`);\n" },
        { JS,   "var f = new Function(\"return 1\");\n" },
    };
    for (size_t i = 0; i < sizeof refuses / sizeof refuses[0]; i++) {
        int ok = compatible_csp(refuses[i].type, refuses[i].texte, strlen(refuses[i].texte));
        if (ok)
            printf("    accepté à tort : %s", refuses[i].texte);
        VERIFIER(!ok);
    }
    static const struct { const char *type, *texte; } admis[] = {
        { HTML, "<!DOCTYPE html>\n<html lang=\"fr\">\n<head>\n<meta charset=\"utf-8\">\n" },
        { HTML, "<script src=\"/app.js\" defer></script>\n" },
        { HTML, "<SCRIPT SRC='/app.js'></SCRIPT>\n" },
        { HTML, "<link rel=\"stylesheet\" href=\"/style.css\">\n" },
        { HTML, "<a href=\"#a-verifier\">x</a> <img src=/logo.png alt=\"\">\n" },
        { HTML, "<p>Si on = 2, alors 3 < 4 et l'onglet est ouvert.</p>\n" },
        { HTML, "<!-- <style> et onclick= dans un commentaire --><p class=\"note\">x</p>\n" },
        { CSS,  "body { background: url(/fond.png); } h1 { font-size: 2rem; }\n" },
        { CSS,  "@import \"/autre.css\";\n" },
        { JS,   "fetch(\"/api/tableau\", options); // commentaire\nvar a = 'http', b = x.onload;\n" },
        { JS,   "var f = function(x) { return x; }, g = maFunction(1);\n" },
    };
    for (size_t i = 0; i < sizeof admis / sizeof admis[0]; i++) {
        int ok = compatible_csp(admis[i].type, admis[i].texte, strlen(admis[i].texte));
        if (!ok)
            printf("    refusé à tort : %s", admis[i].texte);
        VERIFIER(ok);
    }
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
        VERIFIER(compatible_csp(r->type, c.donnees, c.taille));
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

/* ---- Fichiers sources : src/web/static/, intégrés à la compilation par outils/embarquer.c ---- */

static const struct {
    const char *chemin;     /* adresse servie */
    const char *fichier;    /* source, relatif à la racine du projet (dossier de make test) */
} SOURCES[] = {
    { "/index.html", "src/web/static/index.html" },
    { "/app.js",     "src/web/static/app.js" },
    { "/style.css",  "src/web/static/style.css" },
};

#define NB_SOURCES (sizeof SOURCES / sizeof SOURCES[0])

/* Contenu livré de la ressource (marque du jeton laissée telle quelle) ; à libérer. */
static void contenu_livre(const char *chemin, Chaine *c)
{
    chaine_init(c);
    const Ressource *r = ressource_trouver(chemin, strlen(chemin));
    VERIFIER(r != NULL);
    if (r != NULL)
        VERIFIER_EGAL_ENTIER(ressource_assembler(r, NULL, c), SM_OK);
}

/* Ce que le serveur livre est, octet pour octet, le fichier de src/web/static/ : une
 * modification du fichier source se retrouve dans le programme à la compilation suivante. */
static void test_ressources_identiques_aux_sources(void)
{
    for (size_t i = 0; i < NB_SOURCES; i++) {
        unsigned char *source = NULL;
        size_t n = 0;
        VERIFIER_EGAL_ENTIER(pf_lire_fichier(SOURCES[i].fichier, 1 << 20, &source, &n), SM_OK);
        Chaine c;
        contenu_livre(SOURCES[i].chemin, &c);
        VERIFIER(n > 0);
        VERIFIER_EGAL_OCTETS(c.donnees, c.taille, source, n);
        free(source);
        chaine_liberer(&c);
    }
}

static size_t occurrences(const char *texte, const char *motif)
{
    size_t n = 0;
    for (const char *p = strstr(texte, motif); p != NULL; p = strstr(p + 1, motif))
        n++;
    return n;
}

/* La marque du jeton n'apparaît qu'une fois, dans la balise meta d'index.html. */
static void test_ressources_marque_du_jeton(void)
{
    Chaine c;
    contenu_livre("/index.html", &c);
    VERIFIER_EGAL_ENTIER(occurrences(c.donnees, RESSOURCE_MARQUE_JETON), 1);
    VERIFIER(strstr(c.donnees, "<meta name=\"jeton\" content=\"" RESSOURCE_MARQUE_JETON "\">") != NULL);
    chaine_liberer(&c);
    contenu_livre("/app.js", &c);
    VERIFIER_EGAL_ENTIER(occurrences(c.donnees, RESSOURCE_MARQUE_JETON), 0);
    chaine_liberer(&c);
    contenu_livre("/style.css", &c);
    VERIFIER_EGAL_ENTIER(occurrences(c.donnees, RESSOURCE_MARQUE_JETON), 0);
    chaine_liberer(&c);
}

static int car_identifiant(char c)
{
    return isalnum((unsigned char)c) || c == '_' || c == '$';
}

/* Appel de la fonction nom (identifiant entier, espaces admis avant « ( ») dans t.
 * premier_texte : seulement si le premier argument est une chaîne littérale. */
static int appel_present(const char *t, const char *nom, int premier_texte)
{
    size_t n = strlen(nom);
    for (const char *p = strstr(t, nom); p != NULL; p = strstr(p + 1, nom)) {
        if (p > t && car_identifiant(p[-1]))
            continue;
        const char *q = p + n;
        while (espace(*q))
            q++;
        if (*q != '(')
            continue;
        q++;
        while (espace(*q))
            q++;
        if (!premier_texte || *q == '"' || *q == '\'' || *q == '`')
            return 1;
    }
    return 0;
}

/* app.js n'insère les données qu'avec textContent et createElement : aucune des voies qui
 * interprètent une chaîne comme du HTML ou du code. Renvoie la première trouvée, ou NULL. */
static const char *js_puits(const char *t)
{
    static const char *const INTERDITS[] = {
        "innerHTML", "outerHTML", "insertAdjacentHTML", "document.write", "createContextualFragment",
        "parseFromString", "srcdoc", ".style", "cssText", "javascript:", "setAttribute(\"on",
        "setAttribute('on", "setAttribute(\"style", "setAttribute('style", "setAttribute(\"href",
        "setAttribute(\"src", ".src",
    };
    for (size_t i = 0; i < sizeof INTERDITS / sizeof INTERDITS[0]; i++)
        if (strstr(t, INTERDITS[i]) != NULL)
            return INTERDITS[i];
    /* .href : seulement « .href = URL.createObjectURL( » (lien de téléchargement d'un Blob de la
     * page, adresse blob: locale). Toute autre écriture reste refusée. */
    static const char PERMIS[] = ".href = URL.createObjectURL(";
    for (const char *p = strstr(t, ".href"); p != NULL; p = strstr(p + 1, ".href"))
        if (strncmp(p, PERMIS, sizeof PERMIS - 1) != 0)
            return ".href";
    if (appel_present(t, "eval", 0))
        return "eval(";
    if (appel_present(t, "Function", 0))
        return "Function(";
    if (appel_present(t, "setTimeout", 1))
        return "setTimeout(chaîne";
    if (appel_present(t, "setInterval", 1))
        return "setInterval(chaîne";
    return NULL;
}

/* Attribut on…= (gestionnaire d'événement en ligne) dans une balise HTML. */
static int html_avec_gestionnaire(const char *t)
{
    int dans_balise = 0;
    for (const char *p = t; *p != '\0'; p++) {
        if (*p == '<')
            dans_balise = 1;
        else if (*p == '>')
            dans_balise = 0;
        else if (dans_balise && espace(*p) && min_ascii((unsigned char)p[1]) == 'o' &&
                 min_ascii((unsigned char)p[2]) == 'n') {
            const char *q = p + 3;
            while (isalpha((unsigned char)*q))
                q++;
            while (espace(*q))
                q++;
            if (*q == '=')
                return 1;
        }
    }
    return 0;
}

static void test_ressources_controle_puits(void)
{
    VERIFIER(js_puits("el.textContent = x; el.appendChild(document.createElement(\"li\"));") == NULL);
    VERIFIER(js_puits("setTimeout(effacer, 6000); var evaluation = retrieval(1);") == NULL);
    VERIFIER(js_puits("el.innerHTML = x;") != NULL);
    VERIFIER(js_puits("document.write(x);") != NULL);
    VERIFIER(js_puits("eval (x);") != NULL);
    VERIFIER(js_puits("var f = new Function(\"a\", x);") != NULL);
    VERIFIER(js_puits("setTimeout(\"rafraichir()\", 30000);") != NULL);
    VERIFIER(js_puits("setInterval( 'x()', 1);") != NULL);
    VERIFIER(js_puits("el.setAttribute(\"onclick\", x);") != NULL);
    VERIFIER(js_puits("el.style.color = x;") != NULL);
    VERIFIER(js_puits("lien.href = x;") != NULL);
    /* Seule exception : le lien de téléchargement d'un Blob créé par la page (adresse blob:). */
    VERIFIER(js_puits("lien.href = URL.createObjectURL(fichier);") == NULL);
    VERIFIER(js_puits("lien.href = URL.createObjectURL(f); a.href = x;") != NULL);
    VERIFIER(js_puits("lien.href = URL.createObjectURL + x;") != NULL);
    VERIFIER(js_puits("lien.href=URL.createObjectURL(f);") != NULL);
    VERIFIER(html_avec_gestionnaire("<button type=\"button\" onclick=\"x()\">"));
    VERIFIER(html_avec_gestionnaire("<body\nONLOAD = x()>"));
    VERIFIER(!html_avec_gestionnaire("<p class=\"note\">Si on = 2</p><button type=\"button\">"));
}

static void test_ressources_sans_puits_ni_gestionnaire(void)
{
    Chaine c;
    contenu_livre("/app.js", &c);
    const char *puits = js_puits(c.donnees);
    if (puits != NULL)
        printf("    interdit dans app.js : %s\n", puits);
    VERIFIER(puits == NULL);
    VERIFIER(strstr(c.donnees, "\"use strict\"") != NULL);
    VERIFIER(strstr(c.donnees, "X-SupMail-Jeton") != NULL);
    VERIFIER(strstr(c.donnees, "application/json") != NULL);
    chaine_liberer(&c);
    contenu_livre("/index.html", &c);
    VERIFIER(!html_avec_gestionnaire(c.donnees));
    VERIFIER(strstr(c.donnees, "<html lang=\"fr\">") != NULL);
    chaine_liberer(&c);
}

/* Caractère qui ne se voit pas ou qui change le sens d'affichage du code source (« Trojan
 * Source ») : contrôles C0 (sauf tabulation et saut de ligne), DEL, C1, espace insécable,
 * U+200B–U+200F, U+202A–U+202E, U+2060–U+2069, U+FEFF. Les fichiers livrés les écrivent en
 * échappement (\u00A0…). Renvoie la position du premier trouvé, ou -1. */
static long invisible_present(const char *t, size_t n)
{
    const unsigned char *o = (const unsigned char *)t;
    for (size_t i = 0; i < n; i++) {
        if ((o[i] < 0x20 && o[i] != '\t' && o[i] != '\n') || o[i] == 0x7F)
            return (long)i;
        if (o[i] == 0xC2 && i + 1 < n && o[i + 1] >= 0x80 && o[i + 1] <= 0xA0)
            return (long)i;                                      /* C1 et U+00A0 */
        if (o[i] == 0xE2 && i + 2 < n &&
            ((o[i + 1] == 0x80 && ((o[i + 2] >= 0x8B && o[i + 2] <= 0x8F) ||
                                   (o[i + 2] >= 0xAA && o[i + 2] <= 0xAE))) ||
             (o[i + 1] == 0x81 && o[i + 2] >= 0xA0 && o[i + 2] <= 0xA9)))
            return (long)i;
        if (o[i] == 0xEF && i + 2 < n && o[i + 1] == 0xBB && o[i + 2] == 0xBF)
            return (long)i;
    }
    return -1;
}

static void test_ressources_controle_invisibles(void)
{
    static const char *const refuses[] = {
        "var a = \"\xE2\x80\xAE\";\n",                  /* U+202E RLO */
        "/* \xE2\x81\xA6 */\n",                         /* U+2066 LRI */
        "x = 1;\xE2\x80\x8B\n",                         /* U+200B */
        "n + \"\xC2\xA0\" + s\n",                       /* U+00A0 */
        "\xEF\xBB\xBF\"use strict\";\n",                /* BOM */
        "a\rb\n",
        "a\x1B[31mb\n",
    };
    for (size_t i = 0; i < sizeof refuses / sizeof refuses[0]; i++)
        VERIFIER(invisible_present(refuses[i], strlen(refuses[i])) >= 0);
    static const char *const admis[] = {
        "const NBSP = \"\\u00A0\"; // « É » à côté\n",
        "\tif (a) { b(); }\n",
        "<h2>\xC3\x80 faire \xE2\x80\x93 7 jours\xE2\x80\xA6</h2>\n",   /* À, tiret, points */
    };
    for (size_t i = 0; i < sizeof admis / sizeof admis[0]; i++)
        VERIFIER(invisible_present(admis[i], strlen(admis[i])) < 0);
}

static void test_ressources_sans_invisibles(void)
{
    for (size_t i = 0; i < NB_SOURCES; i++) {
        Chaine c;
        contenu_livre(SOURCES[i].chemin, &c);
        long pos = invisible_present(c.donnees, c.taille);
        if (pos >= 0)
            printf("    caractère invisible dans %s, octet %ld\n", SOURCES[i].chemin, pos);
        VERIFIER(pos < 0);
        chaine_liberer(&c);
    }
}

void suite_ressources(void)
{
    LANCER(test_ressources_les_trois_fichiers);
    LANCER(test_ressources_chemins_exacts);
    LANCER(test_ressources_jeton_dans_index);
    LANCER(test_ressources_controle_csp);
    LANCER(test_ressources_compatibles_csp);
    LANCER(test_ressources_identiques_aux_sources);
    LANCER(test_ressources_marque_du_jeton);
    LANCER(test_ressources_controle_puits);
    LANCER(test_ressources_sans_puits_ni_gestionnaire);
    LANCER(test_ressources_controle_invisibles);
    LANCER(test_ressources_sans_invisibles);
}
