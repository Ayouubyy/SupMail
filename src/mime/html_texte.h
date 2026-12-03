/*
 * html_texte.h — transforme un corps HTML en texte lisible, et construit
 * l'extrait de 1 500 caractères enregistré pour chaque e-mail.
 *
 * Phase 1 : nettoyage de base. La phase 2 (pare-feu d'extraction, §7.3 du
 * cahier des charges) ajoutera le retrait du texte caché.
 */
#ifndef SUPMAIL_HTML_TEXTE_H
#define SUPMAIL_HTML_TEXTE_H

#include <stddef.h>

#include "mime/email.h"
#include "util/arene.h"

#define EXTRAIT_POINTS_MAX 1500

/*
 * Retire balises et commentaires (commentaires conditionnels d'Outlook compris),
 * ainsi que le contenu de <script>, <style> et <head>. <br>, </p>, </div>, </tr>,
 * <li> et </h1>…</h6> deviennent des sauts de ligne (au plus deux à la suite).
 * Les suites de blancs deviennent une espace. Entités numériques et usuelles
 * décodées (&nbsp; → espace) ; entité inconnue laissée telle quelle. Un « < » dont la
 * balise n'est jamais fermée est gardé comme texte, avec tout ce qui le suit.
 */
char *html_vers_texte(Arene *a, const char *html, size_t n);

/* Texte du corps s'il contient autre chose que des blancs, sinon html_vers_texte(html),
 * sinon "" ; suivi (ligne vide entre les deux) du texte des messages transférés
 * (texte_inclus) ; sans blancs autour, coupé à nb_points_max caractères. */
char *extrait_construire(Arene *a, const Email *e, size_t nb_points_max);

#endif
