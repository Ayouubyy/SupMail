/*
 * faux_llama.h — faux llama-server pour les tests du client d'IA (et des agents qui l'utilisent).
 *
 * Il écoute sur 127.0.0.1, sur un port libre, dans une boucle d'événements mongoose donnée :
 * celle du client testé. Chaque appel du client fait tourner cette boucle, donc le faux
 * serveur répond pendant l'appel, sans autre fil d'exécution.
 *
 *   GET  /health               réglé par faux_llama_sante (200 {"status":"ok"} au départ),
 *                              retardé par faux_llama_retard_sante ;
 *   POST /v1/chat/completions  les réponses programmées, dans l'ordre, puis la réponse par
 *                              défaut (200, contenu « {} ») ; le corps et le Content-Type de
 *                              la dernière requête sont gardés ;
 *   autre chose                404.
 */
#ifndef FAUX_LLAMA_H
#define FAUX_LLAMA_H

#include <stddef.h>

#include "util/chaine.h"

#define FAUX_LLAMA_FILE 16   /* réponses programmées en attente, au plus */

typedef enum {
    FAUX_REPONDRE = 0,   /* statut et corps, avec Content-Length et « Connection: close » */
    FAUX_MUET,           /* lit la requête et ne répond jamais (la connexion reste ouverte) */
    FAUX_BRUT,           /* envoie les octets tels quels (ligne d'état et en-têtes compris),
                            puis ferme la connexion */
    FAUX_FERMER,         /* ferme la connexion sans rien envoyer */
    FAUX_BRUT_OUVERT     /* envoie les octets tels quels, puis garde la connexion ouverte sans
                            plus rien envoyer (réponse qui ne finit jamais) */
} FauxAction;

typedef struct FauxLlama FauxLlama;

struct mg_mgr;

/* Démarre l'écoute dans boucle. SM_OK, SM_ERR_ARGUMENT, SM_ERR_MEMOIRE ou SM_ERR_ES. */
int  faux_llama_demarrer(FauxLlama **f, struct mg_mgr *boucle);

/* Ferme l'écoute et les connexions acceptées, fait tourner la boucle une fois (0 ms) pour
 * fermer les sockets (le port refuse alors les connexions), puis libère. Accepte NULL. */
void faux_llama_arreter(FauxLlama *f);

int         faux_llama_port(const FauxLlama *f);
const char *faux_llama_url(const FauxLlama *f);    /* « http://127.0.0.1:<port> » */

/* Réponse de /health. corps NULL : {"status":"ok"} pour 200, sinon une erreur JSON comme
 * celle de llama-server ({"error":{"code":503,"message":"Loading model",…}}). Pour FAUX_BRUT,
 * corps est envoyé tel quel. */
void faux_llama_sante(FauxLlama *f, FauxAction action, int statut, const char *corps);

/* Retard de la réponse de /health (0 au départ) : elle part au premier tour de boucle qui suit
 * retard_ms après la requête (serveur lent). La requête est comptée dès son arrivée. */
void faux_llama_retard_sante(FauxLlama *f, unsigned retard_ms);

/* Ajoute une réponse de /v1/chat/completions à la file (copiée ; n octets de corps).
 * SM_OK, SM_ERR_LIMITE (file pleine), SM_ERR_MEMOIRE, SM_ERR_ARGUMENT. */
int faux_llama_programmer(FauxLlama *f, FauxAction action, int statut, const char *corps, size_t n);

/* Ajoute une réponse 200 dont choices[0].message.content vaut contenu. */
int faux_llama_programmer_contenu(FauxLlama *f, const char *contenu);

/* Enveloppe JSON d'une réponse de /v1/chat/completions de llama-server, avec ce contenu
 * (ajoutée à sortie). SM_OK ou SM_ERR_MEMOIRE. */
int faux_llama_enveloppe(const char *contenu, Chaine *sortie);

int         faux_llama_nb_sante(const FauxLlama *f);         /* requêtes /health reçues */
int         faux_llama_nb_completions(const FauxLlama *f);   /* requêtes de complétion reçues */
const char *faux_llama_derniere_requete(const FauxLlama *f); /* corps de la dernière, "" sinon */
const char *faux_llama_dernier_type(const FauxLlama *f);     /* son Content-Type, "" sinon */

/* Réponse aux complétions quand la file est vide (au lieu de « {} ») : repondeur(contexte, corps
 * de la requête) rend le contenu (valable jusqu'à son retour suivant ; NULL : « {} »). Pour les
 * jeux de plusieurs dizaines d'e-mails, que la file de FAUX_LLAMA_FILE réponses ne couvre pas.
 * repondeur NULL : la réponse par défaut. */
typedef const char *(*FauxRepondeur)(void *contexte, const char *requete);
void faux_llama_repondeur(FauxLlama *f, FauxRepondeur repondeur, void *contexte);

#endif
