/* expediteur.c — vérification de l'expéditeur, cahier des charges §7.4 (voir expediteur.h). */
#include "security/expediteur.h"
#include "mime/entetes.h"
#include "util/erreurs.h"

#include <string.h>

#define COUCHE "expediteur"

/* Domaine normalisé le plus long accepté (RFC 1035 : 253 caractères). */
#define DOMAINE_MAX 253

static const char *const DOMAINES_DEFAUT[] = { "supcom.tn" };
static const char *const NOMS_DEFAUT[] = {
    "SUP'COM", "Scolarit\xC3\xA9", "Direction des \xC3\xA9tudes", "Direction", "Administration"
};

void expediteur_config_defaut(ConfigExpediteur *c)
{
    c->domaines_confiance = DOMAINES_DEFAUT;
    c->nb_domaines = sizeof DOMAINES_DEFAUT / sizeof DOMAINES_DEFAUT[0];
    c->noms_proteges = NOMS_DEFAUT;
    c->nb_noms = sizeof NOMS_DEFAUT / sizeof NOMS_DEFAUT[0];
}

static char minuscule(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int est_blanc(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* ======================================================================================
 * Authentication-Results (RFC 8601)
 * ====================================================================================== */

typedef enum { J_FIN, J_MOT, J_EGAL, J_POINT_VIRGULE, J_BARRE, J_CHAINE } TypeJeton;

typedef struct {
    const char *p;
    TypeJeton   type;
    const char *debut;   /* J_MOT : premier caractère du mot */
    size_t      lg;
} Lexeur;

/* Passe les blancs, les commentaires (imbriqués, avec échappements, sans récursion) et les
 * parenthèses fermantes orphelines. Un commentaire jamais fermé va jusqu'au bout. */
static void passer_cfws(Lexeur *lx)
{
    for (;;) {
        char c = *lx->p;
        if (est_blanc(c) || c == ')') {
            lx->p++;
        } else if (c == '(') {
            size_t profondeur = 0;
            while (*lx->p != '\0') {
                c = *lx->p++;
                if (c == '\\' && *lx->p != '\0')
                    lx->p++;
                else if (c == '(')
                    profondeur++;
                else if (c == ')' && --profondeur == 0)
                    break;
            }
        } else {
            return;
        }
    }
}

static int est_delimiteur(char c)
{
    return c == '\0' || est_blanc(c) || c == '(' || c == ')' || c == ';' || c == '=' || c == '"'
        || c == '/';
}

static void jeton_suivant(Lexeur *lx)
{
    passer_cfws(lx);
    char c = *lx->p;
    lx->debut = lx->p;
    lx->lg = 0;
    if (c == '\0') {
        lx->type = J_FIN;
    } else if (c == ';') {
        lx->type = J_POINT_VIRGULE;
        lx->p++;
    } else if (c == '=') {
        lx->type = J_EGAL;
        lx->p++;
    } else if (c == '/') {
        lx->type = J_BARRE;
        lx->p++;
    } else if (c == '"') {
        /* Chaîne entre guillemets (avec échappements) ; jamais fermée : jusqu'au bout. */
        lx->type = J_CHAINE;
        lx->p++;
        while (*lx->p != '\0' && *lx->p != '"') {
            if (*lx->p == '\\' && lx->p[1] != '\0')
                lx->p++;
            lx->p++;
        }
        if (*lx->p == '"')
            lx->p++;
    } else {
        lx->type = J_MOT;
        while (!est_delimiteur(*lx->p))
            lx->p++;
        lx->lg = (size_t)(lx->p - lx->debut);
    }
}

/* Le mot courant vaut-il nom (casse ignorée) ? */
static int mot_egal(const Lexeur *lx, const char *nom)
{
    size_t n = strlen(nom);
    if (lx->type != J_MOT || lx->lg != n)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (minuscule(lx->debut[i]) != nom[i])
            return 0;
    return 1;
}

static int est_echec(const char *resultat)
{
    return strcmp(resultat, "fail") == 0 || strcmp(resultat, "hardfail") == 0;
}

/* Note le résultat du mot courant dans champ, selon la règle de expediteur_lire_authentification.
 * Un résultat qui n'est pas un mot-clé (lettres, chiffres, tiret ; 15 caractères au plus) est ignoré. */
static void noter_resultat(const Lexeur *lx, char champ[16], int pass_l_emporte)
{
    if (lx->type != J_MOT || lx->lg == 0 || lx->lg > 15)
        return;
    char res[16];
    for (size_t i = 0; i < lx->lg; i++) {
        char c = minuscule(lx->debut[i]);
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'))
            return;
        res[i] = c;
    }
    res[lx->lg] = '\0';
    int remplacer = champ[0] == '\0'
                 || (pass_l_emporte && strcmp(res, "pass") == 0)
                 || (!pass_l_emporte && est_echec(res));
    if (remplacer)
        memcpy(champ, res, lx->lg + 1);
}

void expediteur_lire_authentification(const char *valeur, ResultatExpediteur *r)
{
    r->spf[0] = r->dkim[0] = r->dmarc[0] = '\0';
    if (valeur == NULL)
        return;

    /* La valeur est une suite de segments séparés par « ; ». Le premier est l'authserv-id (avec
     * sa version éventuelle), sauf s'il commence par « méthode = » (forme d'Exchange Online).
     * Chaque segment suivant commence par « méthode [/ version] = résultat », puis viennent la
     * raison et les propriétés, ignorées. */
    Lexeur lx = { valeur, J_FIN, valeur, 0 };
    jeton_suivant(&lx);
    while (lx.type != J_FIN) {
        if (lx.type == J_MOT) {
            char *champ = NULL;
            int pass_l_emporte = 0;
            if (mot_egal(&lx, "spf"))
                champ = r->spf;
            else if (mot_egal(&lx, "dkim"))
                champ = r->dkim, pass_l_emporte = 1;
            else if (mot_egal(&lx, "dmarc"))
                champ = r->dmarc;
            jeton_suivant(&lx);
            if (lx.type == J_BARRE) {          /* version de la méthode */
                jeton_suivant(&lx);
                if (lx.type == J_MOT)
                    jeton_suivant(&lx);
            }
            if (lx.type == J_EGAL) {
                jeton_suivant(&lx);
                if (champ != NULL)
                    noter_resultat(&lx, champ, pass_l_emporte);
            }
        }
        /* Reste du segment. */
        while (lx.type != J_FIN && lx.type != J_POINT_VIRGULE)
            jeton_suivant(&lx);
        if (lx.type == J_POINT_VIRGULE)
            jeton_suivant(&lx);
    }
}

/* ======================================================================================
 * Domaines de confiance
 * ====================================================================================== */

/* Copie normalisée d'un domaine dans dst (DOMAINE_MAX + 1 octets) : blancs autour, « @ » de tête
 * et point final retirés, minuscules ASCII. 0 si le domaine est vide ou trop long. */
static int normaliser_domaine(const char *src, char dst[DOMAINE_MAX + 1])
{
    if (src == NULL)
        return 0;
    while (est_blanc(*src))
        src++;
    if (*src == '@')
        src++;
    size_t n = strlen(src);
    while (n > 0 && est_blanc(src[n - 1]))
        n--;
    if (n > 0 && src[n - 1] == '.')
        n--;
    if (n == 0 || n > DOMAINE_MAX)
        return 0;
    for (size_t i = 0; i < n; i++)
        dst[i] = minuscule(src[i]);
    dst[n] = '\0';
    return 1;
}

/* d est-il égal à t ou l'un de ses sous-domaines ? */
static int egal_ou_sous_domaine(const char *d, const char *t)
{
    size_t nd = strlen(d), nt = strlen(t);
    if (nd == nt)
        return memcmp(d, t, nt) == 0;
    return nd > nt + 1 && d[nd - nt - 1] == '.' && memcmp(d + nd - nt, t, nt) == 0;
}

static size_t nb_domaines(const ConfigExpediteur *c)
{
    return c->domaines_confiance == NULL ? 0 : c->nb_domaines;
}

int expediteur_domaine_confiance(const char *domaine, const ConfigExpediteur *c)
{
    ConfigExpediteur defaut;
    if (c == NULL) {
        expediteur_config_defaut(&defaut);
        c = &defaut;
    }
    char d[DOMAINE_MAX + 1], t[DOMAINE_MAX + 1];
    if (!normaliser_domaine(domaine, d) || d[0] == '.')
        return 0;
    for (size_t i = 0; i < nb_domaines(c); i++)
        if (normaliser_domaine(c->domaines_confiance[i], t) && egal_ou_sous_domaine(d, t))
            return 1;
    return 0;
}

/* ======================================================================================
 * Domaines sosies
 * ====================================================================================== */

int expediteur_domaine_sosie(const char *domaine, const ConfigExpediteur *c, size_t *imite)
{
    (void)domaine;
    (void)c;
    (void)imite;
    return 0;
}

/* ======================================================================================
 * Noms protégés
 * ====================================================================================== */

int expediteur_nom_protege(const char *nom, const ConfigExpediteur *c)
{
    (void)nom;
    (void)c;
    return 0;
}

/* ======================================================================================
 * Vérification d'un e-mail
 * ====================================================================================== */

static int alerter(ListeAlertes *l, const char *regle, Gravite g, const char *detail)
{
    if (l == NULL)
        return SM_OK;
    return alertes_ajouter(l, COUCHE, regle, g, "%s", detail);
}

int expediteur_verifier(const Email *e, const ConfigExpediteur *c, ResultatExpediteur *r,
                        ListeAlertes *alertes)
{
    if (r == NULL)
        return SM_ERR_ARGUMENT;
    memset(r, 0, sizeof *r);
    if (e == NULL)
        return SM_ERR_ARGUMENT;
    ConfigExpediteur defaut;
    if (c == NULL) {
        expediteur_config_defaut(&defaut);
        c = &defaut;
    }

    /* Le champ le plus haut est celui du dernier serveur de réception. */
    expediteur_lire_authentification(entetes_trouver(&e->entetes, "Authentication-Results"), r);

    int code = SM_OK;
    int dmarc_passe = strcmp(r->dmarc, "pass") == 0;
    if (est_echec(r->dmarc)) {
        if (expediteur_domaine_confiance(e->domaine, c))
            code = alerter(alertes, "dmarc_echec", GRAV_HAUTE,
                           "DMARC en \xC3\xA9" "chec pour un domaine de confiance");
        else
            code = alerter(alertes, "dmarc_echec", GRAV_MOYENNE, "DMARC en \xC3\xA9" "chec");
    }
    if (code == SM_OK && est_echec(r->spf) && !dmarc_passe)
        code = alerter(alertes, "spf_echec", GRAV_MOYENNE, "SPF en \xC3\xA9" "chec");
    if (code == SM_OK && est_echec(r->dkim) && !dmarc_passe)
        code = alerter(alertes, "dkim_echec", GRAV_MOYENNE, "DKIM en \xC3\xA9" "chec");
    return code;
}
