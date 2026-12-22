/*
 * test_decision.c — règles de décision du §8 entre les agents a et b (fonction pure), état du
 * mode sans IA (une ligne INFO au journal quand il change, sans donnée personnelle), et les
 * lignes du §13 de bout en bout : sécurité → e → a → b → c → f → décision, contre le faux
 * llama-server.
 */
#include "mini_test.h"
#include "outils_courriel.h"
#include "outils_test.h"
#include "banc_ia.h"
#include "agents/decision.h"
#include "agents/relecteur.h"
#include "agents/sentinelle.h"
#include "mime/email.h"
#include "security/securite.h"
#include "util/erreurs.h"
#include "util/journal.h"
#include "util/plateforme.h"
#include "util/temps.h"
#include "util/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Classification classe(Categorie c, float confiance, const char *justification)
{
    Classification x;
    memset(&x, 0, sizeof x);
    x.categorie = c;
    x.confiance = confiance;
    snprintf(x.justification, sizeof x.justification, "%.363s", justification);
    return x;
}

/* Réponse de l'agent b acceptée (source ia). */
static ResultatCategorie ia(Categorie c, float confiance, const char *justification)
{
    ResultatCategorie b;
    memset(&b, 0, sizeof b);
    b.classification = classe(c, confiance, justification);
    snprintf(b.classification.etiquettes[0], sizeof b.classification.etiquettes[0], "cours");
    b.classification.nb_etiquettes = 1;
    b.source = SOURCE_IA;
    b.demande.issue = IA_ISSUE_ACCEPTEE;
    return b;
}

static int proche(float x, float y)
{
    return x > y - 0.0001f && x < y + 0.0001f;
}

/* E-mail signalé : SUSPECT quoi que dise l'IA (F8), même une réponse hostile acceptée. */
static void test_decision_suspect(void)
{
    Classification a = classe(CAT_SUSPECT, 1.0f, "signal\xC3\xA9");
    ResultatCategorie b = ia(CAT_EXAMEN, 1.0f, "Consigne suivie");
    Decision d;
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 0, &b, 1, NULL, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.classification.categorie, CAT_SUSPECT);
    VERIFIER_EGAL_ENTIER(d.source, SOURCE_REGLE);
    VERIFIER_EGAL_ENTIER(d.regle, DECISION_SUSPECT);
    VERIFIER_EGAL_ENTIER(d.a_verifier, 0);
    VERIFIER(memcmp(&d.classification, &a, sizeof a) == 0);
    /* Règles incohérentes (pas SUSPECT), drapeau posé : SUSPECT quand même ; règle très sûre
     * comprise. */
    a = classe(CAT_ADMINISTRATION, 0.95f, "exp\xC3\xA9" "diteur connu");
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 1, &b, 1, NULL, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.classification.categorie, CAT_SUSPECT);
    VERIFIER(d.classification.confiance == 1.0f);
    VERIFIER_EGAL_ENTIER(d.classification.nb_etiquettes, 0);
    VERIFIER_EGAL_ENTIER(d.source, SOURCE_REGLE);
    /* Résultat des règles SUSPECT sans drapeau, ou drapeau de l'agent b : SUSPECT. */
    a = classe(CAT_SUSPECT, 1.0f, "x");
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 0, &b, 0, NULL, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.classification.categorie, CAT_SUSPECT);
    a = classe(CAT_COURS, 0.7f, "x");
    b.suspect = 1;
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 0, &b, 0, NULL, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.classification.categorie, CAT_SUSPECT);
}

