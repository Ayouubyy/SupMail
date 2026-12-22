/* reglages.c — réglages de la page Réglages (voir reglages.h). */
#include "intake/reglages.h"

#include "agents/garde_fou.h"
#include "ai_client/client_ia.h"
#include "util/erreurs.h"
#include "util/journal.h"
#include "util/utf8.h"

#include <string.h>

#define MIO ((int64_t)1024 * 1024)

/* Défauts = valeurs du cahier des charges (§7.1, §7.4) ; maximum : 4 fois. Un seuil plus bas est
 * plus strict ; le ratio ZIP garde un plancher de 10:1 (en dessous, presque toute archive serait
 * rejetée). */
static const BorneReglage BORNES[REGLAGES_NB_NOMBRES] = {
    { "taille_email_max_mo", 1, 100, 25 },
    { "taille_pj_max_mo", 1, 80, 20 },
    { "nb_pj_max", 1, 80, 20 },
    { "ratio_max", 10, 400, 100 },
    { "debit_max", 1, 200, 50 },
};

const BorneReglage *reglages_bornes(size_t *nb)
{
    if (nb != NULL)
        *nb = REGLAGES_NB_NOMBRES;
    return BORNES;
}

const BorneReglage *reglages_borne(const char *cle)
{
    for (size_t i = 0; cle != NULL && i < REGLAGES_NB_NOMBRES; i++)
        if (strcmp(cle, BORNES[i].cle) == 0)
            return &BORNES[i];
    return NULL;
}

/* Entier décimal sans signe ni zéro en tête, dans [min, max] ; sinon defaut. */
static int64_t nombre_ou_defaut(const char *v, const BorneReglage *b)
{
    if (v == NULL || v[0] < '1' || v[0] > '9')
        return b->defaut;
    int64_t n = 0;
    for (size_t i = 0; v[i] != '\0'; i++) {
        if (v[i] < '0' || v[i] > '9' || i >= 9)
            return b->defaut;
        n = n * 10 + (v[i] - '0');
    }
    return (n >= b->min && n <= b->max) ? n : b->defaut;
}

int reglages_url_ia_valide(const char *url)
{
    static const char *const DEBUTS[] = { "http://127.0.0.1:", "http://localhost:" };
    if (url == NULL)
        return 0;
    for (size_t i = 0; i < sizeof DEBUTS / sizeof DEBUTS[0]; i++) {
        size_t l = strlen(DEBUTS[i]);
        if (strncmp(url, DEBUTS[i], l) != 0)
            continue;
        const char *p = url + l;
        if (p[0] < '1' || p[0] > '9')
            return 0;
        long port = 0;
        for (size_t k = 0; p[k] != '\0'; k++) {
            if (p[k] < '0' || p[k] > '9' || k >= 5)
                return 0;
            port = port * 10 + (p[k] - '0');
        }
        return port >= 1 && port <= 65535;
    }
    return 0;
}

/* Point de code de la séquence valide s de k octets. */
static uint32_t point_de_code(const unsigned char *s, size_t k)
{
    if (k == 1)
        return s[0];
    uint32_t cp = s[0] & (0xFF >> (k + 1));
    for (size_t i = 1; i < k; i++)
        cp = (cp << 6) | (s[i] & 0x3F);
    return cp;
}

static int finit_par_gguf(const char *c, size_t n)
{
    static const char SUFFIXE[] = ".gguf";
    if (n <= 5 || c[n - 6] == '/' || c[n - 6] == '\\')
        return 0;
    for (size_t i = 0; i < 5; i++) {
        char o = c[n - 5 + i];
        if (o >= 'A' && o <= 'Z')
            o = (char)(o - 'A' + 'a');
        if (o != SUFFIXE[i])
            return 0;
    }
    return 1;
}

int reglages_chemin_valide(const char *chemin, int modele)
{
    if (chemin == NULL)
        return 0;
    const unsigned char *u = (const unsigned char *)chemin;
    size_t n = strlen(chemin);
    int windows = n >= 3 && ((u[0] >= 'A' && u[0] <= 'Z') || (u[0] >= 'a' && u[0] <= 'z')) && u[1] == ':'
               && (u[2] == '\\' || u[2] == '/');
    int posix = n >= 1 && u[0] == '/' && !(n >= 2 && (u[1] == '/' || u[1] == '\\'));
    if (!windows && !posix)
        return 0;
    size_t points = 0;
    for (size_t i = 0; i < n;) {
        size_t k = utf8_sequence_valide(u + i, n - i);
        if (k == 0 || garde_fou_caractere_interdit(point_de_code(u + i, k)) || ++points > REGLAGES_CHEMIN_MAX)
            return 0;
        i += k;
    }
    return !modele || finit_par_gguf(chemin, n);
}

/* Valeur de la clé (NULL si absente). */
static int lire(Stockage *s, Arene *a, const char *cle, char **v)
{
    int code = stockage_lire_reglage(s, cle, a, v);
    if (code == SM_ERR_INTROUVABLE) {
        *v = NULL;
        return SM_OK;
    }
    return code;
}

