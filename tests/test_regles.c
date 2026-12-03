/* test_regles.c — catégories et classificateur à règles (agent a, F5, F6, F8). */
#include "mini_test.h"
#include "outils_test.h"
#include "agents/categories.h"
#include "agents/regles.h"
#include "mime/email.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void test_regles_categories_noms(void)
{
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_COURS), "COURS");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_DEVOIR), "DEVOIR");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_EXAMEN), "EXAMEN");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_ADMINISTRATION), "ADMINISTRATION");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_CLUB), "CLUB");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_EVENEMENT), "EVENEMENT");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_OPPORTUNITE), "OPPORTUNITE");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_PERSONNEL), "PERSONNEL");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_PUBLICITE), "PUBLICITE");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_SUSPECT), "SUSPECT");
    VERIFIER_EGAL_TEXTE(categorie_nom(CAT_INCONNU), "INCONNU");
    VERIFIER_EGAL_TEXTE(categorie_nom((Categorie)42), "INCONNU");

    VERIFIER_EGAL_TEXTE(categorie_libelle(CAT_COURS), "COURS");
    VERIFIER_EGAL_TEXTE(categorie_libelle(CAT_EVENEMENT), "\xC3\x89V\xC3\x89NEMENT");
    VERIFIER_EGAL_TEXTE(categorie_libelle(CAT_OPPORTUNITE), "OPPORTUNIT\xC3\x89");
    VERIFIER_EGAL_TEXTE(categorie_libelle(CAT_PUBLICITE), "PUBLICIT\xC3\x89");
    VERIFIER_EGAL_TEXTE(categorie_libelle(CAT_SUSPECT), "SUSPECT");
    VERIFIER_EGAL_TEXTE(categorie_libelle((Categorie)42), "INCONNU");

    VERIFIER(categorie_valide(CAT_COURS));
    VERIFIER(categorie_valide(CAT_INCONNU));
    VERIFIER(!categorie_valide(CAT_NB));
    VERIFIER(!categorie_valide(-1));
}

