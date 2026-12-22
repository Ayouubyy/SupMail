/* test_plateforme.c — couche plateforme (fichiers, chemins UTF-8, verrou) et journal. */
#include "mini_test.h"
#include "outils_test.h"
#include "util/erreurs.h"
#include "util/journal.h"
#include "util/plateforme.h"

#include <stdlib.h>
#include <string.h>

/* Écrit le texte s dans dossier/nom. */
static void ecrire(const char *dossier, const char *nom, const char *s)
{
    char *chemin = pf_joindre(dossier, nom);
    VERIFIER_EGAL_ENTIER(pf_ecrire_fichier(chemin, s, strlen(s)), SM_OK);
    free(chemin);
}

static void test_pf_ecrire_lire_lister(void)
{
    char *d = mt_dossier_temp("lister");
    ecrire(d, "b.eml", "B");
    ecrire(d, "a.eml", "contenu A");
    ecrire(d, "c.tmp", "C");
    ecrire(d, "d.EML", "D");
    char *sous = pf_joindre(d, "sous.eml");   /* un dossier, pas un fichier : ignoré */
    VERIFIER_EGAL_ENTIER(pf_creer_dossiers(sous), SM_OK);

    ListeFichiers l;
    VERIFIER_EGAL_ENTIER(pf_lister(d, ".eml", &l), SM_OK);
    VERIFIER_EGAL_ENTIER(l.nb, 3);
    if (l.nb == 3) {
        VERIFIER_EGAL_TEXTE(l.noms[0], "a.eml");
        VERIFIER_EGAL_TEXTE(l.noms[1], "b.eml");
        VERIFIER_EGAL_TEXTE(l.noms[2], "d.EML");
    }
    pf_liste_liberer(&l);

    char *a = pf_joindre(d, "a.eml");
    unsigned char *donnees = NULL;
    size_t taille = 0;
    VERIFIER_EGAL_ENTIER(pf_lire_fichier(a, 1000, &donnees, &taille), SM_OK);
    VERIFIER_EGAL_OCTETS(donnees, taille, "contenu A", 9);
    VERIFIER(donnees != NULL && donnees[taille] == '\0');
    uint64_t t64 = 0;
    VERIFIER_EGAL_ENTIER(pf_taille_fichier(a, &t64), SM_OK);
    VERIFIER_EGAL_ENTIER(t64, 9);
    int64_t age = -1;
    VERIFIER_EGAL_ENTIER(pf_age_fichier(a, &age), SM_OK);
    VERIFIER(age >= 0 && age < 60);
    VERIFIER(pf_existe(a));
    free(donnees);
    free(a);
    free(sous);
    free(d);
}

/* Revue : un dossier absent (ou dont le parent est absent) donne une liste vide, sous Windows
 * comme sous POSIX. */
static void test_pf_lister_dossier_absent(void)
{
    char *d = mt_dossier_temp("lister_absent");
    char *absent = pf_joindre(d, "absent");
    char *sous_absent = pf_joindre(absent, "sous");
    ListeFichiers l;
    l.nb = 99;
    VERIFIER_EGAL_ENTIER(pf_lister(absent, ".eml", &l), SM_OK);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    pf_liste_liberer(&l);
    l.nb = 99;
    VERIFIER_EGAL_ENTIER(pf_lister(sous_absent, ".eml", &l), SM_OK);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    pf_liste_liberer(&l);
    free(sous_absent);
    free(absent);
    free(d);
}

static void test_pf_lire_taille_max(void)
{
    char *d = mt_dossier_temp("taille_max");
    char gros[2000];
    memset(gros, 'x', sizeof gros);
    char *chemin = pf_joindre(d, "gros.eml");
    VERIFIER_EGAL_ENTIER(pf_ecrire_fichier(chemin, gros, sizeof gros), SM_OK);
    unsigned char *donnees = NULL;
    size_t taille = 0;
    VERIFIER_EGAL_ENTIER(pf_lire_fichier(chemin, 1000, &donnees, &taille), SM_ERR_TAILLE);
    VERIFIER(donnees == NULL);
    char *absent = pf_joindre(d, "absent.eml");
    VERIFIER_EGAL_ENTIER(pf_lire_fichier(absent, 1000, &donnees, &taille), SM_ERR_ES);
    free(absent);
    free(chemin);
    free(d);
}

