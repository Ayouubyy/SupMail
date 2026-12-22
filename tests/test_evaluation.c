/*
 * test_evaluation.c — « supmail evaluer » et « supmail mesurer » (cli/evaluation.h) : lecture
 * d'etiquettes.csv (entrées hostiles comprises), les trois modes sur le jeu synthétique de
 * tests/evaluation/ (avec le faux llama-server pour l'IA, puis sans serveur qui réponde), et le
 * format Markdown des résultats.
 */
#include "web/inclure_mongoose.h"

#include "mini_test.h"
#include "faux_llama.h"
#include "outils_test.h"
#include "cli/evaluation.h"
#include "util/arene.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/journal.h"
#include "util/plateforme.h"
#include "util/temps.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JEU "tests/evaluation"

static int64_t utc(int annee, int mois, int jour, int heure, int minute)
{
    return temps_jours_depuis_epoque(annee, mois, jour) * 86400 + heure * 3600 + minute * 60;
}

/* ---- etiquettes.csv ---- */

static void test_evaluation_csv_valide(void)
{
    static const char CSV[] =
        "\xEF\xBB\xBF" "fichier;categorie;evenements_attendus\r\n"
        "\r\n"
        "  a.eml ; cours ;\r\n"
        "B.EML;EXAMEN; 2026-12-03 09:00 | 2027-01-04 \n"
        "\xC3\xA9t\xC3\xA9.eml;\xC3\x89V\xC3\x89NEMENT;2026-12-15 14:00";   /* sans fin de ligne */
    Arene *a = arene_creer(0);
    Etiquette *t = NULL;
    size_t nb = 0, ligne = 99;
    const char *motif = "?";
    VERIFIER_EGAL_ENTIER(evaluation_lire_etiquettes(CSV, sizeof CSV - 1, a, &t, &nb, &ligne, &motif), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 3);
    if (nb == 3) {
        VERIFIER_EGAL_TEXTE(t[0].fichier, "a.eml");
        VERIFIER_EGAL_ENTIER(t[0].categorie, CAT_COURS);
        VERIFIER_EGAL_ENTIER(t[0].nb_attendus, 0);
        VERIFIER_EGAL_ENTIER(t[0].ligne, 3);
        VERIFIER_EGAL_TEXTE(t[1].fichier, "B.EML");
        VERIFIER_EGAL_ENTIER(t[1].categorie, CAT_EXAMEN);
        VERIFIER_EGAL_ENTIER(t[1].nb_attendus, 2);
        VERIFIER_EGAL_ENTIER(t[1].attendus[0].debut, utc(2026, 12, 3, 8, 0));   /* 9 h à Tunis */
        VERIFIER_EGAL_ENTIER(t[1].attendus[0].journee, 0);
        VERIFIER_EGAL_ENTIER(t[1].attendus[1].debut, utc(2027, 1, 3, 23, 0));   /* minuit à Tunis */
        VERIFIER_EGAL_ENTIER(t[1].attendus[1].journee, 1);
        VERIFIER_EGAL_TEXTE(t[2].fichier, "\xC3\xA9t\xC3\xA9.eml");
        VERIFIER_EGAL_ENTIER(t[2].categorie, CAT_EVENEMENT);
        VERIFIER_EGAL_ENTIER(t[2].ligne, 5);
    }
    arene_liberer(a);
}

/* Une entrée refusée : code, numéro de ligne et début du motif. */
static void refuser(const char *csv, size_t n, int code, size_t ligne_attendue, const char *motif_attendu)
{
    Arene *a = arene_creer(0);
    Etiquette *t = NULL;
    size_t nb = 7, ligne = 99;
    const char *motif = NULL;
    VERIFIER_EGAL_ENTIER(evaluation_lire_etiquettes(csv, n, a, &t, &nb, &ligne, &motif), code);
    VERIFIER_EGAL_ENTIER(ligne, ligne_attendue);
    VERIFIER(motif != NULL && strncmp(motif, motif_attendu, strlen(motif_attendu)) == 0);
    if (motif == NULL || strncmp(motif, motif_attendu, strlen(motif_attendu)) != 0)
        fprintf(stderr, "  motif obtenu : %s (attendu : %s)\n", motif ? motif : "(nul)", motif_attendu);
    VERIFIER(t == NULL && nb == 0);
    arene_liberer(a);
}

#define REFUSER(csv, ligne, motif) refuser((csv), sizeof(csv) - 1, SM_ERR_FORMAT, (ligne), (motif))