static void test_regles_categories_depuis_nom(void)
{
    Categorie c = CAT_INCONNU;
    VERIFIER_EGAL_ENTIER(categorie_depuis_nom("EXAMEN", &c), SM_OK);
    VERIFIER_EGAL_ENTIER(c, CAT_EXAMEN);
    VERIFIER_EGAL_ENTIER(categorie_depuis_nom("evenement", &c), SM_OK);
    VERIFIER_EGAL_ENTIER(c, CAT_EVENEMENT);
    VERIFIER_EGAL_ENTIER(categorie_depuis_nom("OPPORTUNIT\xC3\x89", &c), SM_OK);
    VERIFIER_EGAL_ENTIER(c, CAT_OPPORTUNITE);
    VERIFIER_EGAL_ENTIER(categorie_depuis_nom("Suspect", &c), SM_OK);
    VERIFIER_EGAL_ENTIER(c, CAT_SUSPECT);

    c = CAT_CLUB;
    VERIFIER_EGAL_ENTIER(categorie_depuis_nom("COURS ", &c), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(categorie_depuis_nom("", &c), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(categorie_depuis_nom("SPAM", &c), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(categorie_depuis_nom(NULL, &c), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(c, CAT_CLUB);
    VERIFIER_EGAL_ENTIER(categorie_depuis_nom("COURS", NULL), SM_ERR_ARGUMENT);
}

/* ---------------------------------------------------------------------------------------------
 * Outils
 * ------------------------------------------------------------------------------------------- */

#define PROCHE(a, b) ((a) - (b) < 0.001f && (b) - (a) < 0.001f)

static int utf8_valide(const char *s)
{
    const unsigned char *p = (const unsigned char *)s;
    size_t n = strlen(s);
    while (n > 0) {
        size_t l = utf8_sequence_valide(p, n);
        if (l == 0)
            return 0;
        p += l;
        n -= l;
    }
    return 1;
}

/* Aucun caractère de contrôle C0, DEL ni C1 (U+0080–U+009F). */
static int sans_controle(const char *s)
{
    for (const unsigned char *p = (const unsigned char *)s; *p != '\0'; p++) {
        if (*p < 0x20 || *p == 0x7F)
            return 0;
        if (*p == 0xC2 && p[1] >= 0x80 && p[1] <= 0x9F)
            return 0;
    }
    return 1;
}

static int contient_sans_casse(const char *s, const char *motif)
{
    size_t n = strlen(motif);
    for (; *s != '\0'; s++) {
        size_t i = 0;
        while (i < n && s[i] != '\0' &&
               tolower((unsigned char)s[i]) == tolower((unsigned char)motif[i]))
            i++;
        if (i == n)
            return 1;
    }
    return 0;
}

/* Un lien, ou une adresse complète (un « @ » qui n'est pas suivi de « … »). */
static int contient_lien_ou_adresse(const char *s)
{
    static const char *const MARQUES[] = { "://", "www.", "http:", "https:", "mailto:" };
    for (size_t i = 0; i < sizeof MARQUES / sizeof MARQUES[0]; i++)
        if (contient_sans_casse(s, MARQUES[i]))
            return 1;
    for (const char *p = strchr(s, '@'); p != NULL; p = strchr(p + 1, '@'))
        if (strncmp(p + 1, "\xE2\x80\xA6", 3) != 0)
            return 1;
    return 0;
}

/* Invariants de toute Classification rendue avec SM_OK. */
static void verifier_classification(const Classification *c)
{
    VERIFIER(categorie_valide((int)c->categorie));
    VERIFIER(c->confiance >= 0.0f && c->confiance <= 1.0f);
    VERIFIER(c->nb_etiquettes >= 0 && c->nb_etiquettes <= CLASSIFICATION_ETIQUETTES_MAX);
    for (int i = 0; i < c->nb_etiquettes && i < CLASSIFICATION_ETIQUETTES_MAX; i++) {
        int termine = memchr(c->etiquettes[i], '\0', sizeof c->etiquettes[i]) != NULL;
        VERIFIER(termine);
        if (!termine)
            continue;
        VERIFIER(c->etiquettes[i][0] != '\0');
        VERIFIER(utf8_valide(c->etiquettes[i]));
        VERIFIER(sans_controle(c->etiquettes[i]));
        VERIFIER(!contient_lien_ou_adresse(c->etiquettes[i]));
    }
    int termine = memchr(c->justification, '\0', sizeof c->justification) != NULL;
    VERIFIER(termine);
    if (!termine)
        return;
    VERIFIER(c->justification[0] != '\0');
    VERIFIER(utf8_valide(c->justification));
    VERIFIER(sans_controle(c->justification));
    VERIFIER(utf8_compter_points(c->justification) <= CLASSIFICATION_JUSTIFICATION_POINTS);
    VERIFIER(!contient_lien_ou_adresse(c->justification));
}

static int a_etiquette(const Classification *c, const char *etiquette)
{
    for (int i = 0; i < c->nb_etiquettes && i < CLASSIFICATION_ETIQUETTES_MAX; i++)
        if (strcmp(c->etiquettes[i], etiquette) == 0)
            return 1;
    return 0;
}

/* E-mail réduit aux champs que lit le classificateur, comme un e-mail relu depuis la base. */
static void preparer(Email *e, const char *nom, const char *adresse, const char *objet)
{
    memset(e, 0, sizeof *e);
    e->de_nom = (char *)nom;
    e->de_adresse = (char *)adresse;
    e->objet = (char *)objet;
    const char *arobase = adresse != NULL ? strrchr(adresse, '@') : NULL;
    e->domaine = arobase != NULL ? (char *)arobase + 1 : NULL;
}

static Classification classer(const char *nom, const char *adresse, const char *objet,
                              const char *texte, const RegleClassement *regles, size_t nb)
{
    Email e;
    preparer(&e, nom, adresse, objet);
    Classification c;
    memset(&c, 0x5A, sizeof c);
    VERIFIER_EGAL_ENTIER(regles_classer(&e, texte, 0, regles, nb, &c), SM_OK);
    verifier_classification(&c);
    return c;
}

/* Objet seul, expéditeur inconnu, aucune règle. */
static Categorie categorie_objet(const char *objet)
{
    return classer(NULL, "a@exemple.tn", objet, NULL, NULL, 0).categorie;
}

static Email *charger_classement(const char *fichier)
{
    char chemin[96];
    snprintf(chemin, sizeof chemin, "classement/%s", fichier);
    int code = -1;
    Email *e = mt_charger_fixture(chemin, &code);
    VERIFIER_EGAL_ENTIER(code, SM_OK);
    VERIFIER(e != NULL);
    return e;
}

/* ---------------------------------------------------------------------------------------------
 * Règles par défaut et e-mails réalistes (un par catégorie)
 * ------------------------------------------------------------------------------------------- */

static void test_regles_par_defaut(void)
{
    size_t nb = 0;
    const RegleClassement *r = regles_par_defaut(&nb);
    VERIFIER(r != NULL);
    VERIFIER_EGAL_ENTIER(nb, 8);
    VERIFIER(regles_par_defaut(NULL) == r);
    if (r == NULL || nb != 8)
        return;
    VERIFIER_EGAL_TEXTE(r[0].champ, REGLE_CHAMP_EXPEDITEUR);
    VERIFIER_EGAL_TEXTE(r[0].valeur, "scolarite@supcom.tn");
    VERIFIER_EGAL_ENTIER(r[0].categorie, CAT_ADMINISTRATION);
    VERIFIER_EGAL_TEXTE(r[1].champ, REGLE_CHAMP_DOMAINE);
    VERIFIER_EGAL_TEXTE(r[1].valeur, "supcom.tn");
    VERIFIER_EGAL_ENTIER(r[1].categorie, CAT_INCONNU);
    static const char *const CLUBS[] = { "GDG", "ENACTUS", "IEEE", "Junior Entreprise", "MLS", "SC" };
    for (size_t i = 0; i < 6; i++) {
        VERIFIER_EGAL_TEXTE(r[2 + i].champ, REGLE_CHAMP_MOT_CLE);
        VERIFIER_EGAL_TEXTE(r[2 + i].valeur, CLUBS[i]);
        VERIFIER_EGAL_ENTIER(r[2 + i].categorie, CAT_CLUB);
    }
}

typedef struct {
    const char *fichier;
    Categorie   categorie;
    float       confiance;       /* à 0,001 près */
    const char *etiquette;       /* présente parmi les étiquettes ; NULL : aucune étiquette */
    const char *justification;   /* morceau de la justification */
} CasFixture;

static const CasFixture CAS_FIXTURES[] = {
    { "cours.eml", CAT_COURS, 0.9f, "chapitre",
      "mots-cl\xC3\xA9s \xC2\xAB support \xC2\xBB, \xC2\xAB chapitre \xC2\xBB" },
    { "devoir.eml", CAT_DEVOIR, 0.923f, "compte rendu", "\xC2\xAB compte rendu \xC2\xBB" },
    { "examen.eml", CAT_EXAMEN, 0.864f, "convocation", "\xC2\xAB convocation \xC2\xBB" },
    { "administration.eml", CAT_ADMINISTRATION, 0.941f, "attestation",
      "exp\xC3\xA9" "diteur connu scolarite@\xE2\x80\xA6 + mots-cl\xC3\xA9s \xC2\xAB attestation \xC2\xBB" },
    { "club.eml", CAT_CLUB, 0.933f, "GDG", "nom de l'exp\xC3\xA9" "diteur \xC2\xAB GDG \xC2\xBB" },
    { "evenement.eml", CAT_EVENEMENT, 0.889f, "conf\xC3\xA9rence", "invitation .ics jointe" },
    { "opportunite.eml", CAT_OPPORTUNITE, 0.95f, "stage", "\xC2\xAB stage \xC2\xBB" },
    { "personnel.eml", CAT_PERSONNEL, 0.75f, NULL, "adresse personnelle gmail.com" },
    { "publicite.eml", CAT_PUBLICITE, 0.923f, "soldes", "d\xC3\xA9sabonnement" },
    { "inconnu.eml", CAT_INCONNU, 0.3f, NULL, "aucun" },
};
#define NB_CAS_FIXTURES (sizeof CAS_FIXTURES / sizeof CAS_FIXTURES[0])

static void test_regles_fixtures(void)
{
    size_t nb_regles = 0;
    const RegleClassement *regles = regles_par_defaut(&nb_regles);
    for (size_t i = 0; i < NB_CAS_FIXTURES; i++) {
        const CasFixture *cas = &CAS_FIXTURES[i];
        Email *e = charger_classement(cas->fichier);
        if (e == NULL)
            continue;
        Classification c;
        memset(&c, 0x5A, sizeof c);
        VERIFIER_EGAL_ENTIER(regles_classer(e, e->texte, 0, regles, nb_regles, &c), SM_OK);
        verifier_classification(&c);
        int ok = c.categorie == cas->categorie && PROCHE(c.confiance, cas->confiance) &&
                 (cas->etiquette == NULL ? c.nb_etiquettes == 0 : a_etiquette(&c, cas->etiquette)) &&
                 strstr(c.justification, cas->justification) != NULL;
        if (!ok)
            printf("    %s : %s %.3f \xC2\xAB %s \xC2\xBB\n", cas->fichier,
                   categorie_nom(c.categorie), (double)c.confiance,
                   memchr(c.justification, '\0', sizeof c.justification) ? c.justification : "?");
        VERIFIER_EGAL_ENTIER(c.categorie, cas->categorie);
        VERIFIER(PROCHE(c.confiance, cas->confiance));
        if (cas->etiquette == NULL)
            VERIFIER_EGAL_ENTIER(c.nb_etiquettes, 0);
        else
            VERIFIER(a_etiquette(&c, cas->etiquette));
        VERIFIER(strstr(c.justification, cas->justification) != NULL);
        email_liberer(e);
    }
}

/* F8 : un e-mail signalé par la sécurité est SUSPECT, même venant d'un expéditeur connu. */
static void test_regles_suspect(void)
{
    size_t nb = 0;
    const RegleClassement *regles = regles_par_defaut(&nb);
    Email *e = charger_classement("administration.eml");
    if (e == NULL)
        return;
    unsigned char declenchees[8];
    memset(declenchees, 7, sizeof declenchees);
    Classification c;
    memset(&c, 0x5A, sizeof c);
    VERIFIER_EGAL_ENTIER(regles_classer_detail(e, e->texte, 1, regles, nb, &c, declenchees), SM_OK);
    verifier_classification(&c);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_SUSPECT);
    VERIFIER(PROCHE(c.confiance, 1.0f));
    VERIFIER_EGAL_ENTIER(c.nb_etiquettes, 0);
    VERIFIER(strstr(c.justification, "s\xC3\xA9" "curit\xC3\xA9") != NULL);
    for (size_t i = 0; i < nb; i++)
        VERIFIER_EGAL_ENTIER(declenchees[i], 0);

    /* Même sans aucun champ ni règle. */
    Email vide;
    memset(&vide, 0, sizeof vide);
    VERIFIER_EGAL_ENTIER(regles_classer(&vide, NULL, 2, NULL, 0, &c), SM_OK);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_SUSPECT);
    email_liberer(e);
}

static void test_regles_inconnu(void)
{
    Email e;
    memset(&e, 0, sizeof e);
    Classification c;
    memset(&c, 0x5A, sizeof c);
    VERIFIER_EGAL_ENTIER(regles_classer(&e, NULL, 0, NULL, 0, &c), SM_OK);
    verifier_classification(&c);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_INCONNU);
    VERIFIER(PROCHE(c.confiance, 0.3f));
    VERIFIER_EGAL_ENTIER(c.nb_etiquettes, 0);

    c = classer("Quelqu'un", "q@exemple.tn", "Bonjour", "Merci pour votre message.", NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_INCONNU);
    VERIFIER(PROCHE(c.confiance, 0.3f));
}

/* ---------------------------------------------------------------------------------------------
 * Points et confiance
 * ------------------------------------------------------------------------------------------- */

/* §8 : expéditeur connu + mot-clé de la même catégorie : confiance d'au moins 0,9. */
static void test_regles_expediteur_et_mot_cle(void)
{
    const RegleClassement r[] = {
        { REGLE_CHAMP_EXPEDITEUR, "scolarite@supcom.tn", CAT_ADMINISTRATION },
    };
    /* ADMINISTRATION 6 + 2 + 1 = 9, EXAMEN 2 + 1 = 3 : la formule donne 0,8. */
    Classification c = classer(NULL, "SCOLARITE@SUPCOM.TN", "Calendrier des examens et attestation",
                               NULL, r, 1);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_ADMINISTRATION);
    VERIFIER(PROCHE(c.confiance, 0.9f));
    VERIFIER(strstr(c.justification, "scolarite@\xE2\x80\xA6") != NULL);
    VERIFIER(strstr(c.justification, "\xC2\xAB attestation \xC2\xBB") != NULL);
    VERIFIER(strstr(c.justification, "supcom.tn") != NULL);   /* domaine de l'école */

    /* Sans mot-clé : la formule seule (7 contre 1). */
    c = classer(NULL, "scolarite@supcom.tn", "Information importante", NULL, r, 1);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_ADMINISTRATION);
    VERIFIER(PROCHE(c.confiance, 0.875f));

    /* Un mot-clé d'une autre catégorie ne compte pas (7 contre 3). */
    c = classer(NULL, "scolarite@supcom.tn", "Calendrier des examens", NULL, r, 1);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_ADMINISTRATION);
    VERIFIER(PROCHE(c.confiance, 0.75f));

    /* Le mot-clé peut aussi être dans le texte. */
    c = classer(NULL, "scolarite@supcom.tn", "Information", "Les frais sont exigibles.", r, 1);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_ADMINISTRATION);
    VERIFIER(PROCHE(c.confiance, 0.9f));
}

/* « Règle très sûre » (§8) : une règle d'expéditeur et un mot-clé désignent la catégorie
 * retenue. Le drapeau ne se déduit pas de la confiance (beaucoup de mots-clés atteignent 0,9). */
static int tres_sure(const char *adresse, const char *objet, const char *texte, int suspect,
                     const RegleClassement *r, size_t nb, Categorie *cat)
{
    Email e;
    preparer(&e, NULL, adresse, objet);
    Classification c;
    unsigned char decl[4] = { 9, 9, 9, 9 };
    int sure = 42;
    VERIFIER_EGAL_ENTIER(regles_classer_sure(&e, texte, suspect, r, nb, &c, nb > 0 ? decl : NULL, &sure),
                         SM_OK);
    /* Même classement que regles_classer_detail. */
    Classification d;
    unsigned char decl2[4] = { 7, 7, 7, 7 };
    VERIFIER_EGAL_ENTIER(regles_classer_detail(&e, texte, suspect, r, nb, &d, nb > 0 ? decl2 : NULL), SM_OK);
    VERIFIER_EGAL_ENTIER(c.categorie, d.categorie);
    VERIFIER(c.confiance == d.confiance);
    VERIFIER_EGAL_TEXTE(c.justification, d.justification);
    VERIFIER(nb == 0 || memcmp(decl, decl2, nb) == 0);
    if (cat != NULL)
        *cat = c.categorie;
    return sure;
}

