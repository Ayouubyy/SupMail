/* plateforme_win.c — couche plateforme pour Windows (chemins UTF-8 → API Win32 « W »). */
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>   /* avant windows.h */
#include <mstcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <psapi.h>      /* K32GetProcessMemoryInfo, dans kernel32 */
#include <shellapi.h>

#include "util/plateforme.h"
#include "util/erreurs.h"

#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <io.h>

/* ---- Conversions UTF-8 <-> UTF-16 ---- */

/* Chemin UTF-8 → UTF-16 (malloc), NULL si invalide ou mémoire insuffisante. */
static wchar_t *large(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
    if (n <= 0)
        return NULL;
    wchar_t *w = malloc((size_t)n * sizeof(wchar_t));
    if (w == NULL)
        return NULL;
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, n);
    return w;
}


/* Chemin UTF-8 → UTF-16 utilisable par l'API Win32 même au-delà de MAX_PATH (260 caractères) :
 * si le chemin absolu fait 240 caractères ou plus, il est rendu absolu (GetFullPathNameW, qui résout
 * aussi les '/' et les '..') puis préfixé par \\?\ (ou \\?\UNC\ pour un partage réseau). Les autres
 * restent tels quels. malloc ; NULL si invalide ou mémoire insuffisante. */
static wchar_t *chemin_large(const char *s)
{
    wchar_t *w = large(s);
    if (w == NULL || wcsncmp(w, L"\\\\?\\", 4) == 0)
        return w;
    /* La limite porte sur le chemin absolu : un chemin relatif court peut la dépasser une fois
     * résolu depuis un dossier courant profond. */
    DWORD n = GetFullPathNameW(w, 0, NULL, NULL);   /* n compte le NUL final */
    if (n < 240)
        return w;
    wchar_t *plein = malloc((size_t)n * sizeof(wchar_t));
    if (plein == NULL || GetFullPathNameW(w, n, plein, NULL) == 0) {
        free(plein);
        return w;   /* conversion impossible : on garde le chemin tel quel */
    }
    int unc = plein[0] == L'\\' && plein[1] == L'\\';
    const wchar_t *prefixe = unc ? L"\\\\?\\UNC\\" : L"\\\\?\\";
    const wchar_t *reste = unc ? plein + 2 : plein;
    size_t lg = wcslen(prefixe) + wcslen(reste) + 1;
    wchar_t *r = malloc(lg * sizeof(wchar_t));
    if (r != NULL) {
        wcscpy(r, prefixe);
        wcscat(r, reste);
    }
    free(plein);
    if (r == NULL)
        return w;
    free(w);
    return r;
}
/* UTF-16 → UTF-8 (malloc). */
static char *etroit(const wchar_t *w)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0)
        return NULL;
    char *s = malloc((size_t)n);
    if (s == NULL)
        return NULL;
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    return s;
}

/* ---- Listes de fichiers ---- */

static int finit_par(const char *nom, const char *suffixe)
{
    size_t n = strlen(nom), s = strlen(suffixe);
    if (s > n)
        return 0;
    return _stricmp(nom + n - s, suffixe) == 0;
}

static int comparer_noms(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

int pf_lister(const char *dossier, const char *suffixe, ListeFichiers *liste)
{
    liste->noms = NULL;
    liste->nb = 0;
    char *motif = pf_joindre(dossier, "*");
    wchar_t *wmotif = motif ? chemin_large(motif) : NULL;
    free(motif);
    if (wmotif == NULL)
        return SM_ERR_MEMOIRE;

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(wmotif, &fd);
    free(wmotif);
    if (h == INVALID_HANDLE_VALUE) {
        /* Dossier vide (sans même « . ») ou absent : liste vide, comme ENOENT sous POSIX. */
        DWORD erreur = GetLastError();
        return erreur == ERROR_FILE_NOT_FOUND || erreur == ERROR_PATH_NOT_FOUND ? SM_OK : SM_ERR_ES;
    }

    size_t capacite = 0;
    int code = SM_OK;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;
        char *nom = etroit(fd.cFileName);
        if (nom == NULL) {
            code = SM_ERR_MEMOIRE;
            break;
        }
        if (!finit_par(nom, suffixe)) {
            free(nom);
            continue;
        }
        if (liste->nb == capacite) {
            size_t nouvelle = capacite == 0 ? 16 : capacite * 2;
            char **p = realloc(liste->noms, nouvelle * sizeof *p);
            if (p == NULL) {
                free(nom);
                code = SM_ERR_MEMOIRE;
                break;
            }
            liste->noms = p;
            capacite = nouvelle;
        }
        liste->noms[liste->nb++] = nom;
    } while (FindNextFileW(h, &fd));
    FindClose(h);

    if (code != SM_OK) {
        pf_liste_liberer(liste);
        return code;
    }
    if (liste->nb > 1)
        qsort(liste->noms, liste->nb, sizeof *liste->noms, comparer_noms);
    return SM_OK;
}

