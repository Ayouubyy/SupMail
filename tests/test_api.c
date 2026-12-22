/* test_api.c — API JSON du tableau de bord, appelée directement (sans serveur). */
#include "mini_test.h"
#include "outils_test.h"
#include "agents/categories.h"
#include "agents/echeances.h"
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
    verifier_erreur(&b, "POST", "/api/evenement/1", NULL, 404);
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
}
