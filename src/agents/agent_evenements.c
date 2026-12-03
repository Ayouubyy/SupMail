/* agent_evenements.c — agent c : événements écrits dans le texte (voir agent_evenements.h). */
#include "agents/agent_evenements.h"
#include "agents/prompt.h"
#include "util/erreurs.h"

#include <string.h>

#define INSTANT_MAX 253402300799LL   /* 9999-12-31T23:59:59Z */
#define TUNIS       3600             /* Africa/Tunis : UTC+1 toute l'année */

/* Contexte du garde-fou de l'agent c : la réponse acceptée est rangée dans evs. */
typedef struct {
    const ContexteIa *ctx;
    int64_t           reception;
    EvenementsIA      evs;
} GardeEvenements;

static int garder(void *contexte, const char *reponse, size_t n, GardeMotif *motif)
{
    GardeEvenements *g = contexte;
    const char *const *domaines = g->ctx != NULL ? g->ctx->domaines_permis : NULL;
    size_t nb = domaines != NULL ? g->ctx->nb_domaines : 0;
    return garde_fou_evenements(reponse, n, g->reception, domaines, nb, &g->evs, motif);
}

static int64_t ecart(int64_t x, int64_t y)
{
    return x > y ? x - y : y - x;   /* x et y entre -1 jour et l'an 9999 : pas de débordement */
}

/* Date de départ des dates relatives : la date d'envoi, sauf absente ou à plus d'un an de la
 * réception (l'expéditeur la choisit) ; la réception sinon. */
static int64_t reference(int64_t envoi, int64_t reception)
{
    if (envoi <= 0 || envoi > INSTANT_MAX || ecart(envoi, reception) > GARDE_ECART_MAX)
        return reception;
    return envoi;
}

/* Jour à Tunis (numéro de jour depuis 1970, division entière par défaut). */
static int64_t jour_tunis(int64_t t)
{
    int64_t x = t + TUNIS;
    return x >= 0 ? x / 86400 : -((-x + 86399) / 86400);
}

/* Copie un texte UTF-8 terminé par NUL (au plus max octets lus) dans dst (taille octets),
 * coupé à une frontière de caractère s'il ne tient pas. */