static void test_pf_renommer_atomique(void)
{
    char *d = mt_dossier_temp("renommer");
    ecrire(d, "src.eml", "source");
    ecrire(d, "dst.eml", "destination");
    char *src = pf_joindre(d, "src.eml");
    char *dst = pf_joindre(d, "dst.eml");
    char *neuf = pf_joindre(d, "neuf.eml");
    VERIFIER_EGAL_ENTIER(pf_renommer(src, dst), SM_ERR_ES);
    unsigned char *o = NULL;
    size_t n = 0;
    pf_lire_fichier(dst, 100, &o, &n);
    VERIFIER_EGAL_OCTETS(o, n, "destination", 11);
    free(o);
    VERIFIER(pf_existe(src));
    VERIFIER_EGAL_ENTIER(pf_renommer(src, neuf), SM_OK);
    VERIFIER(!pf_existe(src));
    VERIFIER(pf_existe(neuf));
    free(src);
    free(dst);
    free(neuf);
    free(d);
}

/* Revue : sous POSIX, « vérifier puis renommer » laissait une fenêtre où une cible créée entre-temps
 * était écrasée. Un lien symbolique cassé le montre sans course : stat() ne le voit pas, rename()
 * l'écrase. Le renommage doit refuser toute cible qui existe déjà, quelle qu'elle soit. */
static void test_pf_renommer_cible_lien_casse(void)
{
#if !defined(_WIN32)
    char *d = mt_dossier_temp("renommer_lien");
    ecrire(d, "src.eml", "source");
    char *src = pf_joindre(d, "src.eml");
    char *lien = pf_joindre(d, "lien.eml");
    VERIFIER_EGAL_ENTIER(mt_lien_symbolique("nulle-part", lien), 0);
    VERIFIER_EGAL_ENTIER(pf_renommer(src, lien), SM_ERR_ES);
    VERIFIER(pf_existe(src));
    free(lien);
    free(src);
    free(d);
#endif
}

/* Revue : sous POSIX, un arrêt brutal entre link() et unlink() laisse le fichier sous ses deux noms.
 * Le renommage suivant doit finir le travail (retirer l'ancien nom) au lieu d'échouer sans fin ;
 * il ne doit jamais retirer le seul nom d'un fichier dans son dossier (renommage d'un nom vers
 * lui-même, écrit autrement). */
static void test_pf_renommer_apres_arret_brutal(void)
{
#if !defined(_WIN32)
    char *d = mt_dossier_temp("renommer_arret");
    ecrire(d, "src.eml", "source");
    char *src = pf_joindre(d, "src.eml");
    char *dst = pf_joindre(d, "dst.eml");
    VERIFIER_EGAL_ENTIER(mt_lien_physique(src, dst), 0);   /* état laissé par l'arrêt brutal */
    VERIFIER_EGAL_ENTIER(pf_renommer(src, dst), SM_OK);
    VERIFIER(!pf_existe(src));
    unsigned char *o = NULL;
    size_t n = 0;
    VERIFIER_EGAL_ENTIER(pf_lire_fichier(dst, 100, &o, &n), SM_OK);
    VERIFIER_EGAL_OCTETS(o, n, "source", 6);
    free(o);

    VERIFIER_EGAL_ENTIER(pf_renommer(dst, dst), SM_ERR_ES);
    VERIFIER(pf_existe(dst));
    char *point = pf_joindre(d, ".");
    char *meme = pf_joindre(point, "dst.eml");   /* « d/./dst.eml » : le même nom, écrit autrement */
    VERIFIER_EGAL_ENTIER(pf_renommer(meme, dst), SM_ERR_ES);
    VERIFIER(pf_existe(dst));
    /* Même nom écrit autrement, alors que le fichier a un autre lien ailleurs (st_nlink = 2) : ce
     * n'est pas l'état d'un arrêt brutal, et retirer « l'ancien » nom retirerait le nouveau. */
    char *autre = pf_joindre(d, "autre.eml");
    VERIFIER_EGAL_ENTIER(mt_lien_physique(dst, autre), 0);
    VERIFIER_EGAL_ENTIER(pf_renommer(meme, dst), SM_ERR_ES);
    VERIFIER(pf_existe(dst));
    VERIFIER(pf_existe(autre));
    char *lien = pf_joindre(d, "lien");
    char *par_lien = pf_joindre(lien, "dst.eml");   /* « d/lien/dst.eml », lien → « . » (d) */
    VERIFIER_EGAL_ENTIER(mt_lien_symbolique(".", lien), 0);
    VERIFIER_EGAL_ENTIER(pf_renommer(par_lien, dst), SM_ERR_ES);
    VERIFIER(pf_existe(dst));
    free(par_lien);
    free(lien);
    free(autre);
    free(meme);
    free(point);
    free(dst);
    free(src);
    free(d);
#endif
}

