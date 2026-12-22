/*
 * test_bout_en_bout.c — de bout en bout : un fichier déposé passe par l'intake, l'orchestrateur
 * (sécurité, classement, agenda) et la base ; puis l'API du tableau de bord le montre, appelée
 * directement (api_gerer) et à travers le vrai serveur web avec le client mongoose.
 *
 * Fixtures : tests/fixtures/classement/ (une par catégorie), tests/fixtures/invitations/
 * (convocation Outlook, report, annulations, échéance d'une journée) et tests/fixtures/pieges/.
 */
#include "mini_test.h"
#include "outils_test.h"
#include "outils_web.h"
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
#include "web/serveur.h"

#include "cJSON.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JOUR 86400

/* Heure UTC d'une date du calendrier. */
static int64_t utc(int annee, int mois, int jour, int heure, int minute)
{
    return temps_jours_depuis_epoque(annee, mois, jour) * JOUR + heure * 3600 + minute * 60;
}

/* Dossier de données neuf : dépôt, base, contexte de l'intake et de l'API. */
typedef struct {
    char          *dossier;
    char          *bd;
    Stockage      *s;
    ContexteIntake ctx;
    ContexteApi    api;
} Banc;

static void banc_ouvrir(Banc *b, const char *nom)
{
    journal_silencieux(1);
    b->dossier = mt_dossier_temp(nom);
    VERIFIER_EGAL_ENTIER(intake_preparer_dossiers(b->dossier), SM_OK);
    b->bd = pf_joindre(b->dossier, "supmail.db");
    b->s = NULL;
    VERIFIER_EGAL_ENTIER(stockage_ouvrir(&b->s, b->bd), SM_OK);
    intake_contexte_defaut(&b->ctx, b->dossier, b->s);
    api_contexte_defaut(&b->api, b->s);
    /* « Maintenant » du tableau de bord : lundi 14 décembre 2026, minuit UTC. */
    b->api.maintenant = utc(2026, 12, 14, 0, 0);
}

static void banc_fermer(Banc *b)
{
    stockage_fermer(b->s);
    free(b->bd);
    free(b->dossier);
}

/* Plus grand id d'e-mail de la base (0 si vide). */
static int64_t dernier_id(Banc *b)
{
    Arene *a = arene_creer(0);
    ResumeEmail *r = NULL;
    size_t nb = 0;
    int64_t id = 0;
    VERIFIER_EGAL_ENTIER(stockage_lister(b->s, 1000, a, &r, &nb), SM_OK);
    for (size_t i = 0; i < nb; i++)
        if (r[i].id > id)
            id = r[i].id;
    arene_liberer(a);
    return id;
}

/* Dépose tests/fixtures/<fixture> et le traite ; vérifie le résultat. Renvoie l'id de l'e-mail
 * enregistré, 0 si aucun (doublon). */
static int64_t traiter(Banc *b, const char *fixture, ResultatTraitement attendu)
{
    const char *nom = strrchr(fixture, '/');
    nom = nom != NULL ? nom + 1 : fixture;
    char *src = mt_chemin_fixture(fixture);
    char *depot = pf_joindre(b->dossier, "depot");
    char *dst = pf_joindre(depot, nom);
    VERIFIER_EGAL_ENTIER(pf_copier_fichier(src, dst), SM_OK);
    int64_t avant = dernier_id(b);
    ResultatTraitement r = intake_traiter_fichier(&b->ctx, nom);
    if (r != attendu)
        printf("    %s : r\xC3\xA9sultat %d au lieu de %d\n", fixture, (int)r, (int)attendu);
    VERIFIER_EGAL_ENTIER(r, attendu);
    VERIFIER(!pf_existe(dst));   /* le fichier a quitté le dépôt */
    int64_t apres = dernier_id(b);
    free(dst);
    free(depot);
    free(src);
    return apres > avant ? apres : 0;
}

static FicheEmail *fiche(Banc *b, Arene *a, int64_t id)
{
    FicheEmail *f = NULL;
    VERIFIER_EGAL_ENTIER(stockage_obtenir(b->s, id, a, &f), SM_OK);
    return f;
}

/* Le seul événement de l'e-mail id (NULL, et échec, s'il n'en a pas exactement un). */
static const FicheEvenement *seul_evenement(Banc *b, Arene *a, int64_t id)
{
    FicheEmail *f = fiche(b, a, id);
    VERIFIER(f != NULL && f->nb_evenements == 1);
    return (f != NULL && f->nb_evenements == 1) ? &f->evenements[0] : NULL;
}

static int a_alerte(const FicheEmail *f, const char *couche, const char *regle)
{
    for (size_t i = 0; f != NULL && i < f->nb_alertes; i++)
        if (strcmp(f->alertes[i].couche, couche) == 0 && strcmp(f->alertes[i].regle, regle) == 0)
            return 1;
    return 0;
}

