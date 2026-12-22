/* orchestrateur.c — traitement d'un e-mail analysé, de la sécurité à la base (voir orchestrateur.h). */
#include "agents/orchestrateur.h"
#include "agents/ics.h"
#include "util/erreurs.h"
#include "util/plateforme.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

void orchestrateur_options_defaut(OptionsOrchestrateur *o)
{
    if (o != NULL)
        memset(o, 0, sizeof *o);
}

/* ---- Règles de la base ---- */

static const char *champ_statique(const char *champ)
{
    static const char *const CHAMPS[] = { REGLE_CHAMP_EXPEDITEUR, REGLE_CHAMP_DOMAINE, REGLE_CHAMP_MOT_CLE };
    for (size_t i = 0; champ != NULL && i < sizeof CHAMPS / sizeof CHAMPS[0]; i++)
        if (strcmp(champ, CHAMPS[i]) == 0)
            return CHAMPS[i];
    return NULL;
}

int orchestrateur_charger_regles(Stockage *s, Arene *a, ReglesOrchestrateur *out)
{
    if (out != NULL)
        memset(out, 0, sizeof *out);
    if (s == NULL || a == NULL || out == NULL)
        return SM_ERR_ARGUMENT;
    RegleStockee *rs = NULL;
    size_t nb = 0;
    int code = stockage_lister_regles(s, 1, a, &rs, &nb);
    if (code != SM_OK || nb == 0)
        return code;
    RegleClassement *r = arene_alloc_tableau(a, nb, sizeof *r);
    int64_t *ids = arene_alloc_tableau(a, nb, sizeof *ids);
    if (r == NULL || ids == NULL)
        return SM_ERR_MEMOIRE;
    size_t k = 0;
    for (size_t i = 0; i < nb; i++) {
        const char *champ = champ_statique(rs[i].champ);
        if (champ == NULL || rs[i].valeur == NULL || !categorie_valide((int)rs[i].categorie))
            continue;
        r[k].champ = champ;
        r[k].valeur = rs[i].valeur;
        r[k].categorie = rs[i].categorie;
        ids[k] = rs[i].id;
        k++;
    }
    out->regles = r;
    out->ids = ids;
    out->nb = k;
    return SM_OK;
}

/* ---- Tableaux qui grandissent dans l'arène ---- */

/* Fait de la place pour un élément de plus dans *t (nb éléments, capacité *cap), au plus max.
 * SM_OK, SM_ERR_LIMITE (max atteint), SM_ERR_MEMOIRE. */
static int agrandir(Arene *a, void **t, size_t nb, size_t *cap, size_t taille, size_t max)
{
    if (nb >= max)
        return SM_ERR_LIMITE;
    if (nb < *cap)
        return SM_OK;
    size_t nouvelle = *cap == 0 ? 8 : *cap * 2;
    if (nouvelle > max)
        nouvelle = max;
    void *n = arene_alloc_tableau(a, nouvelle, taille);
    if (n == NULL)
        return SM_ERR_MEMOIRE;
    if (nb > 0)
        memcpy(n, *t, nb * taille);
    *t = n;
    *cap = nouvelle;
    return SM_OK;
}

typedef struct {
    int64_t debut;
    int     journee;
} Moment;

typedef struct {
    Arene                   *a;
    EnregistrementEvenement *evts;
    size_t                   nb, cap;
    AnnulationEvenement     *annulations;
    size_t                   nb_annulations, cap_annulations;
    Moment                  *annules;   /* débuts des événements annulés par les .ics de l'e-mail */
    size_t                   nb_annules, cap_annules;
} Agenda;

static int ajouter_evenement(Agenda *g, const EnregistrementEvenement *ev)
{
    void *t = g->evts;
    int code = agrandir(g->a, &t, g->nb, &g->cap, sizeof *g->evts, ORCHESTRATEUR_EVENEMENTS_MAX);
    if (code != SM_OK)
        return code == SM_ERR_LIMITE ? SM_OK : code;   /* au-delà : ignorés */
    g->evts = t;
    g->evts[g->nb++] = *ev;
    return SM_OK;
}

