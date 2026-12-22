/* test_reglages.c — réglages de la page Réglages : lecture, validation, seuils de sécurité. */
#include "mini_test.h"
#include "outils_test.h"
#include "sqlite3.h"
#include "ai_client/client_ia.h"
#include "intake/reglages.h"
#include "intake/traitement.h"
#include "security/securite.h"
#include "storage/stockage.h"
#include "util/arene.h"
#include "util/erreurs.h"
#include "util/journal.h"
#include "util/plateforme.h"

#include <stdlib.h>
#include <string.h>

#define MIO (1024ull * 1024ull)

static Stockage *ouvrir(const char *nom, char **dossier)
{
    *dossier = mt_dossier_temp(nom);
    char *bd = pf_joindre(*dossier, "supmail.db");
    Stockage *s = NULL;
    VERIFIER_EGAL_ENTIER(stockage_ouvrir(&s, bd), SM_OK);
    free(bd);
    return s;
}

static void ecrire(Stockage *s, const char *cle, const char *valeur)
{
    VERIFIER_EGAL_ENTIER(stockage_ecrire_reglage(s, cle, valeur), SM_OK);
}

/* Bornes : défaut = valeur du cahier des charges, maximum = 4 fois, une par nombre du contrat. */
static void test_reglages_bornes(void)
{
    size_t nb = 0;
    const BorneReglage *b = reglages_bornes(&nb);
    VERIFIER_EGAL_ENTIER(nb, REGLAGES_NB_NOMBRES);
    static const char *const CLES[REGLAGES_NB_NOMBRES] = { "taille_email_max_mo", "taille_pj_max_mo",
                                                           "nb_pj_max", "ratio_max", "debit_max" };
    static const long long DEFAUTS[REGLAGES_NB_NOMBRES] = { 25, 20, 20, 100, 50 };
    for (size_t i = 0; i < nb && i < REGLAGES_NB_NOMBRES; i++) {
        VERIFIER_EGAL_TEXTE(b[i].cle, CLES[i]);
        VERIFIER_EGAL_ENTIER(b[i].defaut, DEFAUTS[i]);
        VERIFIER_EGAL_ENTIER(b[i].max, DEFAUTS[i] * 4);
        VERIFIER(b[i].min >= 1 && b[i].min <= b[i].defaut);
    }
    VERIFIER_EGAL_ENTIER(reglages_borne("ratio_max") == &b[3], 1);
    VERIFIER(reglages_borne("ratio") == NULL);
    VERIFIER(reglages_borne(NULL) == NULL);
}

/* Base neuve : valeurs par défaut ; valeurs enregistrées relues ; une valeur invalide en base
 * (modifiée à la main) est remplacée par le défaut. */
static void test_reglages_lire(void)
{
    char *d;
    Stockage *s = ouvrir("reglages_lire", &d);
    Arene *a = arene_creer(0);
    Reglages r;
    VERIFIER_EGAL_ENTIER(reglages_lire(s, a, &r), SM_OK);
    VERIFIER(r.dossier_depot == NULL);
    VERIFIER(r.modele_gguf == NULL);
    VERIFIER_EGAL_ENTIER(r.ia_active, 1);
    VERIFIER_EGAL_TEXTE(r.ia_url, CLIENT_IA_URL_DEFAUT);
    VERIFIER_EGAL_ENTIER(r.nombres[REGLAGE_TAILLE_EMAIL], 25);
    VERIFIER_EGAL_ENTIER(r.nombres[REGLAGE_DEBIT], 50);

    ecrire(s, "dossier_depot", "C:\\Users\\etudiant\\SupMail\\depot");
    ecrire(s, "modele_gguf", "/opt/modeles/qwen.gguf");
    ecrire(s, "ia_active", "0");
    ecrire(s, "ia_url", "http://localhost:9000");
    ecrire(s, "ratio_max", "150");
    ecrire(s, "nb_pj_max", "3");
    VERIFIER_EGAL_ENTIER(reglages_lire(s, a, &r), SM_OK);
    VERIFIER_EGAL_TEXTE(r.dossier_depot, "C:\\Users\\etudiant\\SupMail\\depot");
    VERIFIER_EGAL_TEXTE(r.modele_gguf, "/opt/modeles/qwen.gguf");
    VERIFIER_EGAL_ENTIER(r.ia_active, 0);
    VERIFIER_EGAL_TEXTE(r.ia_url, "http://localhost:9000");
    VERIFIER_EGAL_ENTIER(r.nombres[REGLAGE_RATIO], 150);
    VERIFIER_EGAL_ENTIER(r.nombres[REGLAGE_NB_PJ], 3);

    ecrire(s, "dossier_depot", "relatif\\depot");
    ecrire(s, "modele_gguf", "/opt/modeles/qwen.bin");
    ecrire(s, "ia_active", "oui");
    ecrire(s, "ia_url", "http://exemple.com:8081");
    ecrire(s, "ratio_max", "401");
    ecrire(s, "nb_pj_max", "3abc");
    ecrire(s, "debit_max", "0");
    ecrire(s, "taille_pj_max_mo", "-5");
    VERIFIER_EGAL_ENTIER(reglages_lire(s, a, &r), SM_OK);
    VERIFIER(r.dossier_depot == NULL);
    VERIFIER(r.modele_gguf == NULL);
    VERIFIER_EGAL_ENTIER(r.ia_active, 1);
    VERIFIER_EGAL_TEXTE(r.ia_url, CLIENT_IA_URL_DEFAUT);
    VERIFIER_EGAL_ENTIER(r.nombres[REGLAGE_RATIO], 100);
    VERIFIER_EGAL_ENTIER(r.nombres[REGLAGE_NB_PJ], 20);
    VERIFIER_EGAL_ENTIER(r.nombres[REGLAGE_DEBIT], 50);
    VERIFIER_EGAL_ENTIER(r.nombres[REGLAGE_TAILLE_PJ], 20);
    VERIFIER_EGAL_ENTIER(reglages_lire(NULL, a, &r), SM_ERR_ARGUMENT);
    arene_liberer(a);
    stockage_fermer(s);
    free(d);
}

