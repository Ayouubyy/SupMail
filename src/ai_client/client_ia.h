/*
 * client_ia.h — client HTTP du serveur d'IA local llama-server (cahier des charges §8), avec
 * le client HTTP de mongoose (pas libcurl : décision 2 de la feuille de route).
 *
 * Deux appels seulement :
 *   - GET /health : 200 → serveur disponible ;
 *   - POST /v1/chat/completions avec
 *       {"messages":[{"role":"system",…},{"role":"user",…}],"temperature":0,"max_tokens":N,
 *        "cache_prompt":true,"response_format":{"type":"json_object","schema":<schéma>}}
 *     dont la réponse est choices[0].message.content ; N vaut CLIENT_IA_MAX_TOKENS, ou le
 *     max_tokens de l'agent avec client_ia_completer_limite.
 *
 * Règles :
 *   - adresse de bouclage seulement (127.0.0.0/8 ou « localhost ») : aucune donnée ne quitte la
 *     machine, et pas de résolution DNS ;
 *   - chaque appel a une limite de temps dure, connexion comprise : CLIENT_IA_DELAI_DEFAUT, ou
 *     la valeur donnée à client_ia_creer. Pour client_ia_completer, elle couvre l'appel entier,
 *     vérification /health qui le précède comprise : la complétion n'a que le temps restant, et
 *     elle n'est pas envoyée s'il reste moins du quart de la limite (IA_CAUSE_DELAI) ;
 *   - au plus CLIENT_IA_MAX_ENTETES octets d'en-têtes et CLIENT_IA_MAX_REPONSE octets de corps,
 *     comptés tels qu'ils arrivent (Content-Length annoncé, ou octets reçus) : au-delà, la
 *     connexion est coupée sans tout lire ;
 *   - disponibilité : /health est interrogé au plus toutes les CLIENT_IA_REVERIFICATION ms ;
 *     200 → disponible, toute autre issue → indisponible. Pendant une complétion, une connexion
 *     refusée ou coupée, un dépassement de délai (ou une complétion pas envoyée faute de temps)
 *     ou un statut 503 (modèle en cours de chargement) marquent le serveur indisponible, toute
 *     autre réponse complète le marque disponible (et vaut vérification) ; une réponse trop
 *     grosse ou illisible ne change rien.
 *     Tant qu'il est marqué indisponible, client_ia_completer n'envoie rien (mode sans IA) ;
 *   - une connexion par appel (« Connection: close »).
 *
 * Un seul fil d'exécution : l'appel fait tourner la boucle d'événements mongoose jusqu'à la
 * réponse ou jusqu'à la limite de temps. Avec la boucle du tableau de bord (serveur_boucle),
 * le navigateur reste servi pendant l'attente. Ne jamais appeler ces fonctions depuis un
 * gestionnaire d'événements mongoose de la même boucle (la boucle n'est pas réentrante).
 *
 * Rien n'est écrit dans le journal : ni le prompt ni la réponse (données personnelles).
 */
#ifndef SUPMAIL_CLIENT_IA_H
#define SUPMAIL_CLIENT_IA_H

#include <stddef.h>
#include <stdint.h>

#include "util/chaine.h"

#define CLIENT_IA_URL_DEFAUT       "http://127.0.0.1:8081"
#define CLIENT_IA_DELAI_DEFAUT     10000    /* millisecondes, limite dure par appel (§8) */
#define CLIENT_IA_REVERIFICATION   60000    /* millisecondes entre deux GET /health */
#define CLIENT_IA_MAX_REPONSE      65536    /* octets de corps de réponse */
#define CLIENT_IA_MAX_ENTETES      16384    /* octets d'en-têtes de réponse, ligne d'état comprise */
#define CLIENT_IA_MAX_REQUETE      65536    /* octets de corps JSON envoyé */
#define CLIENT_IA_MAX_TOKENS       300      /* max_tokens par défaut */
#define CLIENT_IA_MAX_TOKENS_MAX   4096     /* au plus : le contexte de llama-server (-c 4096) */

/* Cause du dernier échec (client_ia_cause). Les textes de client_ia_cause_texte ne contiennent
 * aucune donnée personnelle et peuvent aller dans le journal. */
typedef enum {
    IA_CAUSE_AUCUNE = 0,     /* dernier appel réussi (ou aucun appel) */
    IA_CAUSE_CONNEXION,      /* connexion refusée, erreur de socket, fermée sans réponse complète */
    IA_CAUSE_DELAI,          /* limite de temps dépassée */
    IA_CAUSE_HTTP,           /* statut HTTP autre que 200 (voir client_ia_statut_http) */
    IA_CAUSE_TROP_GROS,      /* réponse plus grosse que CLIENT_IA_MAX_REPONSE */
    IA_CAUSE_ENVELOPPE,      /* HTTP illisible, en-têtes trop gros, JSON invalide, ou pas de
                                choices[0].message.content texte en UTF-8 valide */
    IA_CAUSE_INDISPONIBLE,   /* serveur marqué indisponible : rien n'a été envoyé */
    IA_CAUSE_MEMOIRE         /* allocation impossible */
} IaCause;

typedef struct ClientIa ClientIa;

