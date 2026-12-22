/* cli.c — interface en ligne de commande (voir cli.h). */
#include "cli/cli.h"
#include "cli/evaluation.h"
#include "agents/agents_ia.h"
#include "agents/categories.h"
#include "agents/decision.h"
#include "agents/echeances.h"
#include "agents/export_ics.h"
#include "agents/regles.h"
#include "intake/reglages.h"
#include "intake/surveillance.h"
#include "intake/traitement.h"
#include "mime/avertissements.h"
#include "mime/email.h"
#include "security/securite.h"
#include "storage/stockage.h"
#include "util/arene.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/journal.h"
#include "util/plateforme.h"
#include "util/temps.h"
#include "util/terminal.h"
#include "util/utf8.h"
#include "web/api.h"
#include "web/serveur.h"

#include "cJSON.h"

#include <signal.h>
#include <stdlib.h>
#include <string.h>

#define LISTER_DEFAUT 20
#define OBJET_POINTS_MAX 50
#define JUSTIFICATION_POINTS_MAX 100

static const char *const USAGE =
    "Usage : supmail [--donnees DOSSIER] <commande> [arguments]\n"
    "\n"
    "Commandes :\n"
    "  surveiller [--conserver] [--port N] [--sans-web] [--sans-ia]\n"
    "                             traite le dossier de d\xC3\xA9p\xC3\xB4t toutes les secondes et sert le tableau de bord\n"
    "                             sur http://127.0.0.1:N (8080 par d\xC3\xA9" "faut) ; Ctrl+C pour arr\xC3\xAAter\n"
    "  tableau [--port N]         sert seulement le tableau de bord (Ctrl+C pour arr\xC3\xAAter)\n"
    "  importer [--sans-ia] <dossier>\n"
    "                             copie les fichiers .eml d'un dossier dans le d\xC3\xA9p\xC3\xB4t et les traite\n"
    "  lister [-n N]              affiche les N derniers e-mails enregistr\xC3\xA9s (20 par d\xC3\xA9" "faut)\n"
    "  afficher <id>              affiche un e-mail enregistr\xC3\xA9 : classement, pi\xC3\xA8" "ces jointes, alertes,\n"
    "                             \xC3\xA9v\xC3\xA9nements\n"
    "  analyser <fichier.eml>     analyse un fichier sans rien enregistrer\n"
    "  exporter-ics <fichier>     \xC3\xA9" "crit les \xC3\xA9v\xC3\xA9nements actifs dans un calendrier .ics (Outlook, Google\n"
    "                             Agenda)\n"
    "  resume [--jour AAAA-MM-JJ] r\xC3\xA9sum\xC3\xA9 du jour (aujourd'hui par d\xC3\xA9" "faut) : e-mails re\xC3\xA7us par\n"
    "                             cat\xC3\xA9gorie, examens et devoirs des 7 jours\n"
    "  reclasser                  classe avec les r\xC3\xA8gles les e-mails enregistr\xC3\xA9s sans classement\n"
    "  evaluer [--sans-ia] [--rapport <fichier.md>] <dossier>\n"
    "                             pr\xC3\xA9" "cision du tri sur un jeu \xC3\xA9tiquet\xC3\xA9 (fichiers .eml et etiquettes.csv) :\n"
    "                             r\xC3\xA8gles seules, IA seule, combin\xC3\xA9 ; rappel des \xC3\xA9v\xC3\xA9nements, temps\n"
    "                             par e-mail ; rien n'est enregistr\xC3\xA9\n"
    "  mesurer [--sans-ia] <dossier>\n"
    "                             temps moyen et maximal par e-mail (r\xC3\xA8gles seules, avec l'IA) et pic de\n"
    "                             m\xC3\xA9moire, sur les fichiers .eml du dossier ; rien n'est enregistr\xC3\xA9\n"
    "\n"
    "--sans-ia : classement par les r\xC3\xA8gles seules, sans l'IA locale (llama-server).\n"
    "Port : 1024 \xC3\xA0 65535, ou 0 pour un port libre choisi par le syst\xC3\xA8me.\n"
    "Dossier de donn\xC3\xA9" "es : --donnees, sinon la variable SUPMAIL_DONNEES,\n"
    "sinon %LOCALAPPDATA%\\SupMail (Windows) ou ~/.local/share/supmail (Linux).\n";

static volatile sig_atomic_t arret_demande = 0;

static CliCrochet crochet_boucle = NULL;
static void      *contexte_crochet = NULL;

void cli_definir_crochet(CliCrochet crochet, void *contexte)
{
    crochet_boucle = crochet;
    contexte_crochet = contexte;
}

static void sur_ctrl_c(int signal_recu)
{
    (void)signal_recu;
    arret_demande = 1;
}

static int usage(FILE *erreurs)
{
    fputs(USAGE, erreurs);
    return 2;
}

/* Nombre entier positif ; -1 si invalide. */
static long long lire_entier(const char *s)
{
    if (s == NULL || *s == '\0')
        return -1;
    char *fin = NULL;
    long long v = strtoll(s, &fin, 10);
    return (*fin == '\0' && v >= 0) ? v : -1;
}

static char *dossier_donnees(const char *option)
{
    if (option != NULL)
        return pf_joindre(option, "");
    char *env = pf_variable_env("SUPMAIL_DONNEES");   /* UTF-8, même sous Windows */
    if (env != NULL && env[0] != '\0') {
        char *r = pf_joindre(env, "");
        free(env);
        return r;
    }
    free(env);
    char *defaut = NULL;
    pf_dossier_donnees_defaut(&defaut);
    return defaut;
}

/* Prépare le dossier de données et ouvre la base. */
static int ouvrir(const char *donnees, Stockage **s, FILE *erreurs)
{
    if (intake_preparer_dossiers(donnees) != SM_OK) {
        fprintf(erreurs, "Erreur : impossible de cr\xC3\xA9" "er le dossier de donn\xC3\xA9" "es %s.\n", donnees);
        return 1;
    }
    char *bd = pf_joindre(donnees, "supmail.db");
    int code = bd ? stockage_ouvrir(s, bd) : SM_ERR_MEMOIRE;
    free(bd);
    if (code != SM_OK) {
        fprintf(erreurs, "Erreur : impossible d'ouvrir la base de donn\xC3\xA9" "es (%s).\n", sm_code_texte(code));
        return 1;
    }
    return 0;
}

static void erreur_reglages(FILE *erreurs, int code)
{
    fprintf(erreurs, "Erreur : lecture des r\xC3\xA9glages impossible (%s).\n", sm_code_texte(code));
}

/* Seuils de sécurité et listes de l'expéditeur, lus dans la table reglages (intake/reglages.h).
 * Tout vit dans l'arène a. */
static int charger_securite(Stockage *s, Arene *a, ConfigSecurite *c, FILE *erreurs)
{
    int code = a != NULL ? reglages_charger_securite(s, a, c) : SM_ERR_MEMOIRE;
    if (code != SM_OK) {
        erreur_reglages(erreurs, code);
        return 1;
    }
    return 0;
}

static void ouvrir_journal(const char *donnees)
{
    char *j = pf_joindre(donnees, "journal");
    char *f = j ? pf_joindre(j, "supmail.log") : NULL;
    if (f != NULL)
        journal_ouvrir(f);
    free(f);
    free(j);
}

/* ---- Verrou du dossier de données ---- */

/* Ce qu'écrit dans supmail.lock le processus qui le tient. */
#define TITULAIRE_SURVEILLER "surveiller"
#define TITULAIRE_SURVEILLER_REGLE "surveiller:depot-regle"   /* lit le dossier_depot réglé, pas <données>/depot */
#define TITULAIRE_IMPORTER   "importer"

typedef enum { AUTRE_INCONNU, AUTRE_SURVEILLANCE, AUTRE_SURVEILLANCE_REGLEE, AUTRE_IMPORT } AutreTitulaire;

/* Prend le verrou du dossier de données et y écrit titulaire. SM_ERR_VERROU s'il est déjà tenu :
 * *autre dit alors par qui, d'après ce que le titulaire y a écrit (inconnu s'il n'a encore rien
 * écrit, ou si le fichier est illisible). */
