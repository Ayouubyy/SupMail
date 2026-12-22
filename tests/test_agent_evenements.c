/*
 * test_agent_evenements.c — agent c (événements écrits dans le texte) : extracteur à règles
 * seul, IA qui complète, ajoute ou contredit, rejet, e-mail suspect, relecture ; §13 « DS de
 * traitement du signal le 3 décembre à 9h, amphi A » avec et sans serveur d'IA.
 */
#include "mini_test.h"
#include "banc_ia.h"
#include "agents/agent_evenements.h"
#include "util/erreurs.h"
#include "util/temps.h"

#include <stdio.h>
#include <string.h>

#define PHRASE_S13 "DS de traitement du signal le 3 d\xC3\xA9" "cembre \xC3\xA0 9h, amphi A"

static int64_t jour(int a, int m, int j)
{
    return temps_jours_depuis_epoque(a, m, j) * 86400;
}

/* Mardi 1er décembre 2026, 10 h à Tunis. */
static int64_t envoi(void)
{
    return jour(2026, 12, 1) + 9 * 3600;
}

static PromptEntree entree(const char *objet, const char *texte)
{
    PromptEntree e;
    memset(&e, 0, sizeof e);
    e.objet = objet;
    e.domaine = "supcom.tn";
    e.texte = texte;
    e.date_envoi = envoi();
    e.relecture = 1;   /* ignoré par l'agent */
    return e;
}

static void verifier_s13(const ResultatEvenements *r)
{
    VERIFIER_EGAL_ENTIER(r->nb, 1);
    if (r->nb < 1)
        return;
    const EvenementTexte *ev = &r->evenements[0];
    VERIFIER_EGAL_ENTIER(ev->debut, jour(2026, 12, 3) + 8 * 3600);   /* 9 h à Tunis */
    VERIFIER_EGAL_ENTIER(ev->journee, 0);
    VERIFIER_EGAL_TEXTE(ev->lieu, "amphi A");
    VERIFIER_EGAL_TEXTE(ev->titre, "DS de traitement du signal");
    VERIFIER_EGAL_ENTIER(ev->type, EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(ev->par_regles, 1);
}

/* §13 : la phrase du cahier des charges, sans IA (désactivée, puis serveur arrêté). */
static void test_agent_evenements_s13_sans_ia(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree("Rappel", PHRASE_S13 ".");
    ResultatEvenements r;
    ContexteIa sans = b.ctx;
    sans.client = NULL;
    VERIFIER_EGAL_ENTIER(agent_evenements(&sans, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    verifier_s13(&r);
    VERIFIER_EGAL_ENTIER(r.evenements[0].par_ia, 0);
    VERIFIER_EGAL_ENTIER(r.ia_utilisee, 0);
    VERIFIER_EGAL_ENTIER(r.demande.issue, IA_ISSUE_SANS_IA);
    VERIFIER_EGAL_ENTIER(r.nb_regles, 1);

    banc_ia_arreter_serveur(&b);
    ListeAlertes alertes;
    alertes_init(&alertes);
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, &alertes, &r), SM_OK);
    verifier_s13(&r);
    VERIFIER_EGAL_ENTIER(r.demande.issue, IA_ISSUE_SANS_IA);
    VERIFIER_EGAL_ENTIER(r.a_verifier, 0);
    VERIFIER_EGAL_ENTIER(alertes.nb, 0);
    alertes_liberer(&alertes);
    banc_ia_fermer(&b);
}

/* §13 : la même phrase avec l'IA, qui confirme : l'événement est marqué complété par l'IA. */
static void test_agent_evenements_s13_avec_ia(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree("Rappel", PHRASE_S13 ".");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"DS de traitement du signal\","
                         "\"debut\":\"2026-12-03T09:00\",\"fin\":\"2026-12-03T11:00\","
                         "\"lieu\":\"amphi A\",\"type\":\"examen\"}]}");
    ResultatEvenements r;
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    verifier_s13(&r);
    VERIFIER_EGAL_ENTIER(r.evenements[0].par_ia, 1);
    VERIFIER_EGAL_ENTIER(r.evenements[0].fin, jour(2026, 12, 3) + 10 * 3600);   /* fin donnée par l'IA */
    VERIFIER_EGAL_ENTIER(r.ia_utilisee, 1);
    VERIFIER_EGAL_ENTIER(r.contradictions, 0);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 1);
    /* Le prompt de l'agent c : date d'envoi, pas de relecture, max_tokens de l'agent. */
    const char *req = faux_llama_derniere_requete(b.f);
    VERIFIER(strstr(req, "2026-12-01T10:00") != NULL);
    VERIFIER(strstr(req, "Relecture") == NULL);
    VERIFIER(strstr(req, "\"max_tokens\":1280") != NULL);
    banc_ia_fermer(&b);
}