static int ajouter_annule(Agenda *g, int64_t debut, int journee)
{
    void *t = g->annules;
    int code = agrandir(g->a, &t, g->nb_annules, &g->cap_annules, sizeof *g->annules,
                        ORCHESTRATEUR_ANNULATIONS_MAX);
    if (code != SM_OK)
        return code == SM_ERR_LIMITE ? SM_OK : code;
    g->annules = t;
    g->annules[g->nb_annules++] = (Moment){ debut, journee };
    return SM_OK;
}

static int64_t jour_tunis(int64_t t)   /* Africa/Tunis : UTC+1 toute l'année */
{
    int64_t x = t + 3600;
    return x >= 0 ? x / 86400 : -((-x + 86399) / 86400);
}

/* Même rendez-vous : même début, ou même jour à Tunis quand l'un des deux est sans heure. */
static int meme_moment(int64_t debut, int journee, const EnregistrementEvenement *ev)
{
    return debut == ev->debut || ((journee || ev->journee) && jour_tunis(debut) == jour_tunis(ev->debut));
}

/* Rendez-vous déjà donné par une invitation .ics du même e-mail, ou annulé par elle : la phrase
 * du texte qui l'annonce n'en fait pas un second, ni ne fait revenir l'examen annulé. */
static int deja_dans_ics(const Agenda *g, const EnregistrementEvenement *ev)
{
    for (size_t i = 0; i < g->nb; i++)
        if (g->evts[i].source != NULL && strcmp(g->evts[i].source, "ics") == 0
            && meme_moment(g->evts[i].debut, g->evts[i].journee, ev))
            return 1;
    for (size_t i = 0; i < g->nb_annules; i++)
        if (meme_moment(g->annules[i].debut, g->annules[i].journee, ev))
            return 1;
    return 0;
}

/* mot (minuscules ASCII) dans s, casse ASCII ignorée. */
static int contient(const char *s, const char *mot)
{
    size_t m = strlen(mot);
    for (; s != NULL && *s != '\0'; s++) {
        size_t i = 0;
        while (i < m && s[i] != '\0' && (s[i] >= 'A' && s[i] <= 'Z' ? s[i] - 'A' + 'a' : s[i]) == mot[i])
            i++;
        if (i == m)
            return 1;
    }
    return 0;
}

/* Titre (la phrase de la date) qui annonce une annulation sans nouvelle date (« L'examen du 16
 * décembre est annulé ») : ce n'est pas un rendez-vous. Avec « reporté », « décalé »,
 * « remplacé », « rattrapage »…, toutes les dates de la phrase restent : mieux vaut l'ancienne en
 * trop que la nouvelle perdue. L'ancienne date d'un report que dates_texte reconnaît arrive déjà
 * marquée (annule) et sera enregistrée annulée. */
static int annonce_annulation(const char *titre)
{
    static const char *const NOUVELLE_DATE[] = { "report", "repouss", "remplac", "decal",
                                                 "d\xC3\xA9" "cal", "rattrap" };
    if (!contient(titre, "annul"))
        return 0;
    for (size_t i = 0; i < sizeof NOUVELLE_DATE / sizeof NOUVELLE_DATE[0]; i++)
        if (contient(titre, NOUVELLE_DATE[i]))
            return 0;
    return 1;
}