static int prendre_verrou(const char *donnees, const char *titulaire, Verrou **v, AutreTitulaire *autre)
{
    *v = NULL;
    *autre = AUTRE_INCONNU;
    char *chemin = pf_joindre(donnees, "supmail.lock");
    if (chemin == NULL)
        return SM_ERR_MEMOIRE;
    int code = pf_verrou_prendre(chemin, v);
    if (code == SM_OK) {
        pf_verrou_ecrire(*v, titulaire);   /* sans lui, un autre dira seulement « inconnu » */
    } else if (code == SM_ERR_VERROU) {
        char texte[32];
        if (pf_verrou_lire(chemin, texte, sizeof texte) == SM_OK) {
            if (strcmp(texte, TITULAIRE_SURVEILLER) == 0)
                *autre = AUTRE_SURVEILLANCE;
            else if (strcmp(texte, TITULAIRE_SURVEILLER_REGLE) == 0)
                *autre = AUTRE_SURVEILLANCE_REGLEE;
            else if (strcmp(texte, TITULAIRE_IMPORTER) == 0)
                *autre = AUTRE_IMPORT;
        }
    }
    free(chemin);
    return code;
}

#define MESSAGE_AUTRE_SUPMAIL \
    "Erreur : un autre supmail (surveillance ou import) utilise d\xC3\xA9j\xC3\xA0 ce dossier de donn\xC3\xA9" "es"
#define MESSAGE_COPIES_EN_ATTENTE \
    " ; les fichiers copi\xC3\xA9s restent dans le d\xC3\xA9p\xC3\xB4t, \xC2\xAB supmail surveiller \xC2\xBB les traitera.\n"
#define MESSAGE_RIEN_IMPORTE \
    " ; rien n'a \xC3\xA9t\xC3\xA9 import\xC3\xA9, car la surveillance lit le dossier de d\xC3\xA9p\xC3\xB4t r\xC3\xA9gl\xC3\xA9 " \
    "et non celui de l'import : relancez l'import quand il sera termin\xC3\xA9.\n"

/* ---- Tableau de bord (serveur web) ---- */

/* Port de --port : 0, ou 1024 à 65535 (les ports privilégiés, dont 80, sont refusés). 1 si valide. */
static int lire_port(const char *s, int *port)
{
    size_t n = s != NULL ? strlen(s) : 0;
    if (n == 0 || n > 5)
        return 0;
    long v = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9')
            return 0;
        v = v * 10 + (s[i] - '0');
    }
    if (v != 0 && (v < 1024 || v > 65535))
        return 0;
    *port = (int)v;
    return 1;
}

#define MESSAGE_PORT_INVALIDE \
    "Erreur : port invalide : choisissez un port entre 1024 et 65535 (0 : port libre choisi par le " \
    "syst\xC3\xA8me).\n"

/* Démarre le serveur web avec l'API au-dessus de s. Chaque échec de serveur_demarrer a son
 * message en français. 0 si démarré (*w), 1 sinon. */
static int demarrer_web(Stockage *s, const char *donnees, int port, ContexteApi *api, ServeurWeb **w,
                        int surveillance, FILE *sortie, FILE *erreurs)
{
    api_contexte_defaut(api, s);
    api->dossier_donnees = donnees;   /* dossier_depot comparé aux dossiers de SupMail */
    int code = serveur_demarrer(w, port, api_gerer, api);
    if (code == SM_ERR_ES) {
        fprintf(erreurs, "Erreur : le port %d est d\xC3\xA9j\xC3\xA0 utilis\xC3\xA9 (un autre supmail ?) ou ne "
                         "peut pas \xC3\xAAtre ouvert : choisissez-en un autre avec --port%s.\n", port,
                surveillance ? ", ou lancez \xC2\xAB supmail surveiller --sans-web \xC2\xBB" : "");
        return 1;
    }
    if (code == SM_ERR_ARGUMENT) {
        fprintf(erreurs, "Erreur : le serveur web refuse le port %d : choisissez un port entre 1024 et "
                         "65535 (jamais 80).\n", port);
        return 1;
    }
    if (code == SM_ERR_MEMOIRE) {
        fputs("Erreur : m\xC3\xA9moire insuffisante pour d\xC3\xA9marrer le tableau de bord.\n", erreurs);
        return 1;
    }
    if (code != SM_OK) {
        fprintf(erreurs, "Erreur : impossible de d\xC3\xA9marrer le tableau de bord (%s).\n", sm_code_texte(code));
        return 1;
    }
    fprintf(sortie, "Tableau de bord : http://127.0.0.1:%d/\n", serveur_port(*w));
    fflush(sortie);
    return 0;
}

/* Une tranche d'attente de la boucle : le serveur web tourne (ou on dort), puis le crochet des
 * tests peut demander l'arrêt. */
static void attendre_tranche(void *contexte, int ms)
{
    ServeurWeb *w = contexte;
    if (w != NULL)
        serveur_attendre(w, ms);
    else
        pf_dormir_ms((unsigned)ms);
    if (crochet_boucle != NULL && crochet_boucle(contexte_crochet, w))
        arret_demande = 1;
}

/* ---- surveiller ---- */

/* Agents de la phase 4 (agents_ia.h), sur la boucle du tableau de bord s'il y en a un. NULL
 * (mémoire insuffisante) : classement par les règles seules. */
static AgentsIa *creer_agents_ia(Stockage *s, const ConfigSecurite *cfg, ServeurWeb *w, int sans_ia,
                                 FILE *erreurs)
{
    AgentsIa *ia = NULL;
    if (agents_ia_creer(&ia, s, cfg, w != NULL ? serveur_boucle(w) : NULL, sans_ia) != SM_OK)
        fputs("Erreur : m\xC3\xA9moire insuffisante, classement par les r\xC3\xA8gles seules.\n", erreurs);
    return ia;
}

/* Dossier de dépôt réglé (page Réglages), lu au démarrage seulement ; *depot NULL : <données>/depot.
 * 0, ou 1 (message écrit) si le réglage est illisible ou le dossier inutilisable. */
static int lire_depot_regle(Stockage *s, const char *donnees, Arene *a, const char **depot, FILE *erreurs)
{
    *depot = NULL;
    Reglages r;
    int code = a != NULL ? reglages_lire(s, a, &r) : SM_ERR_MEMOIRE;
    if (code != SM_OK) {
        erreur_reglages(erreurs, code);
        return 1;
    }
    if (r.dossier_depot == NULL)
        return 0;
    code = intake_verifier_depot(donnees, r.dossier_depot);
    if (code == SM_ERR_ARGUMENT) {
        fputs("Erreur : le dossier de d\xC3\xA9p\xC3\xB4t r\xC3\xA9gl\xC3\xA9 est un dossier de SupMail (donn\xC3\xA9" "es, "
              "traites, quarantaine, journal ou tmp) : choisissez-en un autre dans la page R\xC3\xA9glages.\n", erreurs);
        return 1;
    }
    if (code != SM_OK) {
        fprintf(erreurs, "Erreur : dossier de d\xC3\xA9p\xC3\xB4t r\xC3\xA9gl\xC3\xA9 inutilisable (%s) : il doit pouvoir \xC3\xAAtre "
                         "cr\xC3\xA9\xC3\xA9 et se trouver sur le m\xC3\xAAme disque que le dossier de donn\xC3\xA9" "es.\n",
                sm_code_texte(code));
        return 1;
    }
    *depot = r.dossier_depot;
    return 0;
}

/* 1 si un dossier de dépôt est réglé (une surveillance ne lira pas <données>/depot) ; 0 sinon, ou
 * si la base ne peut pas être lue (rien ne change alors). Sans le verrou : lecture seule. */
static int depot_regle(const char *donnees)
{
    char *bd = pf_joindre(donnees, "supmail.db");
    Stockage *s = NULL;
    Arene *a = arene_creer(0);
    Reglages r;
    int regle = bd != NULL && a != NULL && stockage_ouvrir(&s, bd) == SM_OK
             && reglages_lire(s, a, &r) == SM_OK && r.dossier_depot != NULL;
    stockage_fermer(s);
    arene_liberer(a);
    free(bd);
    return regle;
}

