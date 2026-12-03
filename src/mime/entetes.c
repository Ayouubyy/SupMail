/* entetes.c — lecture d'un bloc d'en-têtes (voir entetes.h). */
#include "mime/entetes.h"
#include "util/chaine.h"
#include "util/erreurs.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* Une ligne du texte : [debut, debut + longueur), sans le CR ni le LF final. */
typedef struct {
    const char *debut;
    size_t      longueur;
    size_t      suivante;   /* position de la ligne suivante */
} Ligne;

static Ligne lire_ligne(const char *src, size_t n, size_t pos)
{
    Ligne l;
    l.debut = src + pos;
    const char *lf = memchr(src + pos, '\n', n - pos);
    size_t fin = lf ? (size_t)(lf - src) : n;
    l.suivante = lf ? fin + 1 : n;
    if (fin > pos && src[fin - 1] == '\r')
        fin--;
    l.longueur = fin - pos;
    return l;
}

static int est_blanc(char c)
{
    return c == ' ' || c == '\t';
}

/* Le nom (lg octets) commence-t-il par « Content- », casse ignorée ? */
static int nom_content(const char *nom, size_t lg)
{
    static const char prefixe[] = "content-";
    if (lg < sizeof prefixe - 1)
        return 0;
    for (size_t i = 0; i < sizeof prefixe - 1; i++)
        if (tolower((unsigned char)nom[i]) != prefixe[i])
            return 0;
    return 1;
}

/* Longueur du nom de champ au début de la ligne, 0 si ce n'est pas un champ. *deux_points reçoit
 * la position du ':'. Forme obsolète (RFC 5322 §4.5) : des blancs entre le nom et le deux-points
 * (« Subject : x ») ; ils ne font pas partie du nom. Elle vaut pour tout nom si obsolete_partout
 * (en-têtes d'un e-mail ou d'un message transféré), sinon (partie MIME) seulement pour Content-* :
 * « Remarque : la salle change » en tête d'une partie sans en-têtes est du texte, pas un champ. */
static size_t longueur_nom(const Ligne *l, int obsolete_partout, size_t *deux_points)
{
    size_t i = 0;
    while (i < l->longueur) {
        unsigned char c = (unsigned char)l->debut[i];
        if (c == ':')
            break;
        if (c < 33 || c > 126)
            break;
        i++;
    }
    size_t nom = i;
    while (i < l->longueur && est_blanc(l->debut[i]))
        i++;
    if (nom == 0 || i >= l->longueur || l->debut[i] != ':')
        return 0;
    if (i > nom && !obsolete_partout && !nom_content(l->debut, nom))
        return 0;
    *deux_points = i;
    return nom;
}

/* Champ en cours de construction. */
typedef struct {
    const char *nom;
    size_t      lg_nom;
    Chaine      valeur;
} Champ;

/* Copie le champ terminé dans le tableau temporaire (valeur sans blancs autour). */
static int terminer_champ(Arene *a, Champ *c, Entete *tableau, size_t *nb)
{
    const char *v = c->valeur.donnees;
    size_t lg = c->valeur.taille;
    while (lg > 0 && est_blanc(*v)) {
        v++;
        lg--;
    }
    while (lg > 0 && est_blanc(v[lg - 1]))
        lg--;
    tableau[*nb].nom = arene_strndup(a, c->nom, c->lg_nom);
    tableau[*nb].valeur = arene_strndup(a, v, lg);
    if (tableau[*nb].nom == NULL || tableau[*nb].valeur == NULL)
        return SM_ERR_MEMOIRE;
    (*nb)++;
    return SM_OK;
}

