/* adresses.c — lecture du champ From (voir adresses.h). */
#include "mime/adresses.h"
#include "mime/avertissements.h"
#include "mime/mots_encodes.h"
#include "util/chaine.h"
#include "util/erreurs.h"

#include <ctype.h>
#include <string.h>

static int est_blanc(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* Position du premier caractère c hors guillemets, crochets <> et parenthèses ; NULL sinon.
 * Si c vaut '<', seuls guillemets et parenthèses comptent. */
static const char *chercher_hors_guillemets(const char *debut, const char *fin, char c)
{
    int guillemets = 0, chevrons = 0, parentheses = 0;
    for (const char *p = debut; p < fin; p++) {
        if (guillemets) {
            if (*p == '\\' && p + 1 < fin)
                p++;
            else if (*p == '"')
                guillemets = 0;
            continue;
        }
        if (*p == '"') {
            guillemets = 1;
        } else if (*p == '(') {
            parentheses++;
        } else if (*p == ')' && parentheses > 0) {
            parentheses--;
        } else if (parentheses == 0 && *p == c && (c == '<' || chevrons == 0)) {
            return p;
        } else if (*p == '<') {
            chevrons++;
        } else if (*p == '>' && chevrons > 0) {
            chevrons--;
        }
    }
    return NULL;
}

/* Nom affiché : guillemets retirés, échappements résolus, blancs autour retirés, RFC 2047 décodé. */
static char *nom_affiche(Arene *a, const char *debut, const char *fin, unsigned *av)
{
    Chaine c;
    chaine_init(&c);
    int guillemets = 0;
    for (const char *p = debut; p < fin; p++) {
        if (*p == '"') {
            guillemets = !guillemets;
            continue;
        }
        if (guillemets && *p == '\\' && p + 1 < fin)
            p++;
        chaine_ajouter_octet(&c, (unsigned char)*p);
    }
    const char *d = c.donnees;
    size_t lg = c.taille;
    while (lg > 0 && est_blanc(*d))
        d++, lg--;
    while (lg > 0 && est_blanc(d[lg - 1]))
        lg--;
    char *brut = arene_strndup(a, d, lg);
    chaine_liberer(&c);
    return brut ? mots_encodes_decoder(a, brut, av) : NULL;
}

/* Remplit adresse et domaine à partir de [debut, fin) ; 0 si ce n'est pas une adresse partie@domaine. */
static int poser_adresse(Arene *a, const char *debut, const char *fin, Adresse *res)
{
    while (debut < fin && est_blanc(*debut))
        debut++;
    while (fin > debut && est_blanc(fin[-1]))
        fin--;
    const char *arobase = NULL;
    for (const char *p = debut; p < fin; p++) {
        if (est_blanc(*p) || *p == '<' || *p == '>' || *p == '"' || *p == ',')
            return 0;
        if (*p == '@')
            arobase = p;
    }
    if (arobase == NULL || arobase == debut || arobase + 1 == fin)
        return 0;
    res->adresse = arene_strndup(a, debut, (size_t)(fin - debut));
    res->domaine = arene_strndup(a, arobase + 1, (size_t)(fin - arobase - 1));
    if (res->adresse == NULL || res->domaine == NULL)
        return 0;
    for (char *p = res->domaine; *p != '\0'; p++)
        *p = (char)tolower((unsigned char)*p);
    for (char *p = res->adresse + (arobase - debut) + 1; *p != '\0'; p++)
        *p = (char)tolower((unsigned char)*p);
    return 1;
}

int adresse_analyser_from(Arene *a, const char *valeur, Adresse *res, unsigned *avert)
{
    res->nom = NULL;
    res->adresse = NULL;
    res->domaine = NULL;
    const char *debut = valeur;
    const char *fin = valeur + strlen(valeur);

    /* Plusieurs adresses séparées par des virgules : on garde la première. */
    const char *virgule = chercher_hors_guillemets(debut, fin, ',');
    if (virgule != NULL) {
        if (memchr(virgule, '@', (size_t)(fin - virgule)) != NULL && avert != NULL)
            *avert |= AV_PLUSIEURS_FROM;
        fin = virgule;
    }

    const char *chevron = chercher_hors_guillemets(debut, fin, '<');
    if (chevron != NULL) {
        const char *ferme = memchr(chevron, '>', (size_t)(fin - chevron));
        if (ferme == NULL || !poser_adresse(a, chevron + 1, ferme, res))
            return SM_ERR_FORMAT;
        res->nom = nom_affiche(a, debut, chevron, avert);
        return res->nom ? SM_OK : SM_ERR_MEMOIRE;
    }

    /* Pas de <> : « a@b » éventuellement suivi d'un commentaire « (Nom) ». */
    const char *paren = memchr(debut, '(', (size_t)(fin - debut));
    const char *fin_adresse = paren ? paren : fin;
    if (!poser_adresse(a, debut, fin_adresse, res))
        return SM_ERR_FORMAT;
    if (paren != NULL) {
        const char *ferme = memchr(paren, ')', (size_t)(fin - paren));
        res->nom = nom_affiche(a, paren + 1, ferme ? ferme : fin, avert);
    } else {
        res->nom = arene_strdup(a, "");
    }
    return res->nom ? SM_OK : SM_ERR_MEMOIRE;
}
