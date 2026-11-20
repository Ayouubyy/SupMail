/*
 * cli.h — interface en ligne de commande de SupMail (phase 1).
 *
 *   supmail [--donnees DOSSIER] <commande> [arguments]
 *
 *   surveiller [--conserver]   traite le dossier de dépôt toutes les secondes
 *   importer <dossier>         copie les .eml d'un dossier dans le dépôt
 *   lister [-n N]              derniers e-mails enregistrés
 *   afficher <id>              un e-mail, ses pièces jointes et ses alertes
 *   analyser <fichier.eml>     analyse un fichier sans rien enregistrer
 */
#ifndef SUPMAIL_CLI_H
#define SUPMAIL_CLI_H

#include <stdio.h>

/* Exécute la commande ; renvoie le code de sortie (0 succès, 1 erreur, 2 mauvaise utilisation). */
int cli_executer(int argc, char **argv, FILE *sortie, FILE *erreurs);

#endif
