/* test_surveillance.c — passes sur le dépôt, reprise progressive, surveillance, import. */
#include "mini_test.h"
#include "outils_test.h"
#include "intake/surveillance.h"
#include "intake/traitement.h"
#include "mime/avertissements.h"
#include "security/securite.h"
#include "storage/stockage.h"
#include "util/arene.h"
#include "util/erreurs.h"
#include "util/journal.h"
#include "util/plateforme.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sqlite3.h"

typedef struct {
    char          *dossier;
    char          *depot;
    char          *bd;
    Stockage      *stockage;
    ContexteIntake ctx;
    EtatPasses    *etat;
} Banc;

static void banc_ouvrir(Banc *b, const char *nom)
{
    journal_silencieux(1);
    b->dossier = mt_dossier_temp(nom);
    VERIFIER_EGAL_ENTIER(intake_preparer_dossiers(b->dossier), SM_OK);
    b->depot = pf_joindre(b->dossier, "depot");
    b->bd = pf_joindre(b->dossier, "supmail.db");
    b->stockage = NULL;
    VERIFIER_EGAL_ENTIER(stockage_ouvrir(&b->stockage, b->bd), SM_OK);
    intake_contexte_defaut(&b->ctx, b->dossier, b->stockage);
    b->ctx.age_min_s = 0;
    b->etat = intake_etat_creer();
    VERIFIER(b->etat != NULL);
}

static void banc_fermer(Banc *b)
{
    intake_etat_liberer(b->etat);
    stockage_fermer(b->stockage);
    free(b->bd);
    free(b->depot);
    free(b->dossier);
}

/* Écrit une copie neuve de la fixture dans dossier/nom (date de modification = maintenant). */
static void deposer_frais(const char *dossier, const char *fixture, const char *nom)
{
    char *src = mt_chemin_fixture(fixture);
    unsigned char *o = NULL;
    size_t n = 0;
    VERIFIER_EGAL_ENTIER(pf_lire_fichier(src, 1 << 20, &o, &n), SM_OK);
    char *dst = pf_joindre(dossier, nom);
    VERIFIER_EGAL_ENTIER(pf_ecrire_fichier(dst, o, n), SM_OK);
    free(dst);
    free(o);
    free(src);
}

static size_t compter_dans(const char *dossier, const char *suffixe)
{
    ListeFichiers l;
    pf_lister(dossier, suffixe, &l);
    size_t n = l.nb;
    pf_liste_liberer(&l);
    return n;
}

static size_t lignes(Banc *b)
{
    Arene *a = arene_creer(0);
    ResumeEmail *r;
    size_t nb = 0;
    stockage_lister(b->stockage, 1000, a, &r, &nb);
    arene_liberer(a);
    return nb;
}

/* Fiche du dernier e-mail enregistré (dans l'arène a), NULL s'il n'y en a pas. */
static FicheEmail *dernier(Banc *b, Arene *a)
{
    ResumeEmail *r = NULL;
    size_t nb = 0;
    stockage_lister(b->stockage, 1, a, &r, &nb);
    FicheEmail *f = NULL;
    if (nb == 1)
        stockage_obtenir(b->stockage, r[0].id, a, &f);
    return f;
}

static void test_passe_traite_tout(void)
{
    Banc b;
    banc_ouvrir(&b, "passe_tout");
    deposer_frais(b.depot, "01-texte-simple.eml", "a.eml");
    deposer_frais(b.depot, "04-pieces-jointes.eml", "b.eml");
    deposer_frais(b.depot, "07-capture-macro-mail.eml", "c.eml");
    deposer_frais(b.depot, "13-pas-d-entetes.eml", "d.eml");
    StatsPasse s;
    VERIFIER_EGAL_ENTIER(intake_passe(&b.ctx, b.etat, &s), SM_OK);
    VERIFIER_EGAL_ENTIER(s.enregistres, 3);
    VERIFIER_EGAL_ENTIER(s.quarantaines, 1);
    VERIFIER_EGAL_ENTIER(s.doublons, 0);
    VERIFIER_EGAL_ENTIER(s.reessais, 0);
    VERIFIER_EGAL_ENTIER(compter_dans(b.depot, ".eml"), 0);
    banc_fermer(&b);
}

