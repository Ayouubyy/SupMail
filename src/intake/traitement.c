/* traitement.c — traitement d'un fichier du dépôt (voir traitement.h). */
#include "intake/traitement.h"
#include "agents/orchestrateur.h"
#include "intake/empreinte.h"
#include "intake/quarantaine.h"
#include "mime/dates.h"
#include "mime/email.h"
#include "util/erreurs.h"
#include "util/journal.h"
#include "util/plateforme.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void intake_contexte_defaut(ContexteIntake *c, const char *dossier_donnees, Stockage *s)
{
    c->dossier_donnees = dossier_donnees;
    c->stockage = s;
    c->conserver = 0;
    c->taille_max = SM_TAILLE_MAX_EMAIL;
    c->age_min_s = 2;
    c->arret = NULL;
    c->dossier_depot = NULL;
    c->securite = NULL;
    c->agents = NULL;
    c->avant_passe = NULL;
    c->contexte_passe = NULL;
}

int intake_preparer_dossiers(const char *dossier_donnees)
{
    static const char *const SOUS[] = { "depot", "quarantaine", "traites", "journal", "tmp" };
    for (size_t i = 0; i < sizeof SOUS / sizeof SOUS[0]; i++) {
        char *d = pf_joindre(dossier_donnees, SOUS[i]);
        int code = d ? pf_creer_dossiers(d) : SM_ERR_MEMOIRE;
        free(d);
        if (code != SM_OK)
            return code;
    }
    return SM_OK;
}

/* Chemin <dossier_donnees>/<sous>/<nom> (malloc). */
char *intake_chemin_depot(const ContexteIntake *ctx)
{
    if (ctx->dossier_depot == NULL)
        return pf_joindre(ctx->dossier_donnees, "depot");
    size_t n = strlen(ctx->dossier_depot);
    char *r = malloc(n + 1);
    if (r != NULL)
        memcpy(r, ctx->dossier_depot, n + 1);
    return r;
}

#if defined(_WIN32)
#define EST_SEPARATEUR(c) ((c) == '/' || (c) == '\\')
#else
#define EST_SEPARATEUR(c) ((c) == '/')
#endif

int intake_depot_hors_supmail(const char *dossier_donnees, const char *depot)
{
    static const char *const SOUS[] = { "", "traites", "quarantaine", "journal", "tmp" };   /* "" : la racine */
    enum { NB_SOUS = sizeof SOUS / sizeof SOUS[0] };
    if (dossier_donnees == NULL || depot == NULL || depot[0] == '\0')
        return SM_ERR_ARGUMENT;
    /* Le système de fichiers compare (casse, liens, noms courts, « .. ») : un témoin posé dans
     * chaque dossier de SupMail est cherché dans le dépôt et, sauf pour la racine, ses parents. */
    unsigned graine = (unsigned)pf_aleatoire32();
    char noms[NB_SOUS][40];
    char *temoins[NB_SOUS] = { NULL };
    int code = SM_OK;
    for (size_t i = 0; i < NB_SOUS; i++) {
        snprintf(noms[i], sizeof noms[i], ".temoin-%08x-%u.tmp", graine, (unsigned)i);
        char *d = pf_joindre(dossier_donnees, SOUS[i]);
        temoins[i] = d != NULL ? pf_joindre(d, noms[i]) : NULL;
        free(d);
        if (code == SM_OK)
            code = temoins[i] == NULL ? SM_ERR_MEMOIRE : pf_ecrire_fichier(temoins[i], "", 0);
    }
    size_t n = strlen(depot);
    char *prefixe = code == SM_OK ? malloc(n + 1) : NULL;
    if (code == SM_OK && prefixe == NULL)
        code = SM_ERR_MEMOIRE;
    /* Le dépôt entier, puis chaque préfixe qui s'arrête avant un séparateur (ses parents). */
    for (size_t fin = n; code == SM_OK && fin > 0; fin--) {
        if (fin < n && !(EST_SEPARATEUR(depot[fin]) && !EST_SEPARATEUR(depot[fin - 1])))
            continue;
        memcpy(prefixe, depot, fin);
        prefixe[fin] = '\0';
        for (size_t i = fin == n ? 0 : 1; code == SM_OK && i < NB_SOUS; i++) {
            char *t = pf_joindre(prefixe, noms[i]);
            code = t == NULL ? SM_ERR_MEMOIRE : pf_existe(t) ? SM_ERR_ARGUMENT : SM_OK;
            free(t);
        }
    }
    free(prefixe);
    for (size_t i = 0; i < NB_SOUS; i++) {
        if (temoins[i] != NULL)
            pf_supprimer(temoins[i]);
        free(temoins[i]);
    }
    return code;
}