/* Seule l'adresse locale est permise pour le serveur d'IA : les e-mails ne quittent jamais la
 * machine. */
static void test_reglages_url_ia(void)
{
    static const char *const BONNES[] = { "http://127.0.0.1:8081", "http://localhost:1", "http://localhost:65535" };
    static const char *const MAUVAISES[] = {
        "", "http://127.0.0.1", "http://127.0.0.1:", "http://127.0.0.1:0", "http://127.0.0.1:65536",
        "http://127.0.0.1:08081", "http://127.0.0.1:8081/", "http://127.0.0.1:8081/v1", "https://127.0.0.1:8081",
        "http://127.0.0.2:8081", "http://localhost.exemple.com:8081", "http://LOCALHOST:8081",
        "http://127.0.0.1:8081@exemple.com", "http://exemple.com:8081", "http://[::1]:8081",
        "http://127.0.0.1:80 81", "http://127.0.0.1:+8081", "http://127.0.0.1:99999999999999999999",
        "http://0.0.0.0:8081", " http://127.0.0.1:8081",
    };
    for (size_t i = 0; i < sizeof BONNES / sizeof BONNES[0]; i++)
        VERIFIER(reglages_url_ia_valide(BONNES[i]));
    for (size_t i = 0; i < sizeof MAUVAISES / sizeof MAUVAISES[0]; i++)
        VERIFIER(!reglages_url_ia_valide(MAUVAISES[i]));
    VERIFIER(!reglages_url_ia_valide(NULL));
}

/* Chemins : absolus (Windows ou POSIX), 260 caractères au plus, sans contrôle ni caractère
 * invisible ; le modèle finit par .gguf. L'existence n'est pas vérifiée. */
static void test_reglages_chemins(void)
{
    static const char *const BONS[] = { "C:\\SupMail\\depot", "d:/donnees/depot", "/home/etudiant/depot",
                                        "C:\\Users\\\xC3\xA9tudiant\\D\xC3\xA9p\xC3\xB4t" };
    static const char *const MAUVAIS[] = { "", "depot", ".\\depot", "C:depot", "\\\\serveur\\partage",
                                           "//serveur/partage", "C:\\a\tb", "C:\\a\nb", "C:\\a\x7F",
                                           "C:\\a\xC2\x85", "C:\\a\xE2\x80\xAE" "fdp.exe", "C:\\\xFF",
                                           "1:\\x" };
    for (size_t i = 0; i < sizeof BONS / sizeof BONS[0]; i++)
        VERIFIER(reglages_chemin_valide(BONS[i], 0));
    for (size_t i = 0; i < sizeof MAUVAIS / sizeof MAUVAIS[0]; i++)
        VERIFIER(!reglages_chemin_valide(MAUVAIS[i], 0));
    char long_[300];
    memcpy(long_, "C:\\", 3);
    memset(long_ + 3, 'a', 257);
    long_[260] = '\0';
    VERIFIER(reglages_chemin_valide(long_, 0));          /* 260 caractères */
    long_[260] = 'a';
    long_[261] = '\0';
    VERIFIER(!reglages_chemin_valide(long_, 0));
    VERIFIER(reglages_chemin_valide("C:\\modeles\\qwen.GGUF", 1));
    VERIFIER(!reglages_chemin_valide("C:\\modeles\\qwen.bin", 1));
    VERIFIER(!reglages_chemin_valide("C:\\modeles\\.gguf\\x", 1));
    VERIFIER(!reglages_chemin_valide(NULL, 0));
}

/* Les seuils des réglages arrivent dans ConfigSecurite (porte, ZIP, débit, taille de l'e-mail),
 * avec les listes de l'expéditeur. */
