/* test_api.c — API JSON du tableau de bord, appelée directement (sans serveur). */
#include "mini_test.h"
#include "outils_test.h"
#include "agents/categories.h"
#include "agents/echeances.h"
#include "intake/traitement.h"
#include "storage/stockage.h"
#include "util/arene.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/journal.h"
#include "util/plateforme.h"
#include "util/temps.h"
#include "web/api.h"

#include "cJSON.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JOUR 86400

typedef struct {
    char       *dossier;
    char       *bd;
    Stockage   *s;
    ContexteApi ctx;
    int64_t     t0;       /* « maintenant » des tests : 2026-12-03 08:00:00 UTC (09:00 à Tunis) */
} BancApi;

static void banc_ouvrir(BancApi *b, const char *nom)
{
    journal_silencieux(1);
    b->dossier = mt_dossier_temp(nom);
    b->bd = pf_joindre(b->dossier, "supmail.db");
    b->s = NULL;
    VERIFIER_EGAL_ENTIER(stockage_ouvrir(&b->s, b->bd), SM_OK);
    b->t0 = temps_jours_depuis_epoque(2026, 12, 3) * JOUR + 8 * 3600;
    api_contexte_defaut(&b->ctx, b->s);
    b->ctx.maintenant = b->t0;
}

static void banc_fermer(BancApi *b)
{
    stockage_fermer(b->s);
    free(b->bd);
    free(b->dossier);
}

typedef struct {
    int            statut;
    char          *texte;
    cJSON         *json;      /* NULL pour une réponse qui n'est pas du JSON (entetes.type) */
    EntetesReponse entetes;
} Reponse;

/* Appelle l'API avec un corps de n octets (suivi d'un NUL, comme le serveur le garantit). */
static Reponse appeler_n(BancApi *b, const char *methode, const char *chemin, const char *corps, size_t n)
{
    Reponse r;
    Chaine c;
    chaine_init(&c);
    r.statut = 200;
    r.entetes.type = r.entetes.fichier = NULL;
    char *copie = malloc(n + 1);
    if (n > 0)
        memcpy(copie, corps, n);
    copie[n] = '\0';
    VERIFIER_EGAL_ENTIER(api_gerer(&b->ctx, methode, chemin, copie, n, &c, &r.statut, &r.entetes), SM_OK);
    free(copie);
    r.texte = malloc(c.taille + 1);
    if (c.taille > 0)
        memcpy(r.texte, c.donnees, c.taille);
    r.texte[c.taille] = '\0';
    chaine_liberer(&c);
    r.json = r.entetes.type == NULL ? cJSON_Parse(r.texte) : NULL;
    VERIFIER(r.json != NULL || r.entetes.type != NULL);
    return r;
}

static Reponse appeler(BancApi *b, const char *methode, const char *chemin, const char *corps)
{
    return appeler_n(b, methode, chemin, corps, corps != NULL ? strlen(corps) : 0);
}

static void liberer(Reponse *r)
{
    cJSON_Delete(r->json);
    free(r->texte);
}

static const cJSON *champ(const cJSON *o, const char *nom)
{
    return cJSON_GetObjectItemCaseSensitive(o, nom);
}

static const char *texte(const cJSON *o, const char *nom)
{
    const cJSON *x = champ(o, nom);
    return cJSON_IsString(x) ? x->valuestring : "(absent)";
}

static double nombre(const cJSON *o, const char *nom)
{
    const cJSON *x = champ(o, nom);
    return cJSON_IsNumber(x) ? x->valuedouble : -12345;
}

static int est_null(const cJSON *o, const char *nom)
{
    return cJSON_IsNull(champ(o, nom));
}

static int vrai(const cJSON *o, const char *nom)
{
    return cJSON_IsTrue(champ(o, nom));
}

static int faux(const cJSON *o, const char *nom)
{
    return cJSON_IsFalse(champ(o, nom));
}

/* Vérifie une réponse d'erreur : statut et {"erreur":"…"} non vide. */
static void verifier_erreur(BancApi *b, const char *methode, const char *chemin, const char *corps,
                            int statut)
{
    Reponse r = appeler(b, methode, chemin, corps);
    if (r.statut != statut)
        printf("    %s %s\n", methode, chemin);
    VERIFIER_EGAL_ENTIER(r.statut, statut);
    const cJSON *e = champ(r.json, "erreur");
    VERIFIER(cJSON_IsString(e) && e->valuestring[0] != '\0');
    liberer(&r);
}

/* ---- Données ---- */

typedef struct {
    const char *mid;
    const char *statut;        /* NULL : "traite" */
    int         categorie;     /* -1 : non classé */
    float       confiance;
    int64_t     reception;
    int         suspect;
    const char *nom;           /* NULL : "" */
    const char *objet_masque;  /* NULL : "Objet masqué" */
    const Alerte *alertes;
    size_t      nb_alertes;
    const EnregistrementEvenement *evts;
    size_t      nb_evts;
    const PieceJointe *pieces;
    const VerdictPiece *verdicts;
    size_t      nb_pieces;
} Courriel;

static int64_t ajouter(BancApi *b, const Courriel *c)
{
    Classification cl;
    memset(&cl, 0, sizeof cl);
    cl.categorie = c->categorie >= 0 ? (Categorie)c->categorie : CAT_INCONNU;
    cl.confiance = c->confiance;
    snprintf(cl.etiquettes[0], sizeof cl.etiquettes[0], "examen");
    snprintf(cl.etiquettes[1], sizeof cl.etiquettes[1], "signal");
    cl.nb_etiquettes = 2;
    snprintf(cl.justification, sizeof cl.justification, "Mot-cl\xC3\xA9 \xC2\xAB DS \xC2\xBB");
    EnregistrementEmail e;
    memset(&e, 0, sizeof e);
    e.message_id = c->mid;
    e.empreinte = c->mid;
    e.expediteur = "scolarite@supcom.tn";
    e.expediteur_nom = c->nom != NULL ? c->nom : "";
    e.domaine = "supcom.tn";
    e.objet = "Convocation au DS";
    e.extrait = "Le DS aura lieu en [SALLE].";
    e.statut = c->statut != NULL ? c->statut : "traite";
    e.date_envoi = c->reception - 60;
    e.date_reception = c->reception;
    e.suspect = c->suspect;
    e.objet_masque = c->objet_masque != NULL ? c->objet_masque : "Objet masqu\xC3\xA9";
    e.empreinte_contenu = "c0";
    e.classification = c->categorie >= 0 ? &cl : NULL;
    e.source_classification = "regle";
    e.evenements = c->evts;
    e.nb_evenements = c->nb_evts;
    e.pieces = c->pieces;
    e.verdicts = c->verdicts;
    e.nb_pieces = c->nb_pieces;
    int64_t id = 0;
    VERIFIER_EGAL_ENTIER(stockage_enregistrer(b->s, &e, c->alertes, c->nb_alertes, &id), SM_OK);
    return id;
}

static EnregistrementEvenement evt(const char *uid, const char *titre, TypeEvenement t, int64_t debut,
                                   int64_t duree)
{
    EnregistrementEvenement v;
    memset(&v, 0, sizeof v);
    v.uid = uid;
    v.titre = titre;
    v.debut = debut;
    v.fin = duree > 0 ? debut + duree : 0;
    v.type = t;
    v.priorite = PRIO_BASSE;    /* volontairement faux : l'API recalcule */
    v.source = "ics";
    return v;
}

/* Identifiant de l'événement d'UID uid (0 s'il n'existe pas). */
static int64_t id_evenement(BancApi *b, int64_t email, const char *uid)
{
    Arene *a = arene_creer(0);
    FicheEmail *f = NULL;
    int64_t id = 0;
    if (stockage_obtenir(b->s, email, a, &f) == SM_OK)
        for (size_t i = 0; i < f->nb_evenements; i++)
            if (strcmp(f->evenements[i].uid, uid) == 0)
                id = f->evenements[i].id;
    arene_liberer(a);
    return id;
}

/* ---- Tests ---- */

static void test_api_date_iso(void)
{
    char d[26];
    int64_t t = temps_jours_depuis_epoque(2026, 12, 3) * JOUR + 8 * 3600;
    api_date_iso(t, d);
    VERIFIER_EGAL_TEXTE(d, "2026-12-03T09:00:00+01:00");
    api_date_iso(temps_jours_depuis_epoque(2026, 12, 31) * JOUR + 23 * 3600 + 30 * 60, d);
    VERIFIER_EGAL_TEXTE(d, "2027-01-01T00:30:00+01:00");
}

static void test_api_categories(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_categories");
    Reponse r = appeler(&b, "GET", "/api/categories", NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    const cJSON *l = champ(r.json, "categories");
    VERIFIER(cJSON_IsArray(l));
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(l), 10);
    static const char *const NOMS[10] = { "COURS", "DEVOIR", "EXAMEN", "ADMINISTRATION", "CLUB",
                                          "EVENEMENT", "OPPORTUNITE", "PERSONNEL", "PUBLICITE", "SUSPECT" };
    static const char *const LIBELLES[10] = { "Cours", "Devoir", "Examen", "Administration", "Club",
                                              "\xC3\x89v\xC3\xA9nement", "Opportunit\xC3\xA9", "Personnel",
                                              "Publicit\xC3\xA9", "Suspect" };
    for (int i = 0; i < 10 && i < cJSON_GetArraySize(l); i++) {
        const cJSON *c = cJSON_GetArrayItem(l, i);
        VERIFIER_EGAL_TEXTE(texte(c, "nom"), NOMS[i]);
        VERIFIER_EGAL_TEXTE(texte(c, "libelle"), LIBELLES[i]);
    }
    VERIFIER(strstr(r.texte, "INCONNU") == NULL);
    liberer(&r);
    verifier_erreur(&b, "POST", "/api/categories", NULL, 405);
    banc_fermer(&b);
}

static void test_api_tableau_vide(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_tableau_vide");
    Reponse r = appeler(&b, "GET", "/api/tableau", NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(est_null(r.json, "derniere_visite"));
    const cJSON *n = champ(r.json, "nouveautes");
    VERIFIER(cJSON_IsObject(n));
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(n), 11);
    for (int c = 0; c < CAT_NB; c++)
        VERIFIER(nombre(n, categorie_nom((Categorie)c)) == 0);
    VERIFIER(cJSON_IsArray(champ(r.json, "a_faire")) && cJSON_GetArraySize(champ(r.json, "a_faire")) == 0);
    VERIFIER(cJSON_IsArray(champ(r.json, "a_verifier")) && cJSON_GetArraySize(champ(r.json, "a_verifier")) == 0);
    VERIFIER(cJSON_IsArray(champ(r.json, "quarantaine")) && cJSON_GetArraySize(champ(r.json, "quarantaine")) == 0);
    liberer(&r);
    verifier_erreur(&b, "POST", "/api/tableau", NULL, 405);
    banc_fermer(&b);
}

