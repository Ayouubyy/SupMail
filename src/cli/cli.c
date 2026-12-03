/* cli.c — interface en ligne de commande (voir cli.h). */
#include "cli/cli.h"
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

#include <signal.h>
#include <stdlib.h>
#include <string.h>

#define LISTER_DEFAUT 20
#define OBJET_POINTS_MAX 50

static const char *const USAGE =
    "Usage : supmail [--donnees DOSSIER] <commande> [arguments]\n"
    "\n"
    "Commandes :\n"
    "  surveiller [--conserver]   traite le dossier de d\xC3\xA9p\xC3\xB4t toutes les secondes (Ctrl+C pour arr\xC3\xAAter)\n"
    "  importer <dossier>         copie les fichiers .eml d'un dossier dans le d\xC3\xA9p\xC3\xB4t et les traite\n"
    "  lister [-n N]              affiche les N derniers e-mails enregistr\xC3\xA9s (20 par d\xC3\xA9" "faut)\n"
    "  afficher <id>              affiche un e-mail enregistr\xC3\xA9, ses pi\xC3\xA8" "ces jointes et ses alertes\n"
    "  analyser <fichier.eml>     analyse un fichier sans rien enregistrer\n"
    "\n"
    "Dossier de donn\xC3\xA9" "es : --donnees, sinon la variable SUPMAIL_DONNEES,\n"
    "sinon %LOCALAPPDATA%\\SupMail (Windows) ou ~/.local/share/supmail (Linux).\n";

static volatile sig_atomic_t arret_demande = 0;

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

/* Seuils de sécurité : valeurs du cahier des charges, listes de l'expéditeur (domaines de
 * confiance, noms protégés) lues dans la table reglages. Tout vit dans l'arène a. */
static int charger_securite(Stockage *s, Arene *a, ConfigSecurite *c, FILE *erreurs)
{
    securite_config_defaut(c);
    char *domaines = NULL, *noms = NULL;
    int code = a != NULL ? stockage_lire_reglage(s, "domaines_confiance", a, &domaines) : SM_ERR_MEMOIRE;
    if (code == SM_OK || code == SM_ERR_INTROUVABLE)
        code = stockage_lire_reglage(s, "noms_proteges", a, &noms);
    if (code == SM_OK || code == SM_ERR_INTROUVABLE)
        code = securite_config_listes(c, a, domaines, noms);   /* NULL : liste par défaut */
    if (code != SM_OK) {
        fprintf(erreurs, "Erreur : lecture des r\xC3\xA9glages impossible (%s).\n", sm_code_texte(code));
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
#define TITULAIRE_IMPORTER   "importer"

typedef enum { AUTRE_INCONNU, AUTRE_SURVEILLANCE, AUTRE_IMPORT } AutreTitulaire;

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

/* ---- surveiller ---- */

static int cmd_surveiller(const char *donnees, int conserver, FILE *sortie, FILE *erreurs)
{
    if (intake_preparer_dossiers(donnees) != SM_OK) {
        fprintf(erreurs, "Erreur : impossible de pr\xC3\xA9parer le dossier de donn\xC3\xA9" "es %s.\n", donnees);
        return 1;
    }
    Verrou *v = NULL;
    AutreTitulaire autre;
    int code = prendre_verrou(donnees, TITULAIRE_SURVEILLER, &v, &autre);
    if (code == SM_ERR_VERROU) {
        if (autre == AUTRE_SURVEILLANCE)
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
    Arene *a = arene_creer(0);
    ConfigSecurite cfg;
    if (charger_securite(s, a, &cfg, erreurs) != 0) {
        arene_liberer(a);
        stockage_fermer(s);
        pf_verrou_rendre(v);
        return 1;
    }
    ouvrir_journal(donnees);
    ContexteIntake ctx;
    intake_contexte_defaut(&ctx, donnees, s);
    ctx.conserver = conserver;
    ctx.securite = &cfg;   /* limite de débit comprise (§7.1) */
    ctx.taille_max = cfg.taille_email_max;
    char *depot = pf_joindre(donnees, "depot");
    fprintf(sortie, "Surveillance de %s \xE2\x80\x94 Ctrl+C pour arr\xC3\xAAter.\n", depot ? depot : donnees);
    fflush(sortie);
    free(depot);
    arret_demande = 0;
    signal(SIGINT, sur_ctrl_c);
    intake_surveiller(&ctx, &arret_demande);
    signal(SIGINT, SIG_DFL);
    fputs("Surveillance arr\xC3\xAAt\xC3\xA9" "e.\n", sortie);
    journal_fermer();
    arene_liberer(a);
    stockage_fermer(s);
    pf_verrou_rendre(v);
    return 0;
}

/* ---- importer ---- */

static int cmd_importer(const char *donnees, const char *source, FILE *sortie, FILE *erreurs)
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
        fprintf(sortie, "#%lld  %s  %s  %.*s  [%s]  PJ:%d%s\n", (long long)r[i].id, date,
                r[i].expediteur[0] ? ecran(a, r[i].expediteur, 0) : "(inconnu)", (int)lg, objet,
                ecran(a, r[i].statut, 0), r[i].nb_pieces, r[i].suspect ? "  SUSPECT" : "");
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
    if (strcmp(commande, "surveiller") == 0) {
        int conserver = 0;
        resultat = 0;
        for (; i < argc; i++) {
            if (strcmp(argv[i], "--conserver") == 0)
                conserver = 1;
            else
                resultat = 2;
        }
        resultat = resultat ? usage(erreurs) : cmd_surveiller(donnees, conserver, sortie, erreurs);
    } else if (strcmp(commande, "importer") == 0) {
        resultat = i + 1 == argc ? cmd_importer(donnees, argv[i], sortie, erreurs) : usage(erreurs);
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
    } else {
        resultat = usage(erreurs);
    }
    free(donnees);
    return resultat;
}