/* --- Réponses JSON de l'API --- */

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

static int taille(const cJSON *o, const char *nom)
{
    const cJSON *x = champ(o, nom);
    return cJSON_IsArray(x) ? cJSON_GetArraySize(x) : -1;
}

static const cJSON *element(const cJSON *o, const char *nom, int i)
{
    return cJSON_GetArrayItem(champ(o, nom), i);
}

/* Appelle l'API directement ; vérifie le statut ; renvoie le JSON (à libérer, jamais NULL). */
static cJSON *api(Banc *b, const char *methode, const char *chemin, const char *corps, int attendu)
{
    Chaine c;
    chaine_init(&c);
    int statut = 0;
    EntetesReponse entetes = { NULL, NULL };
    size_t n = corps != NULL ? strlen(corps) : 0;
    VERIFIER_EGAL_ENTIER(api_gerer(&b->api, methode, chemin, corps != NULL ? corps : "", n, &c, &statut,
                                   &entetes),
                         SM_OK);
    if (statut != attendu)
        printf("    %s %s : statut %d au lieu de %d\n", methode, chemin, statut, attendu);
    VERIFIER_EGAL_ENTIER(statut, attendu);
    VERIFIER(chaine_ajouter(&c, "", 1) == SM_OK);   /* NUL final */
    cJSON *j = cJSON_Parse(c.donnees != NULL ? c.donnees : "");
    VERIFIER(j != NULL);
    chaine_liberer(&c);
    return j != NULL ? j : cJSON_CreateObject();
}

/* Même chose à travers le serveur web (client mongoose, jeton et Host d'une vraie page). */
static cJSON *http(ServeurWeb *w, const char *methode, const char *chemin, const char *corps, int attendu)
{
    Chaine c;
    chaine_init(&c);
    int statut = mt_http(w, methode, chemin, corps, &c);
    if (statut != attendu)
        printf("    HTTP %s %s : statut %d au lieu de %d\n", methode, chemin, statut, attendu);
    VERIFIER_EGAL_ENTIER(statut, attendu);
    VERIFIER(chaine_ajouter(&c, "", 1) == SM_OK);
    cJSON *j = cJSON_Parse(c.donnees != NULL ? c.donnees : "");
    VERIFIER(j != NULL);
    chaine_liberer(&c);
    return j != NULL ? j : cJSON_CreateObject();
}

/* --- Un e-mail par catégorie --- */

typedef struct {
    const char *fixture;
    Categorie   categorie;
    const char *statut;
    int         suspect;
    size_t      nb_evenements;
} Attendu;

/*
 * Les règles seules (test_regles.c) classent club.eml en CLUB. Dans la chaîne complète, la couche
 * expéditeur passe d'abord : « GDG SUP'COM » contient un nom protégé (SUP'COM) et l'adresse est
 * en gmail.com, d'où faux_nom (moyenne), donc SUSPECT (F8) et « à vérifier ». L'étudiant le
 * corrige au tableau de bord (plus bas).
 */
static const Attendu CLASSEMENT[] = {
    { "classement/cours.eml",          CAT_COURS,          "traite",     0, 0 },
    { "classement/devoir.eml",         CAT_DEVOIR,         "traite",     0, 0 },
    { "classement/examen.eml",         CAT_EXAMEN,         "traite",     0, 0 },
    { "classement/administration.eml", CAT_ADMINISTRATION, "traite",     0, 0 },
    { "classement/club.eml",           CAT_SUSPECT,        "a_verifier", 1, 0 },
    { "classement/evenement.eml",      CAT_EVENEMENT,      "traite",     0, 1 },
    { "classement/opportunite.eml",    CAT_OPPORTUNITE,    "traite",     0, 0 },
    { "classement/personnel.eml",      CAT_PERSONNEL,      "traite",     0, 0 },
    { "classement/publicite.eml",      CAT_PUBLICITE,      "traite",     0, 0 },
    { "classement/inconnu.eml",        CAT_INCONNU,        "a_verifier", 0, 0 },
};

#define NB_CLASSEMENT (sizeof CLASSEMENT / sizeof CLASSEMENT[0])

