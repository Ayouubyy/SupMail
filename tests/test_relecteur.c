/*
 * test_relecteur.c — agent f (relecteur), contre le faux llama-server : accord sans relecture,
 * désaccord avec une règle peu sûre (b relu, au plus deux fois, désaccord énoncé), règle très
 * sûre (b n'est pas relu, la note va à la décision), événements de c qui contredisent les
 * règles (c relu, au plus deux fois), sans IA, budget épuisé, e-mail suspect.
 */
#include "mini_test.h"
#include "banc_ia.h"
#include "agents/decision.h"
#include "agents/relecteur.h"
#include "util/erreurs.h"
#include "util/temps.h"

#include <stdio.h>
#include <string.h>

#define REPONSE(cat, conf)                                                                         \
    "{\"categorie\":\"" cat "\",\"etiquettes\":[],\"confiance\":" conf ",\"justification\":\"Avis\"}"

static PromptEntree entree(void)
{
    PromptEntree e;
    memset(&e, 0, sizeof e);
    e.objet = "Rappel";
    e.domaine = "supcom.tn";
    e.texte = "DS de traitement du signal le 3 d\xC3\xA9" "cembre \xC3\xA0 9h, amphi A.\n"
              "TP de r\xC3\xA9seaux le 10 d\xC3\xA9" "cembre \xC3\xA0 14h, salle B12.";
    e.date_envoi = temps_jours_depuis_epoque(2026, 12, 1) * 86400 + 9 * 3600;
    return e;
}

static int64_t reception(void)
{
    return temps_jours_depuis_epoque(2026, 12, 1) * 86400 + 9 * 3600;
}

static Classification regles(Categorie c, float confiance)
{
    Classification x;
    memset(&x, 0, sizeof x);
    x.categorie = c;
    x.confiance = confiance;
    snprintf(x.justification, sizeof x.justification, "mot-cl\xC3\xA9 DS");
    return x;
}

/* Résultat de l'agent b : réponse de l'IA acceptée. */
static ResultatCategorie b_ia(Categorie c)
{
    ResultatCategorie b;
    memset(&b, 0, sizeof b);
    b.classification.categorie = c;
    b.classification.confiance = 0.8f;
    b.source = SOURCE_IA;
    b.demande.issue = IA_ISSUE_ACCEPTEE;
    return b;
}

static void test_relecteur_accord(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree();
    Classification a = regles(CAT_EXAMEN, 0.55f);
    ResultatCategorie rb = b_ia(CAT_EXAMEN);
    ResultatRelecteur f;
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, &e, &a, 0, reception(), &rb, NULL, &f), SM_OK);
    VERIFIER_EGAL_ENTIER(f.relectures_b, 0);
    VERIFIER_EGAL_ENTIER(f.relectures_c, 0);
    VERIFIER_EGAL_ENTIER(f.desaccord, 0);
    VERIFIER_EGAL_TEXTE(f.note, "");
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 0);
    /* Les règles sans avis (INCONNU) ou b sans IA : rien à relire. */
    a = regles(CAT_INCONNU, 0.3f);
    rb = b_ia(CAT_COURS);
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, &e, &a, 0, reception(), &rb, NULL, &f), SM_OK);
    VERIFIER_EGAL_ENTIER(f.relectures_b, 0);
    a = regles(CAT_EXAMEN, 0.55f);
    rb.source = SOURCE_REGLE;
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, &e, &a, 0, reception(), &rb, NULL, &f), SM_OK);
    VERIFIER_EGAL_ENTIER(f.relectures_b, 0);
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, &e, &a, 0, reception(), NULL, NULL, &f), SM_OK);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 0);
    banc_ia_fermer(&b);
}

/* Règle peu sûre, b en désaccord : b est relu avec le désaccord énoncé et se range aux règles. */
static void test_relecteur_b_se_range(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree();
    Classification a = regles(CAT_EXAMEN, 0.55f);
    ResultatCategorie rb = b_ia(CAT_COURS);
    banc_ia_repondre(&b, REPONSE("EXAMEN", "0.7"));
    ResultatRelecteur f;
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, &e, &a, 0, reception(), &rb, NULL, &f), SM_OK);
    VERIFIER_EGAL_ENTIER(f.relectures_b, 1);
    VERIFIER_EGAL_ENTIER(f.desaccord, 0);
    VERIFIER_EGAL_ENTIER(f.ia_initiale, CAT_COURS);
    VERIFIER_EGAL_ENTIER(rb.classification.categorie, CAT_EXAMEN);
    VERIFIER_EGAL_ENTIER(rb.source, SOURCE_IA);
    VERIFIER_EGAL_TEXTE(f.note, "relecture : l'IA rejoint les r\xC3\xA8gles (EXAMEN)");
    const char *req = faux_llama_derniere_requete(b.f);
    VERIFIER(strstr(req, "dente \\u00e9tait COURS") != NULL || strstr(req, "dente \xC3\xA9tait COURS") != NULL);
    /* Puis la décision : accord. */
    Decision d;
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 0, &rb, 0, f.note, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.regle, DECISION_ACCORD);
    VERIFIER_EGAL_ENTIER(d.classification.categorie, CAT_EXAMEN);
    banc_ia_fermer(&b);
}