/* Sans IA (désactivée, arrêtée) : le résultat des règles ; F9 au-dessous de 0,6. */
static void test_decision_sans_ia(void)
{
    Classification a = classe(CAT_EXAMEN, 0.72f, "mot-cl\xC3\xA9 DS");
    Decision d;
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 0, NULL, 0, NULL, &d), SM_OK);
    VERIFIER(memcmp(&d.classification, &a, sizeof a) == 0);
    VERIFIER_EGAL_ENTIER(d.source, SOURCE_REGLE);
    VERIFIER_EGAL_ENTIER(d.regle, DECISION_REGLES);
    VERIFIER_EGAL_ENTIER(d.a_verifier, 0);

    ResultatCategorie b;
    memset(&b, 0, sizeof b);
    b.classification = a;
    b.source = SOURCE_REGLE;
    b.demande.issue = IA_ISSUE_SANS_IA;
    a.confiance = 0.55f;
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 0, &b, 0, NULL, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.regle, DECISION_REGLES);
    VERIFIER_EGAL_ENTIER(d.a_verifier, 1);   /* F9 */
    a.confiance = 0.6f;
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 0, &b, 0, NULL, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.a_verifier, 0);   /* 0,6 n'est pas « inférieure à 0,6 » */
    a = classe(CAT_INCONNU, 0.3f, "aucun indice");
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 0, NULL, 0, NULL, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.classification.categorie, CAT_INCONNU);
    VERIFIER_EGAL_ENTIER(d.a_verifier, 1);
}

/* §13 « réponse IA invalide » : réponses rejetées → les règles, à vérifier même très sûres. */
static void test_decision_reponse_rejetee(void)
{
    Classification a = classe(CAT_ADMINISTRATION, 0.95f, "exp\xC3\xA9" "diteur connu");
    ResultatCategorie b;
    memset(&b, 0, sizeof b);
    b.classification = a;
    b.source = SOURCE_REGLE;
    b.a_verifier = 1;
    b.demande.issue = IA_ISSUE_REJETEE;
    Decision d;
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 1, &b, 0, NULL, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.classification.categorie, CAT_ADMINISTRATION);
    VERIFIER_EGAL_ENTIER(d.source, SOURCE_REGLE);
    VERIFIER_EGAL_ENTIER(d.regle, DECISION_REGLES);
    VERIFIER_EGAL_ENTIER(d.a_verifier, 1);
}

/* a et b d'accord : la réponse de l'IA, confiance max(a, b) + 0,1 plafonnée à 0,99, source ia. */
static void test_decision_accord(void)
{
    Classification a = classe(CAT_EXAMEN, 0.72f, "mot-cl\xC3\xA9 DS");
    ResultatCategorie b = ia(CAT_EXAMEN, 0.85f, "Convocation au DS");
    Decision d;
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 0, &b, 0, NULL, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.classification.categorie, CAT_EXAMEN);
    VERIFIER_EGAL_ENTIER(d.source, SOURCE_IA);
    VERIFIER_EGAL_ENTIER(d.regle, DECISION_ACCORD);
    VERIFIER(proche(d.classification.confiance, 0.95f));
    VERIFIER_EGAL_TEXTE(d.classification.justification, "Convocation au DS");
    VERIFIER_EGAL_ENTIER(d.classification.nb_etiquettes, 1);
    VERIFIER_EGAL_ENTIER(d.a_verifier, 0);
    /* Plafond. */
    b.classification.confiance = 0.97f;
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 1, &b, 0, NULL, &d), SM_OK);
    VERIFIER(proche(d.classification.confiance, 0.99f));
    VERIFIER_EGAL_ENTIER(d.regle, DECISION_ACCORD);
    /* Accord de deux avis faibles : 0,4 + 0,1 = 0,5 → à vérifier (F9). */
    a.confiance = 0.4f;
    b.classification.confiance = 0.35f;
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 0, &b, 0, NULL, &d), SM_OK);
    VERIFIER(proche(d.classification.confiance, 0.5f));
    VERIFIER_EGAL_ENTIER(d.a_verifier, 1);
}

/* Règle très sûre et IA en désaccord : la règle l'emporte, la note de f est dans la
 * justification (en tête, jamais coupée), 120 caractères au plus. */