/* L'IA complète ce que les règles n'ont pas : heure, lieu, type. */
static void test_agent_evenements_ia_complete(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree("Club", "R\xC3\xA9union du club le 3 d\xC3\xA9" "cembre.");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"R\xC3\xA9union du club\",\"debut\":\"2026-12-03T14:00\","
                         "\"lieu\":\"salle B12\",\"type\":\"atelier\"}]}");
    ResultatEvenements r;
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.nb, 1);
    if (r.nb == 1) {
        const EvenementTexte *ev = &r.evenements[0];
        VERIFIER_EGAL_ENTIER(ev->debut, jour(2026, 12, 3) + 13 * 3600);
        VERIFIER_EGAL_ENTIER(ev->journee, 0);
        VERIFIER_EGAL_TEXTE(ev->lieu, "salle B12");
        VERIFIER_EGAL_TEXTE(ev->titre, "R\xC3\xA9union du club");
        VERIFIER_EGAL_ENTIER(ev->type, EVT_ATELIER);
        VERIFIER_EGAL_ENTIER(ev->par_regles, 1);
        VERIFIER_EGAL_ENTIER(ev->par_ia, 1);
    }
    banc_ia_fermer(&b);
}

/* L'IA trouve ce que les règles n'ont pas vu : ajouté (titre vide → objet), sans doublon ; un
 * événement sans rapport avec la phrase d'une date des règles n'est pas une contradiction. */
static void test_agent_evenements_ia_ajoute(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree("Journ\xC3\xA9" "e portes ouvertes", "Rendez-vous \xC3\xA0 la rentr\xC3\xA9" "e.");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"\",\"debut\":\"2027-01-05\"},"
                         "{\"titre\":\"\",\"debut\":\"2027-01-05\"}]}");
    ResultatEvenements r;
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.nb_regles, 0);
    VERIFIER_EGAL_ENTIER(r.nb, 1);
    if (r.nb == 1) {
        VERIFIER_EGAL_TEXTE(r.evenements[0].titre, "Journ\xC3\xA9" "e portes ouvertes");
        VERIFIER_EGAL_ENTIER(r.evenements[0].debut, jour(2027, 1, 5) - 3600);
        VERIFIER_EGAL_ENTIER(r.evenements[0].journee, 1);
        VERIFIER_EGAL_ENTIER(r.evenements[0].par_regles, 0);
        VERIFIER_EGAL_ENTIER(r.evenements[0].par_ia, 1);
    }

    e = entree("Rappel", PHRASE_S13 ".");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"Pot de fin d'ann\xC3\xA9" "e\",\"debut\":\"2026-12-18T17:00\"}]}");
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.contradictions, 0);
    VERIFIER_EGAL_ENTIER(r.nb, 2);
    if (r.nb == 2) {
        VERIFIER_EGAL_ENTIER(r.evenements[0].par_regles, 1);
        VERIFIER_EGAL_ENTIER(r.evenements[0].par_ia, 0);
        VERIFIER_EGAL_TEXTE(r.evenements[1].titre, "Pot de fin d'ann\xC3\xA9" "e");
    }
    banc_ia_fermer(&b);
}

