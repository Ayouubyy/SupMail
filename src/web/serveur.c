/*
 * serveur.c — serveur web local du tableau de bord (voir serveur.h).
 *
 * mongoose découpe les requêtes (gestionnaire de protocole http_cb) ; ce fichier reçoit les
 * événements après lui :
 *   - MG_EV_HTTP_HDRS, dès que les en-têtes sont arrivés : toutes les vérifications
 *     (réponses en attente, limites, Host, Origin, méthode, jeton). Un refus répond tout de
 *     suite (ou ferme sans répondre si le client ne lit pas ses réponses), vide le tampon de
 *     réception et détache http_cb : le corps et la suite de la connexion ne sont pas lus ;
 *   - MG_EV_HTTP_MSG, la requête complète : fichier intégré ou gestionnaire d'API ;
 *   - MG_EV_READ : en-têtes qui n'en finissent pas (431) et début de la requête en attente ;
 *   - MG_EV_POLL : délais d'inactivité ;
 *   - MG_EV_ACCEPT / MG_EV_CLOSE : nombre de connexions.
 * L'état de chaque connexion tient dans c->data (MG_DATA_SIZE octets), copié avec memcpy.
 */
#include "web/inclure_mongoose.h"

#include "web/serveur.h"
#include "web/ressources.h"
#include "util/erreurs.h"
#include "util/utf8.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAILLE_JETON 16   /* octets aléatoires, 32 chiffres hexadécimaux */

#define ENTETES_SECURITE                                                                      \
    "Content-Security-Policy: default-src 'self'; img-src 'self'; style-src 'self'; "        \
    "script-src 'self'; frame-ancestors 'none'\r\n"                                           \
    "X-Content-Type-Options: nosniff\r\n"                                                     \
    "Referrer-Policy: no-referrer\r\n"                                                        \
    "Cross-Origin-Resource-Policy: same-origin\r\n"                                           \
    "Cache-Control: no-store\r\n"

#define TYPE_TEXTE "text/plain; charset=utf-8"
#define TYPE_JSON  "application/json; charset=utf-8"

struct ServeurWeb {
    struct mg_mgr          boucle;
    struct mg_connection  *ecoute;
    GestionnaireApi        gestionnaire;
    void                  *contexte;
    int                    port;
    int                    nb_connexions;   /* connexions acceptées et ouvertes */
    uint64_t               delai_ms;
    char                   jeton[2 * TAILLE_JETON + 1];
    char                   adresse[48];     /* « 127.0.0.1:<port> » */
    char                   hote_ip[32];     /* valeurs admises pour Host */
    char                   hote_nom[32];
    char                   origine_ip[40];  /* valeurs admises pour Origin */
    char                   origine_nom[40];
};

/* État d'une connexion acceptée, rangé dans c->data. */
typedef struct {
    uint64_t derniere_activite;   /* mg_millis() de la dernière lecture ou écriture */
    uint64_t debut_requete;       /* arrivée du premier octet de la requête en attente, 0 sinon */
    uint8_t  comptee;             /* comptée dans nb_connexions */
    uint8_t  refusee;             /* une réponse d'erreur est partie : plus rien n'est lu */
} EtatConnexion;

_Static_assert(sizeof(EtatConnexion) <= MG_DATA_SIZE, "EtatConnexion doit tenir dans c->data");

static EtatConnexion etat_lire(const struct mg_connection *c)
{
    EtatConnexion e;
    memcpy(&e, c->data, sizeof e);
    return e;
}

static void etat_ecrire(struct mg_connection *c, const EtatConnexion *e)
{
    memcpy(c->data, e, sizeof *e);
}

/* ---- Outils ---- */

static int minuscule(int o)
{
    return o >= 'A' && o <= 'Z' ? o - 'A' + 'a' : o;
}

/* Les n octets de a valent texte, casse ASCII ignorée. */
static int egal_sans_casse(const char *a, size_t n, const char *texte)
{
    if (strlen(texte) != n)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (minuscule((unsigned char)a[i]) != minuscule((unsigned char)texte[i]))
            return 0;
    return 1;
}

