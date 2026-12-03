/* test_cli.c — interface en ligne de commande. */
#include "mini_test.h"
#include "outils_test.h"
#include "cli/cli.h"
#include "util/erreurs.h"
#include "util/journal.h"
#include "util/plateforme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Lance la CLI et capture ses deux sorties dans des fichiers temporaires. */
typedef struct {
    int   code;
    char *sortie;
    char *erreurs;
} Resultat;

static char *relire(FILE *f)
{
    fflush(f);
    long n = ftell(f);
    char *s = malloc((size_t)(n < 0 ? 0 : n) + 1);
    rewind(f);
    size_t lu = n > 0 ? fread(s, 1, (size_t)n, f) : 0;
    s[lu] = '\0';
    fclose(f);
    return s;
}

static Resultat lancer(int argc, const char **argv)
{
    char *d = mt_dossier_temp("capture");
    char *cs = pf_joindre(d, "sortie.txt");
    char *ce = pf_joindre(d, "erreurs.txt");
    FILE *s = pf_fopen(cs, "w+b");
    FILE *e = pf_fopen(ce, "w+b");
    Resultat r;
    journal_silencieux(1);
    r.code = cli_executer(argc, (char **)argv, s, e);
    r.sortie = relire(s);
    r.erreurs = relire(e);
    free(cs);
    free(ce);
    free(d);
    return r;
}

static void liberer(Resultat *r)
{
    free(r->sortie);
    free(r->erreurs);
}

static size_t compter_lignes_commencant_par(const char *texte, const char *debut)
{
    size_t n = 0;
    size_t lg = strlen(debut);
    for (const char *p = texte; *p != '\0';) {
        if (strncmp(p, debut, lg) == 0)
            n++;
        const char *lf = strchr(p, '\n');
        if (lf == NULL)
            break;
        p = lf + 1;
    }
    return n;
}

static void test_cli_sans_commande(void)
{
    const char *argv[] = { "supmail" };
    Resultat r = lancer(1, argv);
    VERIFIER_EGAL_ENTIER(r.code, 2);
    VERIFIER(strstr(r.erreurs, "surveiller") != NULL);
    VERIFIER(strstr(r.erreurs, "importer") != NULL);
    liberer(&r);

    const char *argv2[] = { "supmail", "inconnue" };
    r = lancer(2, argv2);
    VERIFIER_EGAL_ENTIER(r.code, 2);
    liberer(&r);
}

static void test_cli_analyser(void)
{
    const char *argv[] = { "supmail", "analyser", "tests/fixtures/02-latin1-qp.eml" };
    Resultat r = lancer(3, argv);
    VERIFIER_EGAL_ENTIER(r.code, 0);
    VERIFIER(strstr(r.sortie, "objet: R\xC3\xA9union du club\n") != NULL);
    VERIFIER(strstr(r.sortie, "entetes: ") != NULL);
    liberer(&r);

    const char *argv2[] = { "supmail", "analyser", "tests/fixtures/absent.eml" };
    r = lancer(3, argv2);
    VERIFIER_EGAL_ENTIER(r.code, 1);
    VERIFIER(strncmp(r.erreurs, "Erreur : ", 9) == 0);
    liberer(&r);
}

/* Importe les fixtures dans un dossier de données neuf ; renvoie ce dossier (à libérer). */
static char *importer_fixtures(Resultat *r)
{
    char *d = mt_dossier_temp("cli");
    const char *argv[] = { "supmail", "--donnees", d, "importer", "tests/fixtures" };
    *r = lancer(5, argv);
    return d;
}

