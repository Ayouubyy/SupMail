/*
 * test_decision.c — règles de décision du §8 entre les agents a et b (fonction pure) et état du
 * mode sans IA (une ligne INFO au journal quand il change, sans donnée personnelle).
 */
#include "mini_test.h"
#include "outils_test.h"
#include "banc_ia.h"
#include "agents/decision.h"
#include "util/erreurs.h"
#include "util/journal.h"
#include "util/plateforme.h"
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
        VERIFIER(strstr(texte, " INFO IA locale : mode sans IA (d\xC3\xA9sactiv\xC3\xA9" "e dans les r\xC3\xA9glages)\n") != NULL);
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
}
