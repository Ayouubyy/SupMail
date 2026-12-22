/*
 * cli.h — interface en ligne de commande de SupMail.
 *
 *   supmail [--donnees DOSSIER] <commande> [arguments]
 *
 *   surveiller [--conserver] [--port N] [--sans-web] [--sans-ia]
 *                              traite le dossier de dépôt toutes les secondes et sert le tableau
 *                              de bord sur http://127.0.0.1:N (8080 par défaut) dans la même
 *                              boucle (serveur_poll par tranches de 100 ms) ; --sans-web : sans
 *                              tableau de bord
 *   tableau [--port N]         sert le tableau de bord seul (sans verrou : une surveillance
 *                              --sans-web peut tourner à côté)
 *   importer [--sans-ia] <dossier>
 *                              copie les .eml d'un dossier dans le dépôt et les traite
 *   lister [-n N]              derniers e-mails : statut, catégorie, confiance, événements,
 *                              justification
 *   afficher <id>              un e-mail : classement, pièces jointes, alertes, événements
 *   analyser <fichier.eml>     analyse un fichier sans rien enregistrer
 *   exporter-ics <fichier>     écrit les événements actifs dans un calendrier .ics (export_ics.h)
 *   resume [--jour AAAA-MM-JJ] résumé du jour (GET /api/resume, lu dans la même base) : e-mails
 *                              reçus par catégorie, examens et devoirs des 7 jours
 *   reclasser                  classe avec les règles actives les e-mails enregistrés sans
 *                              classement (objet, expéditeur et extrait enregistrés)
 *   evaluer [--sans-ia] [--rapport <fichier.md>] <dossier>
 *                              précision des règles seules, de l'IA seule et du mode combiné sur
 *                              un jeu étiqueté (cli/evaluation.h), rien n'est enregistré
 *   mesurer [--sans-ia] <dossier>
 *                              temps par e-mail et pic de mémoire sur les .eml du dossier
 *
 * Port : 1024 à 65535, ou 0 (port libre choisi par le système, l'adresse est affichée). Les ports
 * privilégiés (dont 80) sont refusés avant tout (code 2). Un port déjà pris, ou refusé par
 * serveur_demarrer, donne un message en français (code 1). Ctrl+C arrête proprement : le serveur
 * est fermé, la base et le verrou rendus.
 * --sans-ia : classement par les règles seules, sans llama-server ni réglages ia_* (agents_ia.h ;
 * sinon, réglages ia_url et ia_active relus à chaque e-mail, client sur la boucle du tableau de
 * bord pour « surveiller »).
 * Tout texte venu d'un e-mail passe par util/terminal.h avant d'être écrit.
 */
#ifndef SUPMAIL_CLI_H
#define SUPMAIL_CLI_H

#include <stdio.h>

#include "web/serveur.h"

/* Exécute la commande ; renvoie le code de sortie (0 succès, 1 erreur, 2 mauvaise utilisation). */
int cli_executer(int argc, char **argv, FILE *sortie, FILE *erreurs);

/*
 * Pour les tests : crochet appelé à chaque tranche d'attente de « surveiller » et « tableau »
 * (100 ms environ), avec le serveur web (NULL avec --sans-web). Un retour non nul arrête la
 * commande comme Ctrl+C. NULL : aucun crochet (défaut).
 */
typedef int (*CliCrochet)(void *contexte, ServeurWeb *serveur);
void cli_definir_crochet(CliCrochet crochet, void *contexte);

#endif