static void test_regles_tres_sure(void)
{
    const RegleClassement r[] = {
        { REGLE_CHAMP_EXPEDITEUR, "scolarite@supcom.tn", CAT_ADMINISTRATION },
    };
    Categorie cat;
    VERIFIER_EGAL_ENTIER(tres_sure("scolarite@supcom.tn", "Attestation", NULL, 0, r, 1, &cat), 1);
    VERIFIER_EGAL_ENTIER(cat, CAT_ADMINISTRATION);
    VERIFIER_EGAL_ENTIER(tres_sure("scolarite@supcom.tn", "Information", "Les frais sont exigibles.", 0, r, 1,
                                   &cat), 1);
    /* Expéditeur connu sans mot-clé, ou mot-clé d'une autre catégorie : pas très sûre. */
    VERIFIER_EGAL_ENTIER(tres_sure("scolarite@supcom.tn", "Information importante", NULL, 0, r, 1, &cat), 0);
    VERIFIER_EGAL_ENTIER(tres_sure("scolarite@supcom.tn", "Calendrier des examens", NULL, 0, r, 1, &cat), 0);
    VERIFIER_EGAL_ENTIER(cat, CAT_ADMINISTRATION);
    /* Beaucoup de mots-clés sans règle d'expéditeur : confiance 0,95, mais pas très sûre. */
    VERIFIER_EGAL_ENTIER(tres_sure("a@exemple.tn", "Stage PFE : offre, candidature, recrutement",
                                   "stage pfe offre candidature recrutement internship job", 0, NULL, 0, &cat), 0);
    VERIFIER_EGAL_ENTIER(cat, CAT_OPPORTUNITE);
    /* Suspect : SUSPECT, jamais « très sûre ». */
    VERIFIER_EGAL_ENTIER(tres_sure("scolarite@supcom.tn", "Attestation", NULL, 1, r, 1, &cat), 0);
    VERIFIER_EGAL_ENTIER(cat, CAT_SUSPECT);
    /* Aucun indice. */
    VERIFIER_EGAL_ENTIER(tres_sure("a@exemple.tn", "Bonjour", NULL, 0, NULL, 0, &cat), 0);
    VERIFIER_EGAL_ENTIER(cat, CAT_INCONNU);

    /* tres_sure NULL accepté ; arguments invalides : SM_ERR_ARGUMENT. */
    Email e;
    preparer(&e, NULL, "scolarite@supcom.tn", "Attestation");
    Classification c;
    VERIFIER_EGAL_ENTIER(regles_classer_sure(&e, NULL, 0, r, 1, &c, NULL, NULL), SM_OK);
    int sure = 5;
    VERIFIER_EGAL_ENTIER(regles_classer_sure(NULL, NULL, 0, r, 1, &c, NULL, &sure), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(sure, 0);
}

static void test_regles_confiance(void)
{
    /* EXAMEN 2 contre 0 : 0,5 + 0,5 × 2/3. */
    Classification c = classer(NULL, "a@exemple.tn", "Examen", NULL, NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_EXAMEN);
    VERIFIER(PROCHE(c.confiance, 0.8333f));

    /* Égalité (même force : un mot-clé dans l'objet chacune) : la première catégorie de
     * l'énumération, confiance 0,5. */
    c = classer(NULL, "a@exemple.tn", "Stage et soldes", NULL, NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_OPPORTUNITE);
    VERIFIER(PROCHE(c.confiance, 0.5f));

    /* Plafond 0,95. */
    c = classer(NULL, "a@exemple.tn", "Stage PFE : offre, candidature, recrutement",
                "stage pfe offre candidature recrutement internship job", NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_OPPORTUNITE);
    VERIFIER(PROCHE(c.confiance, 0.95f));

    /* Texte seul : 1 point. */
    c = classer(NULL, "a@exemple.tn", "", "Le hackathon commence samedi.", NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_EVENEMENT);
    VERIFIER(PROCHE(c.confiance, 0.75f));
}

/* ---------------------------------------------------------------------------------------------
 * Comparaison des mots
 * ------------------------------------------------------------------------------------------- */

static void test_regles_accents_casse(void)
{
    Classification c = classer(NULL, "a@exemple.tn", "CONTR\xC3\x94LE CONTINU", NULL, NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_EXAMEN);
    VERIFIER(a_etiquette(&c, "contr\xC3\xB4le"));     /* l'étiquette garde ses accents */
    VERIFIER_EGAL_ENTIER(categorie_objet("controle de mi-parcours"), CAT_EXAMEN);
    VERIFIER_EGAL_ENTIER(categorie_objet("\xC3\x89V\xC3\x89NEMENT"), CAT_EVENEMENT);
    VERIFIER_EGAL_ENTIER(categorie_objet("\xC3\x89v\xC3\xA8nement"), CAT_EVENEMENT);
    VERIFIER_EGAL_ENTIER(categorie_objet("evenement"), CAT_EVENEMENT);
    /* Accents combinants (forme décomposée). */
    VERIFIER_EGAL_ENTIER(categorie_objet("e\xCC\x81ve\xCC\x81nement"), CAT_EVENEMENT);
    /* Caractères invisibles : espace sans chasse, trait d'union conditionnel. */
    VERIFIER_EGAL_ENTIER(categorie_objet("co\xE2\x80\x8Burs"), CAT_COURS);
    VERIFIER_EGAL_ENTIER(categorie_objet("s\xC3\xA9mi\xC2\xADnaire"), CAT_EVENEMENT);
    /* Pleine chasse. */
    VERIFIER_EGAL_ENTIER(categorie_objet("\xEF\xBC\xA3\xEF\xBC\xAF\xEF\xBC\xB5\xEF\xBC\xB2\xEF\xBC\xB3"),
                         CAT_COURS);
    /* Espace insécable et apostrophe typographique. */
    c = classer(NULL, "a@exemple.tn", "Date\xC2\xA0limite", NULL, NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_DEVOIR);
    VERIFIER(a_etiquette(&c, "date limite"));
    VERIFIER_EGAL_ENTIER(categorie_objet("Bourse d\xE2\x80\x99\xC3\xA9tudes"), CAT_OPPORTUNITE);
    /* Lettres et chiffres collés, pluriels. */
    VERIFIER_EGAL_ENTIER(categorie_objet("TP3"), CAT_DEVOIR);
    VERIFIER_EGAL_ENTIER(categorie_objet("DS2 d'analyse"), CAT_EXAMEN);
    VERIFIER_EGAL_ENTIER(categorie_objet("Examens"), CAT_EXAMEN);
    VERIFIER_EGAL_ENTIER(categorie_objet("Mini-projets"), CAT_DEVOIR);
    c = classer(NULL, "a@exemple.tn", "Comptes rendus", NULL, NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_DEVOIR);
    VERIFIER(a_etiquette(&c, "compte rendu"));
    /* Une règle mot_cle se compare de la même façon. */
    const RegleClassement r[] = { { REGLE_CHAMP_MOT_CLE, "R\xC3\xA9union du BDE", CAT_CLUB } };
    c = classer(NULL, "a@exemple.tn", "REUNION DU BDE", NULL, r, 1);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_CLUB);
    VERIFIER(a_etiquette(&c, "R\xC3\xA9union du BDE"));
}

static void test_regles_mots_entiers(void)
{
    VERIFIER_EGAL_ENTIER(categorie_objet("Parcours"), CAT_INCONNU);
    VERIFIER_EGAL_ENTIER(categorie_objet("Recours gracieux"), CAT_INCONNU);
    VERIFIER_EGAL_ENTIER(categorie_objet("Concours national"), CAT_OPPORTUNITE);
    VERIFIER_EGAL_ENTIER(categorie_objet("TPE innovantes"), CAT_INCONNU);
    VERIFIER_EGAL_ENTIER(categorie_objet("Clubhouse"), CAT_INCONNU);
    VERIFIER_EGAL_ENTIER(categorie_objet("examinateur"), CAT_INCONNU);
    VERIFIER_EGAL_ENTIER(categorie_objet("Ressources"), CAT_INCONNU);
}

/* Le plus long mot-clé l'emporte à une position donnée. */
static void test_regles_plus_long(void)
{
    Classification c = classer(NULL, "a@exemple.tn", "Emploi du temps du semestre 2", NULL, NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_ADMINISTRATION);
    VERIFIER(PROCHE(c.confiance, 0.8333f));
    VERIFIER_EGAL_ENTIER(c.nb_etiquettes, 1);
    VERIFIER(a_etiquette(&c, "emploi du temps"));

    c = classer(NULL, "a@exemple.tn", "Devoir surveill\xC3\xA9 de physique", NULL, NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_EXAMEN);
    VERIFIER_EGAL_ENTIER(c.nb_etiquettes, 1);
    VERIFIER(a_etiquette(&c, "devoir surveill\xC3\xA9"));

    VERIFIER_EGAL_ENTIER(categorie_objet("Offre sp\xC3\xA9" "ciale"), CAT_PUBLICITE);
    VERIFIER_EGAL_ENTIER(categorie_objet("Bourse d'\xC3\xA9tudes \xC3\xA0 l'\xC3\xA9tranger"),
                         CAT_OPPORTUNITE);
    c = classer(NULL, "a@exemple.tn", "S\xC3\xA9" "ance de cours annul\xC3\xA9" "e", NULL, NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_COURS);
    VERIFIER(a_etiquette(&c, "s\xC3\xA9" "ance de cours"));
}