static void test_api_tableau(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_tableau");
    int64_t t0 = b.t0;
    EnregistrementEvenement evts[8] = {
        evt("ds", "DS Signal", EVT_EXAMEN, t0 + JOUR, 7200),
        evt("tp", "Rendu TP", EVT_DEVOIR, t0 + 5 * JOUR, 0),
        evt("partiel", "Partiel", EVT_EXAMEN, t0 + 2 * JOUR, 7200),
        evt("atelier", "Atelier", EVT_ATELIER, t0 + JOUR, 3600),
        evt("loin", "Examen final", EVT_EXAMEN, t0 + 10 * JOUR, 7200),
        evt("annule", "DS annul\xC3\xA9", EVT_EXAMEN, t0 + JOUR, 7200),
        evt("passe", "DS pass\xC3\xA9", EVT_EXAMEN, t0 - 3 * JOUR, 7200),
        evt("encours", "Contr\xC3\xB4le", EVT_EXAMEN, t0 - 3600, 7200),
    };
    evts[0].lieu = "Amphi A";
    Courriel a = { "a@x", "traite", CAT_EXAMEN, 0.72f, t0 - 2 * JOUR, 0, "Scolarit\xC3\xA9", NULL, NULL, 0,
                   evts, 8, NULL, NULL, 0 };
    int64_t id_a = ajouter(&b, &a);
    VERIFIER_EGAL_ENTIER(stockage_supprimer_evenement(b.s, id_evenement(&b, id_a, "annule")), SM_OK);
    Courriel c_b = { "b@x", "a_verifier", CAT_COURS, 0.4f, t0 - 3600, 0, NULL, NULL, NULL, 0,
                     NULL, 0, NULL, NULL, 0 };
    int64_t id_b = ajouter(&b, &c_b);
    Courriel c_c = { "c@x", "a_verifier", -1, 0, t0 - 1800, 0, NULL, NULL, NULL, 0, NULL, 0, NULL, NULL, 0 };
    int64_t id_c = ajouter(&b, &c_c);
    Alerte al = { "pj", "double_extension", "haute", "pi\xC3\xA8" "ce n\xC2\xB0" "1 : double extension" };
    Courriel c_d = { "d@x", "quarantaine", CAT_SUSPECT, 1.0f, t0 - 600, 1, NULL, NULL, &al, 1,
                     NULL, 0, NULL, NULL, 0 };
    int64_t id_d = ajouter(&b, &c_d);

    Reponse r = appeler(&b, "GET", "/api/tableau", NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    const cJSON *n = champ(r.json, "nouveautes");
    VERIFIER(nombre(n, "EXAMEN") == 1 && nombre(n, "COURS") == 1 && nombre(n, "INCONNU") == 1);
    VERIFIER(nombre(n, "SUSPECT") == 1 && nombre(n, "CLUB") == 0);

    /* À faire : examens et devoirs des 7 prochains jours, haute d'abord puis par début. */
    const cJSON *f = champ(r.json, "a_faire");
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(f), 4);
    if (cJSON_GetArraySize(f) == 4) {
        VERIFIER_EGAL_TEXTE(texte(cJSON_GetArrayItem(f, 0), "titre"), "Contr\xC3\xB4le");
        VERIFIER_EGAL_TEXTE(texte(cJSON_GetArrayItem(f, 1), "titre"), "DS Signal");
        VERIFIER_EGAL_TEXTE(texte(cJSON_GetArrayItem(f, 2), "titre"), "Partiel");
        VERIFIER_EGAL_TEXTE(texte(cJSON_GetArrayItem(f, 3), "titre"), "Rendu TP");
        const cJSON *ds = cJSON_GetArrayItem(f, 1);
        VERIFIER(nombre(ds, "id") == (double)id_evenement(&b, id_a, "ds"));
        VERIFIER(nombre(ds, "email_id") == (double)id_a);
        VERIFIER_EGAL_TEXTE(texte(ds, "debut"), "2026-12-04T09:00:00+01:00");
        VERIFIER_EGAL_TEXTE(texte(ds, "fin"), "2026-12-04T11:00:00+01:00");
        VERIFIER(faux(ds, "journee"));
        VERIFIER_EGAL_TEXTE(texte(ds, "lieu"), "Amphi A");
        VERIFIER_EGAL_TEXTE(texte(ds, "type"), "examen");
        VERIFIER_EGAL_TEXTE(texte(ds, "priorite"), "haute");
        VERIFIER_EGAL_TEXTE(texte(ds, "source"), "ics");
        VERIFIER(faux(ds, "annule"));
        const cJSON *tp = cJSON_GetArrayItem(f, 3);
        VERIFIER(est_null(tp, "fin"));
        VERIFIER(est_null(tp, "lieu"));
        VERIFIER_EGAL_TEXTE(texte(tp, "type"), "devoir");
        VERIFIER_EGAL_TEXTE(texte(tp, "priorite"), "normale");
    }

    /* À vérifier : le plus récent d'abord. */
    const cJSON *v = champ(r.json, "a_verifier");
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(v), 2);
    if (cJSON_GetArraySize(v) == 2) {
        const cJSON *e = cJSON_GetArrayItem(v, 0);
        VERIFIER(nombre(e, "id") == (double)id_c);
        VERIFIER(est_null(e, "categorie") && est_null(e, "confiance") && est_null(e, "justification"));
        VERIFIER(est_null(e, "source"));
        VERIFIER(cJSON_IsArray(champ(e, "etiquettes")) && cJSON_GetArraySize(champ(e, "etiquettes")) == 0);
        e = cJSON_GetArrayItem(v, 1);
        VERIFIER(nombre(e, "id") == (double)id_b);
        VERIFIER_EGAL_TEXTE(texte(e, "categorie"), "COURS");
        VERIFIER_EGAL_TEXTE(texte(e, "statut"), "a_verifier");
        VERIFIER_EGAL_TEXTE(texte(e, "expediteur"), "scolarite@supcom.tn");
    }

    /* Quarantaine, avec ses alertes. */
    const cJSON *q = champ(r.json, "quarantaine");
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(q), 1);
    if (cJSON_GetArraySize(q) == 1) {
        const cJSON *e = cJSON_GetArrayItem(q, 0);
        VERIFIER(nombre(e, "id") == (double)id_d);
        VERIFIER(vrai(e, "suspect"));
        VERIFIER_EGAL_TEXTE(texte(e, "categorie"), "SUSPECT");
        const cJSON *l = champ(e, "alertes");
        VERIFIER(cJSON_IsArray(l) && cJSON_GetArraySize(l) == 1);
        const cJSON *x = cJSON_GetArrayItem(l, 0);
        VERIFIER_EGAL_TEXTE(texte(x, "couche"), "pj");
        VERIFIER_EGAL_TEXTE(texte(x, "regle"), "double_extension");
        VERIFIER_EGAL_TEXTE(texte(x, "gravite"), "haute");
        VERIFIER_EGAL_TEXTE(texte(x, "detail"), "pi\xC3\xA8" "ce n\xC2\xB0" "1 : double extension");
    }
    liberer(&r);

    /* Après une visite il y a un jour, seuls les e-mails reçus depuis comptent. */
    char visite[32];
    snprintf(visite, sizeof visite, "%lld", (long long)(t0 - JOUR));
    VERIFIER_EGAL_ENTIER(stockage_ecrire_reglage(b.s, "derniere_visite", visite), SM_OK);
    r = appeler(&b, "GET", "/api/tableau", NULL);
    VERIFIER_EGAL_TEXTE(texte(r.json, "derniere_visite"), "2026-12-02T09:00:00+01:00");
    n = champ(r.json, "nouveautes");
    VERIFIER(nombre(n, "EXAMEN") == 0 && nombre(n, "COURS") == 1 && nombre(n, "INCONNU") == 1);
    liberer(&r);

    /* Réglage abîmé : comme une première visite. */
    VERIFIER_EGAL_ENTIER(stockage_ecrire_reglage(b.s, "derniere_visite", "hier"), SM_OK);
    r = appeler(&b, "GET", "/api/tableau", NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(est_null(r.json, "derniere_visite"));
    VERIFIER(nombre(champ(r.json, "nouveautes"), "EXAMEN") == 1);
    liberer(&r);
    banc_fermer(&b);
}

