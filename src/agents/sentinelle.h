/*
 * sentinelle.h — agent e : la sentinelle de sécurité (cahier des charges §8, §7 ; plan de la
 * phase 4). Sans IA.
 *
 * Avant tout appel à l'IA, elle vérifie que le rapport de sécurité montre toutes les couches du
 * §7 appliquées (RapportSecurite.couches contient SECURITE_TOUTES : porte, pièces jointes,
 * expéditeur, extraction, masquage). Sinon l'e-mail repart au début, une seule fois : la
 * relance (fournie par l'appelant, en pratique securite_liberer puis securite_analyser sur le
 * même e-mail) remplace le rapport. S'il manque encore une couche, l'e-mail est mis en
 * quarantaine :
 *   - statut "quarantaine", gravité haute ;
 *   - suspect = 1 : une couche sautée peut être celle qui cherche les injections (§7.3), donc
 *     rien de cet e-mail ne doit partir à l'IA, et la décision le classe SUSPECT (F8) ;
 *   - une alerte : couche "sentinelle", règle "couches_manquantes", gravité haute, détail
 *     « couches manquantes : pj, masquage » (noms fixes des couches, aucune donnée personnelle).
 * La relance est bornée (une fois) : jamais de boucle.
 */
#ifndef SUPMAIL_SENTINELLE_H
#define SUPMAIL_SENTINELLE_H

#include "security/securite.h"

#define SENTINELLE_COUCHE "sentinelle"
#define SENTINELLE_REGLE  "couches_manquantes"

/*
 * Refait passer l'e-mail par toutes les couches et remplace *r (l'ancien rapport est à libérer
 * par la relance elle-même : securite_liberer). SM_OK, ou une erreur (SM_ERR_MEMOIRE…) ; *r doit
 * rester libérable par securite_liberer dans tous les cas.
 */
typedef int (*SentinelleRelancer)(void *contexte, RapportSecurite *r);

typedef enum {
    SENTINELLE_OK = 0,          /* toutes les couches, du premier coup */
    SENTINELLE_RELANCE_OK,      /* une couche manquait ; après la relance, toutes y sont */
    SENTINELLE_QUARANTAINE      /* il en manque encore (ou rien n'a pu être vérifié) */
} VerdictSentinelle;

typedef struct {
    VerdictSentinelle verdict;
    int               relances;     /* 0 ou 1 */
    unsigned          manquantes;   /* SECURITE_* qui manquent au dernier contrôle, 0 sinon */
} ResultatSentinelle;

/* Couches de SECURITE_TOUTES absentes du rapport ; SECURITE_TOUTES pour NULL. */
unsigned sentinelle_manquantes(const RapportSecurite *r);

/*
 * Contrôle r (voir plus haut). relancer NULL : pas de relance possible, la quarantaine dès la
 * première absence.
 *   SM_OK : *out rempli ; en quarantaine, r est modifié (statut, gravité, suspect, alerte) ;
 *   SM_ERR_ARGUMENT : r ou out NULL ;
 *   SM_ERR_MEMOIRE : l'alerte n'a pas pu être ajoutée (r est quand même en quarantaine) ;
 *   le code d'erreur de la relance, si elle échoue : l'e-mail est à reprendre plus tard, comme
 *   après un échec de securite_analyser (rien n'est enregistré) ; r n'est pas modifié par la
 *   sentinelle.
 * Hors SM_OK, out->verdict (si out n'est pas NULL) vaut SENTINELLE_QUARANTAINE : un appelant qui
 * ne regarde pas le code ne laisse pas passer l'e-mail.
 */
int sentinelle_controler(RapportSecurite *r, SentinelleRelancer relancer, void *contexte,
                         ResultatSentinelle *out);

#endif