/* Mots-clés qui se recouvrent : à chaque position, le plus long ; ses mots sont consommés. */
static void test_regles_chevauchements(void)
{
    const RegleClassement r[] = {
        { REGLE_CHAMP_MOT_CLE, "alpha beta gamma", CAT_CLUB },
        { REGLE_CHAMP_MOT_CLE, "alpha beta", CAT_PERSONNEL },
        { REGLE_CHAMP_MOT_CLE, "beta delta", CAT_COURS },
        { REGLE_CHAMP_MOT_CLE, "omega", CAT_DEVOIR },
    };
    const size_t nb = sizeof r / sizeof r[0];
    Classification c = classer(NULL, "a@exemple.tn", "alpha beta gamma", NULL, r, nb);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_CLUB);
    VERIFIER_EGAL_ENTIER(c.nb_etiquettes, 1);
    c = classer(NULL, "a@exemple.tn", "alpha beta omega", NULL, r, nb);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_DEVOIR);   /* DEVOIR 2, PERSONNEL 2 : DEVOIR d'abord */
    VERIFIER(a_etiquette(&c, "alpha beta"));
    c = classer(NULL, "a@exemple.tn", "alpha alpha beta gamma", NULL, r, nb);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_CLUB);
    VERIFIER_EGAL_ENTIER(c.nb_etiquettes, 1);
    /* « alpha beta » consomme « beta » : « beta delta » n'est pas trouvé. */
    c = classer(NULL, "a@exemple.tn", "alpha beta delta", NULL, r, nb);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_PERSONNEL);
    VERIFIER_EGAL_ENTIER(c.nb_etiquettes, 1);
    c = classer(NULL, "a@exemple.tn", "beta delta alpha", NULL, r, nb);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_COURS);
    VERIFIER_EGAL_ENTIER(classer(NULL, "a@exemple.tn", "alpha", NULL, r, nb).categorie, CAT_INCONNU);
    VERIFIER_EGAL_ENTIER(classer(NULL, "a@exemple.tn", "gamma beta", NULL, r, nb).categorie, CAT_INCONNU);

    /* Au plus REGLES_MOT_CLE_MOTS_MAX mots par règle mot_cle. */
    char mots[REGLES_MOT_CLE_OCTETS];
    size_t n = 0;
    for (int i = 0; i <= REGLES_MOT_CLE_MOTS_MAX; i++)
        n += (size_t)snprintf(mots + n, sizeof mots - n, "%sm", i > 0 ? " " : "");
    const RegleClassement trop[] = { { REGLE_CHAMP_MOT_CLE, mots, CAT_CLUB } };
    VERIFIER_EGAL_ENTIER(classer(NULL, "a@exemple.tn", mots, NULL, trop, 1).categorie, CAT_INCONNU);
    mots[n - 2] = '\0';   /* un mot de moins : la règle est prise */
    VERIFIER_EGAL_ENTIER(classer(NULL, "a@exemple.tn", mots, NULL, trop, 1).categorie, CAT_CLUB);
}

static void test_regles_expressions_neutres(void)
{
    VERIFIER_EGAL_ENTIER(categorie_objet("Bonne journ\xC3\xA9" "e"), CAT_INCONNU);
    Classification c = classer(NULL, "a@exemple.tn", "Rappel",
                               "Au cours de la semaine prochaine, merci de v\xC3\xA9rifier vos "
                               "coordonn\xC3\xA9" "es. Bonne lecture \xC3\xA0 tous.", NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_INCONNU);
    c = classer(NULL, "a@exemple.tn", "Rappel",
                "Bonne journ\xC3\xA9" "e et rendez-vous \xC3\xA0 la journ\xC3\xA9" "e portes ouvertes.",
                NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_EVENEMENT);
    VERIFIER(a_etiquette(&c, "journ\xC3\xA9" "e"));
}

/* Un mot-clé répété ne compte qu'une fois par champ. */
static void test_regles_une_fois_par_champ(void)
{
    Classification c = classer(NULL, "a@exemple.tn", "Stage", "gratuit gratuit GRATUIT gratuit gratuits",
                               NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_OPPORTUNITE);
    VERIFIER(PROCHE(c.confiance, 0.6667f));
}

/* ---------------------------------------------------------------------------------------------
 * Règles et structure
 * ------------------------------------------------------------------------------------------- */

static void test_regles_domaine(void)
{
    const RegleClassement r[] = { { REGLE_CHAMP_DOMAINE, "telnova.tn", CAT_OPPORTUNITE } };
    Classification c = classer(NULL, "rh@mail.telnova.tn", "Bonjour", NULL, r, 1);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_OPPORTUNITE);
    VERIFIER(PROCHE(c.confiance, 0.875f));
    VERIFIER(strstr(c.justification, "domaine connu telnova.tn") != NULL);
    VERIFIER_EGAL_ENTIER(classer(NULL, "rh@nontelnova.tn", "Bonjour", NULL, r, 1).categorie,
                         CAT_INCONNU);
    VERIFIER_EGAL_ENTIER(classer(NULL, "rh@telnova.tn.exemple.com", "Bonjour", NULL, r, 1).categorie,
                         CAT_INCONNU);
    const RegleClassement r2[] = { { REGLE_CHAMP_DOMAINE, " @TelNova.TN ", CAT_OPPORTUNITE } };
    VERIFIER_EGAL_ENTIER(classer(NULL, "rh@telnova.tn", "Bonjour", NULL, r2, 1).categorie,
                         CAT_OPPORTUNITE);

    /* Domaine de l'école (intégré) : +1 à COURS, DEVOIR, EXAMEN et ADMINISTRATION. */
    c = classer(NULL, "prof@etudiant.supcom.tn", "Chapitre 2", NULL, NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_COURS);
    VERIFIER(PROCHE(c.confiance, 0.75f));
    c = classer(NULL, "prof@supcom.tn.exemple.com", "Chapitre 2", NULL, NULL, 0);
    VERIFIER(PROCHE(c.confiance, 0.8333f));
    /* Seul indice : égalité entre les quatre, COURS à 0,5 (à vérifier). */
    c = classer(NULL, "info@supcom.tn", "Information", NULL, NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_COURS);
    VERIFIER(PROCHE(c.confiance, 0.5f));
    /* Une règle de domaine sans catégorie donne le même bonus. */
    const RegleClassement r3[] = { { REGLE_CHAMP_DOMAINE, "ecole.tn", CAT_INCONNU } };
    c = classer(NULL, "x@ecole.tn", "Chapitre", NULL, r3, 1);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_COURS);
    VERIFIER(PROCHE(c.confiance, 0.75f));

    /* Domaine pris dans l'adresse quand Email.domaine manque. */
    Email e;
    preparer(&e, NULL, "rh@telnova.tn", "Bonjour");
    e.domaine = NULL;
    VERIFIER_EGAL_ENTIER(regles_classer(&e, NULL, 0, r, 1, &c), SM_OK);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_OPPORTUNITE);
}

/* Règle mot_cle cherchée dans le nom affiché de l'expéditeur (+3). */
static void test_regles_nom_expediteur(void)
{
    size_t nb = 0;
    const RegleClassement *defaut = regles_par_defaut(&nb);
    Classification c = classer("ENACTUS SUP'COM", "enactus.supcom@gmail.com",
                               "R\xC3\xA9union jeudi", NULL, defaut, nb);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_CLUB);
    VERIFIER(PROCHE(c.confiance, 0.875f));
    VERIFIER(strstr(c.justification, "\xC2\xAB ENACTUS \xC2\xBB") != NULL);
    /* Sans la règle : adresse personnelle. */
    VERIFIER_EGAL_ENTIER(classer("ENACTUS SUP'COM", "enactus.supcom@gmail.com",
                                 "R\xC3\xA9union jeudi", NULL, NULL, 0).categorie, CAT_PERSONNEL);
    /* Les mots-clés intégrés ne sont pas cherchés dans le nom affiché. */
    VERIFIER_EGAL_ENTIER(classer("Club Robotique", "robot@exemple.tn", "Bonjour", NULL, NULL, 0)
                         .categorie, CAT_INCONNU);
    /* Règle mot_cle et mot-clé intégré identiques : comptés une seule fois (CLUB 2, OPPORTUNITÉ 2
     * → égalité, CLUB d'abord ; un double compte donnerait 4 contre 2). */
    c = classer(NULL, "a@exemple.tn", "IEEE stage", NULL, defaut, nb);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_CLUB);
    VERIFIER(PROCHE(c.confiance, 0.5f));
    VERIFIER(a_etiquette(&c, "IEEE"));
    VERIFIER(!a_etiquette(&c, "ieee"));
}

