/*
 * test_serveur.c — serveur web local du tableau de bord.
 *
 * Les requêtes partent du client HTTP de mongoose, ajouté à la boucle d'événements
 * du serveur (serveur_boucle) : un seul fil, chaque serveur_poll fait avancer le
 * client et le serveur.
 */
#include "web/inclure_mongoose.h"
#include "cJSON.h"

#include "mini_test.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/plateforme.h"
#include "web/serveur.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CSP_ATTENDUE "default-src 'self'; img-src 'self'; style-src 'self'; script-src 'self'; " \
                     "frame-ancestors 'none'"

/* ---- Client de test ---- */

typedef struct {
    const char *requete;     /* octets envoyés tels quels dès la connexion */
    size_t      n;
    int         statut;      /* statut HTTP reçu, 0 si aucune réponse */
    char        tete[4096];  /* ligne d'état et en-têtes de la réponse */
    Chaine      corps;
    int         ferme;       /* MG_EV_CLOSE reçu : la connexion n'existe plus */
    int         force;       /* ni réponse ni fermeture du serveur en 5 s : fermée par le test */
} Echange;

static void client_evenement(struct mg_connection *c, int ev, void *donnees)
{
    Echange *e = c->fn_data;
    if (ev == MG_EV_CONNECT) {
        mg_send(c, e->requete, e->n);
    } else if (ev == MG_EV_HTTP_MSG) {
        struct mg_http_message *hm = donnees;
        e->statut = mg_http_status(hm);
        size_t n = hm->head.len < sizeof e->tete - 1 ? hm->head.len : sizeof e->tete - 1;
        memcpy(e->tete, hm->head.buf, n);
        e->tete[n] = '\0';
        chaine_ajouter(&e->corps, hm->body.buf, hm->body.len);
        c->is_closing = 1;
    } else if (ev == MG_EV_CLOSE) {
        e->ferme = 1;
    }
}

/* Envoie n octets bruts au serveur et attend la réponse (ou la fermeture), 5 s au plus : le
 * serveur ne doit jamais laisser une requête sans suite. Au retour, la connexion du client est
 * toujours fermée. */
static void echanger(ServeurWeb *s, const char *requete, size_t n, Echange *e)
{
    memset(e, 0, sizeof *e);
    chaine_init(&e->corps);
    e->requete = requete;
    e->n = n;
    char url[64];
    snprintf(url, sizeof url, "http://127.0.0.1:%d", serveur_port(s));
    struct mg_connection *c = mg_http_connect(serveur_boucle(s), url, client_evenement, e);
    if (c == NULL) {
        e->ferme = 1;
        return;
    }
    uint64_t fin = mg_millis() + 5000;
    while (!e->ferme && mg_millis() < fin)
        serveur_poll(s, 5);
    if (!e->ferme) {
        e->force = 1;
        c->is_closing = 1;
        serveur_poll(s, 0);
    }
    VERIFIER(!e->force);
}

static void echanger_texte(ServeurWeb *s, const char *requete, Echange *e)
{
    echanger(s, requete, strlen(requete), e);
}

static void liberer(Echange *e)
{
    chaine_liberer(&e->corps);
}

/* Valeur de l'en-tête nom dans la réponse (copie dans valeur), 0 s'il manque. */
static int entete(const Echange *e, const char *nom, char *valeur, size_t taille)
{
    struct mg_http_message hm;
    valeur[0] = '\0';
    if (mg_http_parse(e->tete, strlen(e->tete), &hm) <= 0)
        return 0;
    struct mg_str *v = mg_http_get_header(&hm, nom);
    if (v == NULL)
        return 0;
    snprintf(valeur, taille, "%.*s", (int)v->len, v->buf);
    return 1;
}

static int entete_vaut(const Echange *e, const char *nom, const char *attendu)
{
    char v[512];
    return entete(e, nom, v, sizeof v) && strcmp(v, attendu) == 0;
}

/* ---- Faux gestionnaire d'API ---- */

typedef struct {
    int         appels;
    char        methode[8];
    char        chemin[256];
    char        corps[256];
    size_t      n;
    int         code;       /* valeur renvoyée */
    int         statut;     /* 0 : laisser le statut par défaut */
    const char *reponse;    /* NULL : {"ok":true} */
    const char *type;       /* en-têtes de réponse demandés (NULL : JSON) */
    const char *fichier;
} FauxGestionnaire;

static int faux_gestionnaire(void *contexte, const char *methode, const char *chemin,
                             const char *corps, size_t n, Chaine *reponse_json, int *statut_http,
                             EntetesReponse *entetes)
{
    FauxGestionnaire *f = contexte;
    f->appels++;
    snprintf(f->methode, sizeof f->methode, "%s", methode);
    snprintf(f->chemin, sizeof f->chemin, "%s", chemin);
    snprintf(f->corps, sizeof f->corps, "%s", corps);
    f->n = n;
    if (f->statut != 0)
        *statut_http = f->statut;
    entetes->type = f->type;
    entetes->fichier = f->fichier;
    chaine_ajouter_texte(reponse_json, f->reponse != NULL ? f->reponse : "{\"ok\":true}");
    return f->code;
}

static ServeurWeb *demarrer(FauxGestionnaire *f)
{
    ServeurWeb *s = NULL;
    int code = serveur_demarrer(&s, 0, f != NULL ? faux_gestionnaire : NULL, f);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    return code == SM_OK ? s : NULL;
}

/* Requête formatée. Les conversions de fmt reçoivent, dans l'ordre : le port (%d), le jeton (%s),
 * puis encore deux fois le port (%d) ; fmt peut s'arrêter avant. */
static char *requete(const char *fmt, ServeurWeb *s)
{
    static char tampon[8192];
    snprintf(tampon, sizeof tampon, fmt, serveur_port(s), serveur_jeton(s), serveur_port(s),
             serveur_port(s));
    return tampon;
}

/* ---- Tests ---- */

