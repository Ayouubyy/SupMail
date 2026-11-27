/*
 * parametres.h — valeurs d'en-têtes structurées : « valeur; nom=valeur; … »
 * (Content-Type, Content-Disposition — RFC 2045 et RFC 2231).
 *
 * Exemple : « attachment; filename*=UTF-8''%C3%A9t%C3%A9.pdf »
 *   → valeur principale « attachment », paramètre filename = « été.pdf ».
 */
#ifndef SUPMAIL_PARAMETRES_H
#define SUPMAIL_PARAMETRES_H

#include <stddef.h>

#include "util/arene.h"

#define PARAMETRES_MAX 64   /* paramètres gardés par en-tête (le reste est ignoré) */

typedef struct {
    char *nom;      /* en minuscules, sans suffixe « *N » ni « * » */
    char *valeur;   /* décodée, en UTF-8 */
} Parametre;

typedef struct {
    char      *valeur_principale;   /* en minuscules, sans blancs autour (ex. "multipart/mixed") */
    Parametre *params;
    size_t     nb;
} ValeurStructuree;

/*
 * Analyse valeur. Valeurs simples ou entre guillemets (avec échappements \).
 * Guillemet non fermé : la valeur va jusqu'à la fin. RFC 2231 : « nom*=jeu'langue'%XX »
 * et suites « nom*0 », « nom*1* »… réassemblées dans l'ordre des numéros.
 * Une valeur entre guillemets contenant « =? » passe par le décodage RFC 2047.
 * En cas de doublon, le premier paramètre l'emporte. Renvoie SM_OK ou SM_ERR_MEMOIRE.
 */
int parametres_analyser(Arene *a, const char *valeur, ValeurStructuree *res, unsigned *avert);

/* Valeur du paramètre (nom en minuscules), NULL s'il est absent. */
const char *parametres_trouver(const ValeurStructuree *v, const char *nom);

#endif
