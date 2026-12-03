/* test_echeances.c — type d'un événement et priorité d'une échéance (agent d). */
#include "mini_test.h"
#include "agents/echeances.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define JOUR ((int64_t)86400)

static const int64_t MAINTENANT = 1796292000;   /* 2026-12-03T09:20:00Z */

/* Priorité d'une échéance sans durée (fin = debut). */
static Priorite ponctuelle(TypeEvenement t, int64_t debut, int64_t maintenant)
{
    return echeance_priorite(t, debut, debut, maintenant);
}

static void test_echeances_priorite_examen(void)
{
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_EXAMEN, MAINTENANT, MAINTENANT), PRIO_HAUTE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_EXAMEN, MAINTENANT + 3600, MAINTENANT), PRIO_HAUTE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_EXAMEN, MAINTENANT + 3 * JOUR, MAINTENANT), PRIO_HAUTE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_EXAMEN, MAINTENANT + 3 * JOUR + 1, MAINTENANT), PRIO_NORMALE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_EXAMEN, MAINTENANT + 14 * JOUR, MAINTENANT), PRIO_NORMALE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_EXAMEN, MAINTENANT + 14 * JOUR + 1, MAINTENANT), PRIO_BASSE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_EXAMEN, MAINTENANT + 60 * JOUR, MAINTENANT), PRIO_BASSE);
}

static void test_echeances_priorite_devoir(void)
{
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_DEVOIR, MAINTENANT, MAINTENANT), PRIO_HAUTE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_DEVOIR, MAINTENANT + 3 * JOUR, MAINTENANT), PRIO_HAUTE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_DEVOIR, MAINTENANT + 3 * JOUR + 1, MAINTENANT), PRIO_NORMALE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_DEVOIR, MAINTENANT + 7 * JOUR, MAINTENANT), PRIO_NORMALE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_DEVOIR, MAINTENANT + 7 * JOUR + 1, MAINTENANT), PRIO_BASSE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_DEVOIR, MAINTENANT + 10 * JOUR, MAINTENANT), PRIO_BASSE);
}

static void test_echeances_priorite_atelier_autre(void)
{
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_ATELIER, MAINTENANT, MAINTENANT), PRIO_NORMALE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_ATELIER, MAINTENANT + 2 * JOUR, MAINTENANT), PRIO_NORMALE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_ATELIER, MAINTENANT + 2 * JOUR + 1, MAINTENANT), PRIO_BASSE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_AUTRE, MAINTENANT + JOUR, MAINTENANT), PRIO_NORMALE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_AUTRE, MAINTENANT + 2 * JOUR, MAINTENANT), PRIO_NORMALE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_AUTRE, MAINTENANT + 2 * JOUR + 1, MAINTENANT), PRIO_BASSE);
    /* Valeur hors énumération : traitée comme « autre ». */
    VERIFIER_EGAL_ENTIER(ponctuelle((TypeEvenement)99, MAINTENANT + JOUR, MAINTENANT), PRIO_NORMALE);
    VERIFIER_EGAL_ENTIER(ponctuelle((TypeEvenement)-1, MAINTENANT + 5 * JOUR, MAINTENANT), PRIO_BASSE);
}

static void test_echeances_priorite_passe(void)
{
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_EXAMEN, MAINTENANT - 1, MAINTENANT), PRIO_BASSE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_DEVOIR, MAINTENANT - JOUR, MAINTENANT), PRIO_BASSE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_ATELIER, MAINTENANT - 3600, MAINTENANT), PRIO_BASSE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_AUTRE, 0, MAINTENANT), PRIO_BASSE);
}

/* Décision R7 : un événement n'est passé qu'une fois terminé (fin exclue, comme DTEND). Pendant
 * qu'il a lieu, le délai restant est nul. */
