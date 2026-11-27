/*
 * email.h — un e-mail analysé.
 *
 * mime_analyser() lit un fichier .eml (en-têtes, arbre MIME, corps, pièces
 * jointes) et produit un Email dont toute la mémoire vit dans une arène :
 * un seul email_liberer() rend tout. Le fichier source peut être libéré
 * dès le retour de mime_analyser().
 */
#ifndef SUPMAIL_EMAIL_H
#define SUPMAIL_EMAIL_H

#include <stddef.h>
#include <stdint.h>

#include "mime/entetes.h"
#include "util/arene.h"
#include "util/chaine.h"

#define MIME_PROFONDEUR_MAX 10    /* multiparts imbriqués (cahier des charges §7.1) */
#define MIME_PARTIES_MAX    500   /* parties « feuilles » */
#define MIME_ENTITES_MAX    1000  /* entités en tout (feuilles + multiparts) */

typedef struct {
    char                *nom;           /* décodé, UTF-8, ou "sans_nom_N" */
    char                *type_declare;  /* ex. "application/pdf", en minuscules (type annoncé, pas vérifié) */
    char                *content_id;    /* sans < >, NULL si absent */
    int                  en_ligne;      /* Content-Disposition: inline */
    const unsigned char *donnees;       /* octets décodés */
    size_t               taille;
} PieceJointe;

typedef struct {
    Arene       *arene;
    BlocEntetes  entetes;          /* en-têtes de premier niveau, dépliés, dans l'ordre */
    char        *message_id;       /* sans < >, "" si absent */
    char        *de_nom;           /* "" si aucun From exploitable */
    char        *de_adresse;
    char        *domaine;
    char        *objet;            /* décodé, "" si absent */
    int64_t      date_envoi;       /* UTC, 0 si absente ou invalide */
    int64_t      date_reception;   /* X-SupMail-Recu, sinon 0 */
    char        *texte;            /* corps texte en UTF-8, NULL si absent */
    char        *html;             /* corps HTML en UTF-8 (brut), NULL si absent */
    PieceJointe *pieces;
    size_t       nb_pieces;
    int          profondeur_max;   /* nombre de multiparts imbriqués */
    unsigned     avertissements;   /* champ de bits AV_* (avertissements.h) */
} Email;

/*
 * Analyse n octets.
 *   SM_OK : *email est complet.
 *   SM_ERR_FORMAT : pas de bloc d'en-têtes ; *email = NULL.
 *   SM_ERR_PROFONDEUR / SM_ERR_LIMITE : *email est partiel (en-têtes et identité remplis,
 *     aucun corps ni pièce jointe) ; l'appelant le libère.
 *   SM_ERR_MEMOIRE : *email = NULL.
 */
int mime_analyser(const unsigned char *src, size_t n, Email **email);

/* Libère l'e-mail et toute sa mémoire (accepte NULL). */
void email_liberer(Email *e);

/* Résumé texte d'un résultat d'analyse (format des fichiers .attendu du dossier tests/fixtures). */
void email_resumer(const Email *e, int code, Chaine *sortie);

#endif
