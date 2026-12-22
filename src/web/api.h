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
 *                  (echeance_priorite avec maintenant ; une journée entière sans fin dure jusqu'au
 *                  minuit suivant, R7). "retenu" : événement d'un e-mail SUSPECT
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
 *
 * Phase 5 (champs ajoutés seulement ; une erreur de champ répond 400 {"erreur","champ"}, un
 * doublon 409) :
 *   Regle      = {"id","champ":"expediteur|domaine|mot_cle","valeur","categorie"|null,
 *                 "origine":"defaut|manuelle|apprise","utilisations","active"} ; categorie null :
 *                 domaine de l'école sans catégorie
 *   GET  /api/evenements?debut=AAAA-MM-JJ&fin=AAAA-MM-JJ  {"evenements":[…]} : ceux qui
 *        chevauchent [debut, fin) en jours de Tunis, annulés et retenus compris ; 62 jours au plus
 *   POST /api/evenement/<id>        {"titre"?,"debut"?,"fin"?:ISO|null,"journee"?,"lieu"?:texte|null}
 *        → {"ok":true,"evenement":…} ; dates garde_fou_date_iso à un an au plus de maintenant (une
 *        date seule pour debut : journée entière ; pour fin : ce jour compris), fin après debut,
 *        textes de 160 points de code au plus sans contrôle ni invisible (lieu vide : sans lieu) ;
 *        source devient "utilisateur", priorité recalculée ; une mise à jour de l'invitation
 *        ne remplace plus la correction (une annulation de l'organisateur l'annule toujours)
 *   GET  /api/calendrier.ics        text/calendar, pièce jointe supmail.ics (export_ics.h)
 *   GET  /api/resume?jour=AAAA-MM-JJ  {"jour","total","nouveautes":{11 noms},"echeances":[…]} :
 *        e-mails reçus ce jour-là (Tunis, défaut : aujourd'hui) ; examens et devoirs actifs des
 *        7 jours qui commencent ce jour-là, par priorité (vue à maintenant si c'est aujourd'hui,
 *        sinon à minuit) puis début
 *   GET  /api/tableau               + "regles_proposees":[Regle+"corrections"], "resume"
 *   GET  /api/regles                {"regles":[…]} (sans les propositions)
 *   POST /api/regles                {"champ","valeur","categorie"} → {"ok":true,"regle"} ; origine
 *        manuelle ; valeur : adresse ou domaine (mis en minuscules), mot-clé de 2 à 64 points de
 *        code (12 mots, 128 octets au plus : sinon le classificateur l'ignorerait) ; catégorie :
 *        un nom de /api/categories sauf SUSPECT (R9), null pour un domaine seulement
 *   POST /api/regle/<id>            {"valeur"?,"categorie"?,"active"?} → {"ok":true,"regle"}
 *   POST /api/regle/<id>/supprimer  → {"ok":true}
 *   POST /api/regle/<id>/activer    → {"ok":true,"regle"} (proposition acceptée)
 *        Une adresse n'a qu'une règle expediteur active : ajouter, activer ou modifier une règle
 *        expediteur active désactive les autres de la même adresse (relire GET /api/regles)
 *   POST /api/regle/<id>/refuser    → {"ok":true} ; 409 si ce n'est pas une proposition
 *   GET  /api/reglages              {"reglages":{…},"limites":{clé:{"min","max"}},
 *                                    "redemarrage_requis":["dossier_depot"]} (intake/reglages.h)
 *   POST /api/reglages              sous-ensemble des clés → {"ok":true,"reglages","redemarrage_requis"}
 *        (clés changées parmi celles lues au démarrage) ; tout est validé avant d'écrire (une
 *        transaction) ; une ligne « réglage modifié : <clé> » au journal par clé changée ;
 *        dossier_depot dans un dossier de SupMail (données, traites, quarantaine, journal) → 400
 *        quand dossier_donnees est connu
 *   GET  /api/alertes?page=N        {"page","pages","total","alertes":[Alerte+"id","email_id"|null,
 *                                    "objet"|null,"date"]} ; 50 par page, la plus récente d'abord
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
#define API_PLAGE_JOURS_MAX  62            /* GET /api/evenements */
#define API_JOURS_ECHEANCES  7             /* échéances du résumé du jour */
#define API_TEXTE_POINTS_MAX 160           /* titre et lieu d'un événement, en points de code */
#define API_REGLE_POINTS_MIN 2             /* mot-clé d'une règle */
#define API_REGLE_POINTS_MAX 64

typedef struct {
    Stockage *stockage;
    int64_t   maintenant;   /* secondes UTC ; 0 : pf_maintenant() à chaque requête (tests : fixe) */
    const char *dossier_donnees;   /* NULL : dossier_depot n'est pas comparé aux dossiers de SupMail
                                      (intake_depot_hors_supmail) */
} ContexteApi;

void api_contexte_defaut(ContexteApi *c, Stockage *s);

/* GestionnaireApi (serveur.h) ; contexte est un ContexteApi. SM_OK, ou SM_ERR_ARGUMENT si un
 * argument est NULL (le serveur répond alors 500). */
int api_gerer(void *contexte, const char *methode, const char *chemin, const char *corps, size_t n,
              Chaine *reponse_json, int *statut_http, EntetesReponse *entetes);

/* "2026-12-03T09:00:00+01:00" (heure de Tunis) pour utc en secondes. */
void api_date_iso(int64_t utc, char sortie[26]);

#endif
