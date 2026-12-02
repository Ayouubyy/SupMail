/*
 * stockage.h — stockage local des e-mails (base supmail.db).
 *
 * C'est la seule interface que le reste du programme voit : aucun autre
 * module n'inclut sqlite3.h. Si l'encadrant refuse SQLite, il suffit de
 * réécrire stockage_sqlite.c avec des fichiers binaires (cahier des charges §14.3).
 */
#ifndef SUPMAIL_STOCKAGE_H
#define SUPMAIL_STOCKAGE_H

#include <stddef.h>
#include <stdint.h>

#include "mime/email.h"
#include "util/arene.h"

typedef struct Stockage Stockage;

typedef struct {
    const char *couche;    /* ex. "intake" */
    const char *regle;     /* ex. "eml_mal_forme" */
    const char *gravite;   /* "basse" | "moyenne" | "haute" */
    const char *detail;    /* jamais de donnée personnelle */
} Alerte;

/* Ce qu'on enregistre pour un e-mail (préparé par l'intake). */
typedef struct {
    const char        *message_id;       /* NULL → "" */
    const char        *empreinte;
    const char        *expediteur;
    const char        *expediteur_nom;
    const char        *domaine;
    const char        *objet;
    const char        *extrait;
    const char        *statut;           /* "recu" | "traite" | "a_verifier" | "quarantaine" */
    int64_t            date_envoi;
    int64_t            date_reception;
    unsigned           avertissements;
    const PieceJointe *pieces;
    size_t             nb_pieces;
} EnregistrementEmail;

/* Une ligne de « supmail lister ». */
typedef struct {
    int64_t id;
    int64_t date_reception;
    char   *expediteur;
    char   *objet;
    char   *statut;
    int     nb_pieces;
} ResumeEmail;

typedef struct {
    char   *nom;
    char   *type_declare;
    char   *verdict;
    int64_t taille;
} FichePiece;

typedef struct {
    char   *couche;
    char   *regle;
    char   *gravite;
    char   *detail;
    int64_t date;
} FicheAlerte;

/* Tout ce qu'on sait d'un e-mail (« supmail afficher »). Les textes absents valent "". */
typedef struct {
    int64_t      id, date_envoi, date_reception, cree_le;
    unsigned     avertissements;
    char        *message_id, *empreinte, *expediteur, *expediteur_nom, *domaine, *objet, *extrait, *statut;
    FichePiece  *pieces;
    size_t       nb_pieces;
    FicheAlerte *alertes;
    size_t       nb_alertes;
} FicheEmail;

/* Ouvre la base, la crée au besoin et applique les étapes de schéma qui manquent (migrations.h),
 * même si un autre processus la crée au même moment. SM_ERR_BD si la base vient d'une version
 * plus récente. */
int  stockage_ouvrir(Stockage **s, const char *chemin_bd);
void stockage_fermer(Stockage *s);   /* accepte NULL */

/* Temps d'attente quand la base est occupée par un autre processus (5000 ms par défaut). */
void stockage_definir_delai_attente(Stockage *s, int ms);

int stockage_existe(Stockage *s, const char *message_id, const char *empreinte, int *existe);

/* Enregistre l'e-mail, ses pièces jointes et ses alertes en une seule transaction.
 * SM_ERR_DOUBLON si (message_id, empreinte) existe déjà ; SM_ERR_BD sinon (rien n'est écrit). */
int stockage_enregistrer(Stockage *s, const EnregistrementEmail *e, const Alerte *alertes,
                         size_t nb_alertes, int64_t *id);

/* Les n derniers e-mails (le plus récent d'abord), alloués dans l'arène. */
int stockage_lister(Stockage *s, int n, Arene *a, ResumeEmail **res, size_t *nb);

/* Fiche complète, allouée dans l'arène. SM_ERR_INTROUVABLE si l'identifiant n'existe pas. */
int stockage_obtenir(Stockage *s, int64_t id, Arene *a, FicheEmail **fiche);

#endif
