/* test_dates_texte.c — dates écrites en français dans le texte (F11, agent c, partie règles). */
#include "mini_test.h"
#include "agents/dates_texte.h"
#include "util/erreurs.h"
#include "util/temps.h"
#include "util/utf8.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define NB_MAX 16

/* Heure de Tunis (UTC+1, sans heure d'été) → secondes UTC. */
static int64_t tunis(int annee, int mois, int jour, int h, int m)
{
    return temps_jours_depuis_epoque(annee, mois, jour) * 86400 + h * 3600 + m * 60 - 3600;
}

/* Début d'une journée entière : minuit à Tunis. */
static int64_t minuit(int annee, int mois, int jour)
{
    return tunis(annee, mois, jour, 0, 0);
}

/* Le texte sert de libellé dans les messages d'échec. */
static size_t extraire(int ligne, const char *texte, int64_t maintenant, DateTexte *out, size_t max)
{
    size_t nb = 12345;
    int code = dates_texte_extraire(texte, maintenant, out, max, &nb);
    mt_egal_entier(code, SM_OK, texte, "SM_OK", __FILE__, ligne);
    return code == SM_OK ? nb : 0;
}

/* Le texte donne exactement une date, avec ces valeurs. */
static void une_date(int ligne, const char *texte, int64_t maintenant, int64_t debut, int64_t fin,
                     int heure_connue, const char *lieu, const char *titre)
{
    DateTexte d[NB_MAX];
    size_t nb = extraire(ligne, texte, maintenant, d, NB_MAX);
    mt_egal_entier((long long)nb, 1, texte, "nombre de dates", __FILE__, ligne);
    if (nb < 1)
        return;
    mt_egal_entier(d[0].debut, debut, texte, "debut", __FILE__, ligne);
    mt_egal_entier(d[0].fin, fin, texte, "fin", __FILE__, ligne);
    mt_egal_entier(d[0].heure_connue, heure_connue, texte, "heure_connue", __FILE__, ligne);
    mt_egal_entier(d[0].journee, !heure_connue, texte, "journee", __FILE__, ligne);
    mt_egal_texte(d[0].lieu, lieu, texte, "lieu", __FILE__, ligne);
    mt_egal_texte(d[0].titre, titre, texte, "titre", __FILE__, ligne);
}
#define UNE_DATE(...) une_date(__LINE__, __VA_ARGS__)

static void aucune_date(int ligne, const char *texte, int64_t maintenant)
{
    DateTexte d[NB_MAX];
    size_t nb = extraire(ligne, texte, maintenant, d, NB_MAX);
    mt_egal_entier((long long)nb, 0, texte, "aucune date", __FILE__, ligne);
}
#define AUCUNE_DATE(...) aucune_date(__LINE__, __VA_ARGS__)

/* Marque bidirectionnelle (U+061C, U+200E, U+200F, U+202A à U+202E, U+2066 à U+2069) en s, de
   longueur UTF-8 l. */
static int marque_bidi(const unsigned char *s, size_t l)
{
    if (l == 2)
        return s[0] == 0xD8 && s[1] == 0x9C;
    if (l != 3 || s[0] != 0xE2)
        return 0;
    unsigned c = ((unsigned)(s[1] & 0x3F) << 6) | (s[2] & 0x3F);   /* U+2000 + c */
    return c == 0x0E || c == 0x0F || (c >= 0x2A && c <= 0x2E) || (c >= 0x66 && c <= 0x69);
}

/* Terminé par NUL dans le tableau, UTF-8 valide, sans caractère de contrôle, marque
   bidirectionnelle ni blanc aux bords. */
static int texte_propre(const char *s, size_t cap)
{
    const char *z = memchr(s, '\0', cap);
    if (z == NULL)
        return 0;
    size_t n = (size_t)(z - s);
    for (size_t i = 0; i < n;) {
        size_t l = utf8_sequence_valide((const unsigned char *)s + i, n - i);
        if (l == 0 || (l == 1 && ((unsigned char)s[i] < 0x20 || s[i] == 0x7F))
            || marque_bidi((const unsigned char *)s + i, l))
            return 0;
        i += l;
    }
    return n == 0 || (s[0] != ' ' && s[n - 1] != ' ');
}

/* Dates de référence (heure de Tunis). Le 3 décembre 2026 est un jeudi. */
#define NOV10 tunis(2026, 11, 10, 10, 0)
#define NOV25 tunis(2026, 11, 25, 10, 0)
#define JEU3  tunis(2026, 12, 3, 10, 0)