static void test_pf_supprimer_absent(void)
{
    char *d = mt_dossier_temp("supprimer");
    char *f = pf_joindre(d, "x.eml");
    VERIFIER_EGAL_ENTIER(pf_supprimer(f), SM_OK);
    ecrire(d, "x.eml", "x");
    VERIFIER_EGAL_ENTIER(pf_supprimer(f), SM_OK);
    VERIFIER(!pf_existe(f));
    free(f);
    free(d);
}

/* Revue n°3 : chemins accentués et avec espaces (dossiers Windows du type « Téléchargements »). */
static void test_pf_noms_accentues(void)
{
    char *d = mt_dossier_temp("accents");
    char *ete = pf_joindre(d, "\xC3\xA9t\xC3\xA9 2026");                 /* "été 2026" */
    VERIFIER_EGAL_ENTIER(pf_creer_dossiers(ete), SM_OK);
    ecrire(ete, "\xC3\x89preuve TP.eml", "Bonjour");                     /* "Épreuve TP.eml" */

    ListeFichiers l;
    VERIFIER_EGAL_ENTIER(pf_lister(ete, ".eml", &l), SM_OK);
    VERIFIER_EGAL_ENTIER(l.nb, 1);
    if (l.nb == 1)
        VERIFIER_EGAL_TEXTE(l.noms[0], "\xC3\x89preuve TP.eml");
    pf_liste_liberer(&l);

    char *f = pf_joindre(ete, "\xC3\x89preuve TP.eml");
    char *copie = pf_joindre(ete, "copie \xC3\xA9.eml");
    char *renomme = pf_joindre(ete, "renomm\xC3\xA9.eml");
    unsigned char *o = NULL;
    size_t n = 0;
    VERIFIER_EGAL_ENTIER(pf_lire_fichier(f, 100, &o, &n), SM_OK);
    VERIFIER_EGAL_OCTETS(o, n, "Bonjour", 7);
    free(o);
    VERIFIER_EGAL_ENTIER(pf_copier_fichier(f, copie), SM_OK);
    VERIFIER_EGAL_ENTIER(pf_copier_fichier(f, copie), SM_ERR_ES);   /* la destination existe */
    VERIFIER_EGAL_ENTIER(pf_renommer(copie, renomme), SM_OK);
    VERIFIER(pf_existe(renomme));
    free(f);
    free(copie);
    free(renomme);
    free(ete);
    free(d);
}

/* Copie précédée d'un préfixe (marque des fichiers importés) ; la destination ne doit pas exister. */
static void test_pf_copier_prefixe(void)
{
    char *d = mt_dossier_temp("copier_prefixe");
    ecrire(d, "src.eml", "Subject: x\r\n\r\ncorps");
    char *src = pf_joindre(d, "src.eml");
    char *dst = pf_joindre(d, "dst \xC3\xA9.eml");
    char *absent = pf_joindre(d, "absent.eml");
    char *dst2 = pf_joindre(d, "dst2.eml");
    VERIFIER_EGAL_ENTIER(pf_copier_fichier_prefixe(src, dst, "P: 1\r\n", 6), SM_OK);
    unsigned char *o = NULL;
    size_t n = 0;
    VERIFIER_EGAL_ENTIER(pf_lire_fichier(dst, 100, &o, &n), SM_OK);
    VERIFIER_EGAL_OCTETS(o, n, "P: 1\r\nSubject: x\r\n\r\ncorps", 25);
    free(o);
    VERIFIER_EGAL_ENTIER(pf_copier_fichier_prefixe(src, dst, "P: 1\r\n", 6), SM_ERR_ES);   /* existe */
    VERIFIER_EGAL_ENTIER(pf_copier_fichier_prefixe(absent, dst2, "P: 1\r\n", 6), SM_ERR_ES);
    VERIFIER(!pf_existe(dst2));
    free(dst2);
    free(absent);
    free(dst);
    free(src);
    free(d);
}

