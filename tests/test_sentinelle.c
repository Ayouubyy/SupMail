/*
 * test_sentinelle.c — agent e (sentinelle de sécurité) : toutes les couches appliquées, une
 * relance qui répare, une seconde absence (quarantaine, alerte sentinelle, SUSPECT), relance
 * impossible ou en échec ; avec un vrai passage par securite_analyser.
 */
#include "mini_test.h"
#include "outils_courriel.h"
#include "agents/sentinelle.h"
#include "mime/email.h"
#include "security/securite.h"
#include "util/chaine.h"
#include "util/erreurs.h"

#include <string.h>

/* Relance des tests : compte les appels et pose les couches données. */
typedef struct {
    int      appels;
    unsigned couches;   /* couches posées par la relance */
    int      code;      /* code rendu */
} Relance;

static int relancer(void *contexte, RapportSecurite *r)
{
    Relance *x = contexte;
    x->appels++;
    r->couches = x->couches;
    return x->code;
}

static void rapport(RapportSecurite *r, unsigned couches)
{
    memset(r, 0, sizeof *r);
    alertes_init(&r->alertes);
    r->statut = "recu";
    r->couches = couches;
}

static void test_sentinelle_toutes_les_couches(void)
{
    RapportSecurite r;
    rapport(&r, SECURITE_TOUTES);
    Relance x = { 0, SECURITE_TOUTES, SM_OK };
    ResultatSentinelle s;
    VERIFIER_EGAL_ENTIER(sentinelle_controler(&r, relancer, &x, &s), SM_OK);
    VERIFIER_EGAL_ENTIER(s.verdict, SENTINELLE_OK);
    VERIFIER_EGAL_ENTIER(s.relances, 0);
    VERIFIER_EGAL_ENTIER(s.manquantes, 0);
    VERIFIER_EGAL_ENTIER(x.appels, 0);
    VERIFIER_EGAL_TEXTE(r.statut, "recu");
    VERIFIER_EGAL_ENTIER(r.suspect, 0);
    VERIFIER_EGAL_ENTIER(r.alertes.nb, 0);
    /* Un bit inconnu en plus ne gêne pas. */
    r.couches = SECURITE_TOUTES | (1u << 9);
    VERIFIER_EGAL_ENTIER(sentinelle_controler(&r, relancer, &x, &s), SM_OK);
    VERIFIER_EGAL_ENTIER(s.verdict, SENTINELLE_OK);
    securite_liberer(&r);
}

/* Une couche manque : l'e-mail repart au début une fois, et la relance répare. */
static void test_sentinelle_relance_reparatrice(void)
{
    RapportSecurite r;
    rapport(&r, SECURITE_TOUTES & ~SECURITE_PJ);
    Relance x = { 0, SECURITE_TOUTES, SM_OK };
    ResultatSentinelle s;
    VERIFIER_EGAL_ENTIER(sentinelle_controler(&r, relancer, &x, &s), SM_OK);
    VERIFIER_EGAL_ENTIER(s.verdict, SENTINELLE_RELANCE_OK);
    VERIFIER_EGAL_ENTIER(s.relances, 1);
    VERIFIER_EGAL_ENTIER(s.manquantes, 0);
    VERIFIER_EGAL_ENTIER(x.appels, 1);
    VERIFIER_EGAL_TEXTE(r.statut, "recu");
    VERIFIER_EGAL_ENTIER(r.alertes.nb, 0);
    securite_liberer(&r);
}