static void test_serveur_arguments(void)
{
    ServeurWeb *s = (ServeurWeb *)1;
    VERIFIER_EGAL_ENTIER(serveur_demarrer(&s, -1, NULL, NULL), SM_ERR_ARGUMENT);
    VERIFIER(s == NULL);
    VERIFIER_EGAL_ENTIER(serveur_demarrer(&s, 65536, NULL, NULL), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(serveur_demarrer(NULL, 8080, NULL, NULL), SM_ERR_ARGUMENT);
    /* Port 80 : le navigateur enverrait « Host: 127.0.0.1 » sans le port, que le serveur
     * refuserait (403) ; mieux vaut le dire au démarrage. */
    s = (ServeurWeb *)1;
    VERIFIER_EGAL_ENTIER(serveur_demarrer(&s, 80, NULL, NULL), SM_ERR_ARGUMENT);
    VERIFIER(s == NULL);
    if (s != NULL && s != (ServeurWeb *)1)
        serveur_arreter(s);
    serveur_arreter(NULL);
    serveur_poll(NULL, 0);
    serveur_delai_inactivite(NULL, 10);
    VERIFIER_EGAL_ENTIER(serveur_port(NULL), 0);
    VERIFIER_EGAL_TEXTE(serveur_jeton(NULL), "");
    VERIFIER_EGAL_TEXTE(serveur_adresse(NULL), "");
    VERIFIER(serveur_boucle(NULL) == NULL);
}

/* Le serveur n'écoute que sur la boucle locale : l'API ne laisse choisir que le port,
 * et l'adresse lue sur la socket est 127.0.0.1. */
static void test_serveur_ecoute_locale_seulement(void)
{
    ServeurWeb *s = demarrer(NULL);
    if (s == NULL)
        return;
    VERIFIER(serveur_port(s) > 0 && serveur_port(s) <= 65535);
    char attendu[32];
    snprintf(attendu, sizeof attendu, "127.0.0.1:%d", serveur_port(s));
    VERIFIER_EGAL_TEXTE(serveur_adresse(s), attendu);

    /* Port déjà pris : refus propre. */
    ServeurWeb *s2 = NULL;
    VERIFIER_EGAL_ENTIER(serveur_demarrer(&s2, serveur_port(s), NULL, NULL), SM_ERR_ES);
    VERIFIER(s2 == NULL);
    serveur_arreter(s);
}

static void test_serveur_index_avec_jeton(void)
{
    ServeurWeb *s = demarrer(NULL);
    ServeurWeb *autre = demarrer(NULL);
    if (s == NULL || autre == NULL) {
        serveur_arreter(s);
        serveur_arreter(autre);
        return;
    }
    const char *jeton = serveur_jeton(s);
    VERIFIER_EGAL_ENTIER(strlen(jeton), 32);
    VERIFIER_EGAL_ENTIER(strspn(jeton, "0123456789abcdef"), 32);
    VERIFIER(strcmp(jeton, serveur_jeton(autre)) != 0);

    Echange e;
    echanger_texte(s, requete("GET / HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 200);
    VERIFIER(entete_vaut(&e, "Content-Type", "text/html; charset=utf-8"));
    char meta[128];
    snprintf(meta, sizeof meta, "<meta name=\"jeton\" content=\"%s\">", jeton);
    VERIFIER(strstr(e.corps.donnees, meta) != NULL);
    liberer(&e);

    echanger_texte(s, requete("GET /index.html HTTP/1.1\r\nHost: localhost:%d\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 200);
    VERIFIER(strstr(e.corps.donnees, meta) != NULL);
    liberer(&e);
    serveur_arreter(s);
    serveur_arreter(autre);
}

static void test_serveur_fichiers_statiques(void)
{
    ServeurWeb *s = demarrer(NULL);
    if (s == NULL)
        return;
    Echange e;
    echanger_texte(s, requete("GET /app.js HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 200);
    VERIFIER(entete_vaut(&e, "Content-Type", "text/javascript; charset=utf-8"));
    VERIFIER(strstr(e.corps.donnees, "X-SupMail-Jeton") != NULL);
    liberer(&e);

    echanger_texte(s, requete("GET /style.css?v=2 HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 200);
    VERIFIER(entete_vaut(&e, "Content-Type", "text/css; charset=utf-8"));
    liberer(&e);

    echanger_texte(s, requete("GET /inconnu.html HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 404);
    liberer(&e);

    echanger_texte(s, requete("GET /api HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 404);
    liberer(&e);

    echanger_texte(s, requete("POST / HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n"
                              "Content-Length: 0\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 405);
    liberer(&e);

    echanger_texte(s, requete("HEAD / HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 405);
    liberer(&e);
    serveur_arreter(s);
}

static void test_serveur_entetes_de_securite(void)
{
    ServeurWeb *s = demarrer(NULL);
    if (s == NULL)
        return;
    const char *requetes[] = {
        "GET / HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n",                  /* 200 */
        "GET /absent HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n",            /* 404 */
        "GET / HTTP/1.1\r\nHost: exemple.com\r\n\r\n",                   /* 403 */
        "POST /api/visite HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n",      /* 403 (pas de jeton) */
    };
    const int statuts[] = { 200, 404, 403, 403 };
    for (size_t i = 0; i < sizeof requetes / sizeof requetes[0]; i++) {
        Echange e;
        echanger_texte(s, requete(requetes[i], s), &e);
        VERIFIER_EGAL_ENTIER(e.statut, statuts[i]);
        VERIFIER(entete_vaut(&e, "Content-Security-Policy", CSP_ATTENDUE));
        VERIFIER(entete_vaut(&e, "X-Content-Type-Options", "nosniff"));
        VERIFIER(entete_vaut(&e, "Referrer-Policy", "no-referrer"));
        VERIFIER(entete_vaut(&e, "Cache-Control", "no-store"));
        liberer(&e);
    }
    serveur_arreter(s);
}

/* Contre le « DNS rebinding » : seul un Host 127.0.0.1:<port> ou localhost:<port> passe. */
static void test_serveur_hote_refuse(void)
{
    FauxGestionnaire f = { 0 };
    ServeurWeb *s = demarrer(&f);
    if (s == NULL)
        return;
    const char *refusees[] = {
        "GET / HTTP/1.1\r\nHost: piege.exemple:%d\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: 127.0.0.1:1%d\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: 127.0.0.2:%d\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: localhost.:%d\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: 0.0.0.0:%d\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: [::1]:%d\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: \r\n\r\n",
        "GET / HTTP/1.0\r\n\r\n",                                                       /* sans Host */
        "GET / HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nHost: piege.exemple\r\n\r\n",       /* deux Host */
        "GET /api/tableau HTTP/1.1\r\nHost: piege.exemple:%d\r\nX-SupMail-Jeton: %s\r\n\r\n",
    };
    for (size_t i = 0; i < sizeof refusees / sizeof refusees[0]; i++) {
        Echange e;
        echanger_texte(s, requete(refusees[i], s), &e);
        if (e.statut != 403)
            printf("    requête refusée n° %zu : statut %d\n", i, e.statut);
        VERIFIER_EGAL_ENTIER(e.statut, 403);
        liberer(&e);
    }
    VERIFIER_EGAL_ENTIER(f.appels, 0);

    Echange e;
    echanger_texte(s, requete("GET / HTTP/1.1\r\nHost: LocalHost:%d\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 200);
    liberer(&e);
    serveur_arreter(s);
}

static void test_serveur_post_sans_jeton(void)
{
    FauxGestionnaire f = { 0 };
    ServeurWeb *s = demarrer(&f);
    if (s == NULL)
        return;
    const char *refusees[] = {
        "POST /api/email/3/confirmer HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nContent-Length: 0\r\n\r\n",
        "POST /api/email/3/confirmer HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n"
        "X-SupMail-Jeton: 00000000000000000000000000000000\r\nContent-Length: 0\r\n\r\n",
        "POST /api/email/3/confirmer HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n"
        "X-SupMail-Jeton: %s0\r\nContent-Length: 0\r\n\r\n",                 /* trop long */
        "POST /api/email/3/confirmer HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n"
        "X-SupMail-Jeton: \r\nContent-Length: 0\r\n\r\n",
        "POST /api/email/3/confirmer HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n"
        "X-SupMail-Jeton: %s\r\nX-SupMail-Jeton: %s\r\nContent-Length: 0\r\n\r\n",
    };
    for (size_t i = 0; i < sizeof refusees / sizeof refusees[0]; i++) {
        char tampon[1024];
        snprintf(tampon, sizeof tampon, refusees[i], serveur_port(s), serveur_jeton(s),
                 serveur_jeton(s));
        Echange e;
        echanger_texte(s, tampon, &e);
        VERIFIER_EGAL_ENTIER(e.statut, 403);
        liberer(&e);
    }
    VERIFIER_EGAL_ENTIER(f.appels, 0);
    serveur_arreter(s);
}

static void test_serveur_post_avec_jeton(void)
{
    FauxGestionnaire f = { 0 };
    f.reponse = "{\"categorie\":\"COURS\"}";
    ServeurWeb *s = demarrer(&f);
    if (s == NULL)
        return;
    Echange e;
    echanger_texte(s, requete("POST /api/email/3/categorie HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n"
                              "X-SupMail-Jeton: %s\r\nContent-Type: application/json\r\n"
                              "Content-Length: 21\r\n\r\n{\"categorie\":\"COURS\"}", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 200);
    VERIFIER_EGAL_ENTIER(f.appels, 1);
    VERIFIER_EGAL_TEXTE(f.methode, "POST");
    VERIFIER_EGAL_TEXTE(f.chemin, "/api/email/3/categorie");
    VERIFIER_EGAL_TEXTE(f.corps, "{\"categorie\":\"COURS\"}");
    VERIFIER_EGAL_ENTIER(f.n, 21);
    VERIFIER(entete_vaut(&e, "Content-Type", "application/json; charset=utf-8"));
    VERIFIER_EGAL_TEXTE(e.corps.donnees, "{\"categorie\":\"COURS\"}");
    VERIFIER(entete_vaut(&e, "Content-Security-Policy", CSP_ATTENDUE));
    liberer(&e);

    /* Origin présent et correct : accepté (les deux noms de la boucle locale). */
    echanger_texte(s, requete("POST /api/visite HTTP/1.1\r\nHost: localhost:%d\r\n"
                              "X-SupMail-Jeton: %s\r\nOrigin: http://localhost:%d\r\n"
                              "Content-Length: 0\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 200);
    VERIFIER_EGAL_ENTIER(f.appels, 2);
    VERIFIER_EGAL_TEXTE(f.corps, "");
    VERIFIER_EGAL_ENTIER(f.n, 0);
    liberer(&e);
    serveur_arreter(s);
}

static void test_serveur_origine_refusee(void)
{
    FauxGestionnaire f = { 0 };
    ServeurWeb *s = demarrer(&f);
    if (s == NULL)
        return;
    const char *origines[] = {
        "http://piege.exemple",
        "null",
        "https://127.0.0.1:%d",
        "http://127.0.0.1:1%d",
        "http://127.0.0.1",
        "",
    };
    for (size_t i = 0; i < sizeof origines / sizeof origines[0]; i++) {
        char origine[64], tampon[1024];
        snprintf(origine, sizeof origine, origines[i], serveur_port(s));
        snprintf(tampon, sizeof tampon,
                 "POST /api/visite HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n"
                 "Origin: %s\r\nContent-Length: 0\r\n\r\n", serveur_port(s), serveur_jeton(s), origine);
        Echange e;
        echanger_texte(s, tampon, &e);
        VERIFIER_EGAL_ENTIER(e.statut, 403);
        liberer(&e);
    }
    /* Deux en-têtes Origin, même corrects : refus. */
    Echange e;
    echanger_texte(s, requete("POST /api/visite HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n"
                              "Origin: http://127.0.0.1:%d\r\nOrigin: http://127.0.0.1:%d\r\n"
                              "Content-Length: 0\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 403);
    liberer(&e);
    /* Un GET d'une autre origine est refusé lui aussi. */
    echanger_texte(s, requete("GET / HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nOrigin: http://piege.exemple\r\n\r\n",
                              s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 403);
    liberer(&e);
    VERIFIER_EGAL_ENTIER(f.appels, 0);
    serveur_arreter(s);
}

/* Les GET de l'API portent aussi le jeton : les données des e-mails ne sortent que vers la page servie. */
static void test_serveur_get_api(void)
{
    FauxGestionnaire f = { 0 };
    ServeurWeb *s = demarrer(&f);
    if (s == NULL)
        return;
    Echange e;
    echanger_texte(s, requete("GET /api/tableau HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 403);
    VERIFIER_EGAL_ENTIER(f.appels, 0);
    liberer(&e);

    echanger_texte(s, requete("GET /api/emails?statut=a_verifier&page=2 HTTP/1.1\r\n"
                              "Host: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 200);
    VERIFIER_EGAL_ENTIER(f.appels, 1);
    VERIFIER_EGAL_TEXTE(f.methode, "GET");
    VERIFIER_EGAL_TEXTE(f.chemin, "/api/emails?statut=a_verifier&page=2");
    VERIFIER_EGAL_ENTIER(f.n, 0);
    liberer(&e);

    /* Autres méthodes : 405, sans appel au gestionnaire. */
    const char *methodes[] = { "PUT", "DELETE", "PATCH", "OPTIONS", "HEAD" };
    for (size_t i = 0; i < sizeof methodes / sizeof methodes[0]; i++) {
        char tampon[512];
        snprintf(tampon, sizeof tampon, "%s /api/tableau HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n"
                 "X-SupMail-Jeton: %s\r\nContent-Length: 0\r\n\r\n", methodes[i], serveur_port(s),
                 serveur_jeton(s));
        echanger_texte(s, tampon, &e);
        VERIFIER_EGAL_ENTIER(e.statut, 405);
        liberer(&e);
    }
    VERIFIER_EGAL_ENTIER(f.appels, 1);
    serveur_arreter(s);
}

static void test_serveur_statut_du_gestionnaire(void)
{
    FauxGestionnaire f = { 0 };
    ServeurWeb *s = demarrer(&f);
    if (s == NULL)
        return;
    const char *get = "GET /api/email/999 HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n\r\n";
    Echange e;

    f.statut = 404;
    f.reponse = "{\"erreur\":\"introuvable\"}";
    echanger_texte(s, requete(get, s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 404);
    VERIFIER_EGAL_TEXTE(e.corps.donnees, "{\"erreur\":\"introuvable\"}");
    liberer(&e);

    /* Échec du gestionnaire : 500 générique, sa réponse n'est pas envoyée. */
    f.statut = 0;
    f.code = SM_ERR_BD;
    f.reponse = "{\"secret\":1}";
    echanger_texte(s, requete(get, s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 500);
    VERIFIER(strstr(e.corps.donnees, "secret") == NULL);
    liberer(&e);

    /* Statut hors de 200–599 : 500. */
    f.code = SM_OK;
    f.statut = 42;
    echanger_texte(s, requete(get, s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 500);
    liberer(&e);
    f.statut = 600;
    echanger_texte(s, requete(get, s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 500);
    liberer(&e);
    /* Statuts sans corps : refusés (la réponse porterait un corps). */
    const int sans_corps[] = { 204, 205, 304 };
    for (size_t i = 0; i < sizeof sans_corps / sizeof sans_corps[0]; i++) {
        f.statut = sans_corps[i];
        echanger_texte(s, requete(get, s), &e);
        VERIFIER_EGAL_ENTIER(e.statut, 500);
        liberer(&e);
    }
    f.statut = 201;
    f.reponse = "{\"id\":7}";
    echanger_texte(s, requete(get, s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 201);
    VERIFIER_EGAL_TEXTE(e.corps.donnees, "{\"id\":7}");
    liberer(&e);
    serveur_arreter(s);

    /* Sans gestionnaire, /api/ n'existe pas. */
    s = demarrer(NULL);
    if (s == NULL)
        return;
    echanger_texte(s, requete(get, s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 404);
    liberer(&e);
    serveur_arreter(s);
}

/* Téléchargement (10.2-ics) : le gestionnaire choisit le type et le nom du fichier ; les en-têtes
 * de sécurité restent ; un type ou un nom qui pourrait injecter un en-tête donne 500. */
static void test_serveur_telechargement(void)
{
    FauxGestionnaire f = { 0 };
    ServeurWeb *s = demarrer(&f);
    if (s == NULL)
        return;
    const char *get = "GET /api/calendrier.ics HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n\r\n";
    Echange e;
    f.reponse = "BEGIN:VCALENDAR\r\nEND:VCALENDAR\r\n";
    f.type = "text/calendar; charset=utf-8";
    f.fichier = "supmail.ics";
    echanger_texte(s, requete(get, s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 200);
    VERIFIER(entete_vaut(&e, "Content-Type", "text/calendar; charset=utf-8"));
    VERIFIER(entete_vaut(&e, "Content-Disposition", "attachment; filename=\"supmail.ics\""));
    VERIFIER(entete_vaut(&e, "Content-Security-Policy", CSP_ATTENDUE));
    VERIFIER(entete_vaut(&e, "X-Content-Type-Options", "nosniff"));
    VERIFIER(entete_vaut(&e, "Cache-Control", "no-store"));
    VERIFIER_EGAL_TEXTE(e.corps.donnees, "BEGIN:VCALENDAR\r\nEND:VCALENDAR\r\n");
    liberer(&e);

    /* Type seul : pas de Content-Disposition. Sans rien : JSON, comme avant. */
    f.fichier = NULL;
    echanger_texte(s, requete(get, s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 200);
    VERIFIER(entete_vaut(&e, "Content-Type", "text/calendar; charset=utf-8"));
    VERIFIER(strstr(e.tete, "Content-Disposition") == NULL);
    liberer(&e);
    f.type = NULL;
    f.reponse = NULL;
    echanger_texte(s, requete(get, s), &e);
    VERIFIER(entete_vaut(&e, "Content-Type", "application/json; charset=utf-8"));
    liberer(&e);

    /* Valeurs refusées : 500 générique, sans le corps. */
    const char *types[] = { "text/html\r\nSet-Cookie: x=1", "", "text/\x7F", "t\xC3\xA9xt/plain" };
    const char *fichiers[] = { "a\"b.ics", "a\r\nb", "../x.ics", "", "a b.ics", "x\\y.ics",
                               "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.ics" };
    f.reponse = "secret";
    for (size_t i = 0; i < sizeof types / sizeof types[0]; i++) {
        f.type = types[i];
        f.fichier = NULL;
        echanger_texte(s, requete(get, s), &e);
        VERIFIER_EGAL_ENTIER(e.statut, 500);
        VERIFIER(strstr(e.corps.donnees != NULL ? e.corps.donnees : "", "secret") == NULL);
        liberer(&e);
    }
    for (size_t i = 0; i < sizeof fichiers / sizeof fichiers[0]; i++) {
        f.type = "text/calendar";
        f.fichier = fichiers[i];
        echanger_texte(s, requete(get, s), &e);
        VERIFIER_EGAL_ENTIER(e.statut, 500);
        VERIFIER(strstr(e.tete, "Set-Cookie") == NULL);
        liberer(&e);
    }
    /* Un nom sans type : refusé aussi (un fichier JSON ne se télécharge pas). */
    f.type = NULL;
    f.fichier = "supmail.ics";
    echanger_texte(s, requete(get, s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 500);
    liberer(&e);
    serveur_arreter(s);
}

/* Requêtes mal formées ou démesurées : réponse d'erreur ou fermeture, jamais d'appel au
 * gestionnaire, et le serveur répond normalement ensuite. */
static void test_serveur_requetes_hostiles(void)
{
    FauxGestionnaire f = { 0 };
    ServeurWeb *s = demarrer(&f);
    if (s == NULL)
        return;
    Echange e;

    echanger_texte(s, requete("POST /api/visite HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n"
                              "Content-Length: 1000000000\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 413);
    liberer(&e);

    echanger_texte(s, requete("POST /api/visite HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n"
                              "Content-Length: 65537\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 413);
    liberer(&e);

    echanger_texte(s, requete("POST /api/visite HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n"
                              "Transfer-Encoding: chunked\r\n\r\n2\r\n{}\r\n0\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 411);
    liberer(&e);

    /* Cible de plus de 2 Kio. */
    Chaine longue;
    chaine_init(&longue);
    chaine_ajouter_texte(&longue, "GET /api/");
    for (int i = 0; i < 2100; i++)
        chaine_ajouter_octet(&longue, 'a');
    chaine_printf(&longue, " HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n\r\n",
                  serveur_port(s), serveur_jeton(s));
    echanger(s, longue.donnees, longue.taille, &e);
    VERIFIER_EGAL_ENTIER(e.statut, 414);
    liberer(&e);
    chaine_liberer(&longue);

    /* En-têtes sans fin (plus de 80 Kio) : coupés sans attendre les 3 Mio de mongoose. */
    Chaine flot;
    chaine_init(&flot);
    chaine_printf(&flot, "GET / HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-Remplissage: ", serveur_port(s));
    for (int i = 0; i < 90000; i++)
        chaine_ajouter_octet(&flot, 'x');
    echanger(s, flot.donnees, flot.taille, &e);
    VERIFIER(e.statut == 431 || e.ferme);
    VERIFIER(e.statut != 200);
    liberer(&e);
    chaine_liberer(&flot);

    /* Octets quelconques, caractère de contrôle dans la cible, UTF-8 dans la cible. */
    static const char binaire[] = "\x00\x01\x02GARBAGE \xff\xfe\r\n\r\n";
    echanger(s, binaire, sizeof binaire - 1, &e);
    VERIFIER(e.statut == 400 || e.statut == 0);
    liberer(&e);
    echanger_texte(s, requete("GET /\x01 HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n", s), &e);
    VERIFIER(e.statut == 400 || e.statut == 0);
    liberer(&e);
    echanger_texte(s, requete("GET /api/\xC3\xA9 HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n\r\n",
                              s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 400);
    liberer(&e);
    echanger_texte(s, requete("G\xC3\xA9T /api/x HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n\r\n",
                              s), &e);
    VERIFIER(e.statut == 400 || e.statut == 405);
    liberer(&e);
    VERIFIER_EGAL_ENTIER(f.appels, 0);

    /* Après tout ça, le serveur répond toujours. */
    echanger_texte(s, requete("GET /api/tableau HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n\r\n",
                              s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 200);
    VERIFIER_EGAL_ENTIER(f.appels, 1);
    liberer(&e);
    serveur_arreter(s);
}

/* Les limites elles-mêmes passent : corps de SERVEUR_MAX_CORPS octets, cible de SERVEUR_MAX_CIBLE
 * octets, en-têtes de SERVEUR_MAX_ENTETES octets. Un octet de plus est refusé. */
static void test_serveur_limites_exactes(void)
{
    FauxGestionnaire f = { 0 };
    ServeurWeb *s = demarrer(&f);
    if (s == NULL)
        return;
    Echange e;
    Chaine q;
    chaine_init(&q);

    chaine_printf(&q, "POST /api/visite HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n"
                      "Content-Length: %d\r\n\r\n", serveur_port(s), serveur_jeton(s), SERVEUR_MAX_CORPS);
    for (int i = 0; i < SERVEUR_MAX_CORPS; i++)
        chaine_ajouter_octet(&q, 'a');
    echanger(s, q.donnees, q.taille, &e);
    VERIFIER_EGAL_ENTIER(e.statut, 200);
    VERIFIER_EGAL_ENTIER(f.appels, 1);
    VERIFIER_EGAL_ENTIER(f.n, SERVEUR_MAX_CORPS);
    VERIFIER_EGAL_ENTIER(strlen(f.corps), sizeof f.corps - 1);
    liberer(&e);

    for (int extra = 0; extra <= 1; extra++) {
        chaine_vider(&q);
        chaine_ajouter_texte(&q, "GET /api/");
        while (q.taille < 4 + SERVEUR_MAX_CIBLE + (size_t)extra)   /* 4 : « GET » et l'espace */
            chaine_ajouter_octet(&q, 'b');
        chaine_printf(&q, " HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n\r\n",
                      serveur_port(s), serveur_jeton(s));
        echanger(s, q.donnees, q.taille, &e);
        VERIFIER_EGAL_ENTIER(e.statut, extra ? 414 : 200);
        liberer(&e);
    }
    VERIFIER_EGAL_ENTIER(f.appels, 2);
    VERIFIER(strncmp(f.chemin, "/api/bbbb", 9) == 0);

    for (int extra = 0; extra <= 1; extra++) {
        chaine_vider(&q);
        chaine_printf(&q, "GET / HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-Remplissage: ", serveur_port(s));
        while (q.taille < SERVEUR_MAX_ENTETES - 4 + (size_t)extra)   /* 4 : la ligne vide finale */
            chaine_ajouter_octet(&q, 'x');
        chaine_ajouter_texte(&q, "\r\n\r\n");
        echanger(s, q.donnees, q.taille, &e);
        VERIFIER_EGAL_ENTIER(e.statut, extra ? 431 : 200);
        liberer(&e);
    }
    chaine_liberer(&q);
    serveur_arreter(s);
}

/* Client TCP brut : envoie envoi à la connexion (puis ferme si vider), compte les octets reçus. */
typedef struct {
    const char *envoi;
    int         vider;
    size_t      recu;
    int         ferme;
} Brut;

static void brut_evenement(struct mg_connection *c, int ev, void *donnees)
{
    Brut *b = c->fn_data;
    (void)donnees;
    if (ev == MG_EV_CONNECT) {
        if (b->envoi != NULL)
            mg_send(c, b->envoi, strlen(b->envoi));
        if (b->vider)
            c->is_draining = 1;
    } else if (ev == MG_EV_READ) {
        b->recu += c->recv.len;
        c->recv.len = 0;
    } else if (ev == MG_EV_CLOSE) {
        b->ferme = 1;
    }
}

static struct mg_connection *brut_connecter(ServeurWeb *s, Brut *b)
{
    char url[64];
    snprintf(url, sizeof url, "tcp://127.0.0.1:%d", serveur_port(s));
    return mg_connect(serveur_boucle(s), url, brut_evenement, b);
}

static void patienter(ServeurWeb *s, const int *drapeau, int ms)
{
    uint64_t fin = mg_millis() + (uint64_t)ms;
    while ((drapeau == NULL || !*drapeau) && mg_millis() < fin)
        serveur_poll(s, 5);
}

/* Le client ferme avant la fin du corps annoncé : mongoose livrerait le morceau reçu, le
 * gestionnaire ne doit pas le voir. */
static void test_serveur_corps_tronque(void)
{
    FauxGestionnaire f = { 0 };
    ServeurWeb *s = demarrer(&f);
    if (s == NULL)
        return;
    Brut b = { 0 };
    b.envoi = requete("POST /api/visite HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n"
                      "Content-Length: 10\r\n\r\nabc", s);
    b.vider = 1;
    VERIFIER(brut_connecter(s, &b) != NULL);
    patienter(s, &b.ferme, 3000);
    VERIFIER(b.ferme);
    patienter(s, NULL, 300);
    VERIFIER_EGAL_ENTIER(f.appels, 0);

    Echange e;
    echanger_texte(s, requete("GET /api/tableau HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n\r\n",
                              s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 200);
    VERIFIER_EGAL_ENTIER(f.appels, 1);
    liberer(&e);
    serveur_arreter(s);
}

/* Connexion muette, ou requête envoyée au compte-gouttes : fermées après le délai. */
static void test_serveur_inactivite(void)
{
    ServeurWeb *s = demarrer(NULL);
    if (s == NULL)
        return;
    serveur_delai_inactivite(s, 200);

    Brut muet = { 0 };
    struct mg_connection *c = brut_connecter(s, &muet);
    VERIFIER(c != NULL);
    uint64_t debut = mg_millis();
    patienter(s, &muet.ferme, 3000);
    VERIFIER(muet.ferme);
    VERIFIER(mg_millis() - debut >= 150);
    if (!muet.ferme && c != NULL) {
        c->is_closing = 1;
        serveur_poll(s, 0);
    }

    Brut lent = { 0 };
    lent.envoi = "GET / HTTP/1.1\r\n";
    c = brut_connecter(s, &lent);
    VERIFIER(c != NULL);
    uint64_t fin = mg_millis() + 3000, prochain = mg_millis() + 50;
    while (c != NULL && !lent.ferme && mg_millis() < fin) {
        serveur_poll(s, 5);
        if (!lent.ferme && mg_millis() >= prochain) {
            mg_send(c, "X-A: b\r\n", 8);       /* de l'activité, mais jamais la fin des en-têtes */
            prochain += 50;
        }
    }
    VERIFIER(lent.ferme);
    VERIFIER_EGAL_ENTIER(lent.recu, 0);
    if (!lent.ferme && c != NULL) {
        c->is_closing = 1;
        serveur_poll(s, 0);
    }

    Echange e;
    echanger_texte(s, requete("GET / HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 200);
    liberer(&e);
    serveur_arreter(s);
}

/* Plusieurs requêtes à la suite sur une même connexion : chacune a sa réponse. */
typedef struct {
    int nb_reponses;
    int statuts[4];
    int ferme;
} Rafale;

static void rafale_evenement(struct mg_connection *c, int ev, void *donnees)
{
    Rafale *r = c->fn_data;
    if (ev == MG_EV_HTTP_MSG) {
        if (r->nb_reponses < 4)
            r->statuts[r->nb_reponses] = mg_http_status((struct mg_http_message *)donnees);
        r->nb_reponses++;
        if (r->nb_reponses == 3)
            c->is_closing = 1;
    } else if (ev == MG_EV_CLOSE) {
        r->ferme = 1;
    }
}

static void test_serveur_requetes_enchainees(void)
{
    FauxGestionnaire f = { 0 };
    ServeurWeb *s = demarrer(&f);
    if (s == NULL)
        return;
    Rafale r = { 0 };
    char url[64];
    snprintf(url, sizeof url, "http://127.0.0.1:%d", serveur_port(s));
    struct mg_connection *c = mg_http_connect(serveur_boucle(s), url, rafale_evenement, &r);
    VERIFIER(c != NULL);
    if (c == NULL) {
        serveur_arreter(s);
        return;
    }
    mg_printf(c, "GET /app.js HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n"
                 "GET /api/tableau HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n\r\n"
                 "GET /absent HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n",
              serveur_port(s), serveur_port(s), serveur_jeton(s), serveur_port(s));
    uint64_t fin = mg_millis() + 5000;
    while (!r.ferme && mg_millis() < fin)
        serveur_poll(s, 5);
    if (!r.ferme) {
        c->is_closing = 1;
        serveur_poll(s, 0);
    }
    VERIFIER_EGAL_ENTIER(r.nb_reponses, 3);
    VERIFIER_EGAL_ENTIER(r.statuts[0], 200);
    VERIFIER_EGAL_ENTIER(r.statuts[1], 200);
    VERIFIER_EGAL_ENTIER(r.statuts[2], 404);
    VERIFIER_EGAL_ENTIER(f.appels, 1);
    serveur_arreter(s);
}

/* Après un refus, la suite de la connexion n'est pas lue, même une requête correcte. */
static void test_serveur_refus_ferme_la_connexion(void)
{
    FauxGestionnaire f = { 0 };
    ServeurWeb *s = demarrer(&f);
    if (s == NULL)
        return;
    Rafale r = { 0 };
    char url[64];
    snprintf(url, sizeof url, "http://127.0.0.1:%d", serveur_port(s));
    struct mg_connection *c = mg_http_connect(serveur_boucle(s), url, rafale_evenement, &r);
    VERIFIER(c != NULL);
    if (c == NULL) {
        serveur_arreter(s);
        return;
    }
    mg_printf(c, "GET / HTTP/1.1\r\nHost: piege.exemple\r\n\r\n"
                 "GET /api/tableau HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n\r\n",
              serveur_port(s), serveur_jeton(s));
    patienter(s, &r.ferme, 5000);
    if (!r.ferme) {
        c->is_closing = 1;
        serveur_poll(s, 0);
    }
    VERIFIER_EGAL_ENTIER(r.nb_reponses, 1);
    VERIFIER_EGAL_ENTIER(r.statuts[0], 403);
    VERIFIER_EGAL_ENTIER(f.appels, 0);
    serveur_arreter(s);
}

/* Client qui envoie ses requêtes à la chaîne sans jamais lire les réponses. */
typedef struct {
    const char *envoi;
    size_t      n;
    int         ferme;
} Sourd;

static void sourd_evenement(struct mg_connection *c, int ev, void *donnees)
{
    Sourd *sd = c->fn_data;
    (void)donnees;
    if (ev == MG_EV_RESOLVE) {
        /* Socket créée, pas encore connectée : petite fenêtre de réception, pour que le noyau
         * garde peu de réponses à notre place, et mongoose ne lit plus rien (is_full). */
        int taille = 4096;
        (void)setsockopt((MG_SOCKET_TYPE)(size_t)c->fd, SOL_SOCKET, SO_RCVBUF, (const char *)&taille,
                         sizeof taille);
        c->is_full = 1;
    } else if (ev == MG_EV_CONNECT) {
        mg_send(c, sd->envoi, sd->n);
    } else if (ev == MG_EV_CLOSE) {
        sd->ferme = 1;
    }
}

/* Octets en attente d'envoi sur les connexions acceptées par le serveur ; *ouvertes reçoit leur nombre. */
static size_t envoi_en_attente(ServeurWeb *s, int *ouvertes)
{
    size_t total = 0;
    *ouvertes = 0;
    for (struct mg_connection *c = serveur_boucle(s)->conns; c != NULL; c = c->next) {
        if (c->is_accepted) {
            total += c->send.len;
            (*ouvertes)++;
        }
    }
    return total;
}

/* Un client qui enchaîne les requêtes sans lire les réponses ne fait pas grossir sans fin le
 * tampon d'envoi du serveur : au-delà de SERVEUR_MAX_ENVOI octets en attente, la connexion est
 * fermée (une réponse de plus au maximum). Le serveur répond normalement ensuite. */
static void test_serveur_client_qui_ne_lit_pas(void)
{
    ServeurWeb *s = demarrer(NULL);
    if (s == NULL)
        return;
    char une[128];
    int n1 = snprintf(une, sizeof une, "GET / HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n", serveur_port(s));
    Chaine rafale;
    chaine_init(&rafale);
    for (int i = 0; i < 4000; i++)                  /* environ 3,5 Mio de réponses */
        chaine_ajouter(&rafale, une, (size_t)n1);
    VERIFIER(!rafale.echec);

    Sourd sd = { rafale.donnees, rafale.taille, 0 };
    char url[64];
    snprintf(url, sizeof url, "tcp://127.0.0.1:%d", serveur_port(s));
    struct mg_connection *c = mg_connect(serveur_boucle(s), url, sourd_evenement, &sd);
    VERIFIER(c != NULL);
    size_t max = 0;
    int vue = 0;                                    /* la connexion côté serveur a existé */
    uint64_t fin = mg_millis() + 4000;
    while (c != NULL && mg_millis() < fin) {
        serveur_poll(s, 1);
        int ouvertes;
        size_t attente = envoi_en_attente(s, &ouvertes);
        if (attente > max)
            max = attente;
        if (ouvertes > 0)
            vue = 1;
        else if (vue)
            break;                                  /* fermée par le serveur */
    }
    VERIFIER(vue);
    if (max > SERVEUR_MAX_ENVOI + 16384)
        printf("    tampon d'envoi du serveur : %zu octets\n", max);
    VERIFIER(max <= SERVEUR_MAX_ENVOI + 16384);     /* 16 Kio : la dernière réponse, au plus */

    if (c != NULL && !sd.ferme)
        c->is_closing = 1;
    patienter(s, NULL, 100);
    chaine_liberer(&rafale);

    Echange e;
    echanger_texte(s, requete("GET / HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 200);
    liberer(&e);
    serveur_arreter(s);
}

/* Au-delà de SERVEUR_MAX_CONNEXIONS connexions ouvertes, les suivantes sont fermées ;
 * le serveur reste utilisable une fois les premières refermées. */
typedef struct {
    int ferme;
} Connexion;

static void connexion_evenement(struct mg_connection *c, int ev, void *donnees)
{
    (void)donnees;
    if (ev == MG_EV_CLOSE)
        ((Connexion *)c->fn_data)->ferme = 1;
}

static void test_serveur_limite_de_connexions(void)
{
    ServeurWeb *s = demarrer(NULL);
    if (s == NULL)
        return;
    enum { NB = SERVEUR_MAX_CONNEXIONS + 6 };
    static Connexion etats[NB];
    static struct mg_connection *conns[NB];
    char url[64];
    snprintf(url, sizeof url, "tcp://127.0.0.1:%d", serveur_port(s));
    for (int i = 0; i < NB; i++) {
        etats[i].ferme = 0;
        conns[i] = mg_connect(serveur_boucle(s), url, connexion_evenement, &etats[i]);
    }
    uint64_t fin = mg_millis() + 1500;
    while (mg_millis() < fin)
        serveur_poll(s, 5);
    int fermees = 0;
    for (int i = 0; i < NB; i++)
        fermees += etats[i].ferme;
    VERIFIER(fermees >= NB - SERVEUR_MAX_CONNEXIONS);
    VERIFIER(fermees < NB);
    for (int i = 0; i < NB; i++)
        if (!etats[i].ferme && conns[i] != NULL)
            conns[i]->is_closing = 1;
    fin = mg_millis() + 1000;
    while (mg_millis() < fin)
        serveur_poll(s, 5);

    Echange e;
    echanger_texte(s, requete("GET / HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n", s), &e);
    VERIFIER_EGAL_ENTIER(e.statut, 200);
    liberer(&e);
    serveur_arreter(s);
}

/* serveur_attendre fait tourner la boucle pendant au moins ms millisecondes, même quand des
 * requêtes arrivent (serveur_poll, lui, rend la main dès qu'un événement est traité) : la
 * surveillance garde une passe par seconde. La requête faite pendant l'attente est servie. */
static void test_serveur_attendre(void)
{
    FauxGestionnaire f;
    memset(&f, 0, sizeof f);
    ServeurWeb *s = demarrer(&f);
    if (s == NULL)
        return;
    Echange e;
    memset(&e, 0, sizeof e);
    chaine_init(&e.corps);
    char *r = requete("GET /api/x HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n\r\n", s);
    e.requete = r;
    e.n = strlen(r);
    char url[64];
    snprintf(url, sizeof url, "http://127.0.0.1:%d", serveur_port(s));
    VERIFIER(mg_http_connect(serveur_boucle(s), url, client_evenement, &e) != NULL);
    uint64_t debut = mg_millis();
    serveur_attendre(s, 150);
    uint64_t duree = mg_millis() - debut;
    VERIFIER(duree >= 150);
    VERIFIER_EGAL_ENTIER(e.statut, 200);
    VERIFIER_EGAL_ENTIER(f.appels, 1);
    for (int i = 0; i < 100 && !e.ferme; i++)
        serveur_poll(s, 5);
    VERIFIER(e.ferme);
    serveur_attendre(NULL, 10);   /* accepte NULL */
    serveur_attendre(s, 0);
    serveur_attendre(s, -5);
    liberer(&e);
    serveur_arreter(s);
}

static void test_serveur_parametre(void)
{
    char v[16];
    const char *chemin = "/api/emails?statut=a_verifier&categorie=EVENEMENT&page=2&vide=&nom=%C3%A9t%C3%A9+2026";
    VERIFIER_EGAL_ENTIER(serveur_parametre(chemin, "statut", v, sizeof v), SM_OK);
    VERIFIER_EGAL_TEXTE(v, "a_verifier");
    VERIFIER_EGAL_ENTIER(serveur_parametre(chemin, "page", v, sizeof v), SM_OK);
    VERIFIER_EGAL_TEXTE(v, "2");
    VERIFIER_EGAL_ENTIER(serveur_parametre(chemin, "vide", v, sizeof v), SM_OK);
    VERIFIER_EGAL_TEXTE(v, "");
    VERIFIER_EGAL_ENTIER(serveur_parametre(chemin, "nom", v, sizeof v), SM_OK);
    VERIFIER_EGAL_TEXTE(v, "\xC3\xA9t\xC3\xA9 2026");
    VERIFIER_EGAL_ENTIER(serveur_parametre(chemin, "absent", v, sizeof v), SM_ERR_INTROUVABLE);
    VERIFIER_EGAL_TEXTE(v, "");
    VERIFIER_EGAL_ENTIER(serveur_parametre(chemin, "Statut", v, sizeof v), SM_ERR_INTROUVABLE);
    VERIFIER_EGAL_ENTIER(serveur_parametre(chemin, "stat", v, sizeof v), SM_ERR_INTROUVABLE);
    VERIFIER_EGAL_ENTIER(serveur_parametre("/api/emails", "page", v, sizeof v), SM_ERR_INTROUVABLE);
    VERIFIER_EGAL_ENTIER(serveur_parametre("/api/x?page", "page", v, sizeof v), SM_OK);
    VERIFIER_EGAL_TEXTE(v, "");
    /* Le premier gagne ; trop long ; %XX invalide ; NUL ; UTF-8 invalide. */
    VERIFIER_EGAL_ENTIER(serveur_parametre("/x?a=1&a=2", "a", v, sizeof v), SM_OK);
    VERIFIER_EGAL_TEXTE(v, "1");
    VERIFIER_EGAL_ENTIER(serveur_parametre("/x?a=0123456789abcdef", "a", v, sizeof v), SM_ERR_LIMITE);
    VERIFIER_EGAL_TEXTE(v, "");
    VERIFIER_EGAL_ENTIER(serveur_parametre("/x?a=0123456789abcde", "a", v, sizeof v), SM_OK);
    VERIFIER_EGAL_ENTIER(serveur_parametre("/x?a=%4", "a", v, sizeof v), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(serveur_parametre("/x?a=%zz", "a", v, sizeof v), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(serveur_parametre("/x?a=b%00c", "a", v, sizeof v), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(serveur_parametre("/x?a=%C3", "a", v, sizeof v), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(serveur_parametre("/x?a=%FF", "a", v, sizeof v), SM_ERR_FORMAT);
    VERIFIER_EGAL_TEXTE(v, "");
    VERIFIER_EGAL_ENTIER(serveur_parametre(NULL, "a", v, sizeof v), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(serveur_parametre("/x?a=1", NULL, v, sizeof v), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(serveur_parametre("/x?a=1", "a", NULL, 4), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(serveur_parametre("/x?a=1", "a", v, 0), SM_ERR_ARGUMENT);
}

/* cJSON est fourni avec le serveur web (third_party/cjson) : il compile et lit du JSON. */
static void test_serveur_cjson_fourni(void)
{
    VERIFIER_EGAL_TEXTE(cJSON_Version(), "1.7.19");
    cJSON *j = cJSON_ParseWithLength("{\"categorie\":\"COURS\"}", 21);
    VERIFIER(j != NULL);
    const cJSON *cat = cJSON_GetObjectItemCaseSensitive(j, "categorie");
    VERIFIER(cJSON_IsString(cat) && strcmp(cat->valuestring, "COURS") == 0);
    cJSON_Delete(j);
    VERIFIER(cJSON_ParseWithLength("{\"a\":", 5) == NULL);
}

/* mongoose (GPL version 2) est compilé dans supmail.exe : le dépôt porte à sa racine le texte
 * de la GPL version 2 (fichier LICENSE), sous laquelle le programme est distribué.
 * Les tests sont lancés depuis la racine du dépôt (make test). */
static void test_serveur_licence_du_depot(void)
{
    unsigned char *texte = NULL;
    size_t n = 0;
    VERIFIER_EGAL_ENTIER(pf_lire_fichier("LICENSE", 1 << 20, &texte, &n), SM_OK);
    VERIFIER(texte != NULL && strstr((const char *)texte, "GNU GENERAL PUBLIC LICENSE") != NULL);
    VERIFIER(texte != NULL && strstr((const char *)texte, "Version 2, June 1991") != NULL);
    VERIFIER(texte != NULL && strstr((const char *)texte, "END OF TERMS AND CONDITIONS") != NULL);
    free(texte);

    /* Et chaque bibliothèque garde sa propre licence. */
    texte = NULL;
    VERIFIER_EGAL_ENTIER(pf_lire_fichier("third_party/mongoose/LICENSE", 1 << 20, &texte, &n), SM_OK);
    VERIFIER(texte != NULL && strstr((const char *)texte, "GNU General Public License version 2") != NULL);
    free(texte);
}

void suite_serveur(void)
{
    LANCER(test_serveur_arguments);
    LANCER(test_serveur_attendre);
    LANCER(test_serveur_ecoute_locale_seulement);
    LANCER(test_serveur_index_avec_jeton);
    LANCER(test_serveur_fichiers_statiques);
    LANCER(test_serveur_entetes_de_securite);
    LANCER(test_serveur_hote_refuse);
    LANCER(test_serveur_post_sans_jeton);
    LANCER(test_serveur_post_avec_jeton);
    LANCER(test_serveur_origine_refusee);
    LANCER(test_serveur_get_api);
    LANCER(test_serveur_statut_du_gestionnaire);
    LANCER(test_serveur_telechargement);
    LANCER(test_serveur_requetes_hostiles);
    LANCER(test_serveur_limites_exactes);
    LANCER(test_serveur_corps_tronque);
    LANCER(test_serveur_inactivite);
    LANCER(test_serveur_requetes_enchainees);
    LANCER(test_serveur_refus_ferme_la_connexion);
    LANCER(test_serveur_client_qui_ne_lit_pas);
    LANCER(test_serveur_limite_de_connexions);
    LANCER(test_serveur_parametre);
    LANCER(test_serveur_cjson_fourni);
    LANCER(test_serveur_licence_du_depot);
}
