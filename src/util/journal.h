/*
 * journal.h — journal de fonctionnement de SupMail.
 *
 * Chaque ligne : "2026-11-19T13:05:00Z AVERT message". Le fichier est en UTF-8 et commence par un
 * BOM (écrit à sa création) ; les lignes de l'intake restent en ASCII (« -> »).
 * Règle (cahier des charges §7.5) : on n'y écrit JAMAIS d'objet, de corps,
 * d'adresse ni de nom d'expéditeur — seulement des noms de fichiers, des
 * identifiants et des codes d'erreur.
 */
#ifndef SUPMAIL_JOURNAL_H
#define SUPMAIL_JOURNAL_H

#include "util/format.h"

typedef enum { J_INFO, J_AVERT, J_ERREUR } NiveauJournal;

int  journal_ouvrir(const char *chemin_fichier);   /* NULL → stderr seulement */
void journal_fermer(void);
void journal_silencieux(int oui);                  /* 1 → plus rien sur stderr (tests) */
void journal_ecrire(NiveauJournal niveau, const char *fmt, ...) SM_FORMAT_PRINTF(2, 3);

#endif
