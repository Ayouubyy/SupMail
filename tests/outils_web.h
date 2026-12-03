/* outils_web.h — client HTTP des tests (mongoose), dans la boucle d'événements du serveur. */
#ifndef OUTILS_WEB_H
#define OUTILS_WEB_H

#include "util/chaine.h"
#include "web/serveur.h"

/*
 * Envoie « methode chemin » au serveur s avec les en-têtes d'une page du tableau de bord (Host
 * 127.0.0.1:<port>, X-SupMail-Jeton, Content-Type application/json, Content-Length) et le corps
 * (NULL : aucun), puis fait tourner serveur_poll jusqu'à la réponse, 5 s au plus. Renvoie le
 * statut HTTP (0 : aucune réponse) ; le corps de la réponse est ajouté à reponse (peut être NULL).
 */
int mt_http(ServeurWeb *s, const char *methode, const char *chemin, const char *corps, Chaine *reponse);

#endif