int entetes_analyser(Arene *a, const char *src, size_t n, int exiger_un_champ,
                     BlocEntetes *bloc, size_t *debut_corps)
{
    bloc->liste = NULL;
    bloc->nb = 0;
    *debut_corps = n;

    /* Tableau temporaire, recopié dans l'arène à la fin. */
    Entete *tableau = malloc(ENTETES_CHAMPS_MAX * sizeof *tableau);
    if (tableau == NULL)
        return SM_ERR_MEMOIRE;
    size_t nb = 0;
    Champ courant;
    courant.nom = NULL;
    chaine_init(&courant.valeur);
    int code = SM_OK;
    size_t pos = 0;

    /* Ligne « From » d'un fichier mbox (mais « From : x » est un champ, en forme obsolète). Seulement
     * en tête d'un e-mail : dans une partie MIME, « From now on… » est la première ligne du texte. */
    size_t deux_points = 0;
    if (exiger_un_champ && n >= 5 && memcmp(src, "From ", 5) == 0) {
        Ligne premiere = lire_ligne(src, n, 0);
        if (longueur_nom(&premiere, 1, &deux_points) == 0)
            pos = premiere.suivante;
    }

    while (pos < n) {
        Ligne l = lire_ligne(src, n, pos);
        if (l.longueur == 0) {               /* ligne vide : fin des en-têtes */
            *debut_corps = l.suivante;
            break;
        }
        if (est_blanc(l.debut[0])) {         /* continuation du champ précédent */
            if (courant.nom != NULL) {
                if (courant.valeur.taille + l.longueur > ENTETES_LIGNE_MAX) {
                    code = SM_ERR_LIMITE;
                    break;
                }
                chaine_ajouter(&courant.valeur, l.debut, l.longueur);
            }
            pos = l.suivante;
            continue;
        }
        size_t lg_nom = longueur_nom(&l, exiger_un_champ, &deux_points);
        if (lg_nom == 0) {                   /* ligne qui n'est pas un champ */
            if (courant.nom == NULL && nb == 0) {
                if (exiger_un_champ)
                    code = SM_ERR_FORMAT;
                else
                    *debut_corps = pos;      /* partie sans en-têtes : le corps commence ici */
                break;
            }
            pos = l.suivante;
            continue;
        }
        if (courant.nom != NULL) {
            code = terminer_champ(a, &courant, tableau, &nb);
            if (code != SM_OK)
                break;
        }
        if (nb >= ENTETES_CHAMPS_MAX) {
            code = SM_ERR_LIMITE;
            break;
        }
        courant.nom = l.debut;
        courant.lg_nom = lg_nom;
        chaine_vider(&courant.valeur);
        if (l.longueur - deux_points - 1 > ENTETES_LIGNE_MAX) {
            code = SM_ERR_LIMITE;
            break;
        }
        chaine_ajouter(&courant.valeur, l.debut + deux_points + 1, l.longueur - deux_points - 1);
        pos = l.suivante;
    }

    if (code == SM_OK && courant.nom != NULL)
        code = terminer_champ(a, &courant, tableau, &nb);
    if (code == SM_OK && courant.valeur.echec)
        code = SM_ERR_MEMOIRE;
    if (code == SM_OK && exiger_un_champ && nb == 0)
        code = SM_ERR_FORMAT;

    if (code == SM_OK && nb > 0) {
        bloc->liste = arene_alloc_tableau(a, nb, sizeof *bloc->liste);
        if (bloc->liste == NULL) {
            code = SM_ERR_MEMOIRE;
        } else {
            memcpy(bloc->liste, tableau, nb * sizeof *tableau);
            bloc->nb = nb;
        }
    }
    chaine_liberer(&courant.valeur);
    free(tableau);
    return code;
}

/* Comparaison ASCII sans tenir compte de la casse. */
static int noms_egaux(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
        a++;
        b++;
    }
    return *a == *b;
}

const char *entetes_trouver(const BlocEntetes *b, const char *nom)
{
    for (size_t i = 0; i < b->nb; i++)
        if (noms_egaux(b->liste[i].nom, nom))
            return b->liste[i].valeur;
    return NULL;
}

const char *entetes_trouver_ieme(const BlocEntetes *b, const char *nom, size_t rang)
{
    for (size_t i = 0; i < b->nb; i++)
        if (noms_egaux(b->liste[i].nom, nom) && rang-- == 0)
            return b->liste[i].valeur;
    return NULL;
}

size_t entetes_compter(const BlocEntetes *b, const char *nom)
{
    size_t total = 0;
    for (size_t i = 0; i < b->nb; i++)
        if (noms_egaux(b->liste[i].nom, nom))
            total++;
    return total;
}