void pf_liste_liberer(ListeFichiers *liste)
{
    for (size_t i = 0; i < liste->nb; i++)
        free(liste->noms[i]);
    free(liste->noms);
    liste->noms = NULL;
    liste->nb = 0;
}

/* ---- Fichiers ---- */

FILE *pf_fopen(const char *chemin, const char *mode)
{
    wchar_t *wchemin = chemin_large(chemin);
    wchar_t *wmode = large(mode);
    FILE *f = (wchemin && wmode) ? _wfopen(wchemin, wmode) : NULL;
    free(wchemin);
    free(wmode);
    return f;
}

static int attributs(const char *chemin, WIN32_FILE_ATTRIBUTE_DATA *a)
{
    wchar_t *w = chemin_large(chemin);
    if (w == NULL)
        return 0;
    BOOL ok = GetFileAttributesExW(w, GetFileExInfoStandard, a);
    free(w);
    return ok != 0;
}

int pf_taille_fichier(const char *chemin, uint64_t *taille)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!attributs(chemin, &a) || (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return SM_ERR_ES;
    *taille = ((uint64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow;
    return SM_OK;
}

int pf_age_fichier(const char *chemin, int64_t *secondes)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!attributs(chemin, &a))
        return SM_ERR_ES;
    /* FILETIME : intervalles de 100 ns depuis le 1601-01-01. */
    uint64_t t = ((uint64_t)a.ftLastWriteTime.dwHighDateTime << 32) | a.ftLastWriteTime.dwLowDateTime;
    int64_t modif = (int64_t)((t - 116444736000000000ULL) / 10000000ULL);
    *secondes = pf_maintenant() - modif;
    return SM_OK;
}

/* Retire l'attribut « lecture seule » (sinon le fichier ne peut pas être supprimé ensuite). */
static void retirer_lecture_seule(const wchar_t *w)
{
    DWORD a = GetFileAttributesW(w);
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_READONLY))
        SetFileAttributesW(w, a & ~(DWORD)FILE_ATTRIBUTE_READONLY);
}