int intake_verifier_depot(const char *dossier_donnees, const char *depot)
{
    int interdit = intake_depot_hors_supmail(dossier_donnees, depot);
    if (interdit != SM_OK)
        return interdit == SM_ERR_ARGUMENT || interdit == SM_ERR_MEMOIRE ? interdit : SM_ERR_ES;
    if (pf_creer_dossiers(depot) != SM_OK)
        return SM_ERR_ES;
    /* Sonde en .tmp : une passe ne la prendrait pas pour un e-mail. */
    char nom[32];
    snprintf(nom, sizeof nom, ".sonde-%08x.tmp", (unsigned)pf_aleatoire32());
    char *q = pf_joindre(dossier_donnees, "quarantaine");
    char *source = pf_joindre(depot, nom);
    char *dest = q != NULL ? pf_joindre(q, nom) : NULL;
    int code = source != NULL && dest != NULL ? pf_ecrire_fichier(source, "", 0) : SM_ERR_MEMOIRE;
    if (code == SM_OK)
        code = pf_renommer(source, dest);
    if (source != NULL)
        pf_supprimer(source);
    if (dest != NULL)
        pf_supprimer(dest);
    free(dest);
    free(source);
    free(q);
    return code == SM_OK || code == SM_ERR_MEMOIRE ? code : SM_ERR_ES;
}

static char *chemin(const ContexteIntake *ctx, const char *sous, const char *nom)
{
    char *d = strcmp(sous, "depot") == 0 ? intake_chemin_depot(ctx) : pf_joindre(ctx->dossier_donnees, sous);
    char *r = d ? pf_joindre(d, nom) : NULL;
    free(d);
    return r;
}

/* Date de réception à enregistrer (traitement.h) :
 *   1. X-SupMail-Recu, posé par la macro (e->date_reception, jamais lu dans une copie importée) ;
 *   2. sinon le premier Received: lisible, le plus haut, posé par le serveur du destinataire :
 *      un historique importé garde ainsi sa vraie date d'arrivée ;
 *   3. sinon l'en-tête Date (date d'envoi) ;
 *   4. sinon maintenant.
 * Une date des étapes 2 et 3 dans le futur (horloge fausse, en-tête forgé) devient maintenant. */
int64_t intake_date_reception(const Email *e)
{
    int64_t maintenant = pf_maintenant();
    if (e == NULL)
        return maintenant;
    if (e->date_reception > 0)
        return e->date_reception;
    int64_t d = 0;
    const char *recu;
    for (size_t i = 0; d <= 0 && (recu = entetes_trouver_ieme(&e->entetes, "Received", i)) != NULL; i++)
        if (date_de_received(recu, &d) != SM_OK)
            d = 0;
    if (d <= 0)
        d = e->date_envoi;
    return (d <= 0 || d > maintenant) ? maintenant : d;
}

/* Champs d'identité d'un e-mail (ou vides si l'e-mail n'a pas pu être lu). */
static void remplir_identite(EnregistrementEmail *r, const Email *e)
{
    r->message_id = e ? e->message_id : "";
    r->expediteur = e ? e->de_adresse : "";
    r->expediteur_nom = e ? e->de_nom : "";
    r->domaine = e ? e->domaine : "";
    r->objet = e ? e->objet : "";
    r->date_envoi = e ? e->date_envoi : 0;
    r->date_reception = intake_date_reception(e);
    r->avertissements = e ? e->avertissements : 0;
}

