/*
 * client_ia.c — client du serveur d'IA local llama-server (voir client_ia.h).
 *
 * Un appel = une connexion mongoose (mg_http_connect) dont l'état (Echange) vit sur la pile de
 * l'appelant. La boucle tourne jusqu'à la fermeture de la connexion (MG_EV_CLOSE), délai
 * dépassé compris : fn_data ne survit jamais à l'appel.
 *
 * Événements de la connexion, reçus après http_cb (l'analyseur HTTP de mongoose) :
 *   MG_EV_RESOLVE    socket créée, connect() pas encore appelé : refus rapide (plateforme) ;
 *   MG_EV_CONNECT    envoi de la requête ;
 *   MG_EV_HTTP_HDRS  en-têtes complets : leur taille, et le Content-Length annoncé ;
 *   MG_EV_READ       octets reçus : taille des en-têtes et du corps en cours de réception,
 *                    réponse que http_cb n'a pas pu analyser ;
 *   MG_EV_HTTP_MSG   réponse complète : statut, corps copié (http_cb livre aussi, à la
 *                    fermeture, un corps plus court que son Content-Length : vérifié ici) ;
 *   MG_EV_ERROR, MG_EV_CLOSE.
 * Toute limite dépassée ferme la connexion tout de suite, sans lire la suite.
 */
#include "web/inclure_mongoose.h"
#include "cJSON.h"

#include "ai_client/client_ia.h"
#include "util/erreurs.h"
#include "util/plateforme.h"
#include "util/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TRANCHE_MS     50     /* attente maximale d'un tour de boucle */
#define SURSIS_MS      1000   /* après la limite : attente de la fermeture, par prudence */
/* Après /health, la complétion ne part que s'il reste au moins 1/RESTE_MIN_DIVISEUR de la
 * limite de temps de l'appel (2,5 s sur 10 s) : en deçà, elle ne pourrait pas finir. */
#define RESTE_MIN_DIVISEUR 4

typedef enum { ETAT_INCONNU = 0, ETAT_DISPONIBLE, ETAT_INDISPONIBLE } EtatServeur;

struct ClientIa {
    struct mg_mgr  *boucle;
    struct mg_mgr   propre;          /* boucle à lui, si aucune n'a été donnée */
    int             boucle_propre;
    char            url[40];         /* « http://127.x.y.z:port », pour mg_http_connect */
    char            hote[32];        /* valeur de l'en-tête Host */
    uint32_t        delai_ms;
    uint32_t        limite_ms;       /* limite de l'appel en cours : delai_ms ou moins */
    EtatServeur     etat;
    uint64_t        verifie_ms;      /* horloge de la dernière vérification */
    uint64_t      (*horloge)(void *);
    void           *contexte_horloge;
    IaCause         cause;
    int             statut;
    uint64_t        duree_ms;
    int             en_cours;        /* un appel fait tourner la boucle */
};

/* État d'un échange (une requête, une réponse), rangé dans fn_data. */
typedef struct {
    const char *requete;
    size_t      n;
    Chaine      corps;       /* corps de la réponse complète */
    int         statut;      /* statut HTTP lu, 0 sinon */
    IaCause     cause;       /* AUCUNE tant que rien n'a échoué */
    int         connecte;    /* MG_EV_CONNECT reçu */
    int         fini;        /* réponse complète reçue */
    int         ferme;       /* MG_EV_CLOSE reçu */
} Echange;

/* ---- Outils ---- */

static int minuscule(int o)
{
    return o >= 'A' && o <= 'Z' ? o - 'A' + 'a' : o;
}

/* s commence par p (casse ASCII ignorée). */
static int commence_par(const char *s, const char *p)
{
    for (; *p != '\0'; s++, p++)
        if (*s == '\0' || minuscule((unsigned char)*s) != minuscule((unsigned char)*p))
            return 0;
    return 1;
}

/* Nombre décimal sans signe ni zéro initial (« 0 » seul admis), au plus max. Renvoie le nombre
 * de caractères lus, 0 si invalide. */