static void test_reglages_charger_securite(void)
{
    char *d;
    Stockage *s = ouvrir("reglages_securite", &d);
    Arene *a = arene_creer(0);
    ConfigSecurite c, defaut;
    securite_config_defaut(&defaut);
    VERIFIER_EGAL_ENTIER(reglages_charger_securite(s, a, &c), SM_OK);
    VERIFIER_EGAL_ENTIER(c.taille_email_max, defaut.taille_email_max);
    VERIFIER_EGAL_ENTIER(c.porte.pj_max, defaut.porte.pj_max);
    VERIFIER_EGAL_ENTIER(c.porte.nb_pj_max, defaut.porte.nb_pj_max);
    VERIFIER_EGAL_ENTIER(c.zip.ratio_max, defaut.zip.ratio_max);
    VERIFIER_EGAL_ENTIER(c.debit_max, defaut.debit_max);
    ecrire(s, "taille_email_max_mo", "40");
    ecrire(s, "taille_pj_max_mo", "5");
    ecrire(s, "nb_pj_max", "2");
    ecrire(s, "ratio_max", "50");
    ecrire(s, "debit_max", "10");
    ecrire(s, "domaines_confiance", "supcom.tn\nexemple.tn");
    VERIFIER_EGAL_ENTIER(reglages_charger_securite(s, a, &c), SM_OK);
    VERIFIER_EGAL_ENTIER(c.taille_email_max, 40 * MIO);
    VERIFIER_EGAL_ENTIER(c.porte.pj_max, 5 * MIO);
    VERIFIER_EGAL_ENTIER(c.porte.nb_pj_max, 2);
    VERIFIER_EGAL_ENTIER(c.zip.ratio_max, 50);
    VERIFIER_EGAL_ENTIER(c.zip.total_max, defaut.zip.total_max);   /* pas un réglage */
    VERIFIER_EGAL_ENTIER(c.debit_max, 10);
    VERIFIER_EGAL_ENTIER(c.expediteur.nb_domaines, 2);
    arene_liberer(a);
    stockage_fermer(s);
    free(d);
}

/* Relu à chaque passe : un changement s'applique à la passe suivante ; si la lecture échoue, la
 * configuration précédente reste. */
static void test_reglages_avant_passe(void)
{
    journal_silencieux(1);
    char *d;
    Stockage *s = ouvrir("reglages_passe", &d);
    SecuriteVivante v;
    VERIFIER_EGAL_ENTIER(reglages_securite_ouvrir(&v, s), SM_OK);
    ContexteIntake ctx;
    intake_contexte_defaut(&ctx, d, s);
    reglages_brancher(&ctx, &v);
    VERIFIER(ctx.avant_passe != NULL);
    ctx.avant_passe(&ctx, ctx.contexte_passe);
    VERIFIER(ctx.securite != NULL);
    if (ctx.securite != NULL)
        VERIFIER_EGAL_ENTIER(ctx.securite->porte.nb_pj_max, 20);
    VERIFIER_EGAL_ENTIER(ctx.taille_max, 25 * MIO);
    ecrire(s, "nb_pj_max", "4");
    ecrire(s, "taille_email_max_mo", "30");
    ctx.avant_passe(&ctx, ctx.contexte_passe);
    if (ctx.securite != NULL)
        VERIFIER_EGAL_ENTIER(ctx.securite->porte.nb_pj_max, 4);
    VERIFIER_EGAL_ENTIER(ctx.taille_max, 30 * MIO);
    /* Table illisible : la lecture échoue, les seuils d'avant restent. */
    char *bd = pf_joindre(d, "supmail.db");
    sqlite3 *autre = NULL;
    VERIFIER_EGAL_ENTIER(sqlite3_open(bd, &autre), SQLITE_OK);
    VERIFIER_EGAL_ENTIER(sqlite3_exec(autre, "ALTER TABLE reglages RENAME TO reglages_cache", NULL, NULL, NULL),
                         SQLITE_OK);
    ctx.avant_passe(&ctx, ctx.contexte_passe);
    if (ctx.securite != NULL)
        VERIFIER_EGAL_ENTIER(ctx.securite->porte.nb_pj_max, 4);
    VERIFIER_EGAL_ENTIER(ctx.taille_max, 30 * MIO);
    VERIFIER_EGAL_ENTIER(sqlite3_exec(autre, "ALTER TABLE reglages_cache RENAME TO reglages", NULL, NULL, NULL),
                         SQLITE_OK);
    sqlite3_close(autre);
    free(bd);
    reglages_securite_fermer(&v);
    reglages_securite_fermer(NULL);
    stockage_fermer(s);
    free(d);
}

void suite_reglages(void)
{
    LANCER(test_reglages_bornes);
    LANCER(test_reglages_lire);
    LANCER(test_reglages_url_ia);
    LANCER(test_reglages_chemins);
    LANCER(test_reglages_charger_securite);
    LANCER(test_reglages_avant_passe);
}
