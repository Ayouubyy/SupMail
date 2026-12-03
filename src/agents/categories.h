/*
 * categories.h — les catégories d'e-mails (cahier des charges F5, §9).
 *
 * Dix catégories, plus INCONNU quand aucune règle ne s'est déclenchée. En base, une catégorie est
 * enregistrée sous son nom ASCII (« EVENEMENT ») ; l'interface et le terminal affichent son
 * libellé accentué (« ÉVÉNEMENT »).
 */
#ifndef SUPMAIL_CATEGORIES_H
#define SUPMAIL_CATEGORIES_H

typedef enum {
    CAT_COURS,
    CAT_DEVOIR,
    CAT_EXAMEN,
    CAT_ADMINISTRATION,
    CAT_CLUB,
    CAT_EVENEMENT,
    CAT_OPPORTUNITE,
    CAT_PERSONNEL,
    CAT_PUBLICITE,
    CAT_SUSPECT,
    CAT_INCONNU
} Categorie;

#define CAT_NB 11   /* nombre de valeurs, INCONNU compris */

/* 1 si c est une valeur de Categorie (0 ≤ c < CAT_NB), 0 sinon (valeur lue d'une base abîmée…). */
int categorie_valide(int c);

/* Nom ASCII enregistré en base : "COURS", "EVENEMENT"… ; "INCONNU" pour une valeur invalide. */
const char *categorie_nom(Categorie c);

/* Libellé affiché, en UTF-8 : "COURS", "ÉVÉNEMENT", "OPPORTUNITÉ", "PUBLICITÉ"… ;
 * "INCONNU" pour une valeur invalide. */
const char *categorie_libelle(Categorie c);

/* Retrouve une catégorie d'après son nom ASCII (casse ignorée) ou son libellé exact.
 * SM_OK, ou SM_ERR_ARGUMENT si nom est NULL ou ne désigne aucune catégorie (*c inchangé). */
int categorie_depuis_nom(const char *nom, Categorie *c);

#endif