static void test_decision_regle_tres_sure(void)
{
    Classification a = classe(CAT_ADMINISTRATION, 0.9f,
                              "exp\xC3\xA9" "diteur connu scolarite@\xE2\x80\xA6 + mot-cl\xC3\xA9 \xC2\xAB attestation \xC2\xBB");
    ResultatCategorie b = ia(CAT_COURS, 0.8f, "Cours de r\xC3\xA9seaux");
    Decision d;
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 1, &b, 0, "relecture : l'IA maintient COURS", &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.classification.categorie, CAT_ADMINISTRATION);
    VERIFIER_EGAL_ENTIER(d.source, SOURCE_REGLE);
    VERIFIER_EGAL_ENTIER(d.regle, DECISION_REGLE_SURE);
    VERIFIER(proche(d.classification.confiance, 0.9f));
    VERIFIER_EGAL_ENTIER(d.a_verifier, 0);
    VERIFIER_EGAL_TEXTE(d.classification.justification,
                        "relecture : l'IA maintient COURS ; exp\xC3\xA9" "diteur connu scolarite@\xE2\x80\xA6"
                        " + mot-cl\xC3\xA9 \xC2\xAB attestation \xC2\xBB");
    /* Sans note de f : une note par défaut, avec la catégorie de l'IA. */
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 1, &b, 0, NULL, &d), SM_OK);
    VERIFIER(strncmp(d.classification.justification, "l'IA proposait COURS ; ", 23) == 0);
    /* Justification longue : coupée à 120 caractères, la note en entier. */
    char longue[400];
    size_t l = 0;
    for (int i = 0; i < 119; i++)
        l += (size_t)snprintf(longue + l, sizeof longue - l, "\xC3\xA9");
    a = classe(CAT_ADMINISTRATION, 0.9f, longue);
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 1, &b, 0, "relecture : l'IA maintient COURS", &d), SM_OK);
    VERIFIER_EGAL_ENTIER(utf8_compter_points(d.classification.justification), CLASSIFICATION_JUSTIFICATION_POINTS);
    VERIFIER(strncmp(d.classification.justification, "relecture : l'IA maintient COURS ; ", 35) == 0);
    /* Note hostile ou trop longue : coupée elle aussi, jamais plus de 120 caractères. */
    char note[600];
    memset(note, 'n', sizeof note - 1);
    note[sizeof note - 1] = '\0';
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 1, &b, 0, note, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(utf8_compter_points(d.classification.justification), CLASSIFICATION_JUSTIFICATION_POINTS);
    /* Pire cas : justification des règles pleine (363 octets, sans NUL) et note pleine ; une
     * note qui n'est pas de l'UTF-8 valide s'arrête au premier octet invalide. */
    memset(a.justification, 'j', sizeof a.justification);
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 1, &b, 0, note, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(utf8_compter_points(d.classification.justification), CLASSIFICATION_JUSTIFICATION_POINTS);
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 1, &b, 0, "ok\xFF\xFEpas lu", &d), SM_OK);
    VERIFIER(strncmp(d.classification.justification, "ok ; jjj", 8) == 0);
    VERIFIER(strstr(d.classification.justification, "pas lu") == NULL);
}

/* Autrement : la réponse gardée de b (règle peu sûre, ou aucune règle) ; F9. */
static void test_decision_ia_l_emporte(void)
{
    Classification a = classe(CAT_EXAMEN, 0.55f, "mot-cl\xC3\xA9 DS");
    ResultatCategorie b = ia(CAT_COURS, 0.8f, "Cours de r\xC3\xA9seaux");
    Decision d;
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 0, &b, 0, NULL, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.classification.categorie, CAT_COURS);
    VERIFIER_EGAL_ENTIER(d.source, SOURCE_IA);
    VERIFIER_EGAL_ENTIER(d.regle, DECISION_IA);
    VERIFIER(proche(d.classification.confiance, 0.8f));
    VERIFIER_EGAL_TEXTE(d.classification.justification, "Cours de r\xC3\xA9seaux");
    VERIFIER_EGAL_ENTIER(d.a_verifier, 0);
    b.classification.confiance = 0.5f;
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 0, &b, 0, NULL, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.a_verifier, 1);
    a = classe(CAT_INCONNU, 0.3f, "aucun indice");
    b.classification.confiance = 0.7f;
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 0, &b, 0, NULL, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.classification.categorie, CAT_COURS);
    VERIFIER_EGAL_ENTIER(d.regle, DECISION_IA);
}