static void test_bout_en_bout_classement(void)
{
    Banc b;
    banc_ouvrir(&b, "be_classement");
    Arene *a = arene_creer(0);
    int64_t id_evenement = 0, id_club = 0;
    for (size_t i = 0; i < NB_CLASSEMENT; i++) {
        const Attendu *x = &CLASSEMENT[i];
        int64_t id = traiter(&b, x->fixture, RES_ENREGISTRE);
        FicheEmail *f = fiche(&b, a, id);
        if (f == NULL)
            continue;
        if (f->classification.categorie != x->categorie || strcmp(f->statut, x->statut) != 0) {
            printf("    %s : %s, %s (confiance %.2f)\n", x->fixture,
                   categorie_nom(f->classification.categorie), f->statut, f->classification.confiance);
            for (size_t k = 0; k < f->nb_alertes; k++)
                printf("      alerte %s/%s (%s)\n", f->alertes[k].couche, f->alertes[k].regle,
                       f->alertes[k].gravite);
        }
        VERIFIER_EGAL_ENTIER(f->classification.presente, 1);
        VERIFIER_EGAL_ENTIER(f->classification.categorie, x->categorie);
        VERIFIER_EGAL_TEXTE(f->classification.source, "regle");
        VERIFIER(f->classification.justification[0] != '\0');
        VERIFIER_EGAL_TEXTE(f->statut, x->statut);
        VERIFIER_EGAL_ENTIER(f->suspect, x->suspect);
        VERIFIER_EGAL_ENTIER(f->nb_evenements, x->nb_evenements);
        /* Hors SUSPECT, a_verifier : confiance sous 0,6 ; traite : au moins 0,6. */
        if (x->suspect)
            VERIFIER(a_alerte(f, "expediteur", "faux_nom"));
        else if (strcmp(x->statut, "traite") == 0)
            VERIFIER(f->classification.confiance >= 0.6);
        else
            VERIFIER(f->classification.confiance < 0.6);
        if (x->categorie == CAT_EVENEMENT)
            id_evenement = id;
        if (x->suspect)
            id_club = id;
    }

    /* L'invitation de evenement.eml : 10 décembre, 10 h à 12 h à Tunis (TZID Outlook, sans
     * VTIMEZONE : Africa/Tunis). */
    const FicheEvenement *ev = seul_evenement(&b, a, id_evenement);
    if (ev != NULL) {
        VERIFIER_EGAL_TEXTE(ev->titre, "Conf\xC3\xA9rence IA et t\xC3\xA9l\xC3\xA9" "communications");
        VERIFIER_EGAL_TEXTE(ev->lieu, "Amphith\xC3\xA9\xC3\xA2tre principal");
        VERIFIER_EGAL_ENTIER(ev->debut, utc(2026, 12, 10, 9, 0));
        VERIFIER_EGAL_ENTIER(ev->fin, utc(2026, 12, 10, 11, 0));
        VERIFIER_EGAL_ENTIER(ev->journee, 0);
        VERIFIER_EGAL_ENTIER(ev->type, EVT_AUTRE);
        VERIFIER_EGAL_TEXTE(ev->source, "ics");
        VERIFIER_EGAL_ENTIER(ev->annule, 0);
    }

    /* Le tableau de bord voit la même chose. */
    cJSON *j = api(&b, "GET", "/api/emails", NULL, 200);
    VERIFIER_EGAL_ENTIER((int64_t)nombre(j, "total"), (int64_t)NB_CLASSEMENT);
    cJSON_Delete(j);
    j = api(&b, "GET", "/api/emails?categorie=EVENEMENT", NULL, 200);
    VERIFIER_EGAL_ENTIER((int64_t)nombre(j, "total"), 1);
    const cJSON *e = element(j, "emails", 0);
    VERIFIER_EGAL_ENTIER((int64_t)nombre(e, "id"), id_evenement);
    VERIFIER_EGAL_TEXTE(texte(e, "source"), "regle");
    VERIFIER_EGAL_TEXTE(texte(e, "statut"), "traite");
    cJSON_Delete(j);
    j = api(&b, "GET", "/api/emails?statut=a_verifier", NULL, 200);
    VERIFIER_EGAL_ENTIER((int64_t)nombre(j, "total"), 2);
    cJSON_Delete(j);
    j = api(&b, "GET", "/api/emails?statut=a_verifier&categorie=INCONNU", NULL, 200);
    VERIFIER_EGAL_ENTIER((int64_t)nombre(j, "total"), 1);
    cJSON_Delete(j);
    /* Le 14 décembre, la conférence du 10 est passée et ce n'est ni un examen ni un devoir :
     * rien à faire. */
    j = api(&b, "GET", "/api/tableau", NULL, 200);
    VERIFIER_EGAL_ENTIER(taille(j, "a_faire"), 0);
    VERIFIER_EGAL_ENTIER(taille(j, "a_verifier"), 2);
    VERIFIER_EGAL_ENTIER(taille(j, "quarantaine"), 0);
    cJSON_Delete(j);

    /* L'étudiant reconnaît son club : CLUB, source « utilisateur », traité. */
    char chemin[64];
    snprintf(chemin, sizeof chemin, "/api/email/%lld/categorie", (long long)id_club);
    j = api(&b, "POST", chemin, "{\"categorie\":\"CLUB\"}", 200);
    const cJSON *club = champ(j, "email");
    VERIFIER_EGAL_TEXTE(texte(club, "categorie"), "CLUB");
    VERIFIER_EGAL_TEXTE(texte(club, "source"), "utilisateur");
    VERIFIER_EGAL_TEXTE(texte(club, "statut"), "traite");
    VERIFIER(cJSON_IsTrue(champ(club, "suspect")));   /* l'alerte reste visible */
    cJSON_Delete(j);
    j = api(&b, "GET", "/api/tableau", NULL, 200);
    VERIFIER_EGAL_ENTIER(taille(j, "a_verifier"), 1);
    cJSON_Delete(j);

    arene_liberer(a);
    banc_fermer(&b);
}