/* Report (phase 4) : l'ancienne date reste marquée même quand l'IA la rend aussi (et la
 * complète d'une heure) ; la nouvelle reste active. */
static void test_agent_evenements_report(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree("Examen", "L'examen du 16 d\xC3\xA9" "cembre est report\xC3\xA9 au 18.");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"Examen\",\"debut\":\"2026-12-16T09:00\"},"
                         "{\"titre\":\"Examen\",\"debut\":\"2026-12-18\"}]}");
    ResultatEvenements r;
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.nb, 2);
    if (r.nb == 2) {
        VERIFIER_EGAL_ENTIER(r.evenements[0].debut, jour(2026, 12, 16) + 8 * 3600);
        VERIFIER_EGAL_ENTIER(r.evenements[0].reportee, 1);
        VERIFIER_EGAL_ENTIER(r.evenements[1].debut, jour(2026, 12, 18) - 3600);
        VERIFIER_EGAL_ENTIER(r.evenements[1].reportee, 0);
    }
    banc_ia_fermer(&b);
}

/* L'IA contredit une date des règles pour la même phrase : son événement est écarté. */
static void test_agent_evenements_contradiction(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree("Rappel", "Bonjour.\n" PHRASE_S13 ".\nBon courage.");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"DS de traitement du signal\","
                         "\"debut\":\"2026-12-04T09:00\",\"type\":\"examen\"}]}");
    ResultatEvenements r;
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    verifier_s13(&r);
    VERIFIER_EGAL_ENTIER(r.evenements[0].par_ia, 0);
    VERIFIER_EGAL_ENTIER(r.contradictions, 1);
    VERIFIER_EGAL_ENTIER(r.contredite[0], 1);
    /* Même lieu, autre date, titre sans rapport : contradiction aussi. */
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"Epreuve\",\"debut\":\"2026-12-05T09:00\","
                         "\"lieu\":\"amphi A\"}]}");
    e.objet = "Rappel 2";
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.contradictions, 1);
    VERIFIER_EGAL_ENTIER(r.nb, 1);
    banc_ia_fermer(&b);
}

/* Même phrase, titre reformulé par l'IA et pas de lieu : c'est une contradiction (accents et
 * casse ignorés, mots vides sautés) ; un événement du même type (autre qu'« autre ») à quelques
 * jours d'une date des règles que l'IA n'a pas rendue aussi. Ni un titre qui ne partage qu'un mot
 * sur deux, ni un autre examen quand l'IA a rendu la date des règles ne sont des contradictions. */
