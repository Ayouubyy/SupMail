/* agent_evenements.c — agent c : événements écrits dans le texte (voir agent_evenements.h). */
#include "agents/agent_evenements.h"
#include "agents/prompt.h"
#include "security/extraction.h"
#include "util/erreurs.h"

#include <string.h>

#define INSTANT_MAX 253402300799LL   /* 9999-12-31T23:59:59Z */
#define TUNIS       3600             /* Africa/Tunis : UTC+1 toute l'année */
#define PROCHE_MAX  (3 * 86400LL)    /* « à quelques jours » d'une date des règles */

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

/* Un début de date des règles assez borné pour les calculs (jour à Tunis, écarts) : ceux de
 * l'extracteur le sont toujours ; une structure rendue par l'appelant est vérifiée. */
static int debut_borne(int64_t t)
{
    return t >= -INSTANT_MAX && t <= INSTANT_MAX;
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
    ev->reportee = d->reportee != 0;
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

/* Même moment qu'une date des règles (telle que l'extracteur l'a lue) : même début, ou même jour
 * à Tunis quand l'un des deux est sans heure. */
static int meme_moment(const DateTexte *d, const EvenementIA *x)
{
    if (d->debut == x->debut)
        return 1;
    return (d->journee || x->journee) && jour_tunis(d->debut) == jour_tunis(x->debut);
}

/* ---- « Même phrase » : titres proches, même lieu ---- */

/* Mots d'un titre retenus pour la comparaison : distincts, hors mots vides, MOTS_MAX au plus
 * (les suivants sont ignorés : le coût d'une comparaison reste borné). */
#define MOTS_MAX 48

typedef struct {
    const char *mot[MOTS_MAX];   /* dans la forme de comparaison (non terminés par NUL) */
    size_t      longueur[MOTS_MAX];
    size_t      nb;
} MotsTitre;

/* Formes de comparaison (extraction_normaliser : sans accents ni casse, sosies ramenés au latin,
 * ponctuation → espace) des titres et des lieux, calculées avant de toucher au résultat : la
 * fusion elle-même ne peut plus échouer. */
typedef struct {
    const MotsTitre *titre_regle[AGENT_EVENEMENTS_REGLES_MAX];  /* titre de l'événement des règles */
    int              titre_phrase[AGENT_EVENEMENTS_REGLES_MAX]; /* 1 : écrit par les règles, pas l'objet */
    const char      *lieu_regle[AGENT_EVENEMENTS_REGLES_MAX];
    const MotsTitre *titre_ia[GARDE_EVENEMENTS_MAX];
    const char      *lieu_ia[GARDE_EVENEMENTS_MAX];
} Formes;

/* Forme de comparaison d'un texte UTF-8 terminé par NUL (au plus max octets lus) ; NULL si la
 * mémoire manque. */
static const char *forme(Arene *a, const char *src, size_t max)
{
    char tampon[GARDE_TITRE_POINTS * 4 + 1];
    copier(tampon, sizeof tampon, src, max);
    return extraction_normaliser(a, tampon);
}

/* Mots qui ne disent rien de l'événement : articles, prépositions, mois et jours (une date
 * reste parfois dans le titre de l'IA, les règles l'ont retirée du leur). */
static const char *const MOTS_VIDES[] = {
    "a", "au", "aux", "avec", "d", "dans", "de", "des", "du", "en", "et", "l", "la", "le", "les",
    "ou", "par", "pour", "sur", "un", "une", "and", "at", "for", "in", "of", "on", "the", "to",
    "janvier", "fevrier", "mars", "avril", "mai", "juin", "juillet", "aout", "septembre",
    "octobre", "novembre", "decembre", "janv", "fevr", "avr", "juil", "sept", "oct", "nov", "dec",
    "lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi", "dimanche", NULL
};

static int mot_vide(const char *m, size_t l)
{
    if (l == 1 && *m == ':')
        return 1;
    for (const char *const *v = MOTS_VIDES; *v != NULL; v++)
        if (strlen(*v) == l && memcmp(*v, m, l) == 0)
            return 1;
    return 0;
}

/* Mot suivant (hors mots vides) d'une forme, à partir de *s ; 0 à la fin. */
static int mot_suivant(const char **s, const char **mot, size_t *l)
{
    const char *p = *s;
    for (;;) {
        while (*p == ' ' || *p == '\n')
            p++;
        if (*p == '\0') {
            *s = p;
            return 0;
        }
        const char *debut = p;
        while (*p != '\0' && *p != ' ' && *p != '\n')
            p++;
        if (!mot_vide(debut, (size_t)(p - debut))) {
            *mot = debut;
            *l = (size_t)(p - debut);
            *s = p;
            return 1;
        }
    }
}

/* 1 si la liste contient le mot (m, l). */
static int contient_mot(const MotsTitre *t, const char *m, size_t l)
{
    for (size_t k = 0; k < t->nb; k++)
        if (t->longueur[k] == l && memcmp(t->mot[k], m, l) == 0)
            return 1;
    return 0;
}

/* Mots d'un titre (texte UTF-8 terminé par NUL, au plus max octets lus), dans l'arène ; NULL si
 * la mémoire manque. */
static const MotsTitre *mots_titre(Arene *a, const char *src, size_t max)
{
    const char *f = forme(a, src, max);
    MotsTitre *t = f != NULL ? arene_alloc(a, sizeof *t) : NULL;
    if (t == NULL)
        return NULL;
    t->nb = 0;
    const char *s = f, *m;
    size_t l;
    while (t->nb < MOTS_MAX && mot_suivant(&s, &m, &l))
        if (!contient_mot(t, m, l)) {
            t->mot[t->nb] = m;
            t->longueur[t->nb] = l;
            t->nb++;
        }
    return t;
}

/* Titres de la même phrase : plus de la moitié des mots du plus court sont dans l'autre
 * (« DS Traitement du signal » et « DS de traitement du signal », « Épreuve » et « épreuve » ;
 * pas « Réunion du club » et « Réunion des délégués »). */
static int titres_proches(const MotsTitre *x, const MotsTitre *y)
{
    if (x->nb == 0 || y->nb == 0)
        return 0;
    size_t communs = 0;
    for (size_t k = 0; k < x->nb; k++)
        communs += (size_t)contient_mot(y, x->mot[k], x->longueur[k]);
    size_t court = x->nb < y->nb ? x->nb : y->nb;
    return 2 * communs > court;
}

static int preparer_formes(Arene *a, const ResultatEvenements *r, const char *titre_objet,
                           const EvenementsIA *ia, Formes *f)
{
    memset(f, 0, sizeof *f);
    for (size_t j = 0; j < r->nb_regles && j < AGENT_EVENEMENTS_REGLES_MAX; j++) {
        const DateTexte *d = &r->regles[j];
        f->titre_phrase[j] = d->titre[0] != '\0';
        f->titre_regle[j] = f->titre_phrase[j] ? mots_titre(a, d->titre, sizeof d->titre)
                                               : mots_titre(a, titre_objet, GARDE_TITRE_POINTS * 4 + 1);
        f->lieu_regle[j] = forme(a, d->lieu, sizeof d->lieu);
        if (f->titre_regle[j] == NULL || f->lieu_regle[j] == NULL)
            return SM_ERR_MEMOIRE;
    }
    for (size_t i = 0; i < ia->nb && i < GARDE_EVENEMENTS_MAX; i++) {
        const EvenementIA *x = &ia->evenements[i];
        f->titre_ia[i] = mots_titre(a, x->titre, sizeof x->titre);
        f->lieu_ia[i] = forme(a, x->lieu, sizeof x->lieu);
        if (f->titre_ia[i] == NULL || f->lieu_ia[i] == NULL)
            return SM_ERR_MEMOIRE;
    }
    return SM_OK;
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

/* Dates des règles présentes dans r (et dans ses tableaux). */
static size_t nb_dates_regles(const ResultatEvenements *r)
{
    size_t n = r->nb_regles < r->nb ? r->nb_regles : r->nb;
    return n < AGENT_EVENEMENTS_REGLES_MAX ? n : AGENT_EVENEMENTS_REGLES_MAX;
}

/* L'événement i de l'IA, qui ne tombe sur aucune date des règles, contredit-il l'une d'elles ?
 * Même phrase, autre jour :
 *   - titre proche (proche[j]) du titre écrit par les règles (pas l'objet), ou même lieu ;
 *   - ou même type (pas « autre ») à PROCHE_MAX au plus d'une date des règles que l'IA n'a pas
 *     rendue (rendue[j] = 0) : la date mal lue d'un titre reformulé sans aucun mot commun.
 * Marque les dates contredites. */
static int contredit(ResultatEvenements *r, const Formes *f, size_t i, const unsigned char *proche,
                     const EvenementIA *x, const unsigned char *rendue)
{
    int oui = 0;
    for (size_t j = 0; j < nb_dates_regles(r); j++) {
        const DateTexte *d = &r->regles[j];
        if (meme_moment(d, x))
            continue;   /* même jour : pas une autre date */
        const EvenementTexte *ev = &r->evenements[j];   /* type des règles si pas rendue */
        if ((f->titre_phrase[j] && proche[j]) ||
            (f->lieu_regle[j][0] != '\0' && strcmp(f->lieu_regle[j], f->lieu_ia[i]) == 0) ||
            (!rendue[j] && ev->type != EVT_AUTRE && x->type == ev->type &&
             ecart(x->debut, d->debut) <= PROCHE_MAX)) {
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

/* Rapprochement d'un événement de l'IA et d'une date des règles (telle que les règles l'ont lue),
 * du plus sûr au moins sûr : même début et titre proche ; même jour (l'un des deux sans heure)
 * et titre proche ; même début ; même jour, en repli, vers une date que l'IA n'a pas encore
 * rendue seulement. */
enum { RANG_AUCUN, RANG_DEBUT_TITRE, RANG_JOUR_TITRE, RANG_DEBUT, RANG_JOUR, RANG_NB };

/* Fusion d'une réponse acceptée avec le résultat des règles (déjà dans r, sans la part de l'IA) ;
 * f : formes des titres et lieux (preparer_formes). D'abord, rang par rang pour toute la
 * réponse, chaque événement de l'IA qui tombe sur une date des règles la complète (la première
 * pas encore rendue de préférence) ; puis les autres contredisent une date, ou s'ajoutent. */
static void fusionner(ResultatEvenements *r, const EvenementsIA *ia, const Formes *f,
                      const char *titre_objet)
{
    size_t nb_ia = ia->nb < GARDE_EVENEMENTS_MAX ? ia->nb : GARDE_EVENEMENTS_MAX;
    size_t nb_dates = nb_dates_regles(r);
    unsigned char proche[GARDE_EVENEMENTS_MAX][AGENT_EVENEMENTS_REGLES_MAX];
    unsigned char rang[GARDE_EVENEMENTS_MAX][AGENT_EVENEMENTS_REGLES_MAX];
    for (size_t i = 0; i < nb_ia; i++) {
        const EvenementIA *x = &ia->evenements[i];
        for (size_t j = 0; j < nb_dates; j++) {
            const DateTexte *d = &r->regles[j];
            proche[i][j] = (unsigned char)titres_proches(f->titre_regle[j], f->titre_ia[i]);
            if (!meme_moment(d, x))
                rang[i][j] = RANG_AUCUN;
            else if (d->debut == x->debut)
                rang[i][j] = proche[i][j] ? RANG_DEBUT_TITRE : RANG_DEBUT;
            else
                rang[i][j] = proche[i][j] ? RANG_JOUR_TITRE : RANG_JOUR;
        }
    }
    unsigned char rangee[GARDE_EVENEMENTS_MAX] = { 0 };       /* l'IA tombe sur une date */
    unsigned char rendue[AGENT_EVENEMENTS_REGLES_MAX] = { 0 }; /* la date est rendue par l'IA */
    for (int k = RANG_DEBUT_TITRE; k < RANG_NB; k++) {
        for (size_t i = 0; i < nb_ia; i++) {
            if (rangee[i])
                continue;
            size_t choix = nb_dates;   /* aucune */
            for (size_t j = 0; j < nb_dates; j++) {
                if (rang[i][j] != k || (k == RANG_JOUR && rendue[j]))
                    continue;
                if (choix == nb_dates || (rendue[choix] && !rendue[j]))
                    choix = j;
            }
            if (choix < nb_dates) {
                completer(&r->evenements[choix], &r->regles[choix], &ia->evenements[i]);
                rangee[i] = 1;
                rendue[choix] = 1;
            }
        }
    }
    for (size_t i = 0; i < nb_ia; i++) {
        if (rangee[i])
            continue;
        const EvenementIA *x = &ia->evenements[i];
        if (contredit(r, f, i, proche[i], x, rendue)) {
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
    if (out->suspect)
        return SM_OK;   /* F8 : rien d'un e-mail signalé ne part à l'IA ni au tableau de bord */

    const char *objet = entree->objet != NULL ? entree->objet : "";
    char *titre_objet = prompt_neutraliser(a, objet, 1, GARDE_TITRE_POINTS);
    int64_t ref = reference(entree->date_envoi, reception);
    lire_regles(out, entree->texte, ref, reception);
    reconstruire(out, titre_objet != NULL ? titre_objet : "", objet);
    if (titre_objet == NULL)
        return SM_ERR_MEMOIRE;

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
    case IA_ISSUE_ACCEPTEE: {
        Formes f;
        if (preparer_formes(a, out, titre_objet, &g.evs, &f) != SM_OK) {
            out->demande.issue = IA_ISSUE_SANS_IA;   /* *out garde le résultat des règles */
            return SM_ERR_MEMOIRE;
        }
        fusionner(out, &g.evs, &f, titre_objet);
        break;
    }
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
    for (size_t i = 0; i < io->nb_regles; i++)
        if (!debut_borne(io->regles[i].debut))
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
        Formes f;
        if (preparer_formes(a, io, titre_objet, &g.evs, &f) != SM_OK)
            return SM_ERR_MEMOIRE;   /* io tel quel */
        reconstruire(io, titre_objet, objet);
        fusionner(io, &g.evs, &f, titre_objet);
        io->demande = *demande;
    }
    return SM_OK;
}
