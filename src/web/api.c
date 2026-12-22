/* api.c — API JSON du tableau de bord (voir api.h). */
#include "web/api.h"
#include "agents/categories.h"
#include "agents/echeances.h"
#include "util/arene.h"
#include "util/erreurs.h"
#include "util/plateforme.h"
#include "util/temps.h"
#include "web/serveur.h"

#include "cJSON.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Libellés de l'interface (casse de phrase), dans l'ordre de Categorie ; INCONNU n'en a pas : il
 * ne se choisit pas. */
static const char *const LIBELLES[CAT_INCONNU] = {
    "Cours", "Devoir", "Examen", "Administration", "Club",
    "\xC3\x89v\xC3\xA9nement", "Opportunit\xC3\xA9", "Personnel", "Publicit\xC3\xA9", "Suspect",
};

static const char *const STATUTS[] = { "recu", "traite", "a_verifier", "quarantaine" };

void api_contexte_defaut(ContexteApi *c, Stockage *s)
{
    c->stockage = s;
    c->maintenant = 0;
}

void api_date_iso(int64_t utc, char sortie[26])
{
    char z[21];
    int64_t t = utc <= INT64_MAX - API_DECALAGE_TUNIS ? utc + API_DECALAGE_TUNIS : utc;
    temps_iso_utc(t, z);
    snprintf(sortie, 26, "%.19s+01:00", z);
}

/* ---- Écriture du JSON (cJSON) : une allocation ratée lève q->echec, qui donne un 500 ---- */

typedef struct {
    ContexteApi    *ctx;
    Arene          *a;
    int64_t         maintenant;
    int             echec;
    EntetesReponse *entetes;   /* pour une réponse qui n'est pas du JSON (calendrier .ics) */
} Requete;

static void j_verifier(Requete *q, const void *p)
{
    if (p == NULL)
        q->echec = 1;
}

static void j_texte(Requete *q, cJSON *o, const char *cle, const char *v)
{
    j_verifier(q, cJSON_AddStringToObject(o, cle, v != NULL ? v : ""));
}

/* Texte, ou null s'il est absent ou vide. */
static void j_texte_ou_null(Requete *q, cJSON *o, const char *cle, const char *v)
{
    if (v == NULL || v[0] == '\0')
        j_verifier(q, cJSON_AddNullToObject(o, cle));
    else
        j_texte(q, o, cle, v);
}

static void j_nombre(Requete *q, cJSON *o, const char *cle, double v)
{
    j_verifier(q, cJSON_AddNumberToObject(o, cle, v));
}

static void j_booleen(Requete *q, cJSON *o, const char *cle, int v)
{
    j_verifier(q, cJSON_AddBoolToObject(o, cle, v != 0));
}

static void j_date(Requete *q, cJSON *o, const char *cle, int64_t utc)
{
    char d[26];
    api_date_iso(utc, d);
    j_texte(q, o, cle, d);
}

static cJSON *j_tableau(Requete *q, cJSON *o, const char *cle)
{
    cJSON *t = cJSON_AddArrayToObject(o, cle);
    j_verifier(q, t);
    return t;
}

/* Nouvel objet ajouté au tableau t ; NULL (et q->echec) en cas d'échec. */
static cJSON *j_element(Requete *q, cJSON *t)
{
    cJSON *o = cJSON_CreateObject();
    if (o == NULL || t == NULL || !cJSON_AddItemToArray(t, o)) {
        cJSON_Delete(o);
        q->echec = 1;
        return NULL;
    }
    return o;
}

/* Confiance arrondie au centième (0,7200000286 → 0,72), bornée à [0, 1]. */
static double arrondir_confiance(double c)
{
    if (!(c > 0))
        return 0;
    if (c >= 1)
        return 1;
    return (double)(long)(c * 100 + 0.5) / 100;
}

/* ---- Objets du contrat ---- */