static int str_vaut(struct mg_str s, const char *texte)
{
    return strlen(texte) == s.len && memcmp(s.buf, texte, s.len) == 0;
}

/* Nombre d'en-têtes nommés nom (casse ignorée) ; *valeur reçoit le premier. */
static int entete_compter(const struct mg_http_message *hm, const char *nom, struct mg_str *valeur)
{
    int n = 0;
    for (size_t i = 0; i < MG_MAX_HTTP_HEADERS && hm->headers[i].name.len > 0; i++) {
        const struct mg_http_header *h = &hm->headers[i];
        if (egal_sans_casse(h->name.buf, h->name.len, nom)) {
            if (n == 0 && valeur != NULL)
                *valeur = h->value;
            n++;
        }
    }
    return n;
}

/* Longueur de la cible (chemin, « ? » et requête) : mongoose la coupe en uri et query. */
static size_t cible_longueur(const struct mg_http_message *hm)
{
    if (hm->query.buf != NULL)
        return (size_t)(hm->query.buf + hm->query.len - hm->uri.buf);
    return hm->uri.len;
}

static int est_api(const struct mg_http_message *hm)
{
    return hm->uri.len >= 5 && memcmp(hm->uri.buf, "/api/", 5) == 0;
}

static const char *raison(int statut)
{
    switch (statut) {
    case 200: return "OK";
    case 201: return "Created";
    case 202: return "Accepted";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 411: return "Length Required";
    case 413: return "Payload Too Large";
    case 414: return "URI Too Long";
    case 422: return "Unprocessable Content";
    case 431: return "Request Header Fields Too Large";
    case 500: return "Internal Server Error";
    case 503: return "Service Unavailable";
    default:  return "";
    }
}

/* Texte (français) des réponses d'erreur produites par le serveur lui-même. */
static const char *texte_erreur(int statut)
{
    switch (statut) {
    case 400: return "Requ\xC3\xAAte invalide.\n";
    case 403: return "Acc\xC3\xA8s refus\xC3\xA9.\n";
    case 404: return "Introuvable.\n";
    case 405: return "M\xC3\xA9thode non autoris\xC3\xA9" "e.\n";
    case 411: return "Corps de longueur inconnue refus\xC3\xA9.\n";
    case 413: return "Corps de requ\xC3\xAAte trop gros.\n";
    case 414: return "Adresse trop longue.\n";
    case 431: return "En-t\xC3\xAAtes trop gros.\n";
    default:  return "Erreur interne.\n";
    }
}

/* Statut accepté pour une réponse du gestionnaire : 200–599, sauf ceux qui n'ont pas de corps. */
static int statut_valide(int statut)
{
    return statut >= 200 && statut <= 599 && statut != 204 && statut != 205 && statut != 304;
}

/*
 * Écrit une réponse complète (en-têtes de sécurité compris) dans le tampon d'envoi.
 * autorise : valeur de l'en-tête Allow (405), ou NULL. fermer : ajoute « Connection: close ».
 * fichier : nom proposé au téléchargement (Content-Disposition), déjà vérifié, ou NULL.
 * Marque la réponse comme terminée pour http_cb (pfn_data = NULL).
 */
static void repondre_fichier(struct mg_connection *c, int statut, const char *type, const char *fichier,
                             const char *corps, size_t n, const char *autorise, int fermer)
{
    Chaine r;
    chaine_init(&r);
    chaine_printf(&r, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n",
                  statut, raison(statut), type, n);
    if (fichier != NULL)
        chaine_printf(&r, "Content-Disposition: attachment; filename=\"%s\"\r\n", fichier);
    chaine_ajouter_texte(&r, ENTETES_SECURITE);
    if (autorise != NULL)
        chaine_printf(&r, "Allow: %s\r\n", autorise);
    if (fermer)
        chaine_ajouter_texte(&r, "Connection: close\r\n");
    chaine_ajouter_texte(&r, "\r\n");
    chaine_ajouter(&r, corps, n);
    if (r.echec || !mg_send(c, r.donnees, r.taille))
        c->is_closing = 1;
    chaine_liberer(&r);
    c->pfn_data = NULL;
}

