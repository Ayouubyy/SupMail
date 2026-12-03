/*
 * extraction.h — pare-feu d'extraction (cahier des charges §7.3).
 *
 * Construit le texte d'un e-mail qui sera masqué (§7.5, masquage_extrait), coupé à 1 500
 * caractères, enregistré puis montré à l'IA. Dans l'ordre :
 *   1. texte caché retiré du HTML : display:none, attribut hidden, mso-hide:all,
 *      visibility:hidden, opacity:0, police de moins de 3 px (font-size, font, <font size=0>),
 *      couleur égale (ou presque) à celle du fond, ou transparente (color, bgcolor, background,
 *      <font color>, <body text>), bloc de 2 px de haut ou de large au plus dont le contenu
 *      ne déborde pas (overflow autre que visible), clip:rect() vide sur un élément
 *      positionné, transform:scale(0), texte rejeté hors de l'écran (text-indent, left/top,
 *      margin-left/margin-top très négatifs) ; styles en ligne et
 *      règles des blocs <style> : seul le dernier composé d'un sélecteur est vérifié (balise,
 *      *, .classe, #id, [class~=…], [id=…] et leurs combinaisons, listes « a, b ») ; une règle
 *      sous un combinateur, avec une pseudo-classe ou un autre attribut, ou dans un bloc
 *      @media, @supports… conditionnel, est « approchée » : on n'en garde que ce qui cache,
 *      jamais ce qui ferait réapparaître du texte, et ses couleurs seulement si elles sont
 *      transparentes ; les blocs @media de taille, d'orientation, de thème (clair ou
 *      sombre) ou d'impression sont ignorés, comme les sélecteurs :hover, ::before… ;
 *      commentaires HTML retirés, commentaires conditionnels d'Outlook compris. Au-delà de
 *      512 éléments imbriqués, ou d'un budget de 2^24 comparaisons de règles par document,
 *      la suite est tenue pour cachée (l'analyse reste linéaire sur une entrée hostile) ;
 *      un élément qui dépasse les limites de la lecture des styles (plus de 4 096 règles,
 *      64 règles qui s'appliquent, 32 classes) est tenu pour caché, comme la suite d'une
 *      balise dont une valeur entre guillemets n'est jamais fermée (le navigateur n'en
 *      affiche rien) ;
 *   2. caractères invisibles retirés : largeur nulle, contrôles bidi, tiret conditionnel,
 *      sélecteurs de variante, caractères « tag », caractères de contrôle ; espaces
 *      spéciales ramenées à l'espace ;
 *   3. caractères sosies ramenés à l'alphabet latin : pleine chasse, alphanumériques
 *      mathématiques, lettres cerclées ou encadrées, petites capitales, symboles
 *      lettres (ℯ, ℓ…), ligatures (ﬁ) ; cyrillique, grec et arménien seulement dans un mot
 *      qui contient aussi du latin, ou dont toutes les lettres ont un sosie latin (un mot
 *      russe ordinaire reste intact) ; chiffres arabes orientaux ramenés à 0–9 ; les lettres
 *      en exposant, en indice ou modificatives (« Mᵐᵉ », « 1ᵉʳ ») restent dans le texte mais
 *      sont ramenées dans la forme de comparaison ;
 *   4. formules d'injection connues (français et anglais, liste dans formules_injection.inc)
 *      cherchées sans tenir compte de la casse, des accents, des sosies ni des caractères
 *      invisibles, dans le texte visible, le texte caché, les commentaires, le texte visible
 *      et caché mêlés, la partie texte quand le HTML est préféré, les messages transférés,
 *      l'objet, les noms de pièces jointes et le texte encodé en caractères invisibles :
 *      l'e-mail est marqué, pas seulement nettoyé.
 *
 * Quand l'e-mail a un corps HTML, le texte vient du HTML nettoyé (la partie texte d'une
 * capture par la macro est le rendu du HTML par Outlook, texte caché compris) ; la partie
 * texte n'est prise que si le HTML ne contient aucun texte, ni visible ni caché (HTML fait
 * d'une seule image, par exemple). Le texte des messages transférés suit, chacun après la
 * ligne MIME_SEPARATEUR_TRANSFERE, comme dans extrait_construire ; mais chaque pièce
 * message/rfc822 est relue (mime_analyser) et son corps passe par les mêmes étapes que celui
 * de l'e-mail (HTML préféré, texte caché retiré) : texte_inclus, qui préfère la partie texte
 * et garde le texte caché du HTML, n'est pas montré (il reste cherché à l'étape 4). Un message
 * transféré dans un message transféré est lu (texte caché, formules) mais pas montré, comme
 * dans texte_inclus ; un message transféré illisible (sans en-têtes, limites de l'analyse
 * MIME) n'est pas montré et compte comme un passage caché. Le texte rendu est de l'UTF-8
 * valide (octets invalides → U+FFFD).
 *
 * Alertes, couche "extraction" ; le détail ne cite jamais le texte de l'e-mail (seulement
 * des nombres, des libellés fixes et des noms de zones) :
 *   texte_cache    basse    passages de texte caché retirés (et comment ils étaient cachés)
 *   invisibles     basse    caractères invisibles retirés à l'intérieur de mots latins,
 *                           caractères « tag », suites de sélecteurs de variante, forçages
 *                           de sens d'écriture (U+202D, U+202E)
 *   confusables    basse    caractères sosies ramenés au latin
 *   injection      moyenne  une seule alerte : la première formule trouvée et les zones
 *
 * Seul TexteNettoye.suspect doit rendre l'e-mail suspect (et forcer la catégorie SUSPECT) :
 * une alerte basse seule (texte caché d'une lettre d'information, lettres grasses
 * mathématiques, tiret conditionnel) est une information, pas un indice d'attaque.
 */