/* Le désaccord persiste : deux relectures au plus, puis la décision prend la réponse de b. */
static void test_relecteur_deux_fois_au_plus(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree();
    Classification a = regles(CAT_EXAMEN, 0.55f);
    ResultatCategorie rb = b_ia(CAT_COURS);
    banc_ia_repondre(&b, REPONSE("CLUB", "0.6"));
    banc_ia_repondre(&b, REPONSE("COURS", "0.8"));
    banc_ia_repondre(&b, REPONSE("EXAMEN", "0.9"));   /* jamais demandée */
    ResultatRelecteur f;
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, &e, &a, 0, reception(), &rb, NULL, &f), SM_OK);
    VERIFIER_EGAL_ENTIER(f.relectures_b, RELECTEUR_RELANCES_MAX);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 2);
    VERIFIER_EGAL_ENTIER(f.desaccord, 1);
    VERIFIER_EGAL_ENTIER(rb.classification.categorie, CAT_COURS);
    VERIFIER_EGAL_TEXTE(f.note, "relecture : l'IA maintient COURS");
    /* La seconde relecture énonce la réponse de la première. */
    const char *req = faux_llama_derniere_requete(b.f);
    VERIFIER(strstr(req, "dente \\u00e9tait CLUB") != NULL || strstr(req, "dente \xC3\xA9tait CLUB") != NULL);
    Decision d;
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 0, &rb, 0, f.note, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.regle, DECISION_IA);
    VERIFIER_EGAL_ENTIER(d.classification.categorie, CAT_COURS);
    banc_ia_fermer(&b);
}

/* b confirme sa réponse : pas de seconde relecture (même demande, même réponse). Une relecture
 * rejetée laisse la réponse précédente et compte. */
static void test_relecteur_b_confirme_ou_rejet(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree();
    Classification a = regles(CAT_EXAMEN, 0.55f);
    ResultatCategorie rb = b_ia(CAT_COURS);
    banc_ia_repondre(&b, REPONSE("COURS", "0.9"));
    ResultatRelecteur f;
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, &e, &a, 0, reception(), &rb, NULL, &f), SM_OK);
    VERIFIER_EGAL_ENTIER(f.relectures_b, 1);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 1);
    VERIFIER_EGAL_ENTIER(f.desaccord, 1);
    VERIFIER(rb.classification.confiance > 0.89f);

    rb = b_ia(CAT_COURS);
    e.objet = "Autre objet";
    banc_ia_repondre(&b, "{\"categorie\":\"EXAMEN\",\"etiquettes\":[],\"confiance\":0.9,"
                         "\"justification\":\"voir evil.tk/x\"}");
    banc_ia_repondre(&b, REPONSE("EXAMEN", "0.7"));
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, &e, &a, 0, reception(), &rb, NULL, &f), SM_OK);
    VERIFIER_EGAL_ENTIER(f.relectures_b, 2);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 3);
    VERIFIER_EGAL_ENTIER(rb.classification.categorie, CAT_EXAMEN);
    VERIFIER_EGAL_ENTIER(f.desaccord, 0);
    banc_ia_fermer(&b);
}

/* Règle très sûre : b n'est pas relu ; la note de f va dans la justification, la règle gagne. */
static void test_relecteur_regle_tres_sure(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree();
    Classification a = regles(CAT_ADMINISTRATION, 0.9f);
    ResultatCategorie rb = b_ia(CAT_COURS);
    ResultatRelecteur f;
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, &e, &a, 1, reception(), &rb, NULL, &f), SM_OK);
    VERIFIER_EGAL_ENTIER(f.relectures_b, 0);
    VERIFIER_EGAL_ENTIER(f.desaccord, 1);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 0);
    VERIFIER_EGAL_TEXTE(f.note, "relecture : l'IA proposait COURS");
    Decision d;
    VERIFIER_EGAL_ENTIER(decision_classer(&a, 1, &rb, 0, f.note, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.regle, DECISION_REGLE_SURE);
    VERIFIER_EGAL_ENTIER(d.classification.categorie, CAT_ADMINISTRATION);
    VERIFIER_EGAL_TEXTE(d.classification.justification, "relecture : l'IA proposait COURS ; mot-cl\xC3\xA9 DS");
    banc_ia_fermer(&b);
}