typedef struct {
    int64_t     id, date;
    const char *adresse, *nom, *objet, *statut;
    int         suspect, ignore;
    const FicheClassification *c;
} VueEmail;

static VueEmail vue_resume(const ResumeEmail *r)
{
    VueEmail v = { r->id, r->date_reception, r->expediteur, r->expediteur_nom, r->objet, r->statut,
                   r->suspect, r->ignore, &r->classification };
    return v;
}

static VueEmail vue_fiche(const FicheEmail *f)
{
    VueEmail v = { f->id, f->date_reception, f->expediteur, f->expediteur_nom, f->objet, f->statut,
                   f->suspect, f->ignore, &f->classification };
    return v;
}

/* EmailResume dans l'objet o. */
static void remplir_email(Requete *q, cJSON *o, const VueEmail *v)
{
    j_nombre(q, o, "id", (double)v->id);
    const char *adresse = v->adresse != NULL ? v->adresse : "";
    if (v->nom != NULL && v->nom[0] != '\0') {
        size_t ln = strlen(v->nom), la = strlen(adresse);
        char *e = (ln < SIZE_MAX / 2 && la < SIZE_MAX / 2) ? arene_alloc(q->a, ln + la + 4) : NULL;
        if (e != NULL) {
            memcpy(e, v->nom, ln);
            memcpy(e + ln, " <", 2);
            memcpy(e + ln + 2, adresse, la);
            memcpy(e + ln + 2 + la, ">", 2);
        }
        j_verifier(q, e);
        j_texte(q, o, "expediteur", e);
    } else {
        j_texte(q, o, "expediteur", adresse);
    }
    j_texte(q, o, "objet", v->objet);
    j_date(q, o, "date", v->date);
    j_texte(q, o, "statut", v->statut);
    j_booleen(q, o, "suspect", v->suspect);
    const FicheClassification *c = v->c;
    cJSON *et = cJSON_CreateArray();
    if (c != NULL && c->presente) {
        j_texte(q, o, "categorie", categorie_nom(c->categorie));
        j_nombre(q, o, "confiance", arrondir_confiance(c->confiance));
        for (int i = 0; et != NULL && i < c->nb_etiquettes && i < CLASSIFICATION_ETIQUETTES_MAX; i++) {
            cJSON *s = cJSON_CreateString(c->etiquettes[i] != NULL ? c->etiquettes[i] : "");
            if (s == NULL || !cJSON_AddItemToArray(et, s)) {
                cJSON_Delete(s);
                q->echec = 1;
            }
        }
    } else {
        j_verifier(q, cJSON_AddNullToObject(o, "categorie"));
        j_verifier(q, cJSON_AddNullToObject(o, "confiance"));
    }
    if (et == NULL || !cJSON_AddItemToObject(o, "etiquettes", et)) {
        cJSON_Delete(et);
        q->echec = 1;
    }
    j_texte_ou_null(q, o, "justification", c != NULL && c->presente ? c->justification : NULL);
    j_texte_ou_null(q, o, "source", c != NULL && c->presente ? c->source : NULL);
    j_booleen(q, o, "ignore", v->ignore);
}

/* Evenement dans l'objet o ; priorité recalculée à maintenant. */
static void remplir_evenement(Requete *q, cJSON *o, const FicheEvenement *e)
{
    j_nombre(q, o, "id", (double)e->id);
    j_nombre(q, o, "email_id", (double)e->email_id);
    j_texte(q, o, "titre", e->titre);
    j_date(q, o, "debut", e->debut);
    if (e->fin > e->debut)
        j_date(q, o, "fin", e->fin);
    else
        j_verifier(q, cJSON_AddNullToObject(o, "fin"));
    j_booleen(q, o, "journee", e->journee);
    j_texte_ou_null(q, o, "lieu", e->lieu);
    j_texte(q, o, "type", evenement_type_nom(e->type));
    j_texte(q, o, "priorite", priorite_nom(echeance_priorite(e->type, e->debut, e->fin, q->maintenant)));
    j_texte(q, o, "source", e->source);
    j_booleen(q, o, "annule", e->annule);
    j_booleen(q, o, "retenu", e->retenu);
}

