/*
 * empreinte.h — empreinte d'un e-mail, pour ne jamais l'enregistrer deux fois.
 *
 * On ne prend pas l'empreinte du fichier brut : la macro écrit une frontière
 * MIME aléatoire, donc deux exports du même e-mail n'ont pas les mêmes octets,
 * et une copie exportée d'Outlook Web diffère partout. On hache plutôt les
 * champs qui identifient le message (conception §7.5) :
 *
 *   "supmail-empreinte-v2\n"
 *   message_id en minuscules "\n"
 *   date d'envoi analysée, en secondes UTC (ex. "1795093500") ; si elle est absente ou illisible,
 *     le texte de l'en-tête Date, blancs réduits "\n"
 *   adresse de l'expéditeur en minuscules "\n"
 *   objet décodé, blancs réduits (sans blancs autour, chaque suite de blancs → une espace) "\n"
 *   pour chaque pièce jointe, triées par nom : nom "\t" taille "\n"
 *     (sauf l'invitation.ics en text/calendar que la macro régénère à chaque capture)
 *   si message_id est vide : "contenu\n" texte "\n" html "\n" octets de toutes les pièces jointes
 *
 * La v2 (revue de la phase 1) ne dépend plus du pliage des en-têtes Date et Subject ni de
 * l'écriture de la date : la macro et un export Outlook Web du même e-mail donnent la même
 * empreinte. Les lignes déjà enregistrées gardent leur empreinte v1 (elle ne se recalcule pas
 * sans le fichier d'origine) : l'intake cherche aussi la clé v1 quand la v2 est inconnue
 * (traitement.h), si bien qu'une base d'avant la v2 reconnaît encore ses doublons. De même, les
 * lignes v2 d'une Date sans fuseau, lue en UTC avant PH1-date-sans-fuseau, sont cherchées sous
 * leur ancienne clé (empreinte_calculer_utc).
 *
 * La clé unique d'un e-mail est le couple (message_id, empreinte).
 */
#ifndef SUPMAIL_EMPREINTE_H
#define SUPMAIL_EMPREINTE_H

#include <stddef.h>
#include <stdint.h>

#include "mime/email.h"

/* Empreinte canonique (64 caractères hexadécimaux). SM_OK ou SM_ERR_MEMOIRE. */
int empreinte_calculer(const Email *e, char hex[65]);

/* Empreinte v1, celle des lignes enregistrées avant la v2 : comme la v2, avec la ligne
 * "supmail-empreinte-v1", l'en-tête Date brut (pliage compris), l'objet décodé tel quel et toutes
 * les pièces jointes (invitation.ics comprise). SM_OK ou SM_ERR_MEMOIRE. */
int empreinte_calculer_v1(const Email *e, char hex[65]);

/* Empreinte v2 des lignes enregistrées quand une Date sans fuseau se lisait en UTC (avant
 * PH1-date-sans-fuseau, qui la lit à l'heure de Tunis) : la v2 avec la date d'envoi + 3600 s.
 * SM_ERR_INTROUVABLE si la Date écrit un fuseau ou ne se lit pas (la clé n'a pas changé) ;
 * sinon SM_OK ou SM_ERR_MEMOIRE. */
int empreinte_calculer_utc(const Email *e, char hex[65]);

/*
 * Empreinte du contenu (64 caractères hexadécimaux), enregistrée avec l'e-mail (schéma v3) : quand
 * un e-mail arrive avec une empreinte déjà connue, elle dit s'il s'agit vraiment du même e-mail ou
 * d'une copie forgée qui reprend les champs d'une diffusion (Message-ID, date, expéditeur, objet,
 * noms et tailles des pièces) avec un autre corps, d'autres pièces ou une autre réunion.
 * SHA-256 de :
 *
 *   "supmail-contenu-v1\n"
 *   texte, blancs réduits (espaces, tabulations, fins de ligne, espaces insécables) "\n"
 *   HTML transformé en texte (html_texte.h : balises retirées, entités décodées), blancs réduits "\n"
 *   pour chaque pièce jointe, triées comme pour l'empreinte :
 *     - l'invitation.ics (text/calendar) que la macro régénère : pas ses octets, mais les champs
 *       utiles de ses réunions tels que les lit ics_analyser avec la méthode annoncée par le
 *       Content-Type : "invitation\t" lue|limite|illisible "\t" nombre "\n", puis pour chaque
 *       VEVENT : "uid\t" UID "\n" exception "\t" occurrence "\t" SEQUENCE "\t" annule "\t" début
 *       "\t" fin "\t" journée "\n" "titre\t" SUMMARY "\n" "lieu\t" LOCATION "\n" ;
 *     - toute autre pièce : nom "\t" taille "\n" octets "\n".
 *
 * Les deux corps comptent : Outlook affiche le HTML, un texte identique ne suffit pas. Réencoder un
 * corps (base64, quoted-printable, entités, fins de ligne) ne change rien ; la macro et un export
 * d'Outlook Web du même e-mail donnent la même empreinte du contenu (fixtures 07 et 16) tant
 * qu'Outlook n'a pas reformulé le texte. Une recapture dont l'invitation.ics ne diffère que par la
 * réponse de l'étudiant (PARTSTAT), DTSTAMP ou des propriétés non lues garde la même empreinte du
 * contenu ; une réunion déplacée entre deux captures (la macro relit le rendez-vous du calendrier)
 * donne un contenu différent. SM_OK ou SM_ERR_MEMOIRE.
 */
int empreinte_contenu(const Email *e, char hex[65]);

/*
 * Clé d'une copie au contenu différent (doublon_different, traitement.h) : SHA-256 de
 *   "supmail-variante-v1\n" empreinte "\n" empreinte_contenu
 * La copie est enregistrée sous cette clé, avec le même Message-ID : la redéposer donne la même
 * clé (doublon), une troisième version en donne une autre.
 */
void empreinte_variante(const char *empreinte, const char *contenu, char hex[65]);

/* SHA-256 des octets bruts (e-mail illisible mis en quarantaine). */
void empreinte_brute(const unsigned char *donnees, size_t n, char hex[65]);

/* SHA-256 de "trop-gros\n<nom>\n<taille>" (fichier trop gros pour être lu). */
void empreinte_trop_gros(const char *nom, uint64_t taille, char hex[65]);

#endif