/* Annulation de l'UID : de toute la série, ou de la seule occurrence visée (exception). */
static int ajouter_annulation(Agenda *g, const char *uid, int exception, int64_t occurrence)
{
    if (uid == NULL || uid[0] == '\0')
        return SM_OK;
    AnnulationEvenement an = { uid, exception ? 1 : 0, exception ? occurrence : 0 };
    for (size_t i = 0; i < g->nb_annulations; i++) {
        const AnnulationEvenement *x = &g->annulations[i];
        if (strcmp(x->uid, uid) == 0 && x->exception == an.exception && x->occurrence == an.occurrence)
            return SM_OK;
    }
    void *t = g->annulations;
    int code = agrandir(g->a, &t, g->nb_annulations, &g->cap_annulations, sizeof *g->annulations,
                        ORCHESTRATEUR_ANNULATIONS_MAX);
    if (code != SM_OK)
        return code == SM_ERR_LIMITE ? SM_OK : code;
    g->annulations = t;
    g->annulations[g->nb_annulations++] = an;
    return SM_OK;
}

/* ---- Étape 1 : sécurité (et agent e) ---- */

/* Statut et SUSPECT d'après la liste d'alertes, comme securite_analyser (decider) ; avec
 * avec_suspect, le drapeau SUSPECT est recalculé aussi (alertes ajoutées par l'intake). */
static void decider(RapportSecurite *rs, int avec_suspect)
{
    rs->gravite = alertes_max(&rs->alertes);
    rs->statut = rs->gravite >= GRAV_HAUTE ? "quarantaine"
               : rs->gravite == GRAV_MOYENNE ? "a_verifier" : "recu";
    if (!avec_suspect)
        return;
    for (size_t i = 0; i < rs->alertes.nb; i++) {
        const AlerteSecu *al = &rs->alertes.liste[i];
        if (al->gravite >= GRAV_MOYENNE
            && (strcmp(al->couche, "pj") == 0 || strcmp(al->couche, "expediteur") == 0))
            rs->suspect = 1;
    }
}

/* ---- Garde des alertes autour des crochets (revue p3-core) ---- */

/* Gravités des alertes de l'e-mail avant un crochet : le rapport qu'il reçoit n'est const qu'en
 * surface (la liste pointée reste modifiable). Après le crochet, chaque gravité reprend le
 * maximum de l'avant et de l'après ; une gravité hors bornes reprend celle d'avant. */
typedef struct {
    Gravite *avant;
    size_t   nb;
} GravitesAvant;

static int noter_gravites(Arene *a, const RapportSecurite *rs, GravitesAvant *g)
{
    g->nb = rs->alertes.nb;
    g->avant = NULL;
    if (g->nb == 0)
        return SM_OK;
    g->avant = arene_alloc_tableau(a, g->nb, sizeof *g->avant);
    if (g->avant == NULL) {
        g->nb = 0;   /* retablir_gravites n'a alors rien à relire */
        return SM_ERR_MEMOIRE;
    }
    for (size_t i = 0; i < g->nb; i++)
        g->avant[i] = rs->alertes.liste[i].gravite;
    return SM_OK;
}

static void retablir_gravites(RapportSecurite *rs, const GravitesAvant *g)
{
    for (size_t i = 0; i < g->nb && i < rs->alertes.nb; i++) {
        Gravite apres = rs->alertes.liste[i].gravite;
        if (apres < g->avant[i] || apres > GRAV_HAUTE)
            rs->alertes.liste[i].gravite = g->avant[i];
    }
}

/* Autour d'un crochet classer ou evenements : il écrit ses alertes dans une liste à part
 * (entree->alertes), ajoutée ensuite à celle de l'e-mail. Il ne peut donc ni retirer ni abaisser
 * une alerte. Une alerte ajoutée sans couche ou règle, ou de gravité inconnue, est une erreur
 * du crochet (SM_ERR_ARGUMENT). */
typedef struct {
    ListeAlertes  ajouts;
    GravitesAvant gravites;
} GardeCrochet;

static int garde_ouvrir(Arene *a, RapportSecurite *rs, EntreeAgents *entree, GardeCrochet *g)
{
    alertes_init(&g->ajouts);
    entree->alertes = &g->ajouts;
    return noter_gravites(a, rs, &g->gravites);
}

