/* outils_test.c — aides partagées par les tests (voir outils_test.h). */
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#define _POSIX_C_SOURCE 200809L
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>
#endif

#include "outils_test.h"
#include "sqlite3.h"
#include "util/plateforme.h"

#include <stdio.h>
#include <stdlib.h>

#if defined(_WIN32)
static wchar_t *large(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *w = n > 0 ? malloc((size_t)n * sizeof(wchar_t)) : NULL;
    if (w != NULL)
        MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}
#endif

int mt_vieillir_fichier(const char *chemin, int64_t secondes)
{
    int64_t t = pf_maintenant() - secondes;
#if defined(_WIN32)
    wchar_t *w = large(chemin);
    HANDLE h = w ? CreateFileW(w, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL) : INVALID_HANDLE_VALUE;
    free(w);
    if (h == INVALID_HANDLE_VALUE)
        return -1;
    uint64_t ft = (uint64_t)t * 10000000ULL + 116444736000000000ULL;
    FILETIME f;
    f.dwLowDateTime = (DWORD)ft;
    f.dwHighDateTime = (DWORD)(ft >> 32);
    BOOL ok = SetFileTime(h, NULL, NULL, &f);
    CloseHandle(h);
    return ok ? 0 : -1;
#else
    struct utimbuf u = { (time_t)t, (time_t)t };
    return utime(chemin, &u);
#endif
}

int mt_definir_env(const char *nom, const char *valeur)
{
#if defined(_WIN32)
    wchar_t *wn = large(nom);
    wchar_t *wv = large(valeur != NULL ? valeur : "");   /* valeur vide : variable retirée */
    int r = (wn != NULL && wv != NULL && _wputenv_s(wn, wv) == 0) ? 0 : -1;
    free(wn);
    free(wv);
    return r;
#else
    return valeur != NULL ? setenv(nom, valeur, 1) : unsetenv(nom);
#endif
}

int mt_lien_symbolique(const char *cible, const char *lien)
{
#if defined(_WIN32)
    (void)cible;
    (void)lien;
    return -1;
#else
    return symlink(cible, lien);
#endif
}

int mt_lien_physique(const char *cible, const char *lien)
{
#if defined(_WIN32)
    (void)cible;
    (void)lien;
    return -1;
#else
    return link(cible, lien);
#endif
}

int mt_lecture_seule(const char *chemin)
{
#if defined(_WIN32)
    wchar_t *w = large(chemin);
    BOOL ok = w && SetFileAttributesW(w, FILE_ATTRIBUTE_READONLY);
    free(w);
    return ok ? 0 : -1;
#else
    return chmod(chemin, 0444);
#endif
}

void *mt_bloquer_suppression(const char *chemin)
{
#if defined(_WIN32)
    wchar_t *w = large(chemin);
    HANDLE h = w ? CreateFileW(w, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, NULL) : INVALID_HANDLE_VALUE;
    free(w);
    return h == INVALID_HANDLE_VALUE ? NULL : (void *)h;
#else
    (void)chemin;
    return NULL;
#endif
}

void *mt_bloquer_lecture(const char *chemin)
{
#if defined(_WIN32)
    wchar_t *w = large(chemin);
    HANDLE h = w ? CreateFileW(w, GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL)
                 : INVALID_HANDLE_VALUE;
    free(w);
    return h == INVALID_HANDLE_VALUE ? NULL : (void *)h;
#else
    (void)chemin;
    return NULL;
#endif
}

void mt_debloquer(void *poignee)
{
#if defined(_WIN32)
    if (poignee != NULL)
        CloseHandle((HANDLE)poignee);
#else
    (void)poignee;
#endif
}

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

char *mt_dossier_temp_absolu(const char *nom)
{
    char *d = mt_dossier_temp(nom);
    if (d[0] == '/' || (d[0] != '\0' && d[1] == ':'))
        return d;
    char courant[4096];
#if defined(_WIN32)
    wchar_t w[2048];
    DWORD n = GetCurrentDirectoryW(2048, w);
    int ok = n > 0 && n < 2048
             && WideCharToMultiByte(CP_UTF8, 0, w, -1, courant, (int)sizeof courant, NULL, NULL) > 0;
#else
    int ok = getcwd(courant, sizeof courant) != NULL;
#endif
    if (!ok) {
        fprintf(stderr, "mt_dossier_temp_absolu : dossier courant illisible\n");
        exit(3);
    }
    char *r = pf_joindre(courant, d);
    free(d);
    return r;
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