static size_t lire_nombre(const char *s, unsigned long max, unsigned long *valeur)
{
    size_t i = 0;
    unsigned long v = 0;
    while (s[i] >= '0' && s[i] <= '9') {
        if (i == 1 && s[0] == '0')
            return 0;
        v = v * 10 + (unsigned long)(s[i] - '0');     /* v <= max avant : pas de débordement */
        if (v > max)
            return 0;
        i++;
    }
    *valeur = v;
    return i;
}

/* « http://HÔTE[:PORT][/] », HÔTE = 127.x.y.z ou localhost. 1 si admise. */
static int url_analyser(const char *url, unsigned long octets[4], unsigned long *port)
{
    if (!commence_par(url, "http://"))
        return 0;
    const char *p = url + 7;
    size_t n;
    if (commence_par(p, "localhost") && (p[9] == ':' || p[9] == '/' || p[9] == '\0')) {
        octets[0] = 127, octets[1] = 0, octets[2] = 0, octets[3] = 1;
        p += 9;
    } else {
        for (int i = 0; i < 4; i++) {
            if ((n = lire_nombre(p, 255, &octets[i])) == 0)
                return 0;
            p += n;
            if (i < 3 && *p++ != '.')
                return 0;
        }
        if (octets[0] != 127)
            return 0;
    }
    *port = 80;
    if (*p == ':') {
        p++;
        if ((n = lire_nombre(p, 65535, port)) == 0 || *port == 0)
            return 0;
        p += n;
    }
    if (*p == '/')
        p++;
    return *p == '\0';
}

static int texte_utf8_valide(const char *s)
{
    size_t n = strlen(s);
    for (size_t i = 0; i < n;) {
        size_t l = utf8_sequence_valide((const unsigned char *)s + i, n - i);
        if (l == 0)
            return 0;
        i += l;
    }
    return 1;
}

/* Millisecondes écoulées depuis debut (valeur de mg_millis). Sous Windows, mg_millis est
 * GetTickCount, qui repasse par 0 tous les 49,7 jours : la différence est prise modulo 2^32,
 * juste pour toute durée de moins de 49 jours. */
static uint32_t ecoule_ms(uint64_t debut)
{
    return (uint32_t)((uint32_t)mg_millis() - (uint32_t)debut);
}

static uint64_t maintenant(const ClientIa *c)
{
    return c->horloge != NULL ? c->horloge(c->contexte_horloge) : mg_millis();
}

static int code_de(IaCause cause)
{
    switch (cause) {
    case IA_CAUSE_AUCUNE:     return SM_OK;
    case IA_CAUSE_TROP_GROS:  return SM_ERR_TAILLE;
    case IA_CAUSE_ENVELOPPE:  return SM_ERR_FORMAT;
    case IA_CAUSE_MEMOIRE:    return SM_ERR_MEMOIRE;
    default:                  return SM_ERR_ES;
    }
}

/* ---- Échange HTTP ---- */

/* Statut d'une ligne d'état « HTTP/x.y NNN … », 0 s'il est illisible. */
static int statut_lire(const struct mg_http_message *hm)
{
    if (hm->method.len < 5 || memcmp(hm->method.buf, "HTTP/", 5) != 0 || hm->uri.len != 3)
        return 0;
    int v = 0;
    for (size_t i = 0; i < 3; i++) {
        char ch = hm->uri.buf[i];
        if (ch < '0' || ch > '9')
            return 0;
        v = v * 10 + (ch - '0');
    }
    return v >= 100 && v <= 599 ? v : 0;
}

/* Le Content-Length, s'il est présent, vaut-il n ? (Absent : 1.) */
static int longueur_conforme(struct mg_http_message *hm, size_t n)
{
    struct mg_str *v = mg_http_get_header(hm, "Content-Length");
    if (v == NULL)
        return 1;
    size_t annonce = 0;
    if (v->len == 0)
        return 0;
    for (size_t i = 0; i < v->len; i++) {
        char ch = v->buf[i];
        if (ch < '0' || ch > '9' || annonce > (SIZE_MAX - 9) / 10)
            return 0;
        annonce = annonce * 10 + (size_t)(ch - '0');
    }
    return annonce == n;
}

/* Échec : la connexion est fermée tout de suite ; ce qui est reçu est jeté et plus rien n'est
 * analysé (http_cb, s'il est en cours, voit le tampon modifié et se détache). */
