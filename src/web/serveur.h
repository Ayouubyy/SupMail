/*
 * serveur.h — serveur web local du tableau de bord (cahier des charges §10, §7.7), avec mongoose.
 *
 * Toutes les règles de sécurité sont appliquées ici ; le gestionnaire d'API ne voit que
 * des requêtes qui les ont passées :
 *   - écoute sur 127.0.0.1 seulement : l'API ne laisse choisir que le port ;
 *   - un seul en-tête Host, égal à « 127.0.0.1:<port> » ou « localhost:<port> », sinon 403
 *     (contre le « DNS rebinding ») ;
 *   - un jeton aléatoire de 128 bits par démarrage, écrit dans index.html
 *     (<meta name="jeton" content="…">). Toute requête vers /api/, GET compris, doit le
 *     porter dans l'en-tête X-SupMail-Jeton, sinon 403 : un autre site ouvert dans le
 *     navigateur ne peut ni agir (POST) ni lire les e-mails (GET) ;
 *   - un en-tête Origin, s'il est présent, doit valoir « http://127.0.0.1:<port> » ou
 *     « http://localhost:<port> », sinon 403 ;
 *   - chaque réponse porte Content-Security-Policy (default-src 'self'…), nosniff,
 *     Referrer-Policy: no-referrer et Cache-Control: no-store ;
 *   - limites : cible (chemin + requête) 2 Kio et en ASCII imprimable (400 / 414),
 *     corps 64 Kio (413), en-têtes 16 Kio (431), pas de Transfer-Encoding (411),
 *     SERVEUR_MAX_CONNEXIONS connexions ; une connexion inactive, ou dont la requête n'est
 *     pas complète, est fermée au bout de SERVEUR_DELAI_INACTIVITE millisecondes ;
 *   - une requête qui arrive alors que plus de SERVEUR_MAX_ENVOI octets de réponses attendent
 *     encore d'être envoyés sur sa connexion (client qui enchaîne les requêtes sans lire les
 *     réponses) fait fermer cette connexion tout de suite, sans réponse.
 * Seuls GET et POST existent pour /api/, seul GET pour les fichiers (sinon 405).
 * Ces vérifications ont lieu dès la réception des en-têtes, avant la lecture du corps ; un
 * refus ferme la connexion, et ce qui suit sur cette connexion n'est pas lu.
 * mongoose n'écrit rien dans le journal ni sur la console (pas de donnée personnelle).
 */
#ifndef SUPMAIL_SERVEUR_H
#define SUPMAIL_SERVEUR_H

#include <stddef.h>

#include "util/chaine.h"

#define SERVEUR_PORT_DEFAUT       8080
/* Sous Windows, mongoose attend les sockets avec select(), limité à 64 sockets : l'écoute,
 * les connexions du navigateur et celles des clients ajoutés à la boucle (serveur d'IA)
 * doivent y tenir. Un navigateur ouvre au plus 6 connexions par serveur. */
#define SERVEUR_MAX_CONNEXIONS    16
#define SERVEUR_MAX_CIBLE         2048     /* octets, chemin + « ? » + requête */
#define SERVEUR_MAX_CORPS         65536    /* octets */
#define SERVEUR_MAX_ENTETES       16384    /* octets, ligne de requête comprise */
#define SERVEUR_DELAI_INACTIVITE  30000    /* millisecondes */
#define SERVEUR_MAX_ENVOI         262144   /* octets de réponses en attente, avant une requête */

typedef struct ServeurWeb ServeurWeb;

/*
 * En-têtes d'une réponse qui n'est pas du JSON (téléchargement), remplis par le gestionnaire
 * (tous deux NULL au départ ; les textes doivent survivre à l'appel : constantes).
 *   type     Content-Type (NULL : JSON) : 1 à 128 caractères ASCII imprimables ;
 *   fichier  nom proposé, envoyé en « Content-Disposition: attachment; filename="…" » (NULL :
 *            aucun) : 1 à SERVEUR_MAX_NOM_FICHIER caractères parmi A-Z a-z 0-9 . _ - ; seulement
 *            avec un type.
 * Une valeur hors de ces règles donne une réponse 500 générique (pas d'en-tête injecté).
 */
#define SERVEUR_MAX_NOM_FICHIER 64
typedef struct {
    const char *type;
    const char *fichier;
} EntetesReponse;

