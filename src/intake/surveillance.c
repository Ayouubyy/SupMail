/* surveillance.c — passes, reprise progressive, surveillance, import (voir surveillance.h). */
#include "intake/surveillance.h"
#include "util/erreurs.h"
#include "util/journal.h"
#include "util/plateforme.h"
#include "util/temps.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REPRISE_MAX_PASSES 300     /* 5 minutes à une passe par seconde */
#define AGE_TMP_SUSPECT    3600    /* un .tmp plus vieux qu'une heure est signalé */
#define DEBIT_FENETRE      60      /* secondes de la fenêtre glissante de la limite de débit */
#define DEBIT_PLAFOND      100000u /* limite plus haute ramenée à ce nombre (taille du tableau) */

/* Ce qu'on sait d'un fichier du dépôt d'une passe à l'autre. */
typedef struct {
    char         *nom;
    uint64_t      taille;         /* dernière taille vue */
    int64_t       marque;         /* dernière date de modification vue (valeur opaque) */
    int64_t       stable_depuis;  /* heure où cette taille et cette date ont été vues la première fois */
    int           pret;           /* copié par « importer » : traité sans attendre */
    unsigned      echecs;         /* échecs temporaires d'affilée */
    unsigned long prochaine;      /* numéro de la passe de la prochaine tentative */
    int           vu;             /* présent lors de la passe en cours ? */
} Suivi;

struct EtatPasses {
    unsigned long passe;
    Suivi        *suivis;
    size_t        nb_suivis, cap_suivis;
    char        **tmp_signales;
    size_t        nb_tmp, cap_tmp;
    /* Limite de débit : heures des derniers traitements (ordre croissant), dernière alerte. */
    int64_t     (*horloge)(void);
    int64_t      *instants;
    size_t        nb_instants, cap_instants;
    int           alerte_emise;
    int64_t       derniere_alerte;
};

EtatPasses *intake_etat_creer(void)
{
    EtatPasses *e = calloc(1, sizeof(EtatPasses));
    if (e != NULL)
        e->horloge = pf_maintenant;
    return e;
}

void intake_etat_horloge(EtatPasses *e, int64_t (*horloge)(void))
{
    e->horloge = horloge != NULL ? horloge : pf_maintenant;
}

void intake_etat_liberer(EtatPasses *e)
{
    if (e == NULL)
        return;
    for (size_t i = 0; i < e->nb_suivis; i++)
        free(e->suivis[i].nom);
    free(e->suivis);
    for (size_t i = 0; i < e->nb_tmp; i++)
        free(e->tmp_signales[i]);
    free(e->tmp_signales);
    free(e->instants);
    free(e);
}

static Suivi *trouver_suivi(EtatPasses *e, const char *nom)
{
    for (size_t i = 0; i < e->nb_suivis; i++)
        if (strcmp(e->suivis[i].nom, nom) == 0)
            return &e->suivis[i];
    return NULL;
}

static Suivi *ajouter_suivi(EtatPasses *e, const char *nom)
{
    if (e->nb_suivis == e->cap_suivis) {
        size_t cap = e->cap_suivis == 0 ? 8 : e->cap_suivis * 2;
        Suivi *t = realloc(e->suivis, cap * sizeof *t);
        if (t == NULL)
            return NULL;
        e->suivis = t;
        e->cap_suivis = cap;
    }
    size_t lg = strlen(nom);
    char *copie = malloc(lg + 1);
    if (copie == NULL)
        return NULL;
    memcpy(copie, nom, lg + 1);
    Suivi *s = &e->suivis[e->nb_suivis++];
    memset(s, 0, sizeof *s);
    s->nom = copie;
    s->vu = 1;
    return s;
}

static void retirer_suivi(EtatPasses *e, Suivi *s)
{
    free(s->nom);
    *s = e->suivis[--e->nb_suivis];
}

int intake_etat_marquer_pret(EtatPasses *e, const char *nom)
{
    Suivi *s = trouver_suivi(e, nom);
    if (s == NULL)
        s = ajouter_suivi(e, nom);
    if (s == NULL)
        return SM_ERR_MEMOIRE;
    s->pret = 1;
    return SM_OK;
}