/* Ferme la garde après le crochet (code : son retour) ; libère la liste à part. */
static int garde_fermer(RapportSecurite *rs, EntreeAgents *entree, GardeCrochet *g, int code)
{
    entree->alertes = NULL;
    retablir_gravites(rs, &g->gravites);
    for (size_t i = 0; code == SM_OK && i < g->ajouts.nb; i++) {
        const AlerteSecu *al = &g->ajouts.liste[i];
        if (al->couche == NULL || al->regle == NULL || al->gravite < GRAV_BASSE || al->gravite > GRAV_HAUTE)
            code = SM_ERR_ARGUMENT;
        else
            code = alertes_ajouter(&rs->alertes, al->couche, al->regle, al->gravite, "%.159s", al->detail);
    }
    alertes_liberer(&g->ajouts);
    return code;
}

/* Relance de l'agent e : la sécurité refaite sur le même e-mail (sentinelle.h). */
typedef struct {
    Arene                      *a;
    const Email                *e;
    const OptionsOrchestrateur *o;
} RelanceSecurite;

static int relancer_securite(void *contexte, RapportSecurite *rs)
{
    const RelanceSecurite *r = contexte;
    securite_liberer(rs);
    return securite_analyser(r->a, r->e, r->o->securite, rs);
}

static int etape_securite(Arene *a, const Email *e, const OptionsOrchestrateur *o, RapportSecurite *rs)
{
    int code = securite_analyser(a, e, o->securite, rs);
    if (code != SM_OK || o->agents.sentinelle == NULL)
        return code;
    RelanceSecurite r = { a, e, o };
    return o->agents.sentinelle(o->agents.contexte_sentinelle, rs, relancer_securite, &r);
}

static int alertes_amont_valides(const OptionsOrchestrateur *o)
{
    if (o->nb_alertes_amont > ORCHESTRATEUR_ALERTES_AMONT_MAX
        || (o->nb_alertes_amont > 0 && o->alertes_amont == NULL))
        return 0;
    for (size_t i = 0; i < o->nb_alertes_amont; i++) {
        const AlerteSecu *al = &o->alertes_amont[i];
        if (al->couche == NULL || al->regle == NULL || al->gravite < GRAV_BASSE || al->gravite > GRAV_HAUTE)
            return 0;
    }
    return 1;
}

/* Une alerte de l'intake au moins moyenne (doublon au contenu différent…) ? */
static int alerte_amont_moyenne(const OptionsOrchestrateur *o)
{
    for (size_t i = 0; i < o->nb_alertes_amont; i++)
        if (o->alertes_amont[i].gravite >= GRAV_MOYENNE)
            return 1;
    return 0;
}

/* ---- Vérification de ce que rendent les crochets ---- */

static int classification_valide(const Classification *c, const char *source)
{
    return categorie_valide((int)c->categorie) && c->confiance >= 0.0f && c->confiance <= 1.0f
        && c->nb_etiquettes >= 0 && c->nb_etiquettes <= CLASSIFICATION_ETIQUETTES_MAX
        && source != NULL && (strcmp(source, "regle") == 0 || strcmp(source, "ia") == 0);
}

static int evenement_valide(const EnregistrementEvenement *ev)
{
    return (int)ev->type >= (int)EVT_EXAMEN && (int)ev->type <= (int)EVT_AUTRE && ev->source != NULL
        && (strcmp(ev->source, "ics") == 0 || strcmp(ev->source, "texte") == 0
            || strcmp(ev->source, "utilisateur") == 0);
}

#define INSTANT_MIN (-62135596800LL)   /* 0001-01-01T00:00:00Z */
#define INSTANT_MAX 253402300799LL     /* 9999-12-31T23:59:59Z */

