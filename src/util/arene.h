/*
 * arene.h — allocateur par arène.
 *
 * Une arène réserve la mémoire par gros blocs et la distribue morceau par
 * morceau. On ne libère jamais un morceau seul : arene_liberer() rend tout
 * d'un coup. Chaque e-mail analysé possède sa propre arène, ce qui rend les
 * fuites mémoire quasi impossibles (un seul appel de libération par e-mail).
 */
#ifndef SUPMAIL_ARENE_H
#define SUPMAIL_ARENE_H

#include <stddef.h>

typedef struct Arene Arene;

/* Crée une arène ; taille_bloc = 0 → 65536 octets. NULL si mémoire insuffisante. */
Arene *arene_creer(size_t taille_bloc);

/* Mémoire mise à zéro, alignée sur max_align_t. NULL en cas d'échec. */
void *arene_alloc(Arene *a, size_t taille);

/* Comme arene_alloc(nb * taille) ; NULL si la multiplication déborde. */
void *arene_alloc_tableau(Arene *a, size_t nb, size_t taille);

/* Copie de n octets de s, toujours terminée par un NUL. */
char *arene_strndup(Arene *a, const char *s, size_t n);
char *arene_strdup(Arene *a, const char *s);

/* Libère toute l'arène (accepte NULL). */
void arene_liberer(Arene *a);

#endif
