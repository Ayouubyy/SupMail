/*
 * masquage.h — masquage des données personnelles (cahier des charges §7.5).
 *
 * Remplace, dans un texte déjà nettoyé par le pare-feu d'extraction, les numéros de
 * téléphone, CIN, numéros d'inscription et adresses e-mail par des jetons :
 * [TEL_1], [CIN_1], [INSCRIPTION_1], [EMAIL_1]. Une même valeur reçoit toujours le même
 * jeton (« +216 22 345 678 » et « 22345678 » → le même [TEL_n] ; adresses comparées sans
 * casse), numéroté dans l'ordre d'apparition, type par type.
 *
 * Règles :
 *   - adresse e-mail : partie locale [A-Za-z0-9._%+-], @, domaine d'au moins deux
 *     étiquettes dont la dernière a au moins deux caractères ;
 *   - après un mot-clé (CIN, carte d'identité… ; matricule, n° d'inscription, numéro
 *     étudiant… ; tél, téléphone, portable, GSM, fax…) suivi seulement de séparateurs
 *     ou de petits mots (« : », « n° », « est »…), la valeur qui suit prend le type du
 *     mot-clé : 8 chiffres pour CIN et téléphone, un code d'au moins 3 chiffres (lettres,
 *     « - » et « / » permis, mais pas une date) pour l'inscription ;
 *   - sans mot-clé : +216 / 00216 suivi de 8 chiffres, un autre numéro international
 *     (+ puis 8 à 15 chiffres), ou 8 chiffres écrits 12345678, 12 345 678, 12 34 56 78
 *     ou 12 345678 (séparateurs espace, point ou tiret) : téléphone, sauf s'ils
 *     commencent par 0 ou 1 (CIN). Les dates (15/11/2026, 15.11.2026, 2026-11-15), les
 *     années (2024-2025), les heures et les salles (B12) ne sont jamais masquées.
 *
 * Au-delà de MASQUAGE_VALEURS_MAX valeurs distinctes par contexte, les nouvelles valeurs
 * restent masquées mais par un jeton sans numéro ([TEL]) ; masquage_signaler le dit.
 */
#ifndef SUPMAIL_MASQUAGE_H
#define SUPMAIL_MASQUAGE_H

#include <stddef.h>

#include "security/rapport.h"
#include "util/arene.h"

#define MASQUAGE_VALEURS_MAX 1000

/* Contexte de masquage d'un e-mail : la numérotation est partagée par tous les textes
 * masqués avec lui (objet, corps, noms de pièces jointes). Vit dans l'arène. */
typedef struct Masquage Masquage;

/* NULL si mémoire insuffisante. */
Masquage *masquage_creer(Arene *a);

/* Copie masquée de texte (UTF-8), dans l'arène du contexte ; texte NULL → "".
 * NULL si mémoire insuffisante. */
char *masquage_appliquer(Masquage *m, const char *texte);

/* Extrait enregistré et montré à l'IA (§7.3, §7.5, §9) : texte masqué avec le contexte m,
 * puis coupé à nb_points_max caractères (dans cet ordre : un numéro coupé ne serait plus
 * reconnu). Un jeton que la coupe tranche est retiré en entier ; blancs de fin retirés.
 * texte (UTF-8 valide, en pratique TexteNettoye.texte) NULL → "". NULL si mémoire
 * insuffisante. */
char *masquage_extrait(Masquage *m, const char *texte, size_t nb_points_max);

/* Nombre de valeurs distinctes masquées avec un jeton numéroté. */
size_t masquage_nb_jetons(const Masquage *m);

/* Ajoute une alerte (couche "masquage", règle "jetons_limite", basse) si des valeurs ont
 * dû recevoir un jeton sans numéro. Le détail ne contient que des nombres. SM_OK ou
 * SM_ERR_MEMOIRE. */
int masquage_signaler(const Masquage *m, ListeAlertes *alertes);

/* Raccourci : masque un seul texte avec un contexte neuf. *nb_jetons (si non NULL) reçoit
 * le nombre de valeurs distinctes masquées. NULL si mémoire insuffisante. */
char *masquer(Arene *a, const char *texte, size_t *nb_jetons);

#endif