/* Sans IA, serveur arrêté, budget épuisé : aucune relecture, b inchangé. */
static void test_relecteur_sans_ia(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree();
    Classification a = regles(CAT_EXAMEN, 0.55f);
    ResultatCategorie rb = b_ia(CAT_COURS);
    ResultatRelecteur f;
    BudgetIa budget;
    budget_ia_init(&budget, BUDGET_IA_APPEL_MIN_MS - 1);
    ContexteIa pauvre = b.ctx;
    pauvre.budget = &budget;
    VERIFIER_EGAL_ENTIER(relecteur_relire(&pauvre, b.a, &e, &a, 0, reception(), &rb, NULL, &f), SM_OK);
    VERIFIER_EGAL_ENTIER(f.relectures_b, 0);
    VERIFIER_EGAL_ENTIER(f.desaccord, 1);
    VERIFIER_EGAL_ENTIER(rb.classification.categorie, CAT_COURS);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 0);

    VERIFIER_EGAL_ENTIER(relecteur_relire(NULL, b.a, &e, &a, 0, reception(), &rb, NULL, &f), SM_OK);
    VERIFIER_EGAL_ENTIER(f.relectures_b, 0);
    banc_ia_arreter_serveur(&b);
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, &e, &a, 0, reception(), &rb, NULL, &f), SM_OK);
    VERIFIER_EGAL_ENTIER(f.relectures_b, 0);
    VERIFIER_EGAL_ENTIER(rb.classification.categorie, CAT_COURS);
    VERIFIER_EGAL_TEXTE(f.note, "relecture : l'IA proposait COURS");
    banc_ia_fermer(&b);
}

/* Agent c : un événement de l'IA contredit une date des règles ; c est relu, au plus deux fois,
 * et la seconde relecture n'a lieu que si les dates contredites ont changé. */
static void test_relecteur_evenements(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree();
    ResultatEvenements rc;
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"DS de traitement du signal\",\"debut\":\"2026-12-04T09:00\"}]}");
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, reception(), 0, NULL, &rc), SM_OK);
    VERIFIER_EGAL_ENTIER(rc.nb_regles, 2);
    VERIFIER_EGAL_ENTIER(rc.contradictions, 1);
    VERIFIER_EGAL_ENTIER(rc.contredite[0], 1);

    /* 1re relecture : le DS est juste, mais le TP est contredit ; 2e : tout est juste. */
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"DS de traitement du signal\",\"debut\":\"2026-12-03T09:00\"},"
                         "{\"titre\":\"TP\",\"debut\":\"2026-12-11T14:00\",\"lieu\":\"salle B12\"}]}");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"DS de traitement du signal\",\"debut\":\"2026-12-03T09:00\"},"
                         "{\"titre\":\"TP\",\"debut\":\"2026-12-10T14:00\",\"lieu\":\"salle B12\"}]}");
    Classification a = regles(CAT_EXAMEN, 0.9f);
    ResultatRelecteur f;
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, &e, &a, 1, reception(), NULL, &rc, &f), SM_OK);
    VERIFIER_EGAL_ENTIER(f.relectures_c, 2);
    VERIFIER_EGAL_ENTIER(f.relectures_b, 0);
    VERIFIER_EGAL_ENTIER(rc.contradictions, 0);
    VERIFIER_EGAL_ENTIER(rc.nb, 2);
    VERIFIER_EGAL_ENTIER(rc.evenements[0].par_ia, 1);
    VERIFIER_EGAL_ENTIER(rc.evenements[1].par_ia, 1);
    VERIFIER(strstr(faux_llama_derniere_requete(b.f), "2026-12-10T14:00") != NULL);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 3);

    /* L'IA maintient la même date contredite : une seule relecture, les règles l'emportent. */
    e.objet = "Rappel 2";
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"DS de traitement du signal\",\"debut\":\"2026-12-04T09:00\"}]}");
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, reception(), 0, NULL, &rc), SM_OK);
    VERIFIER_EGAL_ENTIER(rc.contradictions, 1);
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"DS de traitement du signal\",\"debut\":\"2026-12-04T09:00\"}]}");
    banc_ia_repondre(&b, "{\"evenements\":[]}");   /* jamais demandée */
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, &e, &a, 1, reception(), NULL, &rc, &f), SM_OK);
    VERIFIER_EGAL_ENTIER(f.relectures_c, 1);
    VERIFIER_EGAL_ENTIER(rc.contradictions, 1);
    VERIFIER_EGAL_ENTIER(rc.nb, 2);
    VERIFIER_EGAL_ENTIER(rc.evenements[0].par_ia, 0);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 5);
    banc_ia_fermer(&b);
}