static void copier(char *dst, size_t taille, const char *src, size_t max)
{
    size_t n = 0;
    while (n < max && src[n] != '\0')
        n++;
    if (n >= taille) {
        n = taille - 1;
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80)
            n--;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static int blanc(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static const char *sauter_blancs(const char *s)
{
    while (blanc(*s))
        s++;
    return s;
}

static char minuscule(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

/* Textes égaux, casse ASCII ignorée, blancs réduits et retirés aux bouts. */
static int textes_egaux(const char *x, const char *y)
{
    x = sauter_blancs(x);
    y = sauter_blancs(y);
    while (*x != '\0' && *y != '\0') {
        if (blanc(*x) || blanc(*y)) {
            if (!blanc(*x) || !blanc(*y))
                return 0;
            x = sauter_blancs(x);
            y = sauter_blancs(y);
            continue;
        }
        if (minuscule(*x) != minuscule(*y))
            return 0;
        x++;
        y++;
    }
    return *sauter_blancs(x) == '\0' && *sauter_blancs(y) == '\0';
}

/* Événement tiré d'une date des règles ; titre vide → l'objet. */
static void depuis_regle(const DateTexte *d, const char *titre_objet, const char *objet,
                         EvenementTexte *ev)
{
    memset(ev, 0, sizeof *ev);
    if (d->titre[0] != '\0')
        copier(ev->titre, sizeof ev->titre, d->titre, sizeof d->titre);
    else
        copier(ev->titre, sizeof ev->titre, titre_objet, sizeof ev->titre);
    copier(ev->lieu, sizeof ev->lieu, d->lieu, sizeof d->lieu);
    ev->debut = d->debut;
    ev->fin = d->fin;
    ev->journee = d->journee != 0;
    ev->type = evenement_type(ev->titre, objet);
    ev->par_regles = 1;
}

/* Le résultat des règles seul (sans la part de l'IA). */
static void reconstruire(ResultatEvenements *r, const char *titre_objet, const char *objet)
{
    r->nb = 0;
    r->contradictions = 0;
    memset(r->contredite, 0, sizeof r->contredite);
    for (size_t i = 0; i < r->nb_regles && r->nb < AGENT_EVENEMENTS_MAX; i++)
        depuis_regle(&r->regles[i], titre_objet, objet, &r->evenements[r->nb++]);
}

/* Lit les dates du texte (à partir de ref) et garde celles à un an au plus de la réception. */
static void lire_regles(ResultatEvenements *r, const char *texte, int64_t ref, int64_t reception)
{
    DateTexte lues[AGENT_EVENEMENTS_REGLES_MAX];
    size_t nb = 0;
    r->nb_regles = 0;
    if (texte == NULL ||
        dates_texte_extraire(texte, ref, lues, AGENT_EVENEMENTS_REGLES_MAX, &nb) != SM_OK)
        return;
    for (size_t i = 0; i < nb && i < AGENT_EVENEMENTS_REGLES_MAX; i++) {
        if (ecart(lues[i].debut, reception) > GARDE_ECART_MAX ||
            (lues[i].fin != 0 && ecart(lues[i].fin, reception) > GARDE_ECART_MAX))
            continue;   /* §7.6 : à plus d'un an, comme pour l'IA */
        r->regles[r->nb_regles++] = lues[i];
    }
}

/* Même moment : même début, ou même jour à Tunis quand l'un des deux est sans heure. */
static int meme_moment(const EvenementTexte *ev, const EvenementIA *x)
{
    if (ev->debut == x->debut)
        return 1;
    return (ev->journee || x->journee) && jour_tunis(ev->debut) == jour_tunis(x->debut);
}

/* L'IA complète un événement des règles : ce qui manque seulement. */
static void completer(EvenementTexte *ev, const DateTexte *d, const EvenementIA *x)
{
    if (d->titre[0] == '\0' && x->titre[0] != '\0')
        copier(ev->titre, sizeof ev->titre, x->titre, sizeof x->titre);
    if (ev->lieu[0] == '\0' && x->lieu[0] != '\0')
        copier(ev->lieu, sizeof ev->lieu, x->lieu, sizeof x->lieu);
    if (ev->journee && !x->journee) {   /* l'heure que les règles n'ont pas */
        ev->debut = x->debut;
        ev->journee = 0;
        if (ev->fin != 0 && ev->fin <= ev->debut)
            ev->fin = 0;
    }
    if (ev->fin == 0 && x->fin != 0 && (x->journee != 0) == (ev->journee != 0) && x->fin > ev->debut)
        ev->fin = x->fin;
    if (ev->type == EVT_AUTRE && x->type != EVT_AUTRE)
        ev->type = x->type;
    ev->par_ia = 1;
}

/* Un événement de l'IA qui ne tombe sur aucune date des règles contredit-il l'une d'elles
 * (même phrase : même titre ou même lieu, écrits par les règles) ? Marque les dates contredites. */
static int contredit(ResultatEvenements *r, const EvenementIA *x)
{
    int oui = 0;
    for (size_t j = 0; j < r->nb_regles && j < r->nb; j++) {
        /* Les copies bornées de l'événement : titre et lieu des règles quand ils existent. */
        const DateTexte *d = &r->regles[j];
        const EvenementTexte *ev = &r->evenements[j];
        if ((d->titre[0] != '\0' && x->titre[0] != '\0' && textes_egaux(ev->titre, x->titre)) ||
            (d->lieu[0] != '\0' && x->lieu[0] != '\0' && textes_egaux(ev->lieu, x->lieu))) {
            r->contredite[j] = 1;
            oui = 1;
        }
    }
    return oui;
}

/* Ajoute un événement trouvé par l'IA seule, sauf doublon. */
static void ajouter_ia(ResultatEvenements *r, const EvenementIA *x, const char *titre_objet)
{
    if (r->nb >= AGENT_EVENEMENTS_MAX)
        return;
    EvenementTexte ev;
    memset(&ev, 0, sizeof ev);
    copier(ev.titre, sizeof ev.titre, x->titre[0] != '\0' ? x->titre : titre_objet, sizeof ev.titre);
    copier(ev.lieu, sizeof ev.lieu, x->lieu, sizeof x->lieu);
    ev.debut = x->debut;
    ev.fin = x->fin;
    ev.journee = x->journee != 0;
    ev.type = x->type;
    ev.par_ia = 1;
    for (size_t k = r->nb_regles; k < r->nb; k++) {
        const EvenementTexte *y = &r->evenements[k];
        if (y->debut == ev.debut && y->fin == ev.fin && y->journee == ev.journee &&
            textes_egaux(y->titre, ev.titre))
            return;
    }
    r->evenements[r->nb++] = ev;
}

/* Fusion d'une réponse acceptée avec le résultat des règles (déjà dans r). */
static void fusionner(ResultatEvenements *r, const EvenementsIA *ia, const char *titre_objet)
{
    for (size_t i = 0; i < ia->nb && i < GARDE_EVENEMENTS_MAX; i++) {
        const EvenementIA *x = &ia->evenements[i];
        int trouve = 0;
        for (size_t j = 0; j < r->nb_regles && j < r->nb; j++) {
            if (meme_moment(&r->evenements[j], x)) {
                completer(&r->evenements[j], &r->regles[j], x);
                trouve = 1;
                break;
            }
        }
        if (trouve)
            continue;
        if (contredit(r, x)) {
            r->contradictions++;   /* les règles l'emportent, sauf relecture (agent f) */
            continue;
        }
        ajouter_ia(r, x, titre_objet);
    }
    r->ia_utilisee = 1;
}

/* Entrée du prompt de l'agent c : date de départ corrigée, relecture éventuelle. */
static PromptEntree preparer(const PromptEntree *entree, int64_t ref, int relecture,
                             const PromptDate *dates, size_t nb)
{
    PromptEntree e = *entree;
    e.date_envoi = ref;
    e.relecture = relecture;
    e.relecture_categorie = CAT_INCONNU;
    e.relecture_dates = relecture ? dates : NULL;
    e.relecture_nb_dates = relecture ? nb : 0;
    return e;
}

static int reception_valide(int64_t reception)
{
    return reception >= 1 && reception <= INSTANT_MAX;
}

int agent_evenements(const ContexteIa *ctx, Arene *a, const PromptEntree *entree, int64_t reception,
                     int suspect, ListeAlertes *alertes, ResultatEvenements *out)
{
    if (out == NULL)
        return SM_ERR_ARGUMENT;
    memset(out, 0, sizeof *out);
    out->demande.issue = IA_ISSUE_SANS_IA;
    if (a == NULL || entree == NULL || !reception_valide(reception))
        return SM_ERR_ARGUMENT;
    out->suspect = suspect != 0;

    const char *objet = entree->objet != NULL ? entree->objet : "";
    char *titre_objet = prompt_neutraliser(a, objet, 1, GARDE_TITRE_POINTS);
    int64_t ref = reference(entree->date_envoi, reception);
    lire_regles(out, entree->texte, ref, reception);
    reconstruire(out, titre_objet != NULL ? titre_objet : "", objet);
    if (titre_objet == NULL)
        return SM_ERR_MEMOIRE;
    if (out->suspect)
        return SM_OK;   /* F8 : rien d'un e-mail signalé ne part à l'IA */

    PromptEntree e = preparer(entree, ref, 0, NULL, 0);
    GardeEvenements g;
    memset(&g, 0, sizeof g);
    g.ctx = ctx;
    g.reception = reception;
    int code = ia_demander(ctx, a, AGENT_IA_EVENEMENTS, &e, IA_TENTATIVES_MAX, garder, &g, &out->demande);
    if (code != SM_OK) {
        out->demande.issue = IA_ISSUE_SANS_IA;
        return code == SM_ERR_ARGUMENT ? SM_ERR_ARGUMENT : SM_ERR_MEMOIRE;
    }
    switch (out->demande.issue) {
    case IA_ISSUE_ACCEPTEE:
        fusionner(out, &g.evs, titre_objet);
        break;
    case IA_ISSUE_REJETEE:
        out->a_verifier = 1;   /* §7.6 : les règles restent, à vérifier */
        if (ia_alerte_rejet(alertes, AGENT_IA_EVENEMENTS, out->demande.motif) != SM_OK)
            return SM_ERR_MEMOIRE;
        break;
    case IA_ISSUE_SANS_IA:
        break;
    }
    return SM_OK;
}

int agent_evenements_relire(const ContexteIa *ctx, Arene *a, const PromptEntree *entree,
                            int64_t reception, ResultatEvenements *io, DemandeIa *demande)
{
    if (demande == NULL)
        return SM_ERR_ARGUMENT;
    memset(demande, 0, sizeof *demande);
    demande->issue = IA_ISSUE_SANS_IA;
    if (a == NULL || entree == NULL || io == NULL || !reception_valide(reception) ||
        io->nb_regles > AGENT_EVENEMENTS_REGLES_MAX)
        return SM_ERR_ARGUMENT;
    if (io->suspect)
        return SM_OK;

    /* Les dates contredites (toutes celles des règles si aucune ne l'est). */
    PromptDate dates[PROMPT_RELECTURE_DATES_MAX];
    size_t nb = 0;
    for (int toutes = 0; toutes < 2 && nb == 0; toutes++)
        for (size_t i = 0; i < io->nb_regles && nb < PROMPT_RELECTURE_DATES_MAX; i++)
            if (toutes || io->contredite[i]) {
                dates[nb].debut = io->regles[i].debut;
                dates[nb].journee = io->regles[i].journee != 0;
                nb++;
            }

    const char *objet = entree->objet != NULL ? entree->objet : "";
    char *titre_objet = prompt_neutraliser(a, objet, 1, GARDE_TITRE_POINTS);
    if (titre_objet == NULL)
        return SM_ERR_MEMOIRE;
    PromptEntree e = preparer(entree, reference(entree->date_envoi, reception), 1, dates, nb);
    GardeEvenements g;
    memset(&g, 0, sizeof g);
    g.ctx = ctx;
    g.reception = reception;
    int code = ia_demander(ctx, a, AGENT_IA_EVENEMENTS, &e, 1, garder, &g, demande);
    if (code != SM_OK)
        return code;
    if (demande->issue == IA_ISSUE_ACCEPTEE) {
        reconstruire(io, titre_objet, objet);
        fusionner(io, &g.evs, titre_objet);
        io->demande = *demande;
    }
    return SM_OK;
}