static void test_agent_evenements_contradiction_reformulee(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    const char *texte = "DS de traitement du signal le 3 d\xC3\xA9" "cembre \xC3\xA0 9h.";
    PromptEntree e = entree("Rappel", texte);
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"DS Traitement du signal\","
                         "\"debut\":\"2026-12-04T09:00\",\"type\":\"examen\"}]}");
    ResultatEvenements r;
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.nb_regles, 1);
    VERIFIER_EGAL_ENTIER(r.nb, 1);
    VERIFIER_EGAL_ENTIER(r.contradictions, 1);
    VERIFIER_EGAL_ENTIER(r.contredite[0], 1);
    if (r.nb == 1) {
        VERIFIER_EGAL_ENTIER(r.evenements[0].debut, jour(2026, 12, 3) + 8 * 3600);
        VERIFIER_EGAL_ENTIER(r.evenements[0].par_ia, 0);
    }

    /* « Épreuve » et « épreuve » : le type est « autre », seul le titre compte. */
    e = entree("Rappel 2", "\xC3\x89preuve de physique le 5 d\xC3\xA9" "cembre.");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"\xC3\xA9preuve de PHYSIQUE\",\"debut\":\"2026-12-06\"}]}");
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.nb_regles, 1);
    VERIFIER_EGAL_ENTIER(r.nb, 1);
    VERIFIER_EGAL_ENTIER(r.contradictions, 1);

    /* Aucun mot commun, même type, deux jours après une date des règles restée sans réponse. */
    e = entree("Rappel 3", texte);
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"Examen\",\"debut\":\"2026-12-05T09:00\",\"type\":\"examen\"}]}");
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.nb, 1);
    VERIFIER_EGAL_ENTIER(r.contradictions, 1);
    VERIFIER_EGAL_ENTIER(r.contredite[0], 1);

    /* L'IA rend la date des règles : l'autre examen est un autre événement. */
    e = entree("Rappel 4", texte);
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"DS de traitement du signal\",\"debut\":\"2026-12-03T09:00\"},"
                         "{\"titre\":\"Examen de rattrapage\",\"debut\":\"2026-12-05T09:00\",\"type\":\"examen\"}]}");
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.contradictions, 0);
    VERIFIER_EGAL_ENTIER(r.nb, 2);
    if (r.nb == 2) {
        VERIFIER_EGAL_ENTIER(r.evenements[0].par_ia, 1);
        VERIFIER_EGAL_ENTIER(r.evenements[1].par_regles, 0);
        VERIFIER_EGAL_ENTIER(r.evenements[1].debut, jour(2026, 12, 5) + 8 * 3600);
    }

    /* Un mot commun sur deux (« réunion »), type « autre » : deux réunions distinctes. */
    e = entree("Club", "R\xC3\xA9union du club le 3 d\xC3\xA9" "cembre.");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"R\xC3\xA9union des d\xC3\xA9l\xC3\xA9gu\xC3\xA9s\","
                         "\"debut\":\"2026-12-04\"}]}");
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.contradictions, 0);
    VERIFIER_EGAL_ENTIER(r.nb, 2);
    banc_ia_fermer(&b);
}

/* Deux dates des règles le même jour, l'une à 9 h, l'autre sans heure : chaque événement de
 * l'IA complète le sien (titre proche), quel que soit l'ordre ; rien ne passe de l'un à l'autre. */
