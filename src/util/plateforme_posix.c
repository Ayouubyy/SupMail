/* plateforme_posix.c — couche plateforme pour Linux et les autres systèmes POSIX. */
#define _DEFAULT_SOURCE             /* flock, strcasecmp */
#define _POSIX_C_SOURCE 200809L

#include "util/plateforme.h"
#include "util/erreurs.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int finit_par(const char *nom, const char *suffixe)
{
    size_t n = strlen(nom), s = strlen(suffixe);
    if (s > n)
        return 0;
    return strcasecmp(nom + n - s, suffixe) == 0;
}

static int comparer_noms(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

int pf_lister(const char *dossier, const char *suffixe, ListeFichiers *liste)
{
    liste->noms = NULL;
    liste->nb = 0;
    DIR *d = opendir(dossier);
    if (d == NULL)
        return errno == ENOENT ? SM_OK : SM_ERR_ES;

    size_t capacite = 0;
    int code = SM_OK;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (!finit_par(e->d_name, suffixe))
            continue;
        char *chemin = pf_joindre(dossier, e->d_name);
        struct stat st;
        int ordinaire = chemin && stat(chemin, &st) == 0 && S_ISREG(st.st_mode);
        free(chemin);
        if (!ordinaire)
            continue;
        if (liste->nb == capacite) {
            size_t nouvelle = capacite == 0 ? 16 : capacite * 2;
            char **p = realloc(liste->noms, nouvelle * sizeof *p);
            if (p == NULL) {
                code = SM_ERR_MEMOIRE;
                break;
            }
            liste->noms = p;
            capacite = nouvelle;
        }
        liste->noms[liste->nb] = strdup(e->d_name);
        if (liste->noms[liste->nb] == NULL) {
            code = SM_ERR_MEMOIRE;
            break;
        }
        liste->nb++;
    }
    closedir(d);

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

FILE *pf_fopen(const char *chemin, const char *mode)
{
    return fopen(chemin, mode);
}

int pf_taille_fichier(const char *chemin, uint64_t *taille)
{
    struct stat st;
    if (stat(chemin, &st) != 0 || !S_ISREG(st.st_mode))
        return SM_ERR_ES;
    *taille = (uint64_t)st.st_size;
    return SM_OK;
}

int pf_age_fichier(const char *chemin, int64_t *secondes)
{
    struct stat st;
    if (stat(chemin, &st) != 0)
        return SM_ERR_ES;
    *secondes = pf_maintenant() - (int64_t)st.st_mtime;
    return SM_OK;
}

int pf_etat_fichier(const char *chemin, uint64_t *taille, int64_t *marque)
{
    struct stat st;
    if (stat(chemin, &st) != 0 || !S_ISREG(st.st_mode))
        return SM_ERR_ES;
    *taille = (uint64_t)st.st_size;
    *marque = (int64_t)st.st_mtim.tv_sec * 1000000000 + st.st_mtim.tv_nsec;
    return SM_OK;
}

int pf_copier_fichier(const char *source, const char *dest)
{
    if (pf_existe(dest))
        return SM_ERR_ES;
    FILE *in = fopen(source, "rb");
    if (in == NULL)
        return SM_ERR_ES;
    /* "wx" : échoue si le fichier existe (C11). */
    FILE *out = fopen(dest, "wbx");
    if (out == NULL) {
        fclose(in);
        return SM_ERR_ES;
    }
    char tampon[65536];
    size_t n;
    int ok = 1;
    while ((n = fread(tampon, 1, sizeof tampon, in)) > 0)
        if (fwrite(tampon, 1, n, out) != n) {
            ok = 0;
            break;
        }
    if (ferror(in))
        ok = 0;
    fclose(in);
    if (fclose(out) != 0)
        ok = 0;
    if (!ok)
        remove(dest);
    return ok ? SM_OK : SM_ERR_ES;
}

/* Dossier qui contient chemin, barre étant son dernier '/' (NULL s'il n'y en a pas). malloc. */
static char *dossier_parent(const char *chemin, const char *barre)
{
    if (barre == NULL)
        return strdup(".");
    size_t n = barre == chemin ? 1 : (size_t)(barre - chemin);   /* « /x » : la racine */
    char *p = malloc(n + 1);
    if (p != NULL) {
        memcpy(p, chemin, n);
        p[n] = '\0';
    }
    return p;
}

/* ancien et nouveau sont-ils la même entrée de dossier (même dossier, même nom), écrite de deux
 * façons (« d/./x » et « d/x », ou via un lien symbolique vers d) ? Dans le doute (mémoire, stat
 * impossible), oui : l'appelant refuse alors. */
static int meme_entree(const char *ancien, const char *nouveau)
{
    const char *barre_a = strrchr(ancien, '/');
    const char *barre_n = strrchr(nouveau, '/');
    if (strcmp(barre_a ? barre_a + 1 : ancien, barre_n ? barre_n + 1 : nouveau) != 0)
        return 0;
    char *pa = dossier_parent(ancien, barre_a);
    char *pn = dossier_parent(nouveau, barre_n);
    struct stat a, n;
    int meme = pa == NULL || pn == NULL || stat(pa, &a) != 0 || stat(pn, &n) != 0
               || (a.st_dev == n.st_dev && a.st_ino == n.st_ino);
    free(pn);
    free(pa);
    return meme;
}

/* ancien et nouveau sont-ils deux noms distincts d'un même fichier ordinaire ? C'est l'état laissé
 * par un arrêt brutal entre le link() et le unlink() de pf_renommer. Un même nom écrit deux fois
 * n'en est pas un, même si le fichier a un autre lien ailleurs : retirer « l'ancien » nom
 * retirerait alors le nouveau. */
static int deux_noms_du_meme_fichier(const char *ancien, const char *nouveau)
{
    struct stat a, n;
    if (strcmp(ancien, nouveau) == 0 || lstat(ancien, &a) != 0 || lstat(nouveau, &n) != 0)
        return 0;
    return S_ISREG(a.st_mode) && a.st_dev == n.st_dev && a.st_ino == n.st_ino && a.st_nlink >= 2
           && !meme_entree(ancien, nouveau);
}

/* rename() écrase la cible : vérifier puis renommer laisserait une fenêtre où un fichier créé
 * entre-temps serait perdu. link() échoue (EEXIST) si la cible existe, quelle qu'elle soit (même
 * un lien symbolique cassé, que stat() ne voit pas) : la vérification et la création du nouveau
 * nom sont donc une seule opération atomique. On retire ensuite l'ancien nom.
 * Arrêt brutal entre les deux : le fichier garde ses deux noms ; au renommage suivant, link()
 * échoue (EEXIST) sur le même fichier, et il ne reste qu'à retirer l'ancien nom. */
int pf_renommer(const char *ancien, const char *nouveau)
{
    if (link(ancien, nouveau) == 0) {
        if (unlink(ancien) == 0)
            return SM_OK;
        unlink(nouveau);   /* l'ancien nom n'a pas pu être retiré : on revient à l'état de départ */
        return SM_ERR_ES;
    }
    if (errno == EEXIST) {
        if (deux_noms_du_meme_fichier(ancien, nouveau))
            return unlink(ancien) == 0 ? SM_OK : SM_ERR_ES;
        return SM_ERR_ES;   /* un autre fichier porte déjà ce nom : refus */
    }
    /* Système de fichiers sans liens physiques (FAT, certains montages réseau) : on se contente de
     * l'ancienne méthode, non atomique. Toute autre erreur est un refus. */
    if (errno != EPERM && errno != ENOTSUP && errno != EOPNOTSUPP && errno != ENOSYS)
        return SM_ERR_ES;
    struct stat st;
    if (lstat(nouveau, &st) == 0 || errno != ENOENT)
        return SM_ERR_ES;
    return rename(ancien, nouveau) == 0 ? SM_OK : SM_ERR_ES;
}

int pf_synchroniser(FILE *f)
{
    if (f == NULL)
        return SM_ERR_ARGUMENT;
    if (fflush(f) != 0)
        return SM_ERR_ES;
    return fsync(fileno(f)) == 0 ? SM_OK : SM_ERR_ES;
}

int pf_synchroniser_dossier(const char *dossier)
{
    if (dossier == NULL)
        return SM_ERR_ARGUMENT;
    int fd = open(dossier, O_RDONLY | O_DIRECTORY);
    if (fd < 0)
        return SM_ERR_ES;
    /* Certains systèmes de fichiers refusent fsync sur un dossier (EINVAL) : rien de plus à faire. */
    int ok = fsync(fd) == 0 || errno == EINVAL;
    close(fd);
    return ok ? SM_OK : SM_ERR_ES;
}

int pf_supprimer(const char *chemin)
{
    if (unlink(chemin) == 0 || errno == ENOENT)
        return SM_OK;
    return SM_ERR_ES;
}

int pf_existe(const char *chemin)
{
    struct stat st;
    return stat(chemin, &st) == 0;
}

int pf_creer_dossiers(const char *chemin)
{
    char *copie = strdup(chemin);
    if (copie == NULL)
        return SM_ERR_MEMOIRE;
    int code = SM_OK;
    size_t n = strlen(copie);
    for (size_t i = 1; i <= n && code == SM_OK; i++) {
        if (i < n && copie[i] != '/')
            continue;
        char sauve = copie[i];
        copie[i] = '\0';
        if (mkdir(copie, 0755) != 0 && errno != EEXIST)
            code = SM_ERR_ES;
        copie[i] = sauve;
    }
    free(copie);
    return code;
}

int pf_dossier_donnees_defaut(char **chemin)
{
    *chemin = NULL;
    const char *xdg = getenv("XDG_DATA_HOME");
    if (xdg != NULL && xdg[0] != '\0') {
        *chemin = pf_joindre(xdg, "supmail");
        return *chemin ? SM_OK : SM_ERR_MEMOIRE;
    }
    const char *home = getenv("HOME");
    if (home == NULL || home[0] == '\0')
        return SM_ERR_INTROUVABLE;
    *chemin = pf_joindre(home, ".local/share/supmail");
    return *chemin ? SM_OK : SM_ERR_MEMOIRE;
}

char *pf_variable_env(const char *nom)
{
    const char *v = getenv(nom);
    return v != NULL ? strdup(v) : NULL;
}

void pf_dormir_ms(unsigned ms)
{
    struct timespec t = { (time_t)(ms / 1000), (long)(ms % 1000) * 1000000L };
    while (nanosleep(&t, &t) != 0 && errno == EINTR) {
    }
}

uint64_t pf_horloge_us(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0)
        return (uint64_t)pf_maintenant() * 1000000u;
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

int pf_memoire_pic(uint64_t *octets)
{
    if (octets == NULL)
        return SM_ERR_ARGUMENT;
    struct rusage u;
    if (getrusage(RUSAGE_SELF, &u) != 0 || u.ru_maxrss < 0)
        return SM_ERR_ES;
#ifdef __APPLE__
    *octets = (uint64_t)u.ru_maxrss;            /* macOS : déjà en octets */
#else
    *octets = (uint64_t)u.ru_maxrss * 1024u;    /* Linux et BSD : en Kio */
#endif
    return SM_OK;
}

uint32_t pf_aleatoire32(void)
{
    static uint32_t compteur = 0;
    uint32_t r = 0;
    FILE *f = fopen("/dev/urandom", "rb");
    if (f != NULL) {
        size_t n = fread(&r, sizeof r, 1, f);
        fclose(f);
        if (n == 1)
            return r;
    }
    return (uint32_t)pf_maintenant() ^ (uint32_t)getpid() ^ (++compteur * 2654435761u);
}

int pf_socket_refus_rapide(uintptr_t descripteur)
{
    (void)descripteur;         /* le refus d'une connexion est déjà immédiat */
    return SM_OK;
}

int pf_aleatoire_octets(void *tampon, size_t n)
{
    if (n == 0)
        return SM_OK;
    if (tampon == NULL)
        return SM_ERR_ARGUMENT;
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return SM_ERR_ES;
    unsigned char *p = tampon;
    while (n > 0) {   /* une lecture peut rendre moins que demandé, ou être interrompue */
        size_t morceau = n > 65536 ? 65536 : n;
        ssize_t lu = read(fd, p, morceau);
        if (lu < 0 && errno == EINTR)
            continue;
        if (lu <= 0) {
            close(fd);
            return SM_ERR_ES;
        }
        p += (size_t)lu;
        n -= (size_t)lu;
    }
    close(fd);
    return SM_OK;
}

struct Verrou {
    int fd;
};

int pf_verrou_prendre(const char *chemin, Verrou **verrou)
{
    *verrou = NULL;
    int fd = open(chemin, O_RDWR | O_CREAT, 0644);
    if (fd < 0)
        return SM_ERR_ES;
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        int erreur = errno;
        close(fd);
        return erreur == EWOULDBLOCK ? SM_ERR_VERROU : SM_ERR_ES;
    }
    Verrou *v = malloc(sizeof *v);
    if (v == NULL) {
        close(fd);
        return SM_ERR_MEMOIRE;
    }
    v->fd = fd;
    *verrou = v;
    return SM_OK;
}