static void test_dates_texte_exemples_cahier(void)
{
    /* « 3 Dec 2026 09:00 +0100 » vaut 1796284800 (test_adresses_dates.c) : contrôle de tunis(). */
    VERIFIER_EGAL_ENTIER(tunis(2026, 12, 3, 9, 0), 1796284800);

    UNE_DATE("le 15 novembre à 14h, salle B12", NOV10, tunis(2026, 11, 15, 14, 0), 0, 1,
             "salle B12", "");
    UNE_DATE("mardi prochain", JEU3, minuit(2026, 12, 8), 0, 0, "", "");

    /* §13 : « DS de traitement du signal le 3 décembre à 9h, amphi A ». */
    const char *ds = "DS de traitement du signal le 3 décembre à 9h, amphi A";
    UNE_DATE(ds, NOV25, 1796284800, 0, 1, "amphi A", "DS de traitement du signal");
    DateTexte d[2];
    size_t nb = 0;
    VERIFIER_EGAL_ENTIER(dates_texte_extraire(ds, NOV25, d, 2, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 1);
    VERIFIER_EGAL_ENTIER(d[0].pos, strlen("DS de traitement du signal "));
}

static void test_dates_texte_exemples_demandes(void)
{
    UNE_DATE("le lundi 7 décembre de 10h à 12h en salle C1", NOV25, tunis(2026, 12, 7, 10, 0),
             tunis(2026, 12, 7, 12, 0), 1, "salle C1", "");
    UNE_DATE("rendu avant le 20/12 à 23h59", JEU3, tunis(2026, 12, 20, 23, 59), 0, 1, "", "rendu");
    UNE_DATE("jeudi 3 décembre à 9h, amphi A", NOV25, 1796284800, 0, 1, "amphi A", "");
}

static void test_dates_texte_numeriques(void)
{
    UNE_DATE("Examen le 15/12.", JEU3, minuit(2026, 12, 15), 0, 0, "", "Examen");
    UNE_DATE("15/12", JEU3, minuit(2026, 12, 15), 0, 0, "", "");
    UNE_DATE("15/12/2026", JEU3, minuit(2026, 12, 15), 0, 0, "", "");
    UNE_DATE("15/12/26", JEU3, minuit(2026, 12, 15), 0, 0, "", "");
    UNE_DATE("15-12-2026", JEU3, minuit(2026, 12, 15), 0, 0, "", "");
    UNE_DATE("15.12.2026", JEU3, minuit(2026, 12, 15), 0, 0, "", "");
    UNE_DATE("2026-12-15", JEU3, minuit(2026, 12, 15), 0, 0, "", "");
    UNE_DATE("(15/12)", JEU3, minuit(2026, 12, 15), 0, 0, "", "");
    UNE_DATE("1/2/2027", JEU3, minuit(2027, 2, 1), 0, 0, "", "");
    /* « 5/1 » seul ressemble à une fraction : il faut un article, un mot de contexte ou une heure. */
    AUCUNE_DATE("5/1", JEU3);
    UNE_DATE("Remise le 5/1", JEU3, minuit(2027, 1, 5), 0, 0, "", "Remise");
    UNE_DATE("Remise avant 5/1", JEU3, minuit(2027, 1, 5), 0, 0, "", "Remise");
    UNE_DATE("5/1 à 10h", JEU3, tunis(2027, 1, 5, 10, 0), 0, 1, "", "");
    /* Le mot de contexte peut précéder un « : » (revue p4-dates) ; un autre mot, non. */
    UNE_DATE("Date limite : 5/12", JEU3, minuit(2026, 12, 5), 0, 0, "", "");
    UNE_DATE("Rendu pour : 7/1", JEU3, minuit(2027, 1, 7), 0, 0, "", "Rendu");
    AUCUNE_DATE("Score : 3/4", JEU3);
}

static void test_dates_texte_heures(void)
{
    UNE_DATE("le 4 décembre à 12h", JEU3, tunis(2026, 12, 4, 12, 0), 0, 1, "", "");
    UNE_DATE("le 4 décembre à 12h30", JEU3, tunis(2026, 12, 4, 12, 30), 0, 1, "", "");
    UNE_DATE("le 4 décembre à 12 h 30", JEU3, tunis(2026, 12, 4, 12, 30), 0, 1, "", "");
    UNE_DATE("le 4 décembre à 12H30", JEU3, tunis(2026, 12, 4, 12, 30), 0, 1, "", "");
    UNE_DATE("le 4 décembre à 09h05", JEU3, tunis(2026, 12, 4, 9, 5), 0, 1, "", "");
    UNE_DATE("le 4 décembre à 14:30", JEU3, tunis(2026, 12, 4, 14, 30), 0, 1, "", "");
    UNE_DATE("le 4 décembre à 9 heures", JEU3, tunis(2026, 12, 4, 9, 0), 0, 1, "", "");
    UNE_DATE("le 4 décembre, 8h", JEU3, tunis(2026, 12, 4, 8, 0), 0, 1, "", "");
    UNE_DATE("le 4 décembre dès 8h", JEU3, tunis(2026, 12, 4, 8, 0), 0, 1, "", "");
    UNE_DATE("le 4 décembre à partir de 8h", JEU3, tunis(2026, 12, 4, 8, 0), 0, 1, "", "");
    UNE_DATE("le 4 décembre à midi", JEU3, tunis(2026, 12, 4, 12, 0), 0, 1, "", "");
    UNE_DATE("Inscriptions jusqu'au 4 décembre", JEU3, minuit(2026, 12, 4), 0, 0, "", "Inscriptions");
    /* L'heure peut précéder la date. */
    UNE_DATE("à 14h le 4 décembre", JEU3, tunis(2026, 12, 4, 14, 0), 0, 1, "", "");
    UNE_DATE("Oral 10h, le 4 décembre", JEU3, tunis(2026, 12, 4, 10, 0), 0, 1, "", "Oral");
    /* Heures impossibles : la date reste, sans heure. */
    UNE_DATE("le 4 décembre à 24h", JEU3, minuit(2026, 12, 4), 0, 0, "", "");
    UNE_DATE("le 4 décembre à 9h60", JEU3, minuit(2026, 12, 4), 0, 0, "", "");
    UNE_DATE("le 4 décembre à 9h5", JEU3, minuit(2026, 12, 4), 0, 0, "", "");
    /* Une heure séparée par une ligne vide n'appartient pas à la date. */
    UNE_DATE("le 4 décembre\n\nà 9h", JEU3, minuit(2026, 12, 4), 0, 0, "", "");
    /* Les minutes « 14 h 30 » sont sur la même ligne que l'heure (revue p4-dates). */
    UNE_DATE("Soutenance le 15 décembre à 14h\n30 minutes par binôme.", JEU3, tunis(2026, 12, 15, 14, 0),
             0, 1, "", "Soutenance");
}

/* Revue p4-dates, constat 2 : « date : heure » et « date - heure » ; une heure écrite avant une
   date ne s'y rattache que sur la même ligne. */
static void test_dates_texte_heure_apres_signe(void)
{
    DateTexte d[NB_MAX];
    const char *t = "DS lundi 7 décembre : 9h-11h, mardi 8 décembre : 14h-16h";
    size_t nb = extraire(__LINE__, t, JEU3, d, NB_MAX);
    VERIFIER_EGAL_ENTIER(nb, 2);
    if (nb == 2) {
        VERIFIER_EGAL_ENTIER(d[0].debut, tunis(2026, 12, 7, 9, 0));
        VERIFIER_EGAL_ENTIER(d[0].fin, tunis(2026, 12, 7, 11, 0));
        VERIFIER_EGAL_ENTIER(d[1].debut, tunis(2026, 12, 8, 14, 0));
        VERIFIER_EGAL_ENTIER(d[1].fin, tunis(2026, 12, 8, 16, 0));
        VERIFIER_EGAL_TEXTE(d[0].titre, "DS");
    }
    UNE_DATE("Horaires : 8h30-17h\nLe 24 décembre : fermeture à 12h", JEU3, minuit(2026, 12, 24), 0, 0,
             "", "fermeture");
    UNE_DATE("Le 4 décembre : 10h", JEU3, tunis(2026, 12, 4, 10, 0), 0, 1, "", "");
    UNE_DATE("Jeudi 10 décembre - 14h", JEU3, tunis(2026, 12, 10, 14, 0), 0, 1, "", "");
    UNE_DATE("Jeudi 10 décembre – 14h-16h, amphi A", JEU3, tunis(2026, 12, 10, 14, 0),
             tunis(2026, 12, 10, 16, 0), 1, "amphi A", "");
    /* « matin », « soir », « après-midi » entre la date et l'heure. */
    UNE_DATE("Réunion demain matin à 9h", JEU3, tunis(2026, 12, 4, 9, 0), 0, 1, "", "Réunion");
    UNE_DATE("Le 4 décembre après-midi, 14h-16h", JEU3, tunis(2026, 12, 4, 14, 0),
             tunis(2026, 12, 4, 16, 0), 1, "", "");
    UNE_DATE("Lundi 7 décembre soir : 20h", JEU3, tunis(2026, 12, 7, 20, 0), 0, 1, "", "");
    /* Formulaire d'annonce : « Heure : » et « Lieu : » sur les lignes qui suivent « Date : ». */
    UNE_DATE("Date : 15/12/2026\nHeure : 10h00\nLieu : Amphi A", JEU3, tunis(2026, 12, 15, 10, 0), 0, 1,
             "Amphi A", "");
    UNE_DATE("Objet : soutenance\nDate : mardi 15 décembre\nLieu : salle B12\nHeure : 14h-16h", JEU3,
             tunis(2026, 12, 15, 14, 0), tunis(2026, 12, 15, 16, 0), 1, "salle B12", "");
    UNE_DATE("Date : 15/12/2026 à 9h\nLieu : labo 3", JEU3, tunis(2026, 12, 15, 9, 0), 0, 1, "labo 3", "");
    /* Pas après une phrase, ni après une ligne vide, ni à plus de deux lignes. */
    UNE_DATE("Le secrétariat sera fermé le 24 décembre.\nHeure : 10h", JEU3, minuit(2026, 12, 24), 0, 0,
             "", "Le secrétariat sera fermé");
    UNE_DATE("Date : 15/12/2026\n\nHeure : 10h00", JEU3, minuit(2026, 12, 15), 0, 0, "", "");
    UNE_DATE("Date : 15/12/2026\nDurée : 2h\nPublic : L3\nHeure : 10h00", JEU3, minuit(2026, 12, 15), 0, 0,
             "", "");
    /* L'heure avant la date, sur une autre ligne : rien ne les relie. */
    UNE_DATE("Permanence à 14h\nle 4 décembre", JEU3, minuit(2026, 12, 4), 0, 0, "", "");
}

static void test_dates_texte_plages_horaires(void)
{
    UNE_DATE("le 4 décembre 14h-16h", JEU3, tunis(2026, 12, 4, 14, 0), tunis(2026, 12, 4, 16, 0), 1,
             "", "");
    UNE_DATE("le 4 décembre de 10h à 12h30", JEU3, tunis(2026, 12, 4, 10, 0),
             tunis(2026, 12, 4, 12, 30), 1, "", "");
    UNE_DATE("le 4 décembre entre 14h et 16h", JEU3, tunis(2026, 12, 4, 14, 0),
             tunis(2026, 12, 4, 16, 0), 1, "", "");
    UNE_DATE("le 4 décembre de 8 à 10h", JEU3, tunis(2026, 12, 4, 8, 0), tunis(2026, 12, 4, 10, 0), 1,
             "", "");
    UNE_DATE("le 4 décembre 14 h – 16 h", JEU3, tunis(2026, 12, 4, 14, 0), tunis(2026, 12, 4, 16, 0),
             1, "", "");
    UNE_DATE("le 4 décembre 9:30-11:00", JEU3, tunis(2026, 12, 4, 9, 30), tunis(2026, 12, 4, 11, 0), 1,
             "", "");
    /* Fin avant le début : seule l'heure de début est gardée. */
    UNE_DATE("le 4 décembre de 16h à 14h", JEU3, tunis(2026, 12, 4, 16, 0), 0, 1, "", "");
    /* Sans « h » nulle part, ce ne sont pas des heures. */
    UNE_DATE("le 4 décembre de 8 à 10", JEU3, minuit(2026, 12, 4), 0, 0, "", "");
    UNE_DATE("le 4 décembre entre 8 et 10h", JEU3, tunis(2026, 12, 4, 8, 0), tunis(2026, 12, 4, 10, 0),
             1, "", "");
    /* Un nombre nu ne commence une plage qu'après « de » ou « entre » : ici, c'est une salle ou un
       groupe (revue p4-dates, constat 1). */
    UNE_DATE("TD en salle 2 à 14h, le 4 décembre", JEU3, tunis(2026, 12, 4, 14, 0), 0, 1, "salle 2",
             "TD");
    UNE_DATE("Groupe 2 à 10h le lundi 7 décembre", JEU3, tunis(2026, 12, 7, 10, 0), 0, 1, "",
             "Groupe 2");
}

static void test_dates_texte_relatifs(void)
{
    UNE_DATE("demain", JEU3, minuit(2026, 12, 4), 0, 0, "", "");
    UNE_DATE("Réunion demain à 10h, salle B12", JEU3, tunis(2026, 12, 4, 10, 0), 0, 1, "salle B12",
             "Réunion");
    UNE_DATE("après-demain", JEU3, minuit(2026, 12, 5), 0, 0, "", "");
    UNE_DATE("apres demain", JEU3, minuit(2026, 12, 5), 0, 0, "", "");
    UNE_DATE("aujourd'hui à 18h", JEU3, tunis(2026, 12, 3, 18, 0), 0, 1, "", "");
    UNE_DATE("Aujourd’hui", JEU3, minuit(2026, 12, 3), 0, 0, "", "");
    UNE_DATE("ce vendredi", JEU3, minuit(2026, 12, 4), 0, 0, "", "");
    UNE_DATE("ce jeudi", JEU3, minuit(2026, 12, 3), 0, 0, "", "");
    UNE_DATE("ce mercredi", JEU3, minuit(2026, 12, 9), 0, 0, "", "");
    UNE_DATE("jeudi prochain", JEU3, minuit(2026, 12, 10), 0, 0, "", "");
    UNE_DATE("lundi prochain", JEU3, minuit(2026, 12, 7), 0, 0, "", "");
    UNE_DATE("Le mardi prochain à 14h", JEU3, tunis(2026, 12, 8, 14, 0), 0, 1, "", "");
    /* Le jour compte à Tunis : 23h30 UTC le 3 décembre, c'est déjà le 4 à Tunis. */
    UNE_DATE("demain", tunis(2026, 12, 4, 0, 30), minuit(2026, 12, 5), 0, 0, "", "");
    /* « de demain » au sens figuré n'est pas une date… sauf si une heure suit. */
    AUCUNE_DATE("les métiers de demain", JEU3);
    UNE_DATE("la réunion de demain à 10h", JEU3, tunis(2026, 12, 4, 10, 0), 0, 1, "", "la réunion");
    UNE_DATE("à partir de demain", JEU3, minuit(2026, 12, 4), 0, 0, "", "");
    /* Une séance « de demain » est une date (revue p4-dates). */
    UNE_DATE("Rappel : le TP de demain aura lieu en salle B12", JEU3, minuit(2026, 12, 4), 0, 0,
             "salle B12", "Rappel : le TP aura lieu");
    UNE_DATE("À compter de demain, les cours ont lieu en amphi A", JEU3, minuit(2026, 12, 4), 0, 0,
             "amphi A", "les cours ont lieu");
    UNE_DATE("L'examen de demain est reporté", JEU3, minuit(2026, 12, 4), 0, 0, "",
             "L'examen est reporté");
    AUCUNE_DATE("l'école de demain", JEU3);
}

static void test_dates_texte_annee(void)
{
    int64_t dec20 = tunis(2026, 12, 20, 9, 0);
    /* Passage d'année : un e-mail de décembre qui parle du 10 janvier. */
    UNE_DATE("Rentrée le 10 janvier", dec20, minuit(2027, 1, 10), 0, 0, "", "Rentrée");
    UNE_DATE("le 19 décembre", dec20, minuit(2026, 12, 19), 0, 0, "", "");    /* la veille */
    UNE_DATE("le 18 décembre", dec20, minuit(2027, 12, 18), 0, 0, "", "");    /* avant-veille */
    UNE_DATE("le 10 janvier 2026", dec20, minuit(2026, 1, 10), 0, 0, "", "");
    UNE_DATE("le 29 février", dec20, minuit(2028, 2, 29), 0, 0, "", "");
    AUCUNE_DATE("le 31 novembre", dec20);
    AUCUNE_DATE("le 30 février", dec20);
    AUCUNE_DATE("le 29/02/2027", dec20);
    AUCUNE_DATE("le 15 novembre 1815", dec20);   /* année hors bornes (1970–2199) : rien */
}

static void test_dates_texte_mois_et_jours(void)
{
    static const struct { const char *texte; int mois, jour; } CAS[] = {
        { "le 3 DÉCEMBRE", 12, 3 },     { "le 3 decembre", 12, 3 },   { "le 3 Déc.", 12, 3 },
        { "le 3 déc", 12, 3 },          { "le 3 dec.", 12, 3 },       { "le 1er févr.", 2, 1 },
        { "le 2 FÉVRIER", 2, 2 },       { "le 10 janv.", 1, 10 },     { "le 11 Janvier", 1, 11 },
        { "le 12 sept.", 9, 12 },       { "le 5 oct.", 10, 5 },       { "le 6 nov.", 11, 6 },
        { "le 7 août", 8, 7 },          { "le 7 aout", 8, 7 },        { "le 8 avr.", 4, 8 },
        { "le 9 juil.", 7, 9 },         { "le 3 mars", 3, 3 },        { "le 4 mai", 5, 4 },
        { "le 5 juin", 6, 5 },          { "le 6 juillet", 7, 6 },     { "le 7 avril", 4, 7 },
        { "le 8 septembre", 9, 8 },     { "le 9 octobre", 10, 9 },    { "le 10 novembre", 11, 10 },
        { "lun. 7 déc.", 12, 7 },       { "mar. 8 déc.", 12, 8 },     { "MERCREDI 9 décembre", 12, 9 },
        { "Jeu 10 Déc", 12, 10 },       { "ven. 11 déc", 12, 11 },    { "sam. 12 déc.", 12, 12 },
        { "dim. 13 déc.", 12, 13 },     { "Vendredi, 11 décembre", 12, 11 },
        { "le 3 de\xCC\x81" "cembre", 12, 3 },   /* accent combinant (forme décomposée) */
        { "le 3\xC2\xA0" "décembre", 12, 3 },    /* espace insécable */
    };
    for (size_t i = 0; i < sizeof CAS / sizeof CAS[0]; i++) {
        int annee = CAS[i].mois == 12 && CAS[i].jour >= 2 ? 2026 : 2027;
        UNE_DATE(CAS[i].texte, JEU3, minuit(annee, CAS[i].mois, CAS[i].jour), 0, 0, "", "");
    }
}

static void test_dates_texte_lieux(void)
{
    UNE_DATE("TP le 4 décembre à 8h, labo 3", JEU3, tunis(2026, 12, 4, 8, 0), 0, 1, "labo 3", "TP");
    UNE_DATE("le 4 décembre, bloc E", JEU3, minuit(2026, 12, 4), 0, 0, "bloc E", "");
    UNE_DATE("le 4 décembre en salle n°12", JEU3, minuit(2026, 12, 4), 0, 0, "salle n°12", "");
    UNE_DATE("le 4 décembre, salle 12 du bloc B", JEU3, minuit(2026, 12, 4), 0, 0,
             "salle 12 du bloc B", "");
    UNE_DATE("le 4 décembre à 10h en Amphi B.", JEU3, tunis(2026, 12, 4, 10, 0), 0, 1, "Amphi B", "");
    UNE_DATE("le 4 décembre au laboratoire 2-B", JEU3, minuit(2026, 12, 4), 0, 0, "laboratoire 2-B", "");
    UNE_DATE("le 4 décembre en  salle\tB12", JEU3, minuit(2026, 12, 4), 0, 0, "salle B12", "");
    UNE_DATE("Examen le 4 décembre à 8h30, salles B12, B13 et B14.", JEU3, tunis(2026, 12, 4, 8, 30), 0,
             1, "salles B12, B13 et B14", "Examen");
    /* Une heure ou une date après le lieu n'en fait pas partie. */
    UNE_DATE("le 4 décembre en salle 12, 14h-16h", JEU3, tunis(2026, 12, 4, 14, 0),
             tunis(2026, 12, 4, 16, 0), 1, "salle 12", "");
    UNE_DATE("le 4 décembre en salle B12 et Mohamed", JEU3, minuit(2026, 12, 4), 0, 0, "salle B12",
             "Mohamed");
    UNE_DATE("TP déplacé au lundi 7/12 de 8h à 10h, labo Réseaux 2.", JEU3, tunis(2026, 12, 7, 8, 0),
             tunis(2026, 12, 7, 10, 0), 1, "labo Réseaux 2", "TP déplacé");
    UNE_DATE("Conférence le 12 décembre à l'amphithéâtre B", JEU3, minuit(2026, 12, 12), 0, 0,
             "amphithéâtre B", "Conférence");
    /* Le lieu entre la date et l'heure. */
    UNE_DATE("DS le 3 décembre en amphi A à 9h", NOV25, 1796284800, 0, 1, "amphi A", "DS");
    UNE_DATE("DS le 3 décembre à l'amphi A à 9h", NOV25, 1796284800, 0, 1, "amphi A", "DS");
    UNE_DATE("DS le 3 décembre, amphi A, 9h-11h", NOV25, 1796284800, tunis(2026, 12, 3, 11, 0), 1,
             "amphi A", "DS");
    /* Lieu avant la date, dans la même phrase. */
    UNE_DATE("En amphi A, le 4 décembre", JEU3, minuit(2026, 12, 4), 0, 0, "amphi A", "");
    /* Pas un lieu : pas de chiffre ni de majuscule après le mot-clé. */
    UNE_DATE("Séance en salle informatique le 4 décembre", JEU3, minuit(2026, 12, 4), 0, 0, "",
             "Séance en salle informatique");
    /* Un lieu sur une autre ligne n'appartient pas à la phrase. */
    UNE_DATE("le 4 décembre\nsalle B12", JEU3, minuit(2026, 12, 4), 0, 0, "", "");
}

static void test_dates_texte_titres(void)
{
    UNE_DATE("Le DS aura lieu le 3 décembre à 9h en amphi A.", NOV25, 1796284800, 0, 1, "amphi A",
             "Le DS aura lieu");
    UNE_DATE("Bonjour,\nLe TP de réseaux est prévu le 4 décembre.\nCordialement", JEU3,
             minuit(2026, 12, 4), 0, 0, "", "Le TP de réseaux est prévu");
    UNE_DATE("Rappel : le 4 décembre à 10h", JEU3, tunis(2026, 12, 4, 10, 0), 0, 1, "", "");
    UNE_DATE("Date limite : 2026-12-18", JEU3, minuit(2026, 12, 18), 0, 0, "", "");
    UNE_DATE("- Soutenance PFE (le 4 décembre)", JEU3, minuit(2026, 12, 4), 0, 0, "",
             "Soutenance PFE");
    UNE_DATE("Le TP, prévu le 4 décembre, est annulé", JEU3, minuit(2026, 12, 4), 0, 0, "",
             "Le TP, prévu, est annulé");
    UNE_DATE("Hackathon du 3 au 5 décembre", NOV25, minuit(2026, 12, 3), minuit(2026, 12, 6), 0, "",
             "Hackathon");
    /* Marques bidirectionnelles (U+061C, U+200F, U+2067) et U+180E : jamais dans le titre. */
    UNE_DATE("DS \xD8\x9C Réseaux\xE2\x80\x8F le 4 décembre", JEU3, minuit(2026, 12, 4), 0, 0, "",
             "DS Réseaux");
    UNE_DATE("TP\xE1\xA0\x8E Signal \xE2\x81\xA7le 4 décembre", JEU3, minuit(2026, 12, 4), 0, 0, "",
             "TP Signal");

    /* Titre long : coupé à moins de 160 octets, sur une frontière de caractère. */
    char texte[700];
    strcpy(texte, "Séance");
    for (int i = 0; i < 40; i++)
        strcat(texte, " révisée");
    strcat(texte, " le 4 décembre");
    DateTexte d[2];
    size_t nb = extraire(__LINE__, texte, JEU3, d, 2);
    VERIFIER_EGAL_ENTIER(nb, 1);
    if (nb == 1) {
        size_t n = strlen(d[0].titre);
        VERIFIER(n > 100 && n < sizeof d[0].titre);
        VERIFIER(texte_propre(d[0].titre, sizeof d[0].titre));
    }
}

static void test_dates_texte_plage_jours(void)
{
    UNE_DATE("du 28 décembre au 3 janvier", JEU3, minuit(2026, 12, 28), minuit(2027, 1, 4), 0, "", "");
    UNE_DATE("du 3/12 au 5/12", NOV25, minuit(2026, 12, 3), minuit(2026, 12, 6), 0, "", "");
    UNE_DATE("du 1er au 2 décembre 2027", JEU3, minuit(2027, 12, 1), minuit(2027, 12, 3), 0, "", "");
    UNE_DATE("Semaine d'examens du lundi 7 au vendredi 11 décembre", JEU3, minuit(2026, 12, 7),
             minuit(2026, 12, 12), 0, "", "Semaine d'examens");
    /* Plage à l'envers : seule la date complète reste. */
    UNE_DATE("du 5 au 3 décembre", NOV25, minuit(2026, 12, 3), 0, 0, "", "");
    /* Plage avec un tiret collé (revue p4-dates). */
    UNE_DATE("Hackathon les 12-13 décembre", JEU3, minuit(2026, 12, 12), minuit(2026, 12, 14), 0, "",
             "Hackathon");
    UNE_DATE("Forum les 3\xE2\x80\x93" "4 décembre", JEU3, minuit(2026, 12, 3), minuit(2026, 12, 5), 0,
             "", "Forum");
    UNE_DATE("Journées 30-31 décembre 2027", JEU3, minuit(2027, 12, 30), minuit(2028, 1, 1), 0, "",
             "Journées");
    /* Tiret entouré de blancs : pas une plage, seule la date complète reste. */
    UNE_DATE("Groupe 3 - 4 décembre", JEU3, minuit(2026, 12, 4), 0, 0, "", "Groupe 3");
    /* Une plage qui commencerait avant 1970 n'en est pas une : restent deux dates. */
    DateTexte d[NB_MAX];
    size_t nb = extraire(__LINE__, "du 28 décembre au 3 janvier 1970", JEU3, d, NB_MAX);
    VERIFIER_EGAL_ENTIER(nb, 2);
    if (nb == 2) {
        VERIFIER_EGAL_ENTIER(d[0].debut, minuit(2026, 12, 28));
        VERIFIER_EGAL_ENTIER(d[0].fin, 0);
        VERIFIER_EGAL_ENTIER(d[1].debut, minuit(1970, 1, 3));
    }
}

/* Le texte donne l'ancienne date d'un report puis la nouvelle : l'ancienne est marquée, la
   nouvelle reste. */
static void report(int ligne, const char *texte, int64_t ancienne, int64_t nouvelle)
{
    DateTexte d[NB_MAX];
    size_t nb = extraire(ligne, texte, NOV25, d, NB_MAX);
    mt_egal_entier((long long)nb, 2, texte, "nombre de dates", __FILE__, ligne);
    if (nb != 2)
        return;
    mt_egal_entier(d[0].debut, ancienne, texte, "ancienne date", __FILE__, ligne);
    mt_egal_entier(d[0].reportee, 1, texte, "ancienne reportee", __FILE__, ligne);
    mt_egal_entier(d[1].debut, nouvelle, texte, "nouvelle date", __FILE__, ligne);
    mt_egal_entier(d[1].reportee, 0, texte, "nouvelle reportee", __FILE__, ligne);
}
#define REPORT(...) report(__LINE__, __VA_ARGS__)

/* Aucune date du texte n'est marquée reportée ; nb dates attendues. */
static void sans_report(int ligne, const char *texte, size_t attendu)
{
    DateTexte d[NB_MAX];
    size_t nb = extraire(ligne, texte, NOV25, d, NB_MAX);
    mt_egal_entier((long long)nb, (long long)attendu, texte, "nombre de dates", __FILE__, ligne);
    for (size_t i = 0; i < nb; i++)
        mt_egal_entier(d[i].reportee, 0, texte, "reportee", __FILE__, ligne);
}
#define SANS_REPORT(...) sans_report(__LINE__, __VA_ARGS__)

/* Phase 4 : « L'examen du 16 décembre est reporté au 18 » gardait les deux dates actives (et
   perdait le 18, sans mois). */
static void test_dates_texte_reports(void)
{
    REPORT("L'examen du 16 décembre est reporté au 18.", minuit(2026, 12, 16), minuit(2026, 12, 18));
    REPORT("Le DS prévu le 16/12 est reporté au 18/12 à 10h.", minuit(2026, 12, 16),
           tunis(2026, 12, 18, 10, 0));
    REPORT("L'examen est reporté du 16 au 18 décembre.", minuit(2026, 12, 16), minuit(2026, 12, 18));
    REPORT("Le TP du lundi 14 décembre est repoussé au jeudi 17 décembre.", minuit(2026, 12, 14),
           minuit(2026, 12, 17));
    REPORT("La réunion du 16 décembre est décalée au 18 décembre à 14h, salle B12.",
           minuit(2026, 12, 16), tunis(2026, 12, 18, 14, 0));
    REPORT("L'examen du 21 décembre est annulé et reporté au 23 décembre à 9h.", minuit(2026, 12, 21),
           tunis(2026, 12, 23, 9, 0));
    REPORT("Le DS du 16 decembre est reporte au 18 decembre.", minuit(2026, 12, 16),
           minuit(2026, 12, 18));
    REPORT("L'examen du 16 décembre est reporté au vendredi 18 à 10h.", minuit(2026, 12, 16),
           tunis(2026, 12, 18, 10, 0));
    REPORT("Le DS du 16 décembre à 9h a été reporté, à cause de la grève, au 18 décembre à 9h.",
           tunis(2026, 12, 16, 9, 0), tunis(2026, 12, 18, 9, 0));
    REPORT("L'examen du 16 décembre est reporté au 16 décembre à 14h.", minuit(2026, 12, 16),
           tunis(2026, 12, 16, 14, 0));
    REPORT("Les cours du 14 au 16 décembre sont reportés au 21 décembre.", minuit(2026, 12, 14),
           minuit(2026, 12, 21));
    /* Jour seul : le mois de l'ancienne date, ou le suivant (report), ou le précédent (avancé). */
    REPORT("Le DS du 30 décembre est reporté au 4.", minuit(2026, 12, 30), minuit(2027, 1, 4));
    REPORT("L'examen du 18 décembre est avancé au 16.", minuit(2026, 12, 18), minuit(2026, 12, 16));
    REPORT("Le DS du 2 janvier est avancé au 30.", minuit(2027, 1, 2), minuit(2026, 12, 30));

    /* « au lieu du » : la nouvelle date d'abord. */
    DateTexte d[NB_MAX];
    size_t nb = extraire(__LINE__, "Le DS aura lieu le 18 décembre au lieu du 16 décembre.", NOV25, d,
                         NB_MAX);
    VERIFIER_EGAL_ENTIER(nb, 2);
    if (nb == 2) {
        VERIFIER_EGAL_ENTIER(d[0].debut, minuit(2026, 12, 18));
        VERIFIER_EGAL_ENTIER(d[0].reportee, 0);
        VERIFIER_EGAL_ENTIER(d[1].debut, minuit(2026, 12, 16));
        VERIFIER_EGAL_ENTIER(d[1].reportee, 1);
    }

    /* Le titre perd « au 18 » comme les autres dates. */
    nb = extraire(__LINE__, "L'examen du 16 décembre est reporté au 18.", NOV25, d, NB_MAX);
    VERIFIER_EGAL_ENTIER(nb, 2);
    for (size_t i = 0; i < nb; i++)
        VERIFIER_EGAL_TEXTE(d[i].titre, "L'examen est reporté");
    nb = extraire(__LINE__, "L'examen est reporté du 16 au 18 décembre.", NOV25, d, NB_MAX);
    VERIFIER_EGAL_ENTIER(nb, 2);
    for (size_t i = 0; i < nb; i++) {
        VERIFIER_EGAL_TEXTE(d[i].titre, "L'examen est reporté");
        VERIFIER_EGAL_ENTIER(d[i].fin, 0);
    }

    /* La même date, plus loin, pour un autre rendez-vous : une autre entrée, active. */
    nb = extraire(__LINE__, "Le DS du 16 décembre est reporté au 18 décembre. Le TP du 16 décembre "
                            "est maintenu.", NOV25, d, NB_MAX);
    VERIFIER_EGAL_ENTIER(nb, 3);
    if (nb == 3) {
        VERIFIER_EGAL_ENTIER(d[0].reportee, 1);
        VERIFIER_EGAL_ENTIER(d[1].reportee, 0);
        VERIFIER_EGAL_ENTIER(d[2].debut, minuit(2026, 12, 16));
        VERIFIER_EGAL_ENTIER(d[2].reportee, 0);
        VERIFIER_EGAL_TEXTE(d[2].titre, "Le TP est maintenu");
    }

    /* Sans nouvelle date, l'ancienne reste : mieux vaut une date en trop qu'une perdue. */
    SANS_REPORT("Le DS est reporté au 18 décembre.", 1);
    SANS_REPORT("Le DS du 16 décembre est reporté à une date ultérieure.", 1);
    SANS_REPORT("Le DS du 30 novembre est reporté au 31.", 1);
    /* Report dans une autre phrase ; jour seul sans date dans la phrase. */
    SANS_REPORT("Le DS du 16 décembre est maintenu. Le TP est reporté au 18 décembre.", 2);
    SANS_REPORT("Le DS du 16 décembre est maintenu. Le TP est reporté au 18.", 1);
    /* Ni report ni « au N » d'un report. */
    SANS_REPORT("L'équipe se déplace le 16 décembre et revient le 18 décembre.", 2);
    SANS_REPORT("Venez en avance le 16 décembre pour le DS du 18 décembre.", 2);
    SANS_REPORT("Le DS du 16 décembre et le TP du 18 décembre.", 2);
    SANS_REPORT("Les cours du 16 décembre au 18 décembre sont maintenus.", 1);
    SANS_REPORT("Le DS du 16 décembre est reporté au 2e semestre.", 1);
    REPORT("Le DS du 28 décembre est reporté au 1er.", minuit(2026, 12, 28), minuit(2027, 1, 1));

    /* Répétée sans fin : au plus max dates, une ancienne et une nouvelle par phrase. */
    static char longue[200 * 48];
    size_t lg = 0;
    for (int i = 0; i < 200; i++)
        lg += (size_t)snprintf(longue + lg, sizeof longue - lg, "Le DS du %d décembre est reporté au %d. ",
                               1 + i % 10, 15 + i % 10);
    nb = extraire(__LINE__, longue, NOV25, d, NB_MAX);
    VERIFIER_EGAL_ENTIER(nb, NB_MAX);
    for (size_t i = 0; i + 1 < nb; i += 2)
        VERIFIER(d[i].reportee == 1 && d[i + 1].reportee == 0);
}

/* Le texte donne une seule plage [debut, fin), non reportée. */
static void une_plage(int ligne, const char *texte, int64_t debut, int64_t fin)
{
    DateTexte d[NB_MAX];
    size_t nb = extraire(ligne, texte, NOV25, d, NB_MAX);
    mt_egal_entier((long long)nb, 1, texte, "nombre de dates", __FILE__, ligne);
    if (nb != 1)
        return;
    mt_egal_entier(d[0].debut, debut, texte, "debut", __FILE__, ligne);
    mt_egal_entier(d[0].fin, fin, texte, "fin", __FILE__, ligne);
    mt_egal_entier(d[0].reportee, 0, texte, "reportee", __FILE__, ligne);
}
#define UNE_PLAGE(...) une_plage(__LINE__, __VA_ARGS__)

/* Revue p7-coeur : un mot de report nié, d'une autre proposition ou adjectif ne fait pas d'une date
   active une ancienne date (annulée, invisible dans « À faire »). */
static void test_dates_texte_reports_douteux(void)
{
    SANS_REPORT("Contrairement à ce qui a été annoncé, l'examen du 16 décembre n'est pas reporté au "
                "18 décembre.", 2);
    SANS_REPORT("L'examen du 16 décembre ne sera pas reporté malgré la grève du 15 décembre.", 2);
    SANS_REPORT("L'examen du 16 décembre n'est pas reporté au 18.", 1);
    SANS_REPORT("La remise des rapports est fixée au 14 décembre, sans report possible, et les "
                "soutenances auront lieu le 18 décembre.", 2);
    SANS_REPORT("Le DS du 16 décembre est maintenu, mais le TP est reporté au 18 décembre.", 2);
    SANS_REPORT("Le DS du 16 décembre est maintenu et le TP est reporté au 18 décembre.", 2);
    SANS_REPORT("Séance du 14 décembre pour le groupe avancé, séance du 16 décembre pour les "
                "débutants.", 2);
    SANS_REPORT("La séance du 14 décembre est pour le groupe avancé, celle du 16 décembre pour les "
                "débutants.", 2);

    /* « avancé », « décalés » adjectifs devant « du X au Y » : la plage reste entière. */
    UNE_PLAGE("Formation Python niveau avancé du 14 au 18 décembre en salle B12.", minuit(2026, 12, 14),
              minuit(2026, 12, 19));
    UNE_PLAGE("Semaine des examens avancée du 4 au 8 janvier, salle B12.", minuit(2027, 1, 4),
              minuit(2027, 1, 9));
    UNE_PLAGE("Bibliothèque : horaires décalés du 14 au 18 décembre.", minuit(2026, 12, 14),
              minuit(2026, 12, 19));
    UNE_PLAGE("L'examen n'est pas reporté du 16 au 18 décembre.", minuit(2026, 12, 16),
              minuit(2026, 12, 19));
    /* « avancé du 14 au 18 » irait à rebours : jamais un report. */
    UNE_PLAGE("Le stage est avancé du 14 au 18 décembre.", minuit(2026, 12, 14), minuit(2026, 12, 19));

    /* Les reports écrits comme un verbe ou un nom restent vus. */
    REPORT("DS du 16 décembre reporté au 18 décembre.", minuit(2026, 12, 16), minuit(2026, 12, 18));
    REPORT("Report du 16 au 18 décembre pour le DS.", minuit(2026, 12, 16), minuit(2026, 12, 18));
    REPORT("La séance est décalée du 14 au 16 décembre.", minuit(2026, 12, 14), minuit(2026, 12, 16));
    REPORT("Le DS du 16 décembre, prévu en amphi A, est reporté au 18 décembre.", minuit(2026, 12, 16),
           minuit(2026, 12, 18));
    REPORT("Le DS du 16 décembre sera de nouveau reporté au 18 décembre.", minuit(2026, 12, 16),
           minuit(2026, 12, 18));
}

static void test_dates_texte_plusieurs(void)
{
    const char *t = "DS le 3 décembre à 9h en amphi A. TP le 4 décembre à 14h, salle B12.\n"
                    "Rappel : DS le 3 décembre à 9h.";
    DateTexte d[NB_MAX];
    size_t nb = extraire(__LINE__, t, NOV25, d, NB_MAX);
    VERIFIER_EGAL_ENTIER(nb, 2);
    if (nb == 2) {
        VERIFIER_EGAL_ENTIER(d[0].debut, 1796284800);
        VERIFIER_EGAL_TEXTE(d[0].lieu, "amphi A");
        VERIFIER_EGAL_TEXTE(d[0].titre, "DS");
        VERIFIER_EGAL_ENTIER(d[0].pos, 3);
        VERIFIER_EGAL_ENTIER(d[1].debut, tunis(2026, 12, 4, 14, 0));
        VERIFIER_EGAL_TEXTE(d[1].lieu, "salle B12");
        VERIFIER_EGAL_TEXTE(d[1].titre, "TP");
    }
    /* Au plus max dates. */
    VERIFIER_EGAL_ENTIER(extraire(__LINE__, t, NOV25, d, 1), 1);
    VERIFIER_EGAL_ENTIER(d[0].debut, 1796284800);
    VERIFIER_EGAL_ENTIER(extraire(__LINE__, t, NOV25, NULL, 0), 0);

    /* Une répétition complète la première occurrence. */
    nb = extraire(__LINE__, "Examen le 3 décembre à 9h. Lieu : le 3 décembre à 9h, amphi A", NOV25, d,
                  NB_MAX);
    VERIFIER_EGAL_ENTIER(nb, 1);
    VERIFIER_EGAL_TEXTE(d[0].titre, "Examen");
    VERIFIER_EGAL_TEXTE(d[0].lieu, "amphi A");

    /* Même jour, précision différente : deux dates. */
    VERIFIER_EGAL_ENTIER(extraire(__LINE__, "le 3 décembre, puis le 3 décembre à 9h", NOV25, d, NB_MAX),
                         2);
}

/* Revue p4-dates, constat 3 : les en-têtes d'un message cité (réponse, transfert) ne sont pas des
   événements, ni les lignes citées par « > ». Le texte cité sans « > » (Outlook) reste lu. */
static void test_dates_texte_citations(void)
{
    UNE_DATE("Merci, je serai là.\n\n-----Message d'origine-----\nDe : Prof <p@supcom.tn>\n"
             "Envoyé : jeudi 3 décembre 2026 09:15\nÀ : etudiants@supcom.tn\nObjet : DS le 4 décembre\n\n"
             "Le DS aura lieu le 10 décembre à 9h.",
             JEU3, tunis(2026, 12, 10, 9, 0), 0, 1, "", "Le DS aura lieu");
    /* Le fragment de la revue, sans « De : ». */
    AUCUNE_DATE("Envoyé : jeudi 3 décembre 2026 09:15\nÀ : etudiants@supcom.tn", JEU3);
    AUCUNE_DATE("Envoyé : jeudi 3 décembre 2026 09:15", JEU3);
    AUCUNE_DATE("From: Prof <p@supcom.tn>\r\nSent: Thursday, December 3, 2026 9:15 AM\r\n"
                "To: etudiants@supcom.tn\r\nSubject: TP le 4 décembre à 14h", JEU3);
    /* Transfert Gmail (étiquettes mêlées), en gras après conversion du HTML. */
    AUCUNE_DATE("---------- Message transféré ---------\n*De :* Prof <p@supcom.tn>\n"
                "*Date:* jeu. 3 déc. 2026 à 09:15\n*Subject:* DS\n*To:* <etudiants@supcom.tn>", JEU3);
    AUCUNE_DATE("De : Prof\nDate : jeudi 3 décembre 2026 09:15\nPièces jointes : sujet.pdf", JEU3);
    /* Transfert Thunderbird : l'objet vient en premier. */
    AUCUNE_DATE("-------- Message transféré --------\nSujet : DS le 4 décembre\n"
                "Date : Thu, 3 Dec 2026 09:15:00 +0100\nDe : Prof <p@supcom.tn>\nPour : etudiants", JEU3);
    /* Une note de service « De : … Date : … » sans heure d'envoi (« 09:15 ») n'est pas un en-tête
       cité : sa date est lue. */
    UNE_DATE("De : Direction des études\nÀ : Étudiants\nDate : 15/12/2026", JEU3, minuit(2026, 12, 15),
             0, 0, "", "");
    /* Le bloc s'arrête à la première ligne sans étiquette, même sans ligne vide. */
    UNE_DATE("De : Prof\nEnvoyé : jeudi 3 décembre 2026 09:15\nObjet : DS\nLe DS aura lieu le 10 décembre",
             JEU3, minuit(2026, 12, 10), 0, 0, "", "Le DS aura lieu");

    /* Réponse Gmail : la ligne « Le … a écrit : » et les lignes « > ». */
    UNE_DATE("Réunion le 10 décembre.\n\nLe jeu. 3 déc. 2026 à 09:15, Prof <p@supcom.tn> a écrit :\n"
             "> Le DS aura lieu le 4 décembre à 9h.\n>\n> > Rappel : TP le 5 décembre",
             JEU3, minuit(2026, 12, 10), 0, 0, "", "Réunion");
    AUCUNE_DATE("Le jeu. 3 déc. 2026 à 09:15, Prof <p@supcom.tn> a écrit :", JEU3);
    AUCUNE_DATE("Le 03/12/2026 à 09:15, Prof a écrit\xC2\xA0:", JEU3);
    AUCUNE_DATE("Le jeu. 3 déc. 2026 à 09:15, Mohamed Ben Ali <mohamed.benali@supcom.tn> a\nécrit :",
                JEU3);
    AUCUNE_DATE("On Thu, Dec 3, 2026 at 9:15 AM Prof <p@supcom.tn> wrote:\n> DS le 4 décembre", JEU3);
    AUCUNE_DATE("> Soutenance PFE (le 4 décembre)", JEU3);
    AUCUNE_DATE("  > le 4 décembre à 9h", JEU3);

    /* Pas des en-têtes cités : des étiquettes dans le corps, un « a écrit : » au milieu d'une
       ligne, une ligne qui commence par « Le ». */
    UNE_DATE("Objet : réunion\nDate : 15/12/2026", JEU3, minuit(2026, 12, 15), 0, 0, "", "");
    UNE_DATE("De : 8h à 10h, le 4 décembre", JEU3, tunis(2026, 12, 4, 8, 0), tunis(2026, 12, 4, 10, 0),
             1, "", "");
    UNE_DATE("Le prof a écrit : DS le 4 décembre", JEU3, minuit(2026, 12, 4), 0, 0, "",
             "Le prof a écrit : DS");
    UNE_DATE("Le 4 décembre à 9h : DS", JEU3, tunis(2026, 12, 4, 9, 0), 0, 1, "", "DS");
    /* Une phrase finie ne se prolonge pas en attribution sur la ligne suivante. */
    UNE_DATE("Le 4 décembre, DS.\nLe prof a écrit :", JEU3, minuit(2026, 12, 4), 0, 0, "", "DS");
}

static void test_dates_texte_faux_positifs(void)
{
    static const char *const TEXTES[] = {
        "3 TP à rendre", "Réduction de 15 % sur les inscriptions", "15 %", "15%",
        "Appelez le 71 234 567", "+216 71 234 567", "Tél. : 22.33.44.55", "Tél : 22/33/44/55",
        "version 2.3.1", "v1.2.3", "Python 3.12", "mise à jour 10.12", "version 12.11",
        "3/4 des étudiants", "note : 15/20", "1/2", "page 12/45", "x1/12", "1/12/3", "1/12/",
        "réf. 2026-13-45", "2026-12", "rendez-vous à 25h", "12h", "à 14h30", "de 10h à 12h",
        "salle B12", "jeudi", "ce jeu est nul", "la mer calme", "Sam 5 euros", "le lendemain",
        "les métiers de demain", "lundi 7", "le 0 décembre", "le 32 décembre", "le 123 décembre",
        "le 3 TP", "1er prix", "IPv4 192.168.1.12", "http://exemple.tn/15/12/a",
    };
    for (size_t i = 0; i < sizeof TEXTES / sizeof TEXTES[0]; i++)
        AUCUNE_DATE(TEXTES[i], JEU3);

    /* Contrôle : la même phrase avec une vraie date en donne une. */
    UNE_DATE("3 TP à rendre le 15 décembre", JEU3, minuit(2026, 12, 15), 0, 0, "", "3 TP à rendre");
}

static void test_dates_texte_arguments(void)
{
    DateTexte d[2];
    size_t nb = 7;
    VERIFIER_EGAL_ENTIER(dates_texte_extraire(NULL, JEU3, d, 2, &nb), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(nb, 0);
    VERIFIER_EGAL_ENTIER(dates_texte_extraire("demain", JEU3, d, 2, NULL), SM_ERR_ARGUMENT);
    nb = 7;
    VERIFIER_EGAL_ENTIER(dates_texte_extraire("demain", JEU3, NULL, 2, &nb), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(nb, 0);
    VERIFIER_EGAL_ENTIER(dates_texte_extraire("demain", -1, d, 2, &nb), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(dates_texte_extraire("demain", INT64_MAX, d, 2, &nb), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(dates_texte_extraire("demain", INT64_C(253402300800), d, 2, &nb),
                         SM_ERR_ARGUMENT);

    /* Les bornes elles-mêmes sont acceptées. */
    VERIFIER_EGAL_ENTIER(dates_texte_extraire("demain", 0, d, 2, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 1);
    VERIFIER_EGAL_ENTIER(d[0].debut, minuit(1970, 1, 2));
    VERIFIER_EGAL_ENTIER(dates_texte_extraire("le 15 novembre", INT64_C(253402300799), d, 2, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 1);
    VERIFIER_EGAL_ENTIER(d[0].debut, minuit(10000, 11, 15));

    VERIFIER_EGAL_ENTIER(dates_texte_extraire("", JEU3, d, 2, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 0);
    VERIFIER_EGAL_ENTIER(dates_texte_extraire("demain", JEU3, NULL, 0, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 0);
}

/* ---- Textes hostiles ---- */

static uint32_t graine = 2026;

static uint32_t aleatoire(void)
{
    graine = graine * 1103515245u + 12345u;
    return graine >> 8;
}

/* Invariants d'un résultat, quel que soit le texte. */
static int resultat_sain(const char *texte, const DateTexte *d, size_t nb, size_t max)
{
    if (nb > max)
        return 0;
    size_t n = strlen(texte);
    for (size_t i = 0; i < nb; i++) {
        if (d[i].journee != !d[i].heure_connue)
            return 0;
        if (d[i].fin != 0 && d[i].fin <= d[i].debut)
            return 0;
        if (d[i].journee && (d[i].debut + 3600) % 86400 != 0)
            return 0;
        if (d[i].debut < -3600 || d[i].debut > tunis(10010, 1, 1, 0, 0))
            return 0;
        if (d[i].pos >= n)
            return 0;
        if (!texte_propre(d[i].lieu, sizeof d[i].lieu) || !texte_propre(d[i].titre, sizeof d[i].titre))
            return 0;
    }
    return 1;
}

static size_t total_hostile;   /* dates trouvées par verifier_hostile, pour un contrôle positif */

static int verifier_hostile(const char *texte, int64_t maintenant)
{
    DateTexte d[NB_MAX];
    size_t nb = 0;
    if (dates_texte_extraire(texte, maintenant, d, NB_MAX, &nb) != SM_OK)
        return 0;
    total_hostile += nb;
    return resultat_sain(texte, d, nb, NB_MAX);
}

static long nombre_essais(void)
{
    const char *env = getenv("SUPMAIL_STRESS");
    long n = env ? strtol(env, NULL, 10) : 2000;
    return n < 0 ? 0 : n;
}

static void test_dates_texte_octets_aleatoires(void)
{
    graine = 2026;
    long essais = nombre_essais();
    char tampon[512];
    int mauvais = 0;
    for (long e = 0; e < essais; e++) {
        size_t n = aleatoire() % (sizeof tampon - 1);
        for (size_t i = 0; i < n; i++)
            tampon[i] = (char)(1 + aleatoire() % 255);
        tampon[n] = '\0';
        int64_t maintenant = (int64_t)(aleatoire() % 2) == 0 ? JEU3 : (int64_t)aleatoire() * 9973;
        if (!verifier_hostile(tampon, maintenant))
            mauvais++;
    }
    VERIFIER_EGAL_ENTIER(mauvais, 0);

    /* Une vraie date au milieu d'octets quelconques est trouvée. */
    for (size_t i = 0; i < 200; i++)
        tampon[i] = (char)(1 + aleatoire() % 255);
    strcpy(tampon + 200, "\nDS le 15 décembre à 14h, salle B12\n");
    size_t fin = strlen(tampon);
    for (size_t i = fin; i < fin + 100; i++)
        tampon[i] = (char)(1 + aleatoire() % 255);
    tampon[fin + 100] = '\0';
    DateTexte d[NB_MAX];
    size_t nb = extraire(__LINE__, tampon, JEU3, d, NB_MAX);
    VERIFIER(resultat_sain(tampon, d, nb, NB_MAX));
    int trouve = 0;
    for (size_t i = 0; i < nb; i++)
        trouve |= d[i].debut == tunis(2026, 12, 15, 14, 0) && strcmp(d[i].lieu, "salle B12") == 0;
    VERIFIER(trouve);
}

static void test_dates_texte_salade_de_mots(void)
{
    static const char *const MOTS[] = {
        "le", "du", "au", "ce", "15", "1er", "3", "31", "29", "12", "2026", "26", "0", "99999999999",
        "novembre", "déc.", "févr", "janv.", "DÉCEMBRE", "lundi", "mar.", "prochain", "vendredi",
        "demain", "après", "-", "–", "/", ".", ":", ",", "à", "a", "de", "entre", "et", "partir",
        "jusqu'", "h", "9h", "14h30", "12:00", "23h59", "heures", "salle", "amphi", "B12", "A", "n°",
        "bloc", "du bloc", ";", "\n", "\n\n", "(", ")", "«", "»", "\xFF", "\xC3", "\xE2\x80",
        "é", "\xCC\x81", "%", "+216", "71", "v1.2", "aujourd", "'", "’", "hui", "\t", "\xC2\xA0",
        "Rappel", "DS", "TP", ">", "De", "Date", "Envoyé", "*", "écrit", "wrote", "Le", "On",
    };
    static const char *const SEPARATEURS[] = { " ", "", " ", "  " };
    graine = 99;
    long essais = nombre_essais();
    char tampon[1024];
    int mauvais = 0;
    total_hostile = 0;
    for (long e = 0; e < essais; e++) {
        size_t n = 0;
        size_t nb_mots = 1 + aleatoire() % 40;
        for (size_t k = 0; k < nb_mots; k++) {
            const char *m = MOTS[aleatoire() % (sizeof MOTS / sizeof MOTS[0])];
            const char *s = SEPARATEURS[aleatoire() % 4];
            size_t lm = strlen(m), ls = strlen(s);
            if (n + lm + ls >= sizeof tampon)
                break;
            memcpy(tampon + n, m, lm);
            memcpy(tampon + n + lm, s, ls);
            n += lm + ls;
        }
        tampon[n] = '\0';
        if (!verifier_hostile(tampon, NOV25))
            mauvais++;
    }
    VERIFIER_EGAL_ENTIER(mauvais, 0);
    /* Le vocabulaire contient de vraies dates : la salade doit en produire. */
    if (essais >= 100)
        VERIFIER(total_hostile > 0);
}

/* Remplit un tampon de taille octets avec motif répété, terminé par NUL (à libérer). */
static char *repeter(const char *motif, size_t taille)
{
    char *t = malloc(taille + 1);
    if (t == NULL)
        return NULL;
    size_t lm = strlen(motif);
    for (size_t i = 0; i < taille; i++)
        t[i] = motif[i % lm];
    t[taille] = '\0';
    return t;
}

static void test_dates_texte_lignes_tres_longues(void)
{
    const size_t TAILLE = (size_t)1 << 18;
    static const char *const MOTIFS[] = {
        "a", "1/", "7", " ", "é", "\xFF", "h", "le ", "9h-", "salle ", "de 10h à ", "15/",
        "\xC3\xA9\xCC\x81", "du 3 au ", "à 14h ", "De : 1\n", "Envoyé : le 4 déc.\n",
        "> le 4 déc.\n", "Le 3 déc. a\n", "Le 3 a écrit :\n", "Date : 4/12\nHeure : 9h\nLieu : bloc 1\n",
    };
    for (size_t i = 0; i < sizeof MOTIFS / sizeof MOTIFS[0]; i++) {
        char *t = repeter(MOTIFS[i], TAILLE);
        VERIFIER(t != NULL);
        if (t == NULL)
            continue;
        mt_verifier(verifier_hostile(t, JEU3), MOTIFS[i], __FILE__, __LINE__);
        free(t);
    }

    /* Un mot géant avant la date : la date est trouvée, le titre reste borné et propre. */
    const char *suite = " le 15 décembre à 14h";
    char *t = malloc(TAILLE + strlen(suite) + 1);
    VERIFIER(t != NULL);
    if (t != NULL) {
        memset(t, 'a', TAILLE);
        strcpy(t + TAILLE, suite);
        DateTexte d[NB_MAX];
        size_t nb = extraire(__LINE__, t, JEU3, d, NB_MAX);
        VERIFIER_EGAL_ENTIER(nb, 1);
        VERIFIER(resultat_sain(t, d, nb, NB_MAX));
        if (nb == 1) {
            VERIFIER_EGAL_ENTIER(d[0].debut, tunis(2026, 12, 15, 14, 0));
            VERIFIER_EGAL_ENTIER(d[0].pos, TAILLE + 1);
        }
        free(t);
    }

    /* La même phrase répétée sur une seule ligne : une seule date. */
    t = repeter("le 15 décembre à 14h, salle B12 ", TAILLE);
    VERIFIER(t != NULL);
    if (t != NULL) {
        DateTexte d[NB_MAX];
        size_t nb = extraire(__LINE__, t, JEU3, d, NB_MAX);
        VERIFIER_EGAL_ENTIER(nb, 1);
        VERIFIER(resultat_sain(t, d, nb, NB_MAX));
        if (nb == 1)
            VERIFIER_EGAL_TEXTE(d[0].lieu, "salle B12");
        free(t);
    }

    /* Beaucoup de dates différentes : au plus max. */
    t = malloc(TAILLE);
    VERIFIER(t != NULL);
    if (t != NULL) {
        size_t n = 0;
        for (int jour = 1; jour <= 28; jour++)
            for (int mois = 1; mois <= 12; mois++)
                n += (size_t)snprintf(t + n, TAILLE - n, "le %d/%d/2027 ", jour, mois);
        DateTexte d[NB_MAX];
        size_t nb = extraire(__LINE__, t, JEU3, d, NB_MAX);
        VERIFIER_EGAL_ENTIER(nb, NB_MAX);
        VERIFIER(resultat_sain(t, d, nb, NB_MAX));
        free(t);
    }

    /* Un mot lu par morceaux de 1 Ko : un morceau qui suit n'est pas un mot-clé (« aaa…ademain »,
       « é́é́…demain »), un nombre qui suit n'est pas un jour. */
    static const char *const AVANTS[] = { "a", "\xC3\xA9\xCC\x81", "1" };
    static const char *const APRES[] = { "demain", "demain", "5/12/2026 à 9h" };
    for (size_t i = 0; i < sizeof AVANTS / sizeof AVANTS[0]; i++)
        for (size_t lg = 1016; lg <= 1032; lg += strlen(AVANTS[i])) {   /* motifs entiers */
            t = repeter(AVANTS[i], lg);
            VERIFIER(t != NULL);
            if (t == NULL)
                continue;
            char *u = malloc(lg + 32);
            VERIFIER(u != NULL);
            if (u != NULL) {
                snprintf(u, lg + 32, "%s%s", t, APRES[i]);
                AUCUNE_DATE(u, JEU3);
                free(u);
            }
            free(t);
        }

    /* Une ligne citée reste reconnue derrière plus de 1 Ko de blancs. */
    t = malloc(4096);
    VERIFIER(t != NULL);
    if (t != NULL) {
        strcpy(t, "Merci\n");
        memset(t + 6, ' ', 3000);
        strcpy(t + 3006, "> le 4 décembre");
        AUCUNE_DATE(t, JEU3);
        free(t);
    }

    /* Des blancs à perte de vue au milieu de la date : elle reste lisible. */
    t = malloc(TAILLE + 32);
    VERIFIER(t != NULL);
    if (t != NULL) {
        strcpy(t, "le");
        memset(t + 2, ' ', TAILLE);
        strcpy(t + 2 + TAILLE, "15 décembre");
        DateTexte d[NB_MAX];
        size_t nb = extraire(__LINE__, t, JEU3, d, NB_MAX);
        VERIFIER_EGAL_ENTIER(nb, 1);
        VERIFIER(resultat_sain(t, d, nb, NB_MAX));
        free(t);
    }
}

/* Durée (temps processeur, secondes) d'une extraction ; *nb reçoit le nombre de dates. */
static double duree_extraction(const char *t, size_t *nb)
{
    DateTexte d[NB_MAX];
    clock_t c0 = clock();
    int code = dates_texte_extraire(t, JEU3, d, NB_MAX, nb);
    double s = (double)(clock() - c0) / CLOCKS_PER_SEC;
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    VERIFIER(resultat_sain(t, d, *nb, NB_MAX));
    return s;
}

/* Revue p4-dates : des dates serrées devant un mot géant ne le relisent pas chacune en entier
   (25 Mo derrière 48 dates prenaient plus de 30 s). Le temps est comparé à celui du mot seul,
   mesuré dans le même processus : la vitesse de la machine (ou de Valgrind) s'annule. */
static void test_dates_texte_cout_borne(void)
{
    const size_t GEANT = (size_t)1 << 20;
    const char *const REMPLISSAGES[] = { "a", "7", " " };
    for (size_t r = 0; r < sizeof REMPLISSAGES / sizeof REMPLISSAGES[0]; r++) {
        char *t = malloc(GEANT + 512);
        VERIFIER(t != NULL);
        if (t == NULL)
            return;
        size_t n = 0;
        for (int i = 0; i < 33; i++)   /* répétitions : chacune complète la première */
            n += (size_t)snprintf(t + n, 512 - n, "05/12 ");
        for (int jour = 6; jour < 21; jour++)
            n += (size_t)snprintf(t + n, 512 - n, "%02d/12 ", jour);
        memset(t + n, REMPLISSAGES[r][0], GEANT);
        t[n + GEANT] = '\0';
        size_t nb_dense = 0, nb_seul = 0;
        double dense = duree_extraction(t, &nb_dense);
        double seul = duree_extraction(t + n, &nb_seul);
        char message[160];
        snprintf(message, sizeof message, "remplissage '%s' : %.3f s avec les dates, %.3f s seul",
                 REMPLISSAGES[r], dense, seul);
        mt_verifier(dense <= 10 * seul + 0.05, message, __FILE__, __LINE__);
        VERIFIER_EGAL_ENTIER(nb_dense, 16);
        VERIFIER_EGAL_ENTIER(nb_seul, 0);
        free(t);
    }
}

void suite_dates_texte(void)
{
    LANCER(test_dates_texte_exemples_cahier);
    LANCER(test_dates_texte_exemples_demandes);
    LANCER(test_dates_texte_numeriques);
    LANCER(test_dates_texte_heures);
    LANCER(test_dates_texte_heure_apres_signe);
    LANCER(test_dates_texte_plages_horaires);
    LANCER(test_dates_texte_relatifs);
    LANCER(test_dates_texte_annee);
    LANCER(test_dates_texte_mois_et_jours);
    LANCER(test_dates_texte_lieux);
    LANCER(test_dates_texte_titres);
    LANCER(test_dates_texte_plage_jours);
    LANCER(test_dates_texte_reports);
    LANCER(test_dates_texte_reports_douteux);
    LANCER(test_dates_texte_plusieurs);
    LANCER(test_dates_texte_citations);
    LANCER(test_dates_texte_faux_positifs);
    LANCER(test_dates_texte_arguments);
    LANCER(test_dates_texte_octets_aleatoires);
    LANCER(test_dates_texte_salade_de_mots);
    LANCER(test_dates_texte_lignes_tres_longues);
    LANCER(test_dates_texte_cout_borne);
}