/* Une couche manque encore après la relance : quarantaine, SUSPECT, alerte sentinelle haute. */
static void test_sentinelle_quarantaine(void)
{
    RapportSecurite r;
    rapport(&r, SECURITE_PORTE | SECURITE_EXPEDITEUR | SECURITE_EXTRACTION);
    alertes_ajouter(&r.alertes, "porte", "essai", GRAV_BASSE, "x");
    Relance x = { 0, SECURITE_PORTE | SECURITE_EXPEDITEUR | SECURITE_EXTRACTION, SM_OK };
    ResultatSentinelle s;
    VERIFIER_EGAL_ENTIER(sentinelle_controler(&r, relancer, &x, &s), SM_OK);
    VERIFIER_EGAL_ENTIER(s.verdict, SENTINELLE_QUARANTAINE);
    VERIFIER_EGAL_ENTIER(s.relances, 1);
    VERIFIER_EGAL_ENTIER(s.manquantes, SECURITE_PJ | SECURITE_MASQUAGE);
    VERIFIER_EGAL_ENTIER(x.appels, 1);
    VERIFIER_EGAL_TEXTE(r.statut, "quarantaine");
    VERIFIER_EGAL_ENTIER(r.gravite, GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(r.suspect, 1);
    VERIFIER_EGAL_ENTIER(r.alertes.nb, 2);
    if (r.alertes.nb == 2) {
        VERIFIER_EGAL_TEXTE(r.alertes.liste[1].couche, "sentinelle");
        VERIFIER_EGAL_TEXTE(r.alertes.liste[1].regle, "couches_manquantes");
        VERIFIER_EGAL_ENTIER(r.alertes.liste[1].gravite, GRAV_HAUTE);
        VERIFIER_EGAL_TEXTE(r.alertes.liste[1].detail, "couches manquantes : pj, masquage");
    }
    securite_liberer(&r);

    /* Sans relance possible : la quarantaine tout de suite. */
    rapport(&r, 0);
    VERIFIER_EGAL_ENTIER(sentinelle_controler(&r, NULL, NULL, &s), SM_OK);
    VERIFIER_EGAL_ENTIER(s.verdict, SENTINELLE_QUARANTAINE);
    VERIFIER_EGAL_ENTIER(s.relances, 0);
    VERIFIER_EGAL_ENTIER(s.manquantes, SECURITE_TOUTES);
    VERIFIER_EGAL_TEXTE(r.statut, "quarantaine");
    VERIFIER_EGAL_ENTIER(r.alertes.nb, 1);
    if (r.alertes.nb == 1)
        VERIFIER_EGAL_TEXTE(r.alertes.liste[0].detail,
                            "couches manquantes : porte, pj, expediteur, extraction, masquage");
    securite_liberer(&r);
}

/* La relance échoue (mémoire) : l'erreur remonte, l'e-mail est à reprendre plus tard, et le
 * verdict n'est jamais « OK ». */
static void test_sentinelle_relance_en_echec(void)
{
    RapportSecurite r;
    rapport(&r, SECURITE_PORTE);
    Relance x = { 0, SECURITE_TOUTES, SM_ERR_MEMOIRE };
    ResultatSentinelle s;
    VERIFIER_EGAL_ENTIER(sentinelle_controler(&r, relancer, &x, &s), SM_ERR_MEMOIRE);
    VERIFIER_EGAL_ENTIER(s.verdict, SENTINELLE_QUARANTAINE);
    VERIFIER_EGAL_ENTIER(s.relances, 1);
    VERIFIER_EGAL_ENTIER(x.appels, 1);
    securite_liberer(&r);
}

static void test_sentinelle_arguments(void)
{
    RapportSecurite r;
    rapport(&r, SECURITE_TOUTES);
    ResultatSentinelle s;
    VERIFIER_EGAL_ENTIER(sentinelle_controler(NULL, NULL, NULL, &s), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(s.verdict, SENTINELLE_QUARANTAINE);
    VERIFIER_EGAL_ENTIER(sentinelle_controler(&r, NULL, NULL, NULL), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(sentinelle_manquantes(NULL), SECURITE_TOUTES);
    VERIFIER_EGAL_ENTIER(sentinelle_manquantes(&r), 0);
    securite_liberer(&r);
}

/* Avec la vraie chaîne : securite_analyser pose toutes les couches ; un rapport abîmé est
 * réparé par une relance qui refait l'analyse. */
typedef struct {
    Arene       *a;
    const Email *e;
    int          appels;
} RelanceVraie;

static int relancer_vraie(void *contexte, RapportSecurite *r)
{
    RelanceVraie *x = contexte;
    x->appels++;
    securite_liberer(r);
    return securite_analyser(x->a, x->e, NULL, r);
}

static void test_sentinelle_avec_securite_analyser(void)
{
    Chaine brut;
    chaine_init(&brut);
    VERIFIER_EGAL_ENTIER(mt_courriel(&brut, MT_ENTETES_SCOLARITE, "Le DS aura lieu jeudi.", NULL, NULL, 0), 0);
    Email *e = NULL;
    VERIFIER_EGAL_ENTIER(mime_analyser((const unsigned char *)brut.donnees, brut.taille, &e), SM_OK);
    Arene *a = arene_creer(0);
    if (e != NULL && a != NULL) {
        RapportSecurite r;
        VERIFIER_EGAL_ENTIER(securite_analyser(a, e, NULL, &r), SM_OK);
        RelanceVraie x = { a, e, 0 };
        ResultatSentinelle s;
        VERIFIER_EGAL_ENTIER(sentinelle_controler(&r, relancer_vraie, &x, &s), SM_OK);
        VERIFIER_EGAL_ENTIER(s.verdict, SENTINELLE_OK);
        VERIFIER_EGAL_ENTIER(x.appels, 0);

        r.couches &= ~SECURITE_EXTRACTION;   /* couche sautée (défaut simulé) */
        VERIFIER_EGAL_ENTIER(sentinelle_controler(&r, relancer_vraie, &x, &s), SM_OK);
        VERIFIER_EGAL_ENTIER(s.verdict, SENTINELLE_RELANCE_OK);
        VERIFIER_EGAL_ENTIER(x.appels, 1);
        VERIFIER_EGAL_ENTIER(r.couches, SECURITE_TOUTES);
        VERIFIER_EGAL_TEXTE(r.statut, "recu");
        securite_liberer(&r);
    }
    arene_liberer(a);
    email_liberer(e);
    chaine_liberer(&brut);
}

void suite_sentinelle(void)
{
    LANCER(test_sentinelle_toutes_les_couches);
    LANCER(test_sentinelle_relance_reparatrice);
    LANCER(test_sentinelle_quarantaine);
    LANCER(test_sentinelle_relance_en_echec);
    LANCER(test_sentinelle_arguments);
    LANCER(test_sentinelle_avec_securite_analyser);
}
