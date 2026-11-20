/*
 * surveillance.h — surveillance du dossier de dépôt et import manuel (F2, F4).
 *
 * Une « passe » parcourt les fichiers .eml de depot/ dans l'ordre des noms et traite chaque
 * fichier. Un fichier en échec temporaire (base occupée, disque plein) est
 * réessayé de plus en plus rarement : 1, 2, 4… passes plus tard, au plus 300.
 */
#ifndef SUPMAIL_SURVEILLANCE_H
#define SUPMAIL_SURVEILLANCE_H

#include <signal.h>
#include <stddef.h>
#include <stdint.h>

#include "intake/traitement.h"

typedef struct EtatPasses EtatPasses;

EtatPasses *intake_etat_creer(void);
void        intake_etat_liberer(EtatPasses *e);   /* accepte NULL */

typedef struct {
    size_t enregistres, doublons, quarantaines, reessais, recents_ignores, en_attente;
} StatsPasse;

/* Une passe sur depot/. stats peut être NULL. */
int intake_passe(ContexteIntake *ctx, EtatPasses *etat, StatsPasse *stats);

/* Passes toutes les secondes jusqu'à ce que *arret devienne non nul (Ctrl+C). */
int intake_surveiller(ContexteIntake *ctx, volatile sig_atomic_t *arret);

/* "AAAAMMJJ-HHMMSS-xxxxxxxx.eml" (heure UTC, 8 chiffres hexadécimaux minuscules). */
void intake_nom_neuf(int64_t utc, uint32_t alea, char nom[32]);

/* Copie chaque *.eml directement dans source vers depot/ (nom neuf, .tmp puis renommage).
 * Les fichiers source ne sont jamais modifiés. SM_ERR_INTROUVABLE si source n'existe pas. */
int intake_importer(const char *dossier_donnees, const char *source, size_t *nb_copies);

#endif