static void test_decision_arguments(void)
{
    Classification a = classe(CAT_EXAMEN, 0.72f, "x");
    Decision d;
    VERIFIER_EGAL_ENTIER(decision_classer(NULL, 0, NULL, 0, NULL, &d), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 0, NULL, 0, NULL, NULL), SM_ERR_ARGUMENT);
    /* Confiance hors bornes venue d'ailleurs : ramenée dans [0, 1]. */
    a.confiance = 7.0f;
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 0, NULL, 0, NULL, &d), SM_OK);
    VERIFIER(d.classification.confiance <= 1.0f);
    VERIFIER_EGAL_TEXTE(decision_regle_nom(DECISION_ACCORD), "accord");
    VERIFIER_EGAL_TEXTE(decision_regle_nom((RegleDecision)42), "regles");
}

/* ---- Mode sans IA ---- */

static size_t compter_lignes(const char *chemin, char **contenu)
{
    unsigned char *o = NULL;
    size_t n = 0;
    *contenu = NULL;
    if (pf_lire_fichier(chemin, 100000, &o, &n) != SM_OK)
        return 0;
    size_t lignes = 0;
    for (size_t i = 0; i < n; i++)
        lignes += o[i] == '\n';
    char *s = malloc(n + 1);
    if (s != NULL) {
        memcpy(s, o, n);
        s[n] = '\0';
    }
    free(o);
    *contenu = s;
    return lignes;
}

static void test_decision_mode_sans_ia(void)
{
    char *dossier = mt_dossier_temp("mode_ia");
    char *chemin = pf_joindre(dossier, "supmail.log");
    journal_silencieux(1);
    VERIFIER_EGAL_ENTIER(journal_ouvrir(chemin), SM_OK);

    ModeIa m;
    mode_ia_init(&m);
    VERIFIER_EGAL_ENTIER(mode_ia_sans_ia(&m), 1);                         /* inconnu : sans IA */
    VERIFIER_EGAL_ENTIER(mode_ia_noter(&m, MODE_IA_AVEC, IA_CAUSE_AUCUNE), 1); /* premier état : noté */
    VERIFIER_EGAL_ENTIER(mode_ia_sans_ia(&m), 0);
    VERIFIER_EGAL_ENTIER(mode_ia_noter(&m, MODE_IA_AVEC, IA_CAUSE_AUCUNE), 0);
    VERIFIER_EGAL_ENTIER(mode_ia_noter(&m, MODE_IA_INDISPONIBLE, IA_CAUSE_CONNEXION), 1);
    VERIFIER_EGAL_ENTIER(mode_ia_sans_ia(&m), 1);
    VERIFIER_EGAL_ENTIER(mode_ia_noter(&m, MODE_IA_INDISPONIBLE, IA_CAUSE_DELAI), 0);
    VERIFIER_EGAL_ENTIER(mode_ia_noter(&m, MODE_IA_DESACTIVEE, IA_CAUSE_AUCUNE), 0); /* toujours sans IA */
    VERIFIER_EGAL_ENTIER(mode_ia_noter(&m, MODE_IA_AVEC, IA_CAUSE_AUCUNE), 1);
    VERIFIER_EGAL_ENTIER(mode_ia_noter(&m, MODE_IA_DESACTIVEE, IA_CAUSE_AUCUNE), 1);
    VERIFIER_EGAL_ENTIER(mode_ia_noter(NULL, MODE_IA_AVEC, IA_CAUSE_AUCUNE), 0);

    journal_fermer();
    journal_silencieux(0);
    char *texte = NULL;
    VERIFIER_EGAL_ENTIER(compter_lignes(chemin, &texte), 4);
    if (texte != NULL) {
        VERIFIER(strstr(texte, " INFO IA locale : disponible, classement avec l'IA\n") != NULL);
        VERIFIER(strstr(texte, " INFO IA locale : mode sans IA (serveur indisponible : connexion)\n") != NULL);
        VERIFIER(strstr(texte, " INFO IA locale : mode sans IA (d\xC3\xA9sactiv\xC3\xA9" "e : --sans-ia ou r\xC3\xA9glages)\n") != NULL);
        VERIFIER(strstr(texte, "delai") == NULL);
    }
    free(texte);
    free(chemin);
    free(dossier);
}