static void ajouter_evenements(Requete *q, cJSON *o, const char *cle, const FicheEvenement *e, size_t nb)
{
    cJSON *t = j_tableau(q, o, cle);
    for (size_t i = 0; t != NULL && i < nb; i++) {
        cJSON *x = j_element(q, t);
        if (x != NULL)
            remplir_evenement(q, x, &e[i]);
    }
}

static void ajouter_alertes(Requete *q, cJSON *o, const FicheAlerte *al, size_t nb)
{
    cJSON *t = j_tableau(q, o, "alertes");
    for (size_t i = 0; t != NULL && i < nb; i++) {
        cJSON *x = j_element(q, t);
        if (x == NULL)
            break;
        j_texte(q, x, "couche", al[i].couche);
        j_texte(q, x, "regle", al[i].regle);
        j_texte(q, x, "gravite", al[i].gravite);
        j_texte(q, x, "detail", al[i].detail);
    }
}

/* ---- Réponses ---- */

static int ecrire(cJSON *racine, int statut, Chaine *sortie, int *statut_http)
{
    char *t = cJSON_PrintUnformatted(racine);
    cJSON_Delete(racine);
    if (t == NULL)
        return SM_ERR_MEMOIRE;
    chaine_vider(sortie);
    int code = chaine_ajouter_texte(sortie, t);
    cJSON_free(t);
    if (code == SM_OK)
        *statut_http = statut;
    return code;
}

static int repondre_erreur(Chaine *sortie, int *statut_http, int statut, const char *message)
{
    cJSON *o = cJSON_CreateObject();
    if (o == NULL || cJSON_AddStringToObject(o, "erreur", message) == NULL) {
        cJSON_Delete(o);
        return SM_ERR_MEMOIRE;
    }
    return ecrire(o, statut, sortie, statut_http);
}

/* Réponse construite par un traitement : 200 (ou statut), ou 500 si une allocation a échoué. */
static int repondre(Requete *q, cJSON *racine, Chaine *sortie, int *statut_http)
{
    if (racine == NULL || q->echec) {
        cJSON_Delete(racine);
        return repondre_erreur(sortie, statut_http, 500, "m\xC3\xA9moire insuffisante");
    }
    return ecrire(racine, 200, sortie, statut_http);
}

#define MSG_INTERNE        "erreur interne (base de donn\xC3\xA9" "es indisponible ?)"
#define MSG_EMAIL_INCONNU  "e-mail introuvable"
#define MSG_ID             "identifiant invalide"

/* Code du stockage → réponse d'erreur (introuvable : 404 avec msg_404). */
static int repondre_code(int code, const char *msg_404, Chaine *sortie, int *statut_http)
{
    if (code == SM_ERR_INTROUVABLE)
        return repondre_erreur(sortie, statut_http, 404, msg_404);
    if (code == SM_ERR_ARGUMENT)
        return repondre_erreur(sortie, statut_http, 400, "requ\xC3\xAAte invalide");
    return repondre_erreur(sortie, statut_http, 500, MSG_INTERNE);
}

/* ---- Lecture des entrées ---- */

/* Identifiant : 1 à 18 chiffres, sans zéro en tête. */
static int lire_id(const char *s, int64_t *id)
{
    size_t n = strlen(s);
    if (n == 0 || n > 18 || s[0] == '0')
        return 0;
    int64_t v = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9')
            return 0;
        v = v * 10 + (s[i] - '0');
    }
    *id = v;
    return 1;
}

/* Corps JSON : un objet, rien après (blancs exceptés), aucun octet NUL. NULL sinon. */
static cJSON *lire_corps_objet(const char *corps, size_t n)
{
    if (n == 0 || memchr(corps, '\0', n) != NULL)
        return NULL;
    const char *fin = NULL;
    cJSON *j = cJSON_ParseWithLengthOpts(corps, n + 1, &fin, 1);
    if (j == NULL || !cJSON_IsObject(j) || fin != corps + n) {
        cJSON_Delete(j);
        return NULL;
    }
    return j;
}