/* Enregistre une ligne « quarantaine » avec son alerte, puis déplace le fichier dans quarantaine/. */
static ResultatTraitement mettre_en_quarantaine(ContexteIntake *ctx, const char *nom, const Email *e,
                                                const char *empreinte, const char *regle,
                                                const char *gravite, const char *detail)
{
    EnregistrementEmail r;
    memset(&r, 0, sizeof r);
    remplir_identite(&r, e);
    r.empreinte = empreinte;
    r.extrait = "";
    r.statut = "quarantaine";
    /* Revue p3-core : comme une quarantaine de l'orchestrateur, l'e-mail est suspect (R9) et classé
     * SUSPECT, confiance 1, source « regle » : jamais « non classé », jamais un exemple du prompt
     * (stockage_corrections_recentes). La justification ne cite que la règle (statique). */
    Classification c;
    memset(&c, 0, sizeof c);
    c.categorie = CAT_SUSPECT;
    c.confiance = 1.0f;
    snprintf(c.justification, sizeof c.justification,
             "quarantaine de l'intake (%s) : e-mail non analys\xC3\xA9", regle);
    r.suspect = 1;
    r.classification = &c;
    r.source_classification = "regle";
    Alerte alerte = { "intake", regle, gravite, detail };
    int code = stockage_enregistrer(ctx->stockage, &r, &alerte, 1, NULL);
    if (code != SM_OK && code != SM_ERR_DOUBLON) {
        journal_ecrire(J_ERREUR, "%s -> reessayer (%s)", nom, sm_code_texte(code));
        return RES_REESSAYER;
    }
    /* Au premier nom libre de quarantaine/ : un fichier déjà là n'est jamais remplacé. */
    char *source = chemin(ctx, "depot", nom);
    char *dossier = pf_joindre(ctx->dossier_donnees, "quarantaine");
    code = (source && dossier) ? quarantaine_deplacer(source, dossier, nom, NULL) : SM_ERR_MEMOIRE;
    free(source);
    free(dossier);
    if (code != SM_OK) {
        journal_ecrire(J_ERREUR, "%s -> reessayer (deplacement en quarantaine : %s)", nom, sm_code_texte(code));
        return RES_REESSAYER;
    }
    journal_ecrire(J_AVERT, "%s -> quarantaine (%s)", nom, regle);
    return RES_QUARANTAINE;
}

/* Retire le fichier traité du dépôt (ou le range dans traites/). Après un enregistrement, un échec
 * n'est que journalisé : à la passe suivante, le fichier sera reconnu comme doublon. Pour un
 * doublon, l'appelant renvoie RES_REESSAYER, qui fait passer le fichier par la reprise progressive
 * au lieu de le relire à chaque passe. */
static int retirer_du_depot(ContexteIntake *ctx, const char *nom, int conserver)
{
    char *source = chemin(ctx, "depot", nom);
    int code;
    if (conserver) {
        char *dest = chemin(ctx, "traites", nom);
        code = (source && dest) ? pf_renommer(source, dest) : SM_ERR_MEMOIRE;
        free(dest);
    } else {
        code = source ? pf_supprimer(source) : SM_ERR_MEMOIRE;
    }
    free(source);
    if (code != SM_OK)
        journal_ecrire(J_AVERT, "%s : impossible de le retirer du depot (%s)", nom, sm_code_texte(code));
    return code;
}

/* Doublon confirmé : on le retire ; s'il ne peut pas l'être, on réessaiera plus tard. */
static ResultatTraitement retirer_doublon(ContexteIntake *ctx, const char *nom)
{
    if (retirer_du_depot(ctx, nom, 0) != SM_OK)
        return RES_REESSAYER;
    journal_ecrire(J_INFO, "%s -> doublon", nom);
    return RES_DOUBLON;
}

/* Règle de la première alerte haute (pour le journal : jamais de donnée de l'e-mail). */
static const char *regle_haute(const RapportSecurite *rs)
{
    for (size_t i = 0; i < rs->alertes.nb; i++)
        if (rs->alertes.liste[i].gravite >= GRAV_HAUTE)
            return rs->alertes.liste[i].regle;
    return "securite";
}