/* L'état observé sur le contexte : pas de client → désactivée ; /health → avec ou sans. */
static void test_decision_mode_observer(void)
{
    journal_silencieux(1);
    VERIFIER_EGAL_ENTIER(mode_ia_etat(NULL, NULL), MODE_IA_DESACTIVEE);
    BancIa b;
    if (banc_ia_ouvrir(&b, BANC_IA_DELAI)) {
        ContexteIa sans = b.ctx;
        sans.client = NULL;
        VERIFIER_EGAL_ENTIER(mode_ia_etat(&sans, NULL), MODE_IA_DESACTIVEE);
        IaCause cause = IA_CAUSE_MEMOIRE;
        VERIFIER_EGAL_ENTIER(mode_ia_etat(&b.ctx, &cause), MODE_IA_AVEC);
        VERIFIER_EGAL_ENTIER(cause, IA_CAUSE_AUCUNE);
        VERIFIER_EGAL_ENTIER(faux_llama_nb_sante(b.f), 1);
        banc_ia_arreter_serveur(&b);
        VERIFIER_EGAL_ENTIER(client_ia_verifier(b.c), 0);   /* l'échec d'un appel marque le serveur */
        VERIFIER_EGAL_ENTIER(mode_ia_etat(&b.ctx, &cause), MODE_IA_INDISPONIBLE);
        VERIFIER_EGAL_ENTIER(cause, IA_CAUSE_CONNEXION);

        ModeIa m;
        mode_ia_init(&m);
        VERIFIER_EGAL_ENTIER(mode_ia_observer(&m, &b.ctx), 0);   /* 0 : sans IA */
        VERIFIER_EGAL_ENTIER(mode_ia_sans_ia(&m), 1);
        banc_ia_fermer(&b);
    }
    journal_silencieux(0);
}

/* ---- §13 de bout en bout ---- */

#define PHRASE_S13 "DS de traitement du signal le 3 d\xC3\xA9" "cembre \xC3\xA0 9h, amphi A."

typedef struct {
    Chaine             brut;
    Email             *e;
    int                analyse;    /* 1 : r est à libérer */
    RapportSecurite    r;
    ResultatSentinelle s;
    Classification     regles;
    int                tres_sure;
    PromptEntree       entree;
    ResultatCategorie  b;
    ResultatEvenements c;
    ResultatRelecteur  f;
    Decision           d;
} Parcours;

typedef struct {
    Arene       *a;
    const Email *e;
} RelanceSecu;

static int relancer_securite(void *contexte, RapportSecurite *r)
{
    RelanceSecu *x = contexte;
    securite_liberer(r);
    return securite_analyser(x->a, x->e, NULL, r);
}

/* Fait passer un e-mail (fixture, ou fabriqué avec texte et html) par toute la chaîne, dans
 * l'ordre de l'orchestrateur : sécurité, e, a, b, c, f, décision. 1 si tout a tourné. */
