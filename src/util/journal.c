/* journal.c — journal de fonctionnement (voir journal.h). */
#include "util/journal.h"
#include "util/erreurs.h"
#include "util/plateforme.h"
#include "util/temps.h"

#include <stdarg.h>
#include <stdio.h>

static FILE *fichier = NULL;
static int silencieux = 0;

int journal_ouvrir(const char *chemin_fichier)
{
    journal_fermer();
    if (chemin_fichier == NULL)
        return SM_OK;
    fichier = pf_fopen(chemin_fichier, "ab");
    if (fichier == NULL)
        return SM_ERR_ES;
    /* Fichier neuf : BOM UTF-8, sans quoi le Bloc-notes et PowerShell 5.1 liraient les lignes
     * accentuées dans la page de code ANSI. */
    if (fseek(fichier, 0, SEEK_END) == 0 && ftell(fichier) == 0) {
        fwrite("\xEF\xBB\xBF", 1, 3, fichier);
        fflush(fichier);
    }
    return SM_OK;
}

void journal_fermer(void)
{
    if (fichier != NULL) {
        fclose(fichier);
        fichier = NULL;
    }
}

void journal_silencieux(int oui)
{
    silencieux = oui;
}

static const char *nom_niveau(NiveauJournal n)
{
    switch (n) {
    case J_AVERT:  return "AVERT";
    case J_ERREUR: return "ERREUR";
    default:       return "INFO";
    }
}

static void ecrire_dans(FILE *f, const char *date, NiveauJournal niveau, const char *fmt, va_list args)
{
    fprintf(f, "%s %s ", date, nom_niveau(niveau));
    vfprintf(f, fmt, args);
    fputc('\n', f);
    fflush(f);
}

void journal_ecrire(NiveauJournal niveau, const char *fmt, ...)
{
    char date[21];
    temps_iso_utc(pf_maintenant(), date);
    va_list args;
    if (fichier != NULL) {
        va_start(args, fmt);
        ecrire_dans(fichier, date, niveau, fmt, args);
        va_end(args);
    }
    if (!silencieux) {
        va_start(args, fmt);
        ecrire_dans(stderr, date, niveau, fmt, args);
        va_end(args);
    }
}
