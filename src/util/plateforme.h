/*
 * plateforme.h — tout ce qui dépend du système d'exploitation.
 *
 * Tous les chemins sont en UTF-8. Sous Windows, plateforme_win.c les
 * convertit en UTF-16 et appelle les fonctions « W » de l'API Win32, ce qui
 * fait marcher les noms accentués (« Téléchargements », « été 2026.eml »).
 * Sous Linux, plateforme_posix.c utilise les appels POSIX.
 * Sauf mention contraire, les fonctions renvoient un SmCode.
 */
#ifndef SUPMAIL_PLATEFORME_H
#define SUPMAIL_PLATEFORME_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
    char  **noms;
    size_t  nb;
} ListeFichiers;

/* Fichiers ordinaires de dossier dont le nom finit par suffixe (casse ASCII ignorée).
 * Noms seuls, triés par strcmp. À libérer avec pf_liste_liberer.
 * Dossier absent (ou parent absent) : SM_OK et liste vide, sous Windows comme sous POSIX ;
 * l'appelant qui doit distinguer ce cas teste pf_existe avant. */
int  pf_lister(const char *dossier, const char *suffixe, ListeFichiers *liste);
void pf_liste_liberer(ListeFichiers *liste);

/* Ouvre un fichier (chemin UTF-8) comme fopen. */
FILE *pf_fopen(const char *chemin, const char *mode);

/* Lit tout le fichier dans un tampon malloc (suivi d'un NUL, non compté dans taille).
 * SM_ERR_TAILLE sans rien lire si le fichier dépasse taille_max ; *donnees reste NULL. */
int pf_lire_fichier(const char *chemin, uint64_t taille_max, unsigned char **donnees, size_t *taille);

int pf_taille_fichier(const char *chemin, uint64_t *taille);
int pf_age_fichier(const char *chemin, int64_t *secondes);   /* maintenant − dernière modification */
/* Taille et « marque » de modification (valeur opaque, précise à la microseconde ou mieux,
 * à comparer seulement par égalité) : sert à savoir si un fichier change encore. */
int pf_etat_fichier(const char *chemin, uint64_t *taille, int64_t *marque);
int pf_ecrire_fichier(const char *chemin, const void *donnees, size_t n);   /* crée ou écrase */
int pf_copier_fichier(const char *source, const char *dest);              /* SM_ERR_ES si dest existe */
/* Crée dest (SM_ERR_ES s'il existe déjà) avec les n octets de prefixe, puis tout le contenu de
 * source, lu par morceaux (pas de limite de taille). En cas d'échec, dest est retiré. */
int pf_copier_fichier_prefixe(const char *source, const char *dest, const void *prefixe, size_t n);
/* Vide le tampon de f puis force ses octets sur le disque (Windows : FlushFileBuffers ; POSIX :
 * fsync), avant de retirer une autre copie de ces données. SM_OK, SM_ERR_ARGUMENT, SM_ERR_ES. */
int pf_synchroniser(FILE *f);
/* Force sur le disque les entrées du dossier (un fichier qui vient d'y être créé). POSIX : fsync
 * du dossier ; Windows : NTFS journalise déjà les entrées, on vérifie seulement que c'est un
 * dossier. SM_OK, SM_ERR_ARGUMENT, SM_ERR_ES (absent, pas un dossier). */
int pf_synchroniser_dossier(const char *dossier);
int pf_renommer(const char *ancien, const char *nouveau);   /* atomique sur un même volume ; SM_ERR_ES si nouveau existe */
int pf_supprimer(const char *chemin);                       /* SM_OK si déjà absent */
int pf_creer_dossiers(const char *chemin);                  /* comme mkdir -p */
int pf_existe(const char *chemin);                          /* 1 ou 0 */

/* a + séparateur natif + b (sans doubler le séparateur). malloc ; NULL si mémoire insuffisante. */
char *pf_joindre(const char *a, const char *b);

/* %LOCALAPPDATA%\SupMail, ou $XDG_DATA_HOME/supmail, ou ~/.local/share/supmail. malloc. */
int pf_dossier_donnees_defaut(char **chemin);

/* Valeur de la variable d'environnement nom, en UTF-8 (malloc) ; NULL si elle est absente.
 * Windows : lue avec _wgetenv, car getenv la donnerait dans la page de code ANSI et un chemin
 * accentué (« C:\Données ») ne serait plus de l'UTF-8 valide. */
char *pf_variable_env(const char *nom);

int64_t  pf_maintenant(void);           /* secondes UTC */
void     pf_dormir_ms(unsigned ms);
/* Horloge monotone en microsecondes, d'origine quelconque (QueryPerformanceCounter,
 * CLOCK_MONOTONIC) : seulement pour mesurer une durée (supmail mesurer, evaluer). */
uint64_t pf_horloge_us(void);
/* Pic de mémoire du processus depuis son démarrage, en octets : PeakWorkingSetSize sous Windows,
 * ru_maxrss de getrusage sous POSIX. SM_OK, SM_ERR_ARGUMENT (octets NULL), SM_ERR_ES. */
int      pf_memoire_pic(uint64_t *octets);
uint32_t pf_aleatoire32(void);          /* générateur du système, sinon heure + compteur */
/* n octets du générateur cryptographique du système (BCryptGenRandom, /dev/urandom), sans
 * aucun repli : SM_OK, SM_ERR_ES si le générateur ne répond pas (le contenu de tampon est alors
 * quelconque : à ne pas utiliser), SM_ERR_ARGUMENT si tampon est NULL avec n > 0. Sert aux
 * délimiteurs des prompts de l'IA, qui ne doivent pas être devinables. */
int      pf_aleatoire_octets(void *tampon, size_t n);

/* Socket TCP pas encore connectée (avant connect()) : une connexion refusée doit échouer tout de
 * suite. Windows réémet le SYN et ne signale le refus qu'après environ 2 s : l'option
 * SIO_TCP_INITIAL_RTO (sans réémission du SYN) est posée. POSIX : rien, le refus y est immédiat.
 * SM_OK, ou SM_ERR_ES si l'option n'a pas pu être posée (la connexion marche quand même). */
int pf_socket_refus_rapide(uintptr_t descripteur);

/* Verrou exclusif entre processus, posé sur un fichier. */
typedef struct Verrou Verrou;
int  pf_verrou_prendre(const char *chemin, Verrou **verrou);   /* SM_ERR_VERROU si déjà pris */
void pf_verrou_rendre(Verrou *verrou);                          /* accepte NULL */
/* Remplace le contenu du fichier de verrou par texte : ce que fait celui qui le tient, pour qu'un
 * autre processus qui ne peut pas le prendre sache pourquoi (« surveiller », « importer »). */
int  pf_verrou_ecrire(Verrou *verrou, const char *texte);
/* Lit le fichier de verrou, même tenu par un autre processus (sans le prendre) : au plus
 * taille − 1 octets dans texte, suivis d'un NUL. SM_ERR_ES si le fichier est absent ou illisible,
 * SM_ERR_LIMITE si taille vaut 0. */
int  pf_verrou_lire(const char *chemin, char *texte, size_t taille);

/* Windows : la console affiche l'UTF-8. POSIX : rien. */
void pf_console_utf8(void);

/* Windows : reconstruit argv en UTF-8 depuis la ligne de commande Unicode. POSIX : rien. */
int pf_arguments_utf8(int *argc, char ***argv);

#endif