/* Une des dix catégories que l'étudiant peut choisir, nom ASCII exact. */
static int categorie_choisie(const char *nom, Categorie *c)
{
    for (int i = 0; i < CAT_INCONNU; i++)
        if (strcmp(nom, categorie_nom((Categorie)i)) == 0) {
            *c = (Categorie)i;
            return 1;
        }
    return 0;
}

/* ---- Routes ---- */

typedef enum {
    R_INCONNUE, R_CATEGORIES, R_TABLEAU, R_EMAILS, R_EMAIL, R_EMAIL_CATEGORIE, R_EMAIL_CONFIRMER,
    R_EMAIL_IGNORER, R_EVENEMENT_SUPPRIMER, R_VISITE
} Route;

#define SEGMENT_MAX 32

/* Route du chemin (sans la requête) ; id reçoit le segment d'identifiant s'il y en a un. */
static Route router(const char *chemin, char id[SEGMENT_MAX])
{
    id[0] = '\0';
    size_t n = strcspn(chemin, "?");
    static const struct { const char *chemin; Route r; } FIXES[] = {
        { "/api/categories", R_CATEGORIES }, { "/api/tableau", R_TABLEAU },
        { "/api/emails", R_EMAILS }, { "/api/visite", R_VISITE },
    };
    for (size_t i = 0; i < sizeof FIXES / sizeof FIXES[0]; i++)
        if (strlen(FIXES[i].chemin) == n && strncmp(chemin, FIXES[i].chemin, n) == 0)
            return FIXES[i].r;

    static const char EMAIL[] = "/api/email/", EVENEMENT[] = "/api/evenement/";
    const char *reste;
    int evenement;
    if (n > sizeof EMAIL - 1 && strncmp(chemin, EMAIL, sizeof EMAIL - 1) == 0) {
        reste = chemin + sizeof EMAIL - 1;
        evenement = 0;
    } else if (n > sizeof EVENEMENT - 1 && strncmp(chemin, EVENEMENT, sizeof EVENEMENT - 1) == 0) {
        reste = chemin + sizeof EVENEMENT - 1;
        evenement = 1;
    } else {
        return R_INCONNUE;
    }
    size_t lr = n - (size_t)(reste - chemin);
    size_t li = 0;
    while (li < lr && reste[li] != '/')
        li++;
    if (li == 0)
        return R_INCONNUE;
    if (li < SEGMENT_MAX) {
        memcpy(id, reste, li);
        id[li] = '\0';
    } else {
        memcpy(id, "x", 2);   /* trop long : identifiant invalide (400) */
    }
    if (li == lr)
        return evenement ? R_INCONNUE : R_EMAIL;
    const char *action = reste + li + 1;
    size_t la = lr - li - 1;
    if (evenement)
        return (la == 9 && strncmp(action, "supprimer", 9) == 0) ? R_EVENEMENT_SUPPRIMER : R_INCONNUE;
    if (la == 9 && strncmp(action, "categorie", 9) == 0)
        return R_EMAIL_CATEGORIE;
    if (la == 9 && strncmp(action, "confirmer", 9) == 0)
        return R_EMAIL_CONFIRMER;
    if (la == 7 && strncmp(action, "ignorer", 7) == 0)
        return R_EMAIL_IGNORER;
    return R_INCONNUE;
}

static int route_get(Route r)
{
    return r == R_CATEGORIES || r == R_TABLEAU || r == R_EMAILS || r == R_EMAIL;
}

/* ---- Traitements ---- */

