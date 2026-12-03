/*
 * entetes.h — lecture d'un bloc d'en-têtes (RFC 5322 §2.2).
 *
 * Un bloc d'en-têtes est une suite de lignes « Nom: valeur », terminée par une
 * ligne vide. La forme obsolète « Nom : valeur » (blancs avant le deux-points,
 * RFC 5322 §4.5) est acceptée (voir entetes_analyser) ; ces blancs ne font pas
 * partie du nom. Une ligne qui commence par une espace ou une tabulation
 * continue le champ précédent (« pliage ») : on la recolle en retirant
 * seulement le retour à la ligne.
 */
#ifndef SUPMAIL_ENTETES_H
#define SUPMAIL_ENTETES_H

#include <stddef.h>

#include "util/arene.h"

#define ENTETES_CHAMPS_MAX 1000
#define ENTETES_LIGNE_MAX  65536

typedef struct {
    char *nom;      /* tel qu'écrit dans l'e-mail */
    char *valeur;   /* dépliée (CR et LF retirés, autres blancs gardés), sans blancs autour, non décodée */
} Entete;

typedef struct {
    Entete *liste;
    size_t  nb;
} BlocEntetes;

/*
 * Lit le bloc d'en-têtes au début de src (n octets).
 * *debut_corps reçoit la position juste après la ligne vide, ou n s'il n'y en a pas.
 *
 * exiger_un_champ = 1 (e-mail entier, ou message transféré) : SM_ERR_FORMAT si la première ligne
 * n'est pas un champ. Forme obsolète acceptée pour tout nom ; une ligne « From  » de format mbox
 * en tout début est ignorée.
 * exiger_un_champ = 0 (partie MIME) : dans ce cas, bloc vide et corps dès le début. Forme
 * obsolète acceptée seulement pour les champs Content-* : « Remarque : la salle change » en tête
 * d'une partie sans en-têtes est du texte, gardé en entier (de même pour « From … »).
 * Après le premier champ, une ligne invalide est ignorée.
 * SM_ERR_LIMITE au-delà de ENTETES_CHAMPS_MAX champs ou d'une valeur dépliée de plus de
 * ENTETES_LIGNE_MAX octets.
 */
int entetes_analyser(Arene *a, const char *src, size_t n, int exiger_un_champ,
                     BlocEntetes *bloc, size_t *debut_corps);

/* Valeur du premier champ de ce nom (casse ignorée), NULL s'il est absent. */
const char *entetes_trouver(const BlocEntetes *b, const char *nom);

/* Valeur du rang-ième champ de ce nom (casse ignorée, rang 0 = le premier, le plus haut), NULL s'il
 * n'y en a pas autant. Sert aux champs répétés (Received, Authentication-Results). */
const char *entetes_trouver_ieme(const BlocEntetes *b, const char *nom, size_t rang);

/* Nombre de champs de ce nom (casse ignorée). */
size_t entetes_compter(const BlocEntetes *b, const char *nom);

#endif