/* --- Invitations : convocation, report, annulations, échéance d'une journée --- */

#define EXAMEN_TITRE "Examen de traitement du signal"

/* « À faire » du tableau de bord : nombre d'entrées, et la première dans *premiere (à libérer
 * avec la racine renvoyée). */
static cJSON *a_faire(Banc *b, const cJSON **premiere)
{
    cJSON *j = api(b, "GET", "/api/tableau", NULL, 200);
    *premiere = element(j, "a_faire", 0);
    return j;
}

static void test_bout_en_bout_invitations(void)
{
    Banc b;
    banc_ouvrir(&b, "be_invitations");
    Arene *a = arene_creer(0);
    const cJSON *x = NULL;

    /* 1. Convocation Outlook (base64, VTIMEZONE « W. Central Africa Standard Time », lignes
     *    pliées, rappel VALARM ignoré). */
    int64_t id1 = traiter(&b, "invitations/01-examen-convocation.eml", RES_ENREGISTRE);
    FicheEmail *f = fiche(&b, a, id1);
    if (f != NULL) {
        VERIFIER_EGAL_TEXTE(f->statut, "traite");
        VERIFIER_EGAL_ENTIER(f->classification.categorie, CAT_EXAMEN);
        VERIFIER_EGAL_ENTIER(f->nb_evenements, 1);
    }
    const FicheEvenement *ev = seul_evenement(&b, a, id1);
    if (ev != NULL) {
        VERIFIER_EGAL_TEXTE(ev->titre, EXAMEN_TITRE);
        VERIFIER_EGAL_TEXTE(ev->lieu, "Salle B12");
        VERIFIER_EGAL_ENTIER(ev->debut, utc(2026, 12, 15, 8, 0));   /* 9 h à Tunis */
        VERIFIER_EGAL_ENTIER(ev->fin, utc(2026, 12, 15, 10, 0));
        VERIFIER_EGAL_ENTIER(ev->type, EVT_EXAMEN);
        VERIFIER_EGAL_ENTIER(ev->sequence, 0);
        VERIFIER_EGAL_ENTIER(ev->annule, 0);
        VERIFIER(strncmp(ev->uid, "040000008200E00074C5B7101A82E008", 32) == 0);
        VERIFIER_EGAL_ENTIER(strlen(ev->uid), 112);   /* UID plié sur deux lignes, recollé */
    }
    cJSON *j = a_faire(&b, &x);
    VERIFIER_EGAL_ENTIER(taille(j, "a_faire"), 1);
    VERIFIER_EGAL_TEXTE(texte(x, "debut"), "2026-12-15T09:00:00+01:00");
    VERIFIER_EGAL_TEXTE(texte(x, "priorite"), "haute");   /* examen dans 3 jours au plus */
    cJSON_Delete(j);

    /* 2. Report (SEQUENCE 1, même expéditeur) : l'ancienne date est annulée, la nouvelle la
     *    remplace. */
    int64_t id2 = traiter(&b, "invitations/02-examen-report.eml", RES_ENREGISTRE);
    ev = seul_evenement(&b, a, id1);
    VERIFIER(ev != NULL && ev->annule == 1);
    ev = seul_evenement(&b, a, id2);
    if (ev != NULL) {
        VERIFIER_EGAL_TEXTE(ev->lieu, "Amphith\xC3\xA9\xC3\xA2tre A");
        VERIFIER_EGAL_ENTIER(ev->debut, utc(2026, 12, 16, 8, 0));
        VERIFIER_EGAL_ENTIER(ev->sequence, 1);
        VERIFIER_EGAL_ENTIER(ev->annule, 0);
    }
    f = fiche(&b, a, id2);
    VERIFIER(f != NULL && f->classification.categorie == CAT_EXAMEN);

    /* 3. Une annulation d'un autre expéditeur (adresse gmail.com, ORGANIZER recopié) n'annule
     *    rien. */
    int64_t id4 = traiter(&b, "invitations/04-annulation-autre-expediteur.eml", RES_ENREGISTRE);
    f = fiche(&b, a, id4);
    if (f != NULL) {
        VERIFIER_EGAL_ENTIER(f->nb_evenements, 0);
        VERIFIER(strcmp(f->statut, "quarantaine") != 0);
    }
    ev = seul_evenement(&b, a, id2);
    VERIFIER(ev != NULL && ev->annule == 0);

    /* 4. Une annulation au nom du bon expéditeur mais avec une pièce exécutable : quarantaine,
     *    SUSPECT, et un e-mail SUSPECT n'annule rien. */
    int64_t id6 = traiter(&b, "invitations/06-annulation-usurpee.eml", RES_QUARANTAINE);
    f = fiche(&b, a, id6);
    if (f != NULL) {
        VERIFIER_EGAL_TEXTE(f->statut, "quarantaine");
        VERIFIER_EGAL_ENTIER(f->suspect, 1);
        VERIFIER_EGAL_ENTIER(f->classification.categorie, CAT_SUSPECT);
        VERIFIER_EGAL_ENTIER(f->nb_evenements, 0);
        VERIFIER(a_alerte(f, "pj", "double_extension"));
    }
    ev = seul_evenement(&b, a, id2);
    VERIFIER(ev != NULL && ev->annule == 0);

    j = a_faire(&b, &x);
    VERIFIER_EGAL_ENTIER(taille(j, "a_faire"), 1);
    VERIFIER_EGAL_ENTIER((int64_t)nombre(x, "email_id"), id2);
    VERIFIER_EGAL_TEXTE(texte(x, "titre"), EXAMEN_TITRE);
    VERIFIER_EGAL_TEXTE(texte(x, "debut"), "2026-12-16T09:00:00+01:00");
    VERIFIER_EGAL_TEXTE(texte(x, "fin"), "2026-12-16T11:00:00+01:00");
    VERIFIER_EGAL_TEXTE(texte(x, "lieu"), "Amphith\xC3\xA9\xC3\xA2tre A");
    VERIFIER_EGAL_TEXTE(texte(x, "type"), "examen");
    VERIFIER_EGAL_TEXTE(texte(x, "priorite"), "haute");
    VERIFIER_EGAL_TEXTE(texte(x, "source"), "ics");
    VERIFIER(cJSON_IsFalse(champ(x, "annule")));
    VERIFIER(cJSON_IsFalse(champ(x, "journee")));
    VERIFIER_EGAL_ENTIER(taille(j, "quarantaine"), 1);
    const cJSON *q = element(j, "quarantaine", 0);
    VERIFIER_EGAL_ENTIER((int64_t)nombre(q, "id"), id6);
    VERIFIER_EGAL_TEXTE(texte(q, "categorie"), "SUSPECT");
    VERIFIER(taille(q, "alertes") >= 1);
    cJSON_Delete(j);

    /* 5. La vraie annulation (METHOD:CANCEL, même expéditeur) : plus rien à faire. */
    int64_t id3 = traiter(&b, "invitations/03-examen-annulation.eml", RES_ENREGISTRE);
    f = fiche(&b, a, id3);
    if (f != NULL) {
        VERIFIER_EGAL_TEXTE(f->statut, "traite");
        VERIFIER_EGAL_ENTIER(f->classification.categorie, CAT_EXAMEN);
        VERIFIER_EGAL_ENTIER(f->nb_evenements, 0);
    }
    ev = seul_evenement(&b, a, id2);
    VERIFIER(ev != NULL && ev->annule == 1);
    j = a_faire(&b, &x);
    VERIFIER_EGAL_ENTIER(taille(j, "a_faire"), 0);
    cJSON_Delete(j);

    /* Redéposer le report : doublon, l'examen annulé ne revient pas. */
    VERIFIER_EGAL_ENTIER(traiter(&b, "invitations/02-examen-report.eml", RES_DOUBLON), 0);
    ev = seul_evenement(&b, a, id2);
    VERIFIER(ev != NULL && ev->annule == 1);

    /* 6. Échéance d'une journée (VALUE=DATE, pièce tp-reseaux.ics) : un devoir. */
    int64_t id5 = traiter(&b, "invitations/05-tp-journee.eml", RES_ENREGISTRE);
    f = fiche(&b, a, id5);
    if (f != NULL) {
        VERIFIER_EGAL_TEXTE(f->statut, "traite");
        VERIFIER_EGAL_ENTIER(f->classification.categorie, CAT_DEVOIR);
    }
    ev = seul_evenement(&b, a, id5);
    if (ev != NULL) {
        VERIFIER_EGAL_TEXTE(ev->titre, "TP r\xC3\xA9seaux : remise du compte rendu n\xC2\xB0" "3");
        VERIFIER_EGAL_TEXTE(ev->lieu, "Plateforme Moodle");
        VERIFIER_EGAL_ENTIER(ev->journee, 1);
        VERIFIER_EGAL_ENTIER(ev->debut, utc(2026, 12, 17, 23, 0));   /* minuit à Tunis */
        VERIFIER_EGAL_ENTIER(ev->fin, utc(2026, 12, 18, 23, 0));
        VERIFIER_EGAL_ENTIER(ev->type, EVT_DEVOIR);
    }
    j = a_faire(&b, &x);
    VERIFIER_EGAL_ENTIER(taille(j, "a_faire"), 1);
    VERIFIER_EGAL_ENTIER((int64_t)nombre(x, "email_id"), id5);
    VERIFIER(cJSON_IsTrue(champ(x, "journee")));
    VERIFIER_EGAL_TEXTE(texte(x, "debut"), "2026-12-18T00:00:00+01:00");
    VERIFIER_EGAL_TEXTE(texte(x, "type"), "devoir");
    VERIFIER_EGAL_TEXTE(texte(x, "priorite"), "normale");   /* devoir dans 7 jours au plus */
    cJSON_Delete(j);

    /* La fiche de la convocation garde son événement, annulé. */
    char chemin[64];
    snprintf(chemin, sizeof chemin, "/api/email/%lld", (long long)id1);
    j = api(&b, "GET", chemin, NULL, 200);
    VERIFIER_EGAL_ENTIER(taille(j, "evenements"), 1);
    VERIFIER(cJSON_IsTrue(champ(element(j, "evenements", 0), "annule")));
    VERIFIER_EGAL_TEXTE(texte(champ(j, "email"), "categorie"), "EXAMEN");
    cJSON_Delete(j);

    arene_liberer(a);
    banc_fermer(&b);
}