int reglages_lire(Stockage *s, Arene *a, Reglages *r)
{
    if (s == NULL || a == NULL || r == NULL)
        return SM_ERR_ARGUMENT;
    memset(r, 0, sizeof *r);
    char *v = NULL;
    int code = lire(s, a, REGLAGE_DOSSIER_DEPOT, &v);
    if (code == SM_OK)
        r->dossier_depot = reglages_chemin_valide(v, 0) ? v : NULL;
    if (code == SM_OK && (code = lire(s, a, REGLAGE_MODELE_GGUF, &v)) == SM_OK)
        r->modele_gguf = reglages_chemin_valide(v, 1) ? v : NULL;
    if (code == SM_OK && (code = lire(s, a, REGLAGE_IA_ACTIVE, &v)) == SM_OK)
        r->ia_active = !(v != NULL && strcmp(v, "0") == 0);
    if (code == SM_OK && (code = lire(s, a, REGLAGE_IA_URL, &v)) == SM_OK)
        r->ia_url = reglages_url_ia_valide(v) ? v : arene_strdup(a, CLIENT_IA_URL_DEFAUT);
    if (code == SM_OK && r->ia_url == NULL)
        code = SM_ERR_MEMOIRE;
    for (size_t i = 0; code == SM_OK && i < REGLAGES_NB_NOMBRES; i++)
        if ((code = lire(s, a, BORNES[i].cle, &v)) == SM_OK)
            r->nombres[i] = nombre_ou_defaut(v, &BORNES[i]);
    return code;
}

int reglages_charger_securite(Stockage *s, Arene *a, ConfigSecurite *c)
{
    if (s == NULL || a == NULL || c == NULL)
        return SM_ERR_ARGUMENT;
    Reglages r;
    char *domaines = NULL, *noms = NULL;
    ConfigSecurite n;
    securite_config_defaut(&n);
    int code = reglages_lire(s, a, &r);
    if (code == SM_OK)
        code = lire(s, a, "domaines_confiance", &domaines);
    if (code == SM_OK)
        code = lire(s, a, "noms_proteges", &noms);
    if (code == SM_OK)
        code = securite_config_listes(&n, a, domaines, noms);   /* NULL : liste par défaut */
    if (code != SM_OK)
        return code;
    n.taille_email_max = (uint64_t)(r.nombres[REGLAGE_TAILLE_EMAIL] * MIO);
    n.porte.pj_max = (uint64_t)(r.nombres[REGLAGE_TAILLE_PJ] * MIO);
    n.porte.nb_pj_max = (size_t)r.nombres[REGLAGE_NB_PJ];
    n.zip.ratio_max = (uint32_t)r.nombres[REGLAGE_RATIO];
    n.debit_max = (unsigned)r.nombres[REGLAGE_DEBIT];
    *c = n;
    return SM_OK;
}

int reglages_securite_ouvrir(SecuriteVivante *v, Stockage *s)
{
    if (v == NULL || s == NULL)
        return SM_ERR_ARGUMENT;
    v->stockage = s;
    v->arene = arene_creer(0);
    if (v->arene == NULL)
        return SM_ERR_MEMOIRE;
    int code = reglages_charger_securite(s, v->arene, &v->config);
    if (code != SM_OK) {
        arene_liberer(v->arene);
        v->arene = NULL;
    }
    return code;
}

void reglages_securite_fermer(SecuriteVivante *v)
{
    if (v == NULL)
        return;
    arene_liberer(v->arene);
    v->arene = NULL;
}

int reglages_securite_relire(SecuriteVivante *v)
{
    if (v == NULL || v->arene == NULL)
        return SM_ERR_ARGUMENT;
    /* Nouvelle arène : les listes de la configuration en cours y restent valables jusqu'au
     * remplacement. */
    Arene *a = arene_creer(0);
    ConfigSecurite c;
    int code = a != NULL ? reglages_charger_securite(v->stockage, a, &c) : SM_ERR_MEMOIRE;
    if (code != SM_OK) {
        arene_liberer(a);
        journal_ecrire(J_AVERT, "r\xC3\xA9glages illisibles, seuils pr\xC3\xA9" "c\xC3\xA9" "dents gard\xC3\xA9s (%s)",
                       sm_code_texte(code));
        return code;
    }
    arene_liberer(v->arene);
    v->arene = a;
    v->config = c;
    return SM_OK;
}

static void avant_passe(ContexteIntake *ctx, void *contexte)
{
    SecuriteVivante *v = contexte;
    reglages_securite_relire(v);
    ctx->securite = &v->config;
    ctx->taille_max = v->config.taille_email_max;
}

void reglages_brancher(ContexteIntake *ctx, SecuriteVivante *v)
{
    if (ctx == NULL || v == NULL)
        return;
    ctx->avant_passe = avant_passe;
    ctx->contexte_passe = v;
    ctx->securite = &v->config;
    ctx->taille_max = v->config.taille_email_max;
}