static int cmd_surveiller(const char *donnees, int conserver, int web, int port, int sans_ia,
                          FILE *sortie, FILE *erreurs)
{
    if (intake_preparer_dossiers(donnees) != SM_OK) {
        fprintf(erreurs, "Erreur : impossible de pr\xC3\xA9parer le dossier de donn\xC3\xA9" "es %s.\n", donnees);
        return 1;
    }
    Verrou *v = NULL;
    AutreTitulaire autre;
    int code = prendre_verrou(donnees, TITULAIRE_SURVEILLER, &v, &autre);
    if (code == SM_ERR_VERROU) {
        if (autre == AUTRE_SURVEILLANCE || autre == AUTRE_SURVEILLANCE_REGLEE)
            fputs("Erreur : une surveillance est d\xC3\xA9j\xC3\xA0 en cours.\n", erreurs);
        else if (autre == AUTRE_IMPORT)
            fputs("Erreur : un import est en cours ; relancez la surveillance quand il sera termin\xC3\xA9.\n",
                  erreurs);
        else
            fputs(MESSAGE_AUTRE_SUPMAIL ".\n", erreurs);
        return 1;
    }
    if (code != SM_OK) {
        fprintf(erreurs, "Erreur : impossible de prendre le verrou (%s).\n", sm_code_texte(code));
        return 1;
    }
    Stockage *s = NULL;
    if (ouvrir(donnees, &s, erreurs) != 0) {
        pf_verrou_rendre(v);
        return 1;
    }
    /* Seuils relus avant chaque passe : un changement de la page Réglages s'applique à la
     * passe suivante. */
    SecuriteVivante sv;
    ContexteApi api;
    ServeurWeb *w = NULL;
    Arene *ar = arene_creer(0);   /* le dossier de dépôt réglé, pour toute la surveillance */
    const char *depot_regle = NULL;
    int echec = lire_depot_regle(s, donnees, ar, &depot_regle, erreurs);
    if (!echec && depot_regle != NULL)
        pf_verrou_ecrire(v, TITULAIRE_SURVEILLER_REGLE);   /* « importer » ne promettra rien à tort */
    code = echec ? SM_ERR_ARGUMENT : reglages_securite_ouvrir(&sv, s);
    if (!echec && code != SM_OK)
        erreur_reglages(erreurs, code);
    if (code != SM_OK || (web && demarrer_web(s, donnees, port, &api, &w, 1, sortie, erreurs) != 0)) {
        if (code == SM_OK)
            reglages_securite_fermer(&sv);
        arene_liberer(ar);
        stockage_fermer(s);
        pf_verrou_rendre(v);
        return 1;
    }
    ouvrir_journal(donnees);
    ContexteIntake ctx;
    intake_contexte_defaut(&ctx, donnees, s);
    ctx.conserver = conserver;
    ctx.dossier_depot = depot_regle;
    reglages_brancher(&ctx, &sv);   /* limite de débit comprise (§7.1) */
    AgentsIa *ia = creer_agents_ia(s, &sv.config, w, sans_ia, erreurs);
    ctx.agents = agents_ia_crochets(ia);
    char *depot = intake_chemin_depot(&ctx);
    fprintf(sortie, "Surveillance de %s \xE2\x80\x94 Ctrl+C pour arr\xC3\xAAter.\n", depot ? depot : donnees);
    fflush(sortie);
    free(depot);
    arret_demande = 0;
    signal(SIGINT, sur_ctrl_c);
    /* Une seule boucle : une passe par seconde, le serveur web entre deux (tranches de 100 ms). */
    intake_surveiller_avec(&ctx, &arret_demande, attendre_tranche, w);
    signal(SIGINT, SIG_DFL);
    agents_ia_liberer(ia);   /* avant la boucle du tableau de bord, qu'il partage */
    serveur_arreter(w);
    fputs("Surveillance arr\xC3\xAAt\xC3\xA9" "e.\n", sortie);
    journal_fermer();
    reglages_securite_fermer(&sv);
    arene_liberer(ar);
    stockage_fermer(s);
    pf_verrou_rendre(v);
    return 0;
}

/* ---- tableau ---- */

/* Le serveur web seul. Pas de verrou : « surveiller --sans-web » peut traiter le dépôt à côté
 * (SQLite gère les deux processus). */
static int cmd_tableau(const char *donnees, int port, FILE *sortie, FILE *erreurs)
{
    Stockage *s = NULL;
    if (ouvrir(donnees, &s, erreurs) != 0)
        return 1;
    ContexteApi api;
    ServeurWeb *w = NULL;
    if (demarrer_web(s, donnees, port, &api, &w, 0, sortie, erreurs) != 0) {
        stockage_fermer(s);
        return 1;
    }
    ouvrir_journal(donnees);   /* lignes d'audit des réglages, règles et événements */
    fputs("Ctrl+C pour arr\xC3\xAAter.\n", sortie);
    fflush(sortie);
    arret_demande = 0;
    signal(SIGINT, sur_ctrl_c);
    while (!arret_demande)
        attendre_tranche(w, 100);
    signal(SIGINT, SIG_DFL);
    serveur_arreter(w);
    fputs("Tableau de bord arr\xC3\xAAt\xC3\xA9.\n", sortie);
    journal_fermer();
    stockage_fermer(s);
    return 0;
}

/* ---- importer ---- */