/* Revue n°2 : un .eml déposé à la main peut être encore en cours de copie. */
static void test_passe_fichier_recent_ignore(void)
{
    Banc b;
    banc_ouvrir(&b, "passe_recent");
    b.ctx.age_min_s = 3600;
    deposer_frais(b.depot, "01-texte-simple.eml", "a.eml");
    StatsPasse s;
    intake_passe(&b.ctx, b.etat, &s);
    VERIFIER_EGAL_ENTIER(s.recents_ignores, 1);
    VERIFIER_EGAL_ENTIER(s.enregistres, 0);
    VERIFIER_EGAL_ENTIER(compter_dans(b.depot, ".eml"), 1);
    VERIFIER_EGAL_ENTIER(lignes(&b), 0);
    b.ctx.age_min_s = 0;
    intake_passe(&b.ctx, b.etat, &s);
    VERIFIER_EGAL_ENTIER(s.enregistres, 1);
    banc_fermer(&b);
}

static void test_passe_tmp_ignore(void)
{
    Banc b;
    banc_ouvrir(&b, "passe_tmp");
    deposer_frais(b.depot, "01-texte-simple.eml", "x.eml.tmp");
    StatsPasse s;
    intake_passe(&b.ctx, b.etat, &s);
    intake_passe(&b.ctx, b.etat, &s);
    VERIFIER_EGAL_ENTIER(s.enregistres, 0);
    VERIFIER_EGAL_ENTIER(compter_dans(b.depot, ".tmp"), 1);
    VERIFIER_EGAL_ENTIER(lignes(&b), 0);
    banc_fermer(&b);
}

/* Réglage dossier_depot (phase 5) : la passe lit le dépôt réglé ; les fichiers en partent vers
 * quarantaine/ et traites/ du dossier de données. */
static void test_passe_depot_regle(void)
{
    Banc b;
    banc_ouvrir(&b, "passe_depot_regle");
    char *autre = mt_dossier_temp("passe_depot_regle_autre");
    char *depot = pf_joindre(autre, "d\xC3\xA9p\xC3\xB4t Outlook");
    VERIFIER_EGAL_ENTIER(intake_verifier_depot(b.dossier, depot), SM_OK);   /* le crée */
    VERIFIER(pf_existe(depot));
    VERIFIER_EGAL_ENTIER(compter_dans(depot, ""), 0);                        /* sonde retirée */
    b.ctx.dossier_depot = depot;
    b.ctx.conserver = 1;
    char *chemin = intake_chemin_depot(&b.ctx);
    VERIFIER(chemin != NULL && strcmp(chemin, depot) == 0);
    free(chemin);
    deposer_frais(depot, "01-texte-simple.eml", "a.eml");
    deposer_frais(depot, "13-pas-d-entetes.eml", "q.eml");
    deposer_frais(b.depot, "04-pieces-jointes.eml", "ignore.eml");   /* l'ancien dépôt n'est plus lu */
    StatsPasse s;
    VERIFIER_EGAL_ENTIER(intake_passe(&b.ctx, b.etat, &s), SM_OK);
    VERIFIER_EGAL_ENTIER(s.enregistres, 1);
    VERIFIER_EGAL_ENTIER(s.quarantaines, 1);
    VERIFIER_EGAL_ENTIER(compter_dans(depot, ".eml"), 0);
    VERIFIER_EGAL_ENTIER(compter_dans(b.depot, ".eml"), 1);
    char *traites = pf_joindre(b.dossier, "traites");
    char *quarantaine = pf_joindre(b.dossier, "quarantaine");
    VERIFIER_EGAL_ENTIER(compter_dans(traites, ".eml"), 1);
    VERIFIER_EGAL_ENTIER(compter_dans(quarantaine, ".eml"), 1);
    free(quarantaine);
    free(traites);

    /* Un dépôt qui ne peut pas être un dossier (un fichier porte déjà ce nom) est refusé. */
    char *fichier = pf_joindre(autre, "fichier");
    VERIFIER_EGAL_ENTIER(pf_ecrire_fichier(fichier, "x", 1), SM_OK);
    VERIFIER(intake_verifier_depot(b.dossier, fichier) != SM_OK);
    VERIFIER(intake_verifier_depot(b.dossier, NULL) == SM_ERR_ARGUMENT);
    free(fichier);
    free(depot);
    free(autre);
    banc_fermer(&b);
}