static void test_echeances_priorite_en_cours(void)
{
    /* Examen ou rendu sur toute la journée d'aujourd'hui : de minuit à Tunis (23:00Z la veille,
     * soit 10 h 20 avant MAINTENANT) au minuit suivant. */
    int64_t minuit = MAINTENANT - (10 * 3600 + 20 * 60);
    VERIFIER_EGAL_ENTIER(echeance_priorite(EVT_EXAMEN, minuit, minuit + JOUR, MAINTENANT), PRIO_HAUTE);
    VERIFIER_EGAL_ENTIER(echeance_priorite(EVT_DEVOIR, minuit, minuit + JOUR, MAINTENANT), PRIO_HAUTE);
    VERIFIER_EGAL_ENTIER(echeance_priorite(EVT_ATELIER, minuit, minuit + JOUR, MAINTENANT), PRIO_NORMALE);
    VERIFIER_EGAL_ENTIER(echeance_priorite(EVT_DEVOIR, minuit, minuit + JOUR, minuit), PRIO_HAUTE);
    VERIFIER_EGAL_ENTIER(echeance_priorite(EVT_DEVOIR, minuit, minuit + JOUR, minuit + JOUR - 1), PRIO_HAUTE);
    VERIFIER_EGAL_ENTIER(echeance_priorite(EVT_DEVOIR, minuit, minuit + JOUR, minuit + JOUR), PRIO_BASSE);
    /* Examen commencé il y a 10 minutes, fini dans 1 h 50 ; puis fini à l'instant. */
    VERIFIER_EGAL_ENTIER(echeance_priorite(EVT_EXAMEN, MAINTENANT - 600, MAINTENANT + 6600, MAINTENANT), PRIO_HAUTE);
    VERIFIER_EGAL_ENTIER(echeance_priorite(EVT_EXAMEN, MAINTENANT - 7200, MAINTENANT, MAINTENANT), PRIO_BASSE);
    /* À venir : le délai se compte jusqu'au début, la durée n'y change rien. */
    VERIFIER_EGAL_ENTIER(echeance_priorite(EVT_EXAMEN, MAINTENANT + 5 * JOUR, MAINTENANT + 5 * JOUR + 7200, MAINTENANT), PRIO_NORMALE);
    /* Fin antérieure au début (incohérente) : comptée comme fin = debut. */
    VERIFIER_EGAL_ENTIER(echeance_priorite(EVT_EXAMEN, MAINTENANT - 1, MAINTENANT - 3600, MAINTENANT), PRIO_BASSE);
    VERIFIER_EGAL_ENTIER(echeance_priorite(EVT_EXAMEN, MAINTENANT + 3600, 0, MAINTENANT), PRIO_HAUTE);
}

/* Valeurs extrêmes : aucune soustraction ne doit déborder (UBSan le vérifie sous Linux). */
static void test_echeances_priorite_extremes(void)
{
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_EXAMEN, INT64_MAX, INT64_MIN), PRIO_BASSE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_EXAMEN, INT64_MIN, INT64_MAX), PRIO_BASSE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_EXAMEN, INT64_MAX, INT64_MAX), PRIO_HAUTE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_DEVOIR, INT64_MIN + 1, INT64_MIN), PRIO_HAUTE);
    VERIFIER_EGAL_ENTIER(ponctuelle(EVT_AUTRE, INT64_MAX, 0), PRIO_BASSE);
    VERIFIER_EGAL_ENTIER(echeance_priorite(EVT_EXAMEN, INT64_MIN, INT64_MAX, 0), PRIO_HAUTE);
    VERIFIER_EGAL_ENTIER(echeance_priorite(EVT_EXAMEN, INT64_MIN, INT64_MAX, INT64_MAX), PRIO_BASSE);
    VERIFIER_EGAL_ENTIER(echeance_priorite(EVT_AUTRE, INT64_MIN, INT64_MAX, INT64_MAX - 1), PRIO_NORMALE);
    VERIFIER_EGAL_ENTIER(echeance_priorite(EVT_EXAMEN, INT64_MAX, INT64_MIN, INT64_MIN), PRIO_BASSE);
    VERIFIER_EGAL_ENTIER(echeance_priorite(EVT_DEVOIR, INT64_MAX, INT64_MIN, INT64_MAX), PRIO_HAUTE);
}

static void test_echeances_type_titre(void)
{
    VERIFIER_EGAL_ENTIER(evenement_type("Examen de Réseaux", NULL), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type("DS Analyse numérique", NULL), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type("ds", NULL), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type("Contrôle continu", NULL), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type("CONTROLE de probabilités", NULL), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type("Partiel - Électronique", NULL), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type("Session de rattrapage", NULL), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type("Calendrier des examens", NULL), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type("Devoir surveillé n°2", NULL), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type("Midterm exam", NULL), EVT_EXAMEN);

    VERIFIER_EGAL_ENTIER(evenement_type("TP 3 : routage", NULL), EVT_DEVOIR);
    VERIFIER_EGAL_ENTIER(evenement_type("Devoir maison", NULL), EVT_DEVOIR);
    VERIFIER_EGAL_ENTIER(evenement_type("Rendu du projet", NULL), EVT_DEVOIR);
    VERIFIER_EGAL_ENTIER(evenement_type("Remise des rapports", NULL), EVT_DEVOIR);
    VERIFIER_EGAL_ENTIER(evenement_type("Compte rendu TP", NULL), EVT_DEVOIR);
    VERIFIER_EGAL_ENTIER(evenement_type("Date limite : mini-projet", NULL), EVT_DEVOIR);
    VERIFIER_EGAL_ENTIER(evenement_type("Assignment 2 deadline", NULL), EVT_DEVOIR);

    VERIFIER_EGAL_ENTIER(evenement_type("Atelier GDG", NULL), EVT_ATELIER);
    VERIFIER_EGAL_ENTIER(evenement_type("Workshop Flutter", NULL), EVT_ATELIER);
    VERIFIER_EGAL_ENTIER(evenement_type("Formation LaTeX", NULL), EVT_ATELIER);
    VERIFIER_EGAL_ENTIER(evenement_type("SÉANCE d'information", NULL), EVT_ATELIER);
    VERIFIER_EGAL_ENTIER(evenement_type("Ateliers du jeudi", NULL), EVT_ATELIER);

    VERIFIER_EGAL_ENTIER(evenement_type("Réunion du club", NULL), EVT_AUTRE);
    VERIFIER_EGAL_ENTIER(evenement_type("", NULL), EVT_AUTRE);
    VERIFIER_EGAL_ENTIER(evenement_type(NULL, NULL), EVT_AUTRE);
}

