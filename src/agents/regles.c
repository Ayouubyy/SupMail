/*
 * regles.c — classificateur à règles (voir regles.h).
 *
 * Les mots-clés (intégrés et règles mot_cle) et les textes sont découpés en jetons normalisés
 * (minuscules sans accents), puis chaque position du texte est comparée à la liste triée des
 * suites de jetons : à chaque jeton, l'intervalle des mots-clés encore possibles se resserre par
 * recherche dichotomique, comme dans un arbre préfixe (un jeton du texte qui peut être un pluriel
 * se lit aussi sans son s ou x final : voir plus_long). Le coût par position est borné par la
 * longueur du plus long mot-clé (au plus deux lectures), quel que soit le nombre de règles.
 */
#include "agents/regles.h"
#include "mime/entetes.h"
#include "util/arene.h"
#include "util/erreurs.h"
#include "util/utf8.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define POINTS_EXPEDITEUR    6
#define POINTS_DOMAINE       3
#define POINTS_NOM           3
#define POINTS_OBJET         2
#define POINTS_TEXTE         1
#define POINTS_ECOLE         1
#define POINTS_ICS           2
#define POINTS_DESABONNEMENT 3
#define POINTS_PERSONNEL     1

#define CONFIANCE_INCONNU 0.3f
#define CONFIANCE_MAX     0.95f
#define CONFIANCE_SURE    0.9f

#define VALEUR_OCTETS_MAX 512   /* une règle d'expéditeur ou de domaine plus longue est ignorée */
#define CITATION_POINTS   40    /* une valeur citée dans la justification est coupée au-delà */
#define CITATIONS_MOTS    3     /* mots-clés cités au plus dans la justification */

#define DOMAINE_ECOLE "supcom.tn"
#define ELLIPSE       "\xE2\x80\xA6"   /* … */

/* Apport d'une règle à une catégorie : une catégorie, ou ces deux valeurs. */
#define APPORT_AUCUN (-1)
#define APPORT_ECOLE CAT_NB   /* domaine sans catégorie : bonus de l'école */

/* ---------------------------------------------------------------------------------------------
 * Mots-clés intégrés (annexe du plan de la phase 3) et expressions neutres
 * ------------------------------------------------------------------------------------------- */

typedef struct {
    const char *forme;
    Categorie   categorie;
} MotCleIntegre;

/* Écarts à l'annexe (revue de la phase 3, décision R6) :
 *   - « promo » et « promotion » retirés de PUBLICITÉ (à SUP'COM : l'année, la classe) ;
 *   - ajoutés, plus longs, donc ils cachent « remise » et « pfe » : « remise des diplômes »,
 *     « remise des prix » (ÉVÉNEMENT) ; « soutenance de/du pfe », « soutenance pfe » (EXAMEN) ;
 *     « rapport de/du pfe », « rapport pfe » (DEVOIR) ;
 *   - ajoutés, car un mot de 3 lettres ne perd plus son s : « tps » (DEVOIR), « tds » (COURS),
 *     « dss » (EXAMEN) ; et, car un mot-clé ne perd plus son s : « slide », « diapositive » (COURS). */
static const MotCleIntegre MOTS_CLES[] = {
    { "cours", CAT_COURS }, { "chapitre", CAT_COURS }, { "support", CAT_COURS },
    { "polycopi\xC3\xA9", CAT_COURS }, { "slides", CAT_COURS }, { "slide", CAT_COURS },
    { "diapositives", CAT_COURS }, { "diapositive", CAT_COURS },
    { "s\xC3\xA9" "ance de cours", CAT_COURS }, { "amphi", CAT_COURS }, { "td", CAT_COURS },
    { "tds", CAT_COURS }, { "travaux dirig\xC3\xA9s", CAT_COURS }, { "lecture", CAT_COURS },
    { "course", CAT_COURS }, { "lecture notes", CAT_COURS },

    { "devoir", CAT_DEVOIR }, { "tp", CAT_DEVOIR }, { "tps", CAT_DEVOIR },
    { "travaux pratiques", CAT_DEVOIR }, { "compte rendu", CAT_DEVOIR }, { "rendu", CAT_DEVOIR },
    { "remise", CAT_DEVOIR }, { "\xC3\xA0 rendre", CAT_DEVOIR }, { "date limite", CAT_DEVOIR },
    { "deadline", CAT_DEVOIR }, { "projet", CAT_DEVOIR }, { "mini-projet", CAT_DEVOIR },
    { "homework", CAT_DEVOIR }, { "assignment", CAT_DEVOIR }, { "submission", CAT_DEVOIR },
    { "rapport de pfe", CAT_DEVOIR }, { "rapport du pfe", CAT_DEVOIR }, { "rapport pfe", CAT_DEVOIR },

    { "examen", CAT_EXAMEN }, { "ds", CAT_EXAMEN }, { "dss", CAT_EXAMEN },
    { "devoir surveill\xC3\xA9", CAT_EXAMEN }, { "contr\xC3\xB4le", CAT_EXAMEN },
    { "partiel", CAT_EXAMEN }, { "rattrapage", CAT_EXAMEN }, { "\xC3\xA9preuve", CAT_EXAMEN },
    { "convocation", CAT_EXAMEN }, { "session principale", CAT_EXAMEN },
    { "session de contr\xC3\xB4le", CAT_EXAMEN }, { "calendrier des examens", CAT_EXAMEN },
    { "exam", CAT_EXAMEN }, { "midterm", CAT_EXAMEN }, { "final", CAT_EXAMEN },
    { "soutenance de pfe", CAT_EXAMEN }, { "soutenance du pfe", CAT_EXAMEN },
    { "soutenance pfe", CAT_EXAMEN },

    { "scolarit\xC3\xA9", CAT_ADMINISTRATION }, { "inscription", CAT_ADMINISTRATION },
    { "r\xC3\xA9inscription", CAT_ADMINISTRATION }, { "attestation", CAT_ADMINISTRATION },
    { "certificat", CAT_ADMINISTRATION }, { "relev\xC3\xA9 de notes", CAT_ADMINISTRATION },
    { "frais", CAT_ADMINISTRATION }, { "paiement", CAT_ADMINISTRATION },
    { "bourse", CAT_ADMINISTRATION }, { "administration", CAT_ADMINISTRATION },
    { "direction des \xC3\xA9tudes", CAT_ADMINISTRATION },
    { "emploi du temps", CAT_ADMINISTRATION }, { "absence", CAT_ADMINISTRATION },
    { "r\xC3\xA8glement", CAT_ADMINISTRATION },

    { "club", CAT_CLUB }, { "gdg", CAT_CLUB }, { "enactus", CAT_CLUB }, { "ieee", CAT_CLUB },
    { "junior entreprise", CAT_CLUB }, { "mls", CAT_CLUB }, { "sc", CAT_CLUB },
    { "assembl\xC3\xA9" "e g\xC3\xA9n\xC3\xA9rale", CAT_CLUB }, { "adh\xC3\xA9sion", CAT_CLUB },
    { "membres du club", CAT_CLUB },

    { "\xC3\xA9v\xC3\xA9nement", CAT_EVENEMENT }, { "conf\xC3\xA9rence", CAT_EVENEMENT },
    { "forum", CAT_EVENEMENT }, { "atelier", CAT_EVENEMENT }, { "workshop", CAT_EVENEMENT },
    { "hackathon", CAT_EVENEMENT }, { "s\xC3\xA9minaire", CAT_EVENEMENT },
    { "journ\xC3\xA9" "e", CAT_EVENEMENT }, { "invitation", CAT_EVENEMENT },
    { "webinaire", CAT_EVENEMENT }, { "c\xC3\xA9r\xC3\xA9monie", CAT_EVENEMENT },
    { "comp\xC3\xA9tition", CAT_EVENEMENT }, { "remise des dipl\xC3\xB4mes", CAT_EVENEMENT },
    { "remise des prix", CAT_EVENEMENT },

    { "stage", CAT_OPPORTUNITE }, { "pfe", CAT_OPPORTUNITE }, { "offre", CAT_OPPORTUNITE },
    { "emploi", CAT_OPPORTUNITE }, { "recrutement", CAT_OPPORTUNITE },
    { "candidature", CAT_OPPORTUNITE }, { "internship", CAT_OPPORTUNITE },
    { "job", CAT_OPPORTUNITE }, { "bourse d'\xC3\xA9tudes", CAT_OPPORTUNITE },
    { "programme d'\xC3\xA9" "change", CAT_OPPORTUNITE }, { "concours", CAT_OPPORTUNITE },
    { "opportunit\xC3\xA9", CAT_OPPORTUNITE },

    { "r\xC3\xA9" "duction", CAT_PUBLICITE },
    { "offre sp\xC3\xA9" "ciale", CAT_PUBLICITE }, { "soldes", CAT_PUBLICITE },
    { "newsletter", CAT_PUBLICITE }, { "d\xC3\xA9sabonner", CAT_PUBLICITE },
    { "unsubscribe", CAT_PUBLICITE }, { "publicit\xC3\xA9", CAT_PUBLICITE },
    { "abonnez-vous", CAT_PUBLICITE }, { "gratuit", CAT_PUBLICITE }, { "%", CAT_PUBLICITE },
};
#define NB_MOTS_CLES (sizeof MOTS_CLES / sizeof MOTS_CLES[0])

