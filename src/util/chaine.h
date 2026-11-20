/*
 * chaine.h — tampon d'octets extensible.
 *
 * donnees est toujours suivi d'un octet NUL (donnees[taille] == '\0'), on
 * peut donc l'utiliser directement comme chaîne C. Après un échec
 * d'allocation, echec vaut 1 et les ajouts suivants ne font plus rien :
 * on peut enchaîner les ajouts et ne tester echec qu'à la fin.
 */
#ifndef SUPMAIL_CHAINE_H
#define SUPMAIL_CHAINE_H

#include <stddef.h>

#include "util/arene.h"

typedef struct {
    char  *donnees;
    size_t taille;
    size_t capacite;
    int    echec;
} Chaine;

void  chaine_init(Chaine *c);
int   chaine_ajouter(Chaine *c, const void *octets, size_t n);  /* SM_OK | SM_ERR_MEMOIRE */
int   chaine_ajouter_texte(Chaine *c, const char *s);
int   chaine_ajouter_octet(Chaine *c, unsigned char o);
int   chaine_printf(Chaine *c, const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;
char *chaine_vers_arene(const Chaine *c, Arene *a);   /* copie terminée par NUL */
void  chaine_vider(Chaine *c);                        /* taille = 0, garde la capacité */
void  chaine_liberer(Chaine *c);

#endif