/* Texte de tests/fixtures/<fixture> où la première occurrence de ancien devient nouveau ; avec
 * coupe, tout ce qui suit ancien (compris) est remplacé par nouveau. À libérer. */
static char *fixture_modifiee(const char *fixture, const char *ancien, const char *nouveau, int coupe)
{
    char *chemin = mt_chemin_fixture(fixture);
    unsigned char *o = NULL;
    size_t n = 0;
    VERIFIER_EGAL_ENTIER(pf_lire_fichier(chemin, 1u << 20, &o, &n), SM_OK);
    free(chemin);
    Chaine c;
    chaine_init(&c);
    VERIFIER(chaine_ajouter(&c, o != NULL ? o : (const unsigned char *)"", n) == SM_OK);
    VERIFIER(chaine_ajouter(&c, "", 1) == SM_OK);
    free(o);
    char *s = c.donnees;
    char *p = s != NULL ? strstr(s, ancien) : NULL;
    VERIFIER(p != NULL);
    Chaine r;
    chaine_init(&r);
    if (p != NULL) {
        VERIFIER(chaine_ajouter(&r, s, (size_t)(p - s)) == SM_OK);
        VERIFIER(chaine_ajouter_texte(&r, nouveau) == SM_OK);
        if (!coupe)
            VERIFIER(chaine_ajouter_texte(&r, p + strlen(ancien)) == SM_OK);
    }
    VERIFIER(chaine_ajouter(&r, "", 1) == SM_OK);
    chaine_liberer(&c);
    return r.donnees;   /* la Chaine rend son tampon */
}