/* Formules de politesse et locutions qui contiennent un mot-clé sans en avoir le sens : trouvées,
 * elles « consomment » leurs mots et ne donnent aucun point. */
static const char *const EXPRESSIONS_NEUTRES[] = {
    "bonne journ\xC3\xA9" "e", "belle journ\xC3\xA9" "e", "excellente journ\xC3\xA9" "e",
    "fin de journ\xC3\xA9" "e", "au cours de", "au cours du", "au cours d'", "en cours",
    "bonne lecture", "les courses", "des courses", "mes courses", "ses courses",
};
#define NB_EXPRESSIONS (sizeof EXPRESSIONS_NEUTRES / sizeof EXPRESSIONS_NEUTRES[0])

/* Formes normalisées qui déclenchent aussi le bonus de structure « désabonnement ». */
static const char *const DESABONNEMENT[] = { "desabonner", "unsubscribe" };

static const RegleClassement REGLES_DEFAUT[] = {
    { REGLE_CHAMP_EXPEDITEUR, "scolarite@supcom.tn", CAT_ADMINISTRATION },
    { REGLE_CHAMP_DOMAINE, "supcom.tn", CAT_INCONNU },
    { REGLE_CHAMP_MOT_CLE, "GDG", CAT_CLUB },
    { REGLE_CHAMP_MOT_CLE, "ENACTUS", CAT_CLUB },
    { REGLE_CHAMP_MOT_CLE, "IEEE", CAT_CLUB },
    { REGLE_CHAMP_MOT_CLE, "Junior Entreprise", CAT_CLUB },
    { REGLE_CHAMP_MOT_CLE, "MLS", CAT_CLUB },
    { REGLE_CHAMP_MOT_CLE, "SC", CAT_CLUB },
};

const RegleClassement *regles_par_defaut(size_t *nb)
{
    if (nb != NULL)
        *nb = sizeof REGLES_DEFAUT / sizeof REGLES_DEFAUT[0];
    return REGLES_DEFAUT;
}

/* ---------------------------------------------------------------------------------------------
 * Normalisation : découpage en jetons
 * ------------------------------------------------------------------------------------------- */

typedef enum { CL_SEPARATEUR, CL_IGNORE, CL_LETTRE, CL_CHIFFRE, CL_POURCENT } Classe;

/* Lettres latines U+00C0–U+017F en minuscule sans accent. Codes : 'A' = « ae », 'O' = « oe »,
 * 'J' = « ij », 'S' = « ss », 'T' = « th », ' ' = séparateur (× et ÷). */
static const char REPLI_LATIN[] =
    "aaaaaaAceeeeiiiidnooooo ouuuuyTS"   /* U+00C0–U+00DF */
    "aaaaaaAceeeeiiiidnooooo ouuuuyTy"   /* U+00E0–U+00FF */
    "aaaaaaccccccccdd"                   /* U+0100–U+010F */
    "ddeeeeeeeeeegggg"                   /* U+0110–U+011F */
    "gggghhhhiiiiiiii"                   /* U+0120–U+012F */
    "iiJJjjkkklllllll"                   /* U+0130–U+013F */
    "lllnnnnnnnnnoooo"                   /* U+0140–U+014F */
    "ooOOrrrrrrssssss"                   /* U+0150–U+015F */
    "ssttttttuuuuuuuu"                   /* U+0160–U+016F */
    "uuuuwwyyyzzzzzzs";                  /* U+0170–U+017F */
_Static_assert(sizeof REPLI_LATIN - 1 == 0x180 - 0xC0, "REPLI_LATIN couvre U+00C0 à U+017F");

