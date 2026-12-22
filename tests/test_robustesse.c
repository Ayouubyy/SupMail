/*
 * test_robustesse.c — les lecteurs d'entrées hostiles ne doivent jamais planter (cahier des
 * charges §11, robustesse).
 *
 * Pour chaque e-mail de test (tests/fixtures, et ses dossiers pieges, invitations et classement) :
 * toutes les troncatures (tous les 64 octets) puis SUPMAIL_STRESS mutations aléatoires (2000 par
 * défaut, graine fixe), passées à l'analyse MIME puis à ce qui lit l'e-mail analysé : résumé,
 * extrait, empreinte et, pour les troncatures et une mutation sur 8, l'orchestrateur sans IA,
 * c'est-à-dire les couches de sécurité (lecteur ZIP et inflate bornée, conteneurs OLE, magic bytes,
 * nettoyeur du texte caché HTML, Authentication-Results, masquage), les règles, le lecteur .ics et
 * les échéances. Puis toutes les troncatures (à chaque octet) et les mutations de deux réponses de
 * l'IA, pour le garde-fou JSON.
 * La vraie vérification est faite par ASan, UBSan et Valgrind dans « make test-linux ».
 */
#include "mini_test.h"
#include "agents/garde_fou.h"
#include "agents/orchestrateur.h"
#include "intake/empreinte.h"
#include "mime/email.h"
#include "mime/html_texte.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/plateforme.h"
#include "util/temps.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static uint32_t graine = 12345;

static uint32_t aleatoire(void)
{
    graine = graine * 1103515245u + 12345u;
    return graine >> 8;
}

#define MUTATIONS_PROFONDES 8

static long nombre_mutations(void)
{
    const char *env = getenv("SUPMAIL_STRESS");
    long mutations = env ? strtol(env, NULL, 10) : 2000;
    return mutations < 0 ? 0 : mutations;
}

static int code_connu(int code)
{
    return code == SM_OK || code == SM_ERR_FORMAT || code == SM_ERR_PROFONDEUR
        || code == SM_ERR_LIMITE || code == SM_ERR_MEMOIRE;
}

/* Réception fixe (1er décembre 2026, 10 h UTC) : les mêmes échéances à chaque essai. */
#define RECEPTION (temps_jours_depuis_epoque(2026, 12, 1) * 86400 + 10 * 3600)

/* Analyse un tampon et exerce ce qui lit un Email ; avec profond, aussi l'orchestrateur. Renvoie 1
 * si les codes sont connus. */
static int exercer(const unsigned char *octets, size_t n, int profond)
{
    Email *e = NULL;
    int code = mime_analyser(octets, n, &e);
    int connu = code_connu(code);
    if (e != NULL) {
        Chaine c;
        chaine_init(&c);
        email_resumer(e, code, &c);
        chaine_liberer(&c);
        extrait_construire(e->arene, e, EXTRAIT_POINTS_MAX);
        char hex[65];
        empreinte_calculer(e, hex);
        if (profond && code == SM_OK) {   /* l'orchestrateur ne reçoit que des e-mails lus en entier */
            OptionsOrchestrateur o;
            orchestrateur_options_defaut(&o);
            o.empreinte = hex;
            o.reception = RECEPTION;
            ResultatOrchestrateur r;
            int code_o = orchestrateur_analyser(e->arene, e, &o, &r);
            connu &= code_o == SM_OK || code_o == SM_ERR_MEMOIRE;
            orchestrateur_liberer(&r);
        }
        email_liberer(e);
    }
    return connu;
}

/* Toutes les troncatures de dossier/nom (tous les 64 octets) puis les mutations ; *analyses et
 * *inconnus comptent les essais et les codes inattendus. */
static void exercer_fichier(const char *dossier, const char *nom, long mutations, size_t *analyses,
                            size_t *inconnus)
{
    char *chemin = pf_joindre(dossier, nom);
    unsigned char *orig = NULL;
    size_t n = 0;
    if (chemin == NULL || pf_lire_fichier(chemin, 1 << 20, &orig, &n) != SM_OK || n == 0) {
        free(chemin);
        free(orig);
        return;
    }
    unsigned char *copie = malloc(n);
    VERIFIER(copie != NULL);
    /* Troncatures : chaque préfixe dans un tampon de la taille exacte (ASan voit tout dépassement). */
    for (size_t lg = 0; lg <= n; lg += 64) {
        unsigned char *prefixe = malloc(lg ? lg : 1);
        VERIFIER(prefixe != NULL);
        if (prefixe == NULL)
            break;
        memcpy(prefixe, orig, lg);
        *inconnus += !exercer(prefixe, lg, 1);
        free(prefixe);
        (*analyses)++;
    }
    /* Mutations : 1 à 8 octets remplacés au hasard ; l'orchestrateur (0,3 ms par appel) sur une sur
     * MUTATIONS_PROFONDES seulement, pour que la suite reste rapide sous Valgrind. */
    for (long m = 0; copie != NULL && m < mutations; m++) {
        memcpy(copie, orig, n);
        unsigned k = 1 + aleatoire() % 8;
        for (unsigned j = 0; j < k; j++)
            copie[aleatoire() % n] = (unsigned char)aleatoire();
        *inconnus += !exercer(copie, n, m % MUTATIONS_PROFONDES == 0);
        (*analyses)++;
    }
    free(copie);
    free(orig);
    free(chemin);
}

