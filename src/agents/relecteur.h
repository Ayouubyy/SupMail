/*
 * relecteur.h — agent f : le relecteur (cahier des charges §8 ; plan de la phase 4).
 *
 * Il compare les réponses des agents a (règles), b (catégorie de l'IA) et c (événements) et
 * relance l'agent concerné, deux fois au plus (RELECTEUR_RELANCES_MAX) :
 *   - a et b en désaccord (b a une réponse de l'IA acceptée, a un avis autre qu'INCONNU, et
 *     leurs catégories diffèrent) :
 *       . a n'est pas « très sûre » : b est relu, le désaccord énoncé par SupMail hors des
 *         balises (agent_categorie_relire : « ta réponse précédente était COURS, différente de
 *         l'avis des règles ») ; on s'arrête dès que b rejoint les règles, ou confirme la
 *         réponse qu'il vient de donner (la même demande donnerait la même réponse) ; une
 *         relecture rejetée par le garde-fou laisse la réponse précédente et compte ;
 *       . a est « très sûre » : b n'est pas relu (la règle l'emportera) ; f est seulement
 *         consulté et rend une note pour la justification ;
 *   - un événement de c contredit une date de l'extracteur à règles pour la même phrase (titre
 *     proche, même lieu, ou même type à quelques jours ; autre jour : voir agent_evenements.h,
 *     ResultatEvenements.contradictions) : c est relu, les
 *     dates des règles énoncées (agent_evenements_relire) ; on s'arrête dès qu'il n'y a plus de
 *     contradiction, ou quand les mêmes dates restent contredites (même demande) ; sinon les
 *     règles l'emportent (l'événement contradictoire est déjà écarté).
 * Rien n'est relu pour un e-mail signalé (b ou c suspect, règles SUSPECT), ni sans IA : une
 * demande sans réponse (serveur arrêté, budget de l'e-mail épuisé) arrête les relectures sans
 * compter. Chaque relecture prend sur le budget de l'e-mail (ContexteIa.budget).
 *
 * Note (pour la règle « règle très sûre » de decision.h), seulement en cas de désaccord :
 *   « relecture : l'IA proposait COURS »                (b n'a pas été relu)
 *   « relecture : l'IA maintient COURS »                (b relu, toujours en désaccord)
 *   « relecture : l'IA rejoint les règles (EXAMEN) »    (b relu, désormais d'accord)
 * Rien de l'e-mail n'y figure (des noms de catégorie seulement).
 */
#ifndef SUPMAIL_RELECTEUR_H
#define SUPMAIL_RELECTEUR_H

#include <stdint.h>

#include "agents/agent_categorie.h"
#include "agents/agent_evenements.h"
#include "agents/contexte_ia.h"
#include "agents/regles.h"

#define RELECTEUR_RELANCES_MAX 2
#define RELECTEUR_NOTE_OCTETS  96

typedef struct {
    int       relectures_b;   /* demandes de relecture de b faites (0 à 2) */
    int       relectures_c;   /* demandes de relecture de c faites (0 à 2) */
    int       desaccord;      /* 1 : a et b sont encore en désaccord à la fin */
    Categorie ia_initiale;    /* catégorie de b avant les relectures (INCONNU sans désaccord) */
    char      note[RELECTEUR_NOTE_OCTETS];   /* "" sans désaccord */
} ResultatRelecteur;

/*
 * Relit b et c (voir plus haut). entree : l'e-mail tel que le prompt le montre (comme pour les
 * agents b et c) ; regles et tres_sure : l'agent a ; reception : date de réception (garde-fou de
 * c, de 1 à l'an 9999) ; b et c (NULL : agent non lancé) sont mis à jour en place : la dernière
 * réponse acceptée de b, la fusion de la dernière réponse acceptée de c.
 * SM_OK (*out rempli) ; SM_ERR_ARGUMENT (a, entree, regles ou out NULL, reception hors bornes) ;
 * SM_ERR_MEMOIRE (b et c gardent leur dernier état cohérent).
 */
int relecteur_relire(const ContexteIa *ctx, Arene *a, const PromptEntree *entree,
                     const Classification *regles, int tres_sure, int64_t reception,
                     ResultatCategorie *b, ResultatEvenements *c, ResultatRelecteur *out);

#endif