static void echouer(struct mg_connection *conn, Echange *e, IaCause cause)
{
    if (e->cause == IA_CAUSE_AUCUNE && !e->fini)
        e->cause = cause;
    conn->pfn = NULL;
    conn->recv.len = 0;
    conn->is_closing = 1;
}

static void entetes_recus(struct mg_connection *conn, Echange *e, struct mg_http_message *hm)
{
    e->statut = statut_lire(hm);
    if (hm->head.len > CLIENT_IA_MAX_ENTETES)
        echouer(conn, e, IA_CAUSE_ENVELOPPE);
    else if (mg_http_get_header(hm, "Transfer-Encoding") == NULL && hm->body.len != (size_t)-1 &&
             hm->body.len > CLIENT_IA_MAX_REPONSE)
        echouer(conn, e, IA_CAUSE_TROP_GROS);           /* Content-Length annoncé */
}

/* Après http_cb : la réponse n'est pas encore complète (sinon elle a été livrée et retirée). */
static void octets_recus(struct mg_connection *conn, Echange *e)
{
    if (conn->is_draining) {                 /* http_cb n'a pas pu l'analyser */
        echouer(conn, e, IA_CAUSE_ENVELOPPE);
        return;
    }
    if (conn->recv.len == 0)
        return;
    int n = mg_http_get_request_len(conn->recv.buf, conn->recv.len);
    if (n < 0 || (n == 0 && conn->recv.len > CLIENT_IA_MAX_ENTETES) ||
        (size_t)n > CLIENT_IA_MAX_ENTETES)
        echouer(conn, e, IA_CAUSE_ENVELOPPE);
    else if (n > 0 && conn->recv.len - (size_t)n > CLIENT_IA_MAX_REPONSE)
        echouer(conn, e, IA_CAUSE_TROP_GROS);           /* tel que reçu, morceaux compris */
}

static void reponse_recue(struct mg_connection *conn, Echange *e, struct mg_http_message *hm)
{
    conn->pfn = NULL;                /* une seule réponse ; la suite éventuelle est ignorée */
    conn->is_closing = 1;
    e->statut = statut_lire(hm);
    if (e->statut == 0 || hm->head.len > CLIENT_IA_MAX_ENTETES)
        e->cause = IA_CAUSE_ENVELOPPE;
    else if (hm->body.len > CLIENT_IA_MAX_REPONSE)
        e->cause = IA_CAUSE_TROP_GROS;
    else if (!longueur_conforme(hm, hm->body.len))
        e->cause = IA_CAUSE_CONNEXION;               /* coupée avant la fin du corps annoncé */
    else if (chaine_ajouter(&e->corps, hm->body.buf, hm->body.len) != SM_OK)
        e->cause = IA_CAUSE_MEMOIRE;
    else
        e->fini = 1;
}

static void evenement(struct mg_connection *conn, int ev, void *donnees)
{
    Echange *e = conn->fn_data;
    if (e == NULL)
        return;
    int en_vie = !e->fini && e->cause == IA_CAUSE_AUCUNE;
    switch (ev) {
    case MG_EV_RESOLVE:
        pf_socket_refus_rapide((uintptr_t)conn->fd);
        break;
    case MG_EV_CONNECT:
        e->connecte = 1;
        if (en_vie && !mg_send(conn, e->requete, e->n))
            echouer(conn, e, IA_CAUSE_MEMOIRE);
        break;
    case MG_EV_HTTP_HDRS:
        if (en_vie)
            entetes_recus(conn, e, donnees);
        break;
    case MG_EV_READ:
        if (en_vie)
            octets_recus(conn, e);
        break;
    case MG_EV_HTTP_MSG:
        if (en_vie)
            reponse_recue(conn, e, donnees);
        break;
    case MG_EV_ERROR:
        /* Avant la connexion : refus ou erreur de socket. Après : réponse que http_cb refuse
         * (Transfer-Encoding inconnu, morceau invalide). */
        if (en_vie)
            e->cause = e->connecte ? IA_CAUSE_ENVELOPPE : IA_CAUSE_CONNEXION;
        break;
    case MG_EV_CLOSE:
        if (en_vie)
            e->cause = IA_CAUSE_CONNEXION;           /* fermée sans réponse complète */
        e->ferme = 1;
        conn->fn_data = NULL;
        break;
    default:
        break;
    }
}