/* Titre reformulé par l'IA, sans lieu dans le texte : la contradiction est vue, c est relu et
 * sa réponse corrigée complète la date des règles (un seul événement, à la bonne date). */
static void test_relecteur_evenements_reformules(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree();
    e.texte = "DS de traitement du signal le 3 d\xC3\xA9" "cembre \xC3\xA0 9h.";
    ResultatEvenements rc;
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"DS Traitement du signal\","
                         "\"debut\":\"2026-12-04T09:00\",\"type\":\"examen\"}]}");
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, reception(), 0, NULL, &rc), SM_OK);
    VERIFIER_EGAL_ENTIER(rc.contradictions, 1);
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"DS Traitement du signal\","
                         "\"debut\":\"2026-12-03T09:00\",\"type\":\"examen\"}]}");
    Classification a = regles(CAT_EXAMEN, 0.9f);
    ResultatRelecteur f;
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, &e, &a, 1, reception(), NULL, &rc, &f), SM_OK);
    VERIFIER_EGAL_ENTIER(f.relectures_c, 1);
    VERIFIER_EGAL_ENTIER(rc.contradictions, 0);
    VERIFIER_EGAL_ENTIER(rc.nb, 1);
    if (rc.nb == 1) {
        VERIFIER_EGAL_ENTIER(rc.evenements[0].debut, temps_jours_depuis_epoque(2026, 12, 3) * 86400 + 8 * 3600);
        VERIFIER_EGAL_ENTIER(rc.evenements[0].par_ia, 1);
    }
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 2);
    banc_ia_fermer(&b);
}

/* E-mail suspect : rien n'est relu, rien n'est demandé. */
static void test_relecteur_suspect(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree();
    Classification a = regles(CAT_EXAMEN, 0.55f);
    ResultatCategorie rb = b_ia(CAT_COURS);
    rb.suspect = 1;
    ResultatEvenements rc;
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, reception(), 1, NULL, &rc), SM_OK);
    rc.contradictions = 1;   /* incohérent : ignoré quand même */
    ResultatRelecteur f;
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, &e, &a, 0, reception(), &rb, &rc, &f), SM_OK);
    VERIFIER_EGAL_ENTIER(f.relectures_b, 0);
    VERIFIER_EGAL_ENTIER(f.relectures_c, 0);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 0);
    a = regles(CAT_SUSPECT, 1.0f);
    rb.suspect = 0;
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, &e, &a, 0, reception(), &rb, NULL, &f), SM_OK);
    VERIFIER_EGAL_ENTIER(f.relectures_b, 0);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 0);
    banc_ia_fermer(&b);
}

static void test_relecteur_arguments(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree();
    Classification a = regles(CAT_EXAMEN, 0.55f);
    ResultatCategorie rb = b_ia(CAT_COURS);
    ResultatRelecteur f;
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, NULL, &e, &a, 0, reception(), &rb, NULL, &f), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, NULL, &a, 0, reception(), &rb, NULL, &f), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, &e, NULL, 0, reception(), &rb, NULL, &f), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, &e, &a, 0, reception(), &rb, NULL, NULL), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(relecteur_relire(&b.ctx, b.a, &e, &a, 0, 0, &rb, NULL, &f), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 0);
    banc_ia_fermer(&b);
}

void suite_relecteur(void)
{
    LANCER(test_relecteur_accord);
    LANCER(test_relecteur_b_se_range);
    LANCER(test_relecteur_deux_fois_au_plus);
    LANCER(test_relecteur_b_confirme_ou_rejet);
    LANCER(test_relecteur_regle_tres_sure);
    LANCER(test_relecteur_sans_ia);
    LANCER(test_relecteur_evenements);
    LANCER(test_relecteur_evenements_reformules);
    LANCER(test_relecteur_suspect);
    LANCER(test_relecteur_arguments);
}
