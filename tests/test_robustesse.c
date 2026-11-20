/*
 * test_robustesse.c — l'analyseur ne doit jamais planter (cahier des charges §11, robustesse).
 *
 * Pour chaque fixture : toutes les troncatures (tous les 64 octets) puis
 * SUPMAIL_STRESS mutations aléatoires (2000 par défaut, graine fixe). La vraie
 * vérification est faite par ASan, UBSan et Valgrind dans « make test-linux ».
 */
#include "mini_test.h"
#include "intake/empreinte.h"
#include "mime/email.h"
#include "mime/html_texte.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/plateforme.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static uint32_t graine = 12345;

static uint32_t aleatoire(void)
{
    graine = graine * 1103515245u + 12345u;
    return graine >> 8;
}

static int code_connu(int code)
{
    return code == SM_OK || code == SM_ERR_FORMAT || code == SM_ERR_PROFONDEUR
        || code == SM_ERR_LIMITE || code == SM_ERR_MEMOIRE;
}

/* Analyse un tampon et exerce tout ce qui lit un Email. Renvoie 1 si le code est connu. */
static int exercer(const unsigned char *octets, size_t n)
{
    Email *e = NULL;
    int code = mime_analyser(octets, n, &e);
    if (e != NULL) {
        Chaine c;
        chaine_init(&c);
        email_resumer(e, code, &c);
        chaine_liberer(&c);
        extrait_construire(e->arene, e, EXTRAIT_POINTS_MAX);
        char hex[65];
        empreinte_calculer(e, hex);
        email_liberer(e);
    }
    return code_connu(code);
}

static void test_robustesse_corpus(void)
{
    const char *env = getenv("SUPMAIL_STRESS");
    long mutations = env ? strtol(env, NULL, 10) : 2000;
    if (mutations < 0)
        mutations = 0;
    graine = 12345;

    ListeFichiers l;
    VERIFIER_EGAL_ENTIER(pf_lister("tests/fixtures", ".eml", &l), SM_OK);
    VERIFIER(l.nb >= 16);
    size_t analyses = 0, inconnus = 0;
    for (size_t f = 0; f < l.nb; f++) {
        char *chemin = pf_joindre("tests/fixtures", l.noms[f]);
        unsigned char *orig = NULL;
        size_t n = 0;
        if (pf_lire_fichier(chemin, 1 << 20, &orig, &n) != SM_OK || n == 0) {
            free(chemin);
            free(orig);
            continue;
        }
        unsigned char *copie = malloc(n);
        /* Troncatures : chaque préfixe dans un tampon de la taille exacte (ASan voit tout dépassement). */
        for (size_t lg = 0; lg <= n; lg += 64) {
            unsigned char *prefixe = malloc(lg ? lg : 1);
            memcpy(prefixe, orig, lg);
            inconnus += !exercer(prefixe, lg);
            free(prefixe);
            analyses++;
        }
        /* Mutations : 1 à 8 octets remplacés au hasard. */
        for (long m = 0; m < mutations; m++) {
            memcpy(copie, orig, n);
            unsigned k = 1 + aleatoire() % 8;
            for (unsigned j = 0; j < k; j++)
                copie[aleatoire() % n] = (unsigned char)aleatoire();
            inconnus += !exercer(copie, n);
            analyses++;
        }
        free(copie);
        free(orig);
        free(chemin);
    }
    pf_liste_liberer(&l);
    VERIFIER(analyses > 0);
    VERIFIER_EGAL_ENTIER(inconnus, 0);
}

void suite_robustesse(void)
{
    LANCER(test_robustesse_corpus);
}