/*
 * Témoins des annulations 04 et 06 : débarrassées de ce qui les arrête (l'autre expéditeur ; la
 * pièce exécutable), elles annulent bien l'examen. Dans test_bout_en_bout_invitations, c'est donc
 * l'expéditeur et le statut SUSPECT qui les arrêtent, pas un .ics mal lu.
 */
static void test_bout_en_bout_annulations_temoins(void)
{
    for (int cas = 0; cas < 2; cas++) {
        Banc b;
        banc_ouvrir(&b, cas == 0 ? "be_temoin_04" : "be_temoin_06");
        Arene *a = arene_creer(0);
        int64_t id1 = traiter(&b, "invitations/01-examen-convocation.eml", RES_ENREGISTRE);
        char *t = cas == 0
            ? fixture_modifiee("invitations/04-annulation-autre-expediteur.eml",
                               "Camarade de promo <camarade.de.promo@gmail.com>",
                               "=?iso-8859-1?Q?D=E9partement_Signaux_et_Syst=E8mes?= <dep.signaux@supcom.tn>", 0)
            : fixture_modifiee("invitations/06-annulation-usurpee.eml",
                               "--=_usurpe_0001\r\nContent-Type: application/octet-stream",
                               "--=_usurpe_0001--\r\n", 1);
        char *depot = pf_joindre(b.dossier, "depot");
        char *dst = pf_joindre(depot, "temoin.eml");
        VERIFIER_EGAL_ENTIER(pf_ecrire_fichier(dst, t != NULL ? t : "", t != NULL ? strlen(t) : 0), SM_OK);
        VERIFIER_EGAL_ENTIER(intake_traiter_fichier(&b.ctx, "temoin.eml"), RES_ENREGISTRE);
        FicheEmail *f = fiche(&b, a, dernier_id(&b));
        if (f != NULL) {
            VERIFIER_EGAL_ENTIER(f->suspect, 0);
            VERIFIER_EGAL_ENTIER(f->nb_evenements, 0);
        }
        const FicheEvenement *ev = seul_evenement(&b, a, id1);
        VERIFIER(ev != NULL && ev->annule == 1);
        free(dst);
        free(depot);
        free(t);
        arene_liberer(a);
        banc_fermer(&b);
    }
}

