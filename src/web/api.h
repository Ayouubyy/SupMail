/*
 * api.h — API JSON du tableau de bord (cahier des charges §10, F14, F15), au-dessus du stockage.
 *
 * api_gerer est le GestionnaireApi de serveur.h : le serveur a déjà vérifié Host, jeton, Origin
 * et les limites HTTP. Ici :
 *   - routes et méthodes : chemin inconnu → 404, méthode autre que celle de la route → 405 ;
 *   - corps de plus de API_MAX_CORPS octets → 413 (le serveur en accepte 64 Kio) ;
 *   - identifiants : chiffres seulement, sans zéro en tête, au plus 18 chiffres (sinon 400) ;
 *     identifiant bien formé mais inconnu → 404 ;
 *   - corps JSON lu par cJSON : un objet, sans rien après ; catégorie : un des dix noms ASCII
 *     que l'étudiant peut choisir (COURS … SUSPECT ; pas INCONNU), casse exacte ;
 *   - filtres de GET /api/emails : statut, categorie (les onze noms, INCONNU compris : e-mails
 *     inconnus ou jamais classés) et page (1 à API_PAGE_MAX) ; valeur vide = pas de filtre ;
 *     valeur inconnue → 400 ; autres paramètres ignorés ;
 *   - échec du stockage → 500.
 * Toute erreur répond {"erreur":"message en français"} ; tout le JSON est écrit par cJSON.
 * Seules des requêtes préparées touchent la base (stockage.h).
 *
 * Contrat (dates ISO 8601 à l'heure de Tunis, ex. "2026-12-03T09:00:00+01:00") :
 *   EmailResume = {"id","expediteur":"Nom <a@b.tn>","objet","date","statut","suspect",
 *                  "categorie"|null,"confiance"|null,"etiquettes":[],"justification"|null,
 *                  "source"|null,"ignore"}
 *   Evenement   = {"id","email_id","titre","debut","fin"|null,"journee","lieu"|null,"type",
 *                  "priorite","source","annule","retenu"} ; priorité recalculée à l'affichage
 *                  (echeance_priorite avec maintenant). "retenu" : événement d'un e-mail SUSPECT
 *                  (ou d'une copie au contenu différent) gardé inactif ("annule" vaut alors
 *                  true) ; reclasser l'e-mail hors de SUSPECT, ou le confirmer s'il n'est pas
 *                  SUSPECT, le rend actif ; le classer SUSPECT retient ses événements actifs
 *   Alerte     = {"couche","regle","gravite","detail"}
 *   GET  /api/categories            {"categories":[{"nom":"COURS","libelle":"Cours"}…]} (10)
 *   GET  /api/tableau               {"derniere_visite","nouveautes":{11 noms},"a_faire":[…],
 *                                    "a_verifier":[…],"quarantaine":[EmailResume+"alertes"]}
 *   GET  /api/emails?statut=&categorie=&page=  {"page","pages","total","emails":[…]} (50/page)
 *   GET  /api/email/<id>            {"email":EmailResume+"extrait","pieces":[…],"alertes":[…],
 *                                    "evenements":[…]} — jamais le HTML ni le corps brut
 *   POST /api/email/<id>/categorie  {"categorie":"EXAMEN"} → {"ok":true,"email":EmailResume}
 *   POST /api/email/<id>/confirmer  → {"ok":true,"email":EmailResume}
 *   POST /api/email/<id>/ignorer    → {"ok":true,"email":EmailResume}
 *   POST /api/evenement/<id>/supprimer → {"ok":true}
 *   POST /api/visite                → {"ok":true,"derniere_visite":"…"}
 * categorie, confirmer et ignorer passent le statut à "traite", SAUF pour un e-mail en
 * quarantaine : il reste "quarantaine" (le tableau de bord ne sort rien de quarantaine) ; la
 * catégorie change quand même, ignorer pose quand même "ignore". L'interface ne doit donc pas
 * supposer qu'un e-mail confirmé quitte la liste « Quarantaine » : elle relit "statut" dans la
 * réponse.
 * Le corps des POST sans paramètre n'est pas lu (mais compte pour la limite de taille).
 */
#ifndef SUPMAIL_API_H
#define SUPMAIL_API_H

#include <stddef.h>
#include <stdint.h>

#include "storage/stockage.h"
#include "util/chaine.h"
#include "web/serveur.h"

#define API_MAX_CORPS        4096          /* octets */
#define API_PAR_PAGE         50
#define API_PAGE_MAX         1000000
#define API_LISTE_MAX        50            /* « à vérifier » et « quarantaine » du tableau */
#define API_HORIZON_A_FAIRE  (7 * 86400)   /* secondes */
#define API_DECALAGE_TUNIS   3600          /* Africa/Tunis : UTC+1, sans heure d'été */

typedef struct {
    Stockage *stockage;
    int64_t   maintenant;   /* secondes UTC ; 0 : pf_maintenant() à chaque requête (tests : fixe) */
} ContexteApi;

void api_contexte_defaut(ContexteApi *c, Stockage *s);

/* GestionnaireApi (serveur.h) ; contexte est un ContexteApi. SM_OK, ou SM_ERR_ARGUMENT si un
 * argument est NULL (le serveur répond alors 500). */
int api_gerer(void *contexte, const char *methode, const char *chemin, const char *corps, size_t n,
              Chaine *reponse_json, int *statut_http, EntetesReponse *entetes);

/* "2026-12-03T09:00:00+01:00" (heure de Tunis) pour utc en secondes. */
void api_date_iso(int64_t utc, char sortie[26]);

#endif