/* Événement de l'agent c (revue p3-core) : source « texte », sans UID, SEQUENCE ni occurrence
 * (il ne remplace ni n'annule aucune invitation, stockage.h) ; début entre l'an 1 et l'an 9999
 * (sinon 0 : écarté) ; fin hors bornes ou pas après le début : sans fin. */
static int borner_evenement_texte(EnregistrementEvenement *ev)
{
    ev->source = "texte";
    ev->uid = "";
    ev->sequence = 0;
    ev->exception = 0;
    ev->occurrence = 0;
    ev->journee = ev->journee ? 1 : 0;
    ev->annule = ev->annule ? 1 : 0;
    if (ev->debut < INSTANT_MIN || ev->debut > INSTANT_MAX)
        return 0;
    if (ev->fin <= ev->debut || ev->fin > INSTANT_MAX)
        ev->fin = 0;
    return 1;
}

/* F9 : statut final, du plus grave au moins grave. */
static const char *statut_final(const RapportSecurite *rs, const Classification *cl)
{
    if (strcmp(rs->statut, "quarantaine") == 0)
        return "quarantaine";
    if (strcmp(rs->statut, "a_verifier") == 0 || rs->suspect
        || !(cl->confiance >= ORCHESTRATEUR_SEUIL_CONFIANCE))
        return "a_verifier";
    return "traite";
}

/* ---- Étape 4 : agenda ---- */

/* ASCII, casse ignorée. */
static int finit_par(const char *s, const char *fin)
{
    if (s == NULL)
        return 0;
    size_t n = strlen(s), m = strlen(fin);
    if (n < m)
        return 0;
    for (size_t i = 0; i < m; i++) {
        char c = s[n - m + i];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        if (c != fin[i])
            return 0;
    }
    return 1;
}

static int est_calendrier(const PieceJointe *p)
{
    if (p->type_declare != NULL
        && (strcmp(p->type_declare, "text/calendar") == 0 || strcmp(p->type_declare, "application/ics") == 0))
        return 1;
    return finit_par(p->nom, ".ics");
}

static int lire_invitations(Arene *a, const Email *e, RapportSecurite *rs, Agenda *g)
{
    for (size_t k = 0; k < e->nb_pieces; k++) {
        const PieceJointe *p = &e->pieces[k];
        if (!est_calendrier(p))
            continue;
        EvenementIcs *evts = NULL;
        size_t nb = 0;
        int code = (p->donnees != NULL && p->taille > 0)
                 ? ics_analyser(a, p->donnees, p->taille, p->methode, &evts, &nb)
                 : SM_ERR_FORMAT;
        if (code == SM_ERR_MEMOIRE)
            return code;
        if (code != SM_OK && code != SM_ERR_LIMITE) {
            if (alertes_ajouter(&rs->alertes, "ics", "ics_illisible", GRAV_BASSE,
                                "pi\xC3\xA8" "ce n\xC2\xB0%zu : invitation illisible, aucun \xC3\xA9v\xC3\xA9nement lu",
                                k + 1) != SM_OK)
                return SM_ERR_MEMOIRE;
            continue;
        }
        if (code == SM_ERR_LIMITE
            && alertes_ajouter(&rs->alertes, "ics", "ics_limite", GRAV_BASSE,
                               "pi\xC3\xA8" "ce n\xC2\xB0%zu : invitation trop longue, %zu \xC3\xA9v\xC3\xA9nement(s) lu(s)",
                               k + 1, nb) != SM_OK)
            return SM_ERR_MEMOIRE;
        for (size_t i = 0; i < nb; i++) {
            const EvenementIcs *x = &evts[i];
            if (x->annule) {
                code = ajouter_annulation(g, x->uid, x->exception, x->occurrence);
                if (code == SM_OK)
                    code = ajouter_annule(g, x->debut, x->journee);
            } else {
                EnregistrementEvenement ev;
                memset(&ev, 0, sizeof ev);
                ev.uid = x->uid;
                ev.titre = x->titre;
                ev.lieu = x->lieu;
                ev.debut = x->debut;
                ev.fin = x->fin;
                ev.journee = x->journee;
                ev.type = x->type;
                ev.source = "ics";
                ev.sequence = x->sequence;
                ev.exception = x->exception;
                ev.occurrence = x->occurrence;
                code = ajouter_evenement(g, &ev);
            }
            if (code != SM_OK)
                return code;
        }
    }
    return SM_OK;
}