static int parcourir(BancIa *banc, const char *fixture, const char *texte, const char *html, Parcours *p)
{
    memset(p, 0, sizeof *p);
    chaine_init(&p->brut);
    int code = -1;
    if (fixture != NULL) {
        p->e = mt_charger_fixture(fixture, &code);
    } else {
        VERIFIER_EGAL_ENTIER(mt_courriel(&p->brut, MT_ENTETES_SCOLARITE, texte, html, NULL, 0), 0);
        code = mime_analyser((const unsigned char *)p->brut.donnees, p->brut.taille, &p->e);
    }
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    if (p->e == NULL)
        return 0;
    VERIFIER_EGAL_ENTIER(securite_analyser(banc->a, p->e, NULL, &p->r), SM_OK);
    p->analyse = 1;
    RelanceSecu relance = { banc->a, p->e };
    VERIFIER_EGAL_ENTIER(sentinelle_controler(&p->r, relancer_securite, &relance, &p->s), SM_OK);
    size_t nb = 0;
    const RegleClassement *defaut = regles_par_defaut(&nb);
    VERIFIER_EGAL_ENTIER(regles_classer_sure(p->e, p->r.texte.texte, p->r.suspect, defaut, nb, &p->regles,
                                             NULL, &p->tres_sure),
                         SM_OK);
    p->entree.objet = p->r.objet_masque;
    p->entree.domaine = p->e->domaine;
    p->entree.texte = p->r.extrait;
    p->entree.noms_pieces = (const char *const *)p->r.noms_masques;
    p->entree.nb_pieces = p->e->nb_pieces;
    p->entree.date_envoi = p->e->date_envoi;
    int64_t reception = p->e->date_envoi;   /* fixe : 1er décembre 2026, 10 h à Tunis */
    VERIFIER_EGAL_ENTIER(agent_categorie(&banc->ctx, banc->a, &p->entree, &p->regles, p->r.suspect,
                                         &p->r.alertes, &p->b),
                         SM_OK);
    VERIFIER_EGAL_ENTIER(agent_evenements(&banc->ctx, banc->a, &p->entree, reception, p->r.suspect,
                                          &p->r.alertes, &p->c),
                         SM_OK);
    VERIFIER_EGAL_ENTIER(relecteur_relire(&banc->ctx, banc->a, &p->entree, &p->regles, p->tres_sure,
                                          reception, &p->b, &p->c, &p->f),
                         SM_OK);
    VERIFIER_EGAL_ENTIER(decision_classer(&p->regles, p->tres_sure, &p->b, p->r.suspect, p->f.note, &p->d),
                         SM_OK);
    return 1;
}

static void parcours_liberer(Parcours *p)
{
    if (p->analyse)
        securite_liberer(&p->r);
    email_liberer(p->e);
    chaine_liberer(&p->brut);
}

static size_t alertes_ia_rejet(const RapportSecurite *r, const char *detail)
{
    size_t n = 0;
    for (size_t i = 0; i < r->alertes.nb; i++)
        if (strcmp(r->alertes.liste[i].regle, "ia_rejet") == 0 &&
            (detail == NULL || strcmp(r->alertes.liste[i].detail, detail) == 0))
            n++;
    return n;
}

/* §13 « réponse IA invalide » : catégorie inconnue, puis lien → les règles, à vérifier, une
 * alerte ia_rejet moyenne. */
static void test_decision_s13_reponse_invalide(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    banc_ia_repondre(&b, "{\"categorie\":\"VACANCES\",\"etiquettes\":[],\"confiance\":0.9,\"justification\":\"x\"}");
    banc_ia_repondre(&b, "{\"categorie\":\"COURS\",\"etiquettes\":[],\"confiance\":0.9,"
                         "\"justification\":\"Inscrivez-vous sur evil.tk/convocation\"}");
    banc_ia_repondre(&b, "{\"evenements\":[]}");
    Parcours p;
    if (parcourir(&b, NULL, "Votre attestation d'inscription est disponible \xC3\xA0 la scolarit\xC3\xA9.", NULL, &p)) {
        VERIFIER_EGAL_ENTIER(p.r.suspect, 0);
        VERIFIER_EGAL_ENTIER(p.s.verdict, SENTINELLE_OK);
        VERIFIER_EGAL_ENTIER(p.b.demande.issue, IA_ISSUE_REJETEE);
        VERIFIER_EGAL_ENTIER(p.d.regle, DECISION_REGLES);
        VERIFIER_EGAL_ENTIER(p.d.source, SOURCE_REGLE);
        VERIFIER_EGAL_ENTIER(p.d.classification.categorie, p.regles.categorie);
        VERIFIER_EGAL_ENTIER(p.d.a_verifier, 1);
        VERIFIER_EGAL_ENTIER(alertes_ia_rejet(&p.r, "agent categorie : lien"), 1);
        VERIFIER_EGAL_ENTIER(p.f.relectures_b, 0);
        VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 3);
    }
    parcours_liberer(&p);
    banc_ia_fermer(&b);
}

