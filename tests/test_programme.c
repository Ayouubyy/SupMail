/*
 * test_programme.c — le programme construit (supmail.exe), lancé comme depuis une console.
 *
 * Les autres tests appellent cli_executer avec un argv déjà en UTF-8. Ici, le vrai point d'entrée
 * est traversé : ligne de commande Unicode (CreateProcessW) → GetCommandLineW → pf_arguments_utf8 →
 * argv en UTF-8. Windows seulement : sous POSIX, argv est déjà en UTF-8 et pf_arguments_utf8 ne fait
 * rien. Le programme est cherché à côté du binaire de tests ; « make test » le construit avant.
 */
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include "mini_test.h"
#include "outils_test.h"
#include "util/erreurs.h"
#include "util/plateforme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#if defined(_WIN32)

#define ATTENTE_MAX_MS 60000

/* UTF-8 → UTF-16 (malloc), NULL si invalide. */
static wchar_t *large(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
    wchar_t *w = n > 0 ? malloc((size_t)n * sizeof *w) : NULL;
    if (w != NULL && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, n) != n) {
        free(w);
        w = NULL;
    }
    return w;
}

/* supmail.exe dans le dossier du binaire de tests (build/tests.exe → build/supmail.exe). malloc. */
static wchar_t *chemin_programme(void)
{
    const DWORD cap = 32768;
    wchar_t *w = malloc((size_t)cap * sizeof *w + sizeof L"supmail.exe");
    if (w == NULL)
        return NULL;
    DWORD n = GetModuleFileNameW(NULL, w, cap);
    if (n == 0 || n >= cap) {
        free(w);
        return NULL;
    }
    size_t fin = n;
    while (fin > 0 && w[fin - 1] != L'\\' && w[fin - 1] != L'/')
        fin--;
    memcpy(w + fin, L"supmail.exe", sizeof L"supmail.exe");   /* place réservée par le malloc */
    return w;
}

/* Ajoute arg à la ligne de commande, entre guillemets, selon les règles de CommandLineToArgvW
 * (barres obliques inverses doublées devant un guillemet ou en fin d'argument). cmd doit pouvoir
 * recevoir 2 × wcslen(arg) + 4 caractères de plus. */
static void ajouter_argument(wchar_t *cmd, size_t *pos, const wchar_t *arg)
{
    if (*pos > 0)
        cmd[(*pos)++] = L' ';
    cmd[(*pos)++] = L'"';
    for (const wchar_t *p = arg;; p++) {
        size_t barres = 0;
        while (*p == L'\\') {
            barres++;
            p++;
        }
        size_t copies = (*p == L'\0' || *p == L'"') ? 2 * barres : barres;
        for (size_t i = 0; i < copies; i++)
            cmd[(*pos)++] = L'\\';
        if (*p == L'\0')
            break;
        if (*p == L'"')
            cmd[(*pos)++] = L'\\';
        cmd[(*pos)++] = *p;
    }
    cmd[(*pos)++] = L'"';
    cmd[*pos] = L'\0';
}

/* Fichier de sortie héritable par le processus enfant. */
static HANDLE creer_sortie(const char *chemin)
{
    wchar_t *w = large(chemin);
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE h = w ? CreateFileW(w, GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL) : INVALID_HANDLE_VALUE;
    free(w);
    return h;
}

static char *relire(const char *chemin)
{
    unsigned char *o = NULL;
    size_t n = 0;
    if (pf_lire_fichier(chemin, 1u << 20, &o, &n) != SM_OK)
        return NULL;
    return (char *)o;
}

typedef struct {
    int   lance;     /* le programme a-t-il pu être lancé et s'est-il terminé ? */
    DWORD code;
    char *sortie;
    char *erreurs;
} Execution;

/* Lance supmail.exe avec les arguments UTF-8 args (convertis en ligne de commande UTF-16, comme
 * les tape une console), attend sa fin et relit ses deux sorties. */