static int cmd_importer(const char *donnees, const char *source, int sans_ia, FILE *sortie, FILE *erreurs)
{
    if (intake_preparer_dossiers(donnees) != SM_OK) {
        fprintf(erreurs, "Erreur : impossible de cr\xC3\xA9" "er le dossier de donn\xC3\xA9" "es %s.\n", donnees);
        return 1;
    }
    size_t nb = 0;
    ListeFichiers crees;
    size_t echecs = 0;
    int code = intake_importer(donnees, source, &nb, &echecs, &crees);
    if (code == SM_ERR_INTROUVABLE) {
        fprintf(erreurs, "Erreur : dossier introuvable : %s\n", source);
        return 1;
    }
    fprintf(sortie, "%zu fichier(s) copi\xC3\xA9(s) dans le d\xC3\xA9p\xC3\xB4t.\n", nb);
    if (code != SM_OK) {
        fprintf(erreurs, "Erreur : copie interrompue (%s).\n", sm_code_texte(code));
        pf_liste_liberer(&crees);
        return 1;
    }
    /* Les copies réussies sont traitées quand même ; le code de sortie signale l'échec partiel. */
    int resultat = 0;
    if (echecs > 0) {
        fprintf(erreurs, "Erreur : %zu fichier(s) n'ont pas pu \xC3\xAAtre copi\xC3\xA9s "
                         "(illisibles, ou ouverts par un autre programme).\n", echecs);
        resultat = 1;
    }

    Verrou *v = NULL;
    AutreTitulaire autre;
    code = prendre_verrou(donnees, TITULAIRE_IMPORTER, &v, &autre);
    /* Tenu par un autre import ou par on ne sait qui, avec un dossier de dépôt réglé : aucune
     * surveillance ne lira <données>/depot, nos copies y resteraient aussi. */
    int regle = code == SM_ERR_VERROU
             && (autre == AUTRE_SURVEILLANCE_REGLEE || (autre != AUTRE_SURVEILLANCE && depot_regle(donnees)));
    if (regle) {
        /* Elle ne lit pas <données>/depot : nos copies y resteraient sans fin ; la source reste. */
        char *depot = pf_joindre(donnees, "depot");
        for (size_t i = 0; depot != NULL && i < crees.nb; i++) {
            char *f = pf_joindre(depot, crees.noms[i]);
            if (f != NULL)
                pf_supprimer(f);
            free(f);
        }
        free(depot);
        pf_liste_liberer(&crees);
        if (autre == AUTRE_SURVEILLANCE_REGLEE)
            fputs("Erreur : la surveillance en cours lit le dossier de d\xC3\xA9p\xC3\xB4t r\xC3\xA9gl\xC3\xA9, pas celui-ci ; "
                  "rien n'a \xC3\xA9t\xC3\xA9 import\xC3\xA9. D\xC3\xA9posez les fichiers dans le dossier de d\xC3\xA9p\xC3\xB4t "
                  "r\xC3\xA9gl\xC3\xA9, ou arr\xC3\xAAtez la surveillance puis relancez l'import.\n", erreurs);
        else if (autre == AUTRE_IMPORT)
            fputs("Erreur : un autre import est en cours" MESSAGE_RIEN_IMPORTE, erreurs);
        else
            fputs(MESSAGE_AUTRE_SUPMAIL MESSAGE_RIEN_IMPORTE, erreurs);
        return 1;
    }
    if (code == SM_ERR_VERROU) {
        pf_liste_liberer(&crees);
        if (autre == AUTRE_SURVEILLANCE) {
            fputs("La surveillance en cours les traitera.\n", sortie);
            return resultat;
        }
        /* Un autre import ne traite que ses propres copies : les nôtres attendront une surveillance. */
        if (autre == AUTRE_IMPORT)
            fputs("Erreur : un autre import est en cours" MESSAGE_COPIES_EN_ATTENTE, erreurs);
        else
            fputs(MESSAGE_AUTRE_SUPMAIL MESSAGE_COPIES_EN_ATTENTE, erreurs);
        return 1;
    }
    if (code != SM_OK) {
        pf_liste_liberer(&crees);
        fprintf(erreurs, "Erreur : impossible de prendre le verrou (%s) ; les fichiers copi\xC3\xA9s "
                         "restent dans le d\xC3\xA9p\xC3\xB4t.\n", sm_code_texte(code));
        return 1;
    }
    Stockage *s = NULL;
    if (ouvrir(donnees, &s, erreurs) != 0) {
        pf_liste_liberer(&crees);
        pf_verrou_rendre(v);
        return 1;
    }
    Arene *a = arene_creer(0);
    ConfigSecurite cfg;
    if (charger_securite(s, a, &cfg, erreurs) != 0) {
        arene_liberer(a);
        pf_liste_liberer(&crees);
        stockage_fermer(s);
        pf_verrou_rendre(v);
        return 1;
    }
    /* Pas de limite de débit : l'utilisateur importe ses propres fichiers (§7.1 vise ce qui
     * arrive tout seul dans le dépôt). */
    cfg.debit_max = 0;
    ouvrir_journal(donnees);
    ContexteIntake ctx;
    intake_contexte_defaut(&ctx, donnees, s);
    ctx.securite = &cfg;
    ctx.taille_max = cfg.taille_email_max;
    AgentsIa *ia = creer_agents_ia(s, &cfg, NULL, sans_ia, erreurs);
    ctx.agents = agents_ia_crochets(ia);
    /* Seuls les fichiers que nous venons de copier (complets) sont traités tout de suite ;
     * un fichier posé à la main dans depot/ attend d'être stable, comme avec « surveiller ». */
    EtatPasses *etat = intake_etat_creer();
    code = etat ? SM_OK : SM_ERR_MEMOIRE;
    for (size_t i = 0; code == SM_OK && i < crees.nb; i++)
        code = intake_etat_marquer_pret(etat, crees.noms[i]);
    pf_liste_liberer(&crees);
    StatsPasse st;
    memset(&st, 0, sizeof st);
    if (code == SM_OK)
        code = intake_passe(&ctx, etat, &st);
    intake_etat_liberer(etat);
    agents_ia_liberer(ia);
    journal_fermer();
    arene_liberer(a);
    stockage_fermer(s);
    pf_verrou_rendre(v);
    if (code != SM_OK) {
        fprintf(erreurs, "Erreur : traitement impossible (%s).\n", sm_code_texte(code));
        return 1;
    }
    fprintf(sortie, "Trait\xC3\xA9s : %zu enregistr\xC3\xA9(s), %zu doublon(s), %zu en quarantaine, %zu \xC3\xA0 r\xC3\xA9" "essayer.\n",
            st.enregistres, st.doublons, st.quarantaines, st.reessais);
    return resultat;
}

/* ---- lister ---- */

/* Texte venu d'un e-mail (ou de la base), prêt pour le terminal : contrôles et séquences
 * d'échappement remplacés (util/terminal.h). Mémoire insuffisante : "?" plutôt que le texte brut. */
static const char *ecran(Arene *a, const char *s, unsigned options)
{
    const char *t = terminal_texte(a, s, options);
    return t != NULL ? t : "?";
}

/* Confiance en pour cent, arrondie (0,72 → 72). */
static int pour_cent(double confiance)
{
    if (!(confiance > 0))
        return 0;
    if (confiance >= 1)
        return 100;
    return (int)(confiance * 100 + 0.5);
}

static int cmd_lister(const char *donnees, int n, FILE *sortie, FILE *erreurs)
{
    Stockage *s = NULL;
    if (ouvrir(donnees, &s, erreurs) != 0)
        return 1;
    Arene *a = arene_creer(0);
    ResumeEmail *r = NULL;
    size_t nb = 0;
    int code = a ? stockage_lister(s, n, a, &r, &nb) : SM_ERR_MEMOIRE;
    if (code != SM_OK) {
        fprintf(erreurs, "Erreur : lecture de la base impossible (%s).\n", sm_code_texte(code));
    } else if (nb == 0) {
        fputs("Aucun e-mail enregistr\xC3\xA9.\n", sortie);
    }
    for (size_t i = 0; code == SM_OK && i < nb; i++) {
        char date[17];
        temps_local_court(r[i].date_reception, date);
        const char *objet = ecran(a, r[i].objet, 0);
        size_t lg = utf8_couper(objet, OBJET_POINTS_MAX);
        const FicheClassification *c = &r[i].classification;
        char classement[64];
        if (c->presente)
            snprintf(classement, sizeof classement, "%s (%d %%)", categorie_libelle(c->categorie),
                     pour_cent(c->confiance));
        else
            snprintf(classement, sizeof classement, "non class\xC3\xA9");
        char evenements[48] = "";
        if (r[i].nb_evenements > 0)
            snprintf(evenements, sizeof evenements, "  %zu \xC3\xA9v\xC3\xA9nement(s)", r[i].nb_evenements);
        fprintf(sortie, "#%lld  %s  %s  %.*s  [%s]  PJ:%d%s  %s%s%s\n", (long long)r[i].id, date,
                r[i].expediteur[0] ? ecran(a, r[i].expediteur, 0) : "(inconnu)", (int)lg, objet,
                ecran(a, r[i].statut, 0), r[i].nb_pieces, r[i].suspect ? "  SUSPECT" : "", classement,
                evenements, r[i].ignore ? "  ignor\xC3\xA9" : "");
        /* Justification de l'agent a (elle peut citer l'expéditeur ou un mot de l'objet). */
        if (c->presente && c->justification != NULL && c->justification[0] != '\0') {
            const char *j = ecran(a, c->justification, 0);
            fprintf(sortie, "      %.*s\n", (int)utf8_couper(j, JUSTIFICATION_POINTS_MAX), j);
        }
    }
    arene_liberer(a);
    stockage_fermer(s);
    return code == SM_OK ? 0 : 1;
}

/* ---- afficher ---- */

static void date_ou_inconnue(int64_t utc, char sortie[17])
{
    if (utc == 0)
        strcpy(sortie, "inconnue");
    else
        temps_local_court(utc, sortie);
}

/* Classement : catégorie, confiance et source, étiquettes, justification. */
static void afficher_classement(Arene *a, const FicheEmail *f, FILE *sortie)
{
    const FicheClassification *c = &f->classification;
    if (!c->presente) {
        fputs("Cat\xC3\xA9gorie : non class\xC3\xA9\n", sortie);
    } else {
        fprintf(sortie, "Cat\xC3\xA9gorie : %s (confiance %d %%, source : %s)\n", categorie_libelle(c->categorie),
                pour_cent(c->confiance), c->source[0] ? ecran(a, c->source, 0) : "regle");
        if (c->nb_etiquettes > 0) {
            fputs("\xC3\x89tiquettes : ", sortie);
            for (int i = 0; i < c->nb_etiquettes && i < CLASSIFICATION_ETIQUETTES_MAX; i++)
                fprintf(sortie, "%s%s", i > 0 ? ", " : "", ecran(a, c->etiquettes[i], 0));
            fputc('\n', sortie);
        }
        if (c->justification[0] != '\0')
            fprintf(sortie, "Justification : %s\n", ecran(a, c->justification, 0));
    }
    if (f->ignore)
        fputs("Ignor\xC3\xA9 : oui\n", sortie);
}