/* Crée un client.
 *   url       NULL → CLIENT_IA_URL_DEFAUT. Forme admise : « http://HÔTE[:PORT][/] », HÔTE étant
 *             une adresse IPv4 127.x.y.z (quatre nombres décimaux) ou « localhost » (casse
 *             ignorée), PORT de 1 à 65535 (80 s'il manque). Tout le reste (https, autre hôte,
 *             IPv6, chemin, identifiants, requête) → SM_ERR_ARGUMENT ;
 *   boucle    boucle d'événements mongoose à partager (celle du tableau de bord, ou celle d'un
 *             test), qui doit durer plus longtemps que le client ; NULL → le client a la sienne
 *             (client_ia_boucle) ;
 *   delai_ms  limite dure de chaque appel ; 0 ou moins → CLIENT_IA_DELAI_DEFAUT.
 * SM_OK, SM_ERR_ARGUMENT ou SM_ERR_MEMOIRE ; en cas d'échec, *c vaut NULL. */
struct mg_mgr;
int client_ia_creer(ClientIa **c, const char *url, struct mg_mgr *boucle, int delai_ms);

/* Libère le client (et sa boucle s'il en a une à lui) ; accepte NULL. */
void client_ia_liberer(ClientIa *c);

/* GET /health tout de suite : 1 si le serveur répond 200, 0 sinon (NULL compris). Met à jour
 * l'état de disponibilité et la date de la dernière vérification. */
int client_ia_verifier(ClientIa *c);

/* Disponibilité, sans interroger /health plus d'une fois par CLIENT_IA_REVERIFICATION ms :
 * l'état connu est rendu tel quel s'il date de moins longtemps. 1 ou 0 (NULL compris). */
int client_ia_disponible(ClientIa *c);

/*
 * POST /v1/chat/completions. contenu est vidé, puis reçoit choices[0].message.content (UTF-8
 * valide, terminé par NUL) en cas de succès.
 *   systeme, utilisateur  messages system et user, UTF-8 valide ;
 *   schema_json           schéma JSON (texte) passé dans response_format, ou NULL (objet JSON
 *                         sans schéma).
 * Jetons de contrôle : toute suite « <| » de systeme et utilisateur part coupée par U+2060
 * (WORD JOINER) : « <|im_end|> » devient « < », U+2060, « |im_end|> ». Un texte ne peut donc
 * pas écrire les jetons de contrôle du modèle (Qwen2.5 / ChatML, Llama 3, Phi-3 : tous en
 * « <|…|> »), que llama-server reconnaît dans le prompt rendu, par-dessus les délimiteurs
 * <email_…> (dont la neutralisation reste à l'appelant). CLIENT_IA_MAX_REQUETE compte le texte
 * ainsi neutralisé.
 * Commence par client_ia_disponible : si le serveur est marqué indisponible, rien n'est
 * envoyé (IA_CAUSE_INDISPONIBLE). Le tout tient dans une seule limite de temps (voir plus haut) :
 * l'appel rend la main au plus tard environ delai_ms après son début.
 * SM_OK ;
 * SM_ERR_ARGUMENT  pointeur NULL, texte qui n'est pas de l'UTF-8 valide, schéma qui n'est pas
 *                  du JSON, appel pendant un autre appel du même client ;
 * SM_ERR_LIMITE    corps de requête plus gros que CLIENT_IA_MAX_REQUETE ;
 * SM_ERR_MEMOIRE ;
 * SM_ERR_ES        connexion, délai, statut HTTP, serveur indisponible (voir client_ia_cause) ;
 * SM_ERR_TAILLE    réponse trop grosse ;
 * SM_ERR_FORMAT    réponse illisible (enveloppe).
 * Le contenu n'est pas validé ici : c'est le rôle du garde-fou (§7.6).
 */
int client_ia_completer(ClientIa *c, const char *systeme, const char *utilisateur,
                        const char *schema_json, Chaine *contenu);

/*
 * Comme client_ia_completer, avec :
 *   max_tokens  max_tokens de la requête (prompt_max_tokens de l'agent) ; 0 ou moins :
 *               CLIENT_IA_MAX_TOKENS ; plus de CLIENT_IA_MAX_TOKENS_MAX : SM_ERR_ARGUMENT ;
 *   delai_ms    limite de temps de cet appel, /health compris (le reste du budget de l'e-mail) ;
 *               0 ou moins, ou plus que la limite du client : celle du client.
 * Un délai dépassé sous une limite plus courte que celle du client ne marque pas le serveur
 * indisponible : c'est le budget de l'e-mail qui manquait, pas forcément le serveur (le
 * prochain e-mail, avec un budget entier, le dira). Avec la limite du client, et pour toute
 * autre cause, l'état suit les règles de client_ia_completer.
 */
int client_ia_completer_limite(ClientIa *c, const char *systeme, const char *utilisateur,
                               const char *schema_json, int max_tokens, int delai_ms,
                               Chaine *contenu);

IaCause     client_ia_cause(const ClientIa *c);        /* du dernier appel ; AUCUNE pour NULL */
int         client_ia_statut_http(const ClientIa *c);  /* du dernier appel, 0 sans réponse */
const char *client_ia_cause_texte(IaCause cause);      /* « connexion », « delai »… */

/* Durée du dernier appel, comptée depuis son début : un /health, ou une complétion avec le
 * /health qui l'a précédée. Un appel refusé avant le contrôle de disponibilité (arguments,
 * taille, mémoire) ne la change pas. 0 pour NULL. */
uint64_t    client_ia_duree_ms(const ClientIa *c);

/* Boucle d'événements du client (la sienne ou celle qui lui a été donnée) ; NULL pour NULL.
 * Sert aux tests : un faux serveur y est ajouté. */
struct mg_mgr *client_ia_boucle(ClientIa *c);

/* Remplace l'horloge (millisecondes) qui date les vérifications de disponibilité ; NULL remet
 * mg_millis. La limite de temps des appels suit toujours l'horloge réelle. Pour les tests. */
void client_ia_horloge(ClientIa *c, uint64_t (*horloge)(void *), void *contexte);

#endif
