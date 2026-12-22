/*
 * reglages.h — réglages de la page Réglages (phase 5, 10.3-settings), lus dans la table reglages.
 *
 * Clés (valeurs texte en base) :
 *   dossier_depot        chemin absolu ; absent : <données>/depot. Pris en compte au démarrage
 *                        de « surveiller » seulement (REGLAGES_REDEMARRAGE), qui le crée et
 *                        refuse un dossier d'un autre disque, ou un dossier de SupMail (données,
 *                        traites, quarantaine, journal : intake_verifier_depot ; l'API refuse aussi
 *                        ce dernier cas quand elle connaît le dossier de données) ;
 *                        « importer » garde <données>/depot (et retire ses copies si la
 *                        surveillance en cours lit le dossier réglé : elle ne les verrait pas) ;
 *   modele_gguf          chemin absolu d'un fichier .gguf (indicatif : SupMail ne lance aucun
 *                        modèle) ; absent : aucun ;
 *   ia_active            « 1 » ou « 0 » ; absent : 1 (lu par l'orchestrateur) ;
 *   ia_url               « http://127.0.0.1:<port> » ou « http://localhost:<port> » seulement :
 *                        les e-mails ne quittent jamais la machine ; absent : CLIENT_IA_URL_DEFAUT ;
 *   taille_email_max_mo, taille_pj_max_mo, nb_pj_max, ratio_max, debit_max : entiers décimaux
 *                        entre les bornes de reglages_bornes() (maximum : 4 fois la valeur du
 *                        cahier des charges, qui est le défaut). Mio pour les tailles.
 * Une valeur mal formée en base (modifiée à la main) vaut le défaut : jamais un seuil hors bornes.
 * Les seuils arrivent dans ConfigSecurite (porte, ZIP, débit, taille de l'e-mail) par
 * reglages_charger_securite, appelée avant chaque passe de la surveillance (reglages_brancher) :
 * un changement s'applique à la passe suivante.
 */
#ifndef SUPMAIL_REGLAGES_H
#define SUPMAIL_REGLAGES_H

#include <stddef.h>
#include <stdint.h>

#include "intake/traitement.h"
#include "security/securite.h"
#include "storage/stockage.h"
#include "util/arene.h"

#define REGLAGE_DOSSIER_DEPOT "dossier_depot"
#define REGLAGE_MODELE_GGUF   "modele_gguf"
#define REGLAGE_IA_ACTIVE     "ia_active"
#define REGLAGE_IA_URL        "ia_url"
#define REGLAGES_CHEMIN_MAX   260     /* points de code d'un chemin */
#define REGLAGES_REDEMARRAGE  { REGLAGE_DOSSIER_DEPOT }   /* clés lues au démarrage seulement */

/* Indices des nombres, dans l'ordre de reglages_bornes(). */
typedef enum {
    REGLAGE_TAILLE_EMAIL,   /* taille_email_max_mo */
    REGLAGE_TAILLE_PJ,      /* taille_pj_max_mo */
    REGLAGE_NB_PJ,          /* nb_pj_max */
    REGLAGE_RATIO,          /* ratio_max */
    REGLAGE_DEBIT,          /* debit_max (e-mails par minute) */
    REGLAGES_NB_NOMBRES
} IndiceReglage;

typedef struct {
    const char *cle;
    int64_t     min, max, defaut;
} BorneReglage;

/* Les REGLAGES_NB_NOMBRES bornes ; *nb reçoit leur nombre (si non NULL). */
const BorneReglage *reglages_bornes(size_t *nb);

/* Borne de la clé, ou NULL si ce n'est pas un nombre réglable. */
const BorneReglage *reglages_borne(const char *cle);

typedef struct {
    char   *dossier_depot;   /* NULL : non réglé */
    char   *modele_gguf;     /* NULL : non réglé */
    int     ia_active;
    char   *ia_url;          /* jamais NULL */
    int64_t nombres[REGLAGES_NB_NOMBRES];
} Reglages;

/* Lit les réglages (textes dans a). SM_OK, SM_ERR_ARGUMENT, SM_ERR_BD, SM_ERR_MEMOIRE. */
int reglages_lire(Stockage *s, Arene *a, Reglages *r);

/* ConfigSecurite des réglages : défauts, listes de l'expéditeur (domaines_confiance,
 * noms_proteges) et seuils (copies dans a). Même codes que reglages_lire. */
int reglages_charger_securite(Stockage *s, Arene *a, ConfigSecurite *c);

/* 1 si url vaut exactement « http://127.0.0.1:<port> » ou « http://localhost:<port> » (port 1 à
 * 65535, sans zéro en tête, sans chemin). */
int reglages_url_ia_valide(const char *url);

/* 1 si chemin est absolu (« X:\… », « X:/… » ou « /… », pas un chemin réseau « \\… » ni « //… »),
 * de 1 à REGLAGES_CHEMIN_MAX points de code UTF-8 valides, sans contrôle ni caractère invisible
 * (garde_fou_caractere_interdit) ; avec modele, il doit finir par « .gguf » (casse ignorée).
 * L'existence n'est pas vérifiée. */
int reglages_chemin_valide(const char *chemin, int modele);

/* Configuration de sécurité relue avant chaque passe ; la précédente reste si la lecture échoue. */
typedef struct {
    Stockage      *stockage;
    Arene         *arene;
    ConfigSecurite config;
} SecuriteVivante;

/* Première lecture. SM_OK ou le code de reglages_charger_securite (v n'est alors pas à fermer). */
int reglages_securite_ouvrir(SecuriteVivante *v, Stockage *s);

void reglages_securite_fermer(SecuriteVivante *v);   /* accepte NULL */

/* Relit ; garde la configuration précédente en cas d'échec (renvoyé, et écrit au journal). */
int reglages_securite_relire(SecuriteVivante *v);

/* Branche v sur ctx : avant chaque passe, relit et pose ctx->securite et ctx->taille_max. */
void reglages_brancher(ContexteIntake *ctx, SecuriteVivante *v);

#endif