static void test_cli_importer_puis_lister(void)
{
    Resultat r;
    char *d = importer_fixtures(&r);
    VERIFIER_EGAL_ENTIER(r.code, 0);
    /* 18 fixtures (01 à 16, puis 18 et 19 ; le numéro 17 est réservé à la capture réelle
     * anonymisée) : la 13 part en quarantaine, la 16 est un doublon de la 07. */
    VERIFIER(strstr(r.sortie, "18 fichier(s) copi\xC3\xA9(s)") != NULL);
    VERIFIER(strstr(r.sortie, "1 en quarantaine") != NULL);
    VERIFIER(strstr(r.sortie, "1 doublon(s)") != NULL);
    liberer(&r);

    const char *argv[] = { "supmail", "--donnees", d, "lister", "-n", "100" };
    r = lancer(6, argv);
    VERIFIER_EGAL_ENTIER(r.code, 0);
    VERIFIER_EGAL_ENTIER(compter_lignes_commencant_par(r.sortie, "#"), 17);
    size_t recus = 0, quarantaines = 0;
    for (const char *p = r.sortie; (p = strstr(p, "[recu]")) != NULL; p++)
        recus++;
    for (const char *p = r.sortie; (p = strstr(p, "[quarantaine]")) != NULL; p++)
        quarantaines++;
    VERIFIER_EGAL_ENTIER(recus, 16);
    VERIFIER_EGAL_ENTIER(quarantaines, 1);
    liberer(&r);
    free(d);
}

static void test_cli_afficher(void)
{
    Resultat r;
    char *d = importer_fixtures(&r);
    liberer(&r);
    const char *argv[] = { "supmail", "--donnees", d, "lister", "-n", "100" };
    r = lancer(6, argv);
    /* Identifiant de la ligne « Emploi du temps » (fixture 04). */
    const char *ligne = strstr(r.sortie, "Emploi du temps");
    while (ligne != NULL && ligne > r.sortie && ligne[-1] != '\n')
        ligne--;
    char id[16] = "0";
    if (ligne != NULL && ligne[0] == '#')
        sscanf(ligne + 1, "%15[0-9]", id);
    liberer(&r);

    const char *argv2[] = { "supmail", "--donnees", d, "afficher", id };
    r = lancer(5, argv2);
    VERIFIER_EGAL_ENTIER(r.code, 0);
    VERIFIER(strstr(r.sortie, "  - emploi.pdf (application/pdf, 15 octets) [non_analyse]") != NULL);
    VERIFIER(strstr(r.sortie, "Objet : Emploi du temps") != NULL);
    VERIFIER(strstr(r.sortie, "Extrait :") != NULL);
    liberer(&r);
    free(d);
}

static void test_cli_afficher_introuvable(void)
{
    char *d = mt_dossier_temp("cli_introuvable");
    const char *argv[] = { "supmail", "--donnees", d, "afficher", "9999" };
    Resultat r = lancer(5, argv);
    VERIFIER_EGAL_ENTIER(r.code, 1);
    VERIFIER_EGAL_TEXTE(r.erreurs, "Erreur : e-mail 9999 introuvable.\n");
    liberer(&r);
    free(d);
}

/* Lance « supmail --donnees <neuf> surveiller » pendant qu'un autre tient le verrou ; titulaire est
 * ce qu'il y a écrit (NULL : rien d'écrit, titulaire inconnu). */
static Resultat surveiller_verrou_tenu(const char *titulaire)
{
    char *d = mt_dossier_temp("cli_verrou");
    char *verrou = pf_joindre(d, "supmail.lock");
    Verrou *v = NULL;
    VERIFIER_EGAL_ENTIER(pf_verrou_prendre(verrou, &v), SM_OK);
    if (titulaire != NULL)
        VERIFIER_EGAL_ENTIER(pf_verrou_ecrire(v, titulaire), SM_OK);
    const char *argv[] = { "supmail", "--donnees", d, "surveiller" };
    Resultat r = lancer(4, argv);
    pf_verrou_rendre(v);
    free(verrou);
    free(d);
    return r;
}

/* Revue : le message dit qui tient vraiment le verrou (une surveillance, ou un import). */
static void test_cli_surveiller_deja_en_cours(void)
{
    Resultat r = surveiller_verrou_tenu("surveiller");
    VERIFIER_EGAL_ENTIER(r.code, 1);
    VERIFIER_EGAL_TEXTE(r.erreurs, "Erreur : une surveillance est d\xC3\xA9j\xC3\xA0 en cours.\n");
    liberer(&r);

    r = surveiller_verrou_tenu("importer");
    VERIFIER_EGAL_ENTIER(r.code, 1);
    VERIFIER_EGAL_TEXTE(r.erreurs, "Erreur : un import est en cours ; relancez la surveillance quand il "
                                   "sera termin\xC3\xA9.\n");
    liberer(&r);

    r = surveiller_verrou_tenu(NULL);
    VERIFIER_EGAL_ENTIER(r.code, 1);
    VERIFIER_EGAL_TEXTE(r.erreurs, "Erreur : un autre supmail (surveillance ou import) utilise d\xC3\xA9j\xC3\xA0 "
                                   "ce dossier de donn\xC3\xA9" "es.\n");
    liberer(&r);
}