/*
 * Envoie la requête (n octets) et attend la réponse complète, au plus jusqu'à c->limite_ms
 * après debut (valeur de mg_millis au début de l'appel public : un appel qui fait deux
 * échanges n'a qu'une limite), puis la fermeture de la connexion. Renvoie la cause (AUCUNE :
 * réponse complète dans e->corps, statut dans e->statut). e->corps est à libérer par
 * l'appelant. c->duree_ms reçoit le temps écoulé depuis debut.
 */
static IaCause echanger(ClientIa *c, uint64_t debut, const char *requete, size_t n, Echange *e)
{
    memset(e, 0, sizeof *e);
    chaine_init(&e->corps);
    e->requete = requete;
    e->n = n;
    c->en_cours = 1;
    struct mg_connection *conn = mg_http_connect(c->boucle, c->url, evenement, e);
    if (conn == NULL) {
        e->cause = IA_CAUSE_MEMOIRE;
        e->ferme = 1;
    }
    while (!e->ferme) {
        uint32_t ecoule = ecoule_ms(debut);
        if (ecoule >= c->limite_ms) {
            if (!conn->is_closing)
                echouer(conn, e, IA_CAUSE_DELAI);
            if (ecoule - c->limite_ms > SURSIS_MS) {
                conn->fn = NULL;                     /* jamais vu ; par prudence */
                conn->fn_data = NULL;
                break;
            }
        }
        uint32_t reste = ecoule < c->limite_ms ? c->limite_ms - ecoule : 0;
        mg_mgr_poll(c->boucle, (int)(reste < TRANCHE_MS ? reste : TRANCHE_MS));
    }
    c->en_cours = 0;
    c->duree_ms = ecoule_ms(debut);
    c->statut = e->statut;
    if (e->cause == IA_CAUSE_AUCUNE && !e->fini)
        e->cause = IA_CAUSE_CONNEXION;
    return e->cause;
}

/* Note l'état du serveur après un échange. */
static void noter(ClientIa *c, EtatServeur etat)
{
    c->etat = etat;
    c->verifie_ms = maintenant(c);
}

/* ---- Interface ---- */

int client_ia_creer(ClientIa **sortie, const char *url, struct mg_mgr *boucle, int delai_ms)
{
    if (sortie == NULL)
        return SM_ERR_ARGUMENT;
    *sortie = NULL;
    unsigned long o[4], port;
    if (!url_analyser(url != NULL ? url : CLIENT_IA_URL_DEFAUT, o, &port))
        return SM_ERR_ARGUMENT;
    ClientIa *c = calloc(1, sizeof *c);
    if (c == NULL)
        return SM_ERR_MEMOIRE;
    snprintf(c->hote, sizeof c->hote, "%lu.%lu.%lu.%lu:%lu", o[0], o[1], o[2], o[3], port);
    snprintf(c->url, sizeof c->url, "http://%s", c->hote);
    c->delai_ms = delai_ms > 0 ? (uint32_t)delai_ms : CLIENT_IA_DELAI_DEFAUT;
    c->limite_ms = c->delai_ms;
    mongoose_rendre_muet();
    if (boucle == NULL) {
        mg_mgr_init(&c->propre);
        c->boucle = &c->propre;
        c->boucle_propre = 1;
    } else {
        c->boucle = boucle;
    }
    *sortie = c;
    return SM_OK;
}

void client_ia_liberer(ClientIa *c)
{
    if (c == NULL)
        return;
    if (c->boucle_propre)
        mg_mgr_free(&c->propre);
    free(c);
}

/* GET /health, dans la limite de temps de l'appel commencé à debut. */
static int verifier_depuis(ClientIa *c, uint64_t debut)
{
    if (c->en_cours)
        return 0;
    Chaine requete;
    chaine_init(&requete);
    chaine_printf(&requete, "GET /health HTTP/1.1\r\nHost: %s\r\nAccept: application/json\r\n"
                            "Connection: close\r\n\r\n", c->hote);
    IaCause cause = IA_CAUSE_MEMOIRE;
    c->statut = 0;
    if (!requete.echec) {
        Echange e;
        cause = echanger(c, debut, requete.donnees, requete.taille, &e);
        if (cause == IA_CAUSE_AUCUNE && e.statut != 200)
            cause = IA_CAUSE_HTTP;
        chaine_liberer(&e.corps);
    }
    chaine_liberer(&requete);
    c->cause = cause;
    noter(c, cause == IA_CAUSE_AUCUNE ? ETAT_DISPONIBLE : ETAT_INDISPONIBLE);
    return c->etat == ETAT_DISPONIBLE;
}