static Execution executer(const char *const *args, size_t nb)
{
    Execution r = { 0, 0, NULL, NULL };
    char *d = mt_dossier_temp("programme_sorties");
    char *cs = pf_joindre(d, "sortie.txt");
    char *ce = pf_joindre(d, "erreurs.txt");
    wchar_t *programme = chemin_programme();
    size_t cap = programme ? 2 * wcslen(programme) + 4 : 0;
    wchar_t **wargs = calloc(nb, sizeof *wargs);
    if (wargs == NULL)
        cap = 0;
    for (size_t i = 0; wargs != NULL && i < nb; i++) {
        wargs[i] = large(args[i]);
        cap = wargs[i] != NULL && cap > 0 ? cap + 2 * wcslen(wargs[i]) + 4 : 0;
    }
    wchar_t *cmd = cap > 0 ? malloc((cap + 1) * sizeof *cmd) : NULL;
    HANDLE hs = cs ? creer_sortie(cs) : INVALID_HANDLE_VALUE;
    HANDLE he = ce ? creer_sortie(ce) : INVALID_HANDLE_VALUE;
    VERIFIER(cmd != NULL && hs != INVALID_HANDLE_VALUE && he != INVALID_HANDLE_VALUE);

    if (cmd != NULL && hs != INVALID_HANDLE_VALUE && he != INVALID_HANDLE_VALUE) {
        size_t pos = 0;
        ajouter_argument(cmd, &pos, programme);
        for (size_t i = 0; i < nb; i++)
            ajouter_argument(cmd, &pos, wargs[i]);
        STARTUPINFOW si;
        memset(&si, 0, sizeof si);
        si.cb = sizeof si;
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = INVALID_HANDLE_VALUE;
        si.hStdOutput = hs;
        si.hStdError = he;
        PROCESS_INFORMATION pi;
        if (CreateProcessW(programme, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
            DWORD attente = WaitForSingleObject(pi.hProcess, ATTENTE_MAX_MS);
            if (attente == WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess, &r.code))
                r.lance = 1;
            else
                TerminateProcess(pi.hProcess, 99);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        } else {
            printf("    supmail.exe introuvable ou impossible \xC3\xA0 lancer (erreur %lu) : "
                   "construire d'abord le programme (make).\n", (unsigned long)GetLastError());
        }
    }
    if (hs != INVALID_HANDLE_VALUE)
        CloseHandle(hs);
    if (he != INVALID_HANDLE_VALUE)
        CloseHandle(he);
    if (r.lance) {
        r.sortie = relire(cs);
        r.erreurs = relire(ce);
    }
    for (size_t i = 0; wargs != NULL && i < nb; i++)
        free(wargs[i]);
    free(wargs);
    free(cmd);
    free(programme);
    free(ce);
    free(cs);
    free(d);
    return r;
}

static void liberer_execution(Execution *r)
{
    free(r->sortie);
    free(r->erreurs);
}

#endif

/* Revue : « supmail importer C:\Téléchargements… » tapé dans une console. Dossier source et dossier
 * de données accentués, avec un mot arabe que la page de code ANSI ne sait pas écrire : sans
 * pf_arguments_utf8, argv arrive dans cette page de code et le dossier est introuvable. */
static void test_programme_importer_dossier_accentue(void)
{
#if defined(_WIN32)
    char *base = mt_dossier_temp("programme_accents");
    /* « Téléchargements été ملف » */
    char *source = pf_joindre(base, "T\xC3\xA9l\xC3\xA9" "chargements \xC3\xA9t\xC3\xA9 \xD9\x85\xD9\x84\xD9\x81");
    /* « Données ملف » */
    char *donnees = pf_joindre(base, "Donn\xC3\xA9" "es \xD9\x85\xD9\x84\xD9\x81");
    VERIFIER_EGAL_ENTIER(pf_creer_dossiers(source), SM_OK);
    char *f04 = mt_chemin_fixture("04-pieces-jointes.eml");
    char *dst = pf_joindre(source, "\xC3\x89" "preuve n\xC2\xB0" "1.eml");   /* « Épreuve n°1.eml » */
    VERIFIER_EGAL_ENTIER(pf_copier_fichier(f04, dst), SM_OK);

    const char *args[] = { "--donnees", donnees, "importer", source };
    Execution r = executer(args, sizeof args / sizeof *args);
    VERIFIER(r.lance);
    if (r.lance) {
        if (r.code != 0)
            printf("    sortie : %s\n    erreurs : %s\n", r.sortie ? r.sortie : "?", r.erreurs ? r.erreurs : "?");
        VERIFIER_EGAL_ENTIER(r.code, 0);
        VERIFIER(r.sortie != NULL && strstr(r.sortie, "1 fichier(s) copi\xC3\xA9(s)") != NULL);
        VERIFIER(r.sortie != NULL && strstr(r.sortie, "1 enregistr\xC3\xA9(s)") != NULL);
        /* La sortie d'erreur reçoit aussi le journal (lignes INFO) : seulement pas d'erreur. */
        VERIFIER(r.erreurs != NULL && strstr(r.erreurs, "Erreur") == NULL);
    }
    char *bd = pf_joindre(donnees, "supmail.db");
    VERIFIER(pf_existe(bd));    /* la base est dans le dossier de données accentué */
    VERIFIER(pf_existe(dst));   /* source intacte */
    liberer_execution(&r);
    free(bd);
    free(dst);
    free(f04);
    free(donnees);
    free(source);
    free(base);
#endif
}

void suite_programme(void)
{
    LANCER(test_programme_importer_dossier_accentue);
}