/* Revue finale n°1 : « importer » ne traite tout de suite que les fichiers qu'il vient de copier,
 * pas un fichier posé à la main dans depot/ (peut-être encore en cours de copie). */
static void test_cli_importer_laisse_fichiers_a_la_main(void)
{
    char *d = mt_dossier_temp("cli_main");
    char *depot = pf_joindre(d, "depot");
    pf_creer_dossiers(depot);
    char *a_la_main = pf_joindre(depot, "main.eml");
    char *f01 = mt_chemin_fixture("01-texte-simple.eml");
    pf_copier_fichier(f01, a_la_main);
    mt_vieillir_fichier(a_la_main, 60);

    char *source = mt_dossier_temp("cli_source");
    char *dans_source = pf_joindre(source, "pj.eml");
    char *f04 = mt_chemin_fixture("04-pieces-jointes.eml");
    pf_copier_fichier(f04, dans_source);

    const char *argv[] = { "supmail", "--donnees", d, "importer", source };
    Resultat r = lancer(5, argv);
    VERIFIER_EGAL_ENTIER(r.code, 0);
    VERIFIER(strstr(r.sortie, "1 enregistr\xC3\xA9(s)") != NULL);
    VERIFIER(pf_existe(a_la_main));
    liberer(&r);
    free(f04);
    free(dans_source);
    free(source);
    free(f01);
    free(a_la_main);
    free(depot);
    free(d);
}

/* Source d'import neuve avec 01 et 04 (a.eml, b.eml) ; renvoie son chemin (à libérer). */
static char *source_deux_fichiers(const char *nom)
{
    char *source = mt_dossier_temp(nom);
    const char *fixtures[2] = { "01-texte-simple.eml", "04-pieces-jointes.eml" };
    const char *noms[2] = { "a.eml", "b.eml" };
    for (int i = 0; i < 2; i++) {
        char *src = mt_chemin_fixture(fixtures[i]);
        char *dst = pf_joindre(source, noms[i]);
        VERIFIER_EGAL_ENTIER(pf_copier_fichier(src, dst), SM_OK);
        free(dst);
        free(src);
    }
    return source;
}

static size_t compter_depot(const char *donnees)
{
    char *depot = pf_joindre(donnees, "depot");
    ListeFichiers l;
    pf_lister(depot, ".eml", &l);
    size_t n = l.nb;
    pf_liste_liberer(&l);
    free(depot);
    return n;
}

/* Lance « supmail --donnees <neuf> importer source » pendant qu'un autre tient le verrou ;
 * titulaire est ce qu'il y a écrit (NULL : rien d'écrit). *donnees reçoit le dossier (à libérer). */
static Resultat importer_verrou_tenu(const char *source, const char *titulaire, char **donnees)
{
    char *d = mt_dossier_temp("cli_verrou_pris");
    char *chemin_verrou = pf_joindre(d, "supmail.lock");
    Verrou *v = NULL;
    VERIFIER_EGAL_ENTIER(pf_verrou_prendre(chemin_verrou, &v), SM_OK);
    if (titulaire != NULL)
        VERIFIER_EGAL_ENTIER(pf_verrou_ecrire(v, titulaire), SM_OK);
    const char *argv[] = { "supmail", "--donnees", d, "importer", source };
    Resultat r = lancer(5, argv);
    pf_verrou_rendre(v);
    free(chemin_verrou);
    *donnees = d;
    return r;
}

/* Revue : « La surveillance en cours les traitera » seulement si le verrou est vraiment tenu par
 * une surveillance. Tenu par un autre import (qui ne traite que ses propres copies), ou par on ne
 * sait qui, les copies restent dans le dépôt sans que rien ne les traite : c'est une erreur. Une
 * autre erreur de verrou est une erreur aussi. */