/* Événements (annulés compris), dates à l'heure locale, priorité recalculée maintenant. */
static void afficher_evenements(Arene *a, const FicheEmail *f, FILE *sortie)
{
    fputs("\xC3\x89v\xC3\xA9nements :\n", sortie);
    if (f->nb_evenements == 0)
        fputs("  (aucun)\n", sortie);
    int64_t maintenant = pf_maintenant();
    for (size_t i = 0; i < f->nb_evenements; i++) {
        const FicheEvenement *e = &f->evenements[i];
        char debut[17], fin[17], quand[48];
        temps_local_court(e->debut, debut);
        if (e->journee) {
            snprintf(quand, sizeof quand, "%.10s (journ\xC3\xA9" "e)", debut);
        } else if (e->fin > e->debut) {
            temps_local_court(e->fin, fin);
            /* Même jour : seulement l'heure de fin. */
            snprintf(quand, sizeof quand, "%s \xE2\x86\x92 %s", debut,
                     strncmp(debut, fin, 10) == 0 ? fin + 11 : fin);
        } else {
            snprintf(quand, sizeof quand, "%s", debut);
        }
        Priorite p = echeance_priorite(e->type, e->debut, stockage_fin_effective(e), maintenant);
        /* Retenu : événement d'un e-mail SUSPECT (ou d'une copie au contenu différent), inactif
         * tant que l'étudiant ne l'a pas vérifié. */
        const char *etat = e->retenu ? "  [retenu : \xC3\xA0 v\xC3\xA9rifier]"
                         : e->annule ? "  [annul\xC3\xA9]" : "";
        fprintf(sortie, "  - %s  %s  (%s, priorit\xC3\xA9 %s)%s%s%s\n", quand, ecran(a, e->titre, 0),
                evenement_type_nom(e->type), priorite_nom(p), e->lieu[0] ? "  " : "",
                e->lieu[0] ? ecran(a, e->lieu, 0) : "", etat);
    }
}

static int cmd_afficher(const char *donnees, long long id, FILE *sortie, FILE *erreurs)
{
    Stockage *s = NULL;
    if (ouvrir(donnees, &s, erreurs) != 0)
        return 1;
    Arene *a = arene_creer(0);
    FicheEmail *f = NULL;
    int code = a ? stockage_obtenir(s, id, a, &f) : SM_ERR_MEMOIRE;
    stockage_fermer(s);
    if (code == SM_ERR_INTROUVABLE) {
        fprintf(erreurs, "Erreur : e-mail %lld introuvable.\n", id);
        arene_liberer(a);
        return 1;
    }
    if (code != SM_OK) {
        fprintf(erreurs, "Erreur : lecture de la base impossible (%s).\n", sm_code_texte(code));
        arene_liberer(a);
        return 1;
    }
    char envoye[17], recu[17];
    date_ou_inconnue(f->date_envoi, envoye);
    date_ou_inconnue(f->date_reception, recu);
    Chaine av;
    chaine_init(&av);
    avertissements_texte(f->avertissements, &av);

    fprintf(sortie, "Identifiant : %lld\n", (long long)f->id);
    if (f->expediteur_nom[0] != '\0')
        fprintf(sortie, "Exp\xC3\xA9" "diteur : %s <%s>\n", ecran(a, f->expediteur_nom, 0),
                ecran(a, f->expediteur, 0));
    else
        fprintf(sortie, "Exp\xC3\xA9" "diteur : %s\n",
                f->expediteur[0] ? ecran(a, f->expediteur, 0) : "(inconnu)");
    fprintf(sortie, "Objet : %s\n", ecran(a, f->objet, 0));
    fprintf(sortie, "Envoy\xC3\xA9 le : %s\n", envoye);
    fprintf(sortie, "Re\xC3\xA7u le : %s\n", recu);
    fprintf(sortie, "Statut : %s\n", ecran(a, f->statut, 0));
    fprintf(sortie, "Suspect : %s\n", f->suspect ? "oui" : "non");
    afficher_classement(a, f, sortie);
    fprintf(sortie, "Avertissements : %s\n", av.donnees);
    fputs("Pi\xC3\xA8" "ces jointes :\n", sortie);
    if (f->nb_pieces == 0)
        fputs("  (aucune)\n", sortie);
    for (size_t i = 0; i < f->nb_pieces; i++) {
        const FichePiece *p = &f->pieces[i];
        fprintf(sortie, "  - %s (%s, %lld octets) [%s]\n", ecran(a, p->nom, 0),
                p->type_declare[0] ? ecran(a, p->type_declare, 0) : "type inconnu", (long long)p->taille,
                ecran(a, p->verdict, 0));
        if (p->type_reel[0] != '\0')
            fprintf(sortie, "      type r\xC3\xA9" "el : %s\n", ecran(a, p->type_reel, 0));
        if (p->raison[0] != '\0')
            fprintf(sortie, "      raison : %s\n", ecran(a, p->raison, 0));
    }
    fputs("Alertes :\n", sortie);
    if (f->nb_alertes == 0)
        fputs("  (aucune)\n", sortie);
    for (size_t i = 0; i < f->nb_alertes; i++)
        fprintf(sortie, "  - %s/%s (%s) %s\n", ecran(a, f->alertes[i].couche, 0),
                ecran(a, f->alertes[i].regle, 0), ecran(a, f->alertes[i].gravite, 0),
                ecran(a, f->alertes[i].detail, 0));
    afficher_evenements(a, f, sortie);
    fprintf(sortie, "Extrait :\n%s\n", ecran(a, f->extrait, TERMINAL_LIGNES));
    chaine_liberer(&av);
    arene_liberer(a);
    return 0;
}

/* ---- analyser ---- */

/* Copie superficielle de e pour email_resumer, dont chaque champ d'une seule ligne venu de l'e-mail
 * (identifiant, nom et adresse de l'expéditeur, domaine, objet, nom et type des pièces) est nettoyé
 * sur une ligne (terminal.h, options 0) : un saut de ligne décodé d'un mot encodé RFC 2047 ou d'un
 * paramètre RFC 2231 ne fabrique pas de fausse ligne « cle: valeur ». Le corps n'est résumé que
 * jusqu'à sa première fin de ligne. SM_OK ou SM_ERR_MEMOIRE (copies dans a). */
static int email_une_ligne(Arene *a, const Email *e, Email *copie)
{
    *copie = *e;
    copie->message_id = terminal_texte(a, e->message_id, 0);
    copie->de_nom = terminal_texte(a, e->de_nom, 0);
    copie->de_adresse = terminal_texte(a, e->de_adresse, 0);
    copie->domaine = terminal_texte(a, e->domaine, 0);
    copie->objet = terminal_texte(a, e->objet, 0);
    if (copie->message_id == NULL || copie->de_nom == NULL || copie->de_adresse == NULL
        || copie->domaine == NULL || copie->objet == NULL)
        return SM_ERR_MEMOIRE;
    if (e->pieces == NULL || e->nb_pieces == 0)
        return SM_OK;
    PieceJointe *p = arene_alloc_tableau(a, e->nb_pieces, sizeof *p);
    if (p == NULL)
        return SM_ERR_MEMOIRE;
    for (size_t k = 0; k < e->nb_pieces; k++) {
        p[k] = e->pieces[k];
        p[k].nom = terminal_texte(a, e->pieces[k].nom, 0);
        p[k].type_declare = terminal_texte(a, e->pieces[k].type_declare, 0);
        if (p[k].nom == NULL || p[k].type_declare == NULL)
            return SM_ERR_MEMOIRE;
    }
    copie->pieces = p;
    return SM_OK;
}

static int cmd_analyser(const char *fichier, FILE *sortie, FILE *erreurs)
{
    unsigned char *octets = NULL;
    size_t taille = 0;
    int code = pf_lire_fichier(fichier, SM_TAILLE_MAX_EMAIL, &octets, &taille);
    if (code != SM_OK) {
        fprintf(erreurs, "Erreur : impossible de lire %s (%s).\n", fichier, sm_code_texte(code));
        return 1;
    }
    Email *e = NULL;
    code = mime_analyser(octets, taille, &e);
    free(octets);
    Arene *a = arene_creer(0);
    Email propre_email;
    int ok = a != NULL && (e == NULL || email_une_ligne(a, e, &propre_email) == SM_OK);
    Chaine resume, propre;
    chaine_init(&resume);
    chaine_init(&propre);
    if (ok) {
        email_resumer(e != NULL ? &propre_email : NULL, code, &resume);
        /* Puis tout le résumé : contrôles et séquences d'échappement du début du corps. */
        ok = terminal_nettoyer(&propre, resume.donnees, resume.taille, TERMINAL_LIGNES) == SM_OK;
    }
    if (ok)
        fputs(propre.donnees, sortie);
    else
        fputs("Erreur : m\xC3\xA9moire insuffisante.\n", erreurs);
    chaine_liberer(&propre);
    fprintf(sortie, "entetes: %zu\n", e ? e->entetes.nb : (size_t)0);
    chaine_liberer(&resume);
    arene_liberer(a);
    email_liberer(e);
    return 0;
}