/* Signale une seule fois (par exécution) chaque .tmp abandonné depuis plus d'une heure. */
static void signaler_tmp_anciens(EtatPasses *e, const char *depot)
{
    ListeFichiers l;
    if (pf_lister(depot, ".tmp", &l) != SM_OK)
        return;
    for (size_t i = 0; i < l.nb; i++) {
        int deja = 0;
        for (size_t k = 0; k < e->nb_tmp && !deja; k++)
            deja = strcmp(e->tmp_signales[k], l.noms[i]) == 0;
        if (deja)
            continue;
        char *chemin = pf_joindre(depot, l.noms[i]);
        int64_t age = 0;
        int ancien = chemin && pf_age_fichier(chemin, &age) == SM_OK && age > AGE_TMP_SUSPECT;
        free(chemin);
        if (!ancien)
            continue;
        if (e->nb_tmp == e->cap_tmp) {
            size_t cap = e->cap_tmp == 0 ? 8 : e->cap_tmp * 2;
            char **t = realloc(e->tmp_signales, cap * sizeof *t);
            if (t == NULL)
                break;
            e->tmp_signales = t;
            e->cap_tmp = cap;
        }
        e->tmp_signales[e->nb_tmp] = l.noms[i];
        l.noms[i] = NULL;   /* la liste ne libérera pas ce nom */
        journal_ecrire(J_AVERT, "%s : fichier temporaire abandonne depuis plus d'une heure (laisse en place)",
                       e->tmp_signales[e->nb_tmp]);
        e->nb_tmp++;
    }
    pf_liste_liberer(&l);
}

/* 1 si le fichier doit encore attendre d'être stable : sa taille ou sa date de modification a
 * changé depuis la dernière passe, ou n'a pas bougé depuis moins de age_min_s secondes. */
static int encore_instable(const ContexteIntake *ctx, Suivi *s, int nouveau, const char *chemin)
{
    uint64_t taille = 0;
    int64_t marque = 0;
    if (pf_etat_fichier(chemin, &taille, &marque) != SM_OK)
        return 1;                            /* disparu ou illisible : on verra à la passe suivante */
    int64_t maintenant = pf_maintenant();
    if (nouveau || taille != s->taille || marque != s->marque) {
        s->taille = taille;
        s->marque = marque;
        s->stable_depuis = maintenant;
        return 1;
    }
    return maintenant - s->stable_depuis < ctx->age_min_s;
}

/* ---- Limite de débit (§7.1) ---- */

static unsigned debit_max(const ContexteIntake *ctx)
{
    unsigned d = ctx->securite != NULL ? ctx->securite->debit_max : SECURITE_DEBIT_MAX;
    return d > DEBIT_PLAFOND ? DEBIT_PLAFOND : d;
}

/* Oublie les traitements sortis de la fenêtre ; tous, si l'horloge a reculé (sinon la file
 * resterait bloquée jusqu'à ce qu'elle rattrape l'heure perdue). */
static void debit_purger(EtatPasses *e, int64_t maintenant)
{
    if (e->nb_instants > 0 && e->instants[e->nb_instants - 1] > maintenant) {
        e->nb_instants = 0;
        return;
    }
    size_t k = 0;
    while (k < e->nb_instants && maintenant - e->instants[k] >= DEBIT_FENETRE)
        k++;
    if (k > 0) {
        memmove(e->instants, e->instants + k, (e->nb_instants - k) * sizeof *e->instants);
        e->nb_instants -= k;
    }
}

/* Compte un traitement (appelé quand nb_instants < max <= DEBIT_PLAFOND). Mémoire insuffisante :
 * il n'est pas compté, plutôt que de bloquer la file. */
static void debit_noter(EtatPasses *e, int64_t maintenant)
{
    if (e->nb_instants == e->cap_instants) {
        size_t cap = e->cap_instants == 0 ? 16 : e->cap_instants * 2;
        if (cap > DEBIT_PLAFOND)
            cap = DEBIT_PLAFOND;
        if (cap <= e->nb_instants)
            return;
        int64_t *t = realloc(e->instants, cap * sizeof *t);
        if (t == NULL)
            return;
        e->instants = t;
        e->cap_instants = cap;
    }
    e->instants[e->nb_instants++] = maintenant;
}

/* Au plus une alerte par minute (enregistrée sans e-mail) et une ligne de journal. Un échec
 * d'écriture est journalisé et retenté à la minute suivante. */