static int traiter_categories(Requete *q, Chaine *sortie, int *statut_http)
{
    cJSON *racine = cJSON_CreateObject();
    cJSON *t = j_tableau(q, racine, "categories");
    for (int i = 0; t != NULL && i < CAT_INCONNU; i++) {
        cJSON *c = j_element(q, t);
        j_texte(q, c, "nom", categorie_nom((Categorie)i));
        j_texte(q, c, "libelle", LIBELLES[i]);
    }
    return repondre(q, racine, sortie, statut_http);
}

/* Ordre de « à faire » : priorité (haute d'abord), puis début, puis id. */
static int comparer_a_faire(const void *a, const void *b)
{
    const FicheEvenement *x = a, *y = b;
    if (x->priorite != y->priorite)
        return x->priorite < y->priorite ? -1 : 1;
    if (x->debut != y->debut)
        return x->debut < y->debut ? -1 : 1;
    return (x->id > y->id) - (x->id < y->id);
}

/* Liste d'e-mails d'un statut pour le tableau ; avec_alertes : chaque e-mail porte ses alertes. */
static int liste_statut(Requete *q, cJSON *racine, const char *cle, const char *statut, int avec_alertes)
{
    FiltreEmails f = { statut, -1, 0, API_LISTE_MAX };
    ResumeEmail *r = NULL;
    size_t nb = 0;
    int code = stockage_chercher(q->ctx->stockage, &f, q->a, &r, &nb, NULL);
    if (code != SM_OK)
        return code;
    cJSON *t = j_tableau(q, racine, cle);
    for (size_t i = 0; t != NULL && i < nb; i++) {
        cJSON *o = j_element(q, t);
        if (o == NULL)
            break;
        VueEmail v = vue_resume(&r[i]);
        remplir_email(q, o, &v);
        if (avec_alertes) {
            FicheAlerte *al = NULL;
            size_t na = 0;
            code = stockage_alertes_email(q->ctx->stockage, r[i].id, q->a, &al, &na);
            if (code != SM_OK)
                return code;
            ajouter_alertes(q, o, al, na);
        }
    }
    return SM_OK;
}

/* Dernière visite enregistrée (secondes UTC > 0) ; 0 si absente ou illisible. */
static int lire_visite(Requete *q, int64_t *visite)
{
    *visite = 0;
    char *v = NULL;
    int code = stockage_lire_reglage(q->ctx->stockage, "derniere_visite", q->a, &v);
    if (code == SM_ERR_INTROUVABLE)
        return SM_OK;
    if (code != SM_OK)
        return code;
    int64_t t = 0;
    size_t n = v != NULL ? strlen(v) : 0;
    if (n == 0 || n > 18)
        return SM_OK;
    for (size_t i = 0; i < n; i++) {
        if (v[i] < '0' || v[i] > '9')
            return SM_OK;
        t = t * 10 + (v[i] - '0');
    }
    *visite = t;
    return SM_OK;
}

static int traiter_tableau(Requete *q, Chaine *sortie, int *statut_http)
{
    Stockage *s = q->ctx->stockage;
    int64_t visite = 0;
    int code = lire_visite(q, &visite);
    int64_t comptes[CAT_NB] = { 0 };
    if (code == SM_OK)
        code = stockage_compter_categories(s, visite > 0 ? visite : INT64_MIN, comptes);
    FicheEvenement *evts = NULL;
    size_t nb = 0;
    if (code == SM_OK) {
        int64_t horizon = q->maintenant <= INT64_MAX - API_HORIZON_A_FAIRE
                        ? q->maintenant + API_HORIZON_A_FAIRE : INT64_MAX;
        code = stockage_evenements_a_venir(s, q->maintenant, horizon, q->a, &evts, &nb);
    }
    if (code != SM_OK)
        return repondre_code(code, MSG_EMAIL_INCONNU, sortie, statut_http);

    cJSON *racine = cJSON_CreateObject();
    if (visite > 0)
        j_date(q, racine, "derniere_visite", visite);
    else
        j_verifier(q, cJSON_AddNullToObject(racine, "derniere_visite"));
    cJSON *n = cJSON_AddObjectToObject(racine, "nouveautes");
    j_verifier(q, n);
    for (int c = 0; n != NULL && c < CAT_NB; c++)
        j_nombre(q, n, categorie_nom((Categorie)c), (double)comptes[c]);

    for (size_t i = 0; i < nb; i++)
        evts[i].priorite = echeance_priorite(evts[i].type, evts[i].debut, evts[i].fin, q->maintenant);
    if (nb > 1)
        qsort(evts, nb, sizeof *evts, comparer_a_faire);
    ajouter_evenements(q, racine, "a_faire", evts, nb);

    code = liste_statut(q, racine, "a_verifier", "a_verifier", 0);
    if (code == SM_OK)
        code = liste_statut(q, racine, "quarantaine", "quarantaine", 1);
    if (code != SM_OK) {
        cJSON_Delete(racine);
        return repondre_code(code, MSG_EMAIL_INCONNU, sortie, statut_http);
    }
    return repondre(q, racine, sortie, statut_http);
}

