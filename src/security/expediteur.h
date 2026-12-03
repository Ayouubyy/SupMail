/*
 * expediteur.h — vérification de l'expéditeur (cahier des charges §7.4), couche "expediteur".
 *
 * Trois contrôles :
 *   1. Authentication-Results (RFC 8601) : résultats SPF, DKIM, DMARC et compauth (Exchange). Seul
 *      le champ le plus haut compte, celui qu'a ajouté le dernier serveur de réception (Exchange
 *      Online) ; ceux du dessous ont pu être écrits par l'expéditeur. Exchange Online n'écrit pas
 *      d'authserv-id : la forme « spf=pass …; dkim=… » sans identifiant est donc acceptée. Pas de
 *      champ (en-têtes synthétiques de la macro, courrier interne, fichier importé) = pas
 *      d'information, jamais un échec. Les propriétés smtp.mailfrom (SPF) et header.d / header.i
 *      (DKIM) d'un résultat « pass » disent si l'authentification est alignée sur un domaine de
 *      confiance : un From de confiance que DMARC ne valide pas (none, temperror…) n'est accepté
 *      que si SPF ou DKIM passe ainsi pour un domaine de confiance, et si compauth n'est pas
 *      « fail » (règle usurpation).
 *   2. Domaines sosies : un domaine qui n'est pas de confiance mais en imite un. Les deux domaines
 *      sont d'abord ramenés à un « squelette » : labels « xn-- » décodés (Punycode), points IDNA
 *      (。．｡) changés en points, pleine chasse, lettres mathématiques, entourées, en exposant,
 *      petites capitales, chiffres romains et ligatures ramenés à l'ASCII, accents retirés, lettres
 *      grecques, cyrilliques, arméniennes et coptes à l'apparence latine remplacées, caractères
 *      invisibles (tous les Default_Ignorable_Code_Point) supprimés, minuscules, puis 0→o, 1/i→l,
 *      5→s, rn→m, vv→w, cl→d. Si des caractères non ASCII restent (aucune table ne les replie), un
 *      second squelette, sans eux, est comparé de la même façon (sup⁥com.tn → supcom.tn). Le
 *      domaine imite le domaine de confiance t si :
 *        - son squelette, ou celui de ses derniers labels, est celui de t (supc0m.tn, supсom.tn en
 *          cyrillique, etud.supc0m.tn) ;
 *        - il est à une distance de Levenshtein de 1 ou 2 de t, comptée en caractères et non en
 *          octets, lui ou ses derniers labels (supcon.tn, sup-com.tn, mail.supcom.tm) ;
 *        - la « marque » de t (t sans son dernier label ni séparateurs : supcom) se trouve dans le
 *          domaine sans ses points ni tirets (supcom-tn.com, supcom.tn.evil.com, sup.com).
 *      Marque de moins de 4 caractères : seule l'égalité des squelettes compte ; de 4 ou 5 :
 *      distance 1 au plus ; recherche de la marque à partir de 5 caractères.
 *      Les sous-domaines d'un domaine de confiance sont de confiance, quelle que soit leur forme
 *      (Punycode ou UTF-8) ; un domaine de plus de 253 octets ou à label vide ne l'est jamais, ni
 *      un domaine dont les labels sont séparés par un point IDNA (supcom．tn) : seul le point
 *      ASCII compte pour la confiance, ces formes sont des sosies.
 *   3. Faux noms affichés, pour une adresse d'un domaine qui n'est pas de confiance (règle R4). Les
 *      noms sont repliés comme les domaines (casse, accents, sosies, invisibles), découpés en mots,
 *      et les titres et mots outils (Service, de, la, le, des, du, l', Pr, Dr, M., Mme, Mr, Prof)
 *      sont retirés. Un nom protégé (« Scolarité », un professeur…) est cherché mot à mot, dans
 *      l'ordre ou en rotation (« BEN ALI, Mohamed » pour « Mohamed Ben Ali »), les mots pouvant être
 *      collés (« SUPCOM », « Sup Com », « Benali ») :
 *        - le nom entier le redonne : imitation, faux_nom haute ;
 *        - des mots consécutifs le redonnent, parmi d'autres (« IEEE SUP'COM Student Branch ») :
 *          simple contenance, faux_nom moyenne ;
 *        - mots dans un autre ordre (« Mohamed Ali Ben Salah ») : rien.
 *      Dans un mot fait surtout de lettres latines, un caractère qu'aucune table ne replie peut
 *      valoir n'importe quel caractère ou rien (« Sc<U+0D20>larité »). Un nom de plus de 128 mots
 *      n'est pas lu jusqu'au bout et compte comme une contenance ; un nom protégé de moins de 3
 *      lettres est ignoré. Une adresse (@, ＠ ou ﹫) dans le nom, autre que le domaine réel, est
 *      une imitation (haute) si son domaine est de confiance ou sosie (« dsi@supcom.tn »
 *      <x@gmail.com>), une alerte moyenne s'il s'agit d'un autre domaine qui n'est ni un
 *      sous-domaine ni un parent du domaine réel (« security@microsoft.com » <x@evil.example>).
 *      Réécriture d'une liste de diffusion connue (R4 : domaine réel googlegroups.com, groups.io
 *      ou lists.*, nom de la forme « 'X' via Liste ») : faux_nom au plus moyenne, et l'adresse
 *      d'origine recopiée dans le nom (« 'a@yahoo.fr' via Club ») n'est pas signalée.
 * Chaque adresse de chaque champ From est vérifiée (groupes de la RFC 6854 compris), dans la limite
 * de 50 adresses prises dans les 100 premiers morceaux, pour borner le temps passé sur un champ
 * hostile. Un morceau qui n'est pas une adresse (nom de groupe « Scolarité SUP'COM: <x@gmail.com>; »,
 * texte avant « ; ») est comparé aux noms protégés et compte dès qu'une adresse du champ n'est pas
 * de confiance ; le nom lu par mime (e->de_nom, « ; » et « : » compris) l'est aussi quand le domaine
 * de l'e-mail n'est pas de confiance. Plusieurs adresses ou champs From sont un signal à part
 * (from_multiple).
 *
 * Règles et gravités (plan de la phase 2) :
 *   dmarc_echec    haute si le domaine du From est de confiance, moyenne sinon ;
 *   usurpation     haute : From de confiance, DMARC ni « pass » ni « fail », et compauth=fail ou
 *                  aucun SPF / DKIM « pass » aligné sur un domaine de confiance (R5) ;
 *   spf_echec, dkim_echec  moyenne, sauf si DMARC passe (l'alignement a réussi par l'autre voie) ;
 *   domaine_sosie  haute, une par domaine, détail « domaine sosie supc0m.tn » (domaine seul, jamais
 *                  l'adresse ; tout caractère hors ASCII imprimable devient « ? », 100 au plus) ;
 *   faux_nom       haute (imitation) ou moyenne (contenance), une par e-mail, à la gravité de la
 *                  plus grave des adresses, sans le nom ni l'adresse dans le détail ;
 *   from_multiple  moyenne.
 * Seuls « fail » (et l'ancien « hardfail » de SPF) sont des échecs : softfail, neutral, temperror,
 * permerror… sont notés dans le résultat sans alerte.
 */