/* EmailResume : expéditeur « Nom <adresse> », date à l'heure de Tunis, confiance arrondie. */
static void test_api_email_resume(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_resume");
    Courriel c = { "a@x", "traite", CAT_EXAMEN, 0.72f, b.t0, 0, "Scolarit\xC3\xA9", NULL, NULL, 0,
                   NULL, 0, NULL, NULL, 0 };
    int64_t id = ajouter(&b, &c);
    char chemin[64];
    snprintf(chemin, sizeof chemin, "/api/email/%lld", (long long)id);
    Reponse r = appeler(&b, "GET", chemin, NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    const cJSON *e = champ(r.json, "email");
    VERIFIER(nombre(e, "id") == (double)id);
    VERIFIER_EGAL_TEXTE(texte(e, "expediteur"), "Scolarit\xC3\xA9 <scolarite@supcom.tn>");
    VERIFIER_EGAL_TEXTE(texte(e, "objet"), "Convocation au DS");
    VERIFIER_EGAL_TEXTE(texte(e, "date"), "2026-12-03T09:00:00+01:00");
    VERIFIER_EGAL_TEXTE(texte(e, "statut"), "traite");
    VERIFIER(faux(e, "suspect"));
    VERIFIER_EGAL_TEXTE(texte(e, "categorie"), "EXAMEN");
    VERIFIER(strstr(r.texte, "\"confiance\":0.72") != NULL);
    const cJSON *et = champ(e, "etiquettes");
    VERIFIER(cJSON_IsArray(et) && cJSON_GetArraySize(et) == 2);
    VERIFIER_EGAL_TEXTE(cJSON_GetArrayItem(et, 0)->valuestring, "examen");
    VERIFIER_EGAL_TEXTE(texte(e, "justification"), "Mot-cl\xC3\xA9 \xC2\xAB DS \xC2\xBB");
    VERIFIER_EGAL_TEXTE(texte(e, "source"), "regle");
    VERIFIER(faux(e, "ignore"));
    liberer(&r);
    banc_fermer(&b);
}

static void test_api_email_detail(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_detail");
    EnregistrementEvenement evts[2] = {
        evt("ds", "DS Signal", EVT_EXAMEN, b.t0 + JOUR, 7200),
        evt("tp", "TP not\xC3\xA9", EVT_DEVOIR, temps_jours_depuis_epoque(2026, 12, 5) * JOUR - 3600, JOUR),
    };
    evts[1].journee = 1;
    PieceJointe p[2];
    memset(p, 0, sizeof p);
    p[0].nom = "sujet.pdf";
    p[0].type_declare = "application/pdf";
    p[0].taille = 123;
    p[1].nom = "devoir.pdf.exe";
    p[1].type_declare = "application/pdf";
    p[1].taille = 26;
    VerdictPiece v[2];
    memset(v, 0, sizeof v);
    v[0].type_reel = "pdf";
    v[0].verdict = VERDICT_SAIN;
    v[1].type_reel = NULL;
    v[1].verdict = VERDICT_BLOQUE;
    snprintf(v[1].raison, sizeof v[1].raison, "double extension .pdf.exe");
    Alerte al = { "pj", "double_extension", "haute", "pi\xC3\xA8" "ce n\xC2\xB0" "2" };
    Courriel c = { "a@x", "quarantaine", CAT_SUSPECT, 1.0f, b.t0, 1, NULL, NULL, &al, 1, evts, 2, p, v, 2 };
    int64_t id = ajouter(&b, &c);
    char chemin[64];
    snprintf(chemin, sizeof chemin, "/api/email/%lld", (long long)id);
    Reponse r = appeler(&b, "GET", chemin, NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    const cJSON *e = champ(r.json, "email");
    VERIFIER_EGAL_TEXTE(texte(e, "extrait"), "Le DS aura lieu en [SALLE].");
    VERIFIER_EGAL_TEXTE(texte(e, "statut"), "quarantaine");
    const cJSON *pj = champ(r.json, "pieces");
    VERIFIER(cJSON_IsArray(pj) && cJSON_GetArraySize(pj) == 2);
    if (cJSON_GetArraySize(pj) == 2) {
        const cJSON *x = cJSON_GetArrayItem(pj, 0);
        VERIFIER_EGAL_TEXTE(texte(x, "nom"), "sujet.pdf");
        VERIFIER(nombre(x, "taille") == 123);
        VERIFIER_EGAL_TEXTE(texte(x, "type_reel"), "pdf");
        VERIFIER_EGAL_TEXTE(texte(x, "verdict"), "sain");
        VERIFIER(est_null(x, "raison"));
        x = cJSON_GetArrayItem(pj, 1);
        VERIFIER(est_null(x, "type_reel"));
        VERIFIER_EGAL_TEXTE(texte(x, "verdict"), "bloque");
        VERIFIER_EGAL_TEXTE(texte(x, "raison"), "double extension .pdf.exe");
    }
    const cJSON *al_json = champ(r.json, "alertes");
    VERIFIER(cJSON_IsArray(al_json) && cJSON_GetArraySize(al_json) == 1);
    const cJSON *ev = champ(r.json, "evenements");
    VERIFIER(cJSON_IsArray(ev) && cJSON_GetArraySize(ev) == 2);
    if (cJSON_GetArraySize(ev) == 2) {
        const cJSON *x = cJSON_GetArrayItem(ev, 0);   /* par date de début : le DS d'abord */
        VERIFIER_EGAL_TEXTE(texte(x, "titre"), "DS Signal");
        x = cJSON_GetArrayItem(ev, 1);
        VERIFIER(vrai(x, "journee"));
        VERIFIER_EGAL_TEXTE(texte(x, "debut"), "2026-12-05T00:00:00+01:00");
        VERIFIER_EGAL_TEXTE(texte(x, "fin"), "2026-12-06T00:00:00+01:00");
    }
    /* Jamais le corps : ni HTML, ni texte brut. */
    VERIFIER(champ(e, "html") == NULL && champ(e, "texte") == NULL && champ(r.json, "html") == NULL);
    liberer(&r);

    verifier_erreur(&b, "GET", "/api/email/999", NULL, 404);
    verifier_erreur(&b, "GET", "/api/email/abc", NULL, 400);
    verifier_erreur(&b, "GET", "/api/email/012", NULL, 400);
    verifier_erreur(&b, "GET", "/api/email/0", NULL, 400);
    verifier_erreur(&b, "GET", "/api/email/-1", NULL, 400);
    verifier_erreur(&b, "GET", "/api/email/1234567890123456789", NULL, 400);
    verifier_erreur(&b, "GET", "/api/email/", NULL, 404);
    verifier_erreur(&b, "GET", "/api/email", NULL, 404);
    verifier_erreur(&b, "GET", "/api/email/1/", NULL, 404);
    verifier_erreur(&b, "GET", "/api/email/1/extra/plus", NULL, 404);
    verifier_erreur(&b, "POST", chemin, NULL, 405);
    banc_fermer(&b);
}

static void test_api_emails(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_emails");
    char mid[32];
    int64_t premier = 0, dernier = 0;
    for (int i = 0; i < 57; i++) {
        snprintf(mid, sizeof mid, "m%d@x", i);
        Courriel c = { mid, i % 3 == 0 ? "a_verifier" : "traite", i % 2 == 0 ? CAT_EXAMEN : CAT_COURS,
                       0.9f, b.t0 - i, 0, NULL, NULL, NULL, 0, NULL, 0, NULL, NULL, 0 };
        if (i == 56)
            c.categorie = -1;
        int64_t id = ajouter(&b, &c);
        if (i == 0)
            premier = id;
        dernier = id;
    }
    Reponse r = appeler(&b, "GET", "/api/emails", NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(nombre(r.json, "page") == 1 && nombre(r.json, "pages") == 2 && nombre(r.json, "total") == 57);
    const cJSON *l = champ(r.json, "emails");
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(l), 50);
    VERIFIER(nombre(cJSON_GetArrayItem(l, 0), "id") == (double)dernier);
    liberer(&r);

    r = appeler(&b, "GET", "/api/emails?page=2&statut=&categorie=", NULL);
    VERIFIER(nombre(r.json, "page") == 2 && nombre(r.json, "pages") == 2);
    l = champ(r.json, "emails");
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(l), 7);
    VERIFIER(nombre(cJSON_GetArrayItem(l, 6), "id") == (double)premier);
    liberer(&r);

    r = appeler(&b, "GET", "/api/emails?page=3", NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(nombre(r.json, "page") == 3 && nombre(r.json, "pages") == 2 && nombre(r.json, "total") == 57);
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(champ(r.json, "emails")), 0);
    liberer(&r);

    /* Filtres : 19 « a_verifier » (i multiple de 3) ; EXAMEN : i pair sauf 56. */
    r = appeler(&b, "GET", "/api/emails?statut=a_verifier", NULL);
    VERIFIER(nombre(r.json, "total") == 19 && nombre(r.json, "pages") == 1);
    liberer(&r);
    r = appeler(&b, "GET", "/api/emails?categorie=EXAMEN&statut=a_verifier", NULL);
    VERIFIER(nombre(r.json, "total") == 10);   /* i multiple de 6 : 0, 6… 54 */
    liberer(&r);
    r = appeler(&b, "GET", "/api/emails?categorie=INCONNU", NULL);
    VERIFIER(nombre(r.json, "total") == 1);
    liberer(&r);
    r = appeler(&b, "GET", "/api/emails?categorie=CLUB", NULL);
    VERIFIER(nombre(r.json, "total") == 0 && nombre(r.json, "pages") == 1);
    liberer(&r);

    verifier_erreur(&b, "GET", "/api/emails?statut=lu", NULL, 400);
    verifier_erreur(&b, "GET", "/api/emails?statut=TRAITE", NULL, 400);
    verifier_erreur(&b, "GET", "/api/emails?categorie=examen", NULL, 400);
    verifier_erreur(&b, "GET", "/api/emails?categorie=AUTRE", NULL, 400);
    verifier_erreur(&b, "GET", "/api/emails?page=0", NULL, 400);
    verifier_erreur(&b, "GET", "/api/emails?page=-1", NULL, 400);
    verifier_erreur(&b, "GET", "/api/emails?page=1a", NULL, 400);
    verifier_erreur(&b, "GET", "/api/emails?page=99999999999999999999999", NULL, 400);
    verifier_erreur(&b, "GET", "/api/emails?page=1000001", NULL, 400);
    verifier_erreur(&b, "GET", "/api/emails?statut=%ZZ", NULL, 400);
    verifier_erreur(&b, "GET", "/api/emails?statut=%00", NULL, 400);
    verifier_erreur(&b, "POST", "/api/emails", NULL, 405);
    /* Paramètre inconnu : ignoré. */
    r = appeler(&b, "GET", "/api/emails?tri=objet&page=1", NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    liberer(&r);
    banc_fermer(&b);
}

static void test_api_categorie(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_categorie");
    Courriel c = { "a@x", "a_verifier", CAT_COURS, 0.4f, b.t0, 0, NULL, NULL, NULL, 0, NULL, 0, NULL, NULL, 0 };
    int64_t id = ajouter(&b, &c);
    Courriel cq = { "q@x", "quarantaine", CAT_SUSPECT, 1.0f, b.t0, 1, NULL, NULL, NULL, 0, NULL, 0, NULL, NULL, 0 };
    int64_t id_q = ajouter(&b, &cq);
    char chemin[64], chemin_q[64];
    snprintf(chemin, sizeof chemin, "/api/email/%lld/categorie", (long long)id);
    snprintf(chemin_q, sizeof chemin_q, "/api/email/%lld/categorie", (long long)id_q);

    Reponse r = appeler(&b, "POST", chemin, "{\"categorie\":\"EXAMEN\"}");
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(vrai(r.json, "ok"));
    const cJSON *e = champ(r.json, "email");
    VERIFIER_EGAL_TEXTE(texte(e, "categorie"), "EXAMEN");
    VERIFIER_EGAL_TEXTE(texte(e, "source"), "utilisateur");
    VERIFIER_EGAL_TEXTE(texte(e, "statut"), "traite");
    VERIFIER(nombre(e, "confiance") == 1);
    liberer(&r);
    /* F15 : la correction est enregistrée. */
    Arene *a = arene_creer(0);
    CorrectionRecente *cr = NULL;
    size_t nb = 0;
    VERIFIER_EGAL_ENTIER(stockage_corrections_recentes(b.s, 10, a, &cr, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 1);
    if (nb == 1) {
        VERIFIER_EGAL_ENTIER(cr[0].email_id, id);
        VERIFIER_EGAL_ENTIER(cr[0].ancienne, CAT_COURS);
        VERIFIER_EGAL_ENTIER(cr[0].nouvelle, CAT_EXAMEN);
    }

    /* Un e-mail en quarantaine garde son statut. Blancs autour du JSON acceptés. */
    r = appeler(&b, "POST", chemin_q, " \r\n{ \"categorie\" : \"CLUB\" }\n");
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    e = champ(r.json, "email");
    VERIFIER_EGAL_TEXTE(texte(e, "categorie"), "CLUB");
    VERIFIER_EGAL_TEXTE(texte(e, "statut"), "quarantaine");
    liberer(&r);

    /* Entrées refusées : rien ne change. */
    verifier_erreur(&b, "POST", chemin, "{\"categorie\":\"INCONNU\"}", 400);
    verifier_erreur(&b, "POST", chemin, "{\"categorie\":\"examen\"}", 400);
    verifier_erreur(&b, "POST", chemin, "{\"categorie\":\"\xC3\x89V\xC3\x89NEMENT\"}", 400);
    verifier_erreur(&b, "POST", chemin, "{\"categorie\":3}", 400);
    verifier_erreur(&b, "POST", chemin, "{\"categorie\":null}", 400);
    verifier_erreur(&b, "POST", chemin, "{\"autre\":\"EXAMEN\"}", 400);
    verifier_erreur(&b, "POST", chemin, "[\"EXAMEN\"]", 400);
    verifier_erreur(&b, "POST", chemin, "\"EXAMEN\"", 400);
    verifier_erreur(&b, "POST", chemin, "{\"categorie\":\"EXAMEN\"} {}", 400);
    verifier_erreur(&b, "POST", chemin, "{\"categorie\":\"EXAMEN\"", 400);
    verifier_erreur(&b, "POST", chemin, "", 400);
    verifier_erreur(&b, "POST", chemin, "categorie=EXAMEN", 400);
    verifier_erreur(&b, "POST", "/api/email/999/categorie", "{\"categorie\":\"EXAMEN\"}", 404);
    verifier_erreur(&b, "POST", "/api/email/x9/categorie", "{\"categorie\":\"EXAMEN\"}", 400);
    verifier_erreur(&b, "GET", chemin, NULL, 405);
    /* Corps avec un octet NUL au milieu : refusé. */
    static const char NUL_DEDANS[] = "{\"categorie\":\"EXAMEN\"}\0{}";
    Reponse rn = appeler_n(&b, "POST", chemin, NUL_DEDANS, sizeof NUL_DEDANS - 1);
    VERIFIER_EGAL_ENTIER(rn.statut, 400);
    liberer(&rn);
    /* EXAMEN, rien d'autre ; la correction CLUB de l'e-mail en quarantaine (marqué suspect) est
     * au journal, mais n'est pas un exemple du prompt (stockage_corrections_recentes). */
    VERIFIER_EGAL_ENTIER(stockage_corrections_recentes(b.s, 10, a, &cr, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 1);
    if (nb == 1) {
        VERIFIER_EGAL_ENTIER(cr[0].email_id, id);
        VERIFIER_EGAL_ENTIER(cr[0].nouvelle, CAT_EXAMEN);
    }
    arene_liberer(a);
    banc_fermer(&b);
}

static void test_api_confirmer_ignorer(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_confirmer");
    Courriel c = { "a@x", "a_verifier", CAT_COURS, 0.4f, b.t0, 0, NULL, NULL, NULL, 0, NULL, 0, NULL, NULL, 0 };
    int64_t id = ajouter(&b, &c);
    Courriel c2 = { "b@x", "a_verifier", CAT_CLUB, 0.5f, b.t0, 0, NULL, NULL, NULL, 0, NULL, 0, NULL, NULL, 0 };
    int64_t id2 = ajouter(&b, &c2);
    char chemin[64];
    snprintf(chemin, sizeof chemin, "/api/email/%lld/confirmer", (long long)id);
    Reponse r = appeler(&b, "POST", chemin, NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(vrai(r.json, "ok"));
    const cJSON *e = champ(r.json, "email");
    VERIFIER_EGAL_TEXTE(texte(e, "statut"), "traite");
    VERIFIER_EGAL_TEXTE(texte(e, "source"), "regle");
    VERIFIER_EGAL_TEXTE(texte(e, "categorie"), "COURS");
    VERIFIER(faux(e, "ignore"));
    liberer(&r);
    verifier_erreur(&b, "GET", chemin, NULL, 405);
    verifier_erreur(&b, "POST", "/api/email/999/confirmer", NULL, 404);

    snprintf(chemin, sizeof chemin, "/api/email/%lld/ignorer", (long long)id2);
    r = appeler(&b, "POST", chemin, "{}");
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    e = champ(r.json, "email");
    VERIFIER_EGAL_TEXTE(texte(e, "statut"), "traite");
    VERIFIER(vrai(e, "ignore"));
    VERIFIER_EGAL_TEXTE(texte(e, "categorie"), "CLUB");
    liberer(&r);
    verifier_erreur(&b, "GET", chemin, NULL, 405);
    verifier_erreur(&b, "POST", "/api/email/999/ignorer", NULL, 404);
    verifier_erreur(&b, "POST", "/api/email/1/oublier", NULL, 404);

    Arene *a = arene_creer(0);
    CorrectionRecente *cr = NULL;
    size_t nb = 9;
    VERIFIER_EGAL_ENTIER(stockage_corrections_recentes(b.s, 10, a, &cr, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 0);
    arene_liberer(a);

    /* Revue p3-core (contrat de api.h) : confirmer ou ignorer un e-mail en quarantaine le laisse
     * en quarantaine ; ignorer pose quand même le drapeau. */
    Courriel cq = { "q@x", "quarantaine", CAT_SUSPECT, 1.0f, b.t0, 1, NULL, NULL, NULL, 0, NULL, 0, NULL, NULL, 0 };
    int64_t id_q = ajouter(&b, &cq);
    snprintf(chemin, sizeof chemin, "/api/email/%lld/confirmer", (long long)id_q);
    r = appeler(&b, "POST", chemin, NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER_EGAL_TEXTE(texte(champ(r.json, "email"), "statut"), "quarantaine");
    liberer(&r);
    snprintf(chemin, sizeof chemin, "/api/email/%lld/ignorer", (long long)id_q);
    r = appeler(&b, "POST", chemin, NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    e = champ(r.json, "email");
    VERIFIER_EGAL_TEXTE(texte(e, "statut"), "quarantaine");
    VERIFIER(vrai(e, "ignore"));
    liberer(&r);
    banc_fermer(&b);
}

static void test_api_evenement_supprimer(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_evt_supprimer");
    EnregistrementEvenement evts[1] = { evt("ds", "DS Signal", EVT_EXAMEN, b.t0 + JOUR, 7200) };
    Courriel c = { "a@x", "traite", CAT_EXAMEN, 0.9f, b.t0, 0, NULL, NULL, NULL, 0, evts, 1, NULL, NULL, 0 };
    int64_t id = ajouter(&b, &c);
    int64_t id_evt = id_evenement(&b, id, "ds");
    char chemin[64];
    snprintf(chemin, sizeof chemin, "/api/evenement/%lld/supprimer", (long long)id_evt);
    Reponse r = appeler(&b, "POST", chemin, NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(vrai(r.json, "ok"));
    liberer(&r);
    r = appeler(&b, "GET", "/api/tableau", NULL);
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(champ(r.json, "a_faire")), 0);
    liberer(&r);
    snprintf(chemin, sizeof chemin, "/api/email/%lld", (long long)id);
    r = appeler(&b, "GET", chemin, NULL);
    const cJSON *ev = champ(r.json, "evenements");
    VERIFIER(cJSON_GetArraySize(ev) == 1 && vrai(cJSON_GetArrayItem(ev, 0), "annule"));
    liberer(&r);

    verifier_erreur(&b, "POST", "/api/evenement/999/supprimer", NULL, 404);
    verifier_erreur(&b, "POST", "/api/evenement/abc/supprimer", NULL, 400);
    /* Phase 5 : POST /api/evenement/<id> modifie l'événement ; sans corps : 400. */
    verifier_erreur(&b, "POST", "/api/evenement/1", NULL, 400);
    verifier_erreur(&b, "POST", "/api/evenement/1/annuler", NULL, 404);
    verifier_erreur(&b, "GET", "/api/evenement/1/supprimer", NULL, 405);
    banc_fermer(&b);
}

/* Revue p3-core : l'événement d'un e-mail SUSPECT est retenu ("annule" et "retenu" vrais) et
 * hors de « À faire » ; le reclasser EXAMEN le rend actif. */
static void test_api_evenements_retenus(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_evt_retenus");
    EnregistrementEvenement evts[1] = { evt("ds", "DS Signal", EVT_EXAMEN, b.t0 + JOUR, 7200) };
    Courriel c = { "a@x", "a_verifier", CAT_SUSPECT, 1.0f, b.t0, 1, NULL, NULL, NULL, 0, evts, 1, NULL, NULL, 0 };
    int64_t id = ajouter(&b, &c);
    Reponse r = appeler(&b, "GET", "/api/tableau", NULL);
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(champ(r.json, "a_faire")), 0);
    liberer(&r);
    char chemin[64];
    snprintf(chemin, sizeof chemin, "/api/email/%lld", (long long)id);
    r = appeler(&b, "GET", chemin, NULL);
    const cJSON *ev = champ(r.json, "evenements");
    VERIFIER(cJSON_GetArraySize(ev) == 1);
    if (cJSON_GetArraySize(ev) == 1) {
        VERIFIER(vrai(cJSON_GetArrayItem(ev, 0), "annule"));
        VERIFIER(vrai(cJSON_GetArrayItem(ev, 0), "retenu"));
    }
    liberer(&r);

    snprintf(chemin, sizeof chemin, "/api/email/%lld/categorie", (long long)id);
    r = appeler(&b, "POST", chemin, "{\"categorie\":\"EXAMEN\"}");
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    liberer(&r);
    r = appeler(&b, "GET", "/api/tableau", NULL);
    const cJSON *af = champ(r.json, "a_faire");
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(af), 1);
    if (cJSON_GetArraySize(af) == 1) {
        VERIFIER(faux(cJSON_GetArrayItem(af, 0), "annule"));
        VERIFIER(faux(cJSON_GetArrayItem(af, 0), "retenu"));
    }
    liberer(&r);
    banc_fermer(&b);
}

static void test_api_visite(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_visite");
    Reponse r = appeler(&b, "POST", "/api/visite", NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(vrai(r.json, "ok"));
    VERIFIER_EGAL_TEXTE(texte(r.json, "derniere_visite"), "2026-12-03T09:00:00+01:00");
    liberer(&r);
    Arene *a = arene_creer(0);
    char *v = NULL;
    VERIFIER_EGAL_ENTIER(stockage_lire_reglage(b.s, "derniere_visite", a, &v), SM_OK);
    char attendu[32];
    snprintf(attendu, sizeof attendu, "%lld", (long long)b.t0);
    VERIFIER(v != NULL && strcmp(v, attendu) == 0);
    arene_liberer(a);
    r = appeler(&b, "GET", "/api/tableau", NULL);
    VERIFIER_EGAL_TEXTE(texte(r.json, "derniere_visite"), "2026-12-03T09:00:00+01:00");
    liberer(&r);
    verifier_erreur(&b, "GET", "/api/visite", NULL, 405);
    banc_fermer(&b);
}

/* Erreurs communes : chemin inconnu, méthode, taille du corps, base indisponible, arguments. */
static void test_api_erreurs(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_erreurs");
    verifier_erreur(&b, "GET", "/api/inconnu", NULL, 404);
    verifier_erreur(&b, "GET", "/api/", NULL, 404);
    verifier_erreur(&b, "GET", "/api", NULL, 404);
    verifier_erreur(&b, "GET", "/api/tableau/", NULL, 404);
    verifier_erreur(&b, "GET", "/api//tableau", NULL, 404);
    verifier_erreur(&b, "GET", "/api/TABLEAU", NULL, 404);
    verifier_erreur(&b, "GET", "/index.html", NULL, 404);
    verifier_erreur(&b, "PUT", "/api/tableau", NULL, 405);
    verifier_erreur(&b, "DELETE", "/api/email/1", NULL, 405);
    /* La requête est ignorée pour le routage. */
    Reponse r = appeler(&b, "GET", "/api/tableau?x=1", NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    liberer(&r);

    /* 4 Kio exactement : accepté ; un octet de plus : 413. */
    char *gros = malloc(API_MAX_CORPS + 2);
    memset(gros, ' ', API_MAX_CORPS + 1);
    memcpy(gros, "{}", 2);
    r = appeler_n(&b, "POST", "/api/visite", gros, API_MAX_CORPS);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    liberer(&r);
    r = appeler_n(&b, "POST", "/api/visite", gros, API_MAX_CORPS + 1);
    VERIFIER_EGAL_ENTIER(r.statut, 413);
    VERIFIER(cJSON_IsString(champ(r.json, "erreur")));
    liberer(&r);
    r = appeler_n(&b, "POST", "/api/email/1/categorie", gros, API_MAX_CORPS + 1);
    VERIFIER_EGAL_ENTIER(r.statut, 413);
    liberer(&r);
    free(gros);

    /* JSON très imbriqué (4 Kio de crochets) : 400, sans plantage. */
    char imbrique[API_MAX_CORPS + 1];
    memset(imbrique, '[', sizeof imbrique - 1);
    imbrique[sizeof imbrique - 1] = '\0';
    Courriel c = { "a@x", "a_verifier", CAT_COURS, 0.4f, b.t0, 0, NULL, NULL, NULL, 0, NULL, 0, NULL, NULL, 0 };
    int64_t id = ajouter(&b, &c);
    char chemin[64];
    snprintf(chemin, sizeof chemin, "/api/email/%lld/categorie", (long long)id);
    verifier_erreur(&b, "POST", chemin, imbrique, 400);

    /* Base occupée par un autre processus (écriture impossible) : 500 avec un message. */
    stockage_definir_delai_attente(b.s, 50);
    sqlite3 *autre = mt_bd_verrouiller(b.bd);
    VERIFIER(autre != NULL);
    verifier_erreur(&b, "POST", "/api/visite", NULL, 500);
    verifier_erreur(&b, "POST", chemin, "{\"categorie\":\"EXAMEN\"}", 500);
    mt_bd_liberer(autre);

    /* Arguments manquants. */
    Chaine ch;
    chaine_init(&ch);
    int statut = 200;
    EntetesReponse en = { NULL, NULL };
    VERIFIER_EGAL_ENTIER(api_gerer(NULL, "GET", "/api/tableau", "", 0, &ch, &statut, &en), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(api_gerer(&b.ctx, NULL, "/api/tableau", "", 0, &ch, &statut, &en), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(api_gerer(&b.ctx, "GET", NULL, "", 0, &ch, &statut, &en), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(api_gerer(&b.ctx, "GET", "/api/tableau", "", 0, NULL, &statut, &en), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(api_gerer(&b.ctx, "GET", "/api/tableau", "", 0, &ch, NULL, &en), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(api_gerer(&b.ctx, "GET", "/api/tableau", "", 0, &ch, &statut, NULL), SM_ERR_ARGUMENT);
    chaine_liberer(&ch);
    banc_fermer(&b);
}

/* ---- Phase 5 ---- */

/* Erreur 400 avec le champ en cause. */
static void verifier_champ(BancApi *b, const char *methode, const char *chemin, const char *corps,
                           const char *champ_attendu)
{
    Reponse r = appeler(b, methode, chemin, corps);
    if (r.statut != 400 || strcmp(texte(r.json, "champ"), champ_attendu) != 0)
        printf("    %s %s %s -> %d %s\n", methode, chemin, corps != NULL ? corps : "", r.statut, r.texte);
    VERIFIER_EGAL_ENTIER(r.statut, 400);
    VERIFIER_EGAL_TEXTE(texte(r.json, "champ"), champ_attendu);
    VERIFIER(texte(r.json, "erreur")[0] != '\0');
    liberer(&r);
}

/* Minuit à Tunis du jour (année, mois, jour). */
static int64_t minuit_tunis(int annee, int mois, int jour)
{
    return temps_jours_depuis_epoque(annee, mois, jour) * JOUR - 3600;
}

/* GET /api/evenements : chevauchement de [debut, fin) en jours de Tunis, annulés et retenus
 * compris ; plage de 62 jours au plus. */
static void test_api_evenements_plage(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_evenements_plage");
    int64_t d3 = minuit_tunis(2026, 12, 3);
    EnregistrementEvenement evts[4] = {
        evt("a", "DS", EVT_EXAMEN, d3 + 9 * 3600, 7200),
        evt("veille", "Veille", EVT_AUTRE, d3 - 3600, 3600),            /* finit à minuit : hors plage */
        evt("chevauche", "Nuit", EVT_AUTRE, d3 - 3600, 7200),
        evt("apres", "Apr\xC3\xA8s", EVT_DEVOIR, minuit_tunis(2026, 12, 10), 0),
    };
    Courriel c = { "a@x", "traite", CAT_EXAMEN, 0.9f, b.t0, 0, NULL, NULL, NULL, 0, evts, 4, NULL, NULL, 0 };
    int64_t id = ajouter(&b, &c);
    VERIFIER_EGAL_ENTIER(stockage_supprimer_evenement(b.s, id_evenement(&b, id, "a")), SM_OK);
    Reponse r = appeler(&b, "GET", "/api/evenements?debut=2026-12-03&fin=2026-12-10", NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    const cJSON *l = champ(r.json, "evenements");
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(l), 2);
    if (cJSON_GetArraySize(l) == 2) {
        VERIFIER_EGAL_TEXTE(texte(cJSON_GetArrayItem(l, 0), "titre"), "Nuit");
        const cJSON *ds = cJSON_GetArrayItem(l, 1);
        VERIFIER_EGAL_TEXTE(texte(ds, "titre"), "DS");
        VERIFIER(vrai(ds, "annule"));
        VERIFIER(faux(ds, "retenu"));
        VERIFIER_EGAL_TEXTE(texte(ds, "debut"), "2026-12-03T09:00:00+01:00");
        VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(ds), 12);   /* les champs du contrat, rien de plus */
    }
    liberer(&r);
    r = appeler(&b, "GET", "/api/evenements?debut=2026-12-10&fin=2026-12-11", NULL);
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(champ(r.json, "evenements")), 1);
    liberer(&r);
    r = appeler(&b, "GET", "/api/evenements?debut=2026-12-01&fin=2027-02-01", NULL);   /* 62 jours */
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    liberer(&r);
    verifier_champ(&b, "GET", "/api/evenements?debut=2026-12-01&fin=2027-02-02", NULL, "fin");
    verifier_champ(&b, "GET", "/api/evenements?debut=2026-12-03&fin=2026-12-03", NULL, "fin");
    verifier_champ(&b, "GET", "/api/evenements?debut=2026-12-04&fin=2026-12-03", NULL, "fin");
    verifier_champ(&b, "GET", "/api/evenements?fin=2026-12-03", NULL, "debut");
    verifier_champ(&b, "GET", "/api/evenements?debut=2026-12-03", NULL, "fin");
    verifier_champ(&b, "GET", "/api/evenements?debut=2026-02-30&fin=2026-03-03", NULL, "debut");
    verifier_champ(&b, "GET", "/api/evenements?debut=03/12/2026&fin=2026-12-10", NULL, "debut");
    verifier_champ(&b, "GET", "/api/evenements?debut=2026-12-03&fin=%FF", NULL, "fin");
    verifier_erreur(&b, "POST", "/api/evenements?debut=2026-12-03&fin=2026-12-10", NULL, 405);
    banc_fermer(&b);
}

/* POST /api/evenement/<id> : modification partielle validée ; source « utilisateur », priorité
 * recalculée ; une mise à jour ultérieure de l'invitation ne la remplace pas. */
static void test_api_evenement_modifier(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_evenement_modifier");
    EnregistrementEvenement evts[1] = { evt("ds", "DS Signal", EVT_EXAMEN, b.t0 + 20 * JOUR, 7200) };
    evts[0].lieu = "Amphi A";
    Courriel c = { "a@x", "traite", CAT_EXAMEN, 0.9f, b.t0, 0, NULL, NULL, NULL, 0, evts, 1, NULL, NULL, 0 };
    int64_t id = ajouter(&b, &c);
    int64_t id_evt = id_evenement(&b, id, "ds");
    char chemin[64];
    snprintf(chemin, sizeof chemin, "/api/evenement/%lld", (long long)id_evt);

    Reponse r = appeler(&b, "POST", chemin, "{\"titre\":\"DS de traitement du signal\"}");
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(vrai(r.json, "ok"));
    const cJSON *e = champ(r.json, "evenement");
    VERIFIER_EGAL_TEXTE(texte(e, "titre"), "DS de traitement du signal");
    VERIFIER_EGAL_TEXTE(texte(e, "lieu"), "Amphi A");
    VERIFIER_EGAL_TEXTE(texte(e, "source"), "utilisateur");
    VERIFIER_EGAL_TEXTE(texte(e, "priorite"), "basse");   /* dans 20 jours */
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(e), 12);
    liberer(&r);

    r = appeler(&b, "POST", chemin, "{\"debut\":\"2026-12-04T10:00:00+01:00\",\"fin\":\"2026-12-04T12:00\","
                                    "\"lieu\":null}");
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    e = champ(r.json, "evenement");
    VERIFIER_EGAL_TEXTE(texte(e, "debut"), "2026-12-04T10:00:00+01:00");
    VERIFIER_EGAL_TEXTE(texte(e, "fin"), "2026-12-04T12:00:00+01:00");
    VERIFIER(est_null(e, "lieu"));
    VERIFIER(faux(e, "journee"));
    VERIFIER_EGAL_TEXTE(texte(e, "priorite"), "haute");   /* recalculée : demain */
    liberer(&r);

    /* Journée entière : minuit à Tunis ; fin null : sans fin. */
    r = appeler(&b, "POST", chemin, "{\"debut\":\"2026-12-05\",\"fin\":null,\"journee\":true}");
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    e = champ(r.json, "evenement");
    VERIFIER(vrai(e, "journee"));
    VERIFIER_EGAL_TEXTE(texte(e, "debut"), "2026-12-05T00:00:00+01:00");
    VERIFIER(est_null(e, "fin"));
    liberer(&r);

    /* La mise à jour de l'invitation (même UID, même expéditeur) ne remplace pas la correction. */
    EnregistrementEvenement maj[1] = { evt("ds", "DS (report)", EVT_EXAMEN, b.t0 + 30 * JOUR, 7200) };
    maj[0].sequence = 3;
    Courriel c2 = { "b@x", "traite", CAT_EXAMEN, 0.9f, b.t0, 0, NULL, NULL, NULL, 0, maj, 1, NULL, NULL, 0 };
    int64_t id2 = ajouter(&b, &c2);
    snprintf(chemin, sizeof chemin, "/api/email/%lld", (long long)id2);
    r = appeler(&b, "GET", chemin, NULL);
    VERIFIER(vrai(cJSON_GetArrayItem(champ(r.json, "evenements"), 0), "annule"));
    liberer(&r);
    snprintf(chemin, sizeof chemin, "/api/evenement/%lld", (long long)id_evt);

    /* Erreurs : 400 avec le champ. */
    char long_titre[400];
    strcpy(long_titre, "{\"titre\":\"");
    for (int i = 0; i < 161; i++)
        strcat(long_titre, "\xC3\xA9");
    strcat(long_titre, "\"}");
    verifier_champ(&b, "POST", chemin, long_titre, "titre");
    verifier_champ(&b, "POST", chemin, "{\"titre\":\"\"}", "titre");
    verifier_champ(&b, "POST", chemin, "{\"titre\":\"a\\u0007b\"}", "titre");
    verifier_champ(&b, "POST", chemin, "{\"titre\":\"a\\nb\"}", "titre");
    verifier_champ(&b, "POST", chemin, "{\"titre\":12}", "titre");
    verifier_champ(&b, "POST", chemin, "{\"titre\":null}", "titre");
    verifier_champ(&b, "POST", chemin, "{\"lieu\":\"\\u202Eexe\"}", "lieu");
    verifier_champ(&b, "POST", chemin, "{\"lieu\":3}", "lieu");
    verifier_champ(&b, "POST", chemin, "{\"debut\":\"2026-02-30T10:00\"}", "debut");
    verifier_champ(&b, "POST", chemin, "{\"debut\":\"demain\"}", "debut");
    verifier_champ(&b, "POST", chemin, "{\"debut\":null}", "debut");
    verifier_champ(&b, "POST", chemin, "{\"debut\":\"2028-01-10T10:00\"}", "debut");   /* plus d'un an */
    verifier_champ(&b, "POST", chemin, "{\"debut\":\"2024-12-01T10:00\"}", "debut");
    verifier_champ(&b, "POST", chemin, "{\"debut\":\"2026-12-10T10:00\",\"fin\":\"2026-12-10T09:00\"}", "fin");
    verifier_champ(&b, "POST", chemin, "{\"debut\":\"2026-12-10T10:00\",\"fin\":\"2026-12-10T10:00\"}", "fin");
    verifier_champ(&b, "POST", chemin, "{\"fin\":\"2028-01-10T10:00\"}", "fin");
    verifier_champ(&b, "POST", chemin, "{\"journee\":1}", "journee");
    verifier_champ(&b, "POST", chemin, "{\"type\":\"examen\"}", "type");   /* champ inconnu */
    verifier_erreur(&b, "POST", chemin, "[1]", 400);
    verifier_erreur(&b, "POST", chemin, "{\"titre\":\"x\"} x", 400);
    verifier_erreur(&b, "POST", "/api/evenement/999", "{\"titre\":\"x\"}", 404);
    verifier_erreur(&b, "POST", "/api/evenement/0", "{\"titre\":\"x\"}", 400);
    verifier_erreur(&b, "GET", chemin, NULL, 405);
    /* Rien n'a changé depuis la dernière modification réussie. */
    FicheEvenement *f = NULL;
    Arene *a = arene_creer(0);
    VERIFIER_EGAL_ENTIER(stockage_obtenir_evenement(b.s, id_evt, a, &f), SM_OK);
    if (f != NULL) {
        VERIFIER_EGAL_TEXTE(f->titre, "DS de traitement du signal");
        VERIFIER_EGAL_ENTIER(f->journee, 1);
    }
    arene_liberer(a);
    banc_fermer(&b);
}

/* GET /api/calendrier.ics : text/calendar en pièce jointe, événements actifs seulement. */
static void test_api_calendrier_ics(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_calendrier");
    EnregistrementEvenement evts[2] = { evt("ds", "DS Signal", EVT_EXAMEN, b.t0 + JOUR, 7200),
                                        evt("vieux", "Annul\xC3\xA9", EVT_AUTRE, b.t0 + JOUR, 0) };
    Courriel c = { "a@x", "traite", CAT_EXAMEN, 0.9f, b.t0, 0, NULL, NULL, NULL, 0, evts, 2, NULL, NULL, 0 };
    int64_t id = ajouter(&b, &c);
    int64_t id_ds = id_evenement(&b, id, "ds"), id_vieux = id_evenement(&b, id, "vieux");
    VERIFIER_EGAL_ENTIER(stockage_supprimer_evenement(b.s, id_vieux), SM_OK);
    Reponse r = appeler(&b, "GET", "/api/calendrier.ics", NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(r.entetes.type != NULL && strcmp(r.entetes.type, "text/calendar; charset=utf-8") == 0);
    VERIFIER(r.entetes.fichier != NULL && strcmp(r.entetes.fichier, "supmail.ics") == 0);
    VERIFIER(strncmp(r.texte, "BEGIN:VCALENDAR\r\n", 17) == 0);
    char uid[64];
    snprintf(uid, sizeof uid, "\r\nUID:%lld@supmail.local\r\n", (long long)id_ds);
    VERIFIER(strstr(r.texte, uid) != NULL);
    snprintf(uid, sizeof uid, "\r\nUID:%lld@supmail.local\r\n", (long long)id_vieux);
    VERIFIER(strstr(r.texte, uid) == NULL);
    VERIFIER(strstr(r.texte, "TRIGGER:-P1D") != NULL);
    liberer(&r);
    verifier_erreur(&b, "POST", "/api/calendrier.ics", NULL, 405);
    banc_fermer(&b);
}

/* GET /api/resume : e-mails reçus ce jour-là (Tunis) par catégorie, échéances des 7 jours. */
static void test_api_resume(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_resume");
    int64_t d3 = minuit_tunis(2026, 12, 3);
    EnregistrementEvenement evts[4] = {
        evt("tp", "Rendu TP", EVT_DEVOIR, d3 + 5 * JOUR, 0),
        evt("ds", "DS", EVT_EXAMEN, d3 + 2 * JOUR, 7200),
        evt("loin", "Final", EVT_EXAMEN, d3 + 7 * JOUR, 7200),          /* hors des 7 jours */
        evt("atelier", "Atelier", EVT_ATELIER, d3 + JOUR, 3600),       /* ni examen ni devoir */
    };
    Courriel c1 = { "a@x", "traite", CAT_COURS, 0.9f, d3 + 60, 0, NULL, NULL, NULL, 0, evts, 4, NULL, NULL, 0 };
    Courriel c2 = { "b@x", "traite", CAT_COURS, 0.9f, d3 + JOUR - 1, 0, NULL, NULL, NULL, 0, NULL, 0, NULL, NULL, 0 };
    Courriel c3 = { "c@x", "traite", CAT_CLUB, 0.9f, d3 - 1, 0, NULL, NULL, NULL, 0, NULL, 0, NULL, NULL, 0 };
    Courriel c4 = { "d@x", "traite", -1, 0, d3 + 3600, 0, NULL, NULL, NULL, 0, NULL, 0, NULL, NULL, 0 };
    ajouter(&b, &c1);
    ajouter(&b, &c2);
    ajouter(&b, &c3);
    ajouter(&b, &c4);
    Reponse r = appeler(&b, "GET", "/api/resume?jour=2026-12-03", NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER_EGAL_TEXTE(texte(r.json, "jour"), "2026-12-03");
    VERIFIER(nombre(r.json, "total") == 3);
    const cJSON *n = champ(r.json, "nouveautes");
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(n), 11);
    VERIFIER(nombre(n, "COURS") == 2);
    VERIFIER(nombre(n, "CLUB") == 0);
    VERIFIER(nombre(n, "INCONNU") == 1);
    const cJSON *e = champ(r.json, "echeances");
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(e), 2);
    if (cJSON_GetArraySize(e) == 2) {
        VERIFIER_EGAL_TEXTE(texte(cJSON_GetArrayItem(e, 0), "titre"), "DS");         /* haute */
        VERIFIER_EGAL_TEXTE(texte(cJSON_GetArrayItem(e, 1), "titre"), "Rendu TP");   /* normale */
    }
    liberer(&r);
    /* Sans jour : aujourd'hui à Tunis (t0 = 2026-12-03 09:00 à Tunis). */
    r = appeler(&b, "GET", "/api/resume", NULL);
    VERIFIER_EGAL_TEXTE(texte(r.json, "jour"), "2026-12-03");
    VERIFIER(nombre(r.json, "total") == 3);
    liberer(&r);
    r = appeler(&b, "GET", "/api/resume?jour=2026-12-02", NULL);
    VERIFIER(nombre(r.json, "total") == 1);
    VERIFIER(nombre(champ(r.json, "nouveautes"), "CLUB") == 1);
    liberer(&r);
    verifier_champ(&b, "GET", "/api/resume?jour=2026-13-01", NULL, "jour");
    verifier_champ(&b, "GET", "/api/resume?jour=hier", NULL, "jour");
    verifier_erreur(&b, "POST", "/api/resume", NULL, 405);

    /* Revue p5-serveur (R7) : un examen sur toute la journée d'aujourd'hui, sans fin enregistrée
     * (extrait du texte), reste une échéance « haute » jusqu'à minuit, dans le résumé comme dans
     * « à faire » du tableau. */
    EnregistrementEvenement jour = evt("jour", "Examen du jour", EVT_EXAMEN, d3, 0);
    jour.journee = 1;
    Courriel c5 = { "e@x", "traite", CAT_EXAMEN, 0.9f, d3 - JOUR, 0, NULL, NULL, NULL, 0, &jour, 1, NULL, NULL, 0 };
    ajouter(&b, &c5);
    r = appeler(&b, "GET", "/api/resume", NULL);
    e = champ(r.json, "echeances");
    const cJSON *trouve = NULL;
    for (int i = 0; i < cJSON_GetArraySize(e); i++)
        if (strcmp(texte(cJSON_GetArrayItem(e, i), "titre"), "Examen du jour") == 0)
            trouve = cJSON_GetArrayItem(e, i);
    VERIFIER(trouve != NULL);
    if (trouve != NULL)
        VERIFIER_EGAL_TEXTE(texte(trouve, "priorite"), "haute");
    liberer(&r);
    r = appeler(&b, "GET", "/api/tableau", NULL);
    e = champ(r.json, "a_faire");
    trouve = NULL;
    for (int i = 0; i < cJSON_GetArraySize(e); i++)
        if (strcmp(texte(cJSON_GetArrayItem(e, i), "titre"), "Examen du jour") == 0)
            trouve = cJSON_GetArrayItem(e, i);
    VERIFIER(trouve != NULL);
    if (trouve != NULL)
        VERIFIER_EGAL_TEXTE(texte(trouve, "priorite"), "haute");
    liberer(&r);
    /* Le lendemain, il est passé. */
    b.ctx.maintenant = b.t0 + JOUR;
    r = appeler(&b, "GET", "/api/resume", NULL);
    e = champ(r.json, "echeances");
    for (int i = 0; i < cJSON_GetArraySize(e); i++)
        VERIFIER(strcmp(texte(cJSON_GetArrayItem(e, i), "titre"), "Examen du jour") != 0);
    liberer(&r);
    banc_fermer(&b);
}

/* F16 par l'API : trois corrections identiques font une proposition dans le tableau ; refusée,
 * elle n'y revient pas ; le tableau porte aussi le résumé du jour. */
static void test_api_tableau_propositions(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_propositions");
    for (int i = 0; i < 3; i++) {
        char mid[8], chemin[64];
        snprintf(mid, sizeof mid, "m%d", i);
        Courriel c = { mid, "a_verifier", CAT_COURS, 0.4f, b.t0 - i, 0, NULL, NULL, NULL, 0, NULL, 0, NULL, NULL, 0 };
        int64_t id = ajouter(&b, &c);
        snprintf(chemin, sizeof chemin, "/api/email/%lld/categorie", (long long)id);
        Reponse r = appeler(&b, "POST", chemin, "{\"categorie\":\"CLUB\"}");
        VERIFIER_EGAL_ENTIER(r.statut, 200);
        liberer(&r);
    }
    Reponse r = appeler(&b, "GET", "/api/tableau", NULL);
    const cJSON *p = champ(r.json, "regles_proposees");
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(p), 1);
    int64_t id_regle = 0;
    if (cJSON_GetArraySize(p) == 1) {
        const cJSON *x = cJSON_GetArrayItem(p, 0);
        id_regle = (int64_t)nombre(x, "id");
        VERIFIER_EGAL_TEXTE(texte(x, "champ"), "expediteur");
        VERIFIER_EGAL_TEXTE(texte(x, "valeur"), "scolarite@supcom.tn");
        VERIFIER_EGAL_TEXTE(texte(x, "categorie"), "CLUB");
        VERIFIER_EGAL_TEXTE(texte(x, "origine"), "apprise");
        VERIFIER(faux(x, "active"));
        VERIFIER(nombre(x, "corrections") == 3);
        VERIFIER(nombre(x, "utilisations") == 0);
    }
    const cJSON *res = champ(r.json, "resume");
    VERIFIER_EGAL_TEXTE(texte(res, "jour"), "2026-12-03");
    VERIFIER(nombre(res, "total") == 3);
    VERIFIER(cJSON_IsArray(champ(res, "echeances")));
    liberer(&r);
    /* La proposition n'est pas dans la liste des règles. */
    r = appeler(&b, "GET", "/api/regles", NULL);
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(champ(r.json, "regles")), 8);
    liberer(&r);
    char chemin[64];
    snprintf(chemin, sizeof chemin, "/api/regle/%lld/refuser", (long long)id_regle);
    r = appeler(&b, "POST", chemin, NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(vrai(r.json, "ok"));
    liberer(&r);
    verifier_erreur(&b, "POST", chemin, NULL, 404);
    r = appeler(&b, "GET", "/api/tableau", NULL);
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(champ(r.json, "regles_proposees")), 0);
    liberer(&r);
    banc_fermer(&b);
}

/* Règles : liste, ajout validé (doublon : 409), modification, activation, suppression. */
static void test_api_regles(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_regles");
    Reponse r = appeler(&b, "GET", "/api/regles", NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    const cJSON *l = champ(r.json, "regles");
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(l), 8);
    const cJSON *dom = cJSON_GetArrayItem(l, 1);
    VERIFIER_EGAL_TEXTE(texte(dom, "champ"), "domaine");
    VERIFIER(est_null(dom, "categorie"));
    VERIFIER_EGAL_TEXTE(texte(dom, "origine"), "defaut");
    VERIFIER(vrai(dom, "active"));
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(dom), 7);
    liberer(&r);

    r = appeler(&b, "POST", "/api/regles", "{\"champ\":\"expediteur\",\"valeur\":\"BDE@SupCom.tn\",\"categorie\":\"CLUB\"}");
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(vrai(r.json, "ok"));
    const cJSON *x = champ(r.json, "regle");
    int64_t id = (int64_t)nombre(x, "id");
    VERIFIER_EGAL_TEXTE(texte(x, "valeur"), "bde@supcom.tn");
    VERIFIER_EGAL_TEXTE(texte(x, "origine"), "manuelle");
    VERIFIER(vrai(x, "active"));
    VERIFIER(nombre(x, "utilisations") == 0);
    liberer(&r);
    r = appeler(&b, "POST", "/api/regles", "{\"champ\":\"expediteur\",\"valeur\":\"bde@supcom.tn\",\"categorie\":\"CLUB\"}");
    VERIFIER_EGAL_ENTIER(r.statut, 409);
    VERIFIER(texte(r.json, "erreur")[0] != '\0');
    liberer(&r);
    r = appeler(&b, "POST", "/api/regles", "{\"champ\":\"domaine\",\"valeur\":\"Ieee.org\",\"categorie\":null}");
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER_EGAL_TEXTE(texte(champ(r.json, "regle"), "valeur"), "ieee.org");
    VERIFIER(est_null(champ(r.json, "regle"), "categorie"));
    liberer(&r);
    r = appeler(&b, "POST", "/api/regles", "{\"champ\":\"mot_cle\",\"valeur\":\"Hackathon \xC3\xA9t\xC3\xA9\",\"categorie\":\"EVENEMENT\"}");
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    liberer(&r);

    const char *R = "/api/regles";
    verifier_champ(&b, "POST", R, "{\"champ\":\"objet\",\"valeur\":\"x\",\"categorie\":\"CLUB\"}", "champ");
    verifier_champ(&b, "POST", R, "{\"valeur\":\"x\",\"categorie\":\"CLUB\"}", "champ");
    verifier_champ(&b, "POST", R, "{\"champ\":\"expediteur\",\"valeur\":\"pas une adresse\",\"categorie\":\"CLUB\"}", "valeur");
    verifier_champ(&b, "POST", R, "{\"champ\":\"expediteur\",\"valeur\":\"a@@b.tn\",\"categorie\":\"CLUB\"}", "valeur");
    verifier_champ(&b, "POST", R, "{\"champ\":\"expediteur\",\"valeur\":\"@b.tn\",\"categorie\":\"CLUB\"}", "valeur");
    verifier_champ(&b, "POST", R, "{\"champ\":\"domaine\",\"valeur\":\"sans_point\",\"categorie\":\"CLUB\"}", "valeur");
    verifier_champ(&b, "POST", R, "{\"champ\":\"domaine\",\"valeur\":\"a..tn\",\"categorie\":\"CLUB\"}", "valeur");
    verifier_champ(&b, "POST", R, "{\"champ\":\"domaine\",\"valeur\":\".tn\",\"categorie\":\"CLUB\"}", "valeur");
    verifier_champ(&b, "POST", R, "{\"champ\":\"mot_cle\",\"valeur\":\"x\",\"categorie\":\"CLUB\"}", "valeur");
    verifier_champ(&b, "POST", R, "{\"champ\":\"mot_cle\",\"valeur\":\"   \",\"categorie\":\"CLUB\"}", "valeur");
    verifier_champ(&b, "POST", R, "{\"champ\":\"mot_cle\",\"valeur\":\"a\\u0000b\",\"categorie\":\"CLUB\"}", "valeur");
    verifier_champ(&b, "POST", R, "{\"champ\":\"mot_cle\",\"valeur\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"categorie\":\"CLUB\"}", "valeur");
    verifier_champ(&b, "POST", R, "{\"champ\":\"mot_cle\",\"valeur\":7,\"categorie\":\"CLUB\"}", "valeur");
    verifier_champ(&b, "POST", R, "{\"champ\":\"mot_cle\",\"valeur\":\"robot\",\"categorie\":null}", "categorie");
    verifier_champ(&b, "POST", R, "{\"champ\":\"mot_cle\",\"valeur\":\"robot\"}", "categorie");
    verifier_champ(&b, "POST", R, "{\"champ\":\"mot_cle\",\"valeur\":\"robot\",\"categorie\":\"INCONNU\"}", "categorie");
    verifier_champ(&b, "POST", R, "{\"champ\":\"mot_cle\",\"valeur\":\"robot\",\"categorie\":\"SUSPECT\"}", "categorie");
    verifier_champ(&b, "POST", R, "{\"champ\":\"mot_cle\",\"valeur\":\"robot\",\"categorie\":\"CLUB\",\"x\":1}", "x");
    verifier_erreur(&b, "POST", R, "", 400);

    /* Modification partielle. */
    char chemin[64];
    snprintf(chemin, sizeof chemin, "/api/regle/%lld", (long long)id);
    r = appeler(&b, "POST", chemin, "{\"active\":false}");
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(faux(champ(r.json, "regle"), "active"));
    liberer(&r);
    r = appeler(&b, "POST", chemin, "{\"valeur\":\"Club@SupCom.tn\",\"categorie\":\"EVENEMENT\",\"active\":true}");
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    x = champ(r.json, "regle");
    VERIFIER_EGAL_TEXTE(texte(x, "valeur"), "club@supcom.tn");
    VERIFIER_EGAL_TEXTE(texte(x, "categorie"), "EVENEMENT");
    VERIFIER(vrai(x, "active"));
    liberer(&r);
    r = appeler(&b, "POST", "/api/regle/1", "{\"valeur\":\"club@supcom.tn\",\"categorie\":\"EVENEMENT\"}");
    VERIFIER_EGAL_ENTIER(r.statut, 409);
    liberer(&r);
    verifier_champ(&b, "POST", chemin, "{\"valeur\":\"pas une adresse\"}", "valeur");
    verifier_champ(&b, "POST", chemin, "{\"categorie\":null}", "categorie");   /* pas un domaine */
    verifier_champ(&b, "POST", chemin, "{\"active\":\"oui\"}", "active");
    verifier_champ(&b, "POST", chemin, "{\"champ\":\"domaine\"}", "champ");
    r = appeler(&b, "POST", "/api/regle/2", "{\"categorie\":\"CLUB\"}");   /* domaine : catégorie permise */
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER_EGAL_TEXTE(texte(champ(r.json, "regle"), "origine"), "manuelle");
    liberer(&r);
    r = appeler(&b, "POST", "/api/regle/2", "{\"categorie\":null}");
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(est_null(champ(r.json, "regle"), "categorie"));
    liberer(&r);

    /* Activer, refuser (pas une proposition : 409), supprimer. */
    snprintf(chemin, sizeof chemin, "/api/regle/%lld/activer", (long long)id);
    r = appeler(&b, "POST", chemin, NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(vrai(champ(r.json, "regle"), "active"));
    liberer(&r);
    snprintf(chemin, sizeof chemin, "/api/regle/%lld/refuser", (long long)id);
    r = appeler(&b, "POST", chemin, NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 409);
    liberer(&r);
    snprintf(chemin, sizeof chemin, "/api/regle/%lld/supprimer", (long long)id);
    r = appeler(&b, "POST", chemin, NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(vrai(r.json, "ok"));
    liberer(&r);
    verifier_erreur(&b, "POST", chemin, NULL, 404);
    verifier_erreur(&b, "POST", "/api/regle/999/activer", NULL, 404);
    verifier_erreur(&b, "POST", "/api/regle/999", "{\"active\":true}", 404);
    verifier_erreur(&b, "POST", "/api/regle/abc/activer", NULL, 400);
    verifier_erreur(&b, "POST", "/api/regle/1/autre", NULL, 404);
    verifier_erreur(&b, "GET", "/api/regle/1", NULL, 405);
    verifier_erreur(&b, "GET", "/api/regle/1/activer", NULL, 405);
    banc_fermer(&b);
}

/* Lit le journal ; renvoie son texte (à libérer). */
static char *lire_journal(const char *chemin)
{
    unsigned char *o = NULL;
    size_t n = 0;
    if (pf_lire_fichier(chemin, 1 << 20, &o, &n) != SM_OK)
        return calloc(1, 1);
    char *t = malloc(n + 1);
    memcpy(t, o, n);
    t[n] = '\0';
    free(o);
    return t;
}

/* Réglages : lecture, bornes, écriture validée et atomique, ligne d'audit sans valeur. */
static void test_api_reglages(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_reglages");
    char *journal = pf_joindre(b.dossier, "supmail.log");
    journal_ouvrir(journal);
    Reponse r = appeler(&b, "GET", "/api/reglages", NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    const cJSON *g = champ(r.json, "reglages");
    VERIFIER(est_null(g, "dossier_depot"));
    VERIFIER(est_null(g, "modele_gguf"));
    VERIFIER(vrai(g, "ia_active"));
    VERIFIER_EGAL_TEXTE(texte(g, "ia_url"), "http://127.0.0.1:8081");
    VERIFIER(nombre(g, "taille_email_max_mo") == 25);
    VERIFIER(nombre(g, "taille_pj_max_mo") == 20);
    VERIFIER(nombre(g, "nb_pj_max") == 20);
    VERIFIER(nombre(g, "ratio_max") == 100);
    VERIFIER(nombre(g, "debit_max") == 50);
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(g), 9);
    const cJSON *lim = champ(r.json, "limites");
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(lim), 5);
    VERIFIER(nombre(champ(lim, "taille_email_max_mo"), "min") == 1);
    VERIFIER(nombre(champ(lim, "taille_email_max_mo"), "max") == 100);
    VERIFIER(nombre(champ(lim, "debit_max"), "max") == 200);
    const cJSON *red = champ(r.json, "redemarrage_requis");
    VERIFIER(cJSON_GetArraySize(red) == 1 && strcmp(cJSON_GetArrayItem(red, 0)->valuestring, "dossier_depot") == 0);
    liberer(&r);

    r = appeler(&b, "POST", "/api/reglages", "{\"ratio_max\":150,\"ia_active\":false,"
                                             "\"ia_url\":\"http://localhost:9000\","
                                             "\"dossier_depot\":\"C:\\\\Users\\\\secret\\\\depot\"}");
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(vrai(r.json, "ok"));
    g = champ(r.json, "reglages");
    VERIFIER(nombre(g, "ratio_max") == 150);
    VERIFIER(faux(g, "ia_active"));
    VERIFIER_EGAL_TEXTE(texte(g, "ia_url"), "http://localhost:9000");
    VERIFIER_EGAL_TEXTE(texte(g, "dossier_depot"), "C:\\Users\\secret\\depot");
    red = champ(r.json, "redemarrage_requis");
    VERIFIER(cJSON_GetArraySize(red) == 1 && strcmp(cJSON_GetArrayItem(red, 0)->valuestring, "dossier_depot") == 0);
    liberer(&r);
    /* Rien à redémarrer pour un seuil ; une valeur inchangée n'est pas journalisée. */
    r = appeler(&b, "POST", "/api/reglages", "{\"debit_max\":10,\"ratio_max\":150}");
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(champ(r.json, "redemarrage_requis")), 0);
    liberer(&r);
    r = appeler(&b, "POST", "/api/reglages", "{\"dossier_depot\":null}");
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(est_null(champ(r.json, "reglages"), "dossier_depot"));
    liberer(&r);
    char *v = NULL;
    Arene *a = arene_creer(0);
    VERIFIER_EGAL_ENTIER(stockage_lire_reglage(b.s, "ratio_max", a, &v), SM_OK);
    VERIFIER_EGAL_TEXTE(v, "150");
    VERIFIER_EGAL_ENTIER(stockage_lire_reglage(b.s, "ia_active", a, &v), SM_OK);
    VERIFIER_EGAL_TEXTE(v, "0");
    VERIFIER_EGAL_ENTIER(stockage_lire_reglage(b.s, "dossier_depot", a, &v), SM_ERR_INTROUVABLE);

    /* Erreurs : 400 avec le champ, et rien n'est écrit (même les clés valides de la requête). */
    const char *R = "/api/reglages";
    verifier_champ(&b, "POST", R, "{\"debit_max\":20,\"ratio_max\":401}", "ratio_max");
    verifier_champ(&b, "POST", R, "{\"debit_max\":20,\"ratio_max\":9}", "ratio_max");
    verifier_champ(&b, "POST", R, "{\"debit_max\":0}", "debit_max");
    verifier_champ(&b, "POST", R, "{\"nb_pj_max\":2.5}", "nb_pj_max");
    verifier_champ(&b, "POST", R, "{\"nb_pj_max\":\"3\"}", "nb_pj_max");
    verifier_champ(&b, "POST", R, "{\"taille_email_max_mo\":1e30}", "taille_email_max_mo");
    verifier_champ(&b, "POST", R, "{\"taille_pj_max_mo\":null}", "taille_pj_max_mo");
    verifier_champ(&b, "POST", R, "{\"ia_active\":1}", "ia_active");
    verifier_champ(&b, "POST", R, "{\"ia_url\":\"http://exemple.com:8081\"}", "ia_url");
    verifier_champ(&b, "POST", R, "{\"ia_url\":\"https://127.0.0.1:8081\"}", "ia_url");
    verifier_champ(&b, "POST", R, "{\"ia_url\":null}", "ia_url");
    verifier_champ(&b, "POST", R, "{\"dossier_depot\":\"depot\"}", "dossier_depot");
    verifier_champ(&b, "POST", R, "{\"dossier_depot\":\"C:\\\\a\\u0001b\"}", "dossier_depot");
    verifier_champ(&b, "POST", R, "{\"dossier_depot\":5}", "dossier_depot");
    verifier_champ(&b, "POST", R, "{\"modele_gguf\":\"C:\\\\modeles\\\\qwen.bin\"}", "modele_gguf");
    verifier_champ(&b, "POST", R, "{\"domaines_confiance\":\"x.tn\"}", "domaines_confiance");
    verifier_champ(&b, "POST", R, "{\"derniere_visite\":\"0\"}", "derniere_visite");
    verifier_erreur(&b, "POST", R, "[]", 400);
    VERIFIER_EGAL_ENTIER(stockage_lire_reglage(b.s, "debit_max", a, &v), SM_OK);
    VERIFIER_EGAL_TEXTE(v, "10");
    r = appeler(&b, "POST", R, "{\"modele_gguf\":\"/opt/modeles/qwen2.5-3b.gguf\"}");
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER_EGAL_TEXTE(texte(champ(r.json, "reglages"), "modele_gguf"), "/opt/modeles/qwen2.5-3b.gguf");
    liberer(&r);
    r = appeler(&b, "POST", R, "{}");
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    liberer(&r);
    arene_liberer(a);

    /* Journal : une ligne par clé changée, le nom seulement. */
    journal_fermer();
    char *t = lire_journal(journal);
    VERIFIER(strstr(t, "r\xC3\xA9glage modifi\xC3\xA9 : ratio_max") != NULL);
    VERIFIER(strstr(t, "r\xC3\xA9glage modifi\xC3\xA9 : dossier_depot") != NULL);
    VERIFIER(strstr(t, "r\xC3\xA9glage modifi\xC3\xA9 : modele_gguf") != NULL);
    VERIFIER(strstr(t, "secret") == NULL);
    VERIFIER(strstr(t, "qwen") == NULL);
    VERIFIER(strstr(t, "localhost:9000") == NULL);
    size_t ratio = 0;
    for (const char *p = t; (p = strstr(p, ": ratio_max")) != NULL; p++)
        ratio++;
    VERIFIER_EGAL_ENTIER(ratio, 1);
    free(t);
    free(journal);
    verifier_erreur(&b, "PUT", R, "{}", 405);
    banc_fermer(&b);
}

/* Revue p5-serveur : dossier_depot ne peut pas être un dossier de SupMail (données, traites,
 * quarantaine, journal, tmp) quand l'API connaît le dossier de données. */
static void test_api_reglages_depot_supmail(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_depot_supmail");
    char *donnees = mt_dossier_temp_absolu("api_depot_supmail_donnees");
    VERIFIER_EGAL_ENTIER(intake_preparer_dossiers(donnees), SM_OK);
    b.ctx.dossier_donnees = donnees;
    static const char *const INTERDITS[] = { "", "traites", "quarantaine", "journal", "tmp", "traites/x" };
    for (size_t i = 0; i < sizeof INTERDITS / sizeof INTERDITS[0]; i++) {
        char *d = pf_joindre(donnees, INTERDITS[i]);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "dossier_depot", d);
        char *corps = cJSON_PrintUnformatted(o);
        verifier_champ(&b, "POST", "/api/reglages", corps, "dossier_depot");
        free(corps);
        cJSON_Delete(o);
        free(d);
    }
    char *permis = pf_joindre(donnees, "depot outlook");
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "dossier_depot", permis);
    char *corps = cJSON_PrintUnformatted(o);
    Reponse r = appeler(&b, "POST", "/api/reglages", corps);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER_EGAL_TEXTE(texte(champ(r.json, "reglages"), "dossier_depot"), permis);
    liberer(&r);
    free(corps);
    cJSON_Delete(o);
    free(permis);
    free(donnees);
    banc_fermer(&b);
}

/* GET /api/alertes : journal des alertes, 50 par page, le plus récent d'abord. */
static void test_api_alertes(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_alertes");
    Alerte al[30];
    for (int i = 0; i < 30; i++) {
        al[i].couche = "pj";
        al[i].regle = "double_extension";
        al[i].gravite = "haute";
        al[i].detail = "piece";
    }
    Courriel c1 = { "a@x", "quarantaine", CAT_SUSPECT, 1.0f, b.t0, 1, NULL, NULL, al, 30, NULL, 0, NULL, NULL, 0 };
    int64_t id1 = ajouter(&b, &c1);
    const Alerte debit = { "porte", "debit", "moyenne", "limite atteinte" };
    VERIFIER_EGAL_ENTIER(stockage_ajouter_alerte(b.s, &debit), SM_OK);
    Courriel c2 = { "b@x", "a_verifier", CAT_COURS, 0.5f, b.t0, 0, NULL, NULL, al, 30, NULL, 0, NULL, NULL, 0 };
    int64_t id2 = ajouter(&b, &c2);
    Reponse r = appeler(&b, "GET", "/api/alertes", NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER(nombre(r.json, "page") == 1);
    VERIFIER(nombre(r.json, "pages") == 2);
    VERIFIER(nombre(r.json, "total") == 61);
    const cJSON *l = champ(r.json, "alertes");
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(l), 50);
    const cJSON *x = cJSON_GetArrayItem(l, 0);
    VERIFIER(nombre(x, "email_id") == (double)id2);
    VERIFIER_EGAL_TEXTE(texte(x, "objet"), "Convocation au DS");
    VERIFIER_EGAL_TEXTE(texte(x, "couche"), "pj");
    VERIFIER_EGAL_TEXTE(texte(x, "regle"), "double_extension");
    VERIFIER_EGAL_TEXTE(texte(x, "gravite"), "haute");
    VERIFIER_EGAL_TEXTE(texte(x, "detail"), "piece");
    VERIFIER(strlen(texte(x, "date")) == 25);
    VERIFIER(nombre(x, "id") > nombre(cJSON_GetArrayItem(l, 1), "id"));
    x = cJSON_GetArrayItem(l, 30);   /* après les 30 alertes du second e-mail : la limite de débit */
    VERIFIER(est_null(x, "email_id"));
    VERIFIER(est_null(x, "objet"));
    VERIFIER_EGAL_TEXTE(texte(x, "regle"), "debit");
    VERIFIER_EGAL_TEXTE(texte(x, "detail"), "limite atteinte");
    liberer(&r);
    r = appeler(&b, "GET", "/api/alertes?page=2", NULL);
    l = champ(r.json, "alertes");
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(l), 11);
    if (cJSON_GetArraySize(l) == 11) {
        VERIFIER(nombre(cJSON_GetArrayItem(l, 0), "email_id") == (double)id1);
        VERIFIER(nombre(cJSON_GetArrayItem(l, 10), "email_id") == (double)id1);
    }
    liberer(&r);
    r = appeler(&b, "GET", "/api/alertes?page=3", NULL);
    VERIFIER_EGAL_ENTIER(r.statut, 200);
    VERIFIER_EGAL_ENTIER(cJSON_GetArraySize(champ(r.json, "alertes")), 0);
    liberer(&r);
    verifier_erreur(&b, "GET", "/api/alertes?page=0", NULL, 400);
    verifier_erreur(&b, "GET", "/api/alertes?page=abc", NULL, 400);
    verifier_erreur(&b, "POST", "/api/alertes", NULL, 405);
    banc_fermer(&b);
}

/* Entrées hostiles : chemins et corps tirés au hasard (graine fixe), jamais de plantage, toujours
 * du JSON avec un statut connu. */
static void test_api_hasard(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_hasard");
    Courriel c = { "a@x", "a_verifier", CAT_COURS, 0.4f, b.t0, 0, NULL, NULL, NULL, 0, NULL, 0, NULL, NULL, 0 };
    ajouter(&b, &c);
    static const char *const BASES[] = { "/api/email/1/categorie", "/api/emails?page=", "/api/email/",
                                         "/api/evenement/", "/api/tableau", "/api/visite" };
    static const char ALPHABET[] = "0123456789/?&=%{}[]\":,azAZ_-.+ ";
    unsigned graine = 12345;
    for (int i = 0; i < 400; i++) {
        char chemin[96], corps[64];
        graine = graine * 1103515245u + 12345u;
        snprintf(chemin, sizeof chemin, "%s", BASES[(graine >> 16) % 6]);
        size_t lg = strlen(chemin);
        for (int k = 0; k < 12 && lg + 1 < sizeof chemin; k++) {
            graine = graine * 1103515245u + 12345u;
            chemin[lg++] = ALPHABET[(graine >> 16) % (sizeof ALPHABET - 1)];
        }
        chemin[lg] = '\0';
        size_t nc = 0;
        for (int k = 0; k < 40; k++) {
            graine = graine * 1103515245u + 12345u;
            corps[nc++] = ALPHABET[(graine >> 16) % (sizeof ALPHABET - 1)];
        }
        Reponse r = appeler_n(&b, (graine & 1) ? "POST" : "GET", chemin, corps, nc);
        VERIFIER(r.statut == 200 || r.statut == 400 || r.statut == 404 || r.statut == 405);
        liberer(&r);
    }
    banc_fermer(&b);
}

/* Entrées hostiles sur les routes de la phase 5 : chemins et corps JSON presque valides tirés au
 * hasard (graine fixe) ; jamais de plantage, toujours du JSON (ou le .ics) avec un statut connu. */
static void test_api_hasard_phase5(void)
{
    BancApi b;
    banc_ouvrir(&b, "api_hasard5");
    EnregistrementEvenement evts[1] = { evt("ds", "DS", EVT_EXAMEN, b.t0 + JOUR, 7200) };
    Courriel c = { "a@x", "a_verifier", CAT_COURS, 0.4f, b.t0, 0, NULL, NULL, NULL, 0, evts, 1, NULL, NULL, 0 };
    ajouter(&b, &c);
    static const char *const BASES[] = { "/api/evenement/1", "/api/evenements?debut=2026-12-0", "/api/resume?jour=",
                                         "/api/regle/", "/api/regles", "/api/reglages", "/api/alertes?page=",
                                         "/api/calendrier.ics" };
    static const char *const CORPS[] = { "{\"titre\":\"", "{\"debut\":\"2026-12-1", "{\"lieu\":", "{\"champ\":\"mot_cle\",\"valeur\":\"",
                                         "{\"valeur\":\"a@", "{\"ratio_max\":", "{\"dossier_depot\":\"C:\\\\", "{\"ia_url\":\"http://localhost:" };
    static const char ALPHABET[] = "0123456789/?&=%{}[]\":,azAZ_-.+ \\";
    const size_t NB_BASES = sizeof BASES / sizeof BASES[0], NB_CORPS = sizeof CORPS / sizeof CORPS[0];
    unsigned graine = 54321;
    for (int i = 0; i < 400; i++) {
        char chemin[96], corps[96];
        graine = graine * 1103515245u + 12345u;
        snprintf(chemin, sizeof chemin, "%s", BASES[(graine >> 16) % NB_BASES]);
        graine = graine * 1103515245u + 12345u;
        snprintf(corps, sizeof corps, "%s", CORPS[(graine >> 16) % NB_CORPS]);
        size_t lg = strlen(chemin), nc = strlen(corps);
        for (int k = 0; k < 4 && lg + 1 < sizeof chemin; k++) {
            graine = graine * 1103515245u + 12345u;
            chemin[lg++] = ALPHABET[(graine >> 16) % (sizeof ALPHABET - 1)];
        }
        chemin[lg] = '\0';
        for (int k = 0; k < 12 && nc + 1 < sizeof corps; k++) {
            graine = graine * 1103515245u + 12345u;
            corps[nc++] = ALPHABET[(graine >> 16) % (sizeof ALPHABET - 1)];
        }
        if (graine & 2)
            corps[nc++] = '}';
        Reponse r = appeler_n(&b, (graine & 1) ? "POST" : "GET", chemin, corps, nc);
        VERIFIER(r.statut == 200 || r.statut == 400 || r.statut == 404 || r.statut == 405 || r.statut == 409);
        liberer(&r);
    }
    banc_fermer(&b);
}

void suite_api(void)
{
    LANCER(test_api_date_iso);
    LANCER(test_api_categories);
    LANCER(test_api_tableau_vide);
    LANCER(test_api_tableau);
    LANCER(test_api_email_resume);
    LANCER(test_api_email_detail);
    LANCER(test_api_emails);
    LANCER(test_api_categorie);
    LANCER(test_api_confirmer_ignorer);
    LANCER(test_api_evenement_supprimer);
    LANCER(test_api_evenements_retenus);
    LANCER(test_api_visite);
    LANCER(test_api_erreurs);
    LANCER(test_api_hasard);
    LANCER(test_api_evenements_plage);
    LANCER(test_api_evenement_modifier);
    LANCER(test_api_calendrier_ics);
    LANCER(test_api_resume);
    LANCER(test_api_tableau_propositions);
    LANCER(test_api_regles);
    LANCER(test_api_reglages);
    LANCER(test_api_reglages_depot_supmail);
    LANCER(test_api_alertes);
    LANCER(test_api_hasard_phase5);
}