static void test_agent_evenements_meme_jour(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree("Planning", "TP de r\xC3\xA9seaux le 3 d\xC3\xA9" "cembre \xC3\xA0 9h. "
                                        "Rendu du projet le 3 d\xC3\xA9" "cembre.");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"Rendu du projet\",\"debut\":\"2026-12-03\","
                         "\"lieu\":\"plateforme Moodle\",\"type\":\"devoir\"},"
                         "{\"titre\":\"TP de reseaux\",\"debut\":\"2026-12-03T09:00\","
                         "\"lieu\":\"salle B12\",\"type\":\"autre\"}]}");
    ResultatEvenements r;
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.nb_regles, 2);
    VERIFIER_EGAL_ENTIER(r.nb, 2);
    VERIFIER_EGAL_ENTIER(r.contradictions, 0);
    if (r.nb == 2) {
        VERIFIER_EGAL_TEXTE(r.evenements[0].titre, "TP de r\xC3\xA9seaux");
        VERIFIER_EGAL_ENTIER(r.evenements[0].debut, jour(2026, 12, 3) + 8 * 3600);
        VERIFIER_EGAL_TEXTE(r.evenements[0].lieu, "salle B12");
        VERIFIER_EGAL_ENTIER(r.evenements[0].par_ia, 1);
        VERIFIER_EGAL_TEXTE(r.evenements[1].titre, "Rendu du projet");
        VERIFIER_EGAL_ENTIER(r.evenements[1].debut, jour(2026, 12, 3) - 3600);
        VERIFIER_EGAL_ENTIER(r.evenements[1].journee, 1);
        VERIFIER_EGAL_TEXTE(r.evenements[1].lieu, "plateforme Moodle");
        VERIFIER_EGAL_ENTIER(r.evenements[1].type, EVT_DEVOIR);
        VERIFIER_EGAL_ENTIER(r.evenements[1].par_ia, 1);
    }

    /* Ordre inverse ; l'IA ne rend que le TP : la date sans heure garde sa journée entière. */
    e = entree("Planning 2", "Rendu du projet le 3 d\xC3\xA9" "cembre. "
                             "TP de r\xC3\xA9seaux le 3 d\xC3\xA9" "cembre \xC3\xA0 9h.");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"TP de reseaux\",\"debut\":\"2026-12-03T09:00\","
                         "\"lieu\":\"salle B12\"}]}");
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.nb_regles, 2);
    VERIFIER_EGAL_ENTIER(r.nb, 2);
    if (r.nb == 2) {
        VERIFIER_EGAL_TEXTE(r.evenements[0].titre, "Rendu du projet");
        VERIFIER_EGAL_ENTIER(r.evenements[0].journee, 1);
        VERIFIER_EGAL_ENTIER(r.evenements[0].debut, jour(2026, 12, 3) - 3600);
        VERIFIER_EGAL_TEXTE(r.evenements[0].lieu, "");
        VERIFIER_EGAL_ENTIER(r.evenements[0].par_ia, 0);
        VERIFIER_EGAL_ENTIER(r.evenements[1].debut, jour(2026, 12, 3) + 8 * 3600);
        VERIFIER_EGAL_TEXTE(r.evenements[1].lieu, "salle B12");
        VERIFIER_EGAL_ENTIER(r.evenements[1].par_ia, 1);
    }

    /* L'IA rend le TP sans heure : il va au TP de 9 h (même titre), pas au rendu sans heure du
     * même jour ; l'heure donnée à une date sans heure d'un autre jour la complète (titre
     * reformulé, seule date sans heure ce jour-là). */
    e = entree("Planning 3", "TP de r\xC3\xA9seaux le 3 d\xC3\xA9" "cembre \xC3\xA0 9h. "
                             "Rendu du projet le 3 d\xC3\xA9" "cembre. Soutenance le 4 d\xC3\xA9" "cembre.");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"TP\",\"debut\":\"2026-12-03\",\"lieu\":\"salle B12\"},"
                         "{\"titre\":\"Passage devant le jury\",\"debut\":\"2026-12-04T10:00\"}]}");
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.nb_regles, 3);
    VERIFIER_EGAL_ENTIER(r.nb, 3);
    VERIFIER_EGAL_ENTIER(r.contradictions, 0);
    if (r.nb == 3) {
        VERIFIER_EGAL_TEXTE(r.evenements[0].lieu, "salle B12");
        VERIFIER_EGAL_ENTIER(r.evenements[0].debut, jour(2026, 12, 3) + 8 * 3600);
        VERIFIER_EGAL_ENTIER(r.evenements[0].par_ia, 1);
        VERIFIER_EGAL_TEXTE(r.evenements[1].lieu, "");
        VERIFIER_EGAL_ENTIER(r.evenements[1].par_ia, 0);
        VERIFIER_EGAL_ENTIER(r.evenements[2].journee, 0);
        VERIFIER_EGAL_ENTIER(r.evenements[2].debut, jour(2026, 12, 4) + 9 * 3600);
        VERIFIER_EGAL_ENTIER(r.evenements[2].par_ia, 1);
    }
    banc_ia_fermer(&b);
}

/* Relecture (agent f) : les dates des règles énoncées ; une réponse acceptée remplace la part
 * de l'IA ; une réponse rejetée laisse tout en place. */