static void repondre(struct mg_connection *c, int statut, const char *type, const char *corps,
                     size_t n, const char *autorise, int fermer)
{
    repondre_fichier(c, statut, type, NULL, corps, n, autorise, fermer);
}

/* Content-Type choisi par le gestionnaire : 1 à 128 caractères ASCII imprimables. */
static int type_valide(const char *t)
{
    size_t n = 0;
    for (; t[n] != '\0'; n++)
        if ((unsigned char)t[n] < 0x20 || (unsigned char)t[n] > 0x7E || n >= 128)
            return 0;
    return n > 0;
}

/* Nom de fichier proposé : 1 à SERVEUR_MAX_NOM_FICHIER caractères parmi A-Z a-z 0-9 . _ - */
static int nom_fichier_valide(const char *f)
{
    size_t n = 0;
    for (; f[n] != '\0'; n++) {
        char o = f[n];
        int permis = (o >= 'a' && o <= 'z') || (o >= 'A' && o <= 'Z') || (o >= '0' && o <= '9')
                  || o == '.' || o == '_' || o == '-';
        if (!permis || n >= SERVEUR_MAX_NOM_FICHIER)
            return 0;
    }
    return n > 0;
}

/* En-têtes demandés par le gestionnaire : un nom de fichier exige un type. */
static int entetes_valides(const EntetesReponse *e)
{
    if (e->type == NULL)
        return e->fichier == NULL;
    return type_valide(e->type) && (e->fichier == NULL || nom_fichier_valide(e->fichier));
}

/* Répond une erreur puis ferme : plus rien n'est lu ni analysé sur cette connexion. */
static void refuser(struct mg_connection *c, int statut, const char *autorise)
{
    const char *texte = texte_erreur(statut);
    repondre(c, statut, TYPE_TEXTE, texte, strlen(texte), autorise, 1);
    c->recv.len = 0;     /* dans MG_EV_HTTP_HDRS, http_cb voit le tampon modifié et se détache */
    c->pfn = NULL;       /* plus d'analyse HTTP sur cette connexion */
    c->is_draining = 1;  /* envoyer la réponse, puis fermer */
    EtatConnexion e = etat_lire(c);
    e.refusee = 1;
    etat_ecrire(c, &e);
}

/* Plus de SERVEUR_MAX_ENVOI octets de réponses attendent encore d'être envoyés quand une nouvelle
 * requête arrive : le client enchaîne les requêtes sans lire les réponses (un navigateur attend
 * la fin d'une réponse avant d'envoyer la requête suivante sur la même connexion). */
static int envoi_sature(const struct mg_connection *c)
{
    return c->send.len > SERVEUR_MAX_ENVOI;
}

/* Ferme tout de suite, sans répondre (le client ne lirait pas la réponse) : ce qui reste à
 * envoyer est abandonné et plus rien n'est lu ni analysé sur cette connexion. */
static void abandonner(struct mg_connection *c)
{
    c->recv.len = 0;     /* http_cb voit le tampon modifié et se détache */
    c->pfn = NULL;
    c->pfn_data = NULL;
    c->is_closing = 1;
    EtatConnexion e = etat_lire(c);
    e.refusee = 1;
    etat_ecrire(c, &e);
}

/* ---- Vérifications ---- */

static int hote_valide(const ServeurWeb *s, const struct mg_http_message *hm)
{
    struct mg_str v = { NULL, 0 };
    if (entete_compter(hm, "Host", &v) != 1)
        return 0;
    return egal_sans_casse(v.buf, v.len, s->hote_ip) || egal_sans_casse(v.buf, v.len, s->hote_nom);
}

