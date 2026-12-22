/*
 * faux_llama.c — faux llama-server sur une écoute mongoose (voir faux_llama.h).
 */
#include "web/inclure_mongoose.h"
#include "cJSON.h"

#include "faux_llama.h"
#include "util/erreurs.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    FauxAction action;
    int        statut;
    char      *corps;     /* malloc, n octets suivis d'un NUL */
    size_t     n;
} FauxReponse;

struct FauxLlama {
    struct mg_mgr        *boucle;
    struct mg_connection *ecoute;
    int                   port;
    char                  url[40];

    FauxAction            sante_action;
    int                   sante_statut;
    char                 *sante_corps;    /* malloc ou NULL (corps par défaut) */
    unsigned              sante_retard_ms;

    FauxReponse           file[FAUX_LLAMA_FILE];
    size_t                debut, nb;      /* file circulaire */

    int                   nb_sante;
    int                   nb_completions;
    Chaine                derniere;       /* corps de la dernière complétion */
    FauxRepondeur         repondeur;      /* file vide : contenu de la réponse (NULL : « {} ») */
    void                 *contexte_repondeur;
    char                  type[128];      /* son Content-Type */
};

static char *copier(const char *s, size_t n)
{
    char *c = malloc(n + 1);
    if (c != NULL) {
        if (n > 0)
            memcpy(c, s, n);
        c[n] = '\0';
    }
    return c;
}

static const char *raison(int statut)
{
    switch (statut) {
    case 200: return "OK";
    case 404: return "Not Found";
    case 500: return "Internal Server Error";
    case 503: return "Service Unavailable";
    default:  return "Statut";
    }
}

/* Statut et corps avec Content-Length, puis fermeture une fois tout envoyé. */
static void repondre(struct mg_connection *c, int statut, const char *corps, size_t n)
{
    char tete[256];
    int l = snprintf(tete, sizeof tete,
                     "HTTP/1.1 %d %s\r\nContent-Type: application/json; charset=utf-8\r\n"
                     "Content-Length: %zu\r\nConnection: close\r\n\r\n",
                     statut, raison(statut), n);
    if (l > 0 && (size_t)l < sizeof tete)
        mg_send(c, tete, (size_t)l);
    if (n > 0)
        mg_send(c, corps, n);
    c->pfn_data = NULL;
    c->is_draining = 1;
}

static void agir(struct mg_connection *c, FauxAction action, int statut, const char *corps, size_t n)
{
    switch (action) {
    case FAUX_REPONDRE:
        repondre(c, statut, corps, n);
        break;
    case FAUX_MUET:
        break;            /* pfn_data reste posé : http_cb ne lit plus rien sur cette connexion */
    case FAUX_BRUT:
        if (n > 0)
            mg_send(c, corps, n);
        c->pfn_data = NULL;
        c->is_draining = 1;
        break;
    case FAUX_FERMER:
        c->is_closing = 1;
        break;
    case FAUX_BRUT_OUVERT:
        if (n > 0)
            mg_send(c, corps, n);
        break;            /* pfn_data reste posé, comme pour FAUX_MUET */
    }
}

/* Réponse différée de /health, rangée dans c->data (zéro à l'acceptation de la connexion). */
typedef struct {
    uint64_t echeance;      /* mg_millis() à partir duquel répondre */
    int      en_attente;
} Differe;
_Static_assert(sizeof(Differe) <= MG_DATA_SIZE, "Differe tient dans mg_connection::data");

static void sante(FauxLlama *f, struct mg_connection *c)
{
    const char *corps = f->sante_corps;
    char defaut[160];
    if (corps == NULL) {
        if (f->sante_statut == 200)
            snprintf(defaut, sizeof defaut, "{\"status\":\"ok\"}");
        else
            snprintf(defaut, sizeof defaut,
                     "{\"error\":{\"code\":%d,\"message\":\"Loading model\","
                     "\"type\":\"unavailable_error\"}}", f->sante_statut);
        corps = defaut;
    }
    agir(c, f->sante_action, f->sante_statut, corps, strlen(corps));
}