/* ---- Enregistrement préparé ---- */

/* Pièces enregistrées : celles de l'e-mail, puis celles que la macro n'a pas exportées (verdict
 * non_analyse, taille 0). Tableaux dans l'arène. */
static int preparer_pieces(Arene *a, const Email *e, const RapportSecurite *rs, EnregistrementEmail *r)
{
    r->pieces = e->pieces;
    r->nb_pieces = e->nb_pieces;
    r->verdicts = rs->verdicts;
    if (rs->nb_ignorees == 0)
        return SM_OK;
    if (e->nb_pieces > SIZE_MAX / 2 - rs->nb_ignorees)
        return SM_ERR_MEMOIRE;
    size_t nb = e->nb_pieces + rs->nb_ignorees;
    PieceJointe *p = arene_alloc_tableau(a, nb, sizeof *p);
    VerdictPiece *v = arene_alloc_tableau(a, nb, sizeof *v);
    if (p == NULL || v == NULL)
        return SM_ERR_MEMOIRE;
    for (size_t k = 0; k < e->nb_pieces; k++) {
        p[k] = e->pieces[k];
        v[k] = rs->verdicts[k];
    }
    for (size_t i = 0; i < rs->nb_ignorees; i++) {
        size_t k = e->nb_pieces + i;
        p[k].nom = rs->ignorees[i].nom;
        v[k].type_reel = NULL;
        v[k].verdict = VERDICT_NON_ANALYSE;
        snprintf(v[k].raison, sizeof v[k].raison, "non export\xC3\xA9" "e par la macro (raison=%s), "
                 "rest\xC3\xA9" "e dans Outlook sans analyse", rs->ignorees[i].raison);
    }
    r->pieces = p;
    r->nb_pieces = nb;
    r->verdicts = v;
    return SM_OK;
}

static int preparer_alertes(Arene *a, ResultatOrchestrateur *r)
{
    const ListeAlertes *l = &r->securite.alertes;
    if (l->nb == 0)
        return SM_OK;
    r->alertes = arene_alloc_tableau(a, l->nb, sizeof *r->alertes);
    if (r->alertes == NULL)
        return SM_ERR_MEMOIRE;
    for (size_t i = 0; i < l->nb; i++) {
        r->alertes[i].couche = l->liste[i].couche;
        r->alertes[i].regle = l->liste[i].regle;
        r->alertes[i].gravite = gravite_texte(l->liste[i].gravite);
        r->alertes[i].detail = l->liste[i].detail;
    }
    r->nb_alertes = l->nb;
    return SM_OK;
}

static void preparer_identite(const Email *e, const OptionsOrchestrateur *o, int64_t reception,
                              EnregistrementEmail *r)
{
    r->message_id = e->message_id;
    r->empreinte = o->empreinte;
    r->empreinte_contenu = o->empreinte_contenu;
    r->expediteur = e->de_adresse;
    r->expediteur_nom = e->de_nom;
    r->domaine = e->domaine;
    r->objet = e->objet;
    r->date_envoi = e->date_envoi;
    r->date_reception = reception;
    r->avertissements = e->avertissements;
}

/* ---- Orchestration ---- */