static void test_cli_importer_verrou(void)
{
    char *source = source_deux_fichiers("cli_verrou_src");

    char *d = NULL;
    Resultat r = importer_verrou_tenu(source, "surveiller", &d);
    VERIFIER_EGAL_ENTIER(r.code, 0);
    VERIFIER(strstr(r.sortie, "La surveillance en cours les traitera.") != NULL);
    VERIFIER_EGAL_TEXTE(r.erreurs, "");
    VERIFIER_EGAL_ENTIER(compter_depot(d), 2);
    liberer(&r);
    free(d);

    r = importer_verrou_tenu(source, "importer", &d);
    VERIFIER_EGAL_ENTIER(r.code, 1);
    VERIFIER(strstr(r.sortie, "La surveillance en cours") == NULL);
    VERIFIER_EGAL_TEXTE(r.erreurs, "Erreur : un autre import est en cours ; les fichiers copi\xC3\xA9s restent "
                                   "dans le d\xC3\xA9p\xC3\xB4t, \xC2\xAB supmail surveiller \xC2\xBB les traitera.\n");
    VERIFIER_EGAL_ENTIER(compter_depot(d), 2);
    liberer(&r);
    free(d);

    r = importer_verrou_tenu(source, NULL, &d);
    VERIFIER_EGAL_ENTIER(r.code, 1);
    VERIFIER(strstr(r.sortie, "La surveillance en cours") == NULL);
    VERIFIER_EGAL_TEXTE(r.erreurs, "Erreur : un autre supmail (surveillance ou import) utilise d\xC3\xA9j\xC3\xA0 "
                                   "ce dossier de donn\xC3\xA9" "es ; les fichiers copi\xC3\xA9s restent dans le "
                                   "d\xC3\xA9p\xC3\xB4t, \xC2\xAB supmail surveiller \xC2\xBB les traitera.\n");
    VERIFIER_EGAL_ENTIER(compter_depot(d), 2);
    liberer(&r);
    free(d);

    /* Un import qui a tourné a écrit « importer » dans le verrou. */
    d = mt_dossier_temp("cli_verrou_libre");
    const char *argv_libre[] = { "supmail", "--donnees", d, "importer", source };
    r = lancer(5, argv_libre);
    VERIFIER_EGAL_ENTIER(r.code, 0);
    liberer(&r);
    char *chemin_verrou = pf_joindre(d, "supmail.lock");
    char titulaire[32];
    VERIFIER_EGAL_ENTIER(pf_verrou_lire(chemin_verrou, titulaire, sizeof titulaire), SM_OK);
    VERIFIER_EGAL_TEXTE(titulaire, "importer");
    free(chemin_verrou);
    free(d);

    /* supmail.lock est un dossier : le verrou ne peut pas être pris, sans qu'aucune surveillance
     * ne tourne. Les copies restent dans le dépôt, mais c'est une erreur. */
    d = mt_dossier_temp("cli_verrou_erreur");
    chemin_verrou = pf_joindre(d, "supmail.lock");
    VERIFIER_EGAL_ENTIER(pf_creer_dossiers(chemin_verrou), SM_OK);
    const char *argv2[] = { "supmail", "--donnees", d, "importer", source };
    r = lancer(5, argv2);
    VERIFIER_EGAL_ENTIER(r.code, 1);
    VERIFIER(strstr(r.sortie, "La surveillance en cours") == NULL);
    VERIFIER(strstr(r.erreurs, "Erreur : impossible de prendre le verrou (SM_ERR_ES)") != NULL);
    VERIFIER_EGAL_ENTIER(compter_depot(d), 2);
    liberer(&r);
    free(chemin_verrou);
    free(d);
    free(source);
}

/* Revue : une copie qui échoue n'arrête pas l'import ; les autres fichiers sont copiés et traités,
 * l'échec est signalé (code 1). Le verrouillage du fichier source n'existe que sous Windows. */