static void test_regles_structure(void)
{
    /* En-tête List-Unsubscribe seul. */
    const char *eml = "From: Lettre <info@exemple.tn>\r\nSubject: Bonjour\r\n"
                      "List-Unsubscribe: <mailto:sortie@exemple.tn>\r\n\r\nTexte\r\n";
    Email *e = NULL;
    VERIFIER_EGAL_ENTIER(mime_analyser((const unsigned char *)eml, strlen(eml), &e), SM_OK);
    Classification c;
    if (e != NULL) {
        VERIFIER_EGAL_ENTIER(regles_classer(e, e->texte, 0, NULL, 0, &c), SM_OK);
        verifier_classification(&c);
        VERIFIER_EGAL_ENTIER(c.categorie, CAT_PUBLICITE);
        VERIFIER(PROCHE(c.confiance, 0.875f));
        VERIFIER(strstr(c.justification, "d\xC3\xA9sabonnement") != NULL);
        email_liberer(e);
    }
    /* « unsubscribe » dans le texte : mot-clé (+1) et structure (+3). */
    c = classer(NULL, "a@exemple.tn", "News", "To unsubscribe, reply STOP.", NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_PUBLICITE);
    VERIFIER(PROCHE(c.confiance, 0.9f));

    /* Pièce .ics, ou de type text/calendar. */
    PieceJointe pieces[2];
    memset(pieces, 0, sizeof pieces);
    pieces[0].nom = (char *)"Invitation.ICS";
    pieces[0].type_declare = (char *)"application/octet-stream";
    Email m;
    preparer(&m, NULL, "a@exemple.tn", "Bonjour");
    m.pieces = pieces;
    m.nb_pieces = 1;
    VERIFIER_EGAL_ENTIER(regles_classer(&m, NULL, 0, NULL, 0, &c), SM_OK);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_EVENEMENT);
    VERIFIER(PROCHE(c.confiance, 0.8333f));
    VERIFIER(strstr(c.justification, "invitation .ics jointe") != NULL);
    pieces[0].nom = (char *)"sans_nom_1";
    pieces[0].type_declare = (char *)"text/calendar";
    VERIFIER_EGAL_ENTIER(regles_classer(&m, NULL, 0, NULL, 0, &c), SM_OK);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_EVENEMENT);
    pieces[0].nom = (char *)"notes.ics.pdf";
    pieces[0].type_declare = (char *)"application/pdf";
    VERIFIER_EGAL_ENTIER(regles_classer(&m, NULL, 0, NULL, 0, &c), SM_OK);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_INCONNU);

    /* Adresses personnelles. */
    static const char *const PERSO[] = { "x@gmail.com", "x@GMAIL.COM", "x@yahoo.fr", "x@yahoo.co.uk",
                                         "x@hotmail.com", "x@outlook.fr" };
    for (size_t i = 0; i < sizeof PERSO / sizeof PERSO[0]; i++) {
        c = classer(NULL, PERSO[i], "Coucou", NULL, NULL, 0);
        VERIFIER_EGAL_ENTIER(c.categorie, CAT_PERSONNEL);
        VERIFIER(PROCHE(c.confiance, 0.75f));
    }
    static const char *const PAS_PERSO[] = { "x@gmail.com.exemple.tn", "x@notyahoo.fr", "x@yahoo",
                                             "x@mail.hotmail.com", "x@outlook.", "sans-arobase" };
    for (size_t i = 0; i < sizeof PAS_PERSO / sizeof PAS_PERSO[0]; i++)
        VERIFIER_EGAL_ENTIER(classer(NULL, PAS_PERSO[i], "Coucou", NULL, NULL, 0).categorie,
                             CAT_INCONNU);
    /* Un autre indice l'emporte sur l'adresse personnelle. */
    VERIFIER_EGAL_ENTIER(classer(NULL, "x@gmail.com", "Offre de stage", NULL, NULL, 0).categorie,
                         CAT_OPPORTUNITE);
}

static void test_regles_etiquettes(void)
{
    /* Six mots-clés d'EXAMEN : cinq étiquettes, toutes d'EXAMEN. */
    Classification c = classer(NULL, "a@exemple.tn",
                               "Examen, convocation, rattrapage, contr\xC3\xB4le, partiel, \xC3\xA9preuve",
                               "stage", NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_EXAMEN);
    VERIFIER_EGAL_ENTIER(c.nb_etiquettes, CLASSIFICATION_ETIQUETTES_MAX);
    VERIFIER(!a_etiquette(&c, "stage"));

    /* Catégorie retenue d'abord (même plus faible un à un), puis les autres. */
    c = classer(NULL, "a@exemple.tn", "Stage", "examen convocation rattrapage", NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_EXAMEN);   /* 3 contre 2 */
    VERIFIER_EGAL_ENTIER(c.nb_etiquettes, 4);
    VERIFIER_EGAL_TEXTE(c.etiquettes[0], "examen");
    VERIFIER_EGAL_TEXTE(c.etiquettes[1], "convocation");
    VERIFIER_EGAL_TEXTE(c.etiquettes[2], "rattrapage");
    VERIFIER_EGAL_TEXTE(c.etiquettes[3], "stage");

    /* Les plus forts en tête. */
    c = classer(NULL, "a@exemple.tn", "Rattrapage", "examen et rattrapage", NULL, 0);
    VERIFIER_EGAL_ENTIER(c.nb_etiquettes, 2);
    VERIFIER_EGAL_TEXTE(c.etiquettes[0], "rattrapage");
    VERIFIER_EGAL_TEXTE(c.etiquettes[1], "examen");

    /* « % » est un mot-clé. */
    c = classer(NULL, "a@exemple.tn", "-50 % sur tout", NULL, NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_PUBLICITE);
    VERIFIER(a_etiquette(&c, "%"));

    /* Étiquette trop longue : coupée à 31 octets sans couper de caractère. */
    const RegleClassement r[] = {
        { REGLE_CHAMP_MOT_CLE, "\xC3\xA9t\xC3\xA9 \xC3\xA9t\xC3\xA9 \xC3\xA9t\xC3\xA9 "
                               "\xC3\xA9t\xC3\xA9 \xC3\xA9t\xC3\xA9 \xC3\xA9t\xC3\xA9", CAT_CLUB },
    };
    c = classer(NULL, "a@exemple.tn", "\xC3\x89T\xC3\x89 \xC3\x89T\xC3\x89 \xC3\x89T\xC3\x89 "
                "\xC3\x89T\xC3\x89 \xC3\x89T\xC3\x89 \xC3\x89T\xC3\x89", NULL, r, 1);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_CLUB);
    VERIFIER_EGAL_ENTIER(c.nb_etiquettes, 1);
    VERIFIER(strlen(c.etiquettes[0]) <= CLASSIFICATION_ETIQUETTE_OCTETS - 1);
    VERIFIER(strncmp(c.etiquettes[0], "\xC3\xA9t\xC3\xA9 ", 6) == 0);
}

/* Justification : 120 points de code au plus, même avec des valeurs de règles très longues. */
static void test_regles_justification_120(void)
{
    char longue[400];
    size_t n = 0;
    for (int i = 0; i < 60; i++) {
        memcpy(longue + n, "\xC3\xA9", 2);
        n += 2;
    }
    memcpy(longue + n, "@supcom.tn", 11);
    const RegleClassement r[] = {
        { REGLE_CHAMP_EXPEDITEUR, longue, CAT_ADMINISTRATION },
        { REGLE_CHAMP_DOMAINE, "supcom.tn", CAT_ADMINISTRATION },
        { REGLE_CHAMP_MOT_CLE, "r\xC3\xA9inscription administrative d\xC3\xA9" "finitive", CAT_ADMINISTRATION },
        { REGLE_CHAMP_MOT_CLE, "proc\xC3\xA9" "dure de r\xC3\xA9int\xC3\xA9gration", CAT_ADMINISTRATION },
        { REGLE_CHAMP_MOT_CLE, "dossier de demande", CAT_ADMINISTRATION },
        { REGLE_CHAMP_MOT_CLE, "Service", CAT_ADMINISTRATION },
    };
    Classification c = classer("Service", longue,
                               "R\xC3\xA9inscription administrative d\xC3\xA9" "finitive, attestation",
                               "Proc\xC3\xA9" "dure de r\xC3\xA9int\xC3\xA9gration, dossier de demande, "
                               "frais, scolarit\xC3\xA9", r, sizeof r / sizeof r[0]);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_ADMINISTRATION);
    VERIFIER(utf8_compter_points(c.justification) <= CLASSIFICATION_JUSTIFICATION_POINTS);
    VERIFIER(strstr(c.justification, "exp\xC3\xA9" "diteur connu") == c.justification);
    /* Coupée : elle finit par une espace et « … » (la citation de l'expéditeur contient aussi des
     * « … », qui ne prouvent pas la coupe). */
    size_t lg = strlen(c.justification);
    VERIFIER(lg >= 4 && strcmp(c.justification + lg - 4, " \xE2\x80\xA6") == 0);
    VERIFIER(PROCHE(c.confiance, 0.95f));
}

/* Jamais de lien ni d'adresse complète, dans la justification comme dans les étiquettes. */
static void test_regles_sans_lien(void)
{
    const RegleClassement r[] = {
        { REGLE_CHAMP_EXPEDITEUR, "https://piege@exemple.tn", CAT_PUBLICITE },
        { REGLE_CHAMP_MOT_CLE, "www.promo-exemple.com", CAT_PUBLICITE },
        { REGLE_CHAMP_MOT_CLE, "HTTP://bonplan", CAT_PUBLICITE },
        { REGLE_CHAMP_MOT_CLE, "contact@promo.tn", CAT_PUBLICITE },
        { REGLE_CHAMP_MOT_CLE, "mailto:offres", CAT_PUBLICITE },
        { REGLE_CHAMP_MOT_CLE, "pro\x01mo", CAT_PUBLICITE },
        { REGLE_CHAMP_DOMAINE, "www.exemple.tn", CAT_PUBLICITE },
    };
    Classification c = classer("www.promo-exemple.com", "https://piege@exemple.tn",
                               "Visitez www.promo-exemple.com",
                               "contact@promo.tn http://bonplan mailto:offres pro mo", r,
                               sizeof r / sizeof r[0]);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_PUBLICITE);
    VERIFIER_EGAL_ENTIER(c.nb_etiquettes, 0);
    VERIFIER(strstr(c.justification, "exp\xC3\xA9" "diteur connu") != NULL);

    c = classer(NULL, "x@www.exemple.tn", "Bonjour", NULL, r, sizeof r / sizeof r[0]);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_PUBLICITE);
    VERIFIER_EGAL_TEXTE(c.justification, "domaine connu");

    /* Seul indice : un mot-clé qu'on ne peut pas citer. */
    c = classer(NULL, "y@exemple.tn", "Visitez www.promo-exemple.com", NULL, r + 1, 1);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_PUBLICITE);
    VERIFIER_EGAL_TEXTE(c.justification, "mot-cl\xC3\xA9 d'une r\xC3\xA8gle");
}