/* Revue : la copie en quarantaine est forcée sur le disque avant que l'original soit retiré.
 * (Une coupure de courant ne se simule pas : on vérifie les appels et leurs erreurs.) */
static void test_pf_synchroniser(void)
{
    char *d = mt_dossier_temp("synchroniser");
    char *chemin = pf_joindre(d, "copie \xC3\xA9.eml");
    FILE *f = pf_fopen(chemin, "wbx");
    VERIFIER(f != NULL);
    if (f != NULL) {
        VERIFIER_EGAL_ENTIER(fputs("Subject: x\r\n\r\ncorps", f) >= 0, 1);
        VERIFIER_EGAL_ENTIER(pf_synchroniser(f), SM_OK);
        VERIFIER_EGAL_ENTIER(fclose(f), 0);
    }
    uint64_t t = 0;
    VERIFIER_EGAL_ENTIER(pf_taille_fichier(chemin, &t), SM_OK);
    VERIFIER_EGAL_ENTIER(t, 19);
    VERIFIER_EGAL_ENTIER(pf_synchroniser(NULL), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(pf_synchroniser_dossier(d), SM_OK);
    char *absent = pf_joindre(d, "absent");
    VERIFIER_EGAL_ENTIER(pf_synchroniser_dossier(absent), SM_ERR_ES);
    VERIFIER_EGAL_ENTIER(pf_synchroniser_dossier(chemin), SM_ERR_ES);   /* un fichier */
    VERIFIER_EGAL_ENTIER(pf_synchroniser_dossier(NULL), SM_ERR_ARGUMENT);
    free(absent);
    free(chemin);
    free(d);
}

static void test_pf_verrou_exclusif(void)
{
    char *d = mt_dossier_temp("verrou");
    char *chemin = pf_joindre(d, "supmail.lock");
    Verrou *v1 = NULL, *v2 = NULL, *v3 = NULL;
    VERIFIER_EGAL_ENTIER(pf_verrou_prendre(chemin, &v1), SM_OK);
    VERIFIER_EGAL_ENTIER(pf_verrou_prendre(chemin, &v2), SM_ERR_VERROU);
    VERIFIER(v2 == NULL);
    pf_verrou_rendre(v1);
    VERIFIER_EGAL_ENTIER(pf_verrou_prendre(chemin, &v3), SM_OK);
    pf_verrou_rendre(v3);
    free(chemin);
    free(d);
}

/* Revue : celui qui tient le verrou y écrit ce qu'il fait (« surveiller », « importer ») ; un autre
 * processus le lit sans pouvoir prendre le verrou pour autant. */
static void test_pf_verrou_titulaire(void)
{
    char *d = mt_dossier_temp("verrou_titulaire");
    char *chemin = pf_joindre(d, "supmail.lock");
    char texte[32];
    Verrou *v1 = NULL, *v2 = NULL;
    VERIFIER_EGAL_ENTIER(pf_verrou_lire(chemin, texte, sizeof texte), SM_ERR_ES);   /* absent */
    VERIFIER_EGAL_ENTIER(pf_verrou_prendre(chemin, &v1), SM_OK);
    VERIFIER_EGAL_ENTIER(pf_verrou_lire(chemin, texte, sizeof texte), SM_OK);
    VERIFIER_EGAL_TEXTE(texte, "");
    VERIFIER_EGAL_ENTIER(pf_verrou_ecrire(v1, "surveiller"), SM_OK);
    VERIFIER_EGAL_ENTIER(pf_verrou_lire(chemin, texte, sizeof texte), SM_OK);
    VERIFIER_EGAL_TEXTE(texte, "surveiller");
    VERIFIER_EGAL_ENTIER(pf_verrou_prendre(chemin, &v2), SM_ERR_VERROU);   /* toujours exclusif */
    VERIFIER(v2 == NULL);
    VERIFIER_EGAL_ENTIER(pf_verrou_ecrire(v1, "importer"), SM_OK);       /* remplacé, pas ajouté */
    VERIFIER_EGAL_ENTIER(pf_verrou_lire(chemin, texte, sizeof texte), SM_OK);
    VERIFIER_EGAL_TEXTE(texte, "importer");
    char court[4];
    VERIFIER_EGAL_ENTIER(pf_verrou_lire(chemin, court, sizeof court), SM_OK);   /* tronqué, terminé */
    VERIFIER_EGAL_TEXTE(court, "imp");
    VERIFIER_EGAL_ENTIER(pf_verrou_lire(chemin, court, 0), SM_ERR_LIMITE);
    pf_verrou_rendre(v1);
    free(chemin);
    free(d);
}

static void test_pf_divers(void)
{
    VERIFIER(pf_maintenant() > 1700000000);
    uint32_t a = pf_aleatoire32(), b = pf_aleatoire32(), c = pf_aleatoire32();
    VERIFIER(a != b || b != c);
    char *defaut = NULL;
    VERIFIER_EGAL_ENTIER(pf_dossier_donnees_defaut(&defaut), SM_OK);
    VERIFIER(defaut != NULL && strlen(defaut) > 7);
    free(defaut);
    char *j = pf_joindre("a", "b");
#if defined(_WIN32)
    VERIFIER_EGAL_TEXTE(j, "a\\b");
#else
    VERIFIER_EGAL_TEXTE(j, "a/b");
#endif
    free(j);
    j = pf_joindre("a/", "b");
    VERIFIER_EGAL_TEXTE(j, "a/b");
    free(j);
}

/* Octets du générateur du système (délimiteurs des prompts, phase 4) : remplis, différents d'un
 * tirage à l'autre, et toutes les valeurs d'octet finissent par sortir. */
static void test_pf_aleatoire_octets(void)
{
    unsigned char a[32], b[32];
    memset(a, 0, sizeof a);
    memset(b, 0, sizeof b);
    VERIFIER_EGAL_ENTIER(pf_aleatoire_octets(a, sizeof a), SM_OK);
    VERIFIER_EGAL_ENTIER(pf_aleatoire_octets(b, sizeof b), SM_OK);
    VERIFIER(memcmp(a, b, sizeof a) != 0);
    static const unsigned char zero[32];
    VERIFIER(memcmp(a, zero, sizeof a) != 0);

    VERIFIER_EGAL_ENTIER(pf_aleatoire_octets(NULL, 0), SM_OK);
    VERIFIER_EGAL_ENTIER(pf_aleatoire_octets(NULL, 4), SM_ERR_ARGUMENT);

    /* Un gros tirage (plusieurs lectures sous POSIX) : chaque valeur d'octet apparaît. */
    static unsigned char gros[65536];
    VERIFIER_EGAL_ENTIER(pf_aleatoire_octets(gros, sizeof gros), SM_OK);
    int vus[256] = { 0 };
    for (size_t i = 0; i < sizeof gros; i++)
        vus[gros[i]] = 1;
    int nb = 0;
    for (int i = 0; i < 256; i++)
        nb += vus[i];
    VERIFIER_EGAL_ENTIER(nb, 256);
}

/* Revue : une variable d'environnement accentuée est lue en UTF-8 (sous Windows, getenv donnerait
 * la page de code ANSI). */
static void test_pf_variable_env(void)
{
    VERIFIER_EGAL_ENTIER(mt_definir_env("SUPMAIL_TEST_ENV", "C:\\Donn\xC3\xA9" "es\\\xC3\xA9t\xC3\xA9"), 0);
    char *v = pf_variable_env("SUPMAIL_TEST_ENV");
    VERIFIER_EGAL_TEXTE(v, "C:\\Donn\xC3\xA9" "es\\\xC3\xA9t\xC3\xA9");
    free(v);
    VERIFIER_EGAL_ENTIER(mt_definir_env("SUPMAIL_TEST_ENV", NULL), 0);
    v = pf_variable_env("SUPMAIL_TEST_ENV");
    VERIFIER(v == NULL);
    free(v);
}

/* Horloge monotone en microsecondes : jamais en arrière, et 20 ms de sommeil se voient (au moins
 * 10 ms : Sleep de Windows peut rendre la main un peu tôt ; pas de borne haute, pour Valgrind). */
static void test_pf_horloge_us(void)
{
    uint64_t a = pf_horloge_us();
    uint64_t b = pf_horloge_us();
    VERIFIER(b >= a);
    pf_dormir_ms(20);
    uint64_t c = pf_horloge_us();
    VERIFIER(c >= b + 10000);
}

/* Pic de mémoire du processus : au moins les 8 Mio touchés ici (donc en octets, pas en Kio), et
 * jamais en baisse. */
static void test_pf_memoire_pic(void)
{
    enum { TAILLE = 8 * 1024 * 1024 };
    VERIFIER_EGAL_ENTIER(pf_memoire_pic(NULL), SM_ERR_ARGUMENT);
    uint64_t avant = 0, apres = 0;
    VERIFIER_EGAL_ENTIER(pf_memoire_pic(&avant), SM_OK);
    VERIFIER(avant > 0);
    unsigned char *bloc = malloc(TAILLE);
    VERIFIER(bloc != NULL);
    volatile unsigned char *page = bloc;   /* volatile : écritures gardées (un memset suivi de
                                              free serait retiré par le compilateur) */
    for (size_t i = 0; bloc != NULL && i < TAILLE; i += 512)
        page[i] = 0x5A;
    VERIFIER_EGAL_ENTIER(pf_memoire_pic(&apres), SM_OK);
    VERIFIER(apres >= avant);
    VERIFIER(apres >= (uint64_t)TAILLE);
    free(bloc);
}

static void test_journal_format(void)
{
    char *d = mt_dossier_temp("journal");
    char *chemin = pf_joindre(d, "supmail.log");
    journal_silencieux(1);
    VERIFIER_EGAL_ENTIER(journal_ouvrir(chemin), SM_OK);
    journal_ecrire(J_AVERT, "fichier %s", "x.eml");
    journal_fermer();
    journal_silencieux(0);

    /* PH1-journal-fleche : un journal neuf commence par le BOM UTF-8, pour que le Bloc-notes et
     * Get-Content de PowerShell 5.1 lisent ses lignes accentuées ; rouvert, il n'en reçoit pas
     * un second. */
    journal_silencieux(1);
    VERIFIER_EGAL_ENTIER(journal_ouvrir(chemin), SM_OK);
    journal_ecrire(J_INFO, "r\xC3\xA9glage");
    journal_fermer();
    journal_silencieux(0);

    unsigned char *o = NULL;
    size_t n = 0;
    VERIFIER_EGAL_ENTIER(pf_lire_fichier(chemin, 1000, &o, &n), SM_OK);
    const char *attendu_fin = " AVERT fichier x.eml\n";
    const char *seconde = " INFO r\xC3\xA9glage\n";
    VERIFIER_EGAL_ENTIER(n, 3 + 20 + strlen(attendu_fin) + 20 + strlen(seconde));
    if (n == 3 + 20 + strlen(attendu_fin) + 20 + strlen(seconde)) {
        VERIFIER(memcmp(o, "\xEF\xBB\xBF", 3) == 0);
        const char *s = (const char *)o + 3;
        VERIFIER(s[4] == '-' && s[7] == '-' && s[10] == 'T' && s[13] == ':' && s[16] == ':' && s[19] == 'Z');
        VERIFIER(s[0] == '2' && s[1] >= '0' && s[1] <= '9');
        VERIFIER(memcmp(s + 20, attendu_fin, strlen(attendu_fin)) == 0);
        VERIFIER_EGAL_TEXTE(s + 20 + strlen(attendu_fin) + 20, seconde);
    }
    free(o);
    free(chemin);
    free(d);
}

void suite_plateforme(void)
{
    LANCER(test_pf_ecrire_lire_lister);
    LANCER(test_pf_lister_dossier_absent);
    LANCER(test_pf_lire_taille_max);
    LANCER(test_pf_renommer_atomique);
    LANCER(test_pf_renommer_cible_lien_casse);
    LANCER(test_pf_renommer_apres_arret_brutal);
    LANCER(test_pf_supprimer_absent);
    LANCER(test_pf_noms_accentues);
    LANCER(test_pf_copier_prefixe);
    LANCER(test_pf_synchroniser);
    LANCER(test_pf_verrou_exclusif);
    LANCER(test_pf_verrou_titulaire);
    LANCER(test_pf_divers);
    LANCER(test_pf_aleatoire_octets);
    LANCER(test_pf_variable_env);
    LANCER(test_pf_horloge_us);
    LANCER(test_pf_memoire_pic);
    LANCER(test_journal_format);
}