/* Paramètre de requête : 1 présent (valeur copiée), 0 absent ou vide, -1 invalide. */
static int parametre(const char *chemin, const char *nom, char *valeur, size_t taille)
{
    int code = serveur_parametre(chemin, nom, valeur, taille);
    if (code == SM_ERR_INTROUVABLE)
        return 0;
    if (code != SM_OK)
        return -1;
    return valeur[0] != '\0';
}

static int traiter_emails(Requete *q, const char *chemin, Chaine *sortie, int *statut_http)
{
    char v[32];
    FiltreEmails f = { NULL, -1, 0, API_PAR_PAGE };
    int p = parametre(chemin, "statut", v, sizeof v);
    if (p > 0) {
        for (size_t i = 0; i < sizeof STATUTS / sizeof STATUTS[0]; i++)
            if (strcmp(v, STATUTS[i]) == 0)
                f.statut = STATUTS[i];
    }
    if (p < 0 || (p > 0 && f.statut == NULL))
        return repondre_erreur(sortie, statut_http, 400, "filtre \xC2\xAB statut \xC2\xBB invalide");
    p = parametre(chemin, "categorie", v, sizeof v);
    if (p > 0) {
        for (int c = 0; c < CAT_NB; c++)
            if (strcmp(v, categorie_nom((Categorie)c)) == 0)
                f.categorie = c;
    }
    if (p < 0 || (p > 0 && f.categorie < 0))
        return repondre_erreur(sortie, statut_http, 400, "filtre \xC2\xAB categorie \xC2\xBB invalide");
    int64_t page = 1;
    p = parametre(chemin, "page", v, sizeof v);
    if (p < 0 || (p > 0 && (!lire_id(v, &page) || page > API_PAGE_MAX)))
        return repondre_erreur(sortie, statut_http, 400, "num\xC3\xA9ro de page invalide");
    f.decalage = (page - 1) * API_PAR_PAGE;

    ResumeEmail *r = NULL;
    size_t nb = 0;
    int64_t total = 0;
    int code = stockage_chercher(q->ctx->stockage, &f, q->a, &r, &nb, &total);
    if (code != SM_OK)
        return repondre_code(code, MSG_EMAIL_INCONNU, sortie, statut_http);
    int64_t pages = total > 0 ? (total + API_PAR_PAGE - 1) / API_PAR_PAGE : 1;
    cJSON *racine = cJSON_CreateObject();
    j_nombre(q, racine, "page", (double)page);
    j_nombre(q, racine, "pages", (double)pages);
    j_nombre(q, racine, "total", (double)total);
    cJSON *t = j_tableau(q, racine, "emails");
    for (size_t i = 0; t != NULL && i < nb; i++) {
        cJSON *o = j_element(q, t);
        if (o == NULL)
            break;
        VueEmail vue = vue_resume(&r[i]);
        remplir_email(q, o, &vue);
    }
    return repondre(q, racine, sortie, statut_http);
}