/* 5. Copie nettoyée (quarantaine), enregistrement en une transaction, puis retrait du dépôt. */
static ResultatTraitement enregistrer_analyse(ContexteIntake *ctx, const char *nom, Email *e,
                                              const ResultatOrchestrateur *res)
{
    const RapportSecurite *rs = &res->securite;
    int quarantaine = strcmp(res->statut, "quarantaine") == 0;
    char *copie = NULL;   /* fichier créé par cet essai : le seul qu'on puisse retirer */
    if (quarantaine) {
        /* Fichier neuf, au premier nom libre : une copie (ou un fichier illisible) déjà en
         * quarantaine sous ce nom n'est jamais remplacée. */
        char *dossier = pf_joindre(ctx->dossier_donnees, "quarantaine");
        int code = dossier != NULL ? quarantaine_ecrire(dossier, nom, e, rs, &copie) : SM_ERR_MEMOIRE;
        free(dossier);
        if (code != SM_OK) {
            journal_ecrire(J_ERREUR, "%s -> reessayer (copie en quarantaine : %s)", nom, sm_code_texte(code));
            return RES_REESSAYER;
        }
    }
    int code = orchestrateur_enregistrer(ctx->stockage, res, NULL);

    ResultatTraitement resultat;
    if (code == SM_OK) {
        /* Ligne validée : l'original peut quitter le dépôt (jamais gardé s'il est en quarantaine). */
        retirer_du_depot(ctx, nom, quarantaine ? 0 : ctx->conserver);
        if (quarantaine) {
            journal_ecrire(J_AVERT, "%s -> quarantaine (%s)", nom, regle_haute(rs));
            resultat = RES_QUARANTAINE;
        } else {
            if (strcmp(res->statut, "traite") == 0)
                journal_ecrire(J_INFO, "%s -> enregistre", nom);
            else
                journal_ecrire(J_INFO, "%s -> enregistre (%s)", nom, res->statut);
            resultat = RES_ENREGISTRE;
        }
    } else if (code == SM_ERR_DOUBLON) {
        /* Enregistré entre-temps par un autre processus : la copie de cet essai est en trop. */
        if (copie != NULL)
            pf_supprimer(copie);
        resultat = retirer_doublon(ctx, nom);
    } else {
        journal_ecrire(J_ERREUR, "%s -> reessayer (%s)", nom, sm_code_texte(code));
        /* Rien n'est enregistré : la copie que cet essai a créée (et elle seule) est retirée ; elle
         * sera refaite au prochain essai. */
        if (copie != NULL)
            pf_supprimer(copie);
        resultat = RES_REESSAYER;
    }
    free(copie);
    return resultat;
}

/*
 * 3. Doublon ? (PH1-dedup-before-security.) L'empreinte (empreinte.h), ou à défaut son ancienne
 * forme (Date sans fuseau lue en UTC, ou v1 d'une base d'avant la v2), est déjà connue :
 *   - même empreinte du contenu, ou ligne d'avant la v3 sans empreinte du contenu : doublon ;
 *   - contenu différent : copie forgée (ou e-mail réécrit) qui reprend les identifiants d'un autre.
 *     Elle n'est PAS écartée : elle prend la clé empreinte_variante (redéposée, elle redevient un
 *     doublon), elle est analysée entièrement et reçoit l'alerte porte/doublon_different (moyenne :
 *     « a_verifier »), dont le détail ne donne que le numéro de l'e-mail d'origine.
 * Renvoie 1 (doublon), 0 (à traiter ; empreinte et *nb_amont mis à jour) ou -1 (base).
 */
static int chercher_doublon(Stockage *s, const Email *e, char empreinte[65], const char *contenu,
                            AlerteSecu *amont, size_t *nb_amont)
{
    *nb_amont = 0;
    char connu[65];
    int64_t id = 0;
    int code = stockage_empreinte_contenu(s, e->message_id, empreinte, connu, &id);
    /* Clé v2 inconnue : celle d'une Date sans fuseau lue en UTC (avant PH1-date-sans-fuseau), puis
       la clé v1 d'une base d'avant la v2 (empreinte.h). */
    char ancienne[65];
    if (code == SM_ERR_INTROUVABLE && id == 0) {
        code = empreinte_calculer_utc(e, ancienne);
        if (code == SM_OK)
            code = stockage_empreinte_contenu(s, e->message_id, ancienne, connu, &id);
    }
    if (code == SM_ERR_INTROUVABLE && id == 0) {
        code = empreinte_calculer_v1(e, ancienne);
        if (code == SM_OK)
            code = stockage_empreinte_contenu(s, e->message_id, ancienne, connu, &id);
    }
    if (code == SM_ERR_INTROUVABLE)
        return id > 0;               /* ligne d'avant la v3 : rien à comparer */
    if (code != SM_OK)
        return -1;
    if (strcmp(connu, contenu) == 0)
        return 1;
    char variante[65];
    empreinte_variante(empreinte, contenu, variante);
    int existe = 0;
    if (stockage_existe(s, e->message_id, variante, &existe) != SM_OK)
        return -1;
    if (existe)
        return 1;
    memcpy(empreinte, variante, sizeof variante);
    memset(amont, 0, sizeof *amont);
    amont->couche = "porte";
    amont->regle = "doublon_different";
    amont->gravite = GRAV_MOYENNE;
    snprintf(amont->detail, sizeof amont->detail, "m\xC3\xAAmes identifiants que l'e-mail n\xC2\xB0%lld,"
             " contenu diff\xC3\xA9rent", (long long)id);
    *nb_amont = 1;
    return 0;
}