static int origine_valide(const ServeurWeb *s, const struct mg_http_message *hm)
{
    struct mg_str v = { NULL, 0 };
    int n = entete_compter(hm, "Origin", &v);
    if (n == 0)
        return 1;
    if (n > 1)
        return 0;
    return egal_sans_casse(v.buf, v.len, s->origine_ip) || egal_sans_casse(v.buf, v.len, s->origine_nom);
}

/* Jeton présent une seule fois et égal, comparé en temps constant. */
static int jeton_valide(const ServeurWeb *s, const struct mg_http_message *hm)
{
    struct mg_str v = { NULL, 0 };
    if (entete_compter(hm, "X-SupMail-Jeton", &v) != 1 || v.len != 2 * TAILLE_JETON)
        return 0;
    unsigned char difference = 0;
    for (size_t i = 0; i < v.len; i++)
        difference |= (unsigned char)(v.buf[i] ^ s->jeton[i]);
    return difference == 0;
}

/*
 * Toutes les règles de serveur.h, dans l'ordre : limites, forme de la cible, Host, Origin,
 * méthode, jeton. Renvoie 0 si la requête passe, sinon le statut d'erreur (et *autorise pour 405).
 */
static int examiner(const ServeurWeb *s, const struct mg_http_message *hm, const char **autorise)
{
    *autorise = NULL;
    if (hm->head.len > SERVEUR_MAX_ENTETES)
        return 431;
    if (entete_compter(hm, "Transfer-Encoding", NULL) > 0)
        return 411;
    if (hm->body.len > SERVEUR_MAX_CORPS)
        return 413;
    size_t n = cible_longueur(hm);
    if (n > SERVEUR_MAX_CIBLE)
        return 414;
    if (n == 0 || hm->uri.buf[0] != '/')
        return 400;                              /* ni « http://… » ni « * » */
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)hm->uri.buf[i] <= 0x20 || (unsigned char)hm->uri.buf[i] >= 0x7F)
            return 400;
    if (!hote_valide(s, hm) || !origine_valide(s, hm))
        return 403;
    int get = str_vaut(hm->method, "GET"), post = str_vaut(hm->method, "POST");
    if (est_api(hm)) {
        if (!get && !post) {
            *autorise = "GET, POST";
            return 405;
        }
        if (!jeton_valide(s, hm))
            return 403;
    } else if (!get) {
        *autorise = "GET";
        return 405;
    }
    return 0;
}

/* ---- Réponses ---- */

static void servir_fichier(ServeurWeb *s, struct mg_connection *c, const struct mg_http_message *hm)
{
    const Ressource *r = ressource_trouver(hm->uri.buf, hm->uri.len);
    if (r == NULL) {
        const char *texte = texte_erreur(404);
        repondre(c, 404, TYPE_TEXTE, texte, strlen(texte), NULL, 0);
        return;
    }
    Chaine corps;
    chaine_init(&corps);
    if (ressource_assembler(r, s->jeton, &corps) == SM_OK) {
        repondre(c, 200, r->type, corps.donnees, corps.taille, NULL, 0);
    } else {
        const char *texte = texte_erreur(500);
        repondre(c, 500, TYPE_TEXTE, texte, strlen(texte), NULL, 0);
    }
    chaine_liberer(&corps);
}