static void completion(FauxLlama *f, struct mg_connection *c, const struct mg_http_message *hm)
{
    f->nb_completions++;
    chaine_vider(&f->derniere);
    chaine_ajouter(&f->derniere, hm->body.buf, hm->body.len);
    f->type[0] = '\0';
    struct mg_str *t = mg_http_get_header((struct mg_http_message *)hm, "Content-Type");
    if (t != NULL)
        snprintf(f->type, sizeof f->type, "%.*s", (int)t->len, t->buf);

    if (f->nb > 0) {
        FauxReponse r = f->file[f->debut];
        f->debut = (f->debut + 1) % FAUX_LLAMA_FILE;
        f->nb--;
        agir(c, r.action, r.statut, r.corps, r.n);
        free(r.corps);
        return;
    }
    const char *contenu = f->repondeur != NULL
                              ? f->repondeur(f->contexte_repondeur, faux_llama_derniere_requete(f))
                              : NULL;
    Chaine defaut;
    chaine_init(&defaut);
    faux_llama_enveloppe(contenu != NULL ? contenu : "{}", &defaut);
    agir(c, FAUX_REPONDRE, 200, defaut.donnees != NULL ? defaut.donnees : "", defaut.taille);
    chaine_liberer(&defaut);
}

static int vaut(struct mg_str s, const char *texte)
{
    return s.len == strlen(texte) && memcmp(s.buf, texte, s.len) == 0;
}

static void evenement(struct mg_connection *c, int ev, void *donnees)
{
    FauxLlama *f = c->fn_data;
    if (f == NULL || !c->is_accepted)
        return;
    Differe d;
    if (ev == MG_EV_POLL) {
        memcpy(&d, c->data, sizeof d);
        if (d.en_attente && mg_millis() >= d.echeance) {
            d.en_attente = 0;
            memcpy(c->data, &d, sizeof d);
            sante(f, c);
        }
        return;
    }
    if (ev != MG_EV_HTTP_MSG)
        return;
    struct mg_http_message *hm = donnees;
    if (vaut(hm->uri, "/health") && vaut(hm->method, "GET")) {
        f->nb_sante++;
        if (f->sante_retard_ms == 0) {
            sante(f, c);
        } else {
            d.echeance = mg_millis() + f->sante_retard_ms;
            d.en_attente = 1;
            memcpy(c->data, &d, sizeof d);   /* pfn_data reste posé jusqu'à la réponse */
        }
    } else if (vaut(hm->uri, "/v1/chat/completions") && vaut(hm->method, "POST"))
        completion(f, c, hm);
    else
        repondre(c, 404, "{\"error\":\"introuvable\"}", 23);
}

int faux_llama_demarrer(FauxLlama **sortie, struct mg_mgr *boucle)
{
    if (sortie == NULL || boucle == NULL)
        return SM_ERR_ARGUMENT;
    *sortie = NULL;
    FauxLlama *f = calloc(1, sizeof *f);
    if (f == NULL)
        return SM_ERR_MEMOIRE;
    chaine_init(&f->derniere);
    f->boucle = boucle;
    f->sante_action = FAUX_REPONDRE;
    f->sante_statut = 200;
    f->ecoute = mg_http_listen(boucle, "http://127.0.0.1:0", evenement, f);
    if (f->ecoute == NULL || mg_ntohs(f->ecoute->loc.port) == 0) {
        if (f->ecoute != NULL) {
            f->ecoute->fn_data = NULL;
            f->ecoute->is_closing = 1;
        }
        free(f);
        return SM_ERR_ES;
    }
    f->port = mg_ntohs(f->ecoute->loc.port);
    snprintf(f->url, sizeof f->url, "http://127.0.0.1:%d", f->port);
    *sortie = f;
    return SM_OK;
}