static void test_regles_declenchees(void)
{
    const RegleClassement r[] = {
        { REGLE_CHAMP_EXPEDITEUR, "scolarite@supcom.tn", CAT_ADMINISTRATION },
        { REGLE_CHAMP_DOMAINE, "supcom.tn", CAT_INCONNU },
        { REGLE_CHAMP_MOT_CLE, "attestation", CAT_ADMINISTRATION },
        { REGLE_CHAMP_MOT_CLE, "GDG", CAT_CLUB },
        { REGLE_CHAMP_DOMAINE, "exemple.tn", CAT_CLUB },
        { "inconnu", "attestation", CAT_ADMINISTRATION },
        { REGLE_CHAMP_MOT_CLE, "frais", CAT_ADMINISTRATION },
        { REGLE_CHAMP_EXPEDITEUR, "scolarite@supcom.tn", CAT_CLUB },
    };
    const size_t nb = sizeof r / sizeof r[0];
    unsigned char d[8];
    memset(d, 7, sizeof d);
    Email e;
    preparer(&e, "GDG", "scolarite@supcom.tn", "Attestation");
    Classification c;
    VERIFIER_EGAL_ENTIER(regles_classer_detail(&e, NULL, 0, r, nb, &c, d), SM_OK);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_ADMINISTRATION);   /* 6+2+1 contre 6+3 */
    static const unsigned char ATTENDU[8] = { 1, 1, 1, 0, 0, 0, 0, 0 };
    VERIFIER_EGAL_OCTETS(d, sizeof d, ATTENDU, sizeof ATTENDU);
}

/* ---------------------------------------------------------------------------------------------
 * Revue de la phase 3 : pluriels (décision R6), mots de l'école, « % », égalités
 * ------------------------------------------------------------------------------------------- */

/* R6 : les mots-clés ne perdent jamais leur s ou x final ; un mot du texte est cherché tel quel,
 * puis sans son s ou x final s'il a au moins 4 lettres. */
static void test_regles_pluriels(void)
{
    size_t nb = 0;
    const RegleClassement *defaut = regles_par_defaut(&nb);

    /* « ML » (cours d'apprentissage automatique) n'est pas le club « MLS ». */
    Classification c = classer("Sami Trabelsi", "s.trabelsi@supcom.tn", "[ML] Notebook de la s\xC3\xA9" "ance 3",
                               "Bonjour, voici le notebook Jupyter de la s\xC3\xA9" "ance 3 de ML.", defaut, nb);
    VERIFIER(c.categorie != CAT_CLUB);
    VERIFIER(!a_etiquette(&c, "MLS"));
    VERIFIER(c.confiance < 0.6f);
    c = classer(NULL, "prof@supcom.tn", "S\xC3\xA9" "ance ML annul\xC3\xA9" "e", NULL, defaut, nb);
    VERIFIER(c.categorie != CAT_CLUB);
    c = classer(NULL, "a@exemple.tn", "R\xC3\xA9union MLS", NULL, defaut, nb);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_CLUB);
    VERIFIER(a_etiquette(&c, "MLS"));
    /* Une règle mot_cle garde son s : « news » ne trouve pas « new ». */
    const RegleClassement news[] = { { REGLE_CHAMP_MOT_CLE, "news", CAT_CLUB } };
    VERIFIER_EGAL_ENTIER(classer(NULL, "a@exemple.tn", "New schedule", NULL, news, 1).categorie, CAT_INCONNU);
    VERIFIER_EGAL_ENTIER(classer(NULL, "a@exemple.tn", "Club news", NULL, news, 1).categorie, CAT_CLUB);

    /* Mot-clé intégré : « cours » ne trouve pas « cour », « soldes » ne trouve pas « solde ». */
    VERIFIER_EGAL_ENTIER(categorie_objet("Cour d'honneur ferm\xC3\xA9" "e"), CAT_INCONNU);
    VERIFIER_EGAL_ENTIER(categorie_objet("Solde de votre compte"), CAT_INCONNU);
    VERIFIER_EGAL_ENTIER(categorie_objet("Soldes d'hiver"), CAT_PUBLICITE);
    /* « aux cours de » n'est pas l'expression neutre « au cours de ». */
    c = classer(NULL, "a@exemple.tn", "Rappel", "Pr\xC3\xA9sence obligatoire aux cours de lundi.", NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_COURS);
    VERIFIER(PROCHE(c.confiance, 0.75f));

    /* Mots de 3 lettres ou moins : jamais raccourcis ; TPs, TDs et DSs sont des mots-clés. */
    VERIFIER_EGAL_ENTIER(categorie_objet("Bus de 8 h"), CAT_INCONNU);
    VERIFIER_EGAL_ENTIER(categorie_objet("TPs de r\xC3\xA9seaux"), CAT_DEVOIR);
    VERIFIER_EGAL_ENTIER(categorie_objet("TDs d'analyse"), CAT_COURS);
    VERIFIER_EGAL_ENTIER(categorie_objet("DSs du semestre"), CAT_EXAMEN);
    /* 4 lettres ou plus : forme écrite d'abord, puis sans le s ou x final, mot après mot. */
    VERIFIER_EGAL_ENTIER(categorie_objet("Jobs d'\xC3\xA9t\xC3\xA9"), CAT_OPPORTUNITE);
    VERIFIER_EGAL_ENTIER(categorie_objet("Slides du chapitre"), CAT_COURS);
    VERIFIER_EGAL_ENTIER(categorie_objet("Slide 12"), CAT_COURS);
    VERIFIER_EGAL_ENTIER(categorie_objet("Diapositive 3"), CAT_COURS);
    const RegleClassement robot[] = { { REGLE_CHAMP_MOT_CLE, "atelier robotique", CAT_CLUB } };
    c = classer(NULL, "a@exemple.tn", "Ateliers robotiques", NULL, robot, 1);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_CLUB);
    VERIFIER(a_etiquette(&c, "atelier robotique"));
    /* Forme écrite sans suite (« examens » commence la règle « examens blancs », sans « blancs »
     * après) : la forme sans s est quand même essayée. */
    const RegleClassement blancs[] = { { REGLE_CHAMP_MOT_CLE, "examens blancs", CAT_ADMINISTRATION } };
    c = classer(NULL, "a@exemple.tn", "Examens du semestre", NULL, blancs, 1);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_EXAMEN);
    VERIFIER(a_etiquette(&c, "examen"));
    c = classer(NULL, "a@exemple.tn", "Examens blancs", NULL, blancs, 1);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_ADMINISTRATION);
    VERIFIER(!a_etiquette(&c, "examen"));

    /* « faire les courses » (commissions) n'est pas un cours. */
    c = classer("Yasmine", "yasmine.b@gmail.com", "Ce soir", "On va faire les courses ce soir.", defaut, nb);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_PERSONNEL);
}

/* Mots-clés de l'annexe qui ont un autre sens à SUP'COM : promotion (année), PFE (soutenance,
 * rapport), remise (des diplômes). */
static void test_regles_mots_ecole(void)
{
    size_t nb = 0;
    const RegleClassement *defaut = regles_par_defaut(&nb);

    Classification c = classer(NULL, "direction.etudes@supcom.tn", "Information \xC3\xA0 toute la promotion INDP3",
                               NULL, defaut, nb);
    VERIFIER(c.categorie != CAT_PUBLICITE);
    VERIFIER(!a_etiquette(&c, "promotion"));
    c = classer("BDE", "bde@supcom.tn", "Photo de promotion", NULL, defaut, nb);
    VERIFIER(c.categorie != CAT_PUBLICITE);
    VERIFIER_EGAL_ENTIER(categorie_objet("Promo de la semaine"), CAT_INCONNU);
    VERIFIER_EGAL_ENTIER(categorie_objet("Promotion 2026"), CAT_INCONNU);

    /* Soutenances de PFE : EXAMEN ; rapport de PFE : DEVOIR (3 contre 1 : 0,75). */
    c = classer(NULL, "direction.etudes@supcom.tn", "Planning des soutenances de PFE", NULL, defaut, nb);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_EXAMEN);
    VERIFIER(PROCHE(c.confiance, 0.75f));
    VERIFIER(a_etiquette(&c, "soutenance de pfe"));
    c = classer(NULL, "direction.etudes@supcom.tn", "D\xC3\xA9p\xC3\xB4t du rapport de PFE", NULL, defaut, nb);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_DEVOIR);
    VERIFIER(PROCHE(c.confiance, 0.75f));
    VERIFIER(a_etiquette(&c, "rapport de pfe"));
    /* Sans préposition, comme dans beaucoup d'objets. */
    VERIFIER_EGAL_ENTIER(categorie_objet("Planning soutenance PFE"), CAT_EXAMEN);
    VERIFIER_EGAL_ENTIER(categorie_objet("Rapports PFE : d\xC3\xA9p\xC3\xB4t"), CAT_DEVOIR);
    /* Une offre de PFE reste une opportunité. */
    VERIFIER_EGAL_ENTIER(categorie_objet("Offre de stage PFE"), CAT_OPPORTUNITE);

    /* Remise des diplômes : ÉVÉNEMENT (cérémonie + remise des diplômes, objet et texte : 6 contre 1). */
    c = classer(NULL, "direction@supcom.tn", "C\xC3\xA9r\xC3\xA9monie de remise des dipl\xC3\xB4mes",
                "La promotion 2026 est attendue \xC3\xA0 la c\xC3\xA9r\xC3\xA9monie de remise des "
                "dipl\xC3\xB4mes samedi.", defaut, nb);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_EVENEMENT);
    VERIFIER(PROCHE(c.confiance, 0.857f));
    VERIFIER(a_etiquette(&c, "remise des dipl\xC3\xB4mes"));
    VERIFIER_EGAL_ENTIER(categorie_objet("Remise des prix du hackathon"), CAT_EVENEMENT);
    /* « remise » seule reste un mot de DEVOIR. */
    VERIFIER_EGAL_ENTIER(categorie_objet("Remise du projet"), CAT_DEVOIR);
}