static int traiter_email(Requete *q, int64_t id, Chaine *sortie, int *statut_http)
{
    FicheEmail *f = NULL;
    int code = stockage_obtenir(q->ctx->stockage, id, q->a, &f);
    if (code != SM_OK)
        return repondre_code(code, MSG_EMAIL_INCONNU, sortie, statut_http);
    cJSON *racine = cJSON_CreateObject();
    cJSON *e = cJSON_AddObjectToObject(racine, "email");
    j_verifier(q, e);
    if (e != NULL) {
        VueEmail v = vue_fiche(f);
        remplir_email(q, e, &v);
        j_texte(q, e, "extrait", f->extrait);
    }
    cJSON *t = j_tableau(q, racine, "pieces");
    for (size_t i = 0; t != NULL && i < f->nb_pieces; i++) {
        cJSON *p = j_element(q, t);
        if (p == NULL)
            break;
        j_texte(q, p, "nom", f->pieces[i].nom);
        j_nombre(q, p, "taille", (double)f->pieces[i].taille);
        j_texte_ou_null(q, p, "type_reel", f->pieces[i].type_reel);
        j_texte(q, p, "verdict", f->pieces[i].verdict);
        j_texte_ou_null(q, p, "raison", f->pieces[i].raison);
    }
    ajouter_alertes(q, racine, f->alertes, f->nb_alertes);
    ajouter_evenements(q, racine, "evenements", f->evenements, f->nb_evenements);
    return repondre(q, racine, sortie, statut_http);
}

/* {"ok":true,"email":EmailResume} après une action sur l'e-mail id. */
static int repondre_email_ok(Requete *q, int64_t id, Chaine *sortie, int *statut_http)
{
    FicheEmail *f = NULL;
    int code = stockage_obtenir(q->ctx->stockage, id, q->a, &f);
    if (code != SM_OK)
        return repondre_code(code, MSG_EMAIL_INCONNU, sortie, statut_http);
    cJSON *racine = cJSON_CreateObject();
    j_booleen(q, racine, "ok", 1);
    cJSON *e = cJSON_AddObjectToObject(racine, "email");
    j_verifier(q, e);
    if (e != NULL) {
        VueEmail v = vue_fiche(f);
        remplir_email(q, e, &v);
    }
    return repondre(q, racine, sortie, statut_http);
}

static int traiter_categorie(Requete *q, int64_t id, const char *corps, size_t n, Chaine *sortie,
                             int *statut_http)
{
    cJSON *j = lire_corps_objet(corps, n);
    if (j == NULL)
        return repondre_erreur(sortie, statut_http, 400, "corps JSON invalide (objet attendu)");
    const cJSON *c = cJSON_GetObjectItemCaseSensitive(j, "categorie");
    Categorie cat = CAT_INCONNU;
    int valide = cJSON_IsString(c) && c->valuestring != NULL && categorie_choisie(c->valuestring, &cat);
    cJSON_Delete(j);
    if (!valide)
        return repondre_erreur(sortie, statut_http, 400, "cat\xC3\xA9gorie invalide");
    int code = stockage_corriger_categorie(q->ctx->stockage, id, cat);
    if (code != SM_OK)
        return repondre_code(code, MSG_EMAIL_INCONNU, sortie, statut_http);
    return repondre_email_ok(q, id, sortie, statut_http);
}

static int traiter_supprimer(Requete *q, int64_t id, Chaine *sortie, int *statut_http)
{
    int code = stockage_supprimer_evenement(q->ctx->stockage, id);
    if (code != SM_OK)
        return repondre_code(code, "\xC3\xA9v\xC3\xA9nement introuvable", sortie, statut_http);
    cJSON *racine = cJSON_CreateObject();
    j_booleen(q, racine, "ok", 1);
    return repondre(q, racine, sortie, statut_http);
}

