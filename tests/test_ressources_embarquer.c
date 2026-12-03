/*
 * test_ressources_embarquer.c — outils/embarquer.c, qui écrit les fichiers de src/web/static/ en
 * chaînes C au moment de la compilation. Le fichier est inclus tel quel, sans sa fonction main.
 */
#define EMBARQUER_SANS_MAIN
#include "../outils/embarquer.c"

#include "mini_test.h"
#include "outils_test.h"
#include "util/erreurs.h"
#include "util/plateforme.h"

#include <stdlib.h>
#include <string.h>

/* Le motif apparaît dans les n octets de d (qui ne finissent pas forcément par NUL). */
static int contient(const unsigned char *d, size_t n, const char *motif)
{
    size_t m = strlen(motif);
    if (d == NULL || m == 0 || m > n)
        return 0;
    for (size_t i = 0; i + m <= n; i++)
        if (memcmp(d + i, motif, m) == 0)
            return 1;
    return 0;
}

/*
 * Une écriture qui échoue en cours de route (disque plein, quota) laisse l'indicateur d'erreur du
 * flux, alors que la fermeture peut réussir (dernière vidange possible après libération de place).
 * La sortie doit être refusée, sinon make prend un fichier tronqué pour à jour. Simulé ici par un
 * flux ouvert en lecture seule : l'écriture échoue, fclose réussit.
 */
static void test_ressources_embarquer_ecriture_ratee(void)
{
    char *d = mt_dossier_temp("embarquer_ecriture");
    char *chemin = pf_joindre(d, "sortie.c");
    VERIFIER_EGAL_ENTIER(pf_ecrire_fichier(chemin, "/* */\n", 6), SM_OK);
    FILE *s = fopen(chemin, "rb");
    VERIFIER(s != NULL);
    if (s != NULL) {
        VERIFIER(fputs("    \"morceau\",\n", s) == EOF);
        VERIFIER(ferror(s) != 0);
        VERIFIER_EGAL_ENTIER(fermer_sortie(s), 0);
    }
    pf_supprimer(chemin);
    free(chemin);
    free(d);
}

/* Cas normal, de bout en bout : la sortie déclare la ressource et ses octets échappés. */
static void test_ressources_embarquer_sortie_complete(void)
{
    char *d = mt_dossier_temp("embarquer_sortie");
    char *entree = pf_joindre(d, "index.html");
    char *sortie = pf_joindre(d, "gen.c");
    static const char page[] = "<meta content=\"{{JETON}}\">\n\xC3\xA9t\xC3\xA9 ?\n";
    VERIFIER_EGAL_ENTIER(pf_ecrire_fichier(entree, page, sizeof page - 1), SM_OK);

    char programme[] = "embarquer", nom[] = "index.html", type[] = "text/html; charset=utf-8";
    char *argv[] = { programme, sortie, nom, type, entree, NULL };
    VERIFIER_EGAL_ENTIER(embarquer(5, argv), 0);

    unsigned char *c = NULL;
    size_t n = 0;
    VERIFIER_EGAL_ENTIER(pf_lire_fichier(sortie, 1 << 20, &c, &n), SM_OK);
    VERIFIER(contient(c, n, "{ \"/index.html\", \"text/html; charset=utf-8\", MORCEAUX_0 },"));
    VERIFIER(contient(c, n, "RESSOURCES_INTEGREES_NB = 1;"));
    VERIFIER(contient(c, n, "\"<meta content=\\\"{{JETON}}\\\">\\n\","));
    VERIFIER(contient(c, n, "\"\\303\\251t\\303\\251 \\?\\n\","));
    free(c);
    pf_supprimer(sortie);
    pf_supprimer(entree);
    free(sortie);
    free(entree);
    free(d);
}

void suite_ressources_embarquer(void)
{
    LANCER(test_ressources_embarquer_ecriture_ratee);
    LANCER(test_ressources_embarquer_sortie_complete);
}