static void test_cli_importer_copie_ratee(void)
{
#if defined(_WIN32)
    char *source = source_deux_fichiers("cli_copie_src");
    char *a = pf_joindre(source, "a.eml");
    void *bloc = mt_bloquer_lecture(a);
    VERIFIER(bloc != NULL);
    char *d = mt_dossier_temp("cli_copie_ratee");
    const char *argv[] = { "supmail", "--donnees", d, "importer", source };
    Resultat r = lancer(5, argv);
    mt_debloquer(bloc);
    VERIFIER_EGAL_ENTIER(r.code, 1);
    VERIFIER(strstr(r.sortie, "1 fichier(s) copi\xC3\xA9(s)") != NULL);
    VERIFIER(strstr(r.sortie, "1 enregistr\xC3\xA9(s)") != NULL);
    VERIFIER(strstr(r.erreurs, "Erreur : 1 fichier(s) n'ont pas pu \xC3\xAAtre copi\xC3\xA9s") != NULL);
    liberer(&r);
    free(d);
    free(a);
    free(source);
#endif
}

/* Revue : « importer » avec un dossier source accentué passé en argument (argv en UTF-8, comme le
 * reconstruit pf_arguments_utf8 sous Windows). */
static void test_cli_importer_dossier_accentue(void)
{
    char *base = mt_dossier_temp("cli_accents");
    char *source = pf_joindre(base, "T\xC3\xA9l\xC3\xA9" "chargements \xC3\xA9t\xC3\xA9");
    VERIFIER_EGAL_ENTIER(pf_creer_dossiers(source), SM_OK);
    char *f04 = mt_chemin_fixture("04-pieces-jointes.eml");
    char *dst = pf_joindre(source, "\xC3\x89" "preuve n\xC2\xB0" "1.eml");
    VERIFIER_EGAL_ENTIER(pf_copier_fichier(f04, dst), SM_OK);
    char *d = mt_dossier_temp("cli_accents_donnees");
    const char *argv[] = { "supmail", "--donnees", d, "importer", source };
    Resultat r = lancer(5, argv);
    if (r.code != 0)
        printf("    erreurs : %s\n", r.erreurs);
    VERIFIER_EGAL_ENTIER(r.code, 0);
    VERIFIER(strstr(r.sortie, "1 fichier(s) copi\xC3\xA9(s)") != NULL);
    VERIFIER(strstr(r.sortie, "1 enregistr\xC3\xA9(s)") != NULL);
    VERIFIER(pf_existe(dst));   /* source intacte */
    liberer(&r);
    free(d);
    free(dst);
    free(f04);
    free(source);
    free(base);
}

/* Revue : SUPMAIL_DONNEES avec un chemin accentué (lu en UTF-8, pas dans la page de code ANSI). */
static void test_cli_variable_donnees_accentuee(void)
{
    char *base = mt_dossier_temp("cli_env");
    char *donnees = pf_joindre(base, "Donn\xC3\xA9" "es \xC3\xA9t\xC3\xA9");
    VERIFIER_EGAL_ENTIER(mt_definir_env("SUPMAIL_DONNEES", donnees), 0);
    const char *argv[] = { "supmail", "lister" };
    Resultat r = lancer(2, argv);
    VERIFIER_EGAL_ENTIER(mt_definir_env("SUPMAIL_DONNEES", NULL), 0);
    VERIFIER_EGAL_ENTIER(r.code, 0);
    VERIFIER_EGAL_TEXTE(r.erreurs, "");
    char *bd = pf_joindre(donnees, "supmail.db");
    VERIFIER(pf_existe(bd));
    free(bd);
    liberer(&r);
    free(donnees);
    free(base);
}

void suite_cli(void)
{
    LANCER(test_cli_variable_donnees_accentuee);
    LANCER(test_cli_importer_dossier_accentue);
    LANCER(test_cli_importer_verrou);
    LANCER(test_cli_importer_copie_ratee);
    LANCER(test_cli_importer_laisse_fichiers_a_la_main);
    LANCER(test_cli_sans_commande);
    LANCER(test_cli_analyser);
    LANCER(test_cli_importer_puis_lister);
    LANCER(test_cli_afficher);
    LANCER(test_cli_afficher_introuvable);
    LANCER(test_cli_surveiller_deja_en_cours);
}