#ifndef SUPMAIL_EXPEDITEUR_H
#define SUPMAIL_EXPEDITEUR_H

#include <stddef.h>

#include "mime/email.h"
#include "security/rapport.h"

typedef struct {
    const char *const *domaines_confiance;  /* "supcom.tn"… ; les entrées NULL ou vides sont ignorées */
    size_t             nb_domaines;
    const char *const *noms_proteges;       /* UTF-8 : "SUP'COM", "Scolarité", "Mohamed Ben Ali"… */
    size_t             nb_noms;
} ConfigExpediteur;

typedef struct {
    char spf[16], dkim[16], dmarc[16];  /* résultat en minuscules ("pass", "fail"…), "" si inconnu */
    char compauth[16];                  /* authentification composite d'Exchange Online, "" si absente */
    int  sosie;                         /* 1 : un domaine d'expéditeur imite un domaine de confiance */
    int  faux_nom;                      /* 1 : faux nom affiché (alerte faux_nom, haute ou moyenne) */
    int  usurpation;                    /* 1 : domaine de confiance sans authentification alignée */
} ResultatExpediteur;

/* Configuration par défaut (tableaux statiques) : domaine supcom.tn ; noms SUP'COM, Scolarité,
 * Scolarité SUP'COM, Direction SUP'COM, Administration SUP'COM (R4 : « Direction » et
 * « Administration » seuls ne sont pas protégés). */
void expediteur_config_defaut(ConfigExpediteur *c);

/*
 * Vérifie l'expéditeur de e. c NULL = configuration par défaut ; alertes peut être NULL (résultat
 * seul). *r est toujours rempli.
 * SM_OK, SM_ERR_ARGUMENT (e ou r NULL) ou SM_ERR_MEMOIRE (le résultat peut alors être partiel).
 */
int expediteur_verifier(const Email *e, const ConfigExpediteur *c, ResultatExpediteur *r,
                        ListeAlertes *alertes);

/* ---- Briques, exposées pour les tests et pour le classificateur à règles (F6) ---- */

/* Lit la valeur (dépliée) d'un champ Authentication-Results : remplit r->spf, r->dkim, r->dmarc et
 * r->compauth ("" pour une méthode absente), sans toucher au reste de *r. Plusieurs résultats pour
 * une même méthode : DKIM garde « pass » s'il y en a un (une signature valide suffit), les autres
 * gardent « fail » s'il y en a un ; sinon le premier compte. valeur NULL = champ absent. */
void expediteur_lire_authentification(const char *valeur, ResultatExpediteur *r);

/* Pour les trois fonctions suivantes, c NULL = configuration par défaut ; une liste configurée
 * remplace celle par défaut (elle ne s'y ajoute pas). */

/* 1 si le domaine est un domaine de confiance ou l'un de ses sous-domaines (casse, point final et
 * forme Punycode ou UTF-8 ignorés ; labels séparés par des points ASCII seulement), 0 sinon. */
int expediteur_domaine_confiance(const char *domaine, const ConfigExpediteur *c);

/* 1 si le domaine, qui n'est pas de confiance, en imite un (*imite reçoit alors son rang dans
 * c->domaines_confiance, si imite n'est pas NULL) ; 0 sinon, et pour un littéral [adresse IP] ;
 * -1 si la mémoire manque. */
int expediteur_domaine_sosie(const char *domaine, const ConfigExpediteur *c, size_t *imite);

/* Résultats de expediteur_nom_protege. */
#define NOM_PROTEGE_AUCUN   0
#define NOM_PROTEGE_CONTENU 1   /* le nom contient un nom protégé parmi d'autres mots (moyenne) */
#define NOM_PROTEGE_IMITE   2   /* le nom, titres et mots outils retirés, est un nom protégé (haute) */

/* Compare le nom affiché (UTF-8) aux noms protégés : NOM_PROTEGE_IMITE, NOM_PROTEGE_CONTENU,
 * NOM_PROTEGE_AUCUN, ou -1 si la mémoire manque. */
int expediteur_nom_protege(const char *nom, const ConfigExpediteur *c);

#endif
