/*
 * test_fixtures.c — corpus d'e-mails de test.
 *
 * Pour chaque tests/fixtures/NN-nom.eml, le résumé produit par email_resumer()
 * doit être identique au contenu de NN-nom.attendu (écrit à la main).
 */
#include "mini_test.h"
#include "mime/email.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/plateforme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DOSSIER_FIXTURES "tests/fixtures"

/* Lit un fichier .attendu en remplaçant les CRLF par des LF. */
static char *lire_attendu(const char *chemin)
{
    unsigned char *donnees = NULL;
    size_t taille = 0;
    if (pf_lire_fichier(chemin, 1 << 20, &donnees, &taille) != SM_OK)
        return NULL;
    size_t j = 0;
    for (size_t i = 0; i < taille; i++)
        if (!(donnees[i] == '\r' && i + 1 < taille && donnees[i + 1] == '\n'))
            donnees[j++] = donnees[i];
    donnees[j] = '\0';
    return (char *)donnees;
}

static void test_fixtures_corpus(void)
{
    ListeFichiers l;
    VERIFIER_EGAL_ENTIER(pf_lister(DOSSIER_FIXTURES, ".eml", &l), SM_OK);
    VERIFIER(l.nb >= 16);
    for (size_t i = 0; i < l.nb; i++) {
        char *chemin = pf_joindre(DOSSIER_FIXTURES, l.noms[i]);
        unsigned char *octets = NULL;
        size_t taille = 0;
        VERIFIER_EGAL_ENTIER(pf_lire_fichier(chemin, 25u * 1024u * 1024u, &octets, &taille), SM_OK);

        Email *e = NULL;
        int code = mime_analyser(octets, taille, &e);
        Chaine resume;
        chaine_init(&resume);
        email_resumer(e, code, &resume);

        size_t lg = strlen(chemin);
        char *chemin_attendu = malloc(lg + 8);
        memcpy(chemin_attendu, chemin, lg - 4);
        strcpy(chemin_attendu + lg - 4, ".attendu");
        char *attendu = lire_attendu(chemin_attendu);
        if (attendu == NULL || strcmp(resume.donnees, attendu) != 0)
            printf("    fixture : %s\n", l.noms[i]);
        VERIFIER(attendu != NULL);
        VERIFIER_EGAL_TEXTE(resume.donnees, attendu);

        free(attendu);
        free(chemin_attendu);
        chaine_liberer(&resume);
        email_liberer(e);
        free(octets);
        free(chemin);
    }
    pf_liste_liberer(&l);
}

void suite_fixtures(void)
{
    LANCER(test_fixtures_corpus);
}
