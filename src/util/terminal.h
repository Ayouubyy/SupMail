/*
 * terminal.h — texte venu d'un e-mail, affiché sans danger dans un terminal.
 *
 * Un objet, un nom de pièce jointe ou un extrait peut contenir des séquences qu'un terminal
 * interprète : ESC [ … (effacer l'écran, changer les couleurs), OSC (titre de la fenêtre, liens),
 * leurs équivalents C1 sur 8 bits, ou des contrôles bidirectionnels qui inversent l'ordre affiché
 * (« devoir<RLO>fdp.exe » s'affiche « devoirexe.pdf »). Avant d'écrire un tel texte, la CLI le
 * fait passer par ici. Chaque caractère dangereux devient un '?' visible :
 *   - les contrôles C0 (U+0000 à U+001F) et DEL (U+007F) ;
 *   - les contrôles C1 (U+0080 à U+009F) ;
 *   - les contrôles bidirectionnels U+202A à U+202E et U+2066 à U+2069 ;
 *   - chaque octet qui ne fait pas partie d'une séquence UTF-8 valide.
 * Exceptions : sur une ligne (options 0), '\t', '\n' et '\r' deviennent une espace (un objet ne peut
 * pas fabriquer une fausse ligne « Statut : ») ; avec TERMINAL_LIGNES (extrait), '\t' et '\n'
 * restent et « \r\n » devient « \n ».
 * La sortie est toujours de l'UTF-8 valide.
 */
#ifndef SUPMAIL_TERMINAL_H
#define SUPMAIL_TERMINAL_H

#include <stddef.h>

#include "util/arene.h"
#include "util/chaine.h"

#define TERMINAL_LIGNES 1u   /* texte sur plusieurs lignes : garde '\n' et '\t' */

/* Ajoute à sortie les n octets de s, nettoyés. SM_OK, SM_ERR_ARGUMENT (sortie NULL, ou s NULL avec
 * n non nul), SM_ERR_MEMOIRE. */
int terminal_nettoyer(Chaine *sortie, const char *s, size_t n, unsigned options);

/* Copie nettoyée de la chaîne s (NULL : "") dans l'arène ; NULL si la mémoire manque. */
char *terminal_texte(Arene *a, const char *s, unsigned options);

#endif