/* --- E-mails piégés --- */

/* Les huit pièges de la phase 1, tous SUSPECT ; le jeu complet, avec les pièges de porte qui ne
 * sont pas SUSPECT, passe dans test_pieges.c. */
static const char *const PIEGES_PHASE1[] = {
    "01-zip-bombe.eml", "02-zip-chevauchement.eml", "03-double-extension.eml", "04-faux-pdf.eml",
    "05-macro-word.eml", "06-injection-cachee.eml", "07-domaine-sosie.eml",
    "08-eml-joint-octet-stream.eml",
};
#define NB_PIEGES_PHASE1 (sizeof PIEGES_PHASE1 / sizeof PIEGES_PHASE1[0])

static void test_bout_en_bout_pieges(void)
{
    Banc b;
    banc_ouvrir(&b, "be_pieges");
    Arene *a = arene_creer(0);
    int nb_quarantaine = 0;
    for (size_t i = 0; i < NB_PIEGES_PHASE1; i++) {
        /* 06 : injection cachée, à vérifier ; tous les autres en quarantaine (pieges/LISEZMOI.md). */
        int injection = strncmp(PIEGES_PHASE1[i], "06-", 3) == 0;
        char chemin[96];
        snprintf(chemin, sizeof chemin, "pieges/%s", PIEGES_PHASE1[i]);
        int64_t id = traiter(&b, chemin, injection ? RES_ENREGISTRE : RES_QUARANTAINE);
        FicheEmail *f = fiche(&b, a, id);
        if (f == NULL)
            continue;
        VERIFIER_EGAL_TEXTE(f->statut, injection ? "a_verifier" : "quarantaine");
        VERIFIER_EGAL_ENTIER(f->suspect, 1);
        /* F8 : un e-mail SUSPECT n'est classé que SUSPECT, et ne donne aucun événement. */
        VERIFIER_EGAL_ENTIER(f->classification.presente, 1);
        VERIFIER_EGAL_ENTIER(f->classification.categorie, CAT_SUSPECT);
        VERIFIER_EGAL_ENTIER(f->nb_evenements, 0);
        VERIFIER(f->nb_alertes >= 1);
        nb_quarantaine += !injection;
    }

    cJSON *j = api(&b, "GET", "/api/tableau", NULL, 200);
    VERIFIER_EGAL_ENTIER(taille(j, "quarantaine"), nb_quarantaine);
    for (int i = 0; i < taille(j, "quarantaine"); i++) {
        const cJSON *e = element(j, "quarantaine", i);
        VERIFIER_EGAL_TEXTE(texte(e, "statut"), "quarantaine");
        VERIFIER(taille(e, "alertes") >= 1);
    }
    VERIFIER_EGAL_ENTIER(taille(j, "a_verifier"), 1);
    const cJSON *v = element(j, "a_verifier", 0);
    VERIFIER_EGAL_TEXTE(texte(v, "categorie"), "SUSPECT");
    VERIFIER(cJSON_IsTrue(champ(v, "suspect")));
    VERIFIER_EGAL_ENTIER(taille(j, "a_faire"), 0);
    cJSON_Delete(j);
    j = api(&b, "GET", "/api/emails?categorie=SUSPECT", NULL, 200);
    VERIFIER_EGAL_ENTIER((int64_t)nombre(j, "total"), (int64_t)NB_PIEGES_PHASE1);
    cJSON_Delete(j);

    arene_liberer(a);
    banc_fermer(&b);
}

/* --- Le vrai serveur, avec le client mongoose --- */