/* Mots entiers seulement : « tps » ou « dossier » ne sont pas des mots-clés. */
static void test_echeances_type_mots_entiers(void)
{
    VERIFIER_EGAL_ENTIER(evenement_type("Dossier d'inscription", NULL), EVT_AUTRE);
    VERIFIER_EGAL_ENTIER(evenement_type("Les DSP en pratique", NULL), EVT_AUTRE);
    VERIFIER_EGAL_ENTIER(evenement_type("Steps to follow", NULL), EVT_AUTRE);
    VERIFIER_EGAL_ENTIER(evenement_type("Examinateur", NULL), EVT_AUTRE);
    VERIFIER_EGAL_ENTIER(evenement_type("Remises", NULL), EVT_DEVOIR);
    VERIFIER_EGAL_ENTIER(evenement_type("(DS)", NULL), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type("TP/DS", NULL), EVT_EXAMEN);
}

/* Titres numérotés, l'usage courant à SUP'COM : le numéro collé au mot-clé ne le cache pas. */
static void test_echeances_type_numerote(void)
{
    VERIFIER_EGAL_ENTIER(evenement_type("DS1 Traitement du signal", NULL), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type("DS2 Analyse", NULL), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type("Planning des DS2", NULL), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type("TP3", NULL), EVT_DEVOIR);
    VERIFIER_EGAL_ENTIER(evenement_type("TP2 Réseaux", NULL), EVT_DEVOIR);
    VERIFIER_EGAL_ENTIER(evenement_type("Compte rendu TP2", NULL), EVT_DEVOIR);
    VERIFIER_EGAL_ENTIER(evenement_type("Examen2 de probabilités", NULL), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type("2DS", NULL), EVT_EXAMEN);
    /* Toujours des mots entiers : des lettres collées ne suffisent pas. */
    VERIFIER_EGAL_ENTIER(evenement_type("DSP2 en pratique", NULL), EVT_AUTRE);
    VERIFIER_EGAL_ENTIER(evenement_type("STP1", NULL), EVT_AUTRE);
    /* Alternance lettre/chiffre maximale, accents compris : aucun débordement. */
    VERIFIER_EGAL_ENTIER(evenement_type("a1é2ß3æ4Œ5 ds6", NULL), EVT_EXAMEN);
}

/* Expressions qui ne sont ni un examen ni un devoir (décision R7) : une séance ou un cours de
 * rattrapage est un cours, une remise des diplômes ou des prix une cérémonie. Elles décident
 * pour tout le texte, même s'il cite un autre mot-clé. */
static void test_echeances_type_exclusions(void)
{
    VERIFIER_EGAL_ENTIER(evenement_type("Cérémonie de remise des diplômes – Promotion 2026", NULL), EVT_AUTRE);
    VERIFIER_EGAL_ENTIER(evenement_type("Remise des prix du hackathon", NULL), EVT_AUTRE);
    VERIFIER_EGAL_ENTIER(evenement_type("REMISE DES DIPLOMES", NULL), EVT_AUTRE);
    VERIFIER_EGAL_ENTIER(evenement_type("Cérémonie d'ouverture de l'atelier", NULL), EVT_AUTRE);
    VERIFIER_EGAL_ENTIER(evenement_type("Cérémonies de fin d'année", NULL), EVT_AUTRE);
    VERIFIER_EGAL_ENTIER(evenement_type("Séance de rattrapage – cours d'Électronique", NULL), EVT_AUTRE);
    VERIFIER_EGAL_ENTIER(evenement_type("Séances de rattrapage", NULL), EVT_AUTRE);
    VERIFIER_EGAL_ENTIER(evenement_type("Cours de rattrapage avant l'examen", NULL), EVT_AUTRE);
    /* Le rattrapage d'un examen reste un examen ; la remise d'un travail reste un devoir. */
    VERIFIER_EGAL_ENTIER(evenement_type("Session de rattrapage", NULL), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type("Examen de rattrapage – Réseaux", NULL), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type("Rattrapage DS2", NULL), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type("Remise des rapports", NULL), EVT_DEVOIR);
    /* Une exclusion dans le titre décide : la description n'est pas lue. */
    VERIFIER_EGAL_ENTIER(evenement_type("Cours de rattrapage", "Apportez vos TP"), EVT_AUTRE);
    /* Sans mot-clé dans le titre, la description décide, exclusions comprises. */
    VERIFIER_EGAL_ENTIER(evenement_type("Électronique 2A", "Séance de rattrapage, avant l'examen"), EVT_AUTRE);
    VERIFIER_EGAL_ENTIER(evenement_type("Électronique 2A", "Session de rattrapage"), EVT_EXAMEN);
}

