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

/*
 * Marque des copies faites par « supmail importer » (F4). Les en-têtes X-SupMail-* ne sont fiables
 * que dans un fichier écrit par la macro, qui retire ceux venus de l'extérieur. Un .eml importé
 * vient de n'importe où : l'import ajoute cette ligne en tête de sa copie (le fichier source n'est
 * jamais modifié). mime_analyser la retire avant l'analyse (elle ne fait pas partie de l'e-mail),
 * met Email.importe à 1, ignore alors tous les en-têtes X-SupMail-* (Recu, Entetes, PJ-Ignoree,
 * Corps) et pose AV_X_SUPMAIL_IGNORES s'il y en avait. Un fichier qui commence par cette ligne est
 * donc toujours traité comme importé : c'est le sens sûr.
 */
#define MIME_MARQUE_IMPORT "X-SupMail-Origine: import\r\n"

/* Ligne qui précède, dans Email.texte_inclus, le texte de chaque message transféré. */
#define MIME_SEPARATEUR_TRANSFERE "---------- Message transf\xC3\xA9r\xC3\xA9 ----------"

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
    char                *methode;       /* text/calendar seulement : paramètre method du
                                           Content-Type, en majuscules ASCII (« REQUEST »,
                                           « CANCEL ») ; NULL sinon, ou s'il est absent ou vide */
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
    int64_t      date_reception;   /* X-SupMail-Recu (fichier de la macro), sinon 0 : l'intake prend
                                      alors Received:, puis Date, puis l'heure courante */
    char        *texte;            /* corps texte en UTF-8, NULL si absent */
    char        *html;             /* corps HTML en UTF-8 (brut), NULL si absent */
    char        *texte_inclus;     /* texte des messages transférés (message/rfc822, décodés sur un
                                      niveau) : pour chacun, la ligne MIME_SEPARATEUR_TRANSFERE puis
                                      son texte (ou son HTML converti) ; NULL s'il n'y en a pas.
                                      Texte BRUT : un texte caché du HTML transféré y reste. Ce n'est
                                      pas ce qui est enregistré : l'extrait vient du pare-feu
                                      d'extraction (securite.h), qui relit les messages transférés. */
    PieceJointe *pieces;
    size_t       nb_pieces;
    int          profondeur_max;   /* nombre de multiparts imbriqués */
    unsigned     avertissements;   /* champ de bits AV_* (avertissements.h) */
    int          importe;          /* 1 : copie faite par « supmail importer » (voir MIME_MARQUE_IMPORT) */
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
