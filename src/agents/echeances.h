/*
 * echeances.h — type d'un événement et priorité d'une échéance (agent d, cahier des charges §8, F12).
 *
 * Le type vient de mots-clés du titre, sinon de la description (sans accents ni casse, mots
 * entiers). La priorité est une fonction pure du type, du début, de la fin et de l'heure
 * courante : on peut la recalculer à tout moment (chaque jour, ou quand la date change).
 */
#ifndef SUPMAIL_ECHEANCES_H
#define SUPMAIL_ECHEANCES_H

#include <stdint.h>

typedef enum { EVT_EXAMEN, EVT_DEVOIR, EVT_ATELIER, EVT_AUTRE } TypeEvenement;
typedef enum { PRIO_HAUTE, PRIO_NORMALE, PRIO_BASSE } Priorite;

/*
 * Type d'après les mots-clés (sans accents ni casse, mots entiers, pluriel en -s accepté ; des
 * chiffres collés séparent les mots : « DS1 », « TP2 » sont reconnus, « DSP2 » non) :
 *   séance(s) de rattrapage, cours de rattrapage, remise des diplômes,
 *   remise des prix, cérémonie                                                    → EVT_AUTRE
 *   examen, DS, devoir surveillé, contrôle, partiel, rattrapage, exam, midterm    → EVT_EXAMEN
 *   TP, devoir, rendu, remise, compte rendu, date limite, homework, assignment,
 *   deadline, submission                                                          → EVT_DEVOIR
 *   atelier, workshop, formation, séance, training                                → EVT_ATELIER
 *   sinon                                                                         → EVT_AUTRE
 * Dans cet ordre : la première ligne (exclusions) l'emporte sur tout autre mot-clé du même
 * texte, si bien qu'une séance de rattrapage (un cours) est « autre » alors qu'une session ou
 * un examen de rattrapage est un examen. Le titre décide s'il contient un mot-clé ou une
 * exclusion ; sinon la description. titre et description peuvent être NULL.
 */
TypeEvenement evenement_type(const char *titre, const char *description);

/*
 * Priorité d'une échéance qui a lieu de debut à fin (secondes UTC ; fin exclue, comme le DTEND
 * d'un .ics : pour une journée entière, le minuit suivant), vue à l'instant maintenant. Le
 * délai restant va de maintenant à debut ; il est nul pendant l'événement :
 *   examen ou devoir dans 3 jours au plus                     → PRIO_HAUTE
 *   examen dans 14 jours au plus, devoir dans 7 jours au plus → PRIO_NORMALE
 *   atelier ou autre dans 2 jours au plus                     → PRIO_NORMALE
 *   le reste, et tout événement terminé                       → PRIO_BASSE
 * Terminé (décision R7) : maintenant >= fin ; sans durée (fin <= debut : une fin antérieure au
 * début compte comme fin = debut), maintenant > debut. Un examen ou un rendu sur toute une
 * journée reste donc « haute » jusqu'à minuit. Les bornes sont incluses (exactement 3 jours →
 * haute).
 */
Priorite echeance_priorite(TypeEvenement t, int64_t debut, int64_t fin, int64_t maintenant);

/* Noms enregistrés dans la base : "examen", "devoir", "atelier", "autre" ; "haute", "normale",
 * "basse". Une valeur hors de l'énumération donne "autre" / "basse". */
const char *evenement_type_nom(TypeEvenement t);
const char *priorite_nom(Priorite p);

#endif