/* « % » n'est un mot de PUBLICITÉ qu'après un nombre, et jamais dans un encodage d'URL (%2C, %3a). */
static void test_regles_pourcent(void)
{
    /* Lien Google Maps envoyé par une amie : reste PERSONNEL. */
    Classification c = classer("Yasmine", "yasmine.b@gmail.com", "Regarde \xC3\xA7" "a",
                               "Le resto dont je te parlais : "
                               "https://www.google.com/maps/place/Sousse%2C+Tunisie", NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_PERSONNEL);
    VERIFIER(!a_etiquette(&c, "%"));

    /* Lien Teams d'un enseignant et lien réécrit par Safe Links : aucun « % » compté, même
     * après un nombre (« 19%3a », « 2024%2F », « 05%7C »). */
    c = classer(NULL, "prof@supcom.tn", "Chapitre 3",
                "Rejoindre : https://teams.microsoft.com/l/meetup-join/19%3ameeting_ZmE5%40thread.v2/0"
                "?context=%7b%22Tid%22%3a%2212%22%7d et https://eur01.safelinks.protection.outlook.com/"
                "?url=https%3A%2F%2Fexemple.tn%2F2024%2Fcours&data=05%7C02%7C", NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_COURS);
    VERIFIER(!a_etiquette(&c, "%"));
    VERIFIER(PROCHE(c.confiance, 0.75f));   /* COURS 2 + 1 contre 1 */

    /* Sans nombre devant : rien. */
    VERIFIER_EGAL_ENTIER(categorie_objet("% de r\xC3\xA9ussite"), CAT_INCONNU);
    VERIFIER_EGAL_ENTIER(categorie_objet("Taux en %"), CAT_INCONNU);

    /* Après un nombre, collé ou séparé par des blancs (espace, insécable, fine insécable). */
    static const char *const REMISES[] = {
        "-40% sur tout", "-40 % sur tout", "Jusqu'\xC3\xA0 50\xC2\xA0%", "Jusqu'\xC3\xA0 50\xE2\x80\xAF%",
        "Seulement 30 %.", "70% !", "20\xEF\xBC\x85 sur les livres",
    };
    for (size_t i = 0; i < sizeof REMISES / sizeof REMISES[0]; i++) {
        c = classer(NULL, "a@exemple.tn", REMISES[i], NULL, NULL, 0);
        VERIFIER_EGAL_ENTIER(c.categorie, CAT_PUBLICITE);
        VERIFIER(a_etiquette(&c, "%"));
    }
    /* Un mot ou une ponctuation entre le nombre et « % » : rien. */
    VERIFIER_EGAL_ENTIER(categorie_objet("40 ans, % inconnu"), CAT_INCONNU);
    VERIFIER_EGAL_ENTIER(categorie_objet("Version 2b%"), CAT_INCONNU);
}

/* Égalité de score : la catégorie qui a l'indice de règle ou de mot-clé le plus fort ; un bonus de
 * structure seul (domaine de l'école) ne départage pas ; puis l'ordre de l'énumération. */
static void test_regles_egalites(void)
{
    /* Le seul vrai indice (« conférence ») contre le seul bonus de l'école : ÉVÉNEMENT. */
    Classification c = classer(NULL, "relations.exterieures@supcom.tn", "Rappel",
                               "La conf\xC3\xA9rence de jeudi est report\xC3\xA9" "e.", NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_EVENEMENT);
    VERIFIER(PROCHE(c.confiance, 0.5f));   /* toujours à vérifier */
    VERIFIER(strstr(c.justification, "conf\xC3\xA9rence") != NULL);
    VERIFIER(strstr(c.justification, "domaine de l'\xC3\xA9" "cole") == NULL);
    VERIFIER(a_etiquette(&c, "conf\xC3\xA9rence"));
    size_t nb = 0;
    const RegleClassement *defaut = regles_par_defaut(&nb);
    unsigned char d[16];
    VERIFIER(nb <= sizeof d);
    Email e;
    preparer(&e, NULL, "relations.exterieures@supcom.tn", "Rappel");
    VERIFIER_EGAL_ENTIER(regles_classer_detail(&e, "Une offre.", 0, defaut, nb, &c, d), SM_OK);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_OPPORTUNITE);
    VERIFIER_EGAL_ENTIER(d[1], 0);   /* le domaine supcom.tn n'a pas servi la catégorie retenue */

    /* Mot-clé dans l'objet (2) contre deux mots-clés dans le texte (1 + 1) : l'objet l'emporte. */
    c = classer(NULL, "a@exemple.tn", "Stage", "examen convocation", NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_OPPORTUNITE);
    VERIFIER(PROCHE(c.confiance, 0.5f));
    VERIFIER_EGAL_TEXTE(c.etiquettes[0], "stage");

    /* Règle de domaine (3) contre mots-clés (2 + 1) : la règle l'emporte, même plus loin dans
     * l'énumération. */
    const RegleClassement r[] = { { REGLE_CHAMP_DOMAINE, "exemple.tn", CAT_PUBLICITE } };
    c = classer(NULL, "a@exemple.tn", "Examen", "partiel", r, 1);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_PUBLICITE);

    /* Même force : l'ordre de l'énumération (OPPORTUNITÉ avant PUBLICITÉ). */
    VERIFIER_EGAL_ENTIER(categorie_objet("Stage et soldes"), CAT_OPPORTUNITE);
    /* Le bonus de l'école seul : COURS, le premier des quatre. */
    VERIFIER_EGAL_ENTIER(classer(NULL, "info@supcom.tn", "Information", NULL, NULL, 0).categorie,
                         CAT_COURS);
}

/* ---------------------------------------------------------------------------------------------
 * Entrées hostiles
 * ------------------------------------------------------------------------------------------- */