int orchestrateur_analyser(Arene *a, const Email *e, const OptionsOrchestrateur *o,
                           ResultatOrchestrateur *r)
{
    if (r == NULL)
        return SM_ERR_ARGUMENT;
    memset(r, 0, sizeof *r);
    alertes_init(&r->securite.alertes);
    r->source = "regle";
    r->statut = "a_verifier";
    if (a == NULL || e == NULL || o == NULL || o->empreinte == NULL || !alertes_amont_valides(o))
        return SM_ERR_ARGUMENT;
    const RegleClassement *regles;
    const int64_t *ids = NULL;
    size_t nb_regles = 0;
    if (o->regles != NULL) {
        regles = o->regles->regles;
        ids = o->regles->ids;
        nb_regles = o->regles->nb;
        if (nb_regles > 0 && regles == NULL)
            return SM_ERR_ARGUMENT;
    } else {
        regles = regles_par_defaut(&nb_regles);
    }
    int64_t reception = o->reception > 0 && o->reception <= INSTANT_MAX ? o->reception : pf_maintenant();
    RapportSecurite *rs = &r->securite;

    /* 1. Sécurité (agent e), puis les alertes de l'intake. */
    int code = etape_securite(a, e, o, rs);
    for (size_t i = 0; code == SM_OK && i < o->nb_alertes_amont; i++) {
        const AlerteSecu *al = &o->alertes_amont[i];
        code = alertes_ajouter(&rs->alertes, al->couche, al->regle, al->gravite, "%s", al->detail);
    }
    if (code != SM_OK)
        return code;
    decider(rs, 1);

    /* 2. Agent a, sur l'objet et le texte nettoyés. */
    Classification *cl = arene_alloc(a, sizeof *cl);
    unsigned char *declenchees = nb_regles > 0 ? arene_alloc(a, nb_regles) : NULL;
    if (cl == NULL || (nb_regles > 0 && declenchees == NULL))
        return SM_ERR_MEMOIRE;
    Email nettoye = *e;
    if (rs->texte.objet != NULL)
        nettoye.objet = rs->texte.objet;
    int tres_sure = 0;
    code = regles_classer_sure(&nettoye, rs->texte.texte, rs->suspect, regles, nb_regles, cl,
                               declenchees, &tres_sure);
    if (code != SM_OK)
        return code;
    r->classement = cl;
    size_t nb_utilisees = 0;
    for (size_t i = 0; ids != NULL && i < nb_regles; i++)
        nb_utilisees += declenchees[i] != 0;
    if (nb_utilisees > 0) {
        r->regles_utilisees = arene_alloc_tableau(a, nb_utilisees, sizeof *r->regles_utilisees);
        if (r->regles_utilisees == NULL)
            return SM_ERR_MEMOIRE;
        for (size_t i = 0; i < nb_regles; i++)
            if (declenchees[i])
                r->regles_utilisees[r->nb_regles_utilisees++] = ids[i];
    }

    /* Phase 4 : agents b et f (crochet classer). F8 : jamais pour un e-mail SUSPECT. */
    Classification avis = *cl;
    EntreeAgents entree = { e, rs, &avis, declenchees, reception, NULL, tres_sure, 0 };
    GardeCrochet garde;
    if (!rs->suspect && o->agents.classer != NULL) {
        const char *source = "regle";
        code = garde_ouvrir(a, rs, &entree, &garde);
        if (code == SM_OK)
            code = o->agents.classer(o->agents.contexte_classer, a, &entree, cl, &source);
        code = garde_fermer(rs, &entree, &garde, code);
        if (code != SM_OK)
            return code;
        if (!classification_valide(cl, source))
            return SM_ERR_ARGUMENT;
        r->source = strcmp(source, "ia") == 0 ? "ia" : "regle";
    }

    /* 3. F9 et statut final (les crochets ont pu ajouter des alertes). */
    decider(rs, 0);
    r->statut = statut_final(rs, cl);

    /* 4. Agenda : .ics, puis agent c (crochet evenements ; prévenu, sans IA, pour un e-mail
     * SUSPECT). Rien pour un e-mail en quarantaine. Les événements d'un e-mail SUSPECT, classé
     * SUSPECT ou signalé par une alerte moyenne de l'intake sont retenus (stockage.h) et ses
     * annulations écartées. */
    Agenda g;
    memset(&g, 0, sizeof g);
    g.a = a;
    entree.suspect = rs->suspect || cl->categorie == CAT_SUSPECT;
    int retenir = entree.suspect || alerte_amont_moyenne(o);
    if (strcmp(r->statut, "quarantaine") != 0) {
        code = lire_invitations(a, e, rs, &g);
        if (code == SM_OK && o->agents.evenements != NULL) {
            EnregistrementEvenement *texte = NULL;
            size_t nb_texte = 0;
            code = garde_ouvrir(a, rs, &entree, &garde);
            if (code == SM_OK)
                code = o->agents.evenements(o->agents.contexte_evenements, a, &entree, &texte, &nb_texte);
            code = garde_fermer(rs, &entree, &garde, code);
            if (code == SM_OK && nb_texte > 0 && texte == NULL)
                code = SM_ERR_ARGUMENT;
            for (size_t i = 0; code == SM_OK && i < nb_texte; i++) {
                if (!evenement_valide(&texte[i])) {
                    code = SM_ERR_ARGUMENT;
                    break;
                }
                EnregistrementEvenement ev = texte[i];
                if (borner_evenement_texte(&ev) && !deja_dans_ics(&g, &ev) && !annonce_annulation(ev.titre))
                    code = ajouter_evenement(&g, &ev);
            }
            /* Le crochet a pu ajouter des alertes : statut décidé de nouveau. En quarantaine,
             * plus aucun événement ni annulation. */
            if (code == SM_OK) {
                decider(rs, 0);
                r->statut = statut_final(rs, cl);
                if (strcmp(r->statut, "quarantaine") == 0) {
                    g.nb = 0;
                    g.nb_annulations = 0;
                }
            }
        }
        if (code != SM_OK)
            return code;
    }

    /* 5. Agent d : priorité vue à la réception. */
    for (size_t i = 0; i < g.nb; i++)
        g.evts[i].priorite = echeance_priorite(g.evts[i].type, g.evts[i].debut, g.evts[i].fin, reception);
    r->evenements = g.evts;
    r->nb_evenements = g.nb;
    r->evenements_retenus = retenir;
    r->annulations = retenir ? NULL : g.annulations;
    r->nb_annulations = retenir ? 0 : g.nb_annulations;

    /* Enregistrement prêt pour l'étape 6. */
    code = preparer_alertes(a, r);
    if (code != SM_OK)
        return code;
    EnregistrementEmail *en = &r->enregistrement;
    preparer_identite(e, o, reception, en);
    code = preparer_pieces(a, e, rs, en);
    if (code != SM_OK)
        return code;
    en->extrait = rs->extrait;
    en->objet_masque = rs->objet_masque;
    en->statut = r->statut;
    en->suspect = rs->suspect;
    en->classification = cl;
    en->source_classification = r->source;
    en->evenements = r->evenements;
    en->nb_evenements = r->nb_evenements;
    en->annulations = r->annulations;
    en->nb_annulations = r->nb_annulations;
    en->evenements_retenus = r->evenements_retenus;
    en->regles_utilisees = r->regles_utilisees;
    en->nb_regles_utilisees = r->nb_regles_utilisees;
    return SM_OK;
}

int orchestrateur_enregistrer(Stockage *s, const ResultatOrchestrateur *r, int64_t *id)
{
    if (s == NULL || r == NULL || r->classement == NULL)
        return SM_ERR_ARGUMENT;
    return stockage_enregistrer(s, &r->enregistrement, r->alertes, r->nb_alertes, id);
}

void orchestrateur_liberer(ResultatOrchestrateur *r)
{
    if (r != NULL)
        securite_liberer(&r->securite);
}
