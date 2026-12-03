/*
 * surveillance.h — surveillance du dossier de dépôt et import manuel (F2, F4).
 *
 * Une « passe » parcourt les fichiers .eml de depot/ dans l'ordre des noms et traite chaque
 * fichier. Un fichier en échec temporaire (base occupée, disque plein) est
 * réessayé de plus en plus rarement : 1, 2, 4… passes plus tard, au plus 300.
 *
 * Limite de débit (§7.1) : au plus ctx->securite->debit_max fichiers traités par fenêtre glissante
 * de 60 secondes (SECURITE_DEBIT_MAX si ctx->securite est NULL ; 0 : sans limite, pour l'import
 * manuel). Quand elle est atteinte, la passe s'arrête : les fichiers restants attendent dans
 * depot/, qui sert de file d'attente. Une alerte porte/debit (moyenne, sans e-mail) est enregistrée
 * au plus une fois par minute.
 */
#ifndef SUPMAIL_SURVEILLANCE_H
#define SUPMAIL_SURVEILLANCE_H

#include <signal.h>
#include <stddef.h>
#include <stdint.h>

#include "intake/traitement.h"
#include "util/plateforme.h"

typedef struct EtatPasses EtatPasses;

EtatPasses *intake_etat_creer(void);
void        intake_etat_liberer(EtatPasses *e);   /* accepte NULL */

/* Marque depot/<nom> comme complet (copié par « importer ») : traité sans attendre qu'il soit stable. */
int intake_etat_marquer_pret(EtatPasses *e, const char *nom);

/* Horloge de la limite de débit (secondes) ; pf_maintenant par défaut. Pour les tests. */
void intake_etat_horloge(EtatPasses *e, int64_t (*horloge)(void));

typedef struct {
    size_t enregistres, doublons, quarantaines, reessais, recents_ignores, en_attente;
    size_t differes;   /* fichiers laissés dans depot/ par la limite de débit */
} StatsPasse;

/* Une passe sur depot/. stats peut être NULL. Un fichier n'est traité qu'une fois sa taille et
 * sa date de modification inchangées depuis au moins ctx->age_min_s secondes (vu par les passes
 * précédentes), sauf s'il est marqué prêt ou si age_min_s vaut 0. Une copie qui garde l'ancienne
 * date de modification n'est donc pas lue à moitié. Si ctx->arret est posé, ou si la limite de
 * débit est atteinte, la passe s'arrête avant le fichier suivant (les autres restent dans depot/
 * pour la prochaine fois). */
int intake_passe(ContexteIntake *ctx, EtatPasses *etat, StatsPasse *stats);

/* Passes toutes les secondes jusqu'à ce que *arret devienne non nul (Ctrl+C) ; ctx->arret reçoit arret,
 * pour que l'arrêt soit vu aussi entre deux fichiers d'une passe. */
int intake_surveiller(ContexteIntake *ctx, volatile sig_atomic_t *arret);

/* Comme intake_surveiller, mais chaque tranche d'attente de 100 ms entre deux passes (dix par
 * seconde) est confiée à attendre(contexte, 100) : « surveiller » y fait tourner le serveur web
 * (serveur_poll). attendre peut poser *arret. NULL : pf_dormir_ms. */
int intake_surveiller_avec(ContexteIntake *ctx, volatile sig_atomic_t *arret,
                           void (*attendre)(void *contexte, int ms), void *contexte);

/* "AAAAMMJJ-HHMMSS-xxxxxxxx.eml" (heure UTC, 8 chiffres hexadécimaux minuscules). */
void intake_nom_neuf(int64_t utc, uint32_t alea, char nom[32]);

/* Copie chaque fichier .eml placé directement dans source vers depot/ (nom neuf, .tmp puis
 * renommage). Chaque copie commence par la ligne MIME_MARQUE_IMPORT (mime/email.h) : ses en-têtes
 * X-SupMail-* ne seront pas crus. Les fichiers source ne sont jamais modifiés.
 * Une copie qui échoue (fichier illisible ou verrouillé) n'arrête pas l'import : elle est comptée
 * dans *nb_echecs (si non NULL) et la fonction renvoie quand même SM_OK.
 * Si crees n'est pas NULL, il reçoit les noms créés dans depot/ (à libérer avec pf_liste_liberer).
 * SM_ERR_INTROUVABLE si source n'existe pas ; SM_ERR_ES si elle ne peut pas être lue ;
 * SM_ERR_MEMOIRE arrête tout. */
int intake_importer(const char *dossier_donnees, const char *source, size_t *nb_copies,
                    size_t *nb_echecs, ListeFichiers *crees);

#endif