static void servir_api(ServeurWeb *s, struct mg_connection *c, const struct mg_http_message *hm)
{
    if (s->gestionnaire == NULL) {
        const char *texte = texte_erreur(404);
        repondre(c, 404, TYPE_TEXTE, texte, strlen(texte), NULL, 0);
        return;
    }
    char cible[SERVEUR_MAX_CIBLE + 1];
    size_t n_cible = cible_longueur(hm);          /* <= SERVEUR_MAX_CIBLE (examiner) */
    memcpy(cible, hm->uri.buf, n_cible);
    cible[n_cible] = '\0';

    Chaine corps, reponse;
    chaine_init(&corps);
    chaine_init(&reponse);
    chaine_ajouter(&corps, hm->body.buf, hm->body.len);   /* copie terminée par NUL */
    int statut = 200;
    int code = SM_ERR_MEMOIRE;
    EntetesReponse entetes = { NULL, NULL };
    if (!corps.echec)
        code = s->gestionnaire(s->contexte, str_vaut(hm->method, "POST") ? "POST" : "GET", cible,
                               corps.donnees, hm->body.len, &reponse, &statut, &entetes);
    if (code == SM_OK && !reponse.echec && statut_valide(statut) && entetes_valides(&entetes)) {
        repondre_fichier(c, statut, entetes.type != NULL ? entetes.type : TYPE_JSON, entetes.fichier,
                         reponse.donnees, reponse.taille, NULL, 0);
    } else {
        const char *texte = texte_erreur(500);
        repondre(c, 500, TYPE_TEXTE, texte, strlen(texte), NULL, 0);
    }
    chaine_liberer(&corps);
    chaine_liberer(&reponse);
}

/* ---- Événements ---- */

static void accepter(ServeurWeb *s, struct mg_connection *c)
{
    EtatConnexion e;
    memset(&e, 0, sizeof e);
    if (s->nb_connexions >= SERVEUR_MAX_CONNEXIONS) {
        c->pfn = NULL;
        c->is_closing = 1;
        e.refusee = 1;
    } else {
        s->nb_connexions++;
        e.comptee = 1;
        e.derniere_activite = mg_millis();
    }
    etat_ecrire(c, &e);
}

/* Après le passage de http_cb sur les octets reçus. */
static void lire(struct mg_connection *c)
{
    EtatConnexion e = etat_lire(c);
    uint64_t maintenant = mg_millis();
    e.derniere_activite = maintenant;
    /* Après un refus, une requête illisible (http_cb vide alors le tampon et passe en
     * is_draining sans répondre) ou « Connection: close » : ce qui arrive encore est jeté. */
    if (e.refusee || c->is_draining) {
        e.refusee = 1;
        c->pfn = NULL;
        c->recv.len = 0;
        etat_ecrire(c, &e);
        return;
    }
    if (c->recv.len == 0) {
        e.debut_requete = 0;
    } else {
        if (e.debut_requete == 0)
            e.debut_requete = maintenant;
        /* En-têtes sans fin : http_cb attendrait jusqu'à MG_MAX_RECV_SIZE (3 Mio). */
        int n = mg_http_get_request_len(c->recv.buf, c->recv.len);
        if (n < 0 || (n == 0 && c->recv.len > SERVEUR_MAX_ENTETES)) {
            etat_ecrire(c, &e);
            refuser(c, n < 0 ? 400 : 431, NULL);
            return;
        }
    }
    etat_ecrire(c, &e);
}

static void surveiller(const ServeurWeb *s, struct mg_connection *c, uint64_t maintenant)
{
    EtatConnexion e = etat_lire(c);
    if (maintenant > e.derniere_activite && maintenant - e.derniere_activite > s->delai_ms)
        c->is_closing = 1;
    else if (e.debut_requete != 0 && maintenant > e.debut_requete &&
             maintenant - e.debut_requete > s->delai_ms)
        c->is_closing = 1;          /* requête envoyée au compte-gouttes */
}

static void message(ServeurWeb *s, struct mg_connection *c, const struct mg_http_message *hm)
{
    /* À la fermeture, http_cb livre ce qui a été reçu même si le corps est incomplet. */
    if (c->is_closing || c->is_draining) {
        c->pfn_data = NULL;
        return;
    }
    if (envoi_sature(c)) {                       /* déjà vu sur les en-têtes ; par prudence */
        abandonner(c);
        return;
    }
    EtatConnexion e = etat_lire(c);
    e.debut_requete = 0;
    etat_ecrire(c, &e);
    const char *autorise;
    int statut = examiner(s, hm, &autorise);     /* déjà fait sur les en-têtes ; par prudence */
    if (statut != 0)
        refuser(c, statut, autorise);
    else if (est_api(hm))
        servir_api(s, c, hm);
    else
        servir_fichier(s, c, hm);
}