static void debit_signaler(ContexteIntake *ctx, EtatPasses *e, int64_t maintenant, unsigned max,
                           size_t restants)
{
    if (e->alerte_emise && maintenant >= e->derniere_alerte
        && maintenant - e->derniere_alerte < DEBIT_FENETRE)
        return;
    e->alerte_emise = 1;
    e->derniere_alerte = maintenant;
    char detail[96];
    snprintf(detail, sizeof detail, "plus de %u e-mails en une minute : traitement diff\xC3\xA9r\xC3\xA9", max);
    Alerte al = { "porte", "debit", "moyenne", detail };
    int code = stockage_ajouter_alerte(ctx->stockage, &al);
    if (code != SM_OK)
        journal_ecrire(J_ERREUR, "alerte de debit non enregistree (%s)", sm_code_texte(code));
    journal_ecrire(J_AVERT, "limite de debit atteinte (%u e-mails par minute) : %zu fichier(s) attendent "
                            "dans depot/", max, restants);
}

int intake_passe(ContexteIntake *ctx, EtatPasses *etat, StatsPasse *stats)
{
    StatsPasse st;
    memset(&st, 0, sizeof st);
    etat->passe++;
    char *depot = pf_joindre(ctx->dossier_donnees, "depot");
    if (depot == NULL)
        return SM_ERR_MEMOIRE;
    ListeFichiers l;
    int code = pf_lister(depot, ".eml", &l);
    if (code != SM_OK) {
        free(depot);
        return code;
    }
    for (size_t i = 0; i < etat->nb_suivis; i++)
        etat->suivis[i].vu = 0;

    unsigned max = debit_max(ctx);
    int interrompue = 0;   /* Ctrl+C ou limite de débit : le reste de depot/ n'a pas été parcouru */
    for (size_t i = 0; i < l.nb; i++) {
        /* Ctrl+C : on s'arrête entre deux fichiers (le fichier en cours est toujours terminé). */
        if (ctx->arret != NULL && *ctx->arret) {
            interrompue = 1;
            break;
        }
        const char *nom = l.noms[i];
        Suivi *s = trouver_suivi(etat, nom);
        int nouveau = s == NULL;
        if (nouveau && (s = ajouter_suivi(etat, nom)) == NULL)
            continue;                        /* mémoire insuffisante : fichier laissé pour plus tard */
        s->vu = 1;
        if (s->echecs > 0 && etat->passe < s->prochaine) {
            st.en_attente++;
            continue;
        }
        if (ctx->age_min_s > 0 && !s->pret && s->echecs == 0) {
            char *chemin = pf_joindre(depot, nom);
            int attendre = chemin == NULL || encore_instable(ctx, s, nouveau, chemin);
            free(chemin);
            if (attendre) {
                st.recents_ignores++;
                continue;
            }
        }
        if (max > 0) {
            int64_t maintenant = etat->horloge();
            debit_purger(etat, maintenant);
            if (etat->nb_instants >= max) {
                /* Ce fichier et les suivants attendent dans depot/ (la file d'attente). */
                st.differes = l.nb - i;
                debit_signaler(ctx, etat, maintenant, max, st.differes);
                interrompue = 1;
                break;
            }
            debit_noter(etat, maintenant);
        }
        switch (intake_traiter_fichier(ctx, nom)) {
        case RES_ENREGISTRE:  st.enregistres++;  break;
        case RES_DOUBLON:     st.doublons++;     break;
        case RES_QUARANTAINE: st.quarantaines++; break;
        case RES_REESSAYER: {
            st.reessais++;
            s->echecs++;
            unsigned long attente = s->echecs > 9 ? REPRISE_MAX_PASSES : 1ul << (s->echecs - 1);
            if (attente > REPRISE_MAX_PASSES)
                attente = REPRISE_MAX_PASSES;
            s->prochaine = etat->passe + attente;
            continue;
        }
        }
        retirer_suivi(etat, s);
    }
    /* Les fichiers disparus n'ont plus besoin d'être suivis. Après une interruption, les fichiers
     * non parcourus n'ont pas été vus : on garde leur suivi (stabilité, reprise). */
    for (size_t i = 0; i < etat->nb_suivis && !interrompue;)
        if (!etat->suivis[i].vu)
            retirer_suivi(etat, &etat->suivis[i]);
        else
            i++;

    if (!interrompue)
        signaler_tmp_anciens(etat, depot);
    pf_liste_liberer(&l);
    free(depot);
    if (stats != NULL)
        *stats = st;
    return SM_OK;
}

int intake_surveiller(ContexteIntake *ctx, volatile sig_atomic_t *arret)
{
    return intake_surveiller_avec(ctx, arret, NULL, NULL);
}