/* Revue p5-serveur : un dossier_depot qui est le dossier de données, ou traites/, quarantaine/,
 * journal/, tmp/ (copies de travail de la macro) ou l'un de leurs sous-dossiers, est refusé (sinon chaque copie gardée serait relue,
 * prise pour un doublon et supprimée) ; aucun fichier de traites/ n'est touché, rien n'est créé. */
static void test_depot_dossier_supmail_refuse(void)
{
    Banc b;
    banc_ouvrir(&b, "depot_supmail_refuse");
    char *traites = pf_joindre(b.dossier, "traites");
    deposer_frais(traites, "01-texte-simple.eml", "a.eml");
    static const char *const INTERDITS[] = { "", ".", "traites", "quarantaine", "journal", "tmp", "traites/sous",
                                             "journal/a/b", "depot/../traites",
#if defined(_WIN32)
                                             "TRAITES", "Quarantaine\\x",   /* casse ignorée par Windows */
#endif
    };
    for (size_t i = 0; i < sizeof INTERDITS / sizeof INTERDITS[0]; i++) {
        char *d = pf_joindre(b.dossier, INTERDITS[i]);
        if (intake_verifier_depot(b.dossier, d) != SM_ERR_ARGUMENT)
            printf("  d\xC3\xA9p\xC3\xB4t accept\xC3\xA9 : %s\n", INTERDITS[i]);
        VERIFIER_EGAL_ENTIER(intake_verifier_depot(b.dossier, d), SM_ERR_ARGUMENT);
        free(d);
    }
    char *sous = pf_joindre(traites, "sous");
    VERIFIER(!pf_existe(sous));
    VERIFIER_EGAL_ENTIER(compter_dans(traites, ""), 1);   /* a.eml seul : témoins retirés */
    VERIFIER_EGAL_ENTIER(compter_dans(b.dossier, ".tmp"), 0);
    /* Le dépôt par défaut et un voisin dans le dossier de données restent permis. */
    VERIFIER_EGAL_ENTIER(intake_verifier_depot(b.dossier, b.depot), SM_OK);
    char *voisin = pf_joindre(b.dossier, "depot outlook");
    VERIFIER_EGAL_ENTIER(intake_verifier_depot(b.dossier, voisin), SM_OK);
    char *traites_bis = pf_joindre(b.dossier, "traites bis");
    VERIFIER_EGAL_ENTIER(intake_verifier_depot(b.dossier, traites_bis), SM_OK);
    VERIFIER_EGAL_ENTIER(compter_dans(traites, ""), 1);
    free(traites_bis);
    free(voisin);
    free(sous);
    free(traites);
    banc_fermer(&b);
}

static void test_passe_reessai_progressif(void)
{
    Banc b;
    banc_ouvrir(&b, "passe_reessai");
    stockage_definir_delai_attente(b.stockage, 20);
    deposer_frais(b.depot, "01-texte-simple.eml", "a.eml");
    sqlite3 *autre = mt_bd_verrouiller(b.bd);
    VERIFIER(autre != NULL);
    char tentatives[9] = "";
    for (int p = 1; p <= 8; p++) {
        StatsPasse s;
        intake_passe(&b.ctx, b.etat, &s);
        tentatives[p - 1] = s.reessais == 1 ? 'T' : s.en_attente == 1 ? '.' : '?';
    }
    VERIFIER_EGAL_TEXTE(tentatives, "TT.T...T");
    mt_bd_liberer(autre);
    VERIFIER_EGAL_ENTIER(compter_dans(b.depot, ".eml"), 1);   /* jamais supprimé */
    banc_fermer(&b);
}

static void test_nom_neuf(void)
{
    char nom[32];
    intake_nom_neuf(1795093500, 0xabcd, nom);
    VERIFIER_EGAL_TEXTE(nom, "20261119-130500-0000abcd.eml");
}