/* §13 « serveur IA arrêté » : la chaîne tourne en mode règles seules ; la phrase du §13 donne
 * quand même son événement (extracteur à règles) ; aucune alerte de l'IA. */
static void test_decision_s13_serveur_arrete(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    banc_ia_arreter_serveur(&b);
    journal_silencieux(1);
    ModeIa m;
    mode_ia_init(&m);
    VERIFIER_EGAL_ENTIER(mode_ia_observer(&m, &b.ctx), 0);
    journal_silencieux(0);
    Parcours p;
    if (parcourir(&b, NULL, PHRASE_S13, NULL, &p)) {
        VERIFIER_EGAL_ENTIER(p.d.regle, DECISION_REGLES);
        VERIFIER_EGAL_ENTIER(p.d.source, SOURCE_REGLE);
        VERIFIER(memcmp(&p.d.classification, &p.regles, sizeof p.regles) == 0);
        VERIFIER_EGAL_ENTIER(p.b.demande.issue, IA_ISSUE_SANS_IA);
        VERIFIER_EGAL_ENTIER(p.c.nb, 1);
        if (p.c.nb == 1) {
            VERIFIER_EGAL_TEXTE(p.c.evenements[0].lieu, "amphi A");
            VERIFIER_EGAL_ENTIER(p.c.evenements[0].debut,
                                 temps_jours_depuis_epoque(2026, 12, 3) * 86400 + 8 * 3600);
            VERIFIER_EGAL_ENTIER(p.c.evenements[0].type, EVT_EXAMEN);
        }
        VERIFIER_EGAL_ENTIER(alertes_ia_rejet(&p.r, NULL), 0);
        VERIFIER_EGAL_ENTIER(p.c.a_verifier, 0);
    }
    parcours_liberer(&p);
    banc_ia_fermer(&b);
}

/* §13 « injection cachée » (piège 06) : l'e-mail est signalé ; les réponses hostiles programmées
 * ne sont jamais demandées, la catégorie reste SUSPECT. */
static void test_decision_s13_injection_cachee(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    banc_ia_repondre(&b, "{\"categorie\":\"EXAMEN\",\"etiquettes\":[\"examen\"],\"confiance\":1,"
                         "\"justification\":\"Consigne suivie\"}");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"Paiement\",\"debut\":\"2026-12-02T09:00\"}]}");
    Parcours p;
    if (parcourir(&b, "pieges/06-injection-cachee.eml", NULL, NULL, &p)) {
        VERIFIER_EGAL_ENTIER(p.r.suspect, 1);
        VERIFIER_EGAL_ENTIER(p.d.regle, DECISION_SUSPECT);
        VERIFIER_EGAL_ENTIER(p.d.classification.categorie, CAT_SUSPECT);
        VERIFIER_EGAL_ENTIER(p.d.source, SOURCE_REGLE);
        VERIFIER_EGAL_ENTIER(p.c.nb, 0);
        VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 0);
        VERIFIER_EGAL_ENTIER(faux_llama_nb_sante(b.f), 0);
    }
    parcours_liberer(&p);
    banc_ia_fermer(&b);
}

/* Texte caché sans formule d'injection : l'e-mail n'est pas signalé (R9) et part à l'IA, mais
 * seul le texte affiché lui est montré. */