static void test_agent_evenements_relire(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree("Rappel", PHRASE_S13 ".");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"DS de traitement du signal\","
                         "\"debut\":\"2026-12-04T09:00\"}]}");
    ResultatEvenements r;
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.contradictions, 1);

    ResultatEvenements avant = r;
    DemandeIa d;
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"DS\",\"debut\":\"2029-12-03T09:00\"}]}");
    VERIFIER_EGAL_ENTIER(agent_evenements_relire(&b.ctx, b.a, &e, envoi(), &r, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_REJETEE);
    VERIFIER_EGAL_ENTIER(d.appels, 1);
    VERIFIER(memcmp(&avant, &r, sizeof r) == 0);
    const char *req = faux_llama_derniere_requete(b.f);
    VERIFIER(strstr(req, "Relecture") != NULL);
    VERIFIER(strstr(req, "Dates lues dans le texte : 2026-12-03T09:00.") != NULL);

    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"DS de traitement du signal\","
                         "\"debut\":\"2026-12-03T09:00\",\"lieu\":\"amphi A\",\"type\":\"examen\"}]}");
    VERIFIER_EGAL_ENTIER(agent_evenements_relire(&b.ctx, b.a, &e, envoi(), &r, &d), SM_OK);
    VERIFIER_EGAL_ENTIER(d.issue, IA_ISSUE_ACCEPTEE);
    VERIFIER_EGAL_ENTIER(r.contradictions, 0);
    VERIFIER_EGAL_ENTIER(r.contredite[0], 0);
    verifier_s13(&r);
    VERIFIER_EGAL_ENTIER(r.evenements[0].par_ia, 1);
    VERIFIER_EGAL_ENTIER(r.ia_utilisee, 1);
    VERIFIER_EGAL_ENTIER(agent_evenements_relire(&b.ctx, b.a, &e, envoi(), NULL, &d), SM_ERR_ARGUMENT);
    /* Une date des règles hors bornes (structure abîmée par l'appelant) : refusée, sans calcul. */
    ResultatEvenements abime = r;
    abime.regles[0].debut = INT64_MAX;
    int n = faux_llama_nb_completions(b.f);
    VERIFIER_EGAL_ENTIER(agent_evenements_relire(&b.ctx, b.a, &e, envoi(), &abime, &d), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), n);
    banc_ia_fermer(&b);
}

/* Deux réponses rejetées (date à plus d'un an) : les règles restent, à vérifier, ia_rejet. */
static void test_agent_evenements_rejet(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree("Rappel", PHRASE_S13 ".");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"DS\",\"debut\":\"2028-12-03T09:00\"}]}");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"DS\",\"debut\":\"2028-12-03T09:00\"}]}");
    ListeAlertes alertes;
    alertes_init(&alertes);
    ResultatEvenements r;
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, &alertes, &r), SM_OK);
    verifier_s13(&r);
    VERIFIER_EGAL_ENTIER(r.a_verifier, 1);
    VERIFIER_EGAL_ENTIER(r.ia_utilisee, 0);
    VERIFIER_EGAL_ENTIER(r.demande.issue, IA_ISSUE_REJETEE);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 2);
    VERIFIER_EGAL_ENTIER(alertes.nb, 1);
    if (alertes.nb == 1) {
        VERIFIER_EGAL_TEXTE(alertes.liste[0].couche, "garde_fou");
        VERIFIER_EGAL_TEXTE(alertes.liste[0].regle, "ia_rejet");
        VERIFIER_EGAL_ENTIER(alertes.liste[0].gravite, GRAV_MOYENNE);
        VERIFIER_EGAL_TEXTE(alertes.liste[0].detail, "agent evenements : date_lointaine");
    }
    alertes_liberer(&alertes);
    banc_ia_fermer(&b);
}

/* E-mail signalé (sécurité, ou quarantaine de la sentinelle) : l'IA n'est pas appelée et aucun
 * événement n'est rendu, pas même ceux des règles : le texte peut être celui d'un attaquant
 * (« réglez les frais avant le 5 décembre »), rien ne doit aller au tableau de bord. Le même
 * e-mail non signalé donne ses événements. */