static void test_import_sources_intactes(void)
{
    Banc b;
    banc_ouvrir(&b, "import");
    size_t attendus = compter_dans("tests/fixtures", ".eml");
    size_t nb = 0;
    VERIFIER_EGAL_ENTIER(intake_importer(b.dossier, "tests/fixtures", &nb, NULL, NULL), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, attendus);
    VERIFIER_EGAL_ENTIER(compter_dans(b.depot, ".eml"), attendus);
    VERIFIER_EGAL_ENTIER(compter_dans(b.depot, ".tmp"), 0);
    /* Les fichiers source n'ont pas bougé : la suite de fixtures les relit telles quelles. */
    VERIFIER_EGAL_ENTIER(compter_dans("tests/fixtures", ".eml"), attendus);
    int code;
    Email *e = mt_charger_fixture("04-pieces-jointes.eml", &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    email_liberer(e);
    VERIFIER_EGAL_ENTIER(intake_importer(b.dossier, "tests/dossier-absent", &nb, NULL, NULL), SM_ERR_INTROUVABLE);
    banc_fermer(&b);
}

/* Revue n°3 : import depuis un dossier au nom accentué. */
static void test_import_dossier_accentue(void)
{
    Banc b;
    banc_ouvrir(&b, "import_accents");
    char *base = mt_dossier_temp("source");
    char *t = pf_joindre(base, "T\xC3\xA9l\xC3\xA9" "chargements");
    char *ete = pf_joindre(t, "\xC3\xA9t\xC3\xA9 2026");
    VERIFIER_EGAL_ENTIER(pf_creer_dossiers(ete), SM_OK);
    deposer_frais(ete, "01-texte-simple.eml", "\xC3\x89preuve.eml");
    size_t nb = 0;
    ListeFichiers crees;
    VERIFIER_EGAL_ENTIER(intake_importer(b.dossier, ete, &nb, NULL, &crees), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 1);

    /* Revue : la copie contient bien les octets du fichier accentué (après la marque d'import),
     * pas seulement « un fichier », et elle est enregistrée. */
    VERIFIER_EGAL_ENTIER(crees.nb, 1);
    if (crees.nb == 1) {
        char *f01 = mt_chemin_fixture("01-texte-simple.eml");
        char *copie = pf_joindre(b.depot, crees.noms[0]);
        unsigned char *attendu = NULL, *obtenu = NULL;
        size_t na = 0, no = 0;
        VERIFIER_EGAL_ENTIER(pf_lire_fichier(f01, 1 << 20, &attendu, &na), SM_OK);
        VERIFIER_EGAL_ENTIER(pf_lire_fichier(copie, 1 << 20, &obtenu, &no), SM_OK);
        size_t lm = sizeof MIME_MARQUE_IMPORT - 1;
        VERIFIER_EGAL_ENTIER(no, lm + na);
        if (obtenu != NULL && attendu != NULL && no == lm + na) {
            VERIFIER_EGAL_OCTETS(obtenu, lm, MIME_MARQUE_IMPORT, lm);
            VERIFIER_EGAL_OCTETS(obtenu + lm, na, attendu, na);
        }
        free(obtenu);
        free(attendu);
        free(copie);
        free(f01);
    }
    StatsPasse s;
    VERIFIER_EGAL_ENTIER(intake_passe(&b.ctx, b.etat, &s), SM_OK);
    VERIFIER_EGAL_ENTIER(s.enregistres, 1);
    Arene *a = arene_creer(0);
    FicheEmail *f = dernier(&b, a);
    VERIFIER(f != NULL && strcmp(f->objet, "Changement de salle") == 0 && strcmp(f->message_id, "f01@supcom.tn") == 0);
    arene_liberer(a);
    pf_liste_liberer(&crees);
    free(ete);
    free(t);
    free(base);
    banc_fermer(&b);
}

/* Revue : une demande d'arrêt (Ctrl+C) est vue entre deux fichiers d'une même passe, pas seulement
 * entre deux passes : un gros import ne fait pas attendre l'utilisateur jusqu'au bout. */
static void test_passe_arret_entre_fichiers(void)
{
    Banc b;
    banc_ouvrir(&b, "passe_arret");
    deposer_frais(b.depot, "01-texte-simple.eml", "a.eml");
    deposer_frais(b.depot, "04-pieces-jointes.eml", "b.eml");
    deposer_frais(b.depot, "07-capture-macro-mail.eml", "c.eml");
    volatile sig_atomic_t arret = 1;
    b.ctx.arret = &arret;
    StatsPasse s;
    VERIFIER_EGAL_ENTIER(intake_passe(&b.ctx, b.etat, &s), SM_OK);
    VERIFIER_EGAL_ENTIER(s.enregistres + s.quarantaines + s.doublons + s.reessais, 0);
    VERIFIER_EGAL_ENTIER(compter_dans(b.depot, ".eml"), 3);
    arret = 0;
    VERIFIER_EGAL_ENTIER(intake_passe(&b.ctx, b.etat, &s), SM_OK);
    VERIFIER_EGAL_ENTIER(s.enregistres, 3);
    VERIFIER_EGAL_ENTIER(compter_dans(b.depot, ".eml"), 0);
    banc_fermer(&b);
}

/* Revue : « importer » ne doit pas laisser un fichier venu d'ailleurs se faire passer pour une
 * capture de la macro (X-SupMail-Entetes: synthetiques ferait lire « pas d'info SPF/DKIM » à la
 * phase 2, X-SupMail-Recu fixerait la date de réception). La fixture 09 importée : ses en-têtes
 * X-SupMail-* sont ignorés et signalés. */
static void test_import_x_supmail_ignores(void)
{
    Banc b;
    banc_ouvrir(&b, "import_x_supmail");
    char *source = mt_dossier_temp("source_x_supmail");
    deposer_frais(source, "09-capture-macro-synthetique.eml", "forge.eml");
    size_t nb = 0;
    ListeFichiers crees;
    VERIFIER_EGAL_ENTIER(intake_importer(b.dossier, source, &nb, NULL, &crees), SM_OK);
    VERIFIER_EGAL_ENTIER(nb, 1);
    StatsPasse s;
    VERIFIER_EGAL_ENTIER(intake_passe(&b.ctx, b.etat, &s), SM_OK);
    VERIFIER_EGAL_ENTIER(s.enregistres, 1);
    Arene *a = arene_creer(0);
    FicheEmail *f = dernier(&b, a);
    VERIFIER(f != NULL);
    if (f != NULL) {
        VERIFIER_EGAL_ENTIER(f->avertissements, AV_X_SUPMAIL_IGNORES);
        /* Ni X-SupMail-Recu (13:05:30, ignoré) ni Received: dans la fixture : c'est la Date. */
        VERIFIER_EGAL_ENTIER(f->date_reception, 1795093500);
    }
    arene_liberer(a);
    pf_liste_liberer(&crees);
    free(source);
    banc_fermer(&b);
}

/* Revue : une copie qui échoue (fichier verrouillé par un autre programme) n'arrête pas l'import ;
 * les échecs sont comptés. Le verrouillage n'existe que sous Windows. */
static void test_import_continue_apres_echec(void)
{
#if defined(_WIN32)
    Banc b;
    banc_ouvrir(&b, "import_echec");
    char *source = mt_dossier_temp("source_echec");
    deposer_frais(source, "01-texte-simple.eml", "a.eml");
    deposer_frais(source, "04-pieces-jointes.eml", "b.eml");
    deposer_frais(source, "07-capture-macro-mail.eml", "c.eml");
    char *b_eml = pf_joindre(source, "b.eml");
    void *bloc = mt_bloquer_lecture(b_eml);
    VERIFIER(bloc != NULL);
    size_t nb = 0, echecs = 0;
    VERIFIER_EGAL_ENTIER(intake_importer(b.dossier, source, &nb, &echecs, NULL), SM_OK);
    mt_debloquer(bloc);
    VERIFIER_EGAL_ENTIER(nb, 2);
    VERIFIER_EGAL_ENTIER(echecs, 1);
    VERIFIER_EGAL_ENTIER(compter_dans(b.depot, ".eml"), 2);
    VERIFIER_EGAL_ENTIER(compter_dans(b.depot, ".tmp"), 0);
    free(b_eml);
    free(source);
    banc_fermer(&b);
#endif
}

static void test_surveiller_arret(void)
{
    Banc b;
    banc_ouvrir(&b, "surveiller");
    deposer_frais(b.depot, "01-texte-simple.eml", "a.eml");
    volatile sig_atomic_t arret = 1;
    VERIFIER_EGAL_ENTIER(intake_surveiller(&b.ctx, &arret), SM_OK);
    banc_fermer(&b);
}

/* L'attente entre deux passes passe par le rappel (le serveur web y tourne) : tranches de 100 ms,
 * dix par seconde ; un fichier déposé pendant l'attente est traité à la passe suivante ; l'arrêt
 * posé pendant l'attente est vu tout de suite. */
typedef struct {
    Banc                  *b;
    volatile sig_atomic_t *arret;
    int                    appels, mauvais_ms;
} Attente;

static void attendre_test(void *contexte, int ms)
{
    Attente *at = contexte;
    at->appels++;
    if (ms != 100)
        at->mauvais_ms++;
    if (at->appels == 3)
        deposer_frais(at->b->depot, "04-pieces-jointes.eml", "b.eml");
    if (at->appels == 25)
        *at->arret = 1;
}

static void test_surveiller_avec_attente(void)
{
    Banc b;
    banc_ouvrir(&b, "surveiller_attente");
    deposer_frais(b.depot, "01-texte-simple.eml", "a.eml");
    volatile sig_atomic_t arret = 0;
    Attente at = { &b, &arret, 0, 0 };
    VERIFIER_EGAL_ENTIER(intake_surveiller_avec(&b.ctx, &arret, attendre_test, &at), SM_OK);
    VERIFIER_EGAL_ENTIER(at.appels, 25);
    VERIFIER_EGAL_ENTIER(at.mauvais_ms, 0);
    VERIFIER_EGAL_ENTIER(lignes(&b), 2);
    VERIFIER_EGAL_ENTIER(compter_dans(b.depot, ".eml"), 0);
    banc_fermer(&b);
}

/* Le crochet avant_passe (réglages relus) est appelé avant chaque passe, avec son contexte. */
typedef struct {
    int appels;
    int fichiers_vus_au_2e;   /* lignes en base quand le 2e appel arrive */
    Banc *b;
} Crochet;

static void avant_passe_test(ContexteIntake *ctx, void *contexte)
{
    Crochet *c = contexte;
    c->appels++;
    if (c->appels == 2)
        c->fichiers_vus_au_2e = (int)lignes(c->b);
    VERIFIER(ctx == &c->b->ctx);
}

static void test_surveiller_avant_passe(void)
{
    Banc b;
    banc_ouvrir(&b, "surveiller_crochet");
    deposer_frais(b.depot, "01-texte-simple.eml", "a.eml");
    volatile sig_atomic_t arret = 0;
    Attente at = { &b, &arret, 0, 0 };
    Crochet c = { 0, -1, &b };
    b.ctx.avant_passe = avant_passe_test;
    b.ctx.contexte_passe = &c;
    VERIFIER_EGAL_ENTIER(intake_surveiller_avec(&b.ctx, &arret, attendre_test, &at), SM_OK);
    VERIFIER_EGAL_ENTIER(c.appels, 3);               /* 25 tranches de 100 ms : trois passes */
    VERIFIER_EGAL_ENTIER(c.fichiers_vus_au_2e, 1);   /* après la 1re passe, avant la 2e */
    banc_fermer(&b);
}

/* Revue finale n°1 : un fichier en cours de copie dont la date de modification est ancienne
 * (copie qui conserve la date d'origine) ne doit être traité qu'une fois stable. */
static void test_passe_fichier_en_cours_de_copie(void)
{
    Banc b;
    banc_ouvrir(&b, "passe_copie");
    b.ctx.age_min_s = 1;
    char *src = mt_chemin_fixture("04-pieces-jointes.eml");
    unsigned char *o = NULL;
    size_t n = 0;
    VERIFIER_EGAL_ENTIER(pf_lire_fichier(src, 1 << 20, &o, &n), SM_OK);
    char *dst = pf_joindre(b.depot, "a.eml");

    /* Moitié du fichier, datée d'il y a 10 s. */
    pf_ecrire_fichier(dst, o, n / 2);
    VERIFIER_EGAL_ENTIER(mt_vieillir_fichier(dst, 10), 0);
    StatsPasse s;
    intake_passe(&b.ctx, b.etat, &s);
    VERIFIER_EGAL_ENTIER(s.enregistres + s.quarantaines, 0);
    VERIFIER_EGAL_ENTIER(s.recents_ignores, 1);

    /* La copie se termine (toujours avec l'ancienne date). */
    pf_ecrire_fichier(dst, o, n);
    mt_vieillir_fichier(dst, 10);
    intake_passe(&b.ctx, b.etat, &s);
    VERIFIER_EGAL_ENTIER(s.enregistres + s.quarantaines, 0);

    /* Stable depuis plus d'une seconde : traité, avec son contenu complet. */
    pf_dormir_ms(2100);
    intake_passe(&b.ctx, b.etat, &s);
    VERIFIER_EGAL_ENTIER(s.enregistres, 1);
    Arene *a = arene_creer(0);
    ResumeEmail *r = NULL;
    size_t nb = 0;
    stockage_lister(b.stockage, 10, a, &r, &nb);
    VERIFIER_EGAL_ENTIER(nb, 1);
    if (nb == 1)
        VERIFIER_EGAL_ENTIER(r[0].nb_pieces, 2);
    arene_liberer(a);
    free(dst);
    free(o);
    free(src);
    banc_fermer(&b);
}

/* ---- Limite de débit (§7.1) ---- */

static int64_t horloge_test = 1800000000;

static int64_t horloge_fixe(void)
{
    return horloge_test;
}

/* Alertes « débit » enregistrées sans e-mail. */
static long long alertes_debit(const Banc *b)
{
    sqlite3 *bd = NULL;
    long long n = -1;
    if (sqlite3_open_v2(b->bd, &bd, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK) {
        sqlite3_stmt *st = NULL;
        if (sqlite3_prepare_v2(bd, "SELECT COUNT(*) FROM alertes_securite WHERE email_id IS NULL AND "
                                   "couche = 'porte' AND regle = 'debit' AND gravite = 'moyenne'",
                               -1, &st, NULL) == SQLITE_OK
            && sqlite3_step(st) == SQLITE_ROW)
            n = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    sqlite3_close(bd);
    return n;
}

/* Dépose nb copies d'une même fixture : <prefixe>_000.eml, <prefixe>_001.eml… La première est
 * enregistrée, les autres sont des doublons : chacune compte dans le débit. */
static void deposer_copies(const Banc *b, const char *prefixe, size_t nb)
{
    for (size_t i = 0; i < nb; i++) {
        char nom[64];
        snprintf(nom, sizeof nom, "%s_%03u.eml", prefixe, (unsigned)i);
        deposer_frais(b->depot, "01-texte-simple.eml", nom);
    }
}

static size_t traites(const StatsPasse *s)
{
    return s->enregistres + s->doublons + s->quarantaines + s->reessais;
}

/* Fenêtre glissante de 60 s : au-delà de debit_max fichiers, la passe s'arrête, le reste attend
 * dans depot/, et une seule alerte est enregistrée par minute. */
static void test_passe_limite_debit(void)
{
    Banc b;
    banc_ouvrir(&b, "passe_debit");
    ConfigSecurite cfg;
    securite_config_defaut(&cfg);
    cfg.debit_max = 3;
    b.ctx.securite = &cfg;
    horloge_test = 1800000000;
    intake_etat_horloge(b.etat, horloge_fixe);
    deposer_copies(&b, "a", 5);

    StatsPasse s;
    VERIFIER_EGAL_ENTIER(intake_passe(&b.ctx, b.etat, &s), SM_OK);
    VERIFIER_EGAL_ENTIER(traites(&s), 3);
    VERIFIER_EGAL_ENTIER(s.differes, 2);
    VERIFIER_EGAL_ENTIER(compter_dans(b.depot, ".eml"), 2);
    VERIFIER_EGAL_ENTIER(alertes_debit(&b), 1);

    /* Même minute : rien de plus, et pas de deuxième alerte. */
    VERIFIER_EGAL_ENTIER(intake_passe(&b.ctx, b.etat, &s), SM_OK);
    VERIFIER_EGAL_ENTIER(traites(&s), 0);
    VERIFIER_EGAL_ENTIER(s.differes, 2);
    horloge_test += 59;
    VERIFIER_EGAL_ENTIER(intake_passe(&b.ctx, b.etat, &s), SM_OK);
    VERIFIER_EGAL_ENTIER(traites(&s), 0);
    VERIFIER_EGAL_ENTIER(alertes_debit(&b), 1);

    /* 60 s après les trois premiers : la file se vide. */
    horloge_test += 1;
    VERIFIER_EGAL_ENTIER(intake_passe(&b.ctx, b.etat, &s), SM_OK);
    VERIFIER_EGAL_ENTIER(traites(&s), 2);
    VERIFIER_EGAL_ENTIER(s.differes, 0);
    VERIFIER_EGAL_ENTIER(compter_dans(b.depot, ".eml"), 0);
    VERIFIER_EGAL_ENTIER(alertes_debit(&b), 1);

    /* Trois de plus dans la même seconde : une place libre, puis une nouvelle alerte (la
     * précédente date d'une minute). */
    deposer_copies(&b, "b", 3);
    VERIFIER_EGAL_ENTIER(intake_passe(&b.ctx, b.etat, &s), SM_OK);
    VERIFIER_EGAL_ENTIER(traites(&s), 1);
    VERIFIER_EGAL_ENTIER(s.differes, 2);
    VERIFIER_EGAL_ENTIER(alertes_debit(&b), 2);
    VERIFIER_EGAL_ENTIER(lignes(&b), 1);
    banc_fermer(&b);
}

/* Sans configuration : SECURITE_DEBIT_MAX (50) e-mails par minute. */
static void test_passe_limite_debit_defaut(void)
{
    Banc b;
    banc_ouvrir(&b, "passe_debit_defaut");
    horloge_test = 1800000000;
    intake_etat_horloge(b.etat, horloge_fixe);
    deposer_copies(&b, "a", SECURITE_DEBIT_MAX + 1);
    StatsPasse s;
    VERIFIER_EGAL_ENTIER(intake_passe(&b.ctx, b.etat, &s), SM_OK);
    VERIFIER_EGAL_ENTIER(traites(&s), SECURITE_DEBIT_MAX);
    VERIFIER_EGAL_ENTIER(s.differes, 1);
    VERIFIER_EGAL_ENTIER(compter_dans(b.depot, ".eml"), 1);
    VERIFIER_EGAL_ENTIER(alertes_debit(&b), 1);
    banc_fermer(&b);
}

/* debit_max = 0 : pas de limite (import manuel). */
static void test_passe_sans_limite_debit(void)
{
    Banc b;
    banc_ouvrir(&b, "passe_sans_debit");
    ConfigSecurite cfg;
    securite_config_defaut(&cfg);
    cfg.debit_max = 0;
    b.ctx.securite = &cfg;
    horloge_test = 1800000000;
    intake_etat_horloge(b.etat, horloge_fixe);
    deposer_copies(&b, "a", 5);
    StatsPasse s;
    VERIFIER_EGAL_ENTIER(intake_passe(&b.ctx, b.etat, &s), SM_OK);
    VERIFIER_EGAL_ENTIER(traites(&s), 5);
    VERIFIER_EGAL_ENTIER(s.differes, 0);
    VERIFIER_EGAL_ENTIER(alertes_debit(&b), 0);
    banc_fermer(&b);
}

/* L'horloge recule (changement d'heure manuel) : la fenêtre ne bloque pas la file pour autant. */
static void test_passe_debit_horloge_recule(void)
{
    Banc b;
    banc_ouvrir(&b, "passe_debit_recul");
    ConfigSecurite cfg;
    securite_config_defaut(&cfg);
    cfg.debit_max = 2;
    b.ctx.securite = &cfg;
    horloge_test = 1800000000;
    intake_etat_horloge(b.etat, horloge_fixe);
    deposer_copies(&b, "a", 3);
    StatsPasse s;
    intake_passe(&b.ctx, b.etat, &s);
    VERIFIER_EGAL_ENTIER(traites(&s), 2);
    horloge_test -= 3600;
    intake_passe(&b.ctx, b.etat, &s);
    VERIFIER_EGAL_ENTIER(traites(&s), 1);
    VERIFIER_EGAL_ENTIER(compter_dans(b.depot, ".eml"), 0);
    banc_fermer(&b);
}

void suite_surveillance(void)
{
    LANCER(test_passe_fichier_en_cours_de_copie);
    LANCER(test_passe_traite_tout);
    LANCER(test_passe_fichier_recent_ignore);
    LANCER(test_passe_tmp_ignore);
    LANCER(test_passe_reessai_progressif);
    LANCER(test_nom_neuf);
    LANCER(test_import_sources_intactes);
    LANCER(test_import_dossier_accentue);
    LANCER(test_passe_arret_entre_fichiers);
    LANCER(test_import_x_supmail_ignores);
    LANCER(test_import_continue_apres_echec);
    LANCER(test_surveiller_arret);
    LANCER(test_surveiller_avec_attente);
    LANCER(test_surveiller_avant_passe);
    LANCER(test_passe_depot_regle);
    LANCER(test_depot_dossier_supmail_refuse);
    LANCER(test_passe_limite_debit);
    LANCER(test_passe_limite_debit_defaut);
    LANCER(test_passe_sans_limite_debit);
    LANCER(test_passe_debit_horloge_recule);
}