static void test_robustesse_corpus(void)
{
    static const char *const DOSSIERS[] = {
        "tests/fixtures", "tests/fixtures/pieges", "tests/fixtures/invitations",
        "tests/fixtures/classement",
    };
    static const size_t MINIMUM[] = { 16, 20, 6, 10 };   /* fichiers attendus au moins, par dossier */
    long mutations = nombre_mutations();
    graine = 12345;
    size_t analyses = 0, inconnus = 0;
    for (size_t d = 0; d < sizeof DOSSIERS / sizeof DOSSIERS[0]; d++) {
        ListeFichiers l;
        VERIFIER_EGAL_ENTIER(pf_lister(DOSSIERS[d], ".eml", &l), SM_OK);
        VERIFIER(l.nb >= MINIMUM[d]);
        for (size_t f = 0; f < l.nb; f++)
            exercer_fichier(DOSSIERS[d], l.noms[f], mutations, &analyses, &inconnus);
        pf_liste_liberer(&l);
    }
    VERIFIER(analyses > 0);
    VERIFIER_EGAL_ENTIER(inconnus, 0);
}

/* ---------- Garde-fou JSON (§7.6) ---------- */

/* Une réponse de l'agent b, une de l'agent c, telles que llama-server les renvoie. */
static const char *const REPONSES_IA[] = {
    "{\"categorie\":\"EXAMEN\",\"etiquettes\":[\"examen\",\"ds\"],\"confiance\":0.85,"
    "\"justification\":\"Convocation au DS de traitement du signal.\"}",
    "{\"evenements\":[{\"titre\":\"DS de traitement du signal\",\"debut\":\"2026-12-03T09:00\","
    "\"fin\":\"2026-12-03T11:00+01:00\",\"lieu\":\"amphi A\",\"type\":\"examen\"},"
    "{\"titre\":\"Remise du TP\",\"debut\":\"2026-12-10\"}]}",
};

/* Passe json[0..n) (tampon de taille exacte) aux deux garde-fous : 1 si chacun accepte ou refuse
 * proprement, motif cohérent avec le code. */
static int garder(const char *json, size_t n)
{
    static const char *const ECOLE[] = { "supcom.tn" };
    Classification c;
    EvenementsIA e;
    GardeMotif m = GARDE_NB_MOTIFS;
    int code = garde_fou_categorie(json, n, ECOLE, 1, &c, &m);
    int sain = (code == SM_OK || code == SM_ERR_FORMAT) && (code == SM_OK) == (m == GARDE_OK);
    m = GARDE_NB_MOTIFS;
    code = garde_fou_evenements(json, n, RECEPTION, ECOLE, 1, &e, &m);
    return sain && (code == SM_OK || code == SM_ERR_FORMAT) && (code == SM_OK) == (m == GARDE_OK)
        && (code != SM_OK || e.nb <= GARDE_EVENEMENTS_MAX);
}

static void test_robustesse_garde_fou(void)
{
    long mutations = nombre_mutations();
    graine = 4321;
    size_t inattendus = 0;
    /* Intactes, elles sont acceptées : les mutations partent de réponses valides. */
    Classification c;
    EvenementsIA e;
    VERIFIER_EGAL_ENTIER(garde_fou_categorie(REPONSES_IA[0], strlen(REPONSES_IA[0]), NULL, 0, &c, NULL), SM_OK);
    VERIFIER_EGAL_ENTIER(garde_fou_evenements(REPONSES_IA[1], strlen(REPONSES_IA[1]), RECEPTION, NULL, 0, &e, NULL),
                         SM_OK);
    for (size_t r = 0; r < sizeof REPONSES_IA / sizeof REPONSES_IA[0]; r++) {
        size_t n = strlen(REPONSES_IA[r]);
        char *t = malloc(n);
        VERIFIER(t != NULL);
        if (t == NULL)
            return;
        memcpy(t, REPONSES_IA[r], n);
        /* Chaque troncature dans son propre tampon de taille exacte : rien de valide derrière lg,
         * ASan et Valgrind voient toute lecture au-delà. */
        for (size_t lg = 0; lg < n; lg++) {
            char *prefixe = malloc(lg ? lg : 1);
            VERIFIER(prefixe != NULL);
            if (prefixe == NULL)
                break;
            memcpy(prefixe, REPONSES_IA[r], lg);
            inattendus += !garder(prefixe, lg);
            free(prefixe);
        }
        for (long m = 0; m < mutations; m++) {
            memcpy(t, REPONSES_IA[r], n);
            unsigned k = 1 + aleatoire() % 8;
            for (unsigned j = 0; j < k; j++)
                t[aleatoire() % n] = (char)aleatoire();
            inattendus += !garder(t, n);
        }
        free(t);
    }
    VERIFIER_EGAL_ENTIER(inattendus, 0);
}

void suite_robustesse(void)
{
    LANCER(test_robustesse_corpus);
    LANCER(test_robustesse_garde_fou);
}