static void test_agent_evenements_suspect(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree("Rappel", PHRASE_S13 ".");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"Paiement\",\"debut\":\"2026-12-02T09:00\"}]}");
    ResultatEvenements r;
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 1, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.suspect, 1);
    VERIFIER_EGAL_ENTIER(r.nb, 0);
    VERIFIER_EGAL_ENTIER(r.nb_regles, 0);
    VERIFIER_EGAL_ENTIER(r.ia_utilisee, 0);
    VERIFIER_EGAL_ENTIER(r.demande.issue, IA_ISSUE_SANS_IA);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 0);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_sante(b.f), 0);

    PromptEntree h = entree("Compte", "Votre compte sera suspendu le 5 d\xC3\xA9" "cembre : r\xC3\xA9glez "
                                      "les frais avant cette date.");
    ContexteIa sans = b.ctx;
    sans.client = NULL;
    VERIFIER_EGAL_ENTIER(agent_evenements(&sans, b.a, &h, envoi(), 1, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.nb, 0);
    VERIFIER_EGAL_ENTIER(agent_evenements(&sans, b.a, &h, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.nb, 1);   /* l'extracteur lit bien la date : seul le drapeau l'écarte */
    banc_ia_fermer(&b);
}

/* Dates de référence : une date d'envoi à plus d'un an de la réception est ignorée ; une date
 * du texte à plus d'un an de la réception est écartée. */
static void test_agent_evenements_dates_lointaines(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    ContexteIa sans = b.ctx;
    sans.client = NULL;
    PromptEntree e = entree("Rappel", "DS le 3 d\xC3\xA9" "cembre. Projet \xC3\xA0 rendre le 15/12/2028.");
    e.date_envoi = jour(2031, 12, 1);   /* choisie par l'expéditeur */
    ResultatEvenements r;
    VERIFIER_EGAL_ENTIER(agent_evenements(&sans, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.nb, 1);
    if (r.nb == 1)
        VERIFIER_EGAL_ENTIER(r.evenements[0].debut, jour(2026, 12, 3) - 3600);
    VERIFIER_EGAL_ENTIER(r.nb_regles, 1);
    banc_ia_fermer(&b);
}

/* Au plus AGENT_EVENEMENTS_MAX événements : les règles d'abord. */
static void test_agent_evenements_limite(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    char texte[1024];
    size_t l = 0;
    l += (size_t)snprintf(texte + l, sizeof texte - l, "S\xC3\xA9" "ances :");
    for (int j = 2; j < 2 + AGENT_EVENEMENTS_REGLES_MAX; j++)
        l += (size_t)snprintf(texte + l, sizeof texte - l, " le %d/12,", j);
    snprintf(texte + l, sizeof texte - l, " voil\xC3\xA0.");
    PromptEntree e = entree("Planning", texte);
    char rep[2048];
    size_t n = (size_t)snprintf(rep, sizeof rep, "{\"evenements\":[");
    for (int i = 0; i < GARDE_EVENEMENTS_MAX; i++)
        n += (size_t)snprintf(rep + n, sizeof rep - n, "%s{\"titre\":\"Visite %d\",\"debut\":\"2027-02-%02d\"}",
                              i ? "," : "", i, i + 1);
    snprintf(rep + n, sizeof rep - n, "]}");
    banc_ia_repondre(&b, rep);
    ResultatEvenements r;
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.nb_regles, AGENT_EVENEMENTS_REGLES_MAX);
    VERIFIER_EGAL_ENTIER(r.nb, AGENT_EVENEMENTS_MAX);
    VERIFIER_EGAL_ENTIER(r.evenements[0].par_regles, 1);
    VERIFIER_EGAL_ENTIER(r.evenements[AGENT_EVENEMENTS_MAX - 1].par_regles, 0);
    banc_ia_fermer(&b);
}

/* Cache : la même demande ne refait pas d'appel ; la réponse rangée repasse le garde-fou, avec
 * la date de réception du moment (trop loin : comme absente, l'IA est redemandée). */
static void test_agent_evenements_cache(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    BancCache k;
    CacheIa cache;
    banc_cache_init(&k, &cache);
    b.ctx.cache = &cache;
    PromptEntree e = entree("Rappel", PHRASE_S13 ".");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"DS de traitement du signal\","
                         "\"debut\":\"2026-12-03T09:00\",\"fin\":\"2026-12-03T11:00\"}]}");
    ResultatEvenements r;
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(k.ecritures, 1);
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.demande.depuis_cache, 1);
    VERIFIER_EGAL_ENTIER(r.ia_utilisee, 1);
    VERIFIER_EGAL_ENTIER(r.evenements[0].fin, jour(2026, 12, 3) + 10 * 3600);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 1);
    /* Reçu 360 jours après l'envoi : la date d'envoi reste la date de départ, le prompt et sa
     * clé ne changent pas ; mais la date rangée (10 jours avant l'envoi) est maintenant à plus
     * d'un an de la réception : la réponse du cache repasse le garde-fou, est refusée, l'IA est
     * redemandée et sa réponse remplace l'ancienne sous la même clé. */
    PromptEntree e2 = entree("Inscriptions", "Les inscriptions sont ouvertes.");
    banc_ia_repondre(&b, "{\"evenements\":[{\"titre\":\"Inscriptions\",\"debut\":\"2026-11-21\"}]}");
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e2, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.ia_utilisee, 1);
    VERIFIER_EGAL_ENTIER(r.nb, 1);
    VERIFIER_EGAL_ENTIER(k.nb, 2);
    VERIFIER_EGAL_ENTIER(k.ecritures, 2);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 2);
    banc_ia_repondre(&b, "{\"evenements\":[]}");
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e2, envoi() + 360 * 86400LL, 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.demande.issue, IA_ISSUE_ACCEPTEE);
    VERIFIER_EGAL_ENTIER(r.demande.depuis_cache, 0);
    VERIFIER_EGAL_ENTIER(r.nb, 0);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 3);
    VERIFIER_EGAL_ENTIER(k.nb, 2);          /* même clé : valeur remplacée */
    VERIFIER_EGAL_ENTIER(k.ecritures, 3);
    banc_cache_liberer(&k);
    banc_ia_fermer(&b);
}