int pf_etat_fichier(const char *chemin, uint64_t *taille, int64_t *marque)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!attributs(chemin, &a) || (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return SM_ERR_ES;
    *taille = ((uint64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow;
    *marque = (int64_t)(((uint64_t)a.ftLastWriteTime.dwHighDateTime << 32) | a.ftLastWriteTime.dwLowDateTime);
    return SM_OK;
}

int pf_copier_fichier(const char *source, const char *dest)
{
    wchar_t *ws = chemin_large(source), *wd = chemin_large(dest);
    BOOL ok = ws && wd && CopyFileW(ws, wd, TRUE);
    if (ok)
        retirer_lecture_seule(wd);   /* CopyFileW recopie l'attribut ; la copie est à nous */
    free(ws);
    free(wd);
    return ok ? SM_OK : SM_ERR_ES;
}

int pf_synchroniser(FILE *f)
{
    if (f == NULL)
        return SM_ERR_ARGUMENT;
    if (fflush(f) != 0)
        return SM_ERR_ES;
    intptr_t poignee = _get_osfhandle(_fileno(f));
    if (poignee == -1)
        return SM_ERR_ES;
    return FlushFileBuffers((HANDLE)poignee) ? SM_OK : SM_ERR_ES;
}

int pf_synchroniser_dossier(const char *dossier)
{
    if (dossier == NULL)
        return SM_ERR_ARGUMENT;
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!attributs(dossier, &a) || !(a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return SM_ERR_ES;
    return SM_OK;
}

int pf_renommer(const char *ancien, const char *nouveau)
{
    wchar_t *wa = chemin_large(ancien), *wn = chemin_large(nouveau);
    BOOL ok = wa && wn && MoveFileExW(wa, wn, 0);   /* sans REPLACE_EXISTING : échoue si nouveau existe */
    free(wa);
    free(wn);
    return ok ? SM_OK : SM_ERR_ES;
}

int pf_supprimer(const char *chemin)
{
    wchar_t *w = chemin_large(chemin);
    if (w == NULL)
        return SM_ERR_MEMOIRE;
    BOOL ok = DeleteFileW(w);
    DWORD erreur = GetLastError();
    if (!ok && erreur == ERROR_ACCESS_DENIED) {
        /* Fichier en lecture seule : Windows refuse de le supprimer tel quel. */
        retirer_lecture_seule(w);
        ok = DeleteFileW(w);
        erreur = GetLastError();
    }
    free(w);
    if (ok || erreur == ERROR_FILE_NOT_FOUND || erreur == ERROR_PATH_NOT_FOUND)
        return SM_OK;
    return SM_ERR_ES;
}

int pf_existe(const char *chemin)
{
    wchar_t *w = chemin_large(chemin);
    if (w == NULL)
        return 0;
    DWORD a = GetFileAttributesW(w);
    free(w);
    return a != INVALID_FILE_ATTRIBUTES;
}

int pf_creer_dossiers(const char *chemin)
{
    char *copie = _strdup(chemin);
    if (copie == NULL)
        return SM_ERR_MEMOIRE;
    int code = SM_OK;
    size_t n = strlen(copie);
    /* On crée chaque préfixe qui se termine juste avant un séparateur, puis le chemin entier. */
    for (size_t i = 1; i <= n && code == SM_OK; i++) {
        if (i < n && copie[i] != '/' && copie[i] != '\\')
            continue;
        char sauve = copie[i];
        copie[i] = '\0';
        size_t lg = strlen(copie);
        int est_lecteur = lg == 2 && copie[1] == ':';   /* "C:" */
        if (!est_lecteur && lg > 0) {
            wchar_t *w = chemin_large(copie);
            if (w == NULL) {
                code = SM_ERR_MEMOIRE;
            } else {
                if (!CreateDirectoryW(w, NULL) && GetLastError() != ERROR_ALREADY_EXISTS)
                    code = SM_ERR_ES;
                free(w);
            }
        }
        copie[i] = sauve;
    }
    free(copie);
    return code;
}

int pf_dossier_donnees_defaut(char **chemin)
{
    *chemin = NULL;
    const wchar_t *w = _wgetenv(L"LOCALAPPDATA");
    if (w == NULL || w[0] == L'\0')
        return SM_ERR_INTROUVABLE;
    char *base = etroit(w);
    if (base == NULL)
        return SM_ERR_MEMOIRE;
    *chemin = pf_joindre(base, "SupMail");
    free(base);
    return *chemin ? SM_OK : SM_ERR_MEMOIRE;
}

char *pf_variable_env(const char *nom)
{
    wchar_t *wnom = large(nom);
    if (wnom == NULL)
        return NULL;
    const wchar_t *w = _wgetenv(wnom);
    free(wnom);
    return w != NULL ? etroit(w) : NULL;
}

/* ---- Divers ---- */

void pf_dormir_ms(unsigned ms)
{
    Sleep(ms);
}

uint64_t pf_horloge_us(void)
{
    LARGE_INTEGER f, t;
    if (!QueryPerformanceFrequency(&f) || f.QuadPart <= 0 || !QueryPerformanceCounter(&t))
        return (uint64_t)GetTickCount64() * 1000u;
    uint64_t n = (uint64_t)t.QuadPart, h = (uint64_t)f.QuadPart;
    return n / h * 1000000u + n % h * 1000000u / h;   /* sans dépasser 64 bits */
}

int pf_memoire_pic(uint64_t *octets)
{
    if (octets == NULL)
        return SM_ERR_ARGUMENT;
    PROCESS_MEMORY_COUNTERS m;
    if (!K32GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof m))
        return SM_ERR_ES;
    *octets = (uint64_t)m.PeakWorkingSetSize;
    return SM_OK;
}

uint32_t pf_aleatoire32(void)
{
    static uint32_t compteur = 0;
    uint32_t r = 0;
    if (BCryptGenRandom(NULL, (PUCHAR)&r, sizeof r, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0)
        return r;
    return (uint32_t)GetTickCount() ^ (uint32_t)pf_maintenant() ^ (++compteur * 2654435761u);
}

int pf_socket_refus_rapide(uintptr_t descripteur)
{
    TCP_INITIAL_RTO_PARAMETERS p;
    DWORD n = 0;
    p.Rtt = TCP_INITIAL_RTO_UNSPECIFIED_RTT;
    p.MaxSynRetransmissions = TCP_INITIAL_RTO_NO_SYN_RETRANSMISSIONS;
    if (WSAIoctl((SOCKET)descripteur, SIO_TCP_INITIAL_RTO, &p, sizeof p, NULL, 0, &n, NULL, NULL) != 0)
        return SM_ERR_ES;
    return SM_OK;
}

int pf_aleatoire_octets(void *tampon, size_t n)
{
    if (n == 0)
        return SM_OK;
    if (tampon == NULL)
        return SM_ERR_ARGUMENT;
    unsigned char *p = tampon;
    while (n > 0) {   /* BCryptGenRandom prend une taille sur 32 bits */
        ULONG morceau = n > 0x40000000u ? 0x40000000u : (ULONG)n;
        if (BCryptGenRandom(NULL, p, morceau, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
            return SM_ERR_ES;
        p += morceau;
        n -= morceau;
    }
    return SM_OK;
}

struct Verrou {
    HANDLE h;
};

int pf_verrou_prendre(const char *chemin, Verrou **verrou)
{
    *verrou = NULL;
    wchar_t *w = chemin_large(chemin);
    if (w == NULL)
        return SM_ERR_MEMOIRE;
    /* Partage en lecture seulement : tant que ce handle est ouvert, aucun autre ne peut ouvrir le
     * fichier en écriture, donc prendre le verrou ; il peut seulement lire qui le tient
     * (pf_verrou_lire). */
    HANDLE h = CreateFileW(w, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD erreur = GetLastError();
    free(w);
    if (h == INVALID_HANDLE_VALUE)
        return erreur == ERROR_SHARING_VIOLATION ? SM_ERR_VERROU : SM_ERR_ES;
    Verrou *v = malloc(sizeof *v);
    if (v == NULL) {
        CloseHandle(h);
        return SM_ERR_MEMOIRE;
    }
    v->h = h;
    *verrou = v;
    return SM_OK;
}

void pf_verrou_rendre(Verrou *verrou)
{
    if (verrou == NULL)
        return;
    CloseHandle(verrou->h);
    free(verrou);
}

int pf_verrou_ecrire(Verrou *verrou, const char *texte)
{
    size_t n = strlen(texte);
    if (n > MAXDWORD)
        return SM_ERR_LIMITE;
    DWORD ecrit = 0;
    if (SetFilePointer(verrou->h, 0, NULL, FILE_BEGIN) == INVALID_SET_FILE_POINTER
        || !SetEndOfFile(verrou->h)
        || !WriteFile(verrou->h, texte, (DWORD)n, &ecrit, NULL) || ecrit != (DWORD)n)
        return SM_ERR_ES;
    return SM_OK;
}

int pf_verrou_lire(const char *chemin, char *texte, size_t taille)
{
    if (taille == 0)
        return SM_ERR_LIMITE;
    texte[0] = '\0';
    wchar_t *w = chemin_large(chemin);
    if (w == NULL)
        return SM_ERR_MEMOIRE;
    /* Le titulaire a le fichier ouvert en écriture : il faut partager l'écriture pour l'ouvrir. */
    HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    free(w);
    if (h == INVALID_HANDLE_VALUE)
        return SM_ERR_ES;
    DWORD max = taille - 1 > 4096 ? 4096 : (DWORD)(taille - 1);   /* un verrou ne contient qu'un mot */
    DWORD total = 0;
    int code = SM_OK;
    while (total < max) {
        DWORD lu = 0;
        if (!ReadFile(h, texte + total, max - total, &lu, NULL) || lu > max - total) {
            code = SM_ERR_ES;
            total = 0;
            break;
        }
        if (lu == 0)
            break;
        total += lu;
    }
    CloseHandle(h);
    texte[total] = '\0';
    return code;
}

void pf_console_utf8(void)
{
    SetConsoleOutputCP(CP_UTF8);
}

int pf_arguments_utf8(int *argc, char ***argv)
{
    int n = 0;
    wchar_t **wargv = CommandLineToArgvW(GetCommandLineW(), &n);
    if (wargv == NULL)
        return SM_ERR_MEMOIRE;
    /* Ce tableau vit jusqu'à la fin du programme, comme l'argv d'origine. */
    char **nouveau = calloc((size_t)n + 1, sizeof *nouveau);
    if (nouveau == NULL) {
        LocalFree(wargv);
        return SM_ERR_MEMOIRE;
    }
    for (int i = 0; i < n; i++) {
        nouveau[i] = etroit(wargv[i]);
        if (nouveau[i] == NULL) {
            for (int j = 0; j < i; j++)
                free(nouveau[j]);
            free(nouveau);
            LocalFree(wargv);
            return SM_ERR_MEMOIRE;
        }
    }
    LocalFree(wargv);
    *argc = n;
    *argv = nouveau;
    return SM_OK;
}