/* client_ia_disponible, dans la limite de temps de l'appel commencé à debut. */
static int disponible_depuis(ClientIa *c, uint64_t debut)
{
    if (c->etat != ETAT_INCONNU) {
        uint64_t t = maintenant(c);
        /* Horloge qui recule : l'état n'est plus daté, il est revérifié. */
        if (t >= c->verifie_ms && t - c->verifie_ms < CLIENT_IA_REVERIFICATION)
            return c->etat == ETAT_DISPONIBLE;
    }
    return verifier_depuis(c, debut);
}

int client_ia_verifier(ClientIa *c)
{
    if (c == NULL || c->en_cours)
        return 0;
    c->limite_ms = c->delai_ms;
    return verifier_depuis(c, mg_millis());
}

int client_ia_disponible(ClientIa *c)
{
    if (c == NULL)
        return 0;
    if (!c->en_cours)
        c->limite_ms = c->delai_ms;
    return disponible_depuis(c, mg_millis());
}

/* U+2060 WORD JOINER, inséré entre « < » et « | » (invisible, sans effet sur le sens). */
static const char JOINT[] = "\xE2\x81\xA0";
#define JOINT_N (sizeof JOINT - 1)

/*
 * Copie de texte où chaque « <| » devient « < U+2060 | ». llama-server rend le gabarit de
 * conversation en un seul texte, puis le découpe en jetons en reconnaissant les jetons
 * spéciaux écrits en clair : « <|im_end|> » dans un message fermerait le tour au niveau des
 * jetons, par-dessus les délimiteurs <email_…>. Les jetons de contrôle de Qwen2.5 (ChatML :
 * <|im_start|>, <|im_end|>, <|endoftext|>…), comme ceux de Llama 3 ou Phi-3, commencent tous
 * par « <| » : la coupure suffit, et aucune nouvelle suite « <| » ne peut apparaître. NULL si la
 * mémoire manque ; à libérer par free.
 */
static char *neutraliser_jetons(const char *texte)
{
    size_t n = strlen(texte), nb = 0;
    for (size_t i = 0; i + 1 < n; i++)
        if (texte[i] == '<' && texte[i + 1] == '|')
            nb++;
    if (nb > (SIZE_MAX - 1 - n) / JOINT_N)
        return NULL;
    char *s = malloc(n + nb * JOINT_N + 1);
    if (s == NULL)
        return NULL;
    size_t j = 0;
    for (size_t i = 0; i < n; i++) {
        s[j++] = texte[i];
        if (texte[i] == '<' && texte[i + 1] == '|') {      /* texte[n] est le NUL final */
            memcpy(s + j, JOINT, JOINT_N);
            j += JOINT_N;
        }
    }
    s[j] = '\0';
    return s;
}

/* Corps JSON de la requête de complétion (cJSON_free), NULL si la mémoire manque. */
static char *corps_completion(const char *systeme, const char *utilisateur, cJSON *schema,
                              int max_tokens)
{
    cJSON *r = cJSON_CreateObject();
    cJSON *messages = cJSON_AddArrayToObject(r, "messages");
    cJSON *sys = cJSON_CreateObject(), *util = cJSON_CreateObject();
    int ok = r != NULL && messages != NULL && sys != NULL && util != NULL;
    if (ok) {
        cJSON_AddItemToArray(messages, sys);
        cJSON_AddItemToArray(messages, util);
    } else {
        cJSON_Delete(sys);
        cJSON_Delete(util);
    }
    cJSON *format = NULL;
    ok = ok && cJSON_AddStringToObject(sys, "role", "system") != NULL &&
         cJSON_AddStringToObject(sys, "content", systeme) != NULL &&
         cJSON_AddStringToObject(util, "role", "user") != NULL &&
         cJSON_AddStringToObject(util, "content", utilisateur) != NULL &&
         cJSON_AddNumberToObject(r, "temperature", 0) != NULL &&
         cJSON_AddNumberToObject(r, "max_tokens", max_tokens) != NULL &&
         cJSON_AddTrueToObject(r, "cache_prompt") != NULL &&
         (format = cJSON_AddObjectToObject(r, "response_format")) != NULL &&
         cJSON_AddStringToObject(format, "type", "json_object") != NULL;
    char *texte = NULL;
    /* Le schéma est ajouté par référence : cJSON_Delete(r) ne le libère pas, l'appelant si. */
    if (ok && schema != NULL)
        ok = cJSON_AddItemReferenceToObject(format, "schema", schema);
    if (ok)
        texte = cJSON_PrintUnformatted(r);
    cJSON_Delete(r);
    return texte;
}