/* ---- exporter-ics, resume, reclasser (phase 5) ---- */

/* Calendrier des événements actifs (F13), écrit dans fichier. */
static int cmd_exporter_ics(const char *donnees, const char *fichier, FILE *sortie, FILE *erreurs)
{
    Stockage *s = NULL;
    if (ouvrir(donnees, &s, erreurs) != 0)
        return 1;
    Arene *a = arene_creer(0);
    FicheEvenement *e = NULL;
    size_t nb = 0;
    Chaine ics;
    chaine_init(&ics);
    int code = a ? stockage_evenements_actifs(s, a, &e, &nb) : SM_ERR_MEMOIRE;
    stockage_fermer(s);
    if (code == SM_OK)
        code = export_ics_ecrire(e, nb, pf_maintenant(), &ics);
    if (code != SM_OK) {
        fprintf(erreurs, "Erreur : lecture de la base impossible (%s).\n", sm_code_texte(code));
    } else if ((code = pf_ecrire_fichier(fichier, ics.donnees, ics.taille)) != SM_OK) {
        fprintf(erreurs, "Erreur : impossible d'\xC3\xA9" "crire le calendrier (%s).\n", sm_code_texte(code));
    } else {
        fprintf(sortie, "Calendrier \xC3\xA9" "crit : %zu \xC3\xA9v\xC3\xA9nement(s) actif(s).\n", nb);
    }
    chaine_liberer(&ics);
    arene_liberer(a);
    return code == SM_OK ? 0 : 1;
}

/* « AAAA-MM-JJ HH:MM » (heure de Tunis) d'une date ISO de l'API ; journee : la date seule. */
static void date_api(const char *iso, int journee, char sortie[17])
{
    snprintf(sortie, 17, "%.16s", iso != NULL ? iso : "");
    if (journee || strlen(sortie) < 16)
        sortie[10] = '\0';
    else
        sortie[10] = ' ';
}

/* Résumé du jour : le même que GET /api/resume (api.h), lu dans la réponse de l'API. */
static int cmd_resume(const char *donnees, const char *jour, FILE *sortie, FILE *erreurs)
{
    Stockage *s = NULL;
    if (ouvrir(donnees, &s, erreurs) != 0)
        return 1;
    ContexteApi ctx;
    api_contexte_defaut(&ctx, s);
    char chemin[48];
    snprintf(chemin, sizeof chemin, "/api/resume%s%s", jour != NULL ? "?jour=" : "", jour != NULL ? jour : "");
    Chaine json;
    chaine_init(&json);
    int statut = 0;
    EntetesReponse entetes = { NULL, NULL };
    int code = api_gerer(&ctx, "GET", chemin, NULL, 0, &json, &statut, &entetes);
    stockage_fermer(s);
    cJSON *r = code == SM_OK && statut == 200 ? cJSON_ParseWithLength(json.donnees, json.taille) : NULL;
    chaine_liberer(&json);
    Arene *a = arene_creer(0);
    if (r == NULL || a == NULL) {
        fputs("Erreur : lecture de la base impossible.\n", erreurs);
        cJSON_Delete(r);
        arene_liberer(a);
        return 1;
    }
    const cJSON *n = cJSON_GetObjectItemCaseSensitive(r, "nouveautes");
    fprintf(sortie, "R\xC3\xA9sum\xC3\xA9 du %s : %.0f e-mail(s) re\xC3\xA7u(s)\n",
            ecran(a, cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(r, "jour")), 0),
            cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(r, "total")));
    for (int c = 0; c < CAT_NB; c++) {
        double v = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(n, categorie_nom((Categorie)c)));
        if (v > 0)
            fprintf(sortie, "  %s : %.0f\n", categorie_libelle((Categorie)c), v);
    }
    fprintf(sortie, "\xC3\x89" "ch\xC3\xA9" "ances des %d jours :\n", API_JOURS_ECHEANCES);
    const cJSON *e = cJSON_GetObjectItemCaseSensitive(r, "echeances");
    if (cJSON_GetArraySize(e) == 0)
        fputs("  (aucune)\n", sortie);
    const cJSON *x;
    cJSON_ArrayForEach(x, e) {
        int journee = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(x, "journee"));
        char quand[17];
        date_api(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(x, "debut")), journee, quand);
        const char *lieu = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(x, "lieu"));
        fprintf(sortie, "  - %s%s  %s  (%s, priorit\xC3\xA9 %s)%s%s\n", quand, journee ? " (journ\xC3\xA9" "e)" : "",
                ecran(a, cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(x, "titre")), 0),
                ecran(a, cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(x, "type")), 0),
                ecran(a, cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(x, "priorite")), 0),
                lieu != NULL ? "  " : "", lieu != NULL ? ecran(a, lieu, 0) : "");
    }
    cJSON_Delete(r);
    arene_liberer(a);
    return 0;
}

#define RECLASSER_LOT 200

/* Classe un e-mail jamais classé avec les règles actives. *statut reçoit le statut demandé. */
static int reclasser_un(Stockage *s, const EmailNonClasse *x, const RegleClassement *regles, const int64_t *ids,
                        size_t nb, unsigned char *declenchees, int64_t *utilisees, const char **statut)
{
    Email e;
    memset(&e, 0, sizeof e);
    e.de_adresse = x->expediteur;
    e.de_nom = x->expediteur_nom;
    e.domaine = x->domaine;
    e.objet = x->objet;
    Classification c;
    /* Une quarantaine de l'intake d'avant 55fa4b0 a suspect = 0 : elle reste SUSPECT, jamais classée
     * d'après son objet (stockage_classer lui garde le statut « quarantaine »). */
    int suspect = x->suspect || strcmp(x->statut, "quarantaine") == 0;
    int code = regles_classer_detail(&e, x->extrait, suspect, regles, nb, &c, declenchees);
    if (code != SM_OK)
        return code;
    size_t k = 0;
    for (size_t i = 0; i < nb; i++)
        if (declenchees[i])
            utilisees[k++] = ids[i];
    /* F9, comme l'orchestrateur : suspect ou confiance trop basse → à vérifier. */
    *statut = suspect || c.categorie == CAT_SUSPECT || !(c.confiance >= DECISION_SEUIL) ? "a_verifier" : "traite";
    return stockage_classer(s, x->id, &c, *statut, utilisees, k);
}

/* E-mails enregistrés sans classement (avant la phase 3, ou classement perdu) : classificateur à
 * règles sur l'objet, l'expéditeur et l'extrait enregistrés (le corps n'est plus là). */
