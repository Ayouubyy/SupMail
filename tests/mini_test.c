/* mini_test.c — implémentation du cadre de tests (voir mini_test.h). */
#include "mini_test.h"

#include <stdio.h>
#include <string.h>

static const char *filtre = NULL;   /* préfixe des tests à lancer, NULL = tous */
static const char *test_courant = "?";
static int nb_tests = 0;
static int nb_echecs = 0;           /* nombre de tests ayant au moins une vérification ratée */
static int echec_courant = 0;       /* le test en cours a-t-il déjà échoué ? */

void mt_definir_filtre(const char *prefixe)
{
    filtre = prefixe;
}

void mt_lancer(const char *nom, void (*f)(void))
{
    if (filtre != NULL && strncmp(nom, filtre, strlen(filtre)) != 0)
        return;
    test_courant = nom;
    echec_courant = 0;
    nb_tests++;
    f();
    if (echec_courant)
        nb_echecs++;
    fflush(stdout);
}

/* Marque le test courant comme raté et affiche l'en-tête de l'échec. */
static void signaler(const char *fichier, int ligne)
{
    if (!echec_courant)
        printf("--- %s\n", test_courant);
    echec_courant = 1;
    printf("ÉCHEC %s:%d: ", fichier, ligne);
}

void mt_verifier(int ok, const char *expr, const char *fichier, int ligne)
{
    if (ok)
        return;
    signaler(fichier, ligne);
    printf("%s\n", expr);
}

void mt_egal_entier(long long a, long long b, const char *ea, const char *eb,
                    const char *fichier, int ligne)
{
    if (a == b)
        return;
    signaler(fichier, ligne);
    printf("%s == %s\n    obtenu  : %lld\n    attendu : %lld\n", ea, eb, a, b);
}

void mt_egal_texte(const char *a, const char *b, const char *ea, const char *eb,
                   const char *fichier, int ligne)
{
    if (a == NULL && b == NULL)
        return;
    if (a != NULL && b != NULL && strcmp(a, b) == 0)
        return;
    signaler(fichier, ligne);
    printf("%s == %s\n    obtenu  : %s%s%s\n    attendu : %s%s%s\n", ea, eb,
           a ? "\"" : "", a ? a : "NULL", a ? "\"" : "",
           b ? "\"" : "", b ? b : "NULL", b ? "\"" : "");
}

static void afficher_octets(const void *p, size_t n)
{
    const unsigned char *o = p;
    size_t max = n > 64 ? 64 : n;
    for (size_t i = 0; i < max; i++)
        printf("%02X ", o[i]);
    if (n > max)
        printf("... (%zu octets)", n);
    printf("\n");
}

void mt_egal_octets(const void *a, size_t na, const void *b, size_t nb,
                    const char *ea, const char *eb, const char *fichier, int ligne)
{
    if (na == nb && (na == 0 || memcmp(a, b, na) == 0))
        return;
    signaler(fichier, ligne);
    printf("%s == %s\n    obtenu  (%zu) : ", ea, eb, na);
    afficher_octets(a, na);
    printf("    attendu (%zu) : ", nb);
    afficher_octets(b, nb);
}

int mt_resume(void)
{
    printf("%d tests, %d échecs\n", nb_tests, nb_echecs);
    return nb_echecs == 0 ? 0 : 1;
}
