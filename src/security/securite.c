/* securite.c — les couches de sécurité enchaînées (voir securite.h). */
#include "security/securite.h"
#include "mime/entetes.h"
#include "mime/mots_encodes.h"
#include "security/magic.h"
#include "security/masquage.h"
#include "util/erreurs.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define TYPE_MESSAGE "message/rfc822"

void securite_config_defaut(ConfigSecurite *c)
{
    if (c == NULL)
        return;
    memset(c, 0, sizeof *c);
    c->taille_email_max = SECURITE_TAILLE_EMAIL_MAX;
    c->porte.pj_max = PORTE_PJ_MAX_DEFAUT;
    c->porte.nb_pj_max = PORTE_NB_PJ_MAX_DEFAUT;
    BudgetZip b;
    zip_budget_init(&b);
    c->zip = b.seuils;
    c->debit_max = SECURITE_DEBIT_MAX;
    expediteur_config_defaut(&c->expediteur);
}

/* ---------- Listes de réglages ---------- */

static int blanc(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

/* Découpe valeur en lignes (voir securite_config_listes). */
static int lire_liste(Arene *a, const char *valeur, const char *const **liste, size_t *nb)
{
    const char **t = arene_alloc_tableau(a, SECURITE_LISTE_MAX, sizeof *t);
    if (t == NULL)
        return SM_ERR_MEMOIRE;
    size_t k = 0;
    const char *p = valeur;
    while (*p != '\0' && k < SECURITE_LISTE_MAX) {
        const char *fin = strchr(p, '\n');
        size_t lg = fin != NULL ? (size_t)(fin - p) : strlen(p);
        const char *debut = p;
        size_t n = lg;
        while (n > 0 && blanc(*debut)) {
            debut++;
            n--;
        }
        while (n > 0 && blanc(debut[n - 1]))
            n--;
        if (n > 0 && n <= SECURITE_ENTREE_MAX) {
            t[k] = arene_strndup(a, debut, n);
            if (t[k] == NULL)
                return SM_ERR_MEMOIRE;
            k++;
        }
        p += lg;
        if (*p == '\n')
            p++;
    }
    *liste = t;
    *nb = k;
    return SM_OK;
}

int securite_config_listes(ConfigSecurite *c, Arene *a, const char *domaines, const char *noms)
{
    if (c == NULL || a == NULL)
        return SM_ERR_ARGUMENT;
    int code = SM_OK;
    if (domaines != NULL)
        code = lire_liste(a, domaines, &c->expediteur.domaines_confiance, &c->expediteur.nb_domaines);
    if (code == SM_OK && noms != NULL)
        code = lire_liste(a, noms, &c->expediteur.noms_proteges, &c->expediteur.nb_noms);
    return code;
}

/* ---------- Verdicts ---------- */

/* Du plus sûr au plus grave (pieces.h). */
static int rang(Verdict v)
{
    switch (v) {
    case VERDICT_SUSPECT:         return 1;
    case VERDICT_NON_INSPECTABLE: return 2;
    case VERDICT_BLOQUE:          return 3;
    default:                      return 0;
    }
}

/* Copie « prefixe + texte » dans dst (taille octets) sans couper un caractère UTF-8. */
static void copier_raison(char *dst, size_t taille, const char *prefixe, const char *texte)
{
    if (taille == 0)
        return;
    char tmp[2 * sizeof ((VerdictPiece *)0)->raison];
    size_t lp = strlen(prefixe), lt = strlen(texte);
    if (lp > sizeof tmp - 1)
        lp = sizeof tmp - 1;
    if (lt > sizeof tmp - 1 - lp)
        lt = sizeof tmp - 1 - lp;
    memcpy(tmp, prefixe, lp);
    memmove(tmp + lp, texte, lt);   /* texte peut être dst lui-même : copie d'abord dans tmp */
    size_t n = lp + lt;
    if (n > taille - 1)
        n = taille - 1;
    memcpy(dst, tmp, n);
    dst[n] = '\0';
    if (lp + lt + 1 <= taille)
        return;
    /* Coupé : retirer un caractère multi-octet incomplet en fin. */
    size_t i = n;
    while (i > 0 && ((unsigned char)dst[i - 1] & 0xC0) == 0x80)
        i--;
    if (i > 0 && (unsigned char)dst[i - 1] >= 0xC0) {
        unsigned char tete = (unsigned char)dst[i - 1];
        size_t attendu = tete >= 0xF0 ? 4 : tete >= 0xE0 ? 3 : 2;
        if (n - (i - 1) < attendu)
            dst[i - 1] = '\0';
    }
}

/* v devient w s'il est plus grave (raison préfixée). */
static void aggraver(VerdictPiece *v, const VerdictPiece *w, const char *prefixe)
{
    if (rang(w->verdict) <= rang(v->verdict))
        return;
    v->verdict = w->verdict;
    copier_raison(v->raison, sizeof v->raison, prefixe, w->raison);
}

static int est_message(const PieceJointe *p)
{
    return p->type_declare != NULL && strcmp(p->type_declare, TYPE_MESSAGE) == 0;
}

/* Conteneurs des pièces, comme le fait l'extraction : mime.c place les pièces d'un message
 * transféré juste après lui, nommées « <son nom>/… ». Un nom forgé ne peut qu'ajouter un lien
 * (verdict plus grave, pièce de plus retirée de la copie) : c'est le sens sûr. */
static void calculer_conteneurs(const Email *e, size_t *conteneurs)
{
    const char *conteneur = NULL;
    size_t lg = 0, indice = 0;
    for (size_t k = 0; k < e->nb_pieces; k++) {
        const PieceJointe *p = &e->pieces[k];
        const char *nom = p->nom != NULL ? p->nom : "";
        int dedans = conteneur != NULL && strncmp(nom, conteneur, lg) == 0 && nom[lg] == '/';
        conteneurs[k] = dedans ? indice + 1 : 0;
        if (!dedans)
            conteneur = NULL;
        if (!dedans && est_message(p)) {
            conteneur = nom;
            lg = strlen(nom);
            indice = k;
        }
    }
}

/* ---------- Couche A : pièces jointes ---------- */

typedef struct {
    const ConfigSecurite *c;
    BudgetZip             budget;   /* partagé par toutes les pièces de l'e-mail */
    ListeAlertes         *alertes;
} PareFeu;

static int examiner_message(PareFeu *pf, const PieceJointe *p, int niveau, int annonce,
                            VerdictPiece *v);

/* Extensions que Windows ouvre comme un message (Outlook, le navigateur) ; un .msg est un
 * conteneur OLE2, examiné par pieces.c. */
static const char *const EXT_MESSAGES[] = { "eml", "mht", "mhtml" };

/* La pièce se présente-t-elle comme un message : type message/… (rfc822, global, news…) ou
 * extension .eml, .mht, .mhtml ? Un tel message illisible n'est jamais sain. */
static int annonce_message(const PieceJointe *p)
{
    if (p->type_declare != NULL && strncmp(p->type_declare, "message/", 8) == 0)
        return 1;
    if (p->nom == NULL)
        return 0;
    ExamenNom ex;
    pieces_examiner_nom(p->nom, strlen(p->nom), &ex);
    for (size_t i = 0; i < sizeof EXT_MESSAGES / sizeof EXT_MESSAGES[0]; i++)
        if (strcmp(ex.ext, EXT_MESSAGES[i]) == 0)
            return 1;
    return 0;
}

/* Le contenu de p commence-t-il par un bloc d'en-têtes, lu comme mime.c lit un message transféré
 * (entetes_analyser, un champ exigé) ? 1 oui, 0 non, -1 si la mémoire manque. Les en-têtes sont
 * lus dans une arène jetée aussitôt. */
static int entetes_lisibles(const PieceJointe *p)
{
    if (p->donnees == NULL || p->taille == 0)
        return 0;
    Arene *a = arene_creer(0);
    if (a == NULL)
        return -1;
    BlocEntetes h;
    size_t debut = 0;
    int code = entetes_analyser(a, (const char *)p->donnees, p->taille, 1, &h, &debut);
    arene_liberer(a);
    if (code == SM_ERR_MEMOIRE)
        return -1;
    return code == SM_OK;
}

/*
 * Analyse une pièce, puis, si c'est un message que mime.c n'a pas ouvert, ses propres pièces.
 * niveau : rang de messages où p serait lu (1 pour une pièce de l'e-mail). direct : p est une pièce
 * du message que mime.c vient d'analyser (l'e-mail, ou un message relu ici), pas d'un message que
 * celui-ci contient. mime.c ouvre alors p s'il est message/rfc822 et commence par un en-tête : ses
 * pièces suivent dans la même liste (« <nom>/… ») et p n'est pas relu ici (son budget ZIP ne compte
 * qu'une fois). Tout autre message est relu (revue) : un .eml joint en application/octet-stream (la
 * macro exporte une pièce de fichier avec le type de l'expéditeur), message/global, un message
 * rfc822 sans en-tête en tête, un message dans un message, ou une pièce dont le contenu est un
 * e-mail.
 */
static int analyser_piece(PareFeu *pf, const PieceJointe *p, int niveau, int direct, VerdictPiece *v)
{
    memset(v, 0, sizeof *v);
    int code = pieces_analyser_budget(p->nom, p->donnees, p->taille, &pf->budget, v, pf->alertes);
    if (code == SM_ERR_ARGUMENT) {
        /* Pièce sans octets annoncés : on échoue fermé. */
        v->type_reel = magic_type_reel(NULL, 0);
        v->verdict = VERDICT_BLOQUE;
        snprintf(v->raison, sizeof v->raison, "pi\xC3\xA8" "ce illisible");
        return SM_OK;
    }
    if (code != SM_OK)
        return code;
    int annonce = annonce_message(p);
    if (!annonce || (direct && est_message(p))) {
        int lisible = entetes_lisibles(p);
        if (lisible < 0)
            return SM_ERR_MEMOIRE;
        if (!lisible && !annonce)
            return SM_OK;              /* pièce ordinaire */
        if (lisible && annonce)
            return SM_OK;              /* ouvert par mime.c : ses pièces sont dans la liste */
    }
    return examiner_message(pf, p, niveau, annonce, v);
}

/* Relit le message p (rang niveau) et analyse ses pièces : le verdict le plus grave remonte à v.
 * annonce : p se présente comme un message (annonce_message), et ce qu'on ne sait pas y lire n'est
 * pas sain. Sinon p n'est relu que parce que son contenu commence par des en-têtes : Windows ne
 * l'ouvre pas comme un message, et seul un e-mail lu en entier y est examiné. */
static int examiner_message(PareFeu *pf, const PieceJointe *p, int niveau, int annonce,
                            VerdictPiece *v)
{
    VerdictPiece w;
    memset(&w, 0, sizeof w);
    if (niveau > SECURITE_NIVEAUX_MESSAGES) {
        if (!annonce)
            return SM_OK;
        if (alertes_ajouter(pf->alertes, "pj", "message_trop_imbrique", GRAV_HAUTE,
                            "message transf\xC3\xA9r\xC3\xA9 au-del\xC3\xA0 de %d niveaux, non ouvert",
                            SECURITE_NIVEAUX_MESSAGES) != SM_OK)
            return SM_ERR_MEMOIRE;
        w.verdict = VERDICT_BLOQUE;
        snprintf(w.raison, sizeof w.raison, "au-del\xC3\xA0 de %d niveaux de messages",
                 SECURITE_NIVEAUX_MESSAGES);
        aggraver(v, &w, "message transf\xC3\xA9r\xC3\xA9 : ");
        return SM_OK;
    }
    if (p->donnees == NULL || p->taille == 0)
        return SM_OK;
    Email *m = NULL;
    int code = mime_analyser(p->donnees, p->taille, &m);
    if (code == SM_ERR_MEMOIRE)
        return code;
    if (code != SM_OK && !annonce) {
        email_liberer(m);
        return SM_OK;                  /* pas un e-mail lisible : analysé comme une pièce opaque */
    }
    if (code == SM_ERR_FORMAT) {
        /* Message sans en-tête en tête : Outlook peut l'ouvrir, ses pièces n'ont pas été vues. On
         * échoue fermé, comme la couche d'extraction (qui ne montre pas son texte). */
        if (alertes_ajouter(pf->alertes, "pj", "non_inspectable", GRAV_MOYENNE,
                            "message joint illisible (pas d'en-t\xC3\xAAte en t\xC3\xAAte), "
                            "pi\xC3\xA8" "ces non inspect\xC3\xA9" "es") != SM_OK)
            return SM_ERR_MEMOIRE;
        w.verdict = VERDICT_NON_INSPECTABLE;
        snprintf(w.raison, sizeof w.raison,
                 "message illisible, pi\xC3\xA8" "ces non inspect\xC3\xA9" "es");
        aggraver(v, &w, "message transf\xC3\xA9r\xC3\xA9 : ");
        return SM_OK;
    }
    if (code != SM_OK) {
        email_liberer(m);
        if (alertes_ajouter(pf->alertes, "pj", "message_illisible", GRAV_HAUTE,
                            "message transf\xC3\xA9r\xC3\xA9 au-del\xC3\xA0 des limites de l'analyse "
                            "MIME (%s)", sm_code_texte(code)) != SM_OK)
            return SM_ERR_MEMOIRE;
        w.verdict = VERDICT_BLOQUE;
        snprintf(w.raison, sizeof w.raison, "au-del\xC3\xA0 des limites de l'analyse MIME");
        aggraver(v, &w, "message transf\xC3\xA9r\xC3\xA9 : ");
        return SM_OK;
    }
    /* Ses pièces : directes (rang niveau + 1), ou d'un message qu'il contient et que mime.c a ouvert
     * (elles suivent ce message, « <nom>/… », rang niveau + 2). */
    const char *conteneur = NULL;
    size_t lg = 0;
    for (size_t k = 0; code == SM_OK && k < m->nb_pieces; k++) {
        const PieceJointe *q = &m->pieces[k];
        const char *nom = q->nom != NULL ? q->nom : "";
        int dedans = conteneur != NULL && strncmp(nom, conteneur, lg) == 0 && nom[lg] == '/';
        if (!dedans)
            conteneur = NULL;
        if (!dedans && est_message(q)) {
            conteneur = nom;
            lg = strlen(nom);
        }
        code = analyser_piece(pf, q, dedans ? niveau + 2 : niveau + 1, !dedans, &w);
        if (code == SM_OK)
            aggraver(v, &w, "message transf\xC3\xA9r\xC3\xA9 : ");
    }
    email_liberer(m);
    return code;
}

/* Pièce plus grosse que la limite de la porte : bloquée sans être lue (porte_verifier a donné
 * l'alerte pj_trop_grosse). */
static void bloquer_trop_grosse(const PieceJointe *p, uint64_t max, VerdictPiece *v)
{
    memset(v, 0, sizeof *v);
    v->type_reel = magic_type_reel(p->donnees, p->taille);
    v->verdict = VERDICT_BLOQUE;
    snprintf(v->raison, sizeof v->raison, "pi\xC3\xA8" "ce de %llu octets (maximum %llu)",
             (unsigned long long)p->taille, (unsigned long long)max);
}

static int couche_pieces(Arene *a, const Email *e, const ConfigSecurite *c, RapportSecurite *r)
{
    if (e->nb_pieces == 0 || e->pieces == NULL)
        return SM_OK;
    r->verdicts = arene_alloc_tableau(a, e->nb_pieces, sizeof *r->verdicts);
    r->conteneurs = arene_alloc_tableau(a, e->nb_pieces, sizeof *r->conteneurs);
    if (r->verdicts == NULL || r->conteneurs == NULL)
        return SM_ERR_MEMOIRE;
    calculer_conteneurs(e, r->conteneurs);
    PareFeu pf;
    pf.c = c;
    zip_budget_init(&pf.budget);
    pf.budget.seuils = c->zip;
    pf.alertes = &r->alertes;
    for (size_t k = 0; k < e->nb_pieces; k++) {
        const PieceJointe *p = &e->pieces[k];
        if ((uint64_t)p->taille > c->porte.pj_max) {
            bloquer_trop_grosse(p, c->porte.pj_max, &r->verdicts[k]);
            continue;
        }
        /* Pièce de l'e-mail (rang 1) ou d'un message transféré que mime.c a ouvert (rang 2). */
        int dans_message = r->conteneurs[k] != 0;
        int code = analyser_piece(&pf, p, dans_message ? 2 : 1, !dans_message, &r->verdicts[k]);
        if (code != SM_OK)
            return code;
    }
    /* Le verdict d'une pièce remonte au message transféré qui la contient. */
    for (size_t k = 0; k < e->nb_pieces; k++)
        if (r->conteneurs[k] != 0)
            aggraver(&r->verdicts[r->conteneurs[k] - 1], &r->verdicts[k],
                     "message transf\xC3\xA9r\xC3\xA9 : ");
    return SM_OK;
}

/* ---------- Couche D : pièces non exportées par la macro ---------- */

static int egal_insensible(const char *a, const char *b)
{
    for (; *a != '\0' && *b != '\0'; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
    return *a == *b;
}

/* « <nom encodé>; raison=<r> » (SupMailCapture.bas, NoterIgnoree). */
static int lire_ignoree(Arene *a, const char *valeur, PieceIgnoree *pi)
{
    const char *pv = strrchr(valeur, ';');
    size_t lg = pv != NULL ? (size_t)(pv - valeur) : strlen(valeur);
    while (lg > 0 && (valeur[lg - 1] == ' ' || valeur[lg - 1] == '\t'))
        lg--;
    pi->raison = "inconnue";
    if (pv != NULL) {
        const char *r = pv + 1;
        while (*r == ' ' || *r == '\t')
            r++;
        static const char *const RAISONS[] = { "taille", "type", "erreur" };
        if (strncmp(r, "raison=", 7) == 0)
            for (size_t i = 0; i < sizeof RAISONS / sizeof RAISONS[0]; i++)
                if (strcmp(r + 7, RAISONS[i]) == 0)
                    pi->raison = RAISONS[i];
    }
    char *brut = arene_strndup(a, valeur, lg);
    pi->nom = brut != NULL ? mots_encodes_decoder(a, brut, NULL) : NULL;
    return pi->nom != NULL ? SM_OK : SM_ERR_MEMOIRE;
}

static int couche_ignorees(Arene *a, const Email *e, RapportSecurite *r)
{
    if (e->importe)
        return SM_OK;                  /* en-têtes X-SupMail-* d'une copie importée : forgés */
    size_t nb = 0, par_raison[4] = { 0, 0, 0, 0 };
    for (size_t i = 0; i < e->entetes.nb; i++)
        if (egal_insensible(e->entetes.liste[i].nom, "X-SupMail-PJ-Ignoree"))
            nb++;
    if (nb == 0)
        return SM_OK;
    size_t gardees = nb < SECURITE_IGNOREES_MAX ? nb : SECURITE_IGNOREES_MAX;
    r->ignorees = arene_alloc_tableau(a, gardees, sizeof *r->ignorees);
    if (r->ignorees == NULL)
        return SM_ERR_MEMOIRE;
    for (size_t i = 0; i < e->entetes.nb; i++) {
        if (!egal_insensible(e->entetes.liste[i].nom, "X-SupMail-PJ-Ignoree"))
            continue;
        PieceIgnoree pi;
        if (lire_ignoree(a, e->entetes.liste[i].valeur, &pi) != SM_OK)
            return SM_ERR_MEMOIRE;
        par_raison[strcmp(pi.raison, "taille") == 0 ? 0 : strcmp(pi.raison, "type") == 0 ? 1
                   : strcmp(pi.raison, "erreur") == 0 ? 2 : 3]++;
        if (r->nb_ignorees < gardees)
            r->ignorees[r->nb_ignorees++] = pi;
    }
    return alertes_ajouter(&r->alertes, "porte", "pj_non_analysee", GRAV_MOYENNE,
                           "%zu pi\xC3\xA8" "ce(s) jointe(s) non export\xC3\xA9" "e(s) par la macro, "
                           "rest\xC3\xA9" "e(s) dans Outlook sans analyse (taille : %zu, type : %zu, "
                           "erreur : %zu, autre : %zu)",
                           nb, par_raison[0], par_raison[1], par_raison[2], par_raison[3]);
}

/* ---------- Couches B et 7.5 : extraction puis masquage ---------- */

static int couche_extraction(Arene *a, const Email *e, RapportSecurite *r)
{
    int code = extraction_nettoyer(a, e, &r->texte, &r->alertes);
    if (code != SM_OK)
        return code;
    r->couches |= SECURITE_EXTRACTION;
    Masquage *m = masquage_creer(a);
    if (m == NULL)
        return SM_ERR_MEMOIRE;
    /* Numérotation partagée : objet, noms de pièces, puis corps. */
    r->objet_masque = masquage_appliquer(m, r->texte.objet);
    if (r->objet_masque == NULL)
        return SM_ERR_MEMOIRE;
    if (r->texte.nb_pieces > 0 && r->texte.noms_pieces != NULL) {
        r->noms_masques = arene_alloc_tableau(a, r->texte.nb_pieces, sizeof *r->noms_masques);
        if (r->noms_masques == NULL)
            return SM_ERR_MEMOIRE;
        for (size_t k = 0; k < r->texte.nb_pieces; k++) {
            r->noms_masques[k] = masquage_appliquer(m, r->texte.noms_pieces[k]);
            if (r->noms_masques[k] == NULL)
                return SM_ERR_MEMOIRE;
        }
    }
    r->extrait = masquage_extrait(m, r->texte.texte, SECURITE_EXTRAIT_POINTS);
    if (r->extrait == NULL || masquage_signaler(m, &r->alertes) != SM_OK)
        return SM_ERR_MEMOIRE;
    r->couches |= SECURITE_MASQUAGE;
    return SM_OK;
}

/* ---------- Décision ---------- */

static void decider(RapportSecurite *r)
{
    r->gravite = alertes_max(&r->alertes);
    r->statut = r->gravite >= GRAV_HAUTE ? "quarantaine" : r->gravite == GRAV_MOYENNE ? "a_verifier"
                                                                                      : "recu";
    r->suspect = r->texte.suspect ? 1 : 0;
    for (size_t i = 0; i < r->alertes.nb; i++) {
        const AlerteSecu *al = &r->alertes.liste[i];
        if (al->gravite >= GRAV_MOYENNE
            && (strcmp(al->couche, "pj") == 0 || strcmp(al->couche, "expediteur") == 0))
            r->suspect = 1;
    }
}

int securite_analyser(Arene *a, const Email *e, const ConfigSecurite *c, RapportSecurite *r)
{
    if (r == NULL)
        return SM_ERR_ARGUMENT;
    memset(r, 0, sizeof *r);
    alertes_init(&r->alertes);
    r->statut = "recu";
    if (a == NULL || e == NULL)
        return SM_ERR_ARGUMENT;
    ConfigSecurite defaut;
    if (c == NULL) {
        securite_config_defaut(&defaut);
        c = &defaut;
    }

    /* D. Porte (§7.1). */
    int code = porte_verifier(e, &c->porte, &r->alertes);
    if (code == SM_OK)
        code = couche_ignorees(a, e, r);
    if (code != SM_OK)
        return code;
    r->couches |= SECURITE_PORTE;

    /* A. Pièces jointes (§7.2). */
    code = couche_pieces(a, e, c, r);
    if (code != SM_OK)
        return code;
    r->couches |= SECURITE_PJ;

    /* C. Expéditeur (§7.4). */
    code = expediteur_verifier(e, &c->expediteur, &r->expediteur, &r->alertes);
    if (code != SM_OK)
        return code;
    r->couches |= SECURITE_EXPEDITEUR;

    /* B. Extraction (§7.3) et masquage (§7.5). */
    code = couche_extraction(a, e, r);
    if (code != SM_OK)
        return code;

    decider(r);
    return SM_OK;
}

void securite_liberer(RapportSecurite *r)
{
    if (r != NULL)
        alertes_liberer(&r->alertes);
}