static int cmd_reclasser(const char *donnees, FILE *sortie, FILE *erreurs)
{
    Stockage *s = NULL;
    if (ouvrir(donnees, &s, erreurs) != 0)
        return 1;
    ouvrir_journal(donnees);
    Arene *a = arene_creer(0);
    RegleStockee *rs = NULL;
    size_t nb = 0;
    int code = a ? stockage_lister_regles(s, 1, a, &rs, &nb) : SM_ERR_MEMOIRE;
    RegleClassement *regles = code == SM_OK ? arene_alloc_tableau(a, nb + 1, sizeof *regles) : NULL;
    int64_t *ids = regles ? arene_alloc_tableau(a, nb + 1, sizeof *ids) : NULL;
    int64_t *utilisees = ids ? arene_alloc_tableau(a, nb + 1, sizeof *utilisees) : NULL;
    unsigned char *declenchees = utilisees ? arene_alloc_tableau(a, nb + 1, 1) : NULL;
    if (code == SM_OK && declenchees == NULL)
        code = SM_ERR_MEMOIRE;
    for (size_t i = 0; code == SM_OK && i < nb; i++) {
        regles[i].champ = rs[i].champ;
        regles[i].valeur = rs[i].valeur;
        regles[i].categorie = rs[i].categorie;
        ids[i] = rs[i].id;
    }
    size_t classes = 0, a_verifier = 0;
    int64_t apres = 0;
    while (code == SM_OK) {
        Arene *lot = arene_creer(0);
        EmailNonClasse *t = NULL;
        size_t n = 0;
        code = lot ? stockage_non_classes(s, apres, RECLASSER_LOT, lot, &t, &n) : SM_ERR_MEMOIRE;
        for (size_t i = 0; code == SM_OK && i < n; i++) {
            const char *statut = NULL;
            code = reclasser_un(s, &t[i], regles, ids, nb, declenchees, utilisees, &statut);
            if (code == SM_ERR_DOUBLON) {   /* classé entre-temps (une surveillance tourne) */
                code = SM_OK;
            } else if (code == SM_OK) {
                classes++;
                a_verifier += strcmp(statut, "a_verifier") == 0;
            }
            apres = t[i].id;
        }
        arene_liberer(lot);
        if (n < RECLASSER_LOT)
            break;
    }
    arene_liberer(a);
    stockage_fermer(s);
    if (code != SM_OK) {
        fprintf(erreurs, "Erreur : reclassement interrompu (%s) ; %zu e-mail(s) d\xC3\xA9j\xC3\xA0 class\xC3\xA9(s).\n",
                sm_code_texte(code), classes);
        journal_fermer();
        return 1;
    }
    if (classes == 0)
        fputs("Aucun e-mail \xC3\xA0 classer.\n", sortie);
    else
        fprintf(sortie, "Reclassement : %zu e-mail(s) class\xC3\xA9(s), dont %zu \xC3\xA0 v\xC3\xA9rifier.\n", classes,
                a_verifier);
    journal_ecrire(J_INFO, "reclasser : %zu e-mail(s) class\xC3\xA9(s)", classes);
    journal_fermer();
    return 0;
}

/* Options de « surveiller » (surveiller = 1) et de « tableau ». */
typedef struct {
    int conserver, sans_web, sans_ia, port, port_donne;
} OptionsBoucle;

/* ---- evaluer, mesurer (phase 6, cli/evaluation.h) ---- */

/* Ce que lisent les deux commandes dans la base : configuration de sécurité, règles actives et
 * adresse de l'IA (le réglage ia_active n'est pas lu : seul --sans-ia écarte l'IA). Tout vit dans
 * p->a ; la base est refermée. */
typedef struct {
    Arene              *a;
    ConfigSecurite      securite;
    ReglesOrchestrateur regles;
    OptionsEvaluation   o;
} PreparationEvaluation;

static int preparer_evaluation(const char *donnees, const char *dossier, int sans_ia, PreparationEvaluation *p,
                               FILE *erreurs)
{
    memset(p, 0, sizeof *p);
    journal_silencieux(1);   /* les agents journalisent l'état de l'IA ; ici, le rapport le dit */
    Stockage *s = NULL;
    if (ouvrir(donnees, &s, erreurs) != 0)
        return 1;
    p->a = arene_creer(0);
    int resultat = charger_securite(s, p->a, &p->securite, erreurs);
    Reglages r;
    if (resultat == 0) {
        int code = reglages_lire(s, p->a, &r);
        if (code == SM_OK)
            code = orchestrateur_charger_regles(s, p->a, &p->regles);
        if (code != SM_OK) {
            erreur_reglages(erreurs, code);
            resultat = 1;
        }
    }
    stockage_fermer(s);
    p->o.dossier = dossier;
    p->o.securite = &p->securite;
    p->o.regles = &p->regles;
    p->o.url_ia = resultat == 0 && !sans_ia ? r.ia_url : NULL;
    return resultat;
}

/* Markdown à l'écran, nettoyé (terminal.h). */
static int afficher_markdown(const Chaine *md, FILE *sortie, FILE *erreurs)
{
    Chaine propre;
    chaine_init(&propre);
    int ok = terminal_nettoyer(&propre, md->donnees, md->taille, TERMINAL_LIGNES) == SM_OK;
    if (ok)
        fputs(propre.donnees, sortie);
    else
        fputs("Erreur : m\xC3\xA9moire insuffisante.\n", erreurs);
    chaine_liberer(&propre);
    return ok ? 0 : 1;
}

/* Erreur de evaluation_executer ; avec_csv : t vient d'etiquettes.csv (numéro de ligne). */
static int erreur_evaluation(int code, const Etiquette *t, size_t fautif, int avec_csv, Arene *a, FILE *erreurs)
{
    if (code == SM_ERR_INTROUVABLE || code == SM_ERR_ES) {
        const char *quoi = code == SM_ERR_INTROUVABLE ? "introuvable" : "illisible";
        if (avec_csv)
            fprintf(erreurs, "Erreur : etiquettes.csv, ligne %zu : fichier \xC2\xAB %s \xC2\xBB %s.\n", t[fautif].ligne,
                    ecran(a, t[fautif].fichier, 0), quoi);
        else
            fprintf(erreurs, "Erreur : fichier \xC2\xAB %s \xC2\xBB %s.\n", ecran(a, t[fautif].fichier, 0), quoi);
    } else {
        fprintf(erreurs, "Erreur : \xC3\xA9valuation interrompue (%s).\n", sm_code_texte(code));
    }
    return 1;
}

/* Précision du tri sur le jeu étiqueté du dossier ; rapport : fichier Markdown (NULL : aucun). */
static int cmd_evaluer(const char *donnees, const char *dossier, int sans_ia, const char *rapport, FILE *sortie,
                       FILE *erreurs)
{
    PreparationEvaluation p;
    if (preparer_evaluation(donnees, dossier, sans_ia, &p, erreurs) != 0) {
        arene_liberer(p.a);
        return 1;
    }
    char *chemin = pf_joindre(dossier, EVAL_FICHIER_ETIQUETTES);
    unsigned char *csv = NULL;
    size_t n = 0;
    int code = chemin == NULL ? SM_ERR_MEMOIRE
             : !pf_existe(chemin) ? SM_ERR_INTROUVABLE
             : pf_lire_fichier(chemin, EVAL_CSV_OCTETS_MAX, &csv, &n);
    free(chemin);
    Etiquette *t = NULL;
    size_t nb = 0, ligne = 0;
    const char *motif = NULL;
    int resultat = 1;
    if (code == SM_ERR_INTROUVABLE)
        fputs("Erreur : etiquettes.csv introuvable dans ce dossier (voir tests/evaluation/LISEZMOI.md).\n", erreurs);
    else if (code == SM_ERR_TAILLE)
        fputs("Erreur : etiquettes.csv : fichier trop gros (1 Mio au plus).\n", erreurs);
    else if (code != SM_OK)
        fprintf(erreurs, "Erreur : impossible de lire etiquettes.csv (%s).\n", sm_code_texte(code));
    else if ((code = evaluation_lire_etiquettes((const char *)csv, n, p.a, &t, &nb, &ligne, &motif)) != SM_OK
             && ligne > 0)
        fprintf(erreurs, "Erreur : etiquettes.csv, ligne %zu : %s.\n", ligne, motif != NULL ? motif : "refus\xC3\xA9" "e");
    else if (code != SM_OK)
        fprintf(erreurs, "Erreur : etiquettes.csv : %s.\n", motif != NULL ? motif : sm_code_texte(code));
    else
        resultat = 0;
    free(csv);
    ResultatEvaluation r;
    size_t fautif = 0;
    if (resultat == 0 && (code = evaluation_executer(&p.o, t, nb, p.a, &r, &fautif)) != SM_OK)
        resultat = erreur_evaluation(code, t, fautif, 1, p.a, erreurs);
    Chaine md;
    chaine_init(&md);
    if (resultat == 0 && evaluation_rapport(&r, t, &md) != SM_OK) {
        fputs("Erreur : m\xC3\xA9moire insuffisante.\n", erreurs);
        resultat = 1;
    }
    if (resultat == 0)
        resultat = afficher_markdown(&md, sortie, erreurs);
    if (resultat == 0 && rapport != NULL) {
        code = pf_ecrire_fichier(rapport, md.donnees, md.taille);
        if (code == SM_OK) {
            fprintf(sortie, "\nRapport \xC3\xA9" "crit : %s\n", ecran(p.a, rapport, 0));
        } else {
            fprintf(erreurs, "Erreur : impossible d'\xC3\xA9" "crire le rapport (%s).\n", sm_code_texte(code));
            resultat = 1;
        }
    }
    chaine_liberer(&md);
    arene_liberer(p.a);
    return resultat;
}