/* choices[0].message.content de l'enveloppe JSON corps, ajouté à contenu. */
static IaCause extraire_contenu(const Chaine *corps, Chaine *contenu)
{
    if (corps->taille == 0 || memchr(corps->donnees, '\0', corps->taille) != NULL)
        return IA_CAUSE_ENVELOPPE;
    /* Longueur NUL compris : cJSON exige alors qu'il n'y ait rien après la valeur. */
    cJSON *r = cJSON_ParseWithLengthOpts(corps->donnees, corps->taille + 1, NULL, 1);
    if (r == NULL)
        return IA_CAUSE_ENVELOPPE;
    const cJSON *choix = cJSON_IsObject(r) ? cJSON_GetObjectItemCaseSensitive(r, "choices") : NULL;
    const cJSON *premier = cJSON_IsArray(choix) ? cJSON_GetArrayItem(choix, 0) : NULL;
    const cJSON *message = cJSON_IsObject(premier)
                               ? cJSON_GetObjectItemCaseSensitive(premier, "message") : NULL;
    const cJSON *texte = cJSON_IsObject(message)
                             ? cJSON_GetObjectItemCaseSensitive(message, "content") : NULL;
    IaCause cause = IA_CAUSE_ENVELOPPE;
    if (cJSON_IsString(texte) && texte->valuestring != NULL && texte_utf8_valide(texte->valuestring))
        cause = chaine_ajouter_texte(contenu, texte->valuestring) == SM_OK ? IA_CAUSE_AUCUNE
                                                                         : IA_CAUSE_MEMOIRE;
    cJSON_Delete(r);
    return cause;
}

int client_ia_completer(ClientIa *c, const char *systeme, const char *utilisateur,
                        const char *schema_json, Chaine *contenu)
{
    return client_ia_completer_limite(c, systeme, utilisateur, schema_json, 0, 0, contenu);
}

