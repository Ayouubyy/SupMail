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

/* Fichier en attente de nouvelle tentative. */
typedef struct {
    char         *nom;
    unsigned      echecs;
    unsigned long prochaine;   /* numéro de la passe de la prochaine tentative */
    int           vu;          /* présent lors de la passe en cours ? */
} Reprise;

struct EtatPasses {
    unsigned long passe;
    Reprise      *reprises;
    size_t        nb_reprises, cap_reprises;
    char        **tmp_signales;
    size_t        nb_tmp, cap_tmp;
};

EtatPasses *intake_etat_creer(void)
{
    return calloc(1, sizeof(EtatPasses));
}

void intake_etat_liberer(EtatPasses *e)
{
    if (e == NULL)
        return;
    for (size_t i = 0; i < e->nb_reprises; i++)
        free(e->reprises[i].nom);
    free(e->reprises);
    for (size_t i = 0; i < e->nb_tmp; i++)
        free(e->tmp_signales[i]);
    free(e->tmp_signales);
    free(e);
}

static Reprise *trouver_reprise(EtatPasses *e, const char *nom)
{
    for (size_t i = 0; i < e->nb_reprises; i++)
        if (strcmp(e->reprises[i].nom, nom) == 0)
            return &e->reprises[i];
    return NULL;
}

static Reprise *ajouter_reprise(EtatPasses *e, const char *nom)
{
    if (e->nb_reprises == e->cap_reprises) {
        size_t cap = e->cap_reprises == 0 ? 8 : e->cap_reprises * 2;
        Reprise *t = realloc(e->reprises, cap * sizeof *t);
        if (t == NULL)
            return NULL;
        e->reprises = t;
        e->cap_reprises = cap;
    }
    size_t lg = strlen(nom);
    char *copie = malloc(lg + 1);
    if (copie == NULL)
        return NULL;
    memcpy(copie, nom, lg + 1);
    Reprise *r = &e->reprises[e->nb_reprises++];
    r->nom = copie;
    r->echecs = 0;
    r->prochaine = 0;
    r->vu = 1;
    return r;
}

static void retirer_reprise(EtatPasses *e, Reprise *r)
{
    free(r->nom);
    *r = e->reprises[--e->nb_reprises];
}

/* Signale une seule fois (par exécution) chaque .tmp abandonné depuis plus d'une heure. */
static void signaler_tmp_anciens(const ContexteIntake *ctx, EtatPasses *e, const char *depot)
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
    (void)ctx;
    pf_liste_liberer(&l);
}

int intake_passe(ContexteIntake *ctx, EtatPasses *etat, StatsPasse *stats)
{
    StatsPasse s;
    memset(&s, 0, sizeof s);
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
    for (size_t i = 0; i < etat->nb_reprises; i++)
        etat->reprises[i].vu = 0;

    for (size_t i = 0; i < l.nb; i++) {
        const char *nom = l.noms[i];
        Reprise *r = trouver_reprise(etat, nom);
        if (r != NULL) {
            r->vu = 1;
            if (etat->passe < r->prochaine) {
                s.en_attente++;
                continue;
            }
        } else if (ctx->age_min_s > 0) {
            char *chemin = pf_joindre(depot, nom);
            int64_t age = 0;
            int recent = chemin && pf_age_fichier(chemin, &age) == SM_OK && age < ctx->age_min_s;
            free(chemin);
            if (recent) {
                s.recents_ignores++;
                continue;
            }
        }
        switch (intake_traiter_fichier(ctx, nom)) {
        case RES_ENREGISTRE:  s.enregistres++;  break;
        case RES_DOUBLON:     s.doublons++;     break;
        case RES_QUARANTAINE: s.quarantaines++; break;
        case RES_REESSAYER:
            s.reessais++;
            if (r == NULL)
                r = ajouter_reprise(etat, nom);
            if (r != NULL) {
                r->echecs++;
                unsigned long attente = r->echecs > 9 ? REPRISE_MAX_PASSES : 1ul << (r->echecs - 1);
                if (attente > REPRISE_MAX_PASSES)
                    attente = REPRISE_MAX_PASSES;
                r->prochaine = etat->passe + attente;
            }
            continue;
        }
        if (r != NULL)
            retirer_reprise(etat, r);
    }
    /* Les fichiers disparus n'ont plus besoin de reprise. */
    for (size_t i = 0; i < etat->nb_reprises;)
        if (!etat->reprises[i].vu)
            retirer_reprise(etat, &etat->reprises[i]);
        else
            i++;

    signaler_tmp_anciens(ctx, etat, depot);
    pf_liste_liberer(&l);
    free(depot);
    if (stats != NULL)
        *stats = s;
    return SM_OK;
}

int intake_surveiller(ContexteIntake *ctx, volatile sig_atomic_t *arret)
{
    EtatPasses *etat = intake_etat_creer();
    if (etat == NULL)
        return SM_ERR_MEMOIRE;
    int code = SM_OK;
    while (!*arret) {
        code = intake_passe(ctx, etat, NULL);
        if (code != SM_OK)
            journal_ecrire(J_ERREUR, "passe impossible (%s)", sm_code_texte(code));
        /* Attente d'une seconde, par tranches pour réagir vite à Ctrl+C. */
        for (int i = 0; i < 10 && !*arret; i++)
            pf_dormir_ms(100);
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

int intake_importer(const char *dossier_donnees, const char *source, size_t *nb_copies)
{
    *nb_copies = 0;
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
        if (code == SM_OK)
            code = pf_copier_fichier(src, cible_tmp);
        if (code == SM_OK) {
            code = pf_renommer(cible_tmp, cible);
            if (code != SM_OK)
                pf_supprimer(cible_tmp);
        }
        if (code == SM_OK)
            (*nb_copies)++;
        free(src);
        free(cible);
        free(cible_tmp);
    }
    pf_liste_liberer(&l);
    free(depot);
    return code;
}