ResultatTraitement intake_traiter_fichier(ContexteIntake *ctx, const char *nom)
{
    char *source = chemin(ctx, "depot", nom);
    if (source == NULL)
        return RES_REESSAYER;
    char empreinte[65];
    char detail[64];

    /* 1. Taille : un fichier trop gros n'est même pas lu. */
    uint64_t taille = 0;
    if (pf_taille_fichier(source, &taille) != SM_OK) {
        free(source);
        journal_ecrire(J_ERREUR, "%s -> reessayer (taille illisible)", nom);
        return RES_REESSAYER;
    }
    unsigned char *octets = NULL;
    size_t lu = 0;
    int code = taille > ctx->taille_max ? SM_ERR_TAILLE : pf_lire_fichier(source, ctx->taille_max, &octets, &lu);
    free(source);
    if (code == SM_ERR_TAILLE) {
        empreinte_trop_gros(nom, taille, empreinte);
        snprintf(detail, sizeof detail, "taille=%llu", (unsigned long long)taille);
        return mettre_en_quarantaine(ctx, nom, NULL, empreinte, "taille_email", "moyenne", detail);
    }
    if (code != SM_OK) {
        journal_ecrire(J_ERREUR, "%s -> reessayer (%s)", nom, sm_code_texte(code));
        return RES_REESSAYER;
    }

    /* 2. Analyse MIME. */
    Email *e = NULL;
    code = mime_analyser(octets, lu, &e);
    if (code == SM_ERR_FORMAT || code == SM_ERR_PROFONDEUR || code == SM_ERR_LIMITE) {
        empreinte_brute(octets, lu, empreinte);
        free(octets);
        const char *regle = code == SM_ERR_FORMAT ? "eml_mal_forme"
                          : code == SM_ERR_PROFONDEUR ? "mime_trop_profond" : "mime_limite";
        const char *gravite = code == SM_ERR_FORMAT ? "moyenne" : "haute";
        snprintf(detail, sizeof detail, "code=%s", sm_code_texte(code));
        ResultatTraitement r = mettre_en_quarantaine(ctx, nom, e, empreinte, regle, gravite, detail);
        email_liberer(e);
        return r;
    }
    free(octets);
    if (code != SM_OK) {
        journal_ecrire(J_ERREUR, "%s -> reessayer (%s)", nom, sm_code_texte(code));
        return RES_REESSAYER;
    }

    /* 3. Doublon ? */
    char contenu[65];
    AlerteSecu amont;
    size_t nb_amont = 0;
    int doublon = -1;
    if (empreinte_calculer(e, empreinte) == SM_OK && empreinte_contenu(e, contenu) == SM_OK)
        doublon = chercher_doublon(ctx->stockage, e, empreinte, contenu, &amont, &nb_amont);
    if (doublon < 0) {
        journal_ecrire(J_ERREUR, "%s -> reessayer (base ou memoire)", nom);
        email_liberer(e);
        return RES_REESSAYER;
    }
    if (doublon) {
        email_liberer(e);
        return retirer_doublon(ctx, nom);
    }

    /* 4. Orchestrateur (agents/orchestrateur.h) : sécurité (§7.1 à §7.5), classement par les règles
     * actives de la base, agenda, priorités. */
    ReglesOrchestrateur regles;
    code = orchestrateur_charger_regles(ctx->stockage, e->arene, &regles);
    if (code != SM_OK) {
        journal_ecrire(J_ERREUR, "%s -> reessayer (regles : %s)", nom, sm_code_texte(code));
        email_liberer(e);
        return RES_REESSAYER;
    }
    OptionsOrchestrateur o;
    orchestrateur_options_defaut(&o);
    o.securite = ctx->securite;
    o.regles = &regles;
    o.empreinte = empreinte;
    o.empreinte_contenu = contenu;
    o.reception = intake_date_reception(e);
    o.alertes_amont = nb_amont > 0 ? &amont : NULL;
    o.nb_alertes_amont = nb_amont;
    if (ctx->agents != NULL)
        o.agents = *ctx->agents;
    ResultatOrchestrateur res;
    code = orchestrateur_analyser(e->arene, e, &o, &res);
    if (code != SM_OK) {
        journal_ecrire(J_ERREUR, "%s -> reessayer (analyse : %s)", nom, sm_code_texte(code));
        orchestrateur_liberer(&res);
        email_liberer(e);
        return RES_REESSAYER;
    }
    ResultatTraitement resultat = enregistrer_analyse(ctx, nom, e, &res);
    orchestrateur_liberer(&res);
    email_liberer(e);
    return resultat;
}