static void evenement(struct mg_connection *c, int ev, void *donnees)
{
    ServeurWeb *s = c->fn_data;
    if (!c->is_accepted)
        return;                     /* l'écoute elle-même : rien à faire */
    switch (ev) {
    case MG_EV_ACCEPT:
        accepter(s, c);
        break;
    case MG_EV_READ:
        lire(c);
        break;
    case MG_EV_WRITE: {
        EtatConnexion e = etat_lire(c);
        e.derniere_activite = mg_millis();
        etat_ecrire(c, &e);
        break;
    }
    case MG_EV_POLL:
        surveiller(s, c, *(const uint64_t *)donnees);
        break;
    case MG_EV_HTTP_HDRS:
        if (!c->is_closing && !c->is_draining && envoi_sature(c)) {
            abandonner(c);
        } else if (!c->is_closing && !c->is_draining) {
            const char *autorise;
            int statut = examiner(s, donnees, &autorise);
            if (statut != 0)
                refuser(c, statut, autorise);
        }
        break;
    case MG_EV_HTTP_MSG:
        message(s, c, donnees);
        break;
    case MG_EV_CLOSE:
        if (etat_lire(c).comptee && s->nb_connexions > 0)
            s->nb_connexions--;
        break;
    default:
        break;
    }
}

/* ---- Interface ---- */

int serveur_demarrer(ServeurWeb **sortie, int port, GestionnaireApi g, void *contexte)
{
    mongoose_rendre_muet();
    if (sortie == NULL)
        return SM_ERR_ARGUMENT;
    *sortie = NULL;
    if (port < 0 || port > 65535 || port == 80)   /* 80 : voir serveur.h */
        return SM_ERR_ARGUMENT;

    ServeurWeb *s = calloc(1, sizeof *s);
    if (s == NULL)
        return SM_ERR_MEMOIRE;
    unsigned char alea[TAILLE_JETON];
    if (!mg_random(alea, sizeof alea)) {     /* faux : générateur faible, refusé */
        free(s);
        return SM_ERR_ES;
    }
    static const char HEX[] = "0123456789abcdef";
    for (size_t i = 0; i < TAILLE_JETON; i++) {
        s->jeton[2 * i] = HEX[alea[i] >> 4];
        s->jeton[2 * i + 1] = HEX[alea[i] & 0x0F];
    }
    s->jeton[2 * TAILLE_JETON] = '\0';
    memset(alea, 0, sizeof alea);
    s->gestionnaire = g;
    s->contexte = contexte;
    s->delai_ms = SERVEUR_DELAI_INACTIVITE;

    mg_mgr_init(&s->boucle);
    char url[40];
    snprintf(url, sizeof url, "http://127.0.0.1:%d", port);   /* la seule adresse possible */
    s->ecoute = mg_http_listen(&s->boucle, url, evenement, s);
    const struct mg_addr *loc = s->ecoute != NULL ? &s->ecoute->loc : NULL;
    if (loc == NULL || loc->is_ip6 || loc->addr.ip[0] != 127 || loc->addr.ip[1] != 0 ||
        loc->addr.ip[2] != 0 || loc->addr.ip[3] != 1 || mg_ntohs(loc->port) == 0) {
        mg_mgr_free(&s->boucle);
        free(s);
        return SM_ERR_ES;
    }
    s->port = mg_ntohs(loc->port);
    snprintf(s->adresse, sizeof s->adresse, "%u.%u.%u.%u:%d", (unsigned)loc->addr.ip[0],
             (unsigned)loc->addr.ip[1], (unsigned)loc->addr.ip[2], (unsigned)loc->addr.ip[3], s->port);
    snprintf(s->hote_ip, sizeof s->hote_ip, "127.0.0.1:%d", s->port);
    snprintf(s->hote_nom, sizeof s->hote_nom, "localhost:%d", s->port);
    snprintf(s->origine_ip, sizeof s->origine_ip, "http://127.0.0.1:%d", s->port);
    snprintf(s->origine_nom, sizeof s->origine_nom, "http://localhost:%d", s->port);
    *sortie = s;
    return SM_OK;
}