#ifndef SUPMAIL_EXTRACTION_H
#define SUPMAIL_EXTRACTION_H

#include <stddef.h>

#include "mime/email.h"
#include "security/rapport.h"
#include "util/arene.h"

typedef struct {
    char       *texte;               /* corps nettoyé (arène), sans blancs autour, pas coupé */
    char       *objet;               /* objet nettoyé, sur une seule ligne ("" s'il n'y en a pas) */
    char      **noms_pieces;         /* noms de pièces jointes nettoyés (une ligne chacun) */
    size_t      nb_pieces;           /* = e->nb_pieces ; noms_pieces vaut NULL si 0 */
    int         texte_cache_retire;  /* passages de texte caché (non blanc) retirés du HTML, de
                                        l'e-mail et des messages transférés */
    int         injection;           /* nombre de zones où une formule d'injection a été trouvée */
    const char *formule;             /* libellé (statique) de la première formule, NULL si aucune */
    int         confusables;         /* caractères sosies ramenés à l'alphabet latin */
    int         invisibles;          /* caractères invisibles suspects retirés (voir plus haut) */
    int         suspect;             /* 1 : formule d'injection trouvée (injection > 0), ou texte
                                        montré qui porte des caractères « tag » (hors drapeau)
                                        ou des forçages de sens d'écriture ; voir plus haut */
} TexteNettoye;

/*
 * Nettoie l'e-mail (voir plus haut). alertes peut être NULL. Toute la mémoire rendue vit
 * dans l'arène a. SM_OK, ou SM_ERR_MEMOIRE (*out est alors remis à zéro, aucune alerte).
 */
int extraction_nettoyer(Arene *a, const Email *e, TexteNettoye *out, ListeAlertes *alertes);

/*
 * Étapes 2 et 3 sur un texte UTF-8 quelconque (octets invalides → U+FFFD). une_ligne : les
 * sauts de ligne et tabulations deviennent des espaces, les blancs sont réduits et retirés
 * autour (objet, nom de fichier, nom affiché). *confusables et *invisibles (si non NULL)
 * sont augmentés du nombre de caractères concernés. texte NULL → "". NULL si mémoire
 * insuffisante.
 */
char *extraction_nettoyer_texte(Arene *a, const char *texte, int une_ligne, int *confusables,
                                int *invisibles);

/*
 * Forme de comparaison d'un texte UTF-8 : sosies ramenés au latin (sans condition de mot),
 * accents retirés (latin-1, latin étendu A, B et additionnel, accents combinants), minuscules ;
 * lettres et chiffres gardés, « : » gardé (entouré d'espaces),
 * sauts de ligne gardés (un seul à la suite), tout le reste devient une espace (une seule à
 * la suite, aucune autour d'un saut de ligne ni aux bouts) ; caractères invisibles ignorés.
 * Ex. « Ѕcolarité SUP'COM » → « scolarite sup com ». texte NULL → "". NULL si mémoire
 * insuffisante. Utile aussi à la couche 7.4 (noms affichés).
 */
char *extraction_normaliser(Arene *a, const char *texte);

/*
 * Cherche une formule d'injection connue dans un texte UTF-8 quelconque. Renvoie le libellé
 * (chaîne statique, ex. "ignore les instructions") de la première trouvée, ou NULL s'il n'y
 * en a pas (ou si la mémoire manque).
 */
const char *extraction_formule_injection(const char *texte);

#endif
