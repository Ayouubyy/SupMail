/* traitement.c — traitement d'un fichier du dépôt (voir traitement.h). */
#include "intake/traitement.h"
#include "intake/empreinte.h"
#include "mime/dates.h"
#include "mime/email.h"
#include "mime/html_texte.h"
#include "util/erreurs.h"
#include "util/journal.h"
#include "util/plateforme.h"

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
}

int intake_preparer_dossiers(const char *dossier_donnees)
{
    static const char *const SOUS[] = { "depot", "quarantaine", "traites", "journal" };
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
static char *chemin(const ContexteIntake *ctx, const char *sous, const char *nom)
{
    char *d = pf_joindre(ctx->dossier_donnees, sous);
    char *r = d ? pf_joindre(d, nom) : NULL;
    free(d);
    return r;
}

/* Date de réception à enregistrer :
 *   1. X-SupMail-Recu, posé par la macro (e->date_reception, jamais lu dans une copie importée) ;
 *   2. sinon le premier Received: lisible, le plus haut, posé par le serveur du destinataire :
 *      un historique importé garde ainsi sa vraie date d'arrivée ;
 *   3. sinon l'en-tête Date (date d'envoi) ;
 *   4. sinon maintenant.
 * Une date des étapes 2 et 3 dans le futur (horloge fausse, en-tête forgé) devient maintenant. */
static int64_t date_reception(const Email *e)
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
    r->date_reception = date_reception(e);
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
    Alerte alerte = { "intake", regle, gravite, detail };
    int code = stockage_enregistrer(ctx->stockage, &r, &alerte, 1, NULL);
    if (code != SM_OK && code != SM_ERR_DOUBLON) {
        journal_ecrire(J_ERREUR, "%s -> reessayer (%s)", nom, sm_code_texte(code));
        return RES_REESSAYER;
    }
    char *source = chemin(ctx, "depot", nom);
    char *dest = chemin(ctx, "quarantaine", nom);
    code = (source && dest) ? pf_renommer(source, dest) : SM_ERR_MEMOIRE;
    free(source);
    free(dest);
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
    ResultatTraitement resultat;
    int existe = 0;
    if (empreinte_calculer(e, empreinte) != SM_OK
        || stockage_existe(ctx->stockage, e->message_id, empreinte, &existe) != SM_OK) {
        journal_ecrire(J_ERREUR, "%s -> reessayer (base ou memoire)", nom);
        email_liberer(e);
        return RES_REESSAYER;
    }
    if (existe) {
        email_liberer(e);
        return retirer_doublon(ctx, nom);
    }

    /* 4. [Phase 2 : les couches de sécurité s'insèrent ici.] */

    /* 5. Enregistrement en une transaction, puis retrait du dépôt. */
    EnregistrementEmail r;
    memset(&r, 0, sizeof r);
    remplir_identite(&r, e);
    r.empreinte = empreinte;
    r.extrait = extrait_construire(e->arene, e, EXTRAIT_POINTS_MAX);
    r.statut = "recu";
    r.pieces = e->pieces;
    r.nb_pieces = e->nb_pieces;
    code = r.extrait ? stockage_enregistrer(ctx->stockage, &r, NULL, 0, NULL) : SM_ERR_MEMOIRE;
    if (code == SM_OK) {
        retirer_du_depot(ctx, nom, ctx->conserver);
        journal_ecrire(J_INFO, "%s -> enregistre", nom);
        resultat = RES_ENREGISTRE;
    } else if (code == SM_ERR_DOUBLON) {
        resultat = retirer_doublon(ctx, nom);
    } else {
        journal_ecrire(J_ERREUR, "%s -> reessayer (%s)", nom, sm_code_texte(code));
        resultat = RES_REESSAYER;
    }
    email_liberer(e);
    return resultat;
}
