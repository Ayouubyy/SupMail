/*
 * agents_ia.h — les agents de la phase 4 branchés sur l'orchestrateur (CrochetsAgents,
 * orchestrateur.h ; cahier des charges §8, §9 cache_ia, F7, F11, F17 ; plan de la phase 4).
 *
 * Un AgentsIa par processus (« surveiller », « importer ») : un seul client de llama-server, le
 * cache de l'IA (table cache_ia), le mode sans IA. Pour chaque e-mail :
 *   - crochet sentinelle : agent e (sentinelle_controler), la sécurité refaite une fois par la
 *     relance de l'orchestrateur ;
 *   - crochet classer (jamais pour un e-mail SUSPECT) : réglages ia_url et ia_active relus
 *     (agents_ia_reglages), budget de 10 s pour tout l'e-mail (BUDGET_IA_EMAIL_MS), puis
 *     agent b (avec les 5 dernières corrections en exemples, F17), agent f (relecture de b) et les
 *     règles de décision du §8 (decision_classer, règle très sûre comprise). Un e-mail en
 *     quarantaine garde l'avis des règles : rien de lui ne part à l'IA ;
 *   - crochet evenements : agent c, puis agent f (relecture de c), avec la date de réception comme
 *     « maintenant » du garde-fou. Pour un e-mail SUSPECT (entree->suspect), sans IA : les dates à
 *     règles seulement, que l'orchestrateur retient comme ses .ics.
 * Les agents lisent l'objet masqué et l'extrait enregistré (texte masqué, 1 500 caractères, ce que
 * voit le prompt) : titres et lieux des dates du texte ne montrent aucune donnée masquée (§7.5) ;
 * une date écrite après le 1 500e caractère n'est pas lue.
 * Les liens que l'IA peut citer : les domaines de confiance de la sécurité
 * (ConfigExpediteur.domaines_confiance), jamais celui de l'expéditeur.
 *
 * Mode sans IA (§8) : --sans-ia, ia_active = 0, ia_url refusée (pas une adresse de bouclage),
 * serveur arrêté ou lent : agents a, d, e, .ics et dates à règles. Une ligne INFO au journal à
 * chaque changement de mode (mode_ia_noter : la cause seulement, aucune donnée de l'e-mail).
 */
#ifndef SUPMAIL_AGENTS_IA_H
#define SUPMAIL_AGENTS_IA_H

#include "agents/orchestrateur.h"
#include "security/securite.h"
#include "storage/stockage.h"

#define AGENTS_IA_REGLAGE_URL    "ia_url"      /* défaut CLIENT_IA_URL_DEFAUT */
#define AGENTS_IA_REGLAGE_ACTIVE "ia_active"   /* "0" : sans IA ; absent ou autre : avec */

typedef struct AgentsIa AgentsIa;

struct mg_mgr;

/*
 * s : base (réglages, cache_ia, corrections), qui doit durer plus longtemps que *x ;
 * securite : domaines de confiance (NULL : configuration par défaut ; la liste pointée doit durer
 * aussi) ; boucle : boucle mongoose du client (celle du tableau de bord ; NULL : la sienne) ;
 * sans_ia : 1 pour --sans-ia (jamais d'IA, réglages ignorés). Les réglages sont lus au premier
 * e-mail. SM_OK, SM_ERR_ARGUMENT (x ou s NULL), SM_ERR_MEMOIRE ; *x vaut NULL en cas d'échec.
 */
int  agents_ia_creer(AgentsIa **x, Stockage *s, const ConfigSecurite *securite,
                     struct mg_mgr *boucle, int sans_ia);
void agents_ia_liberer(AgentsIa *x);   /* accepte NULL */

/* Pour « supmail evaluer » (mode « IA seule », cahier des charges §13) : le crochet classer ne
 * donne plus à l'agent b l'avis des règles (« aucun indice ») et n'applique ni la relecture (f) ni
 * les règles de décision : la catégorie de l'IA si sa réponse est acceptée, sinon INCONNU
 * (confiance 0, source « regle »). Définitif pour x ; un e-mail SUSPECT ou en quarantaine ne part
 * toujours pas à l'IA (en quarantaine : INCONNU aussi). Accepte NULL. */
void agents_ia_ia_seule(AgentsIa *x);

/* Pour « supmail evaluer » et « supmail mesurer » : le cache de l'IA (table cache_ia) n'est plus
 * ni lu ni écrit, chaque demande part au modèle et le temps mesuré est le sien. Définitif pour x.
 * Accepte NULL. */
void agents_ia_sans_cache(AgentsIa *x);

/* Les crochets à mettre dans ContexteIntake.agents (ou OptionsOrchestrateur.agents). */
const CrochetsAgents *agents_ia_crochets(const AgentsIa *x);

/*
 * Relit ia_active et ia_url dans la table reglages (le crochet classer l'appelle à chaque e-mail,
 * donc à chaque passe), valeurs lues dans a. Une nouvelle adresse remplace le client ; une
 * adresse refusée par client_ia_creer (autre chose que http://127.x.y.z ou localhost) laisse sans
 * IA, avec une ligne AVERT au journal une fois par valeur (sans la valeur). Avec --sans-ia, rien
 * n'est lu. SM_OK, SM_ERR_ARGUMENT, SM_ERR_MEMOIRE, SM_ERR_BD.
 */
int agents_ia_reglages(AgentsIa *x, Arene *a);

#endif