static void test_regles_arguments(void)
{
    Email e;
    preparer(&e, NULL, "a@exemple.tn", "Examen");
    Classification c;
    memset(&c, 0x5A, sizeof c);
    Classification avant = c;
    const RegleClassement r[] = { { REGLE_CHAMP_MOT_CLE, "x", CAT_CLUB } };
    VERIFIER_EGAL_ENTIER(regles_classer(NULL, NULL, 0, NULL, 0, &c), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(regles_classer(&e, NULL, 0, NULL, 0, NULL), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(regles_classer(&e, NULL, 0, NULL, 3, &c), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(regles_classer(NULL, NULL, 1, r, 1, &c), SM_ERR_ARGUMENT);
    VERIFIER(memcmp(&c, &avant, sizeof c) == 0);
}

/* Règles sans valeur, à la catégorie invalide, trop longues… : ignorées. */
static void test_regles_regles_invalides(void)
{
    char trop_long[REGLES_MOT_CLE_OCTETS + 8];   /* « bonjour » suivi d'espaces */
    memset(trop_long, ' ', sizeof trop_long - 1);
    trop_long[sizeof trop_long - 1] = '\0';
    memcpy(trop_long, "bonjour", 7);
    const RegleClassement r[] = {
        { NULL, "bonjour", CAT_CLUB },
        { REGLE_CHAMP_MOT_CLE, NULL, CAT_CLUB },
        { "mot", "bonjour", CAT_CLUB },
        { REGLE_CHAMP_MOT_CLE, "bonjour", (Categorie)42 },
        { REGLE_CHAMP_MOT_CLE, "bonjour", (Categorie)-1 },
        { REGLE_CHAMP_MOT_CLE, "bonjour", CAT_INCONNU },
        { REGLE_CHAMP_MOT_CLE, "", CAT_CLUB },
        { REGLE_CHAMP_MOT_CLE, " - ' ", CAT_CLUB },
        { REGLE_CHAMP_MOT_CLE, trop_long, CAT_CLUB },
        { REGLE_CHAMP_EXPEDITEUR, "", CAT_CLUB },
        { REGLE_CHAMP_EXPEDITEUR, "a@exemple.tn", CAT_INCONNU },
        { REGLE_CHAMP_EXPEDITEUR, "a@exemple.tn", (Categorie)99 },
        { REGLE_CHAMP_DOMAINE, "", CAT_CLUB },
        { REGLE_CHAMP_DOMAINE, "@", CAT_CLUB },
        { REGLE_CHAMP_DOMAINE, ".", CAT_CLUB },
        { REGLE_CHAMP_DOMAINE, "exemple.tn", (Categorie)-3 },
    };
    Classification c = classer("bonjour", "a@exemple.tn", "Bonjour", "bonjour", r,
                               sizeof r / sizeof r[0]);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_INCONNU);
    VERIFIER(PROCHE(c.confiance, 0.3f));

    /* Au-delà de REGLES_MOTS_CLES_MAX règles mot_cle, les suivantes sont ignorées. */
    size_t nb = REGLES_MOTS_CLES_MAX + 1;
    RegleClassement *beaucoup = calloc(nb, sizeof *beaucoup);
    char (*valeurs)[16] = calloc(nb, sizeof *valeurs);
    VERIFIER(beaucoup != NULL && valeurs != NULL);
    if (beaucoup != NULL && valeurs != NULL) {
        for (size_t i = 0; i < nb; i++) {
            snprintf(valeurs[i], sizeof valeurs[i], "motcle%zu", i);
            beaucoup[i].champ = REGLE_CHAMP_MOT_CLE;
            beaucoup[i].valeur = valeurs[i];
            beaucoup[i].categorie = CAT_PERSONNEL;
        }
        beaucoup[nb - 1].valeur = "stage";   /* la 1001e ne remplace pas le mot-clé intégré */
        c = classer(NULL, "a@exemple.tn", "Stage motcle999", NULL, beaucoup, nb);
        VERIFIER_EGAL_ENTIER(c.categorie, CAT_OPPORTUNITE);   /* 2 contre 2, OPPORTUNITÉ d'abord */
        VERIFIER(a_etiquette(&c, "motcle999"));
        VERIFIER(PROCHE(c.confiance, 0.5f));
    }
    free(valeurs);
    free(beaucoup);
}

static void test_regles_textes_hostiles(void)
{
    /* UTF-8 invalide, séquences tronquées, contrôles, surrogates encodés. */
    Classification c = classer("\xFF\xFE", "a@exemple.tn", "\xFF\xFE examen \xC3",
                               "\xED\xA0\x80 \xC0\xAF stage \xF4\x90\x80\x80 \x01\x02 %\xE2\x82", NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_EXAMEN);
    c = classer(NULL, "a@exemple.tn", "\xE2\x80", "\xC3", NULL, 0);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_INCONNU);

    /* Seuls les REGLES_TEXTE_MAX premiers octets du texte sont lus. */
    size_t n = REGLES_TEXTE_MAX + 100;
    char *texte = malloc(n + 1);
    VERIFIER(texte != NULL);
    if (texte != NULL) {
        for (size_t i = 0; i < n; i++)
            texte[i] = (i % 2 == 0) ? 'x' : ' ';
        memcpy(texte + n - 6, " stage", 6);
        texte[n] = '\0';
        VERIFIER_EGAL_ENTIER(classer(NULL, "a@exemple.tn", "", texte, NULL, 0).categorie, CAT_INCONNU);
        memcpy(texte, "stage ", 6);
        VERIFIER_EGAL_ENTIER(classer(NULL, "a@exemple.tn", "", texte, NULL, 0).categorie,
                             CAT_OPPORTUNITE);
        free(texte);
    }
    /* Même chose pour l'objet (REGLES_OBJET_MAX). */
    char objet[REGLES_OBJET_MAX + 32];
    memset(objet, 'y', sizeof objet - 1);
    objet[sizeof objet - 1] = '\0';
    memcpy(objet + sizeof objet - 8, " stage", 6);
    VERIFIER_EGAL_ENTIER(categorie_objet(objet), CAT_INCONNU);

    /* Mots très longs, beaucoup de « % ». */
    char *bizarre = malloc(REGLES_TEXTE_MAX + 1);
    VERIFIER(bizarre != NULL);
    if (bizarre != NULL) {
        memset(bizarre, '%', REGLES_TEXTE_MAX);   /* « % » sans nombre devant : pas un mot */
        bizarre[REGLES_TEXTE_MAX] = '\0';
        VERIFIER_EGAL_ENTIER(classer(NULL, "a@exemple.tn", "", bizarre, NULL, 0).categorie,
                             CAT_INCONNU);
        for (size_t i = 0; i < REGLES_TEXTE_MAX; i++)   /* « 9%9%9%… » : un mot par octet */
            bizarre[i] = (char)("9%"[i % 2]);
        VERIFIER_EGAL_ENTIER(classer(NULL, "a@exemple.tn", "", bizarre, NULL, 0).categorie,
                             CAT_PUBLICITE);
        for (size_t i = 0; i < REGLES_TEXTE_MAX; i++)
            bizarre[i] = (char)("a1"[i % 2]);
        VERIFIER_EGAL_ENTIER(classer(NULL, "a@exemple.tn", "", bizarre, NULL, 0).categorie, CAT_INCONNU);
        memset(bizarre, 'z', REGLES_TEXTE_MAX);
        VERIFIER_EGAL_ENTIER(classer(NULL, "a@exemple.tn", "", bizarre, NULL, 0).categorie, CAT_INCONNU);
        free(bizarre);
    }

    /* Pièces sans nom ni type, tableau de pièces absent. */
    PieceJointe pieces[2];
    memset(pieces, 0, sizeof pieces);
    Email e;
    preparer(&e, NULL, NULL, NULL);
    e.pieces = pieces;
    e.nb_pieces = 2;
    VERIFIER_EGAL_ENTIER(regles_classer(&e, NULL, 0, NULL, 0, &c), SM_OK);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_INCONNU);
    e.pieces = NULL;
    VERIFIER_EGAL_ENTIER(regles_classer(&e, NULL, 0, NULL, 0, &c), SM_OK);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_INCONNU);
}

/* ---------------------------------------------------------------------------------------------
 * Performance (NFR-perf-rules : moins de 0,5 s par e-mail)
 * ------------------------------------------------------------------------------------------- */

static void test_regles_performance(void)
{
    Email *emails[NB_CAS_FIXTURES];
    for (size_t i = 0; i < NB_CAS_FIXTURES; i++)
        emails[i] = charger_classement(CAS_FIXTURES[i].fichier);
    size_t nb = 0;
    const RegleClassement *regles = regles_par_defaut(&nb);
    int erreurs = 0;
    clock_t debut = clock();
    for (int i = 0; i < 1000; i++) {
        Email *e = emails[(size_t)i % NB_CAS_FIXTURES];
        Classification c;
        if (e == NULL || regles_classer(e, e->texte, 0, regles, nb, &c) != SM_OK)
            erreurs++;
    }
    double secondes = (double)(clock() - debut) / CLOCKS_PER_SEC;
    VERIFIER_EGAL_ENTIER(erreurs, 0);
    /* 1 000 e-mails en moins de 10 s : 10 ms chacun, 50 fois sous l'exigence. */
    VERIFIER(secondes < 10.0);
    for (size_t i = 0; i < NB_CAS_FIXTURES; i++)
        email_liberer(emails[i]);
}

/* Pire cas : texte, objet et nom au maximum (« a a a … »), 1 000 règles mot_cle de
 * REGLES_MOT_CLE_MOTS_MAX mots qui ne diffèrent qu'à la fin, d'abord toutes de même longueur, puis
 * « en peigne » (toutes les longueurs, recherche dichotomique à chaque mot). */
static void test_regles_pire_cas(void)
{
    char *texte = malloc(REGLES_TEXTE_MAX + 1);
    char *objet = malloc(REGLES_OBJET_MAX + 1);
    RegleClassement *r = calloc(REGLES_MOTS_CLES_MAX, sizeof *r);
    char (*valeurs)[REGLES_MOT_CLE_OCTETS] = calloc(REGLES_MOTS_CLES_MAX, sizeof *valeurs);
    VERIFIER(texte != NULL && objet != NULL && r != NULL && valeurs != NULL);
    if (texte != NULL && objet != NULL && r != NULL && valeurs != NULL) {
        for (size_t i = 0; i < REGLES_TEXTE_MAX; i++)
            texte[i] = (i % 2 == 0) ? 'a' : ' ';
        texte[REGLES_TEXTE_MAX] = '\0';
        memcpy(objet, texte, REGLES_OBJET_MAX);
        objet[REGLES_OBJET_MAX] = '\0';
        for (int peigne = 0; peigne < 2; peigne++) {
            for (size_t i = 0; i < REGLES_MOTS_CLES_MAX; i++) {
                /* « a » répété, puis « b<n> » (deux mots : « b » et le nombre). */
                size_t nb_a = peigne ? 1 + i % (REGLES_MOT_CLE_MOTS_MAX - 2) : REGLES_MOT_CLE_MOTS_MAX - 2;
                size_t lg = 0;
                for (size_t k = 0; k < nb_a; k++) {
                    valeurs[i][lg++] = 'a';
                    valeurs[i][lg++] = ' ';
                }
                snprintf(valeurs[i] + lg, sizeof valeurs[i] - lg, "b%zu", i);
                r[i].champ = REGLE_CHAMP_MOT_CLE;
                r[i].valeur = valeurs[i];
                r[i].categorie = CAT_CLUB;
            }
            clock_t debut = clock();
            Classification c = classer(objet, "a@exemple.tn", objet, texte, r, REGLES_MOTS_CLES_MAX);
            double secondes = (double)(clock() - debut) / CLOCKS_PER_SEC;
            VERIFIER_EGAL_ENTIER(c.categorie, CAT_INCONNU);
            VERIFIER(secondes < 2.0);
        }
    }
    free(valeurs);
    free(r);
    free(objet);
    free(texte);
}

void suite_regles(void)
{
    LANCER(test_regles_categories_noms);
    LANCER(test_regles_categories_depuis_nom);
    LANCER(test_regles_par_defaut);
    LANCER(test_regles_fixtures);
    LANCER(test_regles_suspect);
    LANCER(test_regles_inconnu);
    LANCER(test_regles_expediteur_et_mot_cle);
    LANCER(test_regles_tres_sure);
    LANCER(test_regles_confiance);
    LANCER(test_regles_accents_casse);
    LANCER(test_regles_mots_entiers);
    LANCER(test_regles_plus_long);
    LANCER(test_regles_chevauchements);
    LANCER(test_regles_expressions_neutres);
    LANCER(test_regles_une_fois_par_champ);
    LANCER(test_regles_domaine);
    LANCER(test_regles_nom_expediteur);
    LANCER(test_regles_structure);
    LANCER(test_regles_etiquettes);
    LANCER(test_regles_justification_120);
    LANCER(test_regles_sans_lien);
    LANCER(test_regles_declenchees);
    LANCER(test_regles_pluriels);
    LANCER(test_regles_mots_ecole);
    LANCER(test_regles_pourcent);
    LANCER(test_regles_egalites);
    LANCER(test_regles_arguments);
    LANCER(test_regles_regles_invalides);
    LANCER(test_regles_textes_hostiles);
    LANCER(test_regles_performance);
    LANCER(test_regles_pire_cas);
}