/*
 * Traite une requête /api/ déjà vérifiée.
 *   methode  "GET" ou "POST" ;
 *   chemin   cible reçue, avec l'éventuelle chaîne de requête et sans décodage %XX
 *            (« /api/emails?statut=a_verifier&page=2 ») ; ASCII imprimable, terminée par NUL ;
 *   corps    les n octets du corps, suivis d'un NUL (n = 0 sans corps) ; à valider (cJSON).
 * Le gestionnaire écrit du JSON dans reponse_json et peut changer *statut_http (200 au départ ;
 * entre 200 et 599, sauf 204, 205 et 304 qui n'ont pas de corps). Il renvoie SM_OK ; tout
 * autre code, un statut refusé ou un échec d'allocation dans reponse_json donnent une réponse
 * 500 générique, sans son contenu. Pour répondre autre chose que du JSON, il remplit entetes (le
 * corps est alors écrit tel quel dans reponse_json). Il ne doit pas appeler serveur_arreter.
 */
typedef int (*GestionnaireApi)(void *contexte, const char *methode, const char *chemin,
                               const char *corps, size_t n, Chaine *reponse_json, int *statut_http,
                               EntetesReponse *entetes);

/* Démarre le serveur sur http://127.0.0.1:<port>. port : 1 à 65535 sauf 80, ou 0 pour un port
 * libre choisi par le système (tests). Le port 80 est refusé (SM_ERR_ARGUMENT) : le navigateur
 * n'écrit pas ce port par défaut dans Host ni dans Origin, et le serveur, qui les exige avec le
 * port, répondrait 403 à tout. g peut être NULL : /api/ répond alors 404.
 * SM_OK, SM_ERR_ARGUMENT, SM_ERR_MEMOIRE, ou SM_ERR_ES (port déjà pris, pas de générateur
 * aléatoire sûr pour le jeton). En cas d'échec, *s vaut NULL. */
int serveur_demarrer(ServeurWeb **s, int port, GestionnaireApi g, void *contexte);

/* Fait tourner la boucle d'événements au plus ms millisecondes (0 ou moins : sans attendre).
 * Accepte NULL. */
void serveur_poll(ServeurWeb *s, int ms);

/* Fait tourner la boucle d'événements pendant ms millisecondes au moins : serveur_poll rend la
 * main dès qu'un événement est traité, serveur_attendre recommence jusqu'à l'échéance (la
 * surveillance garde ainsi une passe par seconde, même quand le navigateur interroge l'API).
 * Accepte NULL ; ms <= 0 : rien. */
void serveur_attendre(ServeurWeb *s, int ms);

/* Ferme toutes les connexions et libère le serveur ; accepte NULL. */
void serveur_arreter(ServeurWeb *s);

const char *serveur_jeton(const ServeurWeb *s);     /* 32 chiffres hexadécimaux minuscules */
int         serveur_port(const ServeurWeb *s);      /* port réel (utile avec le port 0) */
const char *serveur_adresse(const ServeurWeb *s);   /* « 127.0.0.1:<port> », lue sur la socket */

/* Remplace SERVEUR_DELAI_INACTIVITE pour ce serveur (ms > 0, sinon rien ne change). Pour les tests. */
void serveur_delai_inactivite(ServeurWeb *s, int ms);

/* Boucle d'événements mongoose du serveur. D'autres connexions peuvent y être ajoutées
 * (client du serveur d'IA, tests) : serveur_poll les fait avancer aussi. */
struct mg_mgr;
struct mg_mgr *serveur_boucle(ServeurWeb *s);

/* Valeur du paramètre nom (nom exact, sensible à la casse) dans la chaîne de requête de
 * chemin, décodée (%XX et « + »), copiée dans valeur (taille octets, NUL compris).
 * Le premier paramètre de ce nom compte. valeur vaut "" en cas d'échec.
 * SM_OK, SM_ERR_INTROUVABLE (absent), SM_ERR_LIMITE (trop long), SM_ERR_FORMAT (%XX invalide,
 * octet NUL ou UTF-8 invalide une fois décodé), SM_ERR_ARGUMENT. */
int serveur_parametre(const char *chemin, const char *nom, char *valeur, size_t taille);

#endif
