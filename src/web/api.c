/* api.c — API JSON du tableau de bord (voir api.h). */
#include "web/api.h"
#include "agents/categories.h"
#include "agents/echeances.h"
#include "agents/export_ics.h"
#include "agents/garde_fou.h"
#include "agents/regles.h"
#include "intake/reglages.h"
#include "intake/traitement.h"
#include "util/arene.h"
#include "util/erreurs.h"
#include "util/journal.h"
#include "util/plateforme.h"
#include "util/temps.h"
#include "util/utf8.h"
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
    c->dossier_donnees = NULL;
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

/* Evenement dans l'objet o ; priorité recalculée à l'instant donné. */
static void remplir_evenement(Requete *q, cJSON *o, const FicheEvenement *e, int64_t instant)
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
    Priorite p = echeance_priorite(e->type, e->debut, stockage_fin_effective(e), instant);
    j_texte(q, o, "priorite", priorite_nom(p));
    j_texte(q, o, "source", e->source);
    j_booleen(q, o, "annule", e->annule);
    j_booleen(q, o, "retenu", e->retenu);
}

static void ajouter_evenements(Requete *q, cJSON *o, const char *cle, const FicheEvenement *e, size_t nb,
                               int64_t instant)
{
    cJSON *t = j_tableau(q, o, cle);
    for (size_t i = 0; t != NULL && i < nb; i++) {
        cJSON *x = j_element(q, t);
        if (x != NULL)
            remplir_evenement(q, x, &e[i], instant);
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
    R_EMAIL_IGNORER, R_EVENEMENT_SUPPRIMER, R_VISITE,
    R_EVENEMENTS, R_EVENEMENT, R_CALENDRIER, R_RESUME, R_REGLES, R_REGLE, R_REGLE_SUPPRIMER,
    R_REGLE_ACTIVER, R_REGLE_REFUSER, R_REGLAGES, R_ALERTES
} Route;

#define SEGMENT_MAX 32
#define M_GET  1
#define M_POST 2

typedef struct {
    const char *nom;
    Route       r;
} Action;

/* Route du chemin (sans la requête) ; id reçoit le segment d'identifiant et *avec_id vaut 1 pour
 * une route qui en a un. */
static Route router(const char *chemin, char id[SEGMENT_MAX], int *avec_id)
{
    id[0] = '\0';
    *avec_id = 0;
    size_t n = strcspn(chemin, "?");
    static const struct { const char *chemin; Route r; } FIXES[] = {
        { "/api/categories", R_CATEGORIES }, { "/api/tableau", R_TABLEAU },
        { "/api/emails", R_EMAILS }, { "/api/visite", R_VISITE },
        { "/api/evenements", R_EVENEMENTS }, { "/api/calendrier.ics", R_CALENDRIER },
        { "/api/resume", R_RESUME }, { "/api/regles", R_REGLES },
        { "/api/reglages", R_REGLAGES }, { "/api/alertes", R_ALERTES },
    };
    for (size_t i = 0; i < sizeof FIXES / sizeof FIXES[0]; i++)
        if (strlen(FIXES[i].chemin) == n && strncmp(chemin, FIXES[i].chemin, n) == 0)
            return FIXES[i].r;

    /* « préfixe<id> » (route seule) ou « préfixe<id>/<action> ». */
    static const struct { const char *prefixe; Route seule; Action actions[3]; } PREFIXES[] = {
        { "/api/email/", R_EMAIL,
          { { "categorie", R_EMAIL_CATEGORIE }, { "confirmer", R_EMAIL_CONFIRMER }, { "ignorer", R_EMAIL_IGNORER } } },
        { "/api/evenement/", R_EVENEMENT, { { "supprimer", R_EVENEMENT_SUPPRIMER } } },
        { "/api/regle/", R_REGLE,
          { { "supprimer", R_REGLE_SUPPRIMER }, { "activer", R_REGLE_ACTIVER }, { "refuser", R_REGLE_REFUSER } } },
    };
    for (size_t p = 0; p < sizeof PREFIXES / sizeof PREFIXES[0]; p++) {
        size_t lp = strlen(PREFIXES[p].prefixe);
        if (n <= lp || strncmp(chemin, PREFIXES[p].prefixe, lp) != 0)
            continue;
        const char *reste = chemin + lp;
        size_t lr = n - lp, li = 0;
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
        *avec_id = 1;
        if (li == lr)
            return PREFIXES[p].seule;
        const char *action = reste + li + 1;
        size_t la = lr - li - 1;
        for (size_t k = 0; k < 3; k++) {
            const Action *x = &PREFIXES[p].actions[k];
            if (x->nom != NULL && strlen(x->nom) == la && strncmp(action, x->nom, la) == 0)
                return x->r;
        }
        return R_INCONNUE;
    }
    return R_INCONNUE;
}

/* Méthodes permises (M_GET, M_POST). */
static int route_methodes(Route r)
{
    switch (r) {
    case R_REGLES:
    case R_REGLAGES:
        return M_GET | M_POST;
    case R_CATEGORIES:
    case R_TABLEAU:
    case R_EMAILS:
    case R_EMAIL:
    case R_EVENEMENTS:
    case R_CALENDRIER:
    case R_RESUME:
    case R_ALERTES:
        return M_GET;
    default:
        return M_POST;
    }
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

/* Phase 5 (plus bas) : propositions de règles et résumé du jour du tableau. */
static int ajouter_propositions(Requete *q, cJSON *racine);
static int remplir_resume(Requete *q, cJSON *o, int64_t minuit);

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
        evts[i].priorite =
            echeance_priorite(evts[i].type, evts[i].debut, stockage_fin_effective(&evts[i]), q->maintenant);
    if (nb > 1)
        qsort(evts, nb, sizeof *evts, comparer_a_faire);
    ajouter_evenements(q, racine, "a_faire", evts, nb, q->maintenant);

    code = liste_statut(q, racine, "a_verifier", "a_verifier", 0);
    if (code == SM_OK)
        code = liste_statut(q, racine, "quarantaine", "quarantaine", 1);
    if (code == SM_OK)
        code = ajouter_propositions(q, racine);
    if (code == SM_OK) {
        cJSON *resume = cJSON_AddObjectToObject(racine, "resume");
        j_verifier(q, resume);
        if (resume != NULL)
            code = remplir_resume(q, resume, temps_minuit_tunis(q->maintenant));
    }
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
    ajouter_evenements(q, racine, "evenements", f->evenements, f->nb_evenements, q->maintenant);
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

/* ---- Phase 5 : entrées validées champ par champ ---- */

#define JOUR_S 86400
#define MSG_EVENEMENT_INCONNU "\xC3\xA9v\xC3\xA9nement introuvable"
#define MSG_REGLE_INCONNUE    "r\xC3\xA8gle introuvable"
#define MSG_CHAMP_INCONNU     "champ inconnu"
#define MSG_CORPS             "corps JSON invalide (objet attendu)"
#define TYPE_ICS              "text/calendar; charset=utf-8"
#define FICHIER_ICS           "supmail.ics"

/* 400 {"erreur","champ"}. */
static int repondre_champ(Chaine *sortie, int *statut_http, const char *champ, const char *message)
{
    cJSON *o = cJSON_CreateObject();
    if (o == NULL || cJSON_AddStringToObject(o, "erreur", message) == NULL
        || cJSON_AddStringToObject(o, "champ", champ) == NULL) {
        cJSON_Delete(o);
        return SM_ERR_MEMOIRE;
    }
    return ecrire(o, 400, sortie, statut_http);
}

static int repondre_ok(Requete *q, Chaine *sortie, int *statut_http)
{
    cJSON *racine = cJSON_CreateObject();
    j_booleen(q, racine, "ok", 1);
    return repondre(q, racine, sortie, statut_http);
}

/* Nom d'une clé du corps pour "champ" : la clé si c'est un identifiant ASCII court, sinon "corps"
 * (jamais d'octets arbitraires dans la réponse). */
static void nom_champ(const char *cle, char nom[65])
{
    size_t n = cle != NULL ? strlen(cle) : 0;
    int simple = n > 0 && n <= 64;
    for (size_t k = 0; simple && k < n; k++) {
        char c = cle[k];
        simple = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    }
    snprintf(nom, 65, "%s", simple ? cle : "corps");
}

/* 1 si l'objet j a une clé hors de permises ; nom reçoit alors son nom (nom_champ). */
static int cle_inconnue(const cJSON *j, const char *const *permises, size_t nb, char nom[65])
{
    for (const cJSON *x = j->child; x != NULL; x = x->next) {
        size_t i = 0;
        while (i < nb && (x->string == NULL || strcmp(x->string, permises[i]) != 0))
            i++;
        if (i == nb) {
            nom_champ(x->string, nom);
            return 1;
        }
    }
    return 0;
}

static const cJSON *membre(const cJSON *j, const char *cle)
{
    return cJSON_GetObjectItemCaseSensitive(j, cle);
}

/* Point de code de la séquence valide s de k octets. */
static uint32_t point_de_code(const unsigned char *s, size_t k)
{
    if (k == 1)
        return s[0];
    uint32_t cp = s[0] & (0xFF >> (k + 1));
    for (size_t i = 1; i < k; i++)
        cp = (cp << 6) | (s[i] & 0x3F);
    return cp;
}

/* Points de code de s, ou -1 si s n'est pas de l'UTF-8 valide ou contient un contrôle, un
 * caractère invisible (garde_fou_caractere_interdit) ou un séparateur de ligne ; *visibles reçoit
 * le nombre de ceux qui ne sont pas des blancs. */
static long points_texte(const char *s, long *visibles)
{
    const unsigned char *u = (const unsigned char *)s;
    size_t n = strlen(s);
    long points = 0;
    *visibles = 0;
    for (size_t i = 0; i < n; points++) {
        size_t k = utf8_sequence_valide(u + i, n - i);
        if (k == 0)
            return -1;
        uint32_t cp = point_de_code(u + i, k);
        if (garde_fou_caractere_interdit(cp) || cp == 0x2028 || cp == 0x2029)
            return -1;
        if (!garde_fou_caractere_blanc(cp))
            (*visibles)++;
        i += k;
    }
    return points;
}

/* Paramètre « AAAA-MM-JJ » : 1 (minuit à Tunis dans *minuit), 0 absent, -1 invalide. */
static int parametre_jour(const char *chemin, const char *nom, int64_t *minuit)
{
    char v[16];
    int p = parametre(chemin, nom, v, sizeof v);
    if (p <= 0)
        return p;
    return temps_jour_tunis(v, minuit) ? 1 : -1;
}

/* ---- Calendrier ---- */

static int traiter_evenements(Requete *q, const char *chemin, Chaine *sortie, int *statut_http)
{
    int64_t debut = 0, fin = 0;
    int p = parametre_jour(chemin, "debut", &debut);
    if (p <= 0)
        return repondre_champ(sortie, statut_http, "debut", "date de d\xC3\xA9" "but attendue (AAAA-MM-JJ)");
    p = parametre_jour(chemin, "fin", &fin);
    if (p <= 0)
        return repondre_champ(sortie, statut_http, "fin", "date de fin attendue (AAAA-MM-JJ)");
    if (fin <= debut)
        return repondre_champ(sortie, statut_http, "fin", "la fin doit suivre le d\xC3\xA9" "but");
    if (fin - debut > (int64_t)API_PLAGE_JOURS_MAX * JOUR_S)
        return repondre_champ(sortie, statut_http, "fin", "plage de 62 jours au plus");
    FicheEvenement *e = NULL;
    size_t nb = 0;
    int code = stockage_evenements_plage(q->ctx->stockage, debut, fin, q->a, &e, &nb);
    if (code != SM_OK)
        return repondre_code(code, MSG_EVENEMENT_INCONNU, sortie, statut_http);
    cJSON *racine = cJSON_CreateObject();
    ajouter_evenements(q, racine, "evenements", e, nb, q->maintenant);
    return repondre(q, racine, sortie, statut_http);
}

/* Date du contrat (garde_fou_date_iso) à GARDE_ECART_MAX au plus de maintenant. */
static int lire_date(const Requete *q, const cJSON *x, int64_t *utc, int *date_seule)
{
    if (!cJSON_IsString(x) || x->valuestring == NULL || garde_fou_date_iso(x->valuestring, utc, date_seule) != SM_OK)
        return 0;
    int64_t ecart = *utc > q->maintenant ? *utc - q->maintenant : q->maintenant - *utc;
    return ecart <= GARDE_ECART_MAX;
}

/* Texte d'un événement (titre, lieu) : au plus API_TEXTE_POINTS_MAX points de code ; *vide reçoit
 * 1 s'il n'a aucun caractère visible. */
static int texte_evenement(const cJSON *x, int *vide)
{
    long visibles = 0, p = cJSON_IsString(x) && x->valuestring != NULL ? points_texte(x->valuestring, &visibles) : -1;
    *vide = visibles == 0;
    return p >= 0 && p <= API_TEXTE_POINTS_MAX;
}

#define MSG_DATE  "date ISO 8601 attendue, \xC3\xA0 moins d'un an d'aujourd'hui"
#define MSG_TEXTE "texte de 1 \xC3\xA0 160 caract\xC3\xA8res attendu, sans caract\xC3\xA8re de contr\xC3\xB4le"
#define MSG_BOOLEEN "bool\xC3\xA9" "en attendu (true ou false)"

/* POST /api/evenement/<id> : modification partielle ; tout est validé avant d'écrire. */
static int traiter_evenement_modifier(Requete *q, int64_t id, const char *corps, size_t n, Chaine *sortie,
                                      int *statut_http)
{
    cJSON *j = lire_corps_objet(corps, n);
    if (j == NULL)
        return repondre_erreur(sortie, statut_http, 400, MSG_CORPS);
    static const char *const CLES[] = { "titre", "debut", "fin", "journee", "lieu" };
    char nom[65];
    if (cle_inconnue(j, CLES, sizeof CLES / sizeof CLES[0], nom)) {
        cJSON_Delete(j);
        return repondre_champ(sortie, statut_http, nom, MSG_CHAMP_INCONNU);
    }
    FicheEvenement *f = NULL;
    int code = stockage_obtenir_evenement(q->ctx->stockage, id, q->a, &f);
    if (code != SM_OK) {
        cJSON_Delete(j);
        return repondre_code(code, MSG_EVENEMENT_INCONNU, sortie, statut_http);
    }
    EnregistrementEvenement ev;
    memset(&ev, 0, sizeof ev);
    ev.titre = f->titre;
    ev.lieu = f->lieu;
    ev.debut = f->debut;
    ev.fin = f->fin > f->debut ? f->fin : 0;
    ev.journee = f->journee;
    ev.type = f->type;
    ev.source = "utilisateur";
    const char *champ = NULL, *message = MSG_TEXTE;
    int memoire = 0, vide = 0, date_seule = 0;
    const cJSON *x = membre(j, "titre");
    if (x != NULL) {
        if (!texte_evenement(x, &vide) || vide)
            champ = "titre";
        else
            memoire |= (ev.titre = arene_strdup(q->a, x->valuestring)) == NULL;
    }
    if (champ == NULL && (x = membre(j, "lieu")) != NULL) {
        if (cJSON_IsNull(x))
            ev.lieu = NULL;
        else if (!texte_evenement(x, &vide))
            champ = "lieu";
        else if (vide)
            ev.lieu = NULL;   /* lieu effacé */
        else
            memoire |= (ev.lieu = arene_strdup(q->a, x->valuestring)) == NULL;
    }
    if (champ == NULL && (x = membre(j, "debut")) != NULL) {
        if (lire_date(q, x, &ev.debut, &date_seule)) {
            ev.journee = date_seule;   /* une date seule : journée entière (sauf "journee" donné) */
        } else {
            champ = "debut";
            message = MSG_DATE;
        }
    }
    const cJSON *fin = membre(j, "fin");
    if (champ == NULL && fin != NULL) {
        if (cJSON_IsNull(fin)) {
            ev.fin = 0;
        } else if (lire_date(q, fin, &ev.fin, &date_seule)) {
            ev.fin += date_seule ? JOUR_S : 0;   /* une date seule : ce jour compris, comme un DTEND */
        } else {
            champ = "fin";
            message = MSG_DATE;
        }
    }
    if (champ == NULL && (x = membre(j, "journee")) != NULL) {
        if (cJSON_IsBool(x)) {
            ev.journee = cJSON_IsTrue(x);
        } else {
            champ = "journee";
            message = MSG_BOOLEEN;
        }
    }
    if (champ == NULL && ev.journee)
        ev.debut = temps_minuit_tunis(ev.debut);
    if (champ == NULL && ev.fin != 0 && ev.fin <= ev.debut) {
        champ = fin != NULL ? "fin" : "debut";
        message = "la fin doit suivre le d\xC3\xA9" "but";
    }
    cJSON_Delete(j);
    if (champ != NULL)
        return repondre_champ(sortie, statut_http, champ, message);
    if (memoire)
        return repondre_erreur(sortie, statut_http, 500, "m\xC3\xA9moire insuffisante");
    int64_t fin_prio = ev.fin == 0 && ev.journee ? ev.debut + JOUR_S : ev.fin;   /* stockage_fin_effective */
    ev.priorite = echeance_priorite(ev.type, ev.debut, fin_prio, q->maintenant);
    code = stockage_modifier_evenement(q->ctx->stockage, id, &ev);
    if (code == SM_OK)
        code = stockage_obtenir_evenement(q->ctx->stockage, id, q->a, &f);
    if (code != SM_OK)
        return repondre_code(code, MSG_EVENEMENT_INCONNU, sortie, statut_http);
    journal_ecrire(J_INFO, "\xC3\xA9v\xC3\xA9nement %lld modifi\xC3\xA9 par l'\xC3\xA9tudiant", (long long)id);
    cJSON *racine = cJSON_CreateObject();
    j_booleen(q, racine, "ok", 1);
    cJSON *o = cJSON_AddObjectToObject(racine, "evenement");
    j_verifier(q, o);
    if (o != NULL)
        remplir_evenement(q, o, f, q->maintenant);
    return repondre(q, racine, sortie, statut_http);
}

/* Calendrier .ics des événements actifs, en pièce jointe (F13). */
static int traiter_calendrier(Requete *q, Chaine *sortie, int *statut_http)
{
    FicheEvenement *e = NULL;
    size_t nb = 0;
    int code = stockage_evenements_actifs(q->ctx->stockage, q->a, &e, &nb);
    if (code == SM_OK) {
        chaine_vider(sortie);
        code = export_ics_ecrire(e, nb, q->maintenant, sortie);
    }
    if (code != SM_OK)
        return repondre_code(code, MSG_EVENEMENT_INCONNU, sortie, statut_http);
    q->entetes->type = TYPE_ICS;
    q->entetes->fichier = FICHIER_ICS;
    *statut_http = 200;
    return SM_OK;
}

/* Résumé du jour qui commence à minuit (minuit à Tunis) dans o : e-mails reçus ce jour-là par
 * catégorie et échéances (examens, devoirs actifs) des API_JOURS_ECHEANCES jours, par priorité
 * puis début. La priorité est vue à maintenant si c'est ce jour-là, sinon à minuit. */
static int remplir_resume(Requete *q, cJSON *o, int64_t minuit)
{
    Stockage *s = q->ctx->stockage;
    int64_t comptes[CAT_NB] = { 0 };
    int code = stockage_compter_categories_entre(s, minuit, minuit + JOUR_S, comptes);
    int64_t instant = q->maintenant >= minuit && q->maintenant < minuit + JOUR_S ? q->maintenant : minuit;
    FicheEvenement *evts = NULL;
    size_t nb = 0;
    if (code == SM_OK)
        code = stockage_evenements_a_venir(s, instant, minuit + (int64_t)API_JOURS_ECHEANCES * JOUR_S - 1, q->a,
                                           &evts, &nb);
    if (code != SM_OK)
        return code;
    char jour[26];
    api_date_iso(minuit, jour);
    jour[10] = '\0';
    j_texte(q, o, "jour", jour);
    int64_t total = 0;
    for (int c = 0; c < CAT_NB; c++)
        total += comptes[c];
    j_nombre(q, o, "total", (double)total);
    cJSON *n = cJSON_AddObjectToObject(o, "nouveautes");
    j_verifier(q, n);
    for (int c = 0; n != NULL && c < CAT_NB; c++)
        j_nombre(q, n, categorie_nom((Categorie)c), (double)comptes[c]);
    for (size_t i = 0; i < nb; i++)
        evts[i].priorite =
            echeance_priorite(evts[i].type, evts[i].debut, stockage_fin_effective(&evts[i]), instant);
    if (nb > 1)
        qsort(evts, nb, sizeof *evts, comparer_a_faire);
    ajouter_evenements(q, o, "echeances", evts, nb, instant);
    return SM_OK;
}

static int traiter_resume(Requete *q, const char *chemin, Chaine *sortie, int *statut_http)
{
    int64_t minuit = temps_minuit_tunis(q->maintenant);
    if (parametre_jour(chemin, "jour", &minuit) < 0)
        return repondre_champ(sortie, statut_http, "jour", "date attendue (AAAA-MM-JJ)");
    cJSON *racine = cJSON_CreateObject();
    int code = racine != NULL ? remplir_resume(q, racine, minuit) : SM_OK;
    if (code != SM_OK) {
        cJSON_Delete(racine);
        return repondre_code(code, MSG_EVENEMENT_INCONNU, sortie, statut_http);
    }
    return repondre(q, racine, sortie, statut_http);
}

/* ---- Règles (F16) ---- */

static void remplir_regle(Requete *q, cJSON *o, const RegleStockee *r)
{
    j_nombre(q, o, "id", (double)r->id);
    j_texte(q, o, "champ", r->champ);
    j_texte(q, o, "valeur", r->valeur);
    if (r->categorie == CAT_INCONNU)
        j_verifier(q, cJSON_AddNullToObject(o, "categorie"));
    else
        j_texte(q, o, "categorie", categorie_nom(r->categorie));
    j_texte(q, o, "origine", r->origine);
    j_nombre(q, o, "utilisations", (double)r->utilisations);
    j_booleen(q, o, "active", r->active);
}

/* Propositions qui attendent l'étudiant : Regle + "corrections". */
static int ajouter_propositions(Requete *q, cJSON *racine)
{
    RegleStockee *r = NULL;
    size_t nb = 0;
    int code = stockage_regles_proposees(q->ctx->stockage, q->a, &r, &nb);
    if (code != SM_OK)
        return code;
    cJSON *t = j_tableau(q, racine, "regles_proposees");
    for (size_t i = 0; t != NULL && i < nb; i++) {
        cJSON *x = j_element(q, t);
        if (x == NULL)
            break;
        remplir_regle(q, x, &r[i]);
        j_nombre(q, x, "corrections", (double)r[i].corrections);
    }
    return SM_OK;
}

static int traiter_regles(Requete *q, Chaine *sortie, int *statut_http)
{
    RegleStockee *r = NULL;
    size_t nb = 0;
    int code = stockage_lister_regles(q->ctx->stockage, 0, q->a, &r, &nb);
    if (code != SM_OK)
        return repondre_code(code, MSG_REGLE_INCONNUE, sortie, statut_http);
    cJSON *racine = cJSON_CreateObject();
    cJSON *t = j_tableau(q, racine, "regles");
    for (size_t i = 0; t != NULL && i < nb; i++) {
        if (r[i].proposee)
            continue;   /* dans "regles_proposees" du tableau */
        cJSON *x = j_element(q, t);
        if (x == NULL)
            break;
        remplir_regle(q, x, &r[i]);
    }
    return repondre(q, racine, sortie, statut_http);
}

/* Domaine en place, mis en minuscules : au moins deux étiquettes de 1 à 63 octets [a-z0-9-], sans
 * tiret au bord, 253 octets au plus. */
static int domaine_valide(char *d)
{
    size_t n = strlen(d), etiquette = 0, points = 0;
    if (n == 0 || n > 253)
        return 0;
    for (size_t i = 0; i <= n; i++) {
        char c = d[i];
        if (c == '.' || c == '\0') {
            if (etiquette == 0 || d[i - 1] == '-')
                return 0;
            points += c == '.';
            etiquette = 0;
            continue;
        }
        if (c >= 'A' && c <= 'Z')
            d[i] = c = (char)(c - 'A' + 'a');
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') || (etiquette == 0 && c == '-')
            || ++etiquette > 63)
            return 0;
    }
    return points >= 1;
}

/* Adresse en place, mise en minuscules : partie locale de 1 à 64 octets ASCII visibles (sans
 * espace ni « "(),:;<>[\] »), un seul @, domaine valide ; 254 octets au plus. */
static int adresse_valide(char *a)
{
    char *arobase = strchr(a, '@');
    if (arobase == NULL || arobase == a || arobase - a > 64 || strlen(a) > 254 || strchr(arobase + 1, '@') != NULL)
        return 0;
    for (char *p = a; p < arobase; p++) {
        unsigned char c = (unsigned char)*p;
        if (c <= 0x20 || c >= 0x7F || strchr("\"(),:;<>[\\]", c) != NULL)
            return 0;
        if (c >= 'A' && c <= 'Z')
            *p = (char)(c - 'A' + 'a');
    }
    return domaine_valide(arobase + 1);
}

/* Mot-clé (copie dans a, sans espace au bord) : API_REGLE_POINTS_MIN à _MAX points de code, et
 * que le classificateur prendra (REGLES_MOT_CLE_OCTETS octets, REGLES_MOT_CLE_MOTS_MAX mots au
 * plus). NULL s'il est invalide. */
static char *mot_cle_valide(Arene *a, const char *v)
{
    size_t n = strlen(v), d = 0;
    while (d < n && v[d] == ' ')
        d++;
    while (n > d && v[n - 1] == ' ')
        n--;
    char *m = arene_strndup(a, v + d, n - d);
    long visibles = 0, p = m != NULL ? points_texte(m, &visibles) : -1;
    if (p < API_REGLE_POINTS_MIN || p > API_REGLE_POINTS_MAX || n - d > REGLES_MOT_CLE_OCTETS)
        return NULL;
    /* shortcut: compte les suites de lettres ASCII, chiffres et octets non ASCII ; le classificateur
     * coupe aussi sur la ponctuation non ASCII : exposer son découpage si l'écart gêne. */
    size_t mots = 0;
    for (size_t i = 0, dans = 0; m[i] != '\0'; i++) {
        unsigned char c = (unsigned char)m[i];
        int lettre = c >= 0x80 || (c >= '0' && c <= '9') || ((c | 0x20) >= 'a' && (c | 0x20) <= 'z');
        mots += lettre && !dans;
        dans = (size_t)lettre;
    }
    return mots >= 1 && mots <= REGLES_MOT_CLE_MOTS_MAX ? m : NULL;
}

static const char *const CHAMPS_REGLE[] = { REGLE_CHAMP_EXPEDITEUR, REGLE_CHAMP_DOMAINE, REGLE_CHAMP_MOT_CLE };

/* Valeur normalisée (copie dans a) d'une règle du champ, NULL si invalide. */
static char *valeur_regle(Arene *a, const char *champ, const cJSON *x)
{
    if (!cJSON_IsString(x) || x->valuestring == NULL)
        return NULL;
    if (strcmp(champ, REGLE_CHAMP_MOT_CLE) == 0)
        return mot_cle_valide(a, x->valuestring);
    char *v = arene_strdup(a, x->valuestring);
    if (v == NULL)
        return NULL;
    if (strcmp(champ, REGLE_CHAMP_EXPEDITEUR) == 0)
        return adresse_valide(v) ? v : NULL;
    return strcmp(champ, REGLE_CHAMP_DOMAINE) == 0 && domaine_valide(v) ? v : NULL;
}

static const char *message_valeur(const char *champ)
{
    if (strcmp(champ, REGLE_CHAMP_EXPEDITEUR) == 0)
        return "adresse e-mail invalide";
    if (strcmp(champ, REGLE_CHAMP_DOMAINE) == 0)
        return "nom de domaine invalide (ex. ieee.org)";
    return "mot-cl\xC3\xA9 de 2 \xC3\xA0 64 caract\xC3\xA8res attendu (12 mots au plus, sans caract\xC3\xA8re de contr\xC3\xB4le)";
}

#define MSG_CATEGORIE_REGLE "cat\xC3\xA9gorie invalide : un nom de /api/categories sauf SUSPECT (seule la " \
                            "s\xC3\xA9" "curit\xC3\xA9 le d\xC3\xA9" "cide), ou null pour un domaine"

/* Catégorie d'une règle : un nom choisissable sauf SUSPECT (R9 : une règle ne décide jamais
 * SUSPECT), ou null pour un domaine (INCONNU : domaine de l'école). */
static int categorie_regle(const cJSON *x, const char *champ, Categorie *c)
{
    if (cJSON_IsNull(x) && strcmp(champ, REGLE_CHAMP_DOMAINE) == 0) {
        *c = CAT_INCONNU;
        return 1;
    }
    return cJSON_IsString(x) && x->valuestring != NULL && categorie_choisie(x->valuestring, c) && *c != CAT_SUSPECT;
}

/* {"ok":true,"regle":Regle}. */
static int repondre_regle_ok(Requete *q, int64_t id, Chaine *sortie, int *statut_http)
{
    RegleStockee *r = NULL;
    int code = stockage_obtenir_regle(q->ctx->stockage, id, q->a, &r);
    if (code != SM_OK)
        return repondre_code(code, MSG_REGLE_INCONNUE, sortie, statut_http);
    cJSON *racine = cJSON_CreateObject();
    j_booleen(q, racine, "ok", 1);
    cJSON *o = cJSON_AddObjectToObject(racine, "regle");
    j_verifier(q, o);
    if (o != NULL)
        remplir_regle(q, o, r);
    return repondre(q, racine, sortie, statut_http);
}

#define MSG_REGLE_DOUBLON "cette r\xC3\xA8gle existe d\xC3\xA9j\xC3\xA0"

static int traiter_regle_ajouter(Requete *q, const char *corps, size_t n, Chaine *sortie, int *statut_http)
{
    cJSON *j = lire_corps_objet(corps, n);
    if (j == NULL)
        return repondre_erreur(sortie, statut_http, 400, MSG_CORPS);
    static const char *const CLES[] = { "champ", "valeur", "categorie" };
    char nom[65];
    const char *champ = NULL, *message = MSG_CHAMP_INCONNU;
    RegleClassement r = { NULL, NULL, CAT_INCONNU };
    if (cle_inconnue(j, CLES, sizeof CLES / sizeof CLES[0], nom)) {
        champ = nom;
    } else {
        const cJSON *c = membre(j, "champ");
        for (size_t i = 0; i < sizeof CHAMPS_REGLE / sizeof CHAMPS_REGLE[0]; i++)
            if (cJSON_IsString(c) && c->valuestring != NULL && strcmp(c->valuestring, CHAMPS_REGLE[i]) == 0)
                r.champ = CHAMPS_REGLE[i];
        if (r.champ == NULL)
            champ = "champ", message = "champ attendu : expediteur, domaine ou mot_cle";
        else if ((r.valeur = valeur_regle(q->a, r.champ, membre(j, "valeur"))) == NULL)
            champ = "valeur", message = message_valeur(r.champ);
        else if (!categorie_regle(membre(j, "categorie"), r.champ, &r.categorie))
            champ = "categorie", message = MSG_CATEGORIE_REGLE;
    }
    cJSON_Delete(j);
    if (champ != NULL)
        return repondre_champ(sortie, statut_http, champ, message);
    int64_t id = 0;
    int code = stockage_ajouter_regle(q->ctx->stockage, &r, &id);
    if (code == SM_ERR_DOUBLON)
        return repondre_erreur(sortie, statut_http, 409, MSG_REGLE_DOUBLON);
    if (code != SM_OK)
        return repondre_code(code, MSG_REGLE_INCONNUE, sortie, statut_http);
    journal_ecrire(J_INFO, "r\xC3\xA8gle %lld ajout\xC3\xA9" "e", (long long)id);
    return repondre_regle_ok(q, id, sortie, statut_http);
}

static int traiter_regle_modifier(Requete *q, int64_t id, const char *corps, size_t n, Chaine *sortie,
                                  int *statut_http)
{
    cJSON *j = lire_corps_objet(corps, n);
    if (j == NULL)
        return repondre_erreur(sortie, statut_http, 400, MSG_CORPS);
    static const char *const CLES[] = { "valeur", "categorie", "active" };
    char nom[65];
    if (cle_inconnue(j, CLES, sizeof CLES / sizeof CLES[0], nom)) {
        cJSON_Delete(j);
        return repondre_champ(sortie, statut_http, nom, MSG_CHAMP_INCONNU);
    }
    RegleStockee *r = NULL;
    int code = stockage_obtenir_regle(q->ctx->stockage, id, q->a, &r);
    if (code != SM_OK) {
        cJSON_Delete(j);
        return repondre_code(code, MSG_REGLE_INCONNUE, sortie, statut_http);
    }
    const char *valeur = NULL, *champ = NULL, *message = NULL;
    int categorie = -1, active = -1;
    const cJSON *x;
    if ((x = membre(j, "valeur")) != NULL && (valeur = valeur_regle(q->a, r->champ, x)) == NULL)
        champ = "valeur", message = message_valeur(r->champ);
    if (champ == NULL && (x = membre(j, "categorie")) != NULL) {
        Categorie c = CAT_INCONNU;
        if (categorie_regle(x, r->champ, &c))
            categorie = (int)c;
        else
            champ = "categorie", message = MSG_CATEGORIE_REGLE;
    }
    if (champ == NULL && (x = membre(j, "active")) != NULL) {
        if (cJSON_IsBool(x))
            active = cJSON_IsTrue(x);
        else
            champ = "active", message = "bool\xC3\xA9" "en attendu (true ou false)";
    }
    cJSON_Delete(j);
    if (champ != NULL)
        return repondre_champ(sortie, statut_http, champ, message);
    code = stockage_modifier_regle(q->ctx->stockage, id, valeur, categorie, active);
    if (code == SM_ERR_DOUBLON)
        return repondre_erreur(sortie, statut_http, 409, MSG_REGLE_DOUBLON);
    if (code != SM_OK)
        return repondre_code(code, MSG_REGLE_INCONNUE, sortie, statut_http);
    journal_ecrire(J_INFO, "r\xC3\xA8gle %lld modifi\xC3\xA9" "e", (long long)id);
    return repondre_regle_ok(q, id, sortie, statut_http);
}

/* supprimer, activer (proposition acceptée) ou refuser (proposition, jamais reproposée). */
static int traiter_regle_action(Requete *q, Route r, int64_t id, Chaine *sortie, int *statut_http)
{
    Stockage *s = q->ctx->stockage;
    int code = r == R_REGLE_SUPPRIMER ? stockage_supprimer_regle(s, id)
             : r == R_REGLE_ACTIVER   ? stockage_activer_regle(s, id)
                                      : stockage_refuser_regle(s, id);
    if (r == R_REGLE_REFUSER && code == SM_ERR_ARGUMENT)
        return repondre_erreur(sortie, statut_http, 409, "cette r\xC3\xA8gle n'" "est pas une proposition");
    if (code != SM_OK)
        return repondre_code(code, MSG_REGLE_INCONNUE, sortie, statut_http);
    journal_ecrire(J_INFO, "r\xC3\xA8gle %lld %s", (long long)id,
                   r == R_REGLE_SUPPRIMER ? "supprim\xC3\xA9" "e" : r == R_REGLE_ACTIVER ? "activ\xC3\xA9" "e"
                                                                                       : "refus\xC3\xA9" "e");
    if (r == R_REGLE_ACTIVER)
        return repondre_regle_ok(q, id, sortie, statut_http);
    return repondre_ok(q, sortie, statut_http);
}

/* ---- Réglages ---- */

#define NB_CLES_REGLAGES (REGLAGES_NB_NOMBRES + 4)

/* "reglages":{...} de r dans racine. */
static void ajouter_reglages(Requete *q, cJSON *racine, const Reglages *r)
{
    cJSON *o = cJSON_AddObjectToObject(racine, "reglages");
    j_verifier(q, o);
    if (o == NULL)
        return;
    j_texte_ou_null(q, o, REGLAGE_DOSSIER_DEPOT, r->dossier_depot);
    j_texte_ou_null(q, o, REGLAGE_MODELE_GGUF, r->modele_gguf);
    j_booleen(q, o, REGLAGE_IA_ACTIVE, r->ia_active);
    j_texte(q, o, REGLAGE_IA_URL, r->ia_url);
    size_t nb = 0;
    const BorneReglage *b = reglages_bornes(&nb);
    for (size_t i = 0; i < nb; i++)
        j_nombre(q, o, b[i].cle, (double)r->nombres[i]);
}

static int traiter_reglages(Requete *q, Chaine *sortie, int *statut_http)
{
    Reglages r;
    int code = reglages_lire(q->ctx->stockage, q->a, &r);
    if (code != SM_OK)
        return repondre_code(code, MSG_INTERNE, sortie, statut_http);
    cJSON *racine = cJSON_CreateObject();
    ajouter_reglages(q, racine, &r);
    cJSON *l = cJSON_AddObjectToObject(racine, "limites");
    j_verifier(q, l);
    size_t nb = 0;
    const BorneReglage *b = reglages_bornes(&nb);
    for (size_t i = 0; l != NULL && i < nb; i++) {
        cJSON *x = cJSON_AddObjectToObject(l, b[i].cle);
        j_verifier(q, x);
        if (x == NULL)
            break;
        j_nombre(q, x, "min", (double)b[i].min);
        j_nombre(q, x, "max", (double)b[i].max);
    }
    static const char *const REDEMARRAGE[] = REGLAGES_REDEMARRAGE;
    cJSON *red = cJSON_CreateStringArray(REDEMARRAGE, (int)(sizeof REDEMARRAGE / sizeof REDEMARRAGE[0]));
    if (red == NULL || !cJSON_AddItemToObject(racine, "redemarrage_requis", red)) {
        cJSON_Delete(red);
        q->echec = 1;
    }
    return repondre(q, racine, sortie, statut_http);
}

/* Une clé de POST /api/reglages : *cle reçoit son nom (chaîne constante), *valeur le texte à écrire
 * (NULL : supprimer la clé) et *change 1 s'il diffère de la valeur en vigueur (avant). Renvoie
 * NULL, ou le message d'erreur. */
static const char *lire_reglage(Requete *q, const cJSON *x, const Reglages *avant, const char **cle,
                                const char **valeur, int *change)
{
    const char *nom = x->string != NULL ? x->string : "";
    const BorneReglage *b = reglages_borne(nom);
    if (b != NULL) {
        double v = x->valuedouble;
        if (!cJSON_IsNumber(x) || !(v >= (double)b->min && v <= (double)b->max) || v != (double)(int64_t)v) {
            char *m = arene_alloc(q->a, 64);
            if (m != NULL)
                snprintf(m, 64, "entier entre %lld et %lld attendu", (long long)b->min, (long long)b->max);
            return m != NULL ? m : "entier attendu";
        }
        char *t = arene_alloc(q->a, 24);
        if (t == NULL)
            return "m\xC3\xA9moire insuffisante";
        snprintf(t, 24, "%lld", (long long)v);
        *cle = b->cle;
        *valeur = t;
        *change = (int64_t)v != avant->nombres[b - reglages_bornes(NULL)];
        return NULL;
    }
    if (strcmp(nom, REGLAGE_IA_ACTIVE) == 0) {
        if (!cJSON_IsBool(x))
            return MSG_BOOLEEN;
        *cle = REGLAGE_IA_ACTIVE;
        *valeur = cJSON_IsTrue(x) ? "1" : "0";
        *change = cJSON_IsTrue(x) != (avant->ia_active != 0);
        return NULL;
    }
    if (strcmp(nom, REGLAGE_IA_URL) == 0) {
        if (!cJSON_IsString(x) || x->valuestring == NULL || !reglages_url_ia_valide(x->valuestring))
            return "adresse attendue : http://127.0.0.1:<port> ou http://localhost:<port> (les e-mails ne "
                   "quittent jamais la machine)";
        *cle = REGLAGE_IA_URL;
        *valeur = arene_strdup(q->a, x->valuestring);
        *change = strcmp(x->valuestring, avant->ia_url) != 0;
        return *valeur != NULL ? NULL : "m\xC3\xA9moire insuffisante";
    }
    int modele = strcmp(nom, REGLAGE_MODELE_GGUF) == 0;
    if (modele || strcmp(nom, REGLAGE_DOSSIER_DEPOT) == 0) {
        const char *actuel = modele ? avant->modele_gguf : avant->dossier_depot;
        *cle = modele ? REGLAGE_MODELE_GGUF : REGLAGE_DOSSIER_DEPOT;
        if (cJSON_IsNull(x)) {
            *valeur = NULL;
            *change = actuel != NULL;
            return NULL;
        }
        if (!cJSON_IsString(x) || x->valuestring == NULL || !reglages_chemin_valide(x->valuestring, modele))
            return modele ? "chemin absolu d'un fichier .gguf attendu (260 caract\xC3\xA8res au plus)"
                          : "chemin absolu attendu (260 caract\xC3\xA8res au plus, sans caract\xC3\xA8re de contr\xC3\xB4le)";
        /* Le démarrage de « surveiller » refuse aussi (intake_verifier_depot) ; ici, seul un refus
         * certain compte : un témoin qui n'a pas pu être écrit n'empêche pas d'enregistrer. */
        if (!modele && q->ctx->dossier_donnees != NULL
            && intake_depot_hors_supmail(q->ctx->dossier_donnees, x->valuestring) == SM_ERR_ARGUMENT)
            return "dossier de SupMail refus\xC3\xA9 (donn\xC3\xA9" "es, traites, quarantaine, journal ou tmp) : ses fichiers "
                   "y seraient relus et supprim\xC3\xA9s";
        *valeur = arene_strdup(q->a, x->valuestring);
        *change = actuel == NULL || strcmp(actuel, x->valuestring) != 0;
        return *valeur != NULL ? NULL : "m\xC3\xA9moire insuffisante";
    }
    return "r\xC3\xA9glage inconnu";
}

/* POST /api/reglages : tout est validé avant d'écrire, en une transaction ; seules les clés qui
 * changent sont écrites et journalisées, par leur nom seulement (un chemin peut contenir le nom de
 * l'étudiant). */
static int traiter_reglages_ecrire(Requete *q, const char *corps, size_t n, Chaine *sortie, int *statut_http)
{
    cJSON *j = lire_corps_objet(corps, n);
    if (j == NULL)
        return repondre_erreur(sortie, statut_http, 400, MSG_CORPS);
    Reglages avant;
    int code = reglages_lire(q->ctx->stockage, q->a, &avant);
    if (code != SM_OK) {
        cJSON_Delete(j);
        return repondre_code(code, MSG_INTERNE, sortie, statut_http);
    }
    /* Clés reconnues, chacune une fois au plus : NB_CLES_REGLAGES places suffisent. */
    const char *vues[NB_CLES_REGLAGES], *cles[NB_CLES_REGLAGES], *valeurs[NB_CLES_REGLAGES];
    size_t nb_vues = 0, nb = 0;
    char nom[65];
    const char *message = NULL;
    for (const cJSON *x = j->child; x != NULL; x = x->next) {
        const char *cle = NULL, *valeur = NULL;
        int change = 0;
        message = lire_reglage(q, x, &avant, &cle, &valeur, &change);
        for (size_t i = 0; message == NULL && i < nb_vues; i++)
            if (strcmp(vues[i], cle) == 0)
                message = "r\xC3\xA9glage r\xC3\xA9p\xC3\xA9t\xC3\xA9";
        if (message != NULL) {
            nom_champ(x->string, nom);
            break;
        }
        vues[nb_vues++] = cle;
        if (change) {
            cles[nb] = cle;
            valeurs[nb++] = valeur;
        }
    }
    cJSON_Delete(j);
    if (message != NULL)
        return repondre_champ(sortie, statut_http, nom, message);
    if (nb > 0 && (code = stockage_ecrire_reglages(q->ctx->stockage, cles, valeurs, nb)) != SM_OK)
        return repondre_code(code, MSG_INTERNE, sortie, statut_http);
    for (size_t i = 0; i < nb; i++)
        journal_ecrire(J_INFO, "r\xC3\xA9glage modifi\xC3\xA9 : %s", cles[i]);
    Reglages apres;
    code = reglages_lire(q->ctx->stockage, q->a, &apres);
    if (code != SM_OK)
        return repondre_code(code, MSG_INTERNE, sortie, statut_http);
    cJSON *racine = cJSON_CreateObject();
    j_booleen(q, racine, "ok", 1);
    ajouter_reglages(q, racine, &apres);
    cJSON *red = j_tableau(q, racine, "redemarrage_requis");
    static const char *const REDEMARRAGE[] = REGLAGES_REDEMARRAGE;
    for (size_t i = 0; red != NULL && i < nb; i++)
        for (size_t k = 0; k < sizeof REDEMARRAGE / sizeof REDEMARRAGE[0]; k++)
            if (strcmp(cles[i], REDEMARRAGE[k]) == 0) {
                cJSON *s = cJSON_CreateString(cles[i]);
                if (s == NULL || !cJSON_AddItemToArray(red, s)) {
                    cJSON_Delete(s);
                    q->echec = 1;
                }
            }
    return repondre(q, racine, sortie, statut_http);
}

/* ---- Journal des alertes ---- */

static int traiter_alertes(Requete *q, const char *chemin, Chaine *sortie, int *statut_http)
{
    char v[32];
    int64_t page = 1;
    int p = parametre(chemin, "page", v, sizeof v);
    if (p < 0 || (p > 0 && (!lire_id(v, &page) || page > API_PAGE_MAX)))
        return repondre_erreur(sortie, statut_http, 400, "num\xC3\xA9ro de page invalide");
    AlerteJournal *al = NULL;
    size_t nb = 0;
    int64_t total = 0;
    int code = stockage_lister_alertes(q->ctx->stockage, (page - 1) * API_PAR_PAGE, API_PAR_PAGE, q->a, &al, &nb,
                                       &total);
    if (code != SM_OK)
        return repondre_code(code, MSG_INTERNE, sortie, statut_http);
    cJSON *racine = cJSON_CreateObject();
    j_nombre(q, racine, "page", (double)page);
    j_nombre(q, racine, "pages", (double)(total > 0 ? (total + API_PAR_PAGE - 1) / API_PAR_PAGE : 1));
    j_nombre(q, racine, "total", (double)total);
    cJSON *t = j_tableau(q, racine, "alertes");
    for (size_t i = 0; t != NULL && i < nb; i++) {
        cJSON *x = j_element(q, t);
        if (x == NULL)
            break;
        j_nombre(q, x, "id", (double)al[i].id);
        if (al[i].email_id > 0)
            j_nombre(q, x, "email_id", (double)al[i].email_id);
        else
            j_verifier(q, cJSON_AddNullToObject(x, "email_id"));
        if (al[i].objet != NULL)
            j_texte(q, x, "objet", al[i].objet);
        else
            j_verifier(q, cJSON_AddNullToObject(x, "objet"));
        j_date(q, x, "date", al[i].date);
        j_texte(q, x, "couche", al[i].couche);
        j_texte(q, x, "regle", al[i].regle);
        j_texte(q, x, "gravite", al[i].gravite);
        j_texte(q, x, "detail", al[i].detail);
    }
    return repondre(q, racine, sortie, statut_http);
}

static int traiter(Requete *q, const char *methode, const char *chemin, const char *corps, size_t n,
                   Chaine *sortie, int *statut_http)
{
    char segment[SEGMENT_MAX];
    int avec_id = 0;
    Route r = router(chemin, segment, &avec_id);
    if (r == R_INCONNUE)
        return repondre_erreur(sortie, statut_http, 404, "ressource introuvable");
    int m = strcmp(methode, "GET") == 0 ? M_GET : strcmp(methode, "POST") == 0 ? M_POST : 0;
    if ((route_methodes(r) & m) == 0)
        return repondre_erreur(sortie, statut_http, 405, "m\xC3\xA9thode non autoris\xC3\xA9" "e");
    if (n > API_MAX_CORPS)
        return repondre_erreur(sortie, statut_http, 413, "corps de requ\xC3\xAAte trop gros (4 Kio au plus)");
    int64_t id = 0;
    if (avec_id && !lire_id(segment, &id))
        return repondre_erreur(sortie, statut_http, 400, MSG_ID);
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
    case R_EVENEMENTS:
        return traiter_evenements(q, chemin, sortie, statut_http);
    case R_EVENEMENT:
        return traiter_evenement_modifier(q, id, corps, n, sortie, statut_http);
    case R_CALENDRIER:
        return traiter_calendrier(q, sortie, statut_http);
    case R_RESUME:
        return traiter_resume(q, chemin, sortie, statut_http);
    case R_REGLES:
        return m == M_GET ? traiter_regles(q, sortie, statut_http)
                          : traiter_regle_ajouter(q, corps, n, sortie, statut_http);
    case R_REGLE:
        return traiter_regle_modifier(q, id, corps, n, sortie, statut_http);
    case R_REGLE_SUPPRIMER:
    case R_REGLE_ACTIVER:
    case R_REGLE_REFUSER:
        return traiter_regle_action(q, r, id, sortie, statut_http);
    case R_REGLAGES:
        return m == M_GET ? traiter_reglages(q, sortie, statut_http)
                          : traiter_reglages_ecrire(q, corps, n, sortie, statut_http);
    case R_ALERTES:
        return traiter_alertes(q, chemin, sortie, statut_http);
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
