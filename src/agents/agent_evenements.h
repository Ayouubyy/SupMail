/*
 * agent_evenements.h — agent c : les événements écrits dans le texte d'un e-mail (cahier des
 * charges F11, §8, §7.6 ; plan de la phase 4).
 *
 * 0. E-mail signalé (suspect : couches de sécurité, ou quarantaine de la sentinelle) : aucun
 *    événement, ni de l'IA (jamais appelée, F8) ni des règles (le texte peut être celui d'un
 *    attaquant : « réglez les frais avant le 5 décembre ») ; nb = nb_regles = 0, suspect = 1.
 *    Si l'utilisateur libère ensuite l'e-mail, l'orchestrateur rappelle l'agent avec suspect = 0.
 * 1. L'extracteur à règles (dates_texte.h) lit les dates du texte nettoyé et masqué, à partir de
 *    la date d'envoi (« demain », « mardi prochain ») ; une date d'envoi absente, ou à plus d'un
 *    an de la réception (choisie par l'expéditeur), est remplacée par la date de réception. Une
 *    date trouvée à plus de GARDE_ECART_MAX de la réception est écartée (§7.6, comme pour l'IA).
 * 2. Quand l'IA est là, elle complète ce
 *    résultat : demande gardée (contexte_ia.h, garde_fou_evenements avec la date de réception),
 *    puis fusion :
 *      - un événement de l'IA au même début qu'une date des règles (ou le même jour, l'un des
 *        deux sans heure) la complète : titre et lieu qui manquent, fin, heure quand les règles
 *        n'en ont pas, type quand les règles ne donnent que « autre ». Pour toute la réponse,
 *        du plus sûr au moins sûr : même début et titre proche (voir plus bas), même jour et
 *        titre proche, même début, puis même jour vers une date que l'IA n'a pas encore
 *        complétée (deux dates des règles le même jour, l'une sans heure, gardent chacune
 *        ce qui est à elles) ;
 *      - un événement de l'IA qui contredit une date des règles pour la même phrase (autre jour)
 *        est écarté et compté dans contradictions : l'agent f peut redemander
 *        (agent_evenements_relire) ; sinon les règles l'emportent. Même phrase : titre proche
 *        du titre écrit par les règles (accents, casse, ponctuation et mots vides ignorés ;
 *        plus de la moitié des mots du plus court titre dans l'autre), même lieu, ou même type
 *        (pas « autre ») à trois jours au plus d'une date des règles que l'IA n'a pas rendue ;
 *      - un autre événement de l'IA est ajouté (les règles ne l'avaient pas vu).
 *    Une réponse rejetée deux fois : le résultat des règles reste, statut a_verifier, alerte
 *    ia_rejet (moyenne, motif seul) comme pour l'agent b.
 * 3. Sans IA (désactivée, arrêtée, lente, budget épuisé), le résultat des règles reste : c'est
 *    un bonus sur le cahier des charges, qui ne promet que les .ics sans IA.
 * Un titre vide prend l'objet (masqué) de l'e-mail. La priorité (agent d) se calcule ensuite
 * avec echeance_priorite. Rien n'est journalisé.
 */
#ifndef SUPMAIL_AGENT_EVENEMENTS_H
#define SUPMAIL_AGENT_EVENEMENTS_H

#include <stddef.h>
#include <stdint.h>

#include "agents/contexte_ia.h"
#include "agents/dates_texte.h"
#include "agents/echeances.h"
#include "agents/garde_fou.h"
#include "security/rapport.h"
#include "util/arene.h"

#define AGENT_EVENEMENTS_MAX        20   /* événements rendus pour un e-mail */
#define AGENT_EVENEMENTS_REGLES_MAX 16   /* dates lues par l'extracteur à règles */

typedef struct {
    char          titre[GARDE_TITRE_POINTS * 4 + 1];   /* UTF-8, une ligne, jamais vide si
                                                          l'objet ne l'est pas */
    char          lieu[GARDE_LIEU_POINTS * 4 + 1];     /* UTF-8, vide si aucun */
    int64_t       debut;       /* secondes UTC ; minuit à Tunis pour une journée entière */
    int64_t       fin;         /* secondes UTC, fin exclue ; 0 si le texte n'en donne pas */
    int           journee;     /* 1 : sans heure */
    TypeEvenement type;
    int           par_regles;  /* 1 : trouvé par l'extracteur à règles */
    int           par_ia;      /* 1 : trouvé ou complété par l'IA */
    int           reportee;    /* 1 : ancienne date d'un report (DateTexte.reportee) : enregistrée
                                  annulée */
} EvenementTexte;

typedef struct {
    EvenementTexte evenements[AGENT_EVENEMENTS_MAX];   /* règles d'abord (ordre du texte) */
    size_t         nb;
    DateTexte      regles[AGENT_EVENEMENTS_REGLES_MAX]; /* dates des règles gardées (fusion) */
    size_t         nb_regles;
    unsigned char  contredite[AGENT_EVENEMENTS_REGLES_MAX]; /* 1 : une date de l'IA la contredit */
    size_t         contradictions;   /* événements de l'IA écartés (même phrase, autre date) */
    int            ia_utilisee;      /* 1 : une réponse de l'IA acceptée a été fusionnée */
    int            a_verifier;       /* 1 : réponses rejetées par le garde-fou (ia_rejet) */
    int            suspect;          /* 1 : e-mail signalé : ni IA, ni événement (nb = 0) */
    DemandeIa      demande;          /* dernière demande à l'IA */
} ResultatEvenements;

/*
 * Agent c. entree : l'e-mail tel que le prompt le montre (objet et texte nettoyés et masqués,
 * date d'envoi) ; ses champs de relecture sont ignorés. reception : date de réception (secondes
 * UTC, de 1 à la fin de l'an 9999), référence du garde-fou. alertes peut être NULL.
 * SM_OK (*out rempli, voir plus haut) ; SM_ERR_ARGUMENT (a, entree ou out NULL, reception hors
 * bornes) ; SM_ERR_MEMOIRE (*out garde le résultat des règles, sans IA).
 */
int agent_evenements(const ContexteIa *ctx, Arene *a, const PromptEntree *entree, int64_t reception,
                     int suspect, ListeAlertes *alertes, ResultatEvenements *out);

/*
 * Relecture demandée par l'agent f quand io->contradictions > 0 : une seule demande, qui énonce
 * les dates des règles contredites ; une réponse acceptée remplace la part de l'IA dans io (même
 * fusion), une réponse rejetée ou absente laisse io tel quel. demande reçoit le détail.
 * SM_OK ; SM_ERR_ARGUMENT (dont io->nb_regles ou un début des dates des règles hors bornes) ;
 * SM_ERR_MEMOIRE (io tel quel).
 */
int agent_evenements_relire(const ContexteIa *ctx, Arene *a, const PromptEntree *entree,
                            int64_t reception, ResultatEvenements *io, DemandeIa *demande);

#endif