void faux_llama_arreter(FauxLlama *f)
{
    if (f == NULL)
        return;
    for (struct mg_connection *c = f->boucle->conns; c != NULL; c = c->next) {
        if (c->fn == evenement && c->fn_data == f) {
            c->fn_data = NULL;
            c->is_closing = 1;
        }
    }
    mg_mgr_poll(f->boucle, 0);
    while (f->nb > 0) {
        free(f->file[f->debut].corps);
        f->debut = (f->debut + 1) % FAUX_LLAMA_FILE;
        f->nb--;
    }
    free(f->sante_corps);
    chaine_liberer(&f->derniere);
    free(f);
}

int faux_llama_port(const FauxLlama *f)
{
    return f != NULL ? f->port : 0;
}

const char *faux_llama_url(const FauxLlama *f)
{
    return f != NULL ? f->url : "";
}

void faux_llama_sante(FauxLlama *f, FauxAction action, int statut, const char *corps)
{
    if (f == NULL)
        return;
    f->sante_action = action;
    f->sante_statut = statut;
    free(f->sante_corps);
    f->sante_corps = corps != NULL ? copier(corps, strlen(corps)) : NULL;
}

void faux_llama_retard_sante(FauxLlama *f, unsigned retard_ms)
{
    if (f != NULL)
        f->sante_retard_ms = retard_ms;
}

int faux_llama_programmer(FauxLlama *f, FauxAction action, int statut, const char *corps, size_t n)
{
    if (f == NULL || (corps == NULL && n > 0))
        return SM_ERR_ARGUMENT;
    if (f->nb >= FAUX_LLAMA_FILE)
        return SM_ERR_LIMITE;
    char *copie = copier(corps != NULL ? corps : "", n);
    if (copie == NULL)
        return SM_ERR_MEMOIRE;
    FauxReponse *r = &f->file[(f->debut + f->nb) % FAUX_LLAMA_FILE];
    r->action = action;
    r->statut = statut;
    r->corps = copie;
    r->n = n;
    f->nb++;
    return SM_OK;
}

int faux_llama_programmer_contenu(FauxLlama *f, const char *contenu)
{
    Chaine e;
    chaine_init(&e);
    int code = faux_llama_enveloppe(contenu, &e);
    if (code == SM_OK)
        code = faux_llama_programmer(f, FAUX_REPONDRE, 200, e.donnees, e.taille);
    chaine_liberer(&e);
    return code;
}

int faux_llama_enveloppe(const char *contenu, Chaine *sortie)
{
    if (contenu == NULL || sortie == NULL)
        return SM_ERR_ARGUMENT;
    cJSON *racine = cJSON_CreateObject();
    cJSON *choix = cJSON_AddArrayToObject(racine, "choices");
    cJSON *premier = cJSON_CreateObject();
    cJSON_AddItemToArray(choix, premier);
    cJSON_AddStringToObject(premier, "finish_reason", "stop");
    cJSON_AddNumberToObject(premier, "index", 0);
    cJSON *message = cJSON_AddObjectToObject(premier, "message");
    cJSON_AddStringToObject(message, "role", "assistant");
    cJSON_AddStringToObject(message, "content", contenu);
    cJSON_AddStringToObject(racine, "model", "faux-llama");
    cJSON_AddStringToObject(racine, "object", "chat.completion");
    char *texte = cJSON_PrintUnformatted(racine);
    cJSON_Delete(racine);
    if (texte == NULL)
        return SM_ERR_MEMOIRE;
    int code = chaine_ajouter_texte(sortie, texte);
    cJSON_free(texte);
    return code;
}

int faux_llama_nb_sante(const FauxLlama *f)
{
    return f != NULL ? f->nb_sante : 0;
}

int faux_llama_nb_completions(const FauxLlama *f)
{
    return f != NULL ? f->nb_completions : 0;
}

const char *faux_llama_derniere_requete(const FauxLlama *f)
{
    return f != NULL && f->derniere.donnees != NULL ? f->derniere.donnees : "";
}

const char *faux_llama_dernier_type(const FauxLlama *f)
{
    return f != NULL ? f->type : "";
}

void faux_llama_repondeur(FauxLlama *f, FauxRepondeur repondeur, void *contexte)
{
    if (f == NULL)
        return;
    f->repondeur = repondeur;
    f->contexte_repondeur = contexte;
}