void serveur_poll(ServeurWeb *s, int ms)
{
    if (s != NULL)
        mg_mgr_poll(&s->boucle, ms > 0 ? ms : 0);
}

void serveur_attendre(ServeurWeb *s, int ms)
{
    if (s == NULL || ms <= 0)
        return;
    uint64_t fin = mg_millis() + (uint64_t)ms;
    for (uint64_t t = mg_millis(); t < fin; t = mg_millis())
        mg_mgr_poll(&s->boucle, (int)(fin - t));
}

void serveur_arreter(ServeurWeb *s)
{
    if (s == NULL)
        return;
    mg_mgr_free(&s->boucle);
    memset(s->jeton, 0, sizeof s->jeton);
    free(s);
}

const char *serveur_jeton(const ServeurWeb *s)
{
    return s != NULL ? s->jeton : "";
}

int serveur_port(const ServeurWeb *s)
{
    return s != NULL ? s->port : 0;
}

const char *serveur_adresse(const ServeurWeb *s)
{
    return s != NULL ? s->adresse : "";
}

void serveur_delai_inactivite(ServeurWeb *s, int ms)
{
    if (s != NULL && ms > 0)
        s->delai_ms = (uint64_t)ms;
}

struct mg_mgr *serveur_boucle(ServeurWeb *s)
{
    return s != NULL ? &s->boucle : NULL;
}

/* ---- Paramètres de la chaîne de requête ---- */

static int hex_valeur(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/* Décode les n octets de v (%XX, « + ») dans valeur ; UTF-8 valide et sans NUL exigés. */
static int parametre_decoder(const char *v, size_t n, char *valeur, size_t taille)
{
    size_t j = 0;
    for (size_t i = 0; i < n; i++) {
        int octet = (unsigned char)v[i];
        if (v[i] == '+') {
            octet = ' ';
        } else if (v[i] == '%') {
            int fort = i + 1 < n ? hex_valeur(v[i + 1]) : -1;
            int faible = i + 2 < n ? hex_valeur(v[i + 2]) : -1;
            if (fort < 0 || faible < 0)
                return SM_ERR_FORMAT;
            octet = fort * 16 + faible;
            i += 2;
        }
        if (octet == 0)
            return SM_ERR_FORMAT;
        if (j + 1 >= taille)
            return SM_ERR_LIMITE;
        valeur[j++] = (char)octet;
    }
    valeur[j] = '\0';
    for (size_t k = 0; k < j;) {
        size_t l = utf8_sequence_valide((const unsigned char *)valeur + k, j - k);
        if (l == 0)
            return SM_ERR_FORMAT;
        k += l;
    }
    return SM_OK;
}

int serveur_parametre(const char *chemin, const char *nom, char *valeur, size_t taille)
{
    if (valeur != NULL && taille > 0)
        valeur[0] = '\0';
    if (chemin == NULL || nom == NULL || nom[0] == '\0' || valeur == NULL || taille == 0)
        return SM_ERR_ARGUMENT;
    const char *p = strchr(chemin, '?');
    if (p == NULL)
        return SM_ERR_INTROUVABLE;
    p++;
    size_t n_nom = strlen(nom);
    while (*p != '\0') {
        const char *fin = strchr(p, '&');
        if (fin == NULL)
            fin = p + strlen(p);
        const char *egal = memchr(p, '=', (size_t)(fin - p));
        const char *fin_nom = egal != NULL ? egal : fin;
        if ((size_t)(fin_nom - p) == n_nom && memcmp(p, nom, n_nom) == 0) {
            const char *v = egal != NULL ? egal + 1 : fin;
            int code = parametre_decoder(v, (size_t)(fin - v), valeur, taille);
            if (code != SM_OK)
                valeur[0] = '\0';
            return code;
        }
        p = *fin != '\0' ? fin + 1 : fin;
    }
    return SM_ERR_INTROUVABLE;
}