/* Temps par e-mail (règles seules, avec l'IA) et pic de mémoire, sur les .eml du dossier. */
static int cmd_mesurer(const char *donnees, const char *dossier, int sans_ia, FILE *sortie, FILE *erreurs)
{
    PreparationEvaluation p;
    if (preparer_evaluation(donnees, dossier, sans_ia, &p, erreurs) != 0) {
        arene_liberer(p.a);
        return 1;
    }
    Etiquette *t = NULL;
    size_t nb = 0, fautif = 0;
    int resultat = 1;
    int code = evaluation_lister(dossier, p.a, &t, &nb);
    ResultatEvaluation r;
    p.o.modes = 1u << EVAL_REGLES | 1u << EVAL_COMBINE;
    if (code != SM_OK)
        fprintf(erreurs, "Erreur : impossible de lire le dossier (%s).\n", sm_code_texte(code));
    else if (nb == 0)
        fputs("Erreur : aucun fichier .eml dans ce dossier.\n", erreurs);
    else if ((code = evaluation_executer(&p.o, t, nb, p.a, &r, &fautif)) != SM_OK)
        erreur_evaluation(code, t, fautif, 0, p.a, erreurs);
    else
        resultat = 0;
    uint64_t pic = 0;
    if (pf_memoire_pic(&pic) != SM_OK)
        pic = 0;
    Chaine md;
    chaine_init(&md);
    if (resultat == 0 && evaluation_rapport_mesure(&r, pic, &md) != SM_OK) {
        fputs("Erreur : m\xC3\xA9moire insuffisante.\n", erreurs);
        resultat = 1;
    }
    if (resultat == 0)
        resultat = afficher_markdown(&md, sortie, erreurs);
    chaine_liberer(&md);
    arene_liberer(p.a);
    return resultat;
}

/* Options de evaluer et mesurer, dans n'importe quel ordre ; rapport NULL : --rapport refusé.
 * 0, ou 2 (usage écrit). */
static int lire_options_evaluation(int argc, char **argv, int i, int *sans_ia, const char **rapport,
                                   const char **dossier, FILE *erreurs)
{
    int avec_rapport = rapport != NULL;
    *sans_ia = 0;
    *dossier = NULL;
    if (avec_rapport)
        *rapport = NULL;
    for (; i < argc; i++) {
        if (strcmp(argv[i], "--sans-ia") == 0 && !*sans_ia)
            *sans_ia = 1;
        else if (avec_rapport && strcmp(argv[i], "--rapport") == 0 && i + 1 < argc && *rapport == NULL)
            *rapport = argv[++i];
        else if (strncmp(argv[i], "--", 2) != 0 && *dossier == NULL)
            *dossier = argv[i];
        else
            return usage(erreurs);
    }
    return *dossier != NULL ? 0 : usage(erreurs);
}

/* Lit argv[i..] ; 0 si tout est valide, sinon le code de sortie (2), message déjà écrit. */
static int lire_options_boucle(int argc, char **argv, int i, int surveiller, OptionsBoucle *o, FILE *erreurs)
{
    memset(o, 0, sizeof *o);
    o->port = SERVEUR_PORT_DEFAUT;
    for (; i < argc; i++) {
        if (surveiller && strcmp(argv[i], "--conserver") == 0) {
            o->conserver = 1;
        } else if (surveiller && strcmp(argv[i], "--sans-ia") == 0) {
            o->sans_ia = 1;
        } else if (surveiller && strcmp(argv[i], "--sans-web") == 0) {
            o->sans_web = 1;
        } else if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            if (!lire_port(argv[++i], &o->port)) {
                fputs(MESSAGE_PORT_INVALIDE, erreurs);
                return 2;
            }
            o->port_donne = 1;
        } else {
            return usage(erreurs);
        }
    }
    if (o->sans_web && o->port_donne) {
        fputs("Erreur : --port et --sans-web ne vont pas ensemble (sans tableau de bord, pas de port).\n",
              erreurs);
        return 2;
    }
    return 0;
}

int cli_executer(int argc, char **argv, FILE *sortie, FILE *erreurs)
{
    const char *option_donnees = NULL;
    int i = 1;
    while (i < argc && strcmp(argv[i], "--donnees") == 0) {
        if (i + 1 >= argc)
            return usage(erreurs);
        option_donnees = argv[i + 1];
        i += 2;
    }
    if (i >= argc)
        return usage(erreurs);
    const char *commande = argv[i++];

    if (strcmp(commande, "analyser") == 0)
        return i + 1 == argc ? cmd_analyser(argv[i], sortie, erreurs) : usage(erreurs);

    int resultat;
    char *donnees = dossier_donnees(option_donnees);
    if (donnees == NULL) {
        fputs("Erreur : dossier de donn\xC3\xA9" "es inconnu (utilisez --donnees).\n", erreurs);
        return 1;
    }
    OptionsBoucle o;
    if (strcmp(commande, "surveiller") == 0) {
        resultat = lire_options_boucle(argc, argv, i, 1, &o, erreurs);
        if (resultat == 0)
            resultat = cmd_surveiller(donnees, o.conserver, !o.sans_web, o.port, o.sans_ia, sortie, erreurs);
    } else if (strcmp(commande, "tableau") == 0) {
        resultat = lire_options_boucle(argc, argv, i, 0, &o, erreurs);
        if (resultat == 0)
            resultat = cmd_tableau(donnees, o.port, sortie, erreurs);
    } else if (strcmp(commande, "importer") == 0) {
        int sans_ia = i < argc && strcmp(argv[i], "--sans-ia") == 0;
        i += sans_ia;
        resultat = i + 1 == argc ? cmd_importer(donnees, argv[i], sans_ia, sortie, erreurs) : usage(erreurs);
    } else if (strcmp(commande, "lister") == 0) {
        long long n = LISTER_DEFAUT;
        if (i + 2 == argc && strcmp(argv[i], "-n") == 0)
            n = lire_entier(argv[i + 1]);
        else if (i != argc)
            n = -1;
        resultat = (n > 0 && n <= 100000) ? cmd_lister(donnees, (int)n, sortie, erreurs) : usage(erreurs);
    } else if (strcmp(commande, "afficher") == 0) {
        long long id = i + 1 == argc ? lire_entier(argv[i]) : -1;
        resultat = id > 0 ? cmd_afficher(donnees, id, sortie, erreurs) : usage(erreurs);
    } else if (strcmp(commande, "exporter-ics") == 0) {
        resultat = i + 1 == argc ? cmd_exporter_ics(donnees, argv[i], sortie, erreurs) : usage(erreurs);
    } else if (strcmp(commande, "resume") == 0) {
        int64_t minuit = 0;
        if (i == argc)
            resultat = cmd_resume(donnees, NULL, sortie, erreurs);
        else if (i + 2 == argc && strcmp(argv[i], "--jour") == 0 && temps_jour_tunis(argv[i + 1], &minuit))
            resultat = cmd_resume(donnees, argv[i + 1], sortie, erreurs);
        else
            resultat = usage(erreurs);
    } else if (strcmp(commande, "reclasser") == 0) {
        resultat = i == argc ? cmd_reclasser(donnees, sortie, erreurs) : usage(erreurs);
    } else if (strcmp(commande, "evaluer") == 0 || strcmp(commande, "mesurer") == 0) {
        int evaluer = commande[0] == 'e', sans_ia = 0;
        const char *rapport = NULL, *dossier = NULL;
        resultat = lire_options_evaluation(argc, argv, i, &sans_ia, evaluer ? &rapport : NULL, &dossier, erreurs);
        if (resultat == 0)
            resultat = evaluer ? cmd_evaluer(donnees, dossier, sans_ia, rapport, sortie, erreurs)
                               : cmd_mesurer(donnees, dossier, sans_ia, sortie, erreurs);
    } else {
        resultat = usage(erreurs);
    }
    free(donnees);
    return resultat;
}