int intake_surveiller_avec(ContexteIntake *ctx, volatile sig_atomic_t *arret,
                           void (*attendre)(void *contexte, int ms), void *contexte)
{
    EtatPasses *etat = intake_etat_creer();
    if (etat == NULL)
        return SM_ERR_MEMOIRE;
    ctx->arret = arret;   /* vu aussi entre deux fichiers d'une passe */
    while (!*arret) {
        if (ctx->avant_passe != NULL)
            ctx->avant_passe(ctx, ctx->contexte_passe);
        int code = intake_passe(ctx, etat, NULL);
        if (code != SM_OK)
            journal_ecrire(J_ERREUR, "passe impossible (%s)", sm_code_texte(code));
        /* Attente d'une seconde, par tranches pour réagir vite à Ctrl+C (et faire tourner le
         * serveur web pendant ce temps). */
        for (int i = 0; i < 10 && !*arret; i++) {
            if (attendre != NULL)
                attendre(contexte, 100);
            else
                pf_dormir_ms(100);
        }
    }
    intake_etat_liberer(etat);
    return SM_OK;
}

void intake_nom_neuf(int64_t utc, uint32_t alea, char nom[32])
{
    char iso[21];   /* "2026-11-19T13:05:00Z" */
    temps_iso_utc(utc, iso);
    snprintf(nom, 32, "%.4s%.2s%.2s-%.2s%.2s%.2s-%08x.eml",
             iso, iso + 5, iso + 8, iso + 11, iso + 14, iso + 17, (unsigned)alea);
}

/* Ajoute une copie de nom à la liste (tableau agrandi d'un élément). */
static int ajouter_nom(ListeFichiers *l, const char *nom)
{
    char **t = realloc(l->noms, (l->nb + 1) * sizeof *t);
    if (t == NULL)
        return SM_ERR_MEMOIRE;
    l->noms = t;
    size_t lg = strlen(nom);
    l->noms[l->nb] = malloc(lg + 1);
    if (l->noms[l->nb] == NULL)
        return SM_ERR_MEMOIRE;
    memcpy(l->noms[l->nb], nom, lg + 1);
    l->nb++;
    return SM_OK;
}

int intake_importer(const char *dossier_donnees, const char *source, size_t *nb_copies,
                    size_t *nb_echecs, ListeFichiers *crees)
{
    *nb_copies = 0;
    if (nb_echecs != NULL)
        *nb_echecs = 0;
    if (crees != NULL) {
        crees->noms = NULL;
        crees->nb = 0;
    }
    if (!pf_existe(source))
        return SM_ERR_INTROUVABLE;
    char *depot = pf_joindre(dossier_donnees, "depot");
    if (depot == NULL)
        return SM_ERR_MEMOIRE;
    ListeFichiers l;
    int code = pf_lister(source, ".eml", &l);
    for (size_t i = 0; code == SM_OK && i < l.nb; i++) {
        char nom[32], nom_tmp[40];
        char *cible = NULL, *cible_tmp = NULL;
        /* Nom neuf qui n'existe pas encore (ni en .eml ni en .tmp). */
        for (int essai = 0; essai < 100; essai++) {
            intake_nom_neuf(pf_maintenant(), pf_aleatoire32(), nom);
            snprintf(nom_tmp, sizeof nom_tmp, "%s.tmp", nom);
            free(cible);
            free(cible_tmp);
            cible = pf_joindre(depot, nom);
            cible_tmp = pf_joindre(depot, nom_tmp);
            if (cible == NULL || cible_tmp == NULL || (!pf_existe(cible) && !pf_existe(cible_tmp)))
                break;
        }
        char *src = pf_joindre(source, l.noms[i]);
        if (src == NULL || cible == NULL || cible_tmp == NULL)
            code = SM_ERR_MEMOIRE;
        /* La copie commence par la marque d'import : ses en-têtes X-SupMail-* ne seront pas crus. */
        int copie = code == SM_OK ? pf_copier_fichier_prefixe(src, cible_tmp, MIME_MARQUE_IMPORT,
                                                              sizeof MIME_MARQUE_IMPORT - 1)
                                  : code;
        if (copie == SM_OK) {
            copie = pf_renommer(cible_tmp, cible);
            if (copie != SM_OK)
                pf_supprimer(cible_tmp);
        }
        if (code == SM_OK && copie == SM_OK) {
            (*nb_copies)++;
            if (crees != NULL)
                code = ajouter_nom(crees, nom);
        } else if (code == SM_OK && nb_echecs != NULL) {
            (*nb_echecs)++;   /* fichier illisible ou verrouillé : on passe au suivant */
        }
        free(src);
        free(cible);
        free(cible_tmp);
    }
    pf_liste_liberer(&l);
    free(depot);
    return code;
}
