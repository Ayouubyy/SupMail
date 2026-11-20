/* outils_test.c — aides partagées par les tests (voir outils_test.h). */
#include "outils_test.h"
#include "sqlite3.h"
#include "util/plateforme.h"

#include <stdio.h>
#include <stdlib.h>

char *mt_dossier_temp(const char *nom)
{
    static unsigned compteur = 0;
    const char *base = getenv("SUPMAIL_TMP");
    if (base == NULL || base[0] == '\0')
        base = "build/tmp";
    char feuille[256];
    snprintf(feuille, sizeof feuille, "%s-%u-%08x", nom, ++compteur, (unsigned)pf_aleatoire32());
    char *chemin = pf_joindre(base, feuille);
    if (chemin == NULL || pf_creer_dossiers(chemin) != 0) {
        fprintf(stderr, "mt_dossier_temp : impossible de créer %s\n", chemin ? chemin : feuille);
        exit(3);
    }
    return chemin;
}

sqlite3 *mt_bd_verrouiller(const char *chemin)
{
    sqlite3 *bd = NULL;
    if (sqlite3_open(chemin, &bd) != SQLITE_OK
        || sqlite3_exec(bd, "BEGIN EXCLUSIVE", NULL, NULL, NULL) != SQLITE_OK) {
        sqlite3_close(bd);
        return NULL;
    }
    return bd;
}

void mt_bd_liberer(sqlite3 *bd)
{
    if (bd == NULL)
        return;
    sqlite3_exec(bd, "ROLLBACK", NULL, NULL, NULL);
    sqlite3_close(bd);
}

char *mt_chemin_fixture(const char *nom)
{
    return pf_joindre("tests/fixtures", nom);
}

Email *mt_charger_fixture(const char *nom, int *code)
{
    char *chemin = mt_chemin_fixture(nom);
    unsigned char *octets = NULL;
    size_t taille = 0;
    Email *e = NULL;
    *code = pf_lire_fichier(chemin, 25u * 1024u * 1024u, &octets, &taille);
    if (*code == 0)
        *code = mime_analyser(octets, taille, &e);
    free(octets);
    free(chemin);
    return e;
}

void mt_message_imbrique(int niveaux, Chaine *sortie)
{
    chaine_ajouter_texte(sortie,
        "From: Test <imbrique@supcom.tn>\r\nSubject: Imbrique\r\n"
        "Date: Thu, 19 Nov 2026 13:05:00 +0000\r\nMessage-ID: <imbrique@supcom.tn>\r\n");
    chaine_printf(sortie, "Content-Type: multipart/mixed; boundary=\"b1\"\r\n\r\n");
    for (int i = 1; i < niveaux; i++)
        chaine_printf(sortie, "--b%d\r\nContent-Type: multipart/mixed; boundary=\"b%d\"\r\n\r\n", i, i + 1);
    chaine_printf(sortie, "--b%d\r\nContent-Type: text/plain\r\n\r\nfond\r\n", niveaux);
    for (int i = niveaux; i >= 1; i--)
        chaine_printf(sortie, "--b%d--\r\n", i);
}