static uint32_t decoder_point(const unsigned char *s, size_t l)
{
    switch (l) {
    case 1:
        return s[0];
    case 2:
        return ((uint32_t)(s[0] & 0x1F) << 6) | (uint32_t)(s[1] & 0x3F);
    case 3:
        return ((uint32_t)(s[0] & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) |
               (uint32_t)(s[2] & 0x3F);
    default:
        return ((uint32_t)(s[0] & 0x07) << 18) | ((uint32_t)(s[1] & 0x3F) << 12) |
               ((uint32_t)(s[2] & 0x3F) << 6) | (uint32_t)(s[3] & 0x3F);
    }
}

/* Caractères sans largeur, de mise en forme ou combinants : ignorés (ils ne coupent pas un mot). */
static int invisible(uint32_t cp)
{
    return cp == 0xAD || cp == 0x34F || cp == 0x61C || cp == 0x180E || cp == 0xFEFF ||
           (cp >= 0x300 && cp <= 0x36F) || (cp >= 0x200B && cp <= 0x200F) ||
           (cp >= 0x202A && cp <= 0x202E) || (cp >= 0x2060 && cp <= 0x206F) ||
           (cp >= 0xFE00 && cp <= 0xFE0F) || (cp >= 0xE0000 && cp <= 0xE0FFF);
}

/* Ponctuation, symboles, espaces et zones privées : séparateurs. */
static int separateur(uint32_t cp)
{
    return cp < 0xC0 || cp == 0xD7 || cp == 0xF7 || (cp >= 0x2B0 && cp <= 0x2FF) ||
           cp == 0x60C || cp == 0x61B || cp == 0x61F || cp == 0x66B || cp == 0x66C ||
           cp == 0x6D4 || (cp >= 0x2000 && cp <= 0x2BFF) || (cp >= 0x2E00 && cp <= 0x2E7F) ||
           (cp >= 0x3000 && cp <= 0x303F) || (cp >= 0xE000 && cp <= 0xF8FF) ||
           (cp >= 0xFE10 && cp <= 0xFE6F) || (cp >= 0xFF00 && cp <= 0xFF65) ||
           (cp >= 0xFFF0 && cp <= 0xFFFF) || (cp >= 0x1F000 && cp <= 0x1FAFF);
}

/* Classe de cp. Pour une lettre ou un chiffre replié en ASCII, repli reçoit 1 ou 2 octets
 * (*nb_repli) ; *nb_repli = 0 : la lettre est gardée telle quelle (autre écriture). */
static Classe classer_point(uint32_t cp, char repli[2], size_t *nb_repli)
{
    *nb_repli = 0;
    if (cp < 0x80) {
        if (cp >= 'A' && cp <= 'Z')
            cp += 'a' - 'A';
        if ((cp >= 'a' && cp <= 'z') || (cp >= '0' && cp <= '9')) {
            repli[0] = (char)cp;
            *nb_repli = 1;
            return cp <= '9' ? CL_CHIFFRE : CL_LETTRE;
        }
        return cp == '%' ? CL_POURCENT : CL_SEPARATEUR;
    }
    if (invisible(cp))
        return CL_IGNORE;
    if (cp == 0xFF05 || cp == 0x66A)   /* ％ pleine chasse, ٪ arabe */
        return CL_POURCENT;
    if (cp >= 0xFF10 && cp <= 0xFF19) {
        repli[0] = (char)('0' + (cp - 0xFF10));
        *nb_repli = 1;
        return CL_CHIFFRE;
    }
    if ((cp >= 0xFF21 && cp <= 0xFF3A) || (cp >= 0xFF41 && cp <= 0xFF5A)) {
        repli[0] = (char)('a' + (cp - (cp >= 0xFF41 ? 0xFF41 : 0xFF21)));
        *nb_repli = 1;
        return CL_LETTRE;
    }
    if (separateur(cp))
        return CL_SEPARATEUR;
    if (cp < 0x180) {
        char r = REPLI_LATIN[cp - 0xC0];
        static const char *const DOUBLES = "AOJST";
        static const char *const DEVELOPPES[] = { "ae", "oe", "ij", "ss", "th" };
        const char *d = strchr(DOUBLES, r);
        if (d != NULL) {
            memcpy(repli, DEVELOPPES[d - DOUBLES], 2);
            *nb_repli = 2;
        } else {
            repli[0] = r;
            *nb_repli = 1;
        }
        return CL_LETTRE;
    }
    return CL_LETTRE;
}

typedef struct {
    const char         **jetons;   /* chacun terminé par NUL */
    const unsigned char *pluriel;  /* texte : 1 si le jeton peut aussi se lire sans son dernier
                                      octet (s ou x) ; NULL pour un mot-clé */
    size_t               nb;
} Jetons;

#define PLURIEL_LETTRES_MIN 4   /* R6 : « tps », « mls » gardent leur s */

/* Termine le jeton en cours. Côté texte (pluriel non NULL), note si c'est un mot d'au moins
 * PLURIEL_LETTRES_MIN lettres terminé par s ou x : il sera aussi cherché sans cette lettre. */
static void finir_jeton(char *t, size_t *pos, Classe classe, size_t lettres, size_t *nb,
                        unsigned char *pluriel)
{
    if (pluriel != NULL)
        pluriel[*nb] = (unsigned char)(classe == CL_LETTRE && lettres >= PLURIEL_LETTRES_MIN &&
                                       (t[*pos - 1] == 's' || t[*pos - 1] == 'x'));
    t[(*pos)++] = '\0';
    (*nb)++;
}

/* Blancs admis entre un nombre et « % » : espace, tabulation, insécable, espaces typographiques
 * (dont l'espace fine), espace fine insécable. */
static int blanc_avant_pourcent(uint32_t cp)
{
    return cp == ' ' || cp == '\t' || cp == 0xA0 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x202F;
}

static int hexadecimal(unsigned char o)
{
    return (o >= '0' && o <= '9') || (o >= 'a' && o <= 'f') || (o >= 'A' && o <= 'F');
}

/* Découpe les n premiers octets de s en jetons normalisés (voir regles.h). Un octet qui n'est pas
 * de l'UTF-8 valide sépare deux mots. texte : 1 pour un texte (objet, corps, nom), 0 pour un
 * mot-clé. Dans un texte, « % » n'est un mot qu'après un nombre (rien entre les deux que des
 * blancs) et s'il n'est pas suivi de deux chiffres hexadécimaux (encodage d'URL : « 19%3a »,
 * « %2C ») ; sinon il sépare deux mots. SM_OK ou SM_ERR_MEMOIRE. */
static int decouper(Arene *a, const char *s, size_t n, int texte, Jetons *j)
{
    j->jetons = NULL;
    j->pluriel = NULL;
    j->nb = 0;
    /* Chaque point de code donne au plus 2 octets, plus un NUL par jeton (un jeton consomme au
     * moins un octet) : 2n + 1 suffisent. Il y a donc au plus n jetons. */
    if (n > (SIZE_MAX - 2) / 2)
        return SM_ERR_MEMOIRE;
    char *t = arene_alloc(a, 2 * n + 2);
    if (t == NULL)
        return SM_ERR_MEMOIRE;
    unsigned char *pluriel = NULL;
    if (texte) {
        pluriel = arene_alloc(a, n + 1);
        if (pluriel == NULL)
            return SM_ERR_MEMOIRE;
    }

    const unsigned char *p = (const unsigned char *)s;
    size_t i = 0, pos = 0, lettres = 0, nb = 0;
    Classe courante = CL_SEPARATEUR;   /* classe du jeton en cours, CL_SEPARATEUR si aucun */
    int apres_nombre = 0;              /* un nombre vient de finir, suivi au plus de blancs */
    while (i < n) {
        size_t l = utf8_sequence_valide(p + i, n - i);
        char repli[2];
        size_t nb_repli = 0;
        uint32_t cp = 0;
        Classe c;
        if (l == 0) {
            l = 1;
            c = CL_SEPARATEUR;
        } else {
            cp = decoder_point(p + i, l);
            c = classer_point(cp, repli, &nb_repli);
        }
        if (c == CL_IGNORE) {
            i += l;
            continue;
        }
        if (courante != CL_SEPARATEUR && c != courante) {
            apres_nombre = courante == CL_CHIFFRE;
            finir_jeton(t, &pos, courante, lettres, &nb, pluriel);
            courante = CL_SEPARATEUR;
        }
        if (c == CL_POURCENT) {
            /* i + l ≤ n : les deux octets suivants existent si n − i − l ≥ 2. */
            int encodage = n - i - l >= 2 && hexadecimal(p[i + l]) && hexadecimal(p[i + l + 1]);
            if (!texte || (apres_nombre && !encodage)) {
                if (pluriel != NULL)
                    pluriel[nb] = 0;
                t[pos++] = '%';
                t[pos++] = '\0';
                nb++;
            }
            apres_nombre = 0;
        } else if (c == CL_SEPARATEUR) {
            if (!blanc_avant_pourcent(cp))   /* octet invalide : cp vaut 0 */
                apres_nombre = 0;
        } else if (c == CL_LETTRE || c == CL_CHIFFRE) {
            if (courante == CL_SEPARATEUR) {
                courante = c;
                lettres = 0;
            }
            if (nb_repli > 0) {
                memcpy(t + pos, repli, nb_repli);
                pos += nb_repli;
                lettres += nb_repli;
            } else {
                memcpy(t + pos, p + i, l);
                pos += l;
                lettres++;
            }
        }
        i += l;
    }
    if (courante != CL_SEPARATEUR)
        finir_jeton(t, &pos, courante, lettres, &nb, pluriel);

    const char **jetons = arene_alloc_tableau(a, nb == 0 ? 1 : nb, sizeof *jetons);
    if (jetons == NULL)
        return SM_ERR_MEMOIRE;
    const char *q = t;
    for (size_t k = 0; k < nb; k++) {
        jetons[k] = q;
        q += strlen(q) + 1;
    }
    j->jetons = jetons;
    j->pluriel = pluriel;
    j->nb = nb;
    return SM_OK;
}

/* Longueur de s, au plus max (s peut ne pas être terminée avant). */
static size_t longueur_bornee(const char *s, size_t max)
{
    size_t n = 0;
    while (n < max && s[n] != '\0')
        n++;
    return n;
}

/* ---------------------------------------------------------------------------------------------
 * Mots-clés : entrées triées et recherche
 * ------------------------------------------------------------------------------------------- */

enum { CHAMP_OBJET, CHAMP_TEXTE, CHAMP_NOM, NB_CHAMPS };

typedef struct {
    const char  *forme;           /* forme affichée (UTF-8) */
    Categorie    categorie;       /* CAT_NB : expression neutre */
    long         regle;           /* indice de la règle mot_cle, -1 : intégré ou expression */
    unsigned long rang;           /* préférence à suite égale : règles, puis intégrés, puis neutres */
    int          desabonnement;
    Jetons       suite;
    unsigned char vu[NB_CHAMPS];
    int          points;
    size_t       ordre;           /* ordre de première apparition, SIZE_MAX si jamais trouvé */
    int          autre_categorie; /* 1 si la catégorie n'est pas celle retenue (tri des étiquettes) */
} Entree;

#define RANG_INTEGRE    1000000ul
#define RANG_EXPRESSION 2000000ul

static int comparer_suites(const Entree *x, const Entree *y)
{
    for (size_t k = 0; k < x->suite.nb && k < y->suite.nb; k++) {
        int c = strcmp(x->suite.jetons[k], y->suite.jetons[k]);
        if (c != 0)
            return c < 0 ? -1 : 1;
    }
    return (x->suite.nb > y->suite.nb) - (x->suite.nb < y->suite.nb);
}

static int comparer_entrees(const void *a, const void *b)
{
    const Entree *x = *(const Entree *const *)a, *y = *(const Entree *const *)b;
    int c = comparer_suites(x, y);
    if (c != 0)
        return c;
    return (x->rang > y->rang) - (x->rang < y->rang);
}

/* Compare le jeton d'un mot-clé (terminé par NUL) aux n premiers octets de jeton, lus comme une
 * chaîne de longueur n (jeton a au moins n octets avant son NUL). Même signe que strcmp. */
static int comparer_jeton(const char *mot, const char *jeton, size_t n)
{
    int c = strncmp(mot, jeton, n);
    if (c != 0)
        return c;
    return mot[n] != '\0';   /* mot plus long que les n octets : après */
}

/* Premier indice de [lo, hi) dont le jeton k est ≥ (strict : >) les n premiers octets de jeton.
 * Les entrées de l'intervalle ont toutes plus de k jetons et sont triées sur le jeton k. */
static size_t borne(Entree *const *e, size_t lo, size_t hi, size_t k, const char *jeton, size_t n,
                    int strict)
{
    while (lo < hi) {
        size_t milieu = lo + (hi - lo) / 2;
        int c = comparer_jeton(e[milieu]->suite.jetons[k], jeton, n);
        if (c < 0 || (strict && c == 0))
            lo = milieu + 1;
        else
            hi = milieu;
    }
    return lo;
}

/* Le plus long mot-clé qui commence à la position i du texte, NULL s'il n'y en a pas. e est trié
 * et sans doublon : à chaque profondeur k, au plus une entrée de l'intervalle a exactement k
 * jetons, et elle est en tête.
 * Un mot du texte qui peut être un pluriel se lit de deux façons : tel qu'il est écrit, ou sans
 * son s ou x final (R6). pluriel_dabord = 0 : à chaque mot, la forme écrite si un mot-clé
 * continue par elle, sinon l'autre ; pluriel_dabord = 1 : l'inverse. *choix (si choix n'est pas
 * NULL) passe à 1 quand les deux formes d'un même mot continuaient chacune un mot-clé : l'autre
 * lecture peut alors trouver un mot-clé plus long. */
static Entree *plus_long(Entree *const *e, size_t nb, const Jetons *t, size_t i, int pluriel_dabord,
                         int *choix)
{
    size_t lo = 0, hi = nb;
    Entree *trouvee = NULL;
    for (size_t k = 0; lo < hi; k++) {
        if (k > 0 && e[lo]->suite.nb == k)
            trouvee = e[lo++];
        if (lo >= hi || i + k >= t->nb)
            break;
        const char *jeton = t->jetons[i + k];
        size_t n = strlen(jeton);
        /* Cas courant : tout l'intervalle partage déjà ce jeton (préfixe commun) ; aucun mot-clé de
         * l'intervalle ne peut alors continuer par la forme sans s. */
        if (comparer_jeton(e[lo]->suite.jetons[k], jeton, n) == 0 &&
            comparer_jeton(e[hi - 1]->suite.jetons[k], jeton, n) == 0)
            continue;
        size_t bas = borne(e, lo, hi, k, jeton, n, 0);
        size_t haut = borne(e, bas, hi, k, jeton, n, 1);
        if (t->pluriel != NULL && t->pluriel[i + k] && n > 1) {
            size_t bas_p = borne(e, lo, hi, k, jeton, n - 1, 0);
            size_t haut_p = borne(e, bas_p, hi, k, jeton, n - 1, 1);
            if (bas < haut && bas_p < haut_p && choix != NULL)
                *choix = 1;
            if (bas_p < haut_p && (pluriel_dabord || bas == haut)) {
                bas = bas_p;
                haut = haut_p;
            }
        }
        lo = bas;
        hi = haut;
    }
    return trouvee;
}

/* Parcourt le texte : à chaque position, le plus long mot-clé l'emporte et ses mots sont consommés
 * (à longueur égale, la lecture qui préfère les mots tels qu'ils sont écrits). */
static void chercher(Entree *const *e, size_t nb, const Jetons *t, int champ, size_t *ordre)
{
    if (nb == 0)
        return;
    size_t i = 0;
    while (i < t->nb) {
        int choix = 0;
        Entree *m = plus_long(e, nb, t, i, 0, &choix);
        if (choix) {
            Entree *autre = plus_long(e, nb, t, i, 1, NULL);
            if (autre != NULL && (m == NULL || autre->suite.nb > m->suite.nb))
                m = autre;
        }
        if (m == NULL) {
            i++;
            continue;
        }
        if (!m->vu[champ]) {
            m->vu[champ] = 1;
            if (m->ordre == SIZE_MAX)
                m->ordre = (*ordre)++;
        }
        i += m->suite.nb;
    }
}

static int preparer_entree(Arene *a, Entree *x, const char *forme, Categorie c, long regle,
                           unsigned long rang)
{
    memset(x, 0, sizeof *x);
    x->forme = forme;
    x->categorie = c;
    x->regle = regle;
    x->rang = rang;
    x->ordre = SIZE_MAX;
    int code = decouper(a, forme, strlen(forme), 0, &x->suite);
    if (code != SM_OK)
        return code;
    if (x->suite.nb == 1)
        for (size_t k = 0; k < sizeof DESABONNEMENT / sizeof DESABONNEMENT[0]; k++)
            if (strcmp(x->suite.jetons[0], DESABONNEMENT[k]) == 0)
                x->desabonnement = 1;
    return SM_OK;
}

/* Étiquettes et justification : catégorie retenue d'abord, puis les plus forts, puis les premiers vus. */
static int comparer_forces(const void *a, const void *b)
{
    const Entree *x = *(const Entree *const *)a, *y = *(const Entree *const *)b;
    if (x->autre_categorie != y->autre_categorie)
        return x->autre_categorie - y->autre_categorie;
    if (x->points != y->points)
        return x->points > y->points ? -1 : 1;
    return (x->ordre > y->ordre) - (x->ordre < y->ordre);
}

/* ---------------------------------------------------------------------------------------------
 * Comparaisons d'adresses et de domaines
 * ------------------------------------------------------------------------------------------- */

static unsigned char minuscule(unsigned char o)
{
    return (o >= 'A' && o <= 'Z') ? (unsigned char)(o - 'A' + 'a') : o;
}

static int egaux_sans_casse(const char *a, size_t na, const char *b, size_t nb)
{
    if (na != nb)
        return 0;
    for (size_t i = 0; i < na; i++)
        if (minuscule((unsigned char)a[i]) != minuscule((unsigned char)b[i]))
            return 0;
    return 1;
}

static int blanc(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* Valeur d'une règle sans blancs autour ; pour un domaine, sans « @ » ni « . » au début ni « . »
 * à la fin. 0 si elle est vide ou trop longue. */
static int valeur_utile(const char *v, int domaine, const char **debut, size_t *n)
{
    size_t lg = longueur_bornee(v, VALEUR_OCTETS_MAX + 1);
    if (lg > VALEUR_OCTETS_MAX)
        return 0;
    while (lg > 0 && (blanc(*v) || (domaine && (*v == '@' || *v == '.')))) {
        v++;
        lg--;
    }
    while (lg > 0 && (blanc(v[lg - 1]) || (domaine && v[lg - 1] == '.')))
        lg--;
    *debut = v;
    *n = lg;
    return lg > 0;
}

/* 1 si dom est val ou l'un de ses sous-domaines. */
static int dans_domaine(const char *dom, size_t nd, const char *val, size_t nv)
{
    if (nd == nv)
        return egaux_sans_casse(dom, nd, val, nv);
    return nd > nv && dom[nd - nv - 1] == '.' && egaux_sans_casse(dom + nd - nv, nv, val, nv);
}

/* gmail.com, yahoo.*, hotmail.*, outlook.* */
static int domaine_personnel(const char *dom, size_t nd)
{
    if (egaux_sans_casse(dom, nd, "gmail.com", 9))
        return 1;
    static const char *const FAMILLES[] = { "yahoo", "hotmail", "outlook" };
    for (size_t i = 0; i < sizeof FAMILLES / sizeof FAMILLES[0]; i++) {
        size_t lf = strlen(FAMILLES[i]);
        if (nd > lf + 1 && dom[lf] == '.' && dom[nd - 1] != '.' &&
            egaux_sans_casse(dom, lf, FAMILLES[i], lf))
            return 1;
    }
    return 0;
}

static int finit_par_sans_casse(const char *s, const char *fin)
{
    size_t ns = strlen(s), nf = strlen(fin);
    return ns >= nf && egaux_sans_casse(s + ns - nf, nf, fin, nf);
}

/* ---------------------------------------------------------------------------------------------
 * Citations (étiquettes, justification)
 * ------------------------------------------------------------------------------------------- */

static int contient_sans_casse(const char *s, size_t n, const char *motif)
{
    size_t m = strlen(motif);
    for (size_t i = 0; i + m <= n; i++)
        if (egaux_sans_casse(s + i, m, motif, m))
            return 1;
    return 0;
}

/* Copie dans dst (cap octets) la valeur v sans blancs autour, coupée à max_points points de code
 * (« … » ajouté si ellipse). 0 si v ne peut pas être citée : UTF-8 invalide, caractère de
 * contrôle ou de direction, « @ », lien, ou rien à citer. */
static int citer(const char *v, size_t n, char *dst, size_t cap, size_t max_points, int ellipse)
{
    static const char *const LIENS[] = { "://", "www.", "http:", "https:", "mailto:" };
    while (n > 0 && blanc(*v)) {
        v++;
        n--;
    }
    while (n > 0 && blanc(v[n - 1]))
        n--;
    if (n == 0 || cap < 8 || max_points < 2)
        return 0;
    for (size_t i = 0; i < sizeof LIENS / sizeof LIENS[0]; i++)
        if (contient_sans_casse(v, n, LIENS[i]))
            return 0;
    const unsigned char *p = (const unsigned char *)v;
    size_t total = 0;
    for (size_t i = 0; i < n; total++) {
        size_t l = utf8_sequence_valide(p + i, n - i);
        if (l == 0)
            return 0;
        uint32_t cp = decoder_point(p + i, l);
        if (cp < 0x20 || cp == '@' || (cp >= 0x7F && cp <= 0x9F) || (cp >= 0x200B && cp <= 0x200F) ||
            (cp >= 0x2028 && cp <= 0x202E) || (cp >= 0x2066 && cp <= 0x2069) || cp == 0xFEFF)
            return 0;
        i += l;
    }
    /* Trop long : plus long préfixe qui tient (points et octets, place de « … » comprise), sans
     * couper de caractère. */
    int coupe = total > max_points || n > cap - 1;
    size_t max_p = max_points, max_o = cap - 1;
    if (coupe && ellipse) {
        max_p -= 1;
        max_o -= 3;
    }
    size_t garde = 0, points = 0;
    while (garde < n) {
        size_t l = utf8_sequence_valide(p + garde, n - garde);
        if (points + 1 > max_p || garde + l > max_o)
            break;
        garde += l;
        points++;
    }
    while (garde > 0 && blanc(v[garde - 1]))
        garde--;
    if (garde == 0)
        return 0;
    memcpy(dst, v, garde);
    if (coupe && ellipse) {
        memcpy(dst + garde, ELLIPSE, 3);
        garde += 3;
    }
    dst[garde] = '\0';
    return 1;
}

/* Justification en cours de rédaction : 120 points de code au plus, dont 2 réservés à « … ». */
typedef struct {
    char  *dst;
    size_t cap;
    size_t octets;
    size_t points;
    int    coupee;
} Redaction;

static void ajouter_indice(Redaction *r, const char *indice)
{
    if (r->coupee || indice[0] == '\0')
        return;
    const size_t limite = CLASSIFICATION_JUSTIFICATION_POINTS - 2;
    const char *sep = r->octets > 0 ? " + " : "";
    size_t ns = strlen(sep), ni = strlen(indice), pi = utf8_compter_points(indice);
    if (r->points + ns + pi <= limite && r->octets + ns + ni + 4 < r->cap) {
        memcpy(r->dst + r->octets, sep, ns);
        memcpy(r->dst + r->octets + ns, indice, ni);
        r->octets += ns + ni;
        r->points += ns + pi;
        r->dst[r->octets] = '\0';
        return;
    }
    r->coupee = 1;
    if (r->octets == 0) {   /* premier indice trop long : on le coupe */
        size_t garde = 0, points = 0;
        while (indice[garde] != '\0') {
            size_t l = utf8_sequence_valide((const unsigned char *)indice + garde, ni - garde);
            if (l == 0 || points + 1 > limite || garde + l + 4 >= r->cap)
                break;
            garde += l;
            points++;
        }
        memcpy(r->dst, indice, garde);
        r->octets = garde;
        r->points = points;
        r->dst[garde] = '\0';
    }
}

static void finir_redaction(Redaction *r)
{
    if (r->coupee && r->octets > 0) {
        memcpy(r->dst + r->octets, " " ELLIPSE, 4);
        r->octets += 4;
        r->points += 2;
        r->dst[r->octets] = '\0';
    }
}

/* Concatène des morceaux dans tampon (cap octets) ; coupe proprement si besoin (jamais au milieu
 * d'un caractère, car chaque morceau est ajouté en entier ou pas du tout). */
static void composer(char *tampon, size_t cap, const char *a, const char *b, const char *c)
{
    const char *morceaux[3] = { a, b, c };
    size_t n = 0;
    tampon[0] = '\0';
    for (size_t i = 0; i < 3; i++) {
        if (morceaux[i] == NULL)
            continue;
        size_t l = strlen(morceaux[i]);
        if (n + l >= cap)
            return;
        memcpy(tampon + n, morceaux[i], l + 1);
        n += l;
    }
}

/* ---------------------------------------------------------------------------------------------
 * Classement
 * ------------------------------------------------------------------------------------------- */

static void remplir_simple(Classification *out, Categorie c, float confiance, const char *justification)
{
    memset(out, 0, sizeof *out);
    out->categorie = c;
    out->confiance = confiance;
    size_t n = strlen(justification);
    if (n >= sizeof out->justification)
        n = sizeof out->justification - 1;
    memcpy(out->justification, justification, n);
    out->justification[n] = '\0';
}

static int structure_ecole(Categorie c)
{
    return c == CAT_COURS || c == CAT_DEVOIR || c == CAT_EXAMEN || c == CAT_ADMINISTRATION;
}

int regles_classer_sure(const Email *e, const char *texte_nettoye, int suspect,
                        const RegleClassement *regles, size_t nb, Classification *out,
                        unsigned char *declenchees, int *tres_sure)
{
    if (tres_sure != NULL)
        *tres_sure = 0;
    if (e == NULL || out == NULL || (regles == NULL && nb > 0))
        return SM_ERR_ARGUMENT;
    if (declenchees != NULL && nb > 0)
        memset(declenchees, 0, nb);

    if (suspect) {   /* F8 : rien d'autre n'est regardé */
        remplir_simple(out, CAT_SUSPECT, 1.0f,
                       "signal\xC3\xA9 par les contr\xC3\xB4les de s\xC3\xA9" "curit\xC3\xA9");
        return SM_OK;
    }

    Arene *a = arene_creer(0);
    if (a == NULL)
        goto memoire;

    /* Expéditeur et domaine. */
    const char *adresse = e->de_adresse != NULL ? e->de_adresse : "";
    size_t n_adresse = longueur_bornee(adresse, VALEUR_OCTETS_MAX + 1);
    const char *dom = e->domaine != NULL ? e->domaine : "";
    size_t n_dom = longueur_bornee(dom, VALEUR_OCTETS_MAX + 1);
    if (n_dom == 0 && n_adresse <= VALEUR_OCTETS_MAX) {
        const char *arobase = strrchr(adresse, '@');
        if (arobase != NULL) {
            dom = arobase + 1;
            n_dom = strlen(dom);
        }
    }
    if (n_dom > VALEUR_OCTETS_MAX)
        n_dom = 0;
    if (n_adresse > VALEUR_OCTETS_MAX)
        n_adresse = 0;

    long long scores[CAT_NB] = { 0 };
    int fort[CAT_NB] = { 0 };   /* plus fort indice venu d'une règle ou d'un mot-clé (égalités) */
    long exp_cat[CAT_NB], dom_cat[CAT_NB];   /* première règle d'expéditeur / de domaine par catégorie */
    for (int c = 0; c < CAT_NB; c++)
        exp_cat[c] = dom_cat[c] = -1;
    const char *ecole = NULL;                /* domaine de l'école reconnu */
    size_t n_ecole = 0;

    int *apport = arene_alloc_tableau(a, nb == 0 ? 1 : nb, sizeof *apport);
    Entree *entrees = arene_alloc_tableau(a, NB_MOTS_CLES + NB_EXPRESSIONS +
                                             (nb < REGLES_MOTS_CLES_MAX ? nb : REGLES_MOTS_CLES_MAX),
                                          sizeof *entrees);
    if (apport == NULL || entrees == NULL)
        goto memoire;
    size_t nb_entrees = 0, nb_mots_regles = 0;

    /* 1. Règles de la base. */
    for (size_t i = 0; i < nb; i++) {
        const RegleClassement *r = &regles[i];
        apport[i] = APPORT_AUCUN;
        if (r->champ == NULL || r->valeur == NULL || !categorie_valide((int)r->categorie))
            continue;
        const char *v;
        size_t nv;
        if (strcmp(r->champ, REGLE_CHAMP_EXPEDITEUR) == 0) {
            if (r->categorie == CAT_INCONNU || !valeur_utile(r->valeur, 0, &v, &nv))
                continue;
            if (n_adresse > 0 && egaux_sans_casse(adresse, n_adresse, v, nv)) {
                scores[r->categorie] += POINTS_EXPEDITEUR;
                apport[i] = (int)r->categorie;
                if (exp_cat[r->categorie] < 0)
                    exp_cat[r->categorie] = (long)i;
            }
        } else if (strcmp(r->champ, REGLE_CHAMP_DOMAINE) == 0) {
            if (!valeur_utile(r->valeur, 1, &v, &nv) || n_dom == 0 || !dans_domaine(dom, n_dom, v, nv))
                continue;
            if (r->categorie == CAT_INCONNU) {
                apport[i] = APPORT_ECOLE;
                if (ecole == NULL) {
                    ecole = v;
                    n_ecole = nv;
                }
            } else {
                scores[r->categorie] += POINTS_DOMAINE;
                apport[i] = (int)r->categorie;
                if (dom_cat[r->categorie] < 0)
                    dom_cat[r->categorie] = (long)i;
            }
        } else if (strcmp(r->champ, REGLE_CHAMP_MOT_CLE) == 0) {
            if (r->categorie == CAT_INCONNU || nb_mots_regles >= REGLES_MOTS_CLES_MAX ||
                longueur_bornee(r->valeur, REGLES_MOT_CLE_OCTETS + 1) > REGLES_MOT_CLE_OCTETS)
                continue;
            Entree *x = &entrees[nb_entrees];
            if (preparer_entree(a, x, r->valeur, r->categorie, (long)i, nb_mots_regles) != SM_OK)
                goto memoire;
            if (x->suite.nb == 0 || x->suite.nb > REGLES_MOT_CLE_MOTS_MAX)
                continue;
            nb_entrees++;
            nb_mots_regles++;
        }
    }

    /* 2. Mots-clés intégrés et expressions neutres. */
    for (size_t k = 0; k < NB_MOTS_CLES; k++)
        if (preparer_entree(a, &entrees[nb_entrees++], MOTS_CLES[k].forme, MOTS_CLES[k].categorie,
                            -1, RANG_INTEGRE + k) != SM_OK)
            goto memoire;
    for (size_t k = 0; k < NB_EXPRESSIONS; k++)
        if (preparer_entree(a, &entrees[nb_entrees++], EXPRESSIONS_NEUTRES[k], CAT_NB, -1,
                            RANG_EXPRESSION + k) != SM_OK)
            goto memoire;

    /* Tri, puis une seule entrée par suite de jetons (la règle avant le mot-clé intégré). */
    Entree **tri = arene_alloc_tableau(a, nb_entrees, sizeof *tri);
    Entree **tri_regles = arene_alloc_tableau(a, nb_entrees, sizeof *tri_regles);
    if (tri == NULL || tri_regles == NULL)
        goto memoire;
    for (size_t k = 0; k < nb_entrees; k++)
        tri[k] = &entrees[k];
    qsort(tri, nb_entrees, sizeof *tri, comparer_entrees);
    size_t nb_tri = 0, nb_tri_regles = 0;
    for (size_t k = 0; k < nb_entrees; k++) {
        if (nb_tri > 0 && comparer_suites(tri[nb_tri - 1], tri[k]) == 0)
            continue;
        tri[nb_tri++] = tri[k];
        if (tri[k]->regle >= 0)
            tri_regles[nb_tri_regles++] = tri[k];
    }

    /* Recherche dans l'objet, le texte nettoyé et le nom affiché (règles seulement). */
    Jetons j;
    size_t ordre = 0;
    const char *objet = e->objet != NULL ? e->objet : "";
    if (decouper(a, objet, longueur_bornee(objet, REGLES_OBJET_MAX), 1, &j) != SM_OK)
        goto memoire;
    chercher(tri, nb_tri, &j, CHAMP_OBJET, &ordre);
    if (texte_nettoye != NULL) {
        if (decouper(a, texte_nettoye, longueur_bornee(texte_nettoye, REGLES_TEXTE_MAX), 1, &j) != SM_OK)
            goto memoire;
        chercher(tri, nb_tri, &j, CHAMP_TEXTE, &ordre);
    }
    if (e->de_nom != NULL && nb_tri_regles > 0) {
        if (decouper(a, e->de_nom, longueur_bornee(e->de_nom, REGLES_OBJET_MAX), 1, &j) != SM_OK)
            goto memoire;
        chercher(tri_regles, nb_tri_regles, &j, CHAMP_NOM, &ordre);
    }

    int desabonnement = 0;
    size_t nb_trouvees = 0;
    for (size_t k = 0; k < nb_tri; k++) {
        Entree *x = tri[k];
        if (x->categorie == CAT_NB)
            continue;
        x->points = POINTS_OBJET * x->vu[CHAMP_OBJET] + POINTS_TEXTE * x->vu[CHAMP_TEXTE] +
                    POINTS_NOM * x->vu[CHAMP_NOM];
        if (x->points == 0)
            continue;
        scores[x->categorie] += x->points;
        if (x->points > fort[x->categorie])
            fort[x->categorie] = x->points;
        if (x->regle >= 0)
            apport[x->regle] = (int)x->categorie;
        if (x->desabonnement && (x->vu[CHAMP_OBJET] || x->vu[CHAMP_TEXTE]))
            desabonnement = 1;
        tri[nb_trouvees++] = x;   /* tri ne sert plus qu'aux entrées trouvées */
    }

    /* 3. Structure. */
    if (ecole == NULL && n_dom > 0 && dans_domaine(dom, n_dom, DOMAINE_ECOLE, strlen(DOMAINE_ECOLE))) {
        ecole = DOMAINE_ECOLE;
        n_ecole = strlen(DOMAINE_ECOLE);
    }
    if (ecole != NULL)
        for (int c = 0; c < CAT_NB; c++)
            if (structure_ecole((Categorie)c))
                scores[c] += POINTS_ECOLE;
    int ics = 0;
    if (e->pieces != NULL)
        for (size_t k = 0; k < e->nb_pieces && !ics; k++) {
            const PieceJointe *p = &e->pieces[k];
            ics = (p->nom != NULL && finit_par_sans_casse(p->nom, ".ics")) ||
                  (p->type_declare != NULL &&
                   egaux_sans_casse(p->type_declare, strlen(p->type_declare), "text/calendar", 13));
        }
    if (ics)
        scores[CAT_EVENEMENT] += POINTS_ICS;
    if (e->entetes.liste != NULL && entetes_trouver(&e->entetes, "List-Unsubscribe") != NULL)
        desabonnement = 1;
    if (desabonnement)
        scores[CAT_PUBLICITE] += POINTS_DESABONNEMENT;
    int personnel = 0;
    long long total = 0;
    for (int c = 0; c < CAT_NB; c++)
        total += scores[c];
    if (total == 0 && n_dom > 0 && domaine_personnel(dom, n_dom)) {
        scores[CAT_PERSONNEL] = POINTS_PERSONNEL;
        personnel = 1;
    }

    /* Catégorie retenue et confiance. À score égal, le plus fort indice de règle ou de mot-clé
     * départage (un bonus de structure seul ne compte pas), puis l'ordre de l'énumération. */
    for (int c = 0; c < CAT_NB; c++) {
        if (exp_cat[c] >= 0 && fort[c] < POINTS_EXPEDITEUR)
            fort[c] = POINTS_EXPEDITEUR;
        if (dom_cat[c] >= 0 && fort[c] < POINTS_DOMAINE)
            fort[c] = POINTS_DOMAINE;
    }
    int meilleure = 0;
    for (int c = 1; c < CAT_NB; c++)
        if (scores[c] > scores[meilleure] || (scores[c] == scores[meilleure] && fort[c] > fort[meilleure]))
            meilleure = c;
    if (scores[meilleure] == 0) {
        remplir_simple(out, CAT_INCONNU, CONFIANCE_INCONNU,
                       "aucune r\xC3\xA8gle ni aucun mot-cl\xC3\xA9 reconnu");
        arene_liberer(a);
        return SM_OK;
    }
    Categorie retenue = (Categorie)meilleure;
    long long second = 0;
    for (int c = 0; c < CAT_NB; c++)
        if (c != meilleure && scores[c] > second)
            second = scores[c];
    double conf = 0.5 + 0.5 * (double)(scores[meilleure] - second) / (double)(scores[meilleure] + 1);
    if (conf > CONFIANCE_MAX)
        conf = CONFIANCE_MAX;
    int mot_cle_retenu = 0;
    for (size_t k = 0; k < nb_trouvees; k++)
        if (tri[k]->categorie == retenue && (tri[k]->vu[CHAMP_OBJET] || tri[k]->vu[CHAMP_TEXTE]))
            mot_cle_retenu = 1;
    if (exp_cat[retenue] >= 0 && mot_cle_retenu && conf < CONFIANCE_SURE)
        conf = CONFIANCE_SURE;
    if (tres_sure != NULL)
        *tres_sure = exp_cat[retenue] >= 0 && mot_cle_retenu;

    memset(out, 0, sizeof *out);
    out->categorie = retenue;
    out->confiance = (float)conf;

    if (declenchees != NULL)
        for (size_t i = 0; i < nb; i++)
            declenchees[i] = (unsigned char)(apport[i] == (int)retenue ||
                                             (apport[i] == APPORT_ECOLE && structure_ecole(retenue)));

    /* Étiquettes. */
    for (size_t k = 0; k < nb_trouvees; k++)
        tri[k]->autre_categorie = tri[k]->categorie != retenue;
    qsort(tri, nb_trouvees, sizeof *tri, comparer_forces);
    for (size_t k = 0; k < nb_trouvees && out->nb_etiquettes < CLASSIFICATION_ETIQUETTES_MAX; k++)
        if (citer(tri[k]->forme, strlen(tri[k]->forme), out->etiquettes[out->nb_etiquettes],
                  CLASSIFICATION_ETIQUETTE_OCTETS, CLASSIFICATION_ETIQUETTE_OCTETS, 0))
            out->nb_etiquettes++;

    /* Justification : les indices de la catégorie retenue, du plus fort au plus faible. */
    Redaction r = { out->justification, sizeof out->justification, 0, 0, 0 };
    /* Une citation fait au plus CITATION_POINTS × 4 octets + « … » ; une liste de mots-clés, au
     * plus CITATIONS_MOTS citations entourées de guillemets : indice les contient toutes. */
    char citation[CITATION_POINTS * 4 + 8];
    char indice[CITATIONS_MOTS * (sizeof citation + 16) + 64];
    if (exp_cat[retenue] >= 0) {
        const char *v = regles[exp_cat[retenue]].valeur;
        size_t nv = longueur_bornee(v, VALEUR_OCTETS_MAX);
        const char *arobase = memchr(v, '@', nv);
        if (citer(v, arobase != NULL ? (size_t)(arobase - v) : nv, citation, sizeof citation,
                  CITATION_POINTS, 1))
            composer(indice, sizeof indice, "exp\xC3\xA9" "diteur connu ", citation,
                     arobase != NULL ? "@" ELLIPSE : NULL);
        else
            composer(indice, sizeof indice, "exp\xC3\xA9" "diteur connu", NULL, NULL);
        ajouter_indice(&r, indice);
    }
    const Entree *par_nom = NULL;
    for (size_t k = 0; k < nb_trouvees && par_nom == NULL; k++)
        if (tri[k]->categorie == retenue && tri[k]->vu[CHAMP_NOM])
            par_nom = tri[k];
    if (par_nom != NULL) {
        if (citer(par_nom->forme, strlen(par_nom->forme), citation, sizeof citation, CITATION_POINTS, 1))
            composer(indice, sizeof indice, "nom de l'exp\xC3\xA9" "diteur \xC2\xAB ", citation, " \xC2\xBB");
        else
            composer(indice, sizeof indice, "nom de l'exp\xC3\xA9" "diteur connu", NULL, NULL);
        ajouter_indice(&r, indice);
    }
    if (dom_cat[retenue] >= 0) {
        const char *v;
        size_t nv;
        if (valeur_utile(regles[dom_cat[retenue]].valeur, 1, &v, &nv) &&
            citer(v, nv, citation, sizeof citation, CITATION_POINTS, 1))
            composer(indice, sizeof indice, "domaine connu ", citation, NULL);
        else
            composer(indice, sizeof indice, "domaine connu", NULL, NULL);
        ajouter_indice(&r, indice);
    }
    size_t cites = 0, non_cites = 0;
    char mots[sizeof indice - 16];
    mots[0] = '\0';
    size_t n_mots = 0;
    for (size_t k = 0; k < nb_trouvees && cites < CITATIONS_MOTS; k++) {
        const Entree *x = tri[k];
        if (x == par_nom || x->categorie != retenue || !(x->vu[CHAMP_OBJET] || x->vu[CHAMP_TEXTE]))
            continue;
        if (!citer(x->forme, strlen(x->forme), citation, sizeof citation, CITATION_POINTS, 1)) {
            non_cites++;   /* valeur de règle qui ressemble à un lien, etc. */
            continue;
        }
        composer(indice, sizeof indice, cites > 0 ? ", \xC2\xAB " : "\xC2\xAB ", citation, " \xC2\xBB");
        size_t l = strlen(indice);
        if (n_mots + l >= sizeof mots)
            break;
        memcpy(mots + n_mots, indice, l + 1);
        n_mots += l;
        cites++;
    }
    if (cites > 0) {
        composer(indice, sizeof indice, cites > 1 ? "mots-cl\xC3\xA9s " : "mot-cl\xC3\xA9 ", mots, NULL);
        ajouter_indice(&r, indice);
    } else if (non_cites > 0) {
        ajouter_indice(&r, "mot-cl\xC3\xA9 d'une r\xC3\xA8gle");
    }
    if (ics && retenue == CAT_EVENEMENT)
        ajouter_indice(&r, "invitation .ics jointe");
    if (desabonnement && retenue == CAT_PUBLICITE)
        ajouter_indice(&r, "d\xC3\xA9sabonnement propos\xC3\xA9");
    if (ecole != NULL && structure_ecole(retenue)) {
        if (citer(ecole, n_ecole, citation, sizeof citation, CITATION_POINTS, 1))
            composer(indice, sizeof indice, "domaine de l'\xC3\xA9" "cole ", citation, NULL);
        else
            composer(indice, sizeof indice, "domaine de l'\xC3\xA9" "cole", NULL, NULL);
        ajouter_indice(&r, indice);
    }
    if (personnel) {
        if (citer(dom, n_dom, citation, sizeof citation, CITATION_POINTS, 1))
            composer(indice, sizeof indice, "adresse personnelle ", citation, ", aucun autre indice");
        else
            composer(indice, sizeof indice, "adresse personnelle, aucun autre indice", NULL, NULL);
        ajouter_indice(&r, indice);
    }
    if (r.octets == 0)   /* ne devrait pas arriver : il y a au moins un indice */
        ajouter_indice(&r, "classement par r\xC3\xA8gles");
    finir_redaction(&r);

    arene_liberer(a);
    return SM_OK;

memoire:
    arene_liberer(a);
    if (declenchees != NULL && nb > 0)
        memset(declenchees, 0, nb);
    remplir_simple(out, CAT_INCONNU, CONFIANCE_INCONNU,
                   "classement impossible : m\xC3\xA9moire insuffisante");
    return SM_ERR_MEMOIRE;
}

int regles_classer_detail(const Email *e, const char *texte_nettoye, int suspect,
                          const RegleClassement *regles, size_t nb, Classification *out,
                          unsigned char *declenchees)
{
    return regles_classer_sure(e, texte_nettoye, suspect, regles, nb, out, declenchees, NULL);
}

int regles_classer(const Email *e, const char *texte_nettoye, int suspect,
                   const RegleClassement *regles, size_t nb, Classification *out)
{
    return regles_classer_detail(e, texte_nettoye, suspect, regles, nb, out, NULL);
}
