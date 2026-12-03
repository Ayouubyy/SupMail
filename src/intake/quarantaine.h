/*
 * quarantaine.h — copie nettoyée d'un e-mail mis en quarantaine par une couche de sécurité
 * (cahier des charges §9, plan de la phase 2).
 *
 * quarantaine/<nom> reçoit, au lieu du fichier d'origine :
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

/* Écrit la copie dans le fichier chemin (créé ou remplacé). SM_OK, SM_ERR_ARGUMENT,
 * SM_ERR_MEMOIRE, SM_ERR_ES. */
int quarantaine_ecrire(const char *chemin, const Email *e, const RapportSecurite *r);

#endif