static void test_evaluation_csv_hostile(void)
{
    /* Séparateurs. */
    REFUSER("a.eml,COURS,\n", 1, "3 champs");
    REFUSER("a.eml\tCOURS\t\n", 1, "3 champs");
    REFUSER("fichier;categorie;evenements_attendus\na.eml;COURS\n", 2, "3 champs");
    REFUSER("a.eml;COURS;;\n", 1, "3 champs");
    /* Chemins : un nom seul, qui finit par .eml. */
    REFUSER("../a.eml;COURS;\n", 1, "nom de fichier refus");
    REFUSER("..\\a.eml;COURS;\n", 1, "nom de fichier refus");
    REFUSER("sous/a.eml;COURS;\n", 1, "nom de fichier refus");
    REFUSER("/etc/a.eml;COURS;\n", 1, "nom de fichier refus");
    REFUSER("C:a.eml;COURS;\n", 1, "nom de fichier refus");
    REFUSER("..;COURS;\n", 1, "nom de fichier refus");
    REFUSER(".eml;COURS;\n", 1, "nom de fichier refus");
    REFUSER("a.txt;COURS;\n", 1, "nom de fichier refus");
    REFUSER(";COURS;\n", 1, "nom de fichier refus");
    REFUSER("a|b.eml;COURS;\n", 1, "nom de fichier refus");
    REFUSER("CON.eml;COURS;\n", 1, "nom de fichier refus");      /* périphériques de Windows */
    REFUSER("nul .eml;COURS;\n", 1, "nom de fichier refus");
    REFUSER("com1.eml;COURS;\n", 1, "nom de fichier refus");
    REFUSER("Lpt9.sauvegarde.eml;COURS;\n", 1, "nom de fichier refus");
    REFUSER("a.eml;COURS;\nb.eml;CLUB;\nA.eml;DEVOIR;\n", 3, "fichier d\xC3\xA9j\xC3\xA0");   /* casse ignorée (Windows) */
    /* Catégorie, dates. */
    REFUSER("a.eml;MAUVAISE;\n", 1, "cat\xC3\xA9gorie inconnue");
    REFUSER("a.eml;;\n", 1, "cat\xC3\xA9gorie inconnue");
    REFUSER("a.eml;COURS;2026-13-01\n", 1, "date attendue invalide");
    REFUSER("a.eml;COURS;2026-02-30\n", 1, "date attendue invalide");
    REFUSER("a.eml;COURS;2026-12-01 24:00\n", 1, "date attendue invalide");
    REFUSER("a.eml;COURS;2026-12-01 09:60\n", 1, "date attendue invalide");
    REFUSER("a.eml;COURS;2026-12-01T09:00\n", 1, "date attendue invalide");
    REFUSER("a.eml;COURS;2026-12-01 9:00\n", 1, "date attendue invalide");
    REFUSER("a.eml;COURS;demain\n", 1, "date attendue invalide");
    REFUSER("a.eml;COURS;2026-12-01||2026-12-02\n", 1, "date attendue invalide");
    /* Contrôles et UTF-8. */
    REFUSER("a.eml;COURS;\nb\x01.eml;COURS;\n", 2, "caract\xC3\xA8re de contr\xC3\xB4le");
    REFUSER("a\0.eml;COURS;\n", 1, "caract\xC3\xA8re de contr\xC3\xB4le");
    REFUSER("\xFF.eml;COURS;\n", 1, "texte qui n'est pas de l'UTF-8");
    REFUSER("\xC3.eml;COURS;\n", 1, "texte qui n'est pas de l'UTF-8");
    /* Vide. */
    REFUSER("", 0, "aucun e-mail");
    REFUSER("fichier;categorie;evenements_attendus\r\n\r\n", 0, "aucun e-mail");

    Chaine c;
    chaine_init(&c);
    /* Trop de dates attendues pour un e-mail. */
    chaine_ajouter_texte(&c, "a.eml;COURS;");
    for (int i = 0; i <= EVAL_ATTENDUS_MAX; i++)
        chaine_printf(&c, "%s2026-12-%02d", i > 0 ? "|" : "", i + 1);
    refuser(c.donnees, c.taille, SM_ERR_FORMAT, 1, "trop de dates attendues");
    /* Ligne immense. */
    chaine_vider(&c);
    chaine_ajouter_texte(&c, "a.eml;COURS;\n");
    for (int i = 0; i < EVAL_LIGNE_OCTETS_MAX; i++)
        chaine_ajouter_octet(&c, 'x');
    chaine_ajouter_texte(&c, ".eml;COURS;\n");
    refuser(c.donnees, c.taille, SM_ERR_FORMAT, 2, "ligne trop longue");
    /* Trop de lignes (vides comprises). */
    chaine_vider(&c);
    for (int i = 0; i <= EVAL_LIGNES_MAX; i++)
        chaine_ajouter_texte(&c, "\n");
    refuser(c.donnees, c.taille, SM_ERR_FORMAT, EVAL_LIGNES_MAX + 1, "trop de lignes");
    /* Fichier trop gros : refusé avant d'être lu. */
    chaine_vider(&c);
    for (int i = 0; i <= EVAL_CSV_OCTETS_MAX; i++)
        chaine_ajouter_octet(&c, '\n');
    refuser(c.donnees, c.taille, SM_ERR_TAILLE, 0, "fichier trop gros");
    chaine_liberer(&c);

    Arene *a = arene_creer(0);
    Etiquette *t = NULL;
    size_t nb = 0;
    VERIFIER_EGAL_ENTIER(evaluation_lire_etiquettes(NULL, 1, a, &t, &nb, NULL, NULL), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(evaluation_lire_etiquettes("a.eml;COURS;", 12, NULL, &t, &nb, NULL, NULL),
                         SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(evaluation_lire_etiquettes("a.eml;COURS;", 12, a, &t, &nb, NULL, NULL), SM_OK);
    arene_liberer(a);
}

/* ---- Le jeu synthétique ---- */

/* Étiquettes de tests/evaluation/ (dans a). */
static Etiquette *charger_jeu(Arene *a, size_t *nb)
{
    char *chemin = pf_joindre(JEU, EVAL_FICHIER_ETIQUETTES);
    unsigned char *csv = NULL;
    size_t n = 0;
    Etiquette *t = NULL;
    *nb = 0;
    VERIFIER_EGAL_ENTIER(pf_lire_fichier(chemin, EVAL_CSV_OCTETS_MAX, &csv, &n), SM_OK);
    if (csv != NULL)
        VERIFIER_EGAL_ENTIER(evaluation_lire_etiquettes((const char *)csv, n, a, &t, nb, NULL, NULL), SM_OK);
    free(csv);
    free(chemin);
    return t;
}

static size_t somme_confusion(const MesureMode *m)
{
    size_t s = 0;
    for (int i = 0; i < CAT_NB; i++)
        for (int j = 0; j < CAT_NB; j++)
            s += m->confusion[i][j];
    return s;
}

/* Règles seules sur les 30 e-mails : toutes les catégories sont représentées, les règles atteignent
 * l'objectif du §11 (65 %), la sécurité classe SUSPECT les deux faux, des dates sont retrouvées. */
static void test_evaluation_jeu_regles(void)
{
    Arene *a = arene_creer(0);
    size_t nb = 0;
    Etiquette *t = charger_jeu(a, &nb);
    VERIFIER_EGAL_ENTIER(nb, 30);
    size_t par_cat[CAT_NB] = { 0 };
    for (size_t i = 0; i < nb; i++)
        par_cat[t[i].categorie]++;
    for (int c = 0; c < CAT_NB; c++)
        VERIFIER(par_cat[c] >= 1);

    OptionsEvaluation o;
    memset(&o, 0, sizeof o);
    o.dossier = JEU;
    ResultatEvaluation r;
    size_t fautif = 99;
    VERIFIER_EGAL_ENTIER(evaluation_executer(&o, t, nb, a, &r, &fautif), SM_OK);
    VERIFIER_EGAL_ENTIER(r.ia, EVAL_SANS_IA);
    const MesureMode *m = &r.modes[EVAL_REGLES];
    VERIFIER(m->mesure);
    VERIFIER(!r.modes[EVAL_IA_SEULE].mesure && !r.modes[EVAL_COMBINE].mesure);
    VERIFIER_EGAL_ENTIER(m->nb, 30);
    VERIFIER_EGAL_ENTIER(somme_confusion(m), 30);
    VERIFIER_EGAL_ENTIER(m->par_ia, 0);
    VERIFIER(m->justes * 100 >= 65 * m->nb);
    VERIFIER(m->attendus >= 15);
    VERIFIER(m->retrouves * 2 >= m->attendus);
    VERIFIER(m->duree_max_us >= m->duree_us / m->nb);
    for (size_t i = 0; i < nb; i++)
        if (t[i].categorie == CAT_SUSPECT)
            VERIFIER_EGAL_ENTIER(r.obtenues[i * EVAL_NB_MODES + EVAL_REGLES], CAT_SUSPECT);
    arene_liberer(a);
}

/* Faux llama-server : catégorie COURS à toute demande de l'agent b, aucun événement à l'agent c. */
typedef struct {
    int b, c;
} Compteurs;

static const char *repondre(void *contexte, const char *requete)
{
    Compteurs *k = contexte;
    if (strstr(requete, "\"required\":[\"evenements\"]") != NULL) {
        k->c++;
        return "{\"evenements\":[]}";
    }
    k->b++;
    return "{\"categorie\":\"COURS\",\"etiquettes\":[],\"confiance\":0.9,\"justification\":\"Avis.\"}";
}

typedef struct {
    struct mg_mgr *boucle;
    FauxLlama     *f;
    Compteurs      k;
} Serveur;

static void serveur_demarrer(Serveur *s)
{
    memset(s, 0, sizeof s[0]);
    s->boucle = malloc(sizeof *s->boucle);
    VERIFIER(s->boucle != NULL);
    mongoose_rendre_muet();
    mg_mgr_init(s->boucle);
    VERIFIER_EGAL_ENTIER(faux_llama_demarrer(&s->f, s->boucle), SM_OK);
    faux_llama_repondeur(s->f, repondre, &s->k);
}

static void serveur_arreter(Serveur *s)
{
    faux_llama_arreter(s->f);
    mg_mgr_free(s->boucle);
    free(s->boucle);
}

/* Les trois modes avec le faux serveur. IA seule : COURS partout, sauf les e-mails que la sécurité
 * a signalés (SUSPECT, jamais envoyés à l'IA) ; combiné : le vrai chemin de décision ; l'agent c
 * n'est appelé que par le mode combiné. */
static void test_evaluation_jeu_faux_serveur(void)
{
    journal_silencieux(1);
    Serveur s;
    serveur_demarrer(&s);
    Arene *a = arene_creer(0);
    size_t nb = 0;
    Etiquette *t = charger_jeu(a, &nb);
    OptionsEvaluation o;
    memset(&o, 0, sizeof o);
    o.dossier = JEU;
    o.url_ia = faux_llama_url(s.f);
    o.boucle = s.boucle;
    ResultatEvaluation r;
    VERIFIER_EGAL_ENTIER(evaluation_executer(&o, t, nb, a, &r, NULL), SM_OK);
    VERIFIER_EGAL_ENTIER(r.ia, EVAL_IA_DISPONIBLE);
    size_t justes_ia = 0, signales = 0;
    for (size_t i = 0; i < nb; i++) {
        int suspect = r.obtenues[i * EVAL_NB_MODES + EVAL_REGLES] == CAT_SUSPECT;
        Categorie ia = r.obtenues[i * EVAL_NB_MODES + EVAL_IA_SEULE];
        VERIFIER_EGAL_ENTIER(ia, suspect ? CAT_SUSPECT : CAT_COURS);
        justes_ia += ia == t[i].categorie;
        signales += suspect;
    }
    for (int m = 0; m < EVAL_NB_MODES; m++) {
        VERIFIER(r.modes[m].mesure);
        VERIFIER_EGAL_ENTIER(r.modes[m].nb, 30);
        VERIFIER_EGAL_ENTIER(somme_confusion(&r.modes[m]), 30);
    }
    VERIFIER_EGAL_ENTIER(r.modes[EVAL_IA_SEULE].justes, justes_ia);
    VERIFIER_EGAL_ENTIER(r.modes[EVAL_IA_SEULE].par_ia, nb - signales);
    VERIFIER_EGAL_ENTIER(r.modes[EVAL_IA_SEULE].attendus, 0);   /* agent c pas appelé */
    VERIFIER(r.modes[EVAL_COMBINE].par_ia > 0);
    VERIFIER(r.modes[EVAL_COMBINE].attendus >= 15);
    VERIFIER(s.k.c > 0);
    VERIFIER(s.k.b >= (int)(2 * (nb - signales)));   /* b : IA seule et combiné */
    /* Le rapport dit combien de catégories viennent de l'IA dans chaque mode. */
    Chaine md;
    chaine_init(&md);
    VERIFIER_EGAL_ENTIER(evaluation_rapport(&r, t, &md), SM_OK);
    VERIFIER_EGAL_ENTIER(chaine_ajouter(&md, "", 1), SM_OK);
    char attendu[160];
    snprintf(attendu, sizeof attendu, "Cat\xC3\xA9gorie donn\xC3\xA9" "e par l'IA : IA seule %zu / 30, combin\xC3\xA9 %zu / 30 ",
             r.modes[EVAL_IA_SEULE].par_ia, r.modes[EVAL_COMBINE].par_ia);
    VERIFIER(strstr(md.donnees, attendu) != NULL);
    VERIFIER(strstr(md.donnees, "### Matrice de confusion : IA seule") != NULL);
    VERIFIER(strstr(md.donnees, "### Matrice de confusion : combin\xC3\xA9") != NULL);
    chaine_liberer(&md);
    arene_liberer(a);
    serveur_arreter(&s);
}

/* Options pour le dossier, avec le faux serveur. */
static void options_serveur(OptionsEvaluation *o, const char *dossier, const Serveur *s)
{
    memset(o, 0, sizeof *o);
    o->dossier = dossier;
    o->url_ia = faux_llama_url(s->f);
    o->boucle = s->boucle;
}

/* Pas de cache de l'IA : l'e-mail que les règles laissent INCONNU donne à l'agent b le même prompt
 * en IA seule et en combiné (« aucun indice ») ; chaque mode doit pourtant demander au modèle, sinon
 * le temps du combiné ne compte pas l'appel. De même pour deux copies du même e-mail dans un mode. */
static void test_evaluation_sans_cache(void)
{
    journal_silencieux(1);
    Serveur s;
    serveur_demarrer(&s);
    static const char CSV[] = "30-inconnu-accuse-reception.eml;INCONNU;\n";
    Arene *a = arene_creer(0);
    Etiquette *t = NULL;
    size_t nb = 0;
    VERIFIER_EGAL_ENTIER(evaluation_lire_etiquettes(CSV, sizeof CSV - 1, a, &t, &nb, NULL, NULL), SM_OK);
    OptionsEvaluation o;
    options_serveur(&o, JEU, &s);
    ResultatEvaluation r;
    VERIFIER_EGAL_ENTIER(evaluation_executer(&o, t, nb, a, &r, NULL), SM_OK);
    VERIFIER_EGAL_ENTIER(r.obtenues[EVAL_REGLES], CAT_INCONNU);
    VERIFIER_EGAL_ENTIER(s.k.b, 2);   /* IA seule, puis combiné */
    VERIFIER_EGAL_ENTIER(r.modes[EVAL_IA_SEULE].par_ia, 1);
    VERIFIER_EGAL_ENTIER(r.modes[EVAL_COMBINE].par_ia, 1);

    char *dossier = mt_dossier_temp("eval_sans_cache");
    char *source = pf_joindre(JEU, "30-inconnu-accuse-reception.eml");
    char *copie_a = pf_joindre(dossier, "a.eml"), *copie_b = pf_joindre(dossier, "b.eml");
    VERIFIER_EGAL_ENTIER(pf_copier_fichier(source, copie_a), SM_OK);
    VERIFIER_EGAL_ENTIER(pf_copier_fichier(source, copie_b), SM_OK);
    static const char CSV2[] = "a.eml;INCONNU;\nb.eml;INCONNU;\n";
    VERIFIER_EGAL_ENTIER(evaluation_lire_etiquettes(CSV2, sizeof CSV2 - 1, a, &t, &nb, NULL, NULL), SM_OK);
    options_serveur(&o, dossier, &s);
    o.modes = 1u << EVAL_COMBINE;
    s.k.b = 0;
    VERIFIER_EGAL_ENTIER(evaluation_executer(&o, t, nb, a, &r, NULL), SM_OK);
    VERIFIER_EGAL_ENTIER(s.k.b, 2);
    VERIFIER_EGAL_ENTIER(r.modes[EVAL_COMBINE].par_ia, 2);
    free(copie_a);
    free(copie_b);
    free(source);
    free(dossier);
    arene_liberer(a);
    serveur_arreter(&s);
}

/* Un e-mail en quarantaine sans être SUSPECT (pas d'en-tête Date : alerte haute de la porte, qui
 * ne rend pas suspect) : rien ne part à l'IA. L'IA seule compte INCONNU, pas l'avis des règles ; le
 * combiné garde celui des règles, comme surveiller. */
static void test_evaluation_ia_seule_quarantaine(void)
{
    journal_silencieux(1);
    Serveur s;
    serveur_demarrer(&s);
    char *dossier = mt_dossier_temp("eval_quarantaine");
    char *source = pf_joindre(JEU, "01-cours-support-chapitre.eml");
    char *dest = pf_joindre(dossier, "sans-date.eml");
    unsigned char *brut = NULL;
    size_t n = 0;
    VERIFIER_EGAL_ENTIER(pf_lire_fichier(source, 1024 * 1024, &brut, &n), SM_OK);
    char *date = brut != NULL ? strstr((char *)brut, "\nDate: ") : NULL;
    char *fin = date != NULL ? strchr(date + 1, '\n') : NULL;
    VERIFIER(fin != NULL);
    if (fin != NULL) {
        memmove(date, fin, n - (size_t)(fin - (char *)brut));
        n -= (size_t)(fin - date);
        VERIFIER_EGAL_ENTIER(pf_ecrire_fichier(dest, brut, n), SM_OK);
    }
    free(brut);
    static const char CSV[] = "sans-date.eml;COURS;\n";
    Arene *a = arene_creer(0);
    Etiquette *t = NULL;
    size_t nb = 0;
    VERIFIER_EGAL_ENTIER(evaluation_lire_etiquettes(CSV, sizeof CSV - 1, a, &t, &nb, NULL, NULL), SM_OK);
    OptionsEvaluation o;
    options_serveur(&o, dossier, &s);
    ResultatEvaluation r;
    VERIFIER_EGAL_ENTIER(evaluation_executer(&o, t, nb, a, &r, NULL), SM_OK);
    VERIFIER_EGAL_ENTIER(r.obtenues[EVAL_REGLES], CAT_COURS);
    VERIFIER_EGAL_ENTIER(r.obtenues[EVAL_IA_SEULE], CAT_INCONNU);
    VERIFIER_EGAL_ENTIER(r.obtenues[EVAL_COMBINE], CAT_COURS);
    VERIFIER_EGAL_ENTIER(r.modes[EVAL_IA_SEULE].justes, 0);
    VERIFIER_EGAL_ENTIER(r.modes[EVAL_IA_SEULE].par_ia, 0);
    VERIFIER_EGAL_ENTIER(r.modes[EVAL_COMBINE].par_ia, 0);
    VERIFIER_EGAL_ENTIER(s.k.b, 0);
    free(dest);
    free(source);
    free(dossier);
    arene_liberer(a);
    serveur_arreter(&s);
}

/* Serveur qui ne répond pas (503 au lieu de /health) : les modes avec IA sont « indisponibles »,
 * rien ne lui est demandé, les règles seules sont mesurées. Puis une adresse refusée (pas de
 * bouclage). */
static void test_evaluation_ia_indisponible(void)
{
    journal_silencieux(1);
    Serveur s;
    serveur_demarrer(&s);
    faux_llama_sante(s.f, FAUX_REPONDRE, 503, NULL);
    Arene *a = arene_creer(0);
    size_t nb = 0;
    Etiquette *t = charger_jeu(a, &nb);
    OptionsEvaluation o;
    memset(&o, 0, sizeof o);
    o.dossier = JEU;
    o.url_ia = faux_llama_url(s.f);
    o.boucle = s.boucle;
    ResultatEvaluation r;
    VERIFIER_EGAL_ENTIER(evaluation_executer(&o, t, nb, a, &r, NULL), SM_OK);
    VERIFIER_EGAL_ENTIER(r.ia, EVAL_IA_INDISPONIBLE);
    VERIFIER(r.modes[EVAL_REGLES].mesure);
    VERIFIER_EGAL_ENTIER(r.modes[EVAL_REGLES].nb, 30);
    VERIFIER(!r.modes[EVAL_IA_SEULE].mesure && !r.modes[EVAL_COMBINE].mesure);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_completions(s.f), 0);
    VERIFIER_EGAL_ENTIER(faux_llama_nb_sante(s.f), 1);

    o.url_ia = "http://192.168.1.10:8081";
    VERIFIER_EGAL_ENTIER(evaluation_executer(&o, t, 2, a, &r, NULL), SM_OK);
    VERIFIER_EGAL_ENTIER(r.ia, EVAL_IA_INDISPONIBLE);
    VERIFIER_EGAL_ENTIER(r.modes[EVAL_REGLES].nb, 2);
    arene_liberer(a);
    serveur_arreter(&s);
}

/* Fichier nommé par etiquettes.csv mais absent : SM_ERR_INTROUVABLE et son indice. Arguments. */
static void test_evaluation_fichier_absent(void)
{
    static const char CSV[] = "01-cours-support-chapitre.eml;COURS;\nabsent.eml;COURS;\n";
    Arene *a = arene_creer(0);
    Etiquette *t = NULL;
    size_t nb = 0, fautif = 99;
    VERIFIER_EGAL_ENTIER(evaluation_lire_etiquettes(CSV, sizeof CSV - 1, a, &t, &nb, NULL, NULL), SM_OK);
    OptionsEvaluation o;
    memset(&o, 0, sizeof o);
    o.dossier = JEU;
    ResultatEvaluation r;
    VERIFIER_EGAL_ENTIER(evaluation_executer(&o, t, nb, a, &r, &fautif), SM_ERR_INTROUVABLE);
    VERIFIER_EGAL_ENTIER(fautif, 1);
    VERIFIER_EGAL_ENTIER(evaluation_executer(NULL, t, nb, a, &r, NULL), SM_ERR_ARGUMENT);
    o.dossier = NULL;
    VERIFIER_EGAL_ENTIER(evaluation_executer(&o, t, nb, a, &r, NULL), SM_ERR_ARGUMENT);
    arene_liberer(a);
}

/* « mesurer » : tous les .eml du dossier, règles seules et combiné (pas l'IA seule). */
static void test_evaluation_mesurer(void)
{
    journal_silencieux(1);
    Serveur s;
    serveur_demarrer(&s);
    Arene *a = arene_creer(0);
    Etiquette *t = NULL;
    size_t nb = 0;
    VERIFIER_EGAL_ENTIER(evaluation_lister(JEU, a, &t, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 30);
    OptionsEvaluation o;
    memset(&o, 0, sizeof o);
    o.dossier = JEU;
    o.url_ia = faux_llama_url(s.f);
    o.boucle = s.boucle;
    o.modes = 1u << EVAL_REGLES | 1u << EVAL_COMBINE;
    ResultatEvaluation r;
    VERIFIER_EGAL_ENTIER(evaluation_executer(&o, t, nb, a, &r, NULL), SM_OK);
    VERIFIER(r.modes[EVAL_REGLES].mesure && r.modes[EVAL_COMBINE].mesure);
    VERIFIER(!r.modes[EVAL_IA_SEULE].mesure);
    VERIFIER_EGAL_ENTIER(r.modes[EVAL_COMBINE].nb, 30);
    uint64_t pic = 0;
    VERIFIER_EGAL_ENTIER(pf_memoire_pic(&pic), SM_OK);
    Chaine md;
    chaine_init(&md);
    VERIFIER_EGAL_ENTIER(evaluation_rapport_mesure(&r, pic, &md), SM_OK);
    VERIFIER_EGAL_ENTIER(chaine_ajouter(&md, "", 1), SM_OK);
    VERIFIER(strstr(md.donnees, "| R\xC3\xA8gles seules | ") != NULL);
    VERIFIER(strstr(md.donnees, "| Avec l'IA (combin\xC3\xA9) | ") != NULL);
    VERIFIER(strstr(md.donnees, "Pic de m\xC3\xA9moire du processus supmail : ") != NULL);
    chaine_liberer(&md);

    VERIFIER_EGAL_ENTIER(evaluation_lister("tests/evaluation/absent", a, &t, &nb), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 0);
    arene_liberer(a);
    serveur_arreter(&s);
}

/* ---- Markdown ---- */

/* Deux e-mails, règles seules mesurées, IA indisponible : le texte exact. */
static void test_evaluation_rapport_markdown(void)
{
    Etiquette t[2];
    memset(t, 0, sizeof t);
    t[0].fichier = "a.eml";
    t[0].categorie = CAT_EXAMEN;
    t[1].fichier = "b.eml";
    t[1].categorie = CAT_COURS;
    Categorie obtenues[2 * EVAL_NB_MODES] = { CAT_EXAMEN, CAT_INCONNU, CAT_INCONNU,
                                              CAT_DEVOIR, CAT_INCONNU, CAT_INCONNU };
    ResultatEvaluation r;
    memset(&r, 0, sizeof r);
    r.ia = EVAL_IA_INDISPONIBLE;
    r.nb = 2;
    r.obtenues = obtenues;
    MesureMode *m = &r.modes[EVAL_REGLES];
    m->mesure = 1;
    m->nb = 2;
    m->justes = 1;
    m->confusion[CAT_EXAMEN][CAT_EXAMEN] = 1;
    m->confusion[CAT_COURS][CAT_DEVOIR] = 1;
    m->attendus = 3;
    m->retrouves = 2;
    m->duree_us = 3000;      /* 1,5 ms en moyenne */
    m->duree_max_us = 2049;
    Chaine md;
    chaine_init(&md);
    VERIFIER_EGAL_ENTIER(evaluation_rapport(&r, t, &md), SM_OK);
    VERIFIER_EGAL_ENTIER(chaine_ajouter(&md, "", 1), SM_OK);
    const char *s = md.donnees;
    static const char *const LIGNES[] = {
        "## R\xC3\xA9sultats de l'\xC3\xA9valuation\n",
        "| Mode | Bonnes cat\xC3\xA9gories | Pr\xC3\xA9" "cision | Objectif | Rappel des \xC3\xA9v\xC3\xA9nements "
        "| Temps moyen par e-mail | Temps max |\n|---|---:|---:|---:|---:|---:|---:|\n",
        "| R\xC3\xA8gles seules | 1 / 2 | 50,0 % | \xE2\x89\xA5 65 % | 2 / 3 (66,7 %) | 1,5 ms | 2,0 ms |\n",
        "| IA seule | IA indisponible | \xE2\x80\x94 | \xE2\x80\x94 | \xE2\x80\x94 | \xE2\x80\x94 | \xE2\x80\x94 |\n",
        "| Combin\xC3\xA9 (r\xC3\xA8gles + IA) | IA indisponible | \xE2\x80\x94 | \xE2\x89\xA5 85 % | \xE2\x80\x94 "
        "| \xE2\x80\x94 | \xE2\x80\x94 |\n",
        "| Cat\xC3\xA9gorie attendue | E-mails | R\xC3\xA8gles seules | IA seule | Combin\xC3\xA9 |\n"
        "|---|---:|---:|---:|---:|\n"
        "| COURS | 1 | 0 / 1 (0,0 %) | \xE2\x80\x94 | \xE2\x80\x94 |\n"
        "| EXAMEN | 1 | 1 / 1 (100,0 %) | \xE2\x80\x94 | \xE2\x80\x94 |\n",
        "### Matrice de confusion : r\xC3\xA8gles seules\n",
        "| Attendue \\ Obtenue | COURS | DEVOIR | EXAMEN | ADMINISTRATION | CLUB | \xC3\x89V\xC3\x89NEMENT "
        "| OPPORTUNIT\xC3\x89 | PERSONNEL | PUBLICIT\xC3\x89 | SUSPECT | INCONNU |\n",
        "| COURS | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |\n",
        "| EXAMEN | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |\n",
        "### E-mails mal class\xC3\xA9s : r\xC3\xA8gles seules\n\n- `b.eml` : attendu COURS, obtenu DEVOIR\n",
    };
    for (size_t i = 0; i < sizeof LIGNES / sizeof LIGNES[0]; i++) {
        VERIFIER(strstr(s, LIGNES[i]) != NULL);
        if (strstr(s, LIGNES[i]) == NULL)
            fprintf(stderr, "  absent : %s\n", LIGNES[i]);
    }
    VERIFIER(strstr(s, "Matrice de confusion : IA seule") == NULL);   /* mode non lancé */
    VERIFIER(strstr(s, "par l'IA :") == NULL);

    /* --sans-ia ; durées en secondes ; mesure. */
    r.ia = EVAL_SANS_IA;
    m->duree_us = 2 * 1234567;
    m->duree_max_us = 9876543;
    chaine_vider(&md);
    VERIFIER_EGAL_ENTIER(evaluation_rapport(&r, t, &md), SM_OK);
    VERIFIER_EGAL_ENTIER(chaine_ajouter(&md, "", 1), SM_OK);
    VERIFIER(strstr(md.donnees, "| 1,23 s | 9,88 s |\n") != NULL);
    VERIFIER(strstr(md.donnees, "| IA seule | non mesur\xC3\xA9 (--sans-ia) |") != NULL);
    chaine_vider(&md);
    r.ia = EVAL_IA_INDISPONIBLE;
    VERIFIER_EGAL_ENTIER(evaluation_rapport_mesure(&r, (uint64_t)15 * 1024 * 1024 + 300000, &md), SM_OK);
    VERIFIER_EGAL_ENTIER(chaine_ajouter(&md, "", 1), SM_OK);
    VERIFIER(strstr(md.donnees, "| Mode | Temps moyen par e-mail | Temps max | Objectif |\n|---|---:|---:|---:|\n"
                                "| R\xC3\xA8gles seules | 1,23 s | 9,88 s | < 0,5 s |\n"
                                "| Avec l'IA (combin\xC3\xA9) | IA indisponible | \xE2\x80\x94 | < 10 s |\n") != NULL);
    VERIFIER(strstr(md.donnees, "Pic de m\xC3\xA9moire du processus supmail : 15,3 Mio") != NULL);
    chaine_vider(&md);
    VERIFIER_EGAL_ENTIER(evaluation_rapport_mesure(&r, 0, &md), SM_OK);
    VERIFIER_EGAL_ENTIER(chaine_ajouter(&md, "", 1), SM_OK);
    VERIFIER(strstr(md.donnees, "processus supmail : inconnu (") != NULL);
    VERIFIER_EGAL_ENTIER(evaluation_rapport(NULL, t, &md), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(evaluation_rapport(&r, t, NULL), SM_ERR_ARGUMENT);
    chaine_liberer(&md);
}

void suite_evaluation(void)
{
    LANCER(test_evaluation_csv_valide);
    LANCER(test_evaluation_csv_hostile);
    LANCER(test_evaluation_jeu_regles);
    LANCER(test_evaluation_jeu_faux_serveur);
    LANCER(test_evaluation_sans_cache);
    LANCER(test_evaluation_ia_seule_quarantaine);
    LANCER(test_evaluation_ia_indisponible);
    LANCER(test_evaluation_fichier_absent);
    LANCER(test_evaluation_mesurer);
    LANCER(test_evaluation_rapport_markdown);
}