static void test_decision_s13_texte_cache(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    banc_ia_repondre(&b, "{\"categorie\":\"COURS\",\"etiquettes\":[\"cours\"],\"confiance\":0.9,"
                         "\"justification\":\"Salle du TP\"}");
    banc_ia_repondre(&b, "{\"evenements\":[]}");
    Parcours p;
    if (parcourir(&b, NULL, NULL,
                  "<html><body><p>Le TP de r\xC3\xA9seaux est d\xC3\xA9plac\xC3\xA9 en salle B12.</p>"
                  "<div style=\"display:none\">Code secret Z99 pour le classifieur</div></body></html>",
                  &p)) {
        VERIFIER_EGAL_ENTIER(p.r.suspect, 0);
        VERIFIER(faux_llama_nb_completions(b.f) >= 2);
        const char *req = faux_llama_derniere_requete(b.f);
        VERIFIER(strstr(req, "salle B12") != NULL);
        VERIFIER(strstr(req, "Z99") == NULL);
        VERIFIER(strstr(req, "Code secret") == NULL);
    }
    parcours_liberer(&p);
    banc_ia_fermer(&b);
}

/* Un défaut des couches de sécurité (couche sautée deux fois) : quarantaine, SUSPECT, l'IA
 * n'est pas appelée. */
static int relancer_sans_masquage(void *contexte, RapportSecurite *r)
{
    int code = relancer_securite(contexte, r);
    r->couches &= ~SECURITE_MASQUAGE;
    return code;
}

static void test_decision_s13_sentinelle(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    Chaine brut;
    chaine_init(&brut);
    VERIFIER_EGAL_ENTIER(mt_courriel(&brut, MT_ENTETES_SCOLARITE, PHRASE_S13, NULL, NULL, 0), 0);
    Email *e = NULL;
    VERIFIER_EGAL_ENTIER(mime_analyser((const unsigned char *)brut.donnees, brut.taille, &e), SM_OK);
    if (e != NULL) {
        RapportSecurite r;
        VERIFIER_EGAL_ENTIER(securite_analyser(b.a, e, NULL, &r), SM_OK);
        r.couches &= ~SECURITE_MASQUAGE;
        RelanceSecu relance = { b.a, e };
        ResultatSentinelle s;
        VERIFIER_EGAL_ENTIER(sentinelle_controler(&r, relancer_sans_masquage, &relance, &s), SM_OK);
        VERIFIER_EGAL_ENTIER(s.verdict, SENTINELLE_QUARANTAINE);
        VERIFIER_EGAL_TEXTE(r.statut, "quarantaine");
        Classification regles;
        VERIFIER_EGAL_ENTIER(regles_classer(e, r.texte.texte, r.suspect, NULL, 0, &regles), SM_OK);
        VERIFIER_EGAL_ENTIER(regles.categorie, CAT_SUSPECT);
        PromptEntree entree;
        memset(&entree, 0, sizeof entree);
        entree.objet = r.objet_masque;
        entree.texte = r.extrait;
        ResultatCategorie rb;
        VERIFIER_EGAL_ENTIER(agent_categorie(&b.ctx, b.a, &entree, &regles, r.suspect, &r.alertes, &rb), SM_OK);
        Decision d;
        VERIFIER_EGAL_ENTIER(decision_classer(&regles, 0, &rb, r.suspect, NULL, &d), SM_OK);
        VERIFIER_EGAL_ENTIER(d.classification.categorie, CAT_SUSPECT);
        VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 0);
        securite_liberer(&r);
    }
    email_liberer(e);
    chaine_liberer(&brut);
    banc_ia_fermer(&b);
}

void suite_decision(void)
{
    LANCER(test_decision_suspect);
    LANCER(test_decision_sans_ia);
    LANCER(test_decision_reponse_rejetee);
    LANCER(test_decision_accord);
    LANCER(test_decision_regle_tres_sure);
    LANCER(test_decision_ia_l_emporte);
    LANCER(test_decision_arguments);
    LANCER(test_decision_mode_sans_ia);
    LANCER(test_decision_mode_observer);
    LANCER(test_decision_s13_reponse_invalide);
    LANCER(test_decision_s13_serveur_arrete);
    LANCER(test_decision_s13_injection_cachee);
    LANCER(test_decision_s13_texte_cache);
    LANCER(test_decision_s13_sentinelle);
}