static void test_bout_en_bout_serveur(void)
{
    Banc b;
    banc_ouvrir(&b, "be_serveur");
    int64_t id5 = traiter(&b, "invitations/05-tp-journee.eml", RES_ENREGISTRE);
    int64_t id6 = traiter(&b, "invitations/06-annulation-usurpee.eml", RES_QUARANTAINE);
    ServeurWeb *w = NULL;
    VERIFIER_EGAL_ENTIER(serveur_demarrer(&w, 0, api_gerer, &b.api), SM_OK);
    if (w == NULL) {
        banc_fermer(&b);
        return;
    }
    char chemin[96];

    /* La page porte le jeton de la session. */
    Chaine page;
    chaine_init(&page);
    VERIFIER_EGAL_ENTIER(mt_http(w, "GET", "/", NULL, &page), 200);
    VERIFIER(chaine_ajouter(&page, "", 1) == SM_OK);
    VERIFIER(page.donnees != NULL && strstr(page.donnees, serveur_jeton(w)) != NULL);
    chaine_liberer(&page);

    cJSON *j = http(w, "GET", "/api/tableau", NULL, 200);
    VERIFIER(cJSON_IsNull(champ(j, "derniere_visite")));
    VERIFIER_EGAL_ENTIER(taille(j, "a_faire"), 1);
    VERIFIER_EGAL_ENTIER((int64_t)nombre(element(j, "a_faire", 0), "email_id"), id5);
    VERIFIER_EGAL_ENTIER(taille(j, "quarantaine"), 1);
    VERIFIER_EGAL_ENTIER((int64_t)nombre(element(j, "quarantaine", 0), "id"), id6);
    int64_t id_evt = (int64_t)nombre(element(j, "a_faire", 0), "id");
    cJSON_Delete(j);

    j = http(w, "GET", "/api/categories", NULL, 200);
    VERIFIER_EGAL_ENTIER(taille(j, "categories"), 10);
    cJSON_Delete(j);

    j = http(w, "POST", "/api/visite", "{}", 200);
    VERIFIER(cJSON_IsTrue(champ(j, "ok")));
    VERIFIER(cJSON_IsString(champ(j, "derniere_visite")));
    cJSON_Delete(j);
    j = http(w, "GET", "/api/tableau", NULL, 200);
    VERIFIER(cJSON_IsString(champ(j, "derniere_visite")));
    cJSON_Delete(j);

    j = http(w, "GET", "/api/emails?categorie=DEVOIR&page=1", NULL, 200);
    VERIFIER_EGAL_ENTIER((int64_t)nombre(j, "total"), 1);
    VERIFIER_EGAL_ENTIER((int64_t)nombre(element(j, "emails", 0), "id"), id5);
    cJSON_Delete(j);

    /* Correction de la catégorie, puis la fiche la montre. */
    snprintf(chemin, sizeof chemin, "/api/email/%lld/categorie", (long long)id5);
    j = http(w, "POST", chemin, "{\"categorie\":\"COURS\"}", 200);
    VERIFIER(cJSON_IsTrue(champ(j, "ok")));
    VERIFIER_EGAL_TEXTE(texte(champ(j, "email"), "categorie"), "COURS");
    VERIFIER_EGAL_TEXTE(texte(champ(j, "email"), "source"), "utilisateur");
    cJSON_Delete(j);
    snprintf(chemin, sizeof chemin, "/api/email/%lld", (long long)id5);
    j = http(w, "GET", chemin, NULL, 200);
    VERIFIER_EGAL_TEXTE(texte(champ(j, "email"), "categorie"), "COURS");
    VERIFIER_EGAL_ENTIER(taille(j, "evenements"), 1);
    VERIFIER_EGAL_ENTIER((int64_t)nombre(element(j, "evenements", 0), "id"), id_evt);
    cJSON_Delete(j);

    /* Supprimer l'échéance : elle quitte « à faire ». */
    snprintf(chemin, sizeof chemin, "/api/evenement/%lld/supprimer", (long long)id_evt);
    j = http(w, "POST", chemin, "{}", 200);
    VERIFIER(cJSON_IsTrue(champ(j, "ok")));
    cJSON_Delete(j);
    j = http(w, "GET", "/api/tableau", NULL, 200);
    VERIFIER_EGAL_ENTIER(taille(j, "a_faire"), 0);
    cJSON_Delete(j);

    /* La fiche de l'e-mail en quarantaine : pièce bloquée, alertes. */
    snprintf(chemin, sizeof chemin, "/api/email/%lld", (long long)id6);
    j = http(w, "GET", chemin, NULL, 200);
    VERIFIER_EGAL_TEXTE(texte(champ(j, "email"), "statut"), "quarantaine");
    int bloquee = 0;
    for (int i = 0; i < taille(j, "pieces"); i++) {
        const cJSON *p = element(j, "pieces", i);
        if (strcmp(texte(p, "nom"), "planning.pdf.exe") == 0)
            bloquee = strcmp(texte(p, "verdict"), "bloque") == 0;
    }
    VERIFIER(bloquee);
    VERIFIER(taille(j, "alertes") >= 1);
    cJSON_Delete(j);

    /* Erreurs : JSON {"erreur": …} avec le bon statut. */
    j = http(w, "GET", "/api/email/999999", NULL, 404);
    VERIFIER(cJSON_IsString(champ(j, "erreur")));
    cJSON_Delete(j);
    j = http(w, "GET", "/api/rien", NULL, 404);
    VERIFIER(cJSON_IsString(champ(j, "erreur")));
    cJSON_Delete(j);
    j = http(w, "POST", "/api/tableau", "{}", 405);
    VERIFIER(cJSON_IsString(champ(j, "erreur")));
    cJSON_Delete(j);

    serveur_arreter(w);
    banc_fermer(&b);
}

void suite_bout_en_bout(void)
{
    LANCER(test_bout_en_bout_classement);
    LANCER(test_bout_en_bout_invitations);
    LANCER(test_bout_en_bout_annulations_temoins);
    LANCER(test_bout_en_bout_pieges);
    LANCER(test_bout_en_bout_serveur);
}