void pf_verrou_rendre(Verrou *verrou)
{
    if (verrou == NULL)
        return;
    flock(verrou->fd, LOCK_UN);
    close(verrou->fd);
    free(verrou);
}

int pf_verrou_ecrire(Verrou *verrou, const char *texte)
{
    size_t n = strlen(texte);
    if (ftruncate(verrou->fd, 0) != 0)
        return SM_ERR_ES;
    for (size_t fait = 0; fait < n;) {
        ssize_t r = pwrite(verrou->fd, texte + fait, n - fait, (off_t)fait);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return SM_ERR_ES;
        fait += (size_t)r;
    }
    return SM_OK;
}

int pf_verrou_lire(const char *chemin, char *texte, size_t taille)
{
    if (taille == 0)
        return SM_ERR_LIMITE;
    texte[0] = '\0';
    int fd = open(chemin, O_RDONLY);   /* flock est consultatif : la lecture reste possible */
    if (fd < 0)
        return SM_ERR_ES;
    size_t max = taille - 1 > 4096 ? 4096 : taille - 1;   /* un verrou ne contient qu'un mot */
    size_t total = 0;
    int code = SM_OK;
    while (total < max) {
        ssize_t r = read(fd, texte + total, max - total);
        if (r < 0 && errno == EINTR)
            continue;
        if (r < 0) {
            code = SM_ERR_ES;
            total = 0;
            break;
        }
        if (r == 0)
            break;
        total += (size_t)r;
    }
    close(fd);
    texte[total] = '\0';
    return code;
}

void pf_console_utf8(void)
{
}

int pf_arguments_utf8(int *argc, char ***argv)
{
    (void)argc;
    (void)argv;
    return SM_OK;
}