static int traiter_visite(Requete *q, Chaine *sortie, int *statut_http)
{
    char v[32];
    snprintf(v, sizeof v, "%lld", (long long)q->maintenant);
    int code = stockage_ecrire_reglage(q->ctx->stockage, "derniere_visite", v);
    if (code != SM_OK)
        return repondre_code(code, MSG_EMAIL_INCONNU, sortie, statut_http);
    cJSON *racine = cJSON_CreateObject();
    j_booleen(q, racine, "ok", 1);
    j_date(q, racine, "derniere_visite", q->maintenant);
    return repondre(q, racine, sortie, statut_http);
}

static int traiter(Requete *q, const char *methode, const char *chemin, const char *corps, size_t n,
                   Chaine *sortie, int *statut_http)
{
    char segment[SEGMENT_MAX];
    Route r = router(chemin, segment);
    if (r == R_INCONNUE)
        return repondre_erreur(sortie, statut_http, 404, "ressource introuvable");
    if (strcmp(methode, route_get(r) ? "GET" : "POST") != 0)
        return repondre_erreur(sortie, statut_http, 405, "m\xC3\xA9thode non autoris\xC3\xA9" "e");
    if (n > API_MAX_CORPS)
        return repondre_erreur(sortie, statut_http, 413, "corps de requ\xC3\xAAte trop gros (4 Kio au plus)");
    int64_t id = 0;
    if (r == R_EMAIL || r == R_EMAIL_CATEGORIE || r == R_EMAIL_CONFIRMER || r == R_EMAIL_IGNORER
        || r == R_EVENEMENT_SUPPRIMER) {
        if (!lire_id(segment, &id))
            return repondre_erreur(sortie, statut_http, 400, MSG_ID);
    }
    int code;
    switch (r) {
    case R_CATEGORIES:
        return traiter_categories(q, sortie, statut_http);
    case R_TABLEAU:
        return traiter_tableau(q, sortie, statut_http);
    case R_EMAILS:
        return traiter_emails(q, chemin, sortie, statut_http);
    case R_EMAIL:
        return traiter_email(q, id, sortie, statut_http);
    case R_EMAIL_CATEGORIE:
        return traiter_categorie(q, id, corps, n, sortie, statut_http);
    case R_EMAIL_CONFIRMER:
    case R_EMAIL_IGNORER:
        code = r == R_EMAIL_CONFIRMER ? stockage_confirmer(q->ctx->stockage, id)
                                      : stockage_ignorer(q->ctx->stockage, id);
        if (code != SM_OK)
            return repondre_code(code, MSG_EMAIL_INCONNU, sortie, statut_http);
        return repondre_email_ok(q, id, sortie, statut_http);
    case R_EVENEMENT_SUPPRIMER:
        return traiter_supprimer(q, id, sortie, statut_http);
    case R_VISITE:
        return traiter_visite(q, sortie, statut_http);
    case R_INCONNUE:
        break;
    }
    return repondre_erreur(sortie, statut_http, 404, "ressource introuvable");
}

int api_gerer(void *contexte, const char *methode, const char *chemin, const char *corps, size_t n,
              Chaine *reponse_json, int *statut_http, EntetesReponse *entetes)
{
    ContexteApi *ctx = contexte;
    if (ctx == NULL || ctx->stockage == NULL || methode == NULL || chemin == NULL || reponse_json == NULL
        || statut_http == NULL || entetes == NULL || (corps == NULL && n > 0))
        return SM_ERR_ARGUMENT;
    Requete q;
    q.ctx = ctx;
    q.entetes = entetes;
    q.maintenant = ctx->maintenant > 0 ? ctx->maintenant : pf_maintenant();
    q.echec = 0;
    q.a = arene_creer(0);
    if (q.a == NULL)
        return SM_ERR_MEMOIRE;
    int code = traiter(&q, methode, chemin, corps != NULL ? corps : "", n, reponse_json, statut_http);
    arene_liberer(q.a);
    return code;
}
