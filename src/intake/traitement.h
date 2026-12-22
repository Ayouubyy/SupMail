/*
 * traitement.h — traitement d'un fichier .eml déposé dans depot/.
 *
 * Règle d'or (cahier des charges §11, fiabilité) : un fichier ne quitte
 * depot/ qu'après l'enregistrement de ses données, ou s'il est un doublon
 * confirmé. Sinon il reste dans depot/ (pour être retraité) ou part dans
 * quarantaine/. Il n'est jamais supprimé dans un autre cas.
 *
 * Quarantaine décidée par une couche de sécurité (§7, securite.h) : quarantaine/ reçoit une
 * copie nettoyée (quarantaine.h), fichier NEUF écrit AVANT l'enregistrement ; l'original n'est
 * retiré du dépôt qu'après la validation de la ligne (jamais rangé dans traites/, même avec
 * conserver). Si l'enregistrement échoue, seule cette copie neuve est retirée.
 * Un fichier illisible (taille, MIME) part toujours tel quel dans quarantaine/ ; sa ligne
 * (alerte intake/taille_email, eml_mal_forme, mime_trop_profond ou mime_limite) est marquée
 * suspecte et classée SUSPECT, confiance 1, source « regle », comme une quarantaine de
 * l'orchestrateur.
 * Dans quarantaine/, rien n'est jamais remplacé ni supprimé : un nom déjà pris donne
 * <base>-2<.ext>, -3… (quarantaine_nom). Un arrêt brutal entre la copie et la validation laisse
 * au pire une copie en double, jamais une copie perdue.
 *
 * Phase 3 : après la vérification du doublon, l'e-mail passe par l'orchestrateur
 * (agents/orchestrateur.h : sécurité, classement par les règles actives de la base, agenda,
 * priorités) puis est enregistré en une transaction. Statuts : « traite », « a_verifier »,
 * « quarantaine » (« recu » n'est plus écrit par l'intake).
 *
 * Doublon (PH1-dedup-before-security) : une empreinte déjà connue avec la même empreinte du
 * contenu (empreinte.h) est un doublon. Avec un contenu différent, l'e-mail n'est pas écarté : il
 * est gardé sous la clé empreinte_variante, analysé entièrement et signalé (alerte
 * porte/doublon_different, moyenne). Une ligne d'avant la v3 (sans empreinte du contenu) ne peut
 * pas être comparée : doublon. Quand l'empreinte v2 est inconnue, ses anciennes formes sont
 * cherchées aussi : la v2 d'une Date sans fuseau lue en UTC (empreinte_calculer_utc), puis la v1
 * (ligne d'une base d'avant la v2, empreinte_calculer_v1).
 */
#ifndef SUPMAIL_TRAITEMENT_H
#define SUPMAIL_TRAITEMENT_H

#include <signal.h>
#include <stdint.h>

#include "agents/orchestrateur.h"
#include "security/securite.h"
#include "storage/stockage.h"

#define SM_TAILLE_MAX_EMAIL (25u * 1024u * 1024u)   /* 25 Mo (cahier des charges §7.1) */

typedef struct ContexteIntake ContexteIntake;

/* Appelé par intake_surveiller(_avec) avant chaque passe (contexte : contexte_passe) : relit les
 * réglages (intake/reglages.h), pour qu'un changement s'applique à la passe suivante. */
typedef void (*AvantPasse)(ContexteIntake *ctx, void *contexte);

struct ContexteIntake {
    const char *dossier_donnees;   /* contient depot/, quarantaine/, traites/, journal/ */
    const char *dossier_depot;     /* NULL : <dossier_donnees>/depot ; sinon le réglage dossier_depot,
                                      vérifié par intake_verifier_depot */
    Stockage   *stockage;
    int         conserver;         /* 1 : déplacer les fichiers traités dans traites/ au lieu de les supprimer */
    uint64_t    taille_max;
    int64_t     age_min_s;         /* un fichier plus récent est laissé pour la passe suivante */
    volatile sig_atomic_t *arret;  /* non NULL et non nul (Ctrl+C) : la passe s'arrête avant le fichier suivant */
    const ConfigSecurite *securite; /* seuils des couches de sécurité ; NULL : securite_config_defaut */
    const CrochetsAgents *agents;  /* agents d'IA (phase 4) ; NULL : règles seules (orchestrateur v1) */
    AvantPasse  avant_passe;       /* NULL : aucun */
    void       *contexte_passe;
};

/* Valeurs par défaut : taille_max = SM_TAILLE_MAX_EMAIL, age_min_s = 2, conserver = 0, arret = NULL,
 * dossier_depot = NULL, securite = NULL, agents = NULL. */
void intake_contexte_defaut(ContexteIntake *c, const char *dossier_donnees, Stockage *s);

/* Dossier de dépôt de ctx (dossier_depot, sinon <dossier_donnees>/depot), à libérer ; NULL si la
 * mémoire manque. */
char *intake_chemin_depot(const ContexteIntake *ctx);

/* SM_ERR_ARGUMENT si depot est le dossier de données, ou traites/, quarantaine/, journal/, tmp/ ou un de
 * leurs sous-dossiers : chaque copie gardée y serait relue, prise pour un doublon et supprimée (dans
 * tmp/, une copie de travail de la macro Outlook, emportée pendant qu'elle l'écrit).
 * Comparé par le système de fichiers (casse de Windows, liens, « .. ») grâce à un témoin .tmp posé
 * un instant dans chacun de ces dossiers ; depot n'a pas besoin d'exister et n'est pas créé.
 * SM_OK si permis ; SM_ERR_ES (un témoin n'a pas pu être écrit), SM_ERR_MEMOIRE. */
int intake_depot_hors_supmail(const char *dossier_donnees, const char *depot);

/* Prépare un dossier de dépôt réglé : refuse un dossier de SupMail (intake_depot_hors_supmail,
 * SM_ERR_ARGUMENT), le crée s'il manque, puis vérifie qu'un fichier peut en partir vers
 * quarantaine/ du dossier de données par un simple renommage (même volume : sinon chaque e-mail
 * mis en quarantaine serait réessayé sans fin). SM_OK, SM_ERR_ARGUMENT, SM_ERR_ES, SM_ERR_MEMOIRE. */
int intake_verifier_depot(const char *dossier_donnees, const char *depot);

/* Crée depot/, quarantaine/, traites/, journal/ et tmp/ dans le dossier de données. */
int intake_preparer_dossiers(const char *dossier_donnees);

typedef enum { RES_ENREGISTRE, RES_DOUBLON, RES_QUARANTAINE, RES_REESSAYER } ResultatTraitement;

/* Traite depot/<nom> (étapes et cas d'échec : conception §7.2 et §8). */
ResultatTraitement intake_traiter_fichier(ContexteIntake *ctx, const char *nom);

/* Date de réception enregistrée pour e (secondes UTC) : X-SupMail-Recu de la macro, sinon le
 * premier Received: lisible, sinon Date, sinon maintenant (une date future devient maintenant).
 * NULL : maintenant. Sert aussi à « supmail evaluer ». */
int64_t intake_date_reception(const Email *e);

#endif