/* L'ordre décide : examen avant devoir avant atelier. */
static void test_echeances_type_ordre(void)
{
    /* Inversé par la décision R7 : une séance de rattrapage est un cours, pas un examen. */
    VERIFIER_EGAL_ENTIER(evenement_type("Séance de rattrapage", NULL), EVT_AUTRE);
    VERIFIER_EGAL_ENTIER(evenement_type("Séance de TP", NULL), EVT_DEVOIR);
    VERIFIER_EGAL_ENTIER(evenement_type("Atelier : préparer le partiel", NULL), EVT_EXAMEN);
}

/* Le titre décide s'il contient un mot-clé, sinon la description. */
static void test_echeances_type_description(void)
{
    VERIFIER_EGAL_ENTIER(evenement_type("Réseaux 2A", "Le contrôle aura lieu en salle B12."), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type(NULL, "Rendu du TP avant minuit"), EVT_DEVOIR);
    VERIFIER_EGAL_ENTIER(evenement_type("Atelier GDG", "Venez nombreux avant les examens !"), EVT_ATELIER);
    VERIFIER_EGAL_ENTIER(evenement_type("Réunion", "Ordre du jour : budget"), EVT_AUTRE);
}

/* Texte quelconque : UTF-8 invalide, octets de contrôle, très long, sans planter. */
static void test_echeances_type_hostile(void)
{
    VERIFIER_EGAL_ENTIER(evenement_type("\xC3\x28\xFF examen \xE2\x82", NULL), EVT_EXAMEN);
    VERIFIER_EGAL_ENTIER(evenement_type("\x01\x02\x7F\xC2\x85", "\xF0\x9F\x98\x80 tp"), EVT_DEVOIR);
    size_t n = 200000;
    char *long_texte = malloc(n + 1);
    VERIFIER(long_texte != NULL);
    if (long_texte != NULL) {
        memset(long_texte, 'a', n);
        memcpy(long_texte + n - 8, " atelier", 8);
        long_texte[n] = '\0';
        VERIFIER_EGAL_ENTIER(evenement_type(NULL, long_texte), EVT_ATELIER);
        free(long_texte);
    }
}

static void test_echeances_noms(void)
{
    VERIFIER_EGAL_TEXTE(evenement_type_nom(EVT_EXAMEN), "examen");
    VERIFIER_EGAL_TEXTE(evenement_type_nom(EVT_DEVOIR), "devoir");
    VERIFIER_EGAL_TEXTE(evenement_type_nom(EVT_ATELIER), "atelier");
    VERIFIER_EGAL_TEXTE(evenement_type_nom(EVT_AUTRE), "autre");
    VERIFIER_EGAL_TEXTE(evenement_type_nom((TypeEvenement)42), "autre");
    VERIFIER_EGAL_TEXTE(priorite_nom(PRIO_HAUTE), "haute");
    VERIFIER_EGAL_TEXTE(priorite_nom(PRIO_NORMALE), "normale");
    VERIFIER_EGAL_TEXTE(priorite_nom(PRIO_BASSE), "basse");
    VERIFIER_EGAL_TEXTE(priorite_nom((Priorite)42), "basse");
}

void suite_echeances(void)
{
    LANCER(test_echeances_priorite_examen);
    LANCER(test_echeances_priorite_devoir);
    LANCER(test_echeances_priorite_atelier_autre);
    LANCER(test_echeances_priorite_passe);
    LANCER(test_echeances_priorite_en_cours);
    LANCER(test_echeances_priorite_extremes);
    LANCER(test_echeances_type_titre);
    LANCER(test_echeances_type_mots_entiers);
    LANCER(test_echeances_type_numerote);
    LANCER(test_echeances_type_exclusions);
    LANCER(test_echeances_type_ordre);
    LANCER(test_echeances_type_description);
    LANCER(test_echeances_type_hostile);
    LANCER(test_echeances_noms);
}