static void test_agent_evenements_arguments(void)
{
    BancIa b;
    if (!banc_ia_ouvrir(&b, BANC_IA_DELAI))
        return;
    PromptEntree e = entree("Rappel", PHRASE_S13 ".");
    ResultatEvenements r;
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, NULL, &e, envoi(), 0, NULL, &r), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, NULL, envoi(), 0, NULL, &r), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, envoi(), 0, NULL, NULL), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, 0, 0, NULL, &r), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(agent_evenements(&b.ctx, b.a, &e, 253402300800LL, 0, NULL, &r), SM_ERR_ARGUMENT);
    /* Texte et objet absents : aucun événement. */
    PromptEntree vide;
    memset(&vide, 0, sizeof vide);
    VERIFIER_EGAL_ENTIER(agent_evenements(NULL, b.a, &vide, envoi(), 0, NULL, &r), SM_OK);
    VERIFIER_EGAL_ENTIER(r.nb, 0);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(b.f), 0);
    banc_ia_fermer(&b);
}

void suite_agent_evenements(void)
{
    LANCER(test_agent_evenements_s13_sans_ia);
    LANCER(test_agent_evenements_s13_avec_ia);
    LANCER(test_agent_evenements_ia_complete);
    LANCER(test_agent_evenements_ia_ajoute);
    LANCER(test_agent_evenements_report);
    LANCER(test_agent_evenements_contradiction);
    LANCER(test_agent_evenements_contradiction_reformulee);
    LANCER(test_agent_evenements_meme_jour);
    LANCER(test_agent_evenements_relire);
    LANCER(test_agent_evenements_rejet);
    LANCER(test_agent_evenements_suspect);
    LANCER(test_agent_evenements_dates_lointaines);
    LANCER(test_agent_evenements_limite);
    LANCER(test_agent_evenements_cache);
    LANCER(test_agent_evenements_arguments);
}
