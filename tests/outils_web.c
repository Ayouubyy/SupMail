/* outils_web.c — client HTTP des tests (voir outils_web.h). */
#include "outils_web.h"
#include "web/inclure_mongoose.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    Chaine  requete;
    Chaine *reponse;
    int     statut;
    int     ferme;
} EchangeWeb;

static void evenement(struct mg_connection *c, int ev, void *donnees)
{
    EchangeWeb *e = c->fn_data;
    if (e == NULL)   /* abandonnée par mt_http (délai dépassé) */
        return;
    if (ev == MG_EV_CONNECT) {
        mg_send(c, e->requete.donnees, e->requete.taille);
    } else if (ev == MG_EV_HTTP_MSG) {
        struct mg_http_message *hm = donnees;
        e->statut = mg_http_status(hm);
        if (e->reponse != NULL)
            chaine_ajouter(e->reponse, hm->body.buf, hm->body.len);
        c->is_closing = 1;
    } else if (ev == MG_EV_CLOSE) {
        e->ferme = 1;
    }
}

int mt_http(ServeurWeb *s, const char *methode, const char *chemin, const char *corps, Chaine *reponse)
{
    EchangeWeb e;
    memset(&e, 0, sizeof e);
    chaine_init(&e.requete);
    e.reponse = reponse;
    size_t n = corps != NULL ? strlen(corps) : 0;
    if (chaine_printf(&e.requete, "%s %s HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-SupMail-Jeton: %s\r\n"
                                  "Content-Type: application/json\r\nContent-Length: %zu\r\n\r\n",
                      methode, chemin, serveur_port(s), serveur_jeton(s), n) != 0
        || (n > 0 && chaine_ajouter(&e.requete, corps, n) != 0)) {
        chaine_liberer(&e.requete);
        return 0;
    }
    char url[64];
    snprintf(url, sizeof url, "http://127.0.0.1:%d", serveur_port(s));
    struct mg_connection *c = mg_http_connect(serveur_boucle(s), url, evenement, &e);
    if (c != NULL) {
        uint64_t fin = mg_millis() + 5000;
        while (!e.ferme && mg_millis() < fin)
            serveur_poll(s, 5);
        if (!e.ferme) {
            c->fn_data = NULL;
            c->is_closing = 1;
            serveur_poll(s, 0);
        }
    }
    chaine_liberer(&e.requete);
    return e.statut;
}
