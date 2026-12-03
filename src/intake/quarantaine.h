/*
 * quarantaine.h — copie nettoyée d'un e-mail mis en quarantaine par une couche de sécurité
 * (cahier des charges §9, plan de la phase 2).
 *
 * quarantaine/<nom> (ou le premier nom libre, voir quarantaine_nom) reçoit, au lieu du fichier
 * d'origine :
 *   - les en-têtes de premier niveau de l'original (sauf MIME-Version, Content-Type,
 *     Content-Transfer-Encoding et Content-Disposition, réécrits), repliés à 998 octets au plus,
 *     plus « X-SupMail-Quarantaine: copie-nettoyee; pieces-retirees=N » ; la marque d'import en
 *     tête si l'original était une copie importée ;
 *   - les corps texte et HTML (UTF-8, base64) ;
 *   - les pièces jointes de l'e-mail dont le verdict n'est pas « bloque ». Une pièce d'un message
 *     transféré voyage dans son message, dont le verdict est le plus grave de ses pièces
 *     (securite.h) : elle n'est pas réécrite à part. Une pièce retirée est remplacée par une
 *     note text/plain « <nom>.supmail-retiree.txt » qui donne son nom, sa taille, son empreinte
 *     SHA-256 et la raison du verdict.
 * Rien de ce qui vient de l'e-mail ne peut casser la structure de la copie : noms en paramètres
 * RFC 2231, type annoncé et Content-ID gardés seulement s'ils sont sûrs, corps en base64, message
 * transféré écrit tel quel avec une frontière qu'il ne contient pas. Le fichier d'origine n'est
 * pas gardé : l'e-mail reste dans Outlook (ou dans le dossier importé).
 */
#ifndef SUPMAIL_QUARANTAINE_H
#define SUPMAIL_QUARANTAINE_H

#include "mime/email.h"
#include "security/securite.h"
#include "util/chaine.h"

/* Écrit la copie dans sortie (vidée d'abord). r est le rapport de securite_analyser pour e.
 * SM_OK, SM_ERR_ARGUMENT, SM_ERR_MEMOIRE. */
int quarantaine_copie(const Email *e, const RapportSecurite *r, Chaine *sortie);

/*
 * Noms dans quarantaine/ (revue) : un fichier de la quarantaine n'est JAMAIS remplacé ni supprimé.
 * Deux e-mails déposés sous le même nom (deux téléchargements « message.eml ») gardent chacun leur
 * fichier : <nom>, puis <base>-2<.ext>, <base>-3<.ext>… (« facture.eml » → « facture-2.eml »),
 * QUARANTAINE_NOMS_MAX noms essayés au plus. Un nom pris par n'importe quelle entrée (fichier,
 * dossier) est sauté.
 */
#define QUARANTAINE_NOMS_MAX 1000

/* Chemin du rang-ième nom essayé pour nom dans dossier (rang 1 : dossier/nom). malloc ; NULL si la
 * mémoire manque ou si rang vaut 0. */
char *quarantaine_nom(const char *dossier, const char *nom, unsigned rang);

/* Écrit la copie dans un fichier NEUF de dossier (création exclusive, au premier nom libre), puis
 * la force sur le disque avec son entrée de dossier (pf_synchroniser, pf_synchroniser_dossier)
 * avant de rendre la main : l'appelant peut ensuite retirer l'original sans risquer, après une
 * coupure de courant, une copie vide. *chemin (malloc) reçoit le fichier créé ; l'appelant le
 * retire lui-même s'il renonce (c'est le seul fichier qu'il ait le droit de supprimer). En cas
 * d'échec, *chemin vaut NULL et rien n'est laissé : seul un fichier que cet appel a créé est
 * retiré.
 * SM_OK, SM_ERR_ARGUMENT, SM_ERR_MEMOIRE, SM_ERR_ES (aucun nom libre, dossier absent, écriture). */
int quarantaine_ecrire(const char *dossier, const char *nom, const Email *e, const RapportSecurite *r,
                       char **chemin);

/* Déplace le fichier source dans dossier, au premier nom libre (pf_renommer : atomique, ne
 * remplace rien). *chemin (malloc, peut être NULL) reçoit le nouveau chemin.
 * SM_OK, SM_ERR_ARGUMENT, SM_ERR_MEMOIRE, SM_ERR_ES. */
int quarantaine_deplacer(const char *source, const char *dossier, const char *nom, char **chemin);

#endif