int client_ia_completer_limite(ClientIa *c, const char *systeme, const char *utilisateur,
                               const char *schema_json, int max_tokens, int delai_ms,
                               Chaine *contenu)
{
    uint64_t debut = mg_millis();      /* une limite de temps pour tout l'appel, /health compris */
    if (c == NULL || systeme == NULL || utilisateur == NULL || contenu == NULL || c->en_cours ||
        max_tokens > CLIENT_IA_MAX_TOKENS_MAX)
        return SM_ERR_ARGUMENT;
    if (max_tokens <= 0)
        max_tokens = CLIENT_IA_MAX_TOKENS;
    /* Limite raccourcie (budget de l'e-mail) : un délai dépassé n'accuse pas le serveur. */
    int raccourcie = delai_ms > 0 && (uint32_t)delai_ms < c->delai_ms;
    c->limite_ms = raccourcie ? (uint32_t)delai_ms : c->delai_ms;
    chaine_vider(contenu);
    if (!texte_utf8_valide(systeme) || !texte_utf8_valide(utilisateur))
        return SM_ERR_ARGUMENT;
    cJSON *schema = NULL;
    if (schema_json != NULL) {
        schema = cJSON_ParseWithLengthOpts(schema_json, strlen(schema_json) + 1, NULL, 1);
        if (!cJSON_IsObject(schema)) {
            cJSON_Delete(schema);
            return SM_ERR_ARGUMENT;
        }
    }
    char *sys = neutraliser_jetons(systeme), *util = neutraliser_jetons(utilisateur);
    char *json = sys != NULL && util != NULL ? corps_completion(sys, util, schema, max_tokens)
                                             : NULL;
    free(sys);
    free(util);
    cJSON_Delete(schema);
    if (json == NULL)
        return SM_ERR_MEMOIRE;
    size_t n_json = strlen(json);
    if (n_json > CLIENT_IA_MAX_REQUETE) {
        cJSON_free(json);
        return SM_ERR_LIMITE;
    }

    if (!disponible_depuis(c, debut)) {
        cJSON_free(json);
        c->cause = IA_CAUSE_INDISPONIBLE;
        c->statut = 0;
        c->duree_ms = ecoule_ms(debut);
        return SM_ERR_ES;
    }
    uint32_t ecoule = ecoule_ms(debut);
    if (ecoule >= c->limite_ms || c->limite_ms - ecoule < c->limite_ms / RESTE_MIN_DIVISEUR) {
        /* /health a pris presque toute la limite : rien n'est envoyé, et le serveur trop lent
         * est marqué indisponible, comme après un délai dépassé pendant la complétion. */
        cJSON_free(json);
        if (!raccourcie)
            noter(c, ETAT_INDISPONIBLE);
        c->cause = IA_CAUSE_DELAI;
        c->statut = 0;
        c->duree_ms = ecoule;
        return SM_ERR_ES;
    }

    Chaine requete;
    chaine_init(&requete);
    chaine_printf(&requete, "POST /v1/chat/completions HTTP/1.1\r\nHost: %s\r\n"
                            "Content-Type: application/json\r\nAccept: application/json\r\n"
                            "Content-Length: %zu\r\nConnection: close\r\n\r\n", c->hote, n_json);
    chaine_ajouter(&requete, json, n_json);
    cJSON_free(json);
    IaCause cause = IA_CAUSE_MEMOIRE;
    if (!requete.echec) {
        Echange e;
        cause = echanger(c, debut, requete.donnees, requete.taille, &e);
        if (cause == IA_CAUSE_CONNEXION || (cause == IA_CAUSE_DELAI && !raccourcie)) {
            noter(c, ETAT_INDISPONIBLE);
        } else if (cause == IA_CAUSE_AUCUNE) {
            /* Réponse complète : le serveur est là, sauf 503 (modèle en cours de chargement). */
            noter(c, e.statut == 503 ? ETAT_INDISPONIBLE : ETAT_DISPONIBLE);
            if (e.statut != 200)
                cause = IA_CAUSE_HTTP;
            else
                cause = extraire_contenu(&e.corps, contenu);
        }
        chaine_liberer(&e.corps);
    }
    chaine_liberer(&requete);
    if (cause != IA_CAUSE_AUCUNE)
        chaine_vider(contenu);
    c->cause = cause;
    return code_de(cause);
}

IaCause client_ia_cause(const ClientIa *c)
{
    return c != NULL ? c->cause : IA_CAUSE_AUCUNE;
}

int client_ia_statut_http(const ClientIa *c)
{
    return c != NULL ? c->statut : 0;
}

uint64_t client_ia_duree_ms(const ClientIa *c)
{
    return c != NULL ? c->duree_ms : 0;
}

const char *client_ia_cause_texte(IaCause cause)
{
    switch (cause) {
    case IA_CAUSE_AUCUNE:        return "aucune";
    case IA_CAUSE_CONNEXION:     return "connexion";
    case IA_CAUSE_DELAI:         return "delai";
    case IA_CAUSE_HTTP:          return "http";
    case IA_CAUSE_TROP_GROS:     return "trop_gros";
    case IA_CAUSE_ENVELOPPE:     return "enveloppe";
    case IA_CAUSE_INDISPONIBLE:  return "indisponible";
    case IA_CAUSE_MEMOIRE:       return "memoire";
    }
    return "inconnue";
}

struct mg_mgr *client_ia_boucle(ClientIa *c)
{
    return c != NULL ? c->boucle : NULL;
}

void client_ia_horloge(ClientIa *c, uint64_t (*horloge)(void *), void *contexte)
{
    if (c == NULL)
        return;
    c->horloge = horloge;
    c->contexte_horloge = contexte;
}
