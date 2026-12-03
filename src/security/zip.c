/* zip.c — inspection d'une archive ZIP par son répertoire central (voir zip.h). */
#include "security/zip.h"
#include "security/magic.h"
#include "security/pieces.h"
#include "util/erreurs.h"
#include "util/format.h"

#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ZLIB_CONST
#include <zlib.h>

/* Signatures (petit-boutiste) et tailles fixes des structures (APPNOTE 4.3). */
#define SIG_LOCAL        0x04034b50u
#define SIG_CENTRAL      0x02014b50u
#define SIG_DESCRIPTEUR  0x08074b50u
#define SIG_LOCALISATEUR_ZIP64 0x07064b50u
#define TAILLE_LOCAL     30u
#define TAILLE_CENTRAL   46u
#define TAILLE_FIN       22u
#define COMMENTAIRE_MAX  65535u

/* Drapeaux : bit 0 chiffré, bit 3 descripteur de données, bit 6 chiffrement fort, bit 13
 * répertoire central chiffré. 7-Zip, l'Explorateur et Python ne regardent que le bit 0 : les bits
 * 6 et 13 sans lui ne chiffrent rien (l'entrée s'extrait en clair), c'est une archive mal formée. */
#define DRAPEAU_CHIFFRE     0x0001u
#define DRAPEAUX_CHIFFRE_FORT (0x0040u | 0x2000u)
#define DRAPEAU_DESCRIPTEUR 0x0008u
/* Drapeaux qui doivent être identiques dans l'en-tête local et le répertoire central. */
#define DRAPEAUX_COMPARES   (DRAPEAU_CHIFFRE | DRAPEAUX_CHIFFRE_FORT | DRAPEAU_DESCRIPTEUR)

static uint32_t lire16(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t lire32(const unsigned char *p)
{
    return lire16(p) | (lire16(p + 2) << 16);
}

void zip_budget_init(BudgetZip *b)
{
    b->octets = ZIP_BUDGET_OCTETS;
    b->entrees = ZIP_BUDGET_ENTREES;
    b->seuils.ratio_max = ZIP_RATIO_MAX;
    b->seuils.total_max = ZIP_TOTAL_MAX;
    b->seuils.nb_max = ZIP_NB_MAX;
    b->seuils.profondeur_max = ZIP_PROFONDEUR_MAX;
}

/* ---------- Règles et alertes ---------- */

typedef enum {
    R_MALFORME, R_ZIP64, R_MULTIVOLUME, R_METHODE,
    R_RATIO, R_TOTAL, R_NB, R_IMBRICATION, R_CHEVAUCHEMENT, R_CHEMIN, R_DEPASSEMENT,
    R_EXT_EXEC, R_DOUBLE_EXT, R_BIDI, R_CONTENU_EXEC, R_MACRO, R_TROP_GROS, R_TYPE,
    R_CHIFFRE, R_NON_INSPECTABLE, R_TYPE_MOYEN, R_EXT_EXEC_MOYEN, R_CONTENU_EXEC_MOYEN,
    R_CHEMIN_MOYEN, R_PAQUET,
    R_NB_REGLES
} Regle;

_Static_assert(R_NB_REGLES <= 32, "une règle par bit de Contexte.vues");

/* Nom de la règle, gravité, et code renvoyé quand elle est haute. */
static const struct {
    const char *nom;
    Gravite     gravite;
    int         code;
} REGLES[R_NB_REGLES] = {
    [R_MALFORME]       = { "zip_malforme", GRAV_HAUTE, SM_ERR_FORMAT },
    [R_ZIP64]          = { "zip64", GRAV_HAUTE, SM_ERR_FORMAT },
    [R_MULTIVOLUME]    = { "zip_multivolume", GRAV_HAUTE, SM_ERR_FORMAT },
    [R_METHODE]        = { "zip_methode", GRAV_HAUTE, SM_ERR_FORMAT },
    [R_RATIO]          = { "zip_ratio", GRAV_HAUTE, SM_ERR_LIMITE },
    [R_TOTAL]          = { "zip_taille_totale", GRAV_HAUTE, SM_ERR_LIMITE },
    [R_NB]             = { "zip_nb_fichiers", GRAV_HAUTE, SM_ERR_LIMITE },
    [R_IMBRICATION]    = { "zip_imbrication", GRAV_HAUTE, SM_ERR_LIMITE },
    [R_CHEVAUCHEMENT]  = { "zip_chevauchement", GRAV_HAUTE, SM_ERR_LIMITE },
    [R_CHEMIN]         = { "zip_chemin", GRAV_HAUTE, SM_ERR_LIMITE },
    [R_DEPASSEMENT]    = { "zip_depassement", GRAV_HAUTE, SM_ERR_LIMITE },
    [R_EXT_EXEC]       = { "extension_executable", GRAV_HAUTE, SM_ERR_LIMITE },
    [R_DOUBLE_EXT]     = { "double_extension", GRAV_HAUTE, SM_ERR_LIMITE },
    [R_BIDI]           = { "nom_bidi", GRAV_HAUTE, SM_ERR_LIMITE },
    [R_CONTENU_EXEC]   = { "contenu_executable", GRAV_HAUTE, SM_ERR_LIMITE },
    [R_MACRO]          = { "macro_office", GRAV_HAUTE, SM_ERR_LIMITE },
    [R_TROP_GROS]      = { "zip_trop_gros", GRAV_HAUTE, SM_ERR_LIMITE },
    [R_TYPE]           = { "type_incoherent", GRAV_HAUTE, SM_ERR_LIMITE },
    [R_CHIFFRE]        = { "zip_chiffre", GRAV_MOYENNE, SM_OK },
    [R_NON_INSPECTABLE] = { "non_inspectable", GRAV_MOYENNE, SM_OK },
    /* Règle R3 des revues : un contenu qui n'est que du texte ou un format inconnu n'est pas
     * dangereux sous une extension qui en attend un autre. */
    [R_TYPE_MOYEN]     = { "type_incoherent", GRAV_MOYENNE, SM_OK },
    /* Règle R1 : exécutable ou script rangé dans un dossier d'une archive de plus de 3 entrées
     * (projet de TP), contenu MZ sous un dossier de compilation ou de dépendances. */
    [R_EXT_EXEC_MOYEN] = { "extension_executable", GRAV_MOYENNE, SM_OK },
    [R_CONTENU_EXEC_MOYEN] = { "contenu_executable", GRAV_MOYENNE, SM_OK },
    /* Caractère de contrôle dans un nom (« Icon\r » des dossiers macOS) : sans danger pour le
     * chemin, Windows le refuse et 7-Zip le remplace. */
    [R_CHEMIN_MOYEN]   = { "zip_chemin", GRAV_MOYENNE, SM_OK },
    /* Objet Package d'un document Office : fichier extrait et ouvert d'un double clic. */
    [R_PAQUET]         = { "objet_incorpore", GRAV_MOYENNE, SM_OK },
};

/* Au-delà de ce nombre d'entrées, une archive est un projet plutôt qu'un leurre (règle R1). */
#define ENTREES_LEURRE 3

typedef struct {
    ListeAlertes *alertes;
    BudgetZip    *budget;
    int           profondeur;   /* niveaux d'archives (un document OOXML ne compte pas) */
    int           niveau;       /* niveaux de ZIP, documents OOXML compris */
    unsigned     *vues;         /* bit r : règle r déjà signalée pour cette pièce jointe */
    int           code;         /* le pire code rencontré */
    size_t        nb_entrees;   /* entrées du répertoire central de cette archive */
    int           document;     /* le nom permet un document OOXML (docx, xlsx…) */
    int           partie_principale; /* word/document.xml, xl/workbook.xml… présent */
} Contexte;

/* Ordre de gravité des codes : mémoire > format > limite > OK. */
static int rang(int code)
{
    switch (code) {
    case SM_OK:         return 0;
    case SM_ERR_LIMITE: return 1;
    case SM_ERR_FORMAT: return 2;
    default:            return 3;
    }
}

static void fixer_code(Contexte *c, int code)
{
    if (rang(code) > rang(c->code))
        c->code = code;
}

static void signaler(Contexte *c, Regle r, const char *fmt, ...) SM_FORMAT_PRINTF(3, 4);

/* Ajoute l'alerte de la règle r, une seule fois par pièce jointe (archives imbriquées comprises). */
static void signaler(Contexte *c, Regle r, const char *fmt, ...)
{
    if (REGLES[r].gravite == GRAV_HAUTE)
        fixer_code(c, REGLES[r].code);
    if (*c->vues & (1u << r))
        return;
    *c->vues |= 1u << r;
    char detail[sizeof(((AlerteSecu *)0)->detail)];
    va_list args;
    va_start(args, fmt);
    vsnprintf(detail, sizeof detail, fmt, args);
    va_end(args);
    if (alertes_ajouter(c->alertes, "pj", REGLES[r].nom, REGLES[r].gravite, "%s", detail) != SM_OK)
        fixer_code(c, SM_ERR_MEMOIRE);
}

#define MAL_FORME "archive ZIP mal form\xC3\xA9" "e : "

/* v en décimal, chiffres groupés par trois (« 1 200 ») ; t doit faire au moins 32 octets. */
static const char *milliers(uint64_t v, char *t)
{
    char chiffres[24];
    int n = 0;
    do {
        chiffres[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v != 0);
    size_t k = 0;
    for (int i = n - 1; i >= 0; i--) {
        t[k++] = chiffres[i];
        if (i > 0 && i % 3 == 0)
            t[k++] = ' ';
    }
    t[k] = '\0';
    return t;
}

/* ---------- Noms des entrées ---------- */

static unsigned char minuscule(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + ('a' - 'A')) : c;
}

/* s[0..n) vaut-il mot (en minuscules) sans tenir compte de la casse ? */
static int egal_mot(const unsigned char *s, size_t n, const char *mot)
{
    size_t m = strlen(mot);
    if (n != m)
        return 0;
    for (size_t i = 0; i < m; i++)
        if (minuscule(s[i]) != (unsigned char)mot[i])
            return 0;
    return 1;
}

/* mot (en minuscules) apparaît-il dans s[0..n), sans tenir compte de la casse ? */
static int contient_mot(const unsigned char *s, size_t n, const char *mot)
{
    size_t m = strlen(mot);
    for (size_t i = 0; m <= n && i <= n - m; i++)
        if (egal_mot(s + i, m, mot))
            return 1;
    return 0;
}

static int est_separateur(unsigned char c)
{
    return c == '/' || c == '\\';
}

/* Un des composants du chemin vaut-il mot (casse ignorée) ? */
static int contient_composant(const unsigned char *s, size_t n, const char *mot)
{
    size_t debut = 0;
    for (size_t i = 0; i <= n; i++) {
        if (i < n && !est_separateur(s[i]))
            continue;
        if (egal_mot(s + debut, i - debut, mot))
            return 1;
        debut = i + 1;
    }
    return 0;
}

/* Raison pour laquelle le chemin est dangereux à l'extraction, ou NULL. Windows ignore les points
 * et espaces de fin d'un composant : « .. », « ... » et « .. » suivi d'espaces remontent tous. */
static const char *chemin_dangereux(const unsigned char *s, size_t n)
{
    if (n == 0)
        return "nom vide";
    if (est_separateur(s[0]))
        return "chemin absolu";
    for (size_t i = 0; i < n; i++) {
        if (s[i] == 0)
            return "octet nul";
        if (s[i] == ':')
            return "lecteur ou flux de donn\xC3\xA9" "es";
    }
    size_t debut = 0;
    for (size_t i = 0; i <= n; i++) {
        if (i < n && !est_separateur(s[i]))
            continue;
        size_t points = 0, autres = 0;
        for (size_t k = debut; k < i; k++) {
            if (s[k] == '.')
                points++;
            else if (s[k] != ' ')
                autres++;
        }
        if (points >= 2 && autres == 0)
            return "remont\xC3\xA9" "e ..";
        debut = i + 1;
    }
    return NULL;
}

/* Dossiers de compilation ou de dépendances (règle R1), casse ignorée. */
static const char *const DOSSIERS_BUILD[] = {
    "bin", "obj", "build", "debug", "release", "target", "dist", "out", "venv", ".venv",
    "node_modules", "__pycache__", ".git",
};

/* Compte les dossiers du chemin s[0..n) (composants avant le dernier, hors vides et « . ») et dit
 * si l'un d'eux est un dossier de compilation ou de dépendances. */
static size_t dossiers_du_chemin(const unsigned char *s, size_t n, int *build)
{
    size_t dossiers = 0, debut = 0;
    *build = 0;
    for (size_t i = 0; i < n; i++) {
        if (!est_separateur(s[i]))
            continue;
        size_t lg = i - debut;
        if (lg > 0 && !(lg == 1 && s[debut] == '.')) {
            dossiers++;
            for (size_t k = 0; k < sizeof DOSSIERS_BUILD / sizeof DOSSIERS_BUILD[0]; k++)
                if (egal_mot(s + debut, lg, DOSSIERS_BUILD[k]))
                    *build = 1;
        }
        debut = i + 1;
    }
    return dossiers;
}

/* Un exécutable nommé s[0..n) est-il un leurre à bloquer (règle R1) : à la racine de l'archive,
 * ou dans une archive de ENTREES_LEURRE entrées ou moins ? */
static int executable_leurre(const Contexte *c, const unsigned char *s, size_t n)
{
    int build;
    return c->nb_entrees <= ENTREES_LEURRE || dossiers_du_chemin(s, n, &build) == 0;
}

/* Un contenu exécutable (MZ, ELF) au chemin s[0..n) est-il à bloquer (règle R1) : partout, sauf
 * sous un dossier de compilation ou de dépendances d'une archive de plus de ENTREES_LEURRE
 * entrées ? */
static int contenu_executable_bloque(const Contexte *c, const unsigned char *s, size_t n)
{
    int build;
    dossiers_du_chemin(s, n, &build);
    return c->nb_entrees <= ENTREES_LEURRE || !build;
}

/* ---------- Répertoire central ---------- */

typedef struct {
    const unsigned char *nom;
    uint32_t lg_nom;
    uint32_t drapeaux, methode, csize, usize, decalage;
    uint64_t donnees;   /* début des données, après l'en-tête local */
    uint64_t fin;       /* fin de la plage occupée : données et descripteur éventuel */
    int      chiffre;
} Entree;

/* Compte, dans les 64 Kio + 22 derniers octets, les signatures de fin du répertoire central
 * (*signatures) et celles qui se terminent exactement à la fin des données, commentaire compris
 * (renvoyé ; *pos reçoit la plus haute). */
static size_t compter_fins(const unsigned char *d, size_t n, size_t *pos, size_t *signatures)
{
    size_t valides = 0;
    *signatures = 0;
    if (n < TAILLE_FIN)
        return 0;
    size_t haut = n - TAILLE_FIN;
    size_t bas = haut > COMMENTAIRE_MAX ? haut - COMMENTAIRE_MAX : 0;
    for (size_t p = haut + 1; p-- > bas;) {
        if (d[p] != 'P' || d[p + 1] != 'K' || d[p + 2] != 5 || d[p + 3] != 6)
            continue;
        (*signatures)++;
        if (p + TAILLE_FIN + lire16(d + p + 20) == n) {
            if (valides == 0)
                *pos = p;
            valides++;
        }
    }
    return valides;
}

int zip_fin_presente(const unsigned char *d, size_t n)
{
    size_t pos, signatures;
    return d != NULL && compter_fins(d, n, &pos, &signatures) > 0;
}

/* Cherche la fin du répertoire central. Une seule fin doit se terminer exactement à la fin des
 * données : sinon deux lecteurs pourraient voir deux archives différentes. */
static int trouver_fin(const unsigned char *d, size_t n, size_t *pos, const char **raison)
{
    *raison = "fin du r\xC3\xA9pertoire central introuvable";
    size_t signatures;
    size_t valides = compter_fins(d, n, pos, &signatures);
    if (valides == 1)
        return 1;
    if (valides > 1)
        *raison = "plusieurs fins de r\xC3\xA9pertoire central";
    else if (signatures > 0)
        *raison = "donn\xC3\xA9" "es apr\xC3\xA8s la fin de l'archive";
    return 0;
}

/* Le champ extra contient-il un bloc ZIP64 (identifiant 0x0001) ? */
static int extra_zip64(const unsigned char *x, size_t n)
{
    size_t p = 0;
    while (n - p >= 4) {
        if (lire16(x + p) == 0x0001)
            return 1;
        size_t lg = lire16(x + p + 2);
        if (n - p - 4 < lg)
            break;
        p += 4 + lg;
    }
    return 0;
}

/* Contrôles sur le nom d'une entrée : chemin, nom piégé, macros, OOXML. */
static void examiner_nom_membre(Contexte *c, const Entree *x, uint32_t systeme, uint32_t attributs,
                                InfoZip *info)
{
    const char *raison = chemin_dangereux(x->nom, x->lg_nom);
    /* Lien symbolique Unix (mode S_IFLNK dans les 16 bits hauts des attributs externes). */
    if (raison == NULL && systeme == 3 && ((attributs >> 16) & 0xF000u) == 0xA000u)
        raison = "lien symbolique";
    if (raison != NULL)
        signaler(c, R_CHEMIN, "chemin dangereux dans l'archive ZIP (%s)", raison);
    for (size_t i = 0; i < x->lg_nom; i++)
        if ((x->nom[i] > 0 && x->nom[i] < 0x20) || x->nom[i] == 0x7F) {
            signaler(c, R_CHEMIN_MOYEN, "caract\xC3\xA8re de contr\xC3\xB4le dans un nom de "
                     "l'archive ZIP");
            break;
        }

    ExamenNom ex;
    pieces_examiner_nom((const char *)x->nom, x->lg_nom, &ex);
    char a[PIECES_EXT_MAX], b[PIECES_EXT_MAX];
    if (ex.bidi != 0)
        signaler(c, R_BIDI, "caract\xC3\xA8re de direction U+%04X dans un nom de l'archive ZIP",
                 (unsigned)ex.bidi);
    if (ex.double_extension) {
        pieces_ext_sure(ex.ext_avant, a);
        pieces_ext_sure(ex.ext, b);
        signaler(c, R_DOUBLE_EXT, "double extension .%s.%s dans l'archive ZIP", a, b);
    } else if (ex.executable && executable_leurre(c, x->nom, x->lg_nom)) {
        pieces_ext_sure(ex.ext, b);
        signaler(c, R_EXT_EXEC, "fichier ex\xC3\xA9" "cutable .%s dans l'archive ZIP", b);
    } else if (ex.executable) {
        pieces_ext_sure(ex.ext, b);
        signaler(c, R_EXT_EXEC_MOYEN, "fichier ex\xC3\xA9" "cutable .%s dans un dossier de "
                 "l'archive ZIP", b);
    }

    size_t debut = 0;
    for (size_t i = 0; i < x->lg_nom; i++)
        if (est_separateur(x->nom[i]))
            debut = i + 1;
    if (egal_mot(x->nom + debut, x->lg_nom - debut, "vbaproject.bin")) {
        info->a_macro_vba = 1;
        signaler(c, R_MACRO, "macro Office (vbaProject.bin)");
    }
    if (contient_composant(x->nom, x->lg_nom, "macrosheets")) {
        info->a_macro_vba = 1;
        signaler(c, R_MACRO, "macro Excel 4.0 (feuille de macros)");
    }
    if (egal_mot(x->nom, x->lg_nom, "[content_types].xml"))
        info->ooxml = 1;
    static const char *const PRINCIPALES[] = {
        "word/document.xml", "xl/workbook.xml", "xl/workbook.bin", "ppt/presentation.xml",
        "visio/document.xml",
    };
    for (size_t i = 0; i < sizeof PRINCIPALES / sizeof PRINCIPALES[0]; i++)
        if (egal_mot(x->nom, x->lg_nom, PRINCIPALES[i]))
            c->partie_principale = 1;
}

/* Noms équivalents : identiques ; ou, pour un nom principal non ASCII (page de code OEM, comme
 * l'écrit Info-ZIP sous Windows), mêmes octets ASCII aux mêmes places, chaque suite d'octets non
 * ASCII de l'un répondant à une suite non ASCII de l'autre. Extension, dossiers et points restent
 * donc identiques. */
static int noms_equivalents(const unsigned char *a, size_t na, const unsigned char *b, size_t nb)
{
    size_t i = 0, j = 0;
    while (i < na && j < nb) {
        if (a[i] < 0x80) {
            if (b[j] != a[i])
                return 0;
            i++;
            j++;
        } else {
            if (b[j] < 0x80)
                return 0;
            while (i < na && a[i] >= 0x80)
                i++;
            while (j < nb && b[j] >= 0x80)
                j++;
        }
    }
    return i == na && j == nb;
}

/* Blocs 0x7075 (nom Unicode d'Info-ZIP) du champ extra ex[0..n) de l'entrée x : 7-Zip, WinRAR et
 * libarchive affichent et extraient ce nom à la place du nom principal. Il doit lui être
 * équivalent, et il subit les mêmes contrôles. */
#define EXTRA_NOM_UNICODE 0x7075u

static void examiner_noms_unicode(Contexte *c, const Entree *x, const unsigned char *ex, size_t n,
                                  InfoZip *info)
{
    size_t p = 0;
    while (n - p >= 4) {
        size_t lg = lire16(ex + p + 2);
        if (n - p - 4 < lg)
            break;
        if (lire16(ex + p) == EXTRA_NOM_UNICODE) {
            if (lg < 5) {
                signaler(c, R_MALFORME, MAL_FORME "nom Unicode tronqu\xC3\xA9");
            } else {
                Entree u = *x;
                u.nom = ex + p + 9;   /* après l'en-tête du bloc, la version et le CRC32 */
                u.lg_nom = (uint32_t)(lg - 5);
                if (!noms_equivalents(x->nom, x->lg_nom, u.nom, u.lg_nom))
                    signaler(c, R_MALFORME, MAL_FORME "nom Unicode diff\xC3\xA9rent du nom de "
                             "l'entr\xC3\xA9" "e");
                examiner_nom_membre(c, &u, 0, 0, info);
            }
        }
        p += 4 + lg;
    }
}

/* Lit les nb entrées du répertoire central d[debut, debut + taille). Renvoie 0 si la structure
 * est illisible (alerte ajoutée), 1 sinon (d'autres alertes ont pu être ajoutées). */
static int lire_repertoire(Contexte *c, const unsigned char *d, uint32_t debut, uint32_t taille,
                           Entree *e, size_t nb, InfoZip *info)
{
    uint64_t p = debut, fin = (uint64_t)debut + taille;
    uint64_t ratio_max = 0;
    int ratio_infini = 0;
    size_t nb_chiffres = 0;
    char t1[32], t2[32];

    for (size_t i = 0; i < nb; i++) {
        if (fin - p < TAILLE_CENTRAL || lire32(d + p) != SIG_CENTRAL) {
            signaler(c, R_MALFORME, MAL_FORME "entr\xC3\xA9" "e du r\xC3\xA9pertoire central "
                     "tronqu\xC3\xA9" "e ou absente");
            return 0;
        }
        const unsigned char *h = d + p;
        uint32_t lg_nom = lire16(h + 28), lg_extra = lire16(h + 30), lg_com = lire16(h + 32);
        if (fin - p - TAILLE_CENTRAL < (uint64_t)lg_nom + lg_extra + lg_com) {
            signaler(c, R_MALFORME, MAL_FORME "entr\xC3\xA9" "e du r\xC3\xA9pertoire central "
                     "tronqu\xC3\xA9" "e ou absente");
            return 0;
        }
        Entree *x = &e[i];
        x->nom = h + TAILLE_CENTRAL;
        x->lg_nom = lg_nom;
        x->drapeaux = lire16(h + 8);
        x->methode = lire16(h + 10);
        x->csize = lire32(h + 20);
        x->usize = lire32(h + 24);
        x->decalage = lire32(h + 42);
        uint32_t systeme = h[5], disque = lire16(h + 34), attributs = lire32(h + 38);
        p += TAILLE_CENTRAL + (uint64_t)lg_nom + lg_extra + lg_com;

        if (x->csize == 0xFFFFFFFFu || x->usize == 0xFFFFFFFFu || x->decalage == 0xFFFFFFFFu
            || disque == 0xFFFFu || extra_zip64(h + TAILLE_CENTRAL + lg_nom, lg_extra)) {
            signaler(c, R_ZIP64, "archive ZIP64 non prise en charge");
            return 0;
        }
        if (disque != 0) {
            signaler(c, R_MULTIVOLUME, "archive ZIP en plusieurs volumes non prise en charge");
            return 0;
        }

        x->chiffre = (x->drapeaux & DRAPEAU_CHIFFRE) != 0;
        if (!x->chiffre && (x->drapeaux & DRAPEAUX_CHIFFRE_FORT) != 0)
            signaler(c, R_MALFORME, MAL_FORME "drapeau de chiffrement fort sans chiffrement");
        if (x->chiffre)
            nb_chiffres++;
        else if (x->methode != 0 && x->methode != 8)
            signaler(c, R_METHODE, "m\xC3\xA9thode de compression %u non prise en charge",
                     (unsigned)x->methode);
        else if (x->methode == 0 && x->csize != x->usize)
            signaler(c, R_MALFORME, MAL_FORME "entr\xC3\xA9" "e stock\xC3\xA9" "e de tailles "
                     "diff\xC3\xA9rentes");

        if (x->usize > 0) {
            if (x->csize == 0)
                ratio_infini = 1;
            else if (x->usize > (uint64_t)c->budget->seuils.ratio_max * x->csize
                     && x->usize / x->csize > ratio_max)
                ratio_max = x->usize / x->csize;
        }
        info->total_annonce += x->usize;   /* au plus 1 000 × 4 Gio : pas de débordement */
        examiner_nom_membre(c, x, systeme, attributs, info);
        examiner_noms_unicode(c, x, h + TAILLE_CENTRAL + lg_nom, lg_extra, info);
    }
    if (p != fin) {
        signaler(c, R_MALFORME, MAL_FORME "taille du r\xC3\xA9pertoire central incoh\xC3\xA9rente");
        return 0;
    }
    if (ratio_infini)
        signaler(c, R_RATIO, "archive ZIP : taux de compression infini");
    else if (ratio_max > 0)
        signaler(c, R_RATIO, "archive ZIP %s pour 1", milliers(ratio_max, t1));
    if (info->total_annonce > c->budget->seuils.total_max)
        signaler(c, R_TOTAL, "archive ZIP de %s Mio annonc\xC3\xA9s (limite %s)",
                 milliers(info->total_annonce >> 20, t1),
                 milliers(c->budget->seuils.total_max >> 20, t2));
    if (nb_chiffres > 0)
        signaler(c, R_CHIFFRE, "%s entr\xC3\xA9" "e(s) chiffr\xC3\xA9" "e(s) dans l'archive ZIP, "
                 "non inspectable(s)", milliers(nb_chiffres, t1));
    return 1;
}

static int comparer_decalages(const void *a, const void *b)
{
    const Entree *x = *(const Entree *const *)a;
    const Entree *y = *(const Entree *const *)b;
    return (x->decalage > y->decalage) - (x->decalage < y->decalage);
}

/* Relit chaque en-tête local : plages [en-tête, fin des données et du descripteur) disjointes et
 * avant le répertoire central, puis en-tête local identique au répertoire central (nom, méthode,
 * chiffrement, tailles) ; son nom Unicode éventuel (0x7075) est examiné aussi. */
static void verifier_plages(Contexte *c, const unsigned char *d, uint32_t debut_cd, Entree *e,
                            size_t nb, InfoZip *info)
{
    if (nb == 0)
        return;
    Entree **tri = malloc(nb * sizeof *tri);
    if (tri == NULL) {
        fixer_code(c, SM_ERR_MEMOIRE);
        return;
    }
    for (size_t i = 0; i < nb; i++)
        tri[i] = &e[i];
    qsort(tri, nb, sizeof *tri, comparer_decalages);
    uint32_t premier = tri[0]->decalage;

    int chevauche = 0;
    for (size_t i = 0; i < nb && !chevauche; i++) {
        Entree *x = tri[i];
        uint64_t off = x->decalage;
        if (off + TAILLE_LOCAL > debut_cd) {
            chevauche = 1;
            break;
        }
        const unsigned char *h = d + off;
        if (lire32(h) != SIG_LOCAL) {
            signaler(c, R_MALFORME, MAL_FORME "en-t\xC3\xAAte local introuvable");
            free(tri);
            return;
        }
        x->donnees = off + TAILLE_LOCAL + lire16(h + 26) + lire16(h + 28);
        x->fin = x->donnees + x->csize;
        if (lire16(h + 6) & DRAPEAU_DESCRIPTEUR) {
            if (x->fin + 4 <= debut_cd && lire32(d + x->fin) == SIG_DESCRIPTEUR)
                x->fin += 16;
            else
                x->fin += 12;
        }
        if (x->fin > debut_cd || (i + 1 < nb && x->fin > tri[i + 1]->decalage))
            chevauche = 1;
    }
    free(tri);
    if (chevauche) {
        signaler(c, R_CHEVAUCHEMENT, "fichiers qui se chevauchent dans l'archive ZIP");
        return;
    }
    /* L'archive commence par sa première entrée : rien devant (données ajoutées, marque
     * PK\x07\x08, en-tête local que seuls les extracteurs en flux verraient). */
    if (premier != 0) {
        signaler(c, R_MALFORME, MAL_FORME "donn\xC3\xA9" "es avant la premi\xC3\xA8re entr\xC3\xA9" "e");
        return;
    }

    for (size_t i = 0; i < nb; i++) {
        const Entree *x = &e[i];
        const unsigned char *h = d + x->decalage;
        uint32_t drapeaux = lire16(h + 6);
        int ok = lire16(h + 26) == x->lg_nom && memcmp(h + TAILLE_LOCAL, x->nom, x->lg_nom) == 0
              && lire16(h + 8) == x->methode
              && (drapeaux & DRAPEAUX_COMPARES) == (x->drapeaux & DRAPEAUX_COMPARES);
        if (ok && !(drapeaux & DRAPEAU_DESCRIPTEUR))
            ok = lire32(h + 18) == x->csize && lire32(h + 22) == x->usize;
        if (!ok) {
            signaler(c, R_MALFORME, MAL_FORME "en-t\xC3\xAAte local diff\xC3\xA9rent du "
                     "r\xC3\xA9pertoire central");
            return;
        }
        /* Le champ extra local finit avant les données, donc avant le répertoire central. */
        examiner_noms_unicode(c, x, h + TAILLE_LOCAL + x->lg_nom, lire16(h + 28), info);
    }
}

/* ---------- Décompression bornée ---------- */

enum { EXT_FIN, EXT_PLEIN, EXT_INVALIDE, EXT_MEMOIRE };

/* Décompresse les csize octets de src (méthode 0 ou 8) dans dst, au plus cap octets.
 * EXT_FIN : flux terminé ; EXT_PLEIN : cap atteint avant la fin ; EXT_INVALIDE : flux corrompu
 * ou tronqué ; EXT_MEMOIRE. *produit reçoit le nombre d'octets écrits. */
static int extraire(const unsigned char *src, uint32_t csize, uint32_t methode, unsigned char *dst,
                    size_t cap, size_t *produit)
{
    *produit = 0;
    if (methode == 0) {
        size_t m = csize < cap ? csize : cap;
        memcpy(dst, src, m);
        *produit = m;
        return csize <= cap ? EXT_FIN : EXT_PLEIN;
    }
    if (cap > UINT_MAX)
        return EXT_MEMOIRE;
    z_stream z;
    memset(&z, 0, sizeof z);
    if (inflateInit2(&z, -15) != Z_OK)
        return EXT_MEMOIRE;
    z.next_in = src;
    z.avail_in = csize;
    z.next_out = dst;
    z.avail_out = (uInt)cap;
    int res;
    for (;;) {
        int r = inflate(&z, Z_NO_FLUSH);
        if (r == Z_STREAM_END) {
            res = EXT_FIN;
            break;
        }
        if (r == Z_MEM_ERROR) {
            res = EXT_MEMOIRE;
            break;
        }
        if (r != Z_OK && r != Z_BUF_ERROR) {
            res = EXT_INVALIDE;
            break;
        }
        if (z.avail_out == 0) {
            res = EXT_PLEIN;
            break;
        }
        if (z.avail_in == 0 || r == Z_BUF_ERROR) {   /* plus d'entrée avant la fin du flux */
            res = EXT_INVALIDE;
            break;
        }
    }
    *produit = cap - z.avail_out;
    inflateEnd(&z);
    return res;
}

/* Vérifie le résultat d'une décompression de l'entrée x. Renvoie 1 si on peut continuer. */
static int verifier_extraction(Contexte *c, const Entree *x, int r, size_t produit)
{
    if (r == EXT_MEMOIRE) {
        fixer_code(c, SM_ERR_MEMOIRE);
        return 0;
    }
    if (produit > x->usize) {
        signaler(c, R_DEPASSEMENT, "entr\xC3\xA9" "e ZIP plus grande que sa taille annonc\xC3\xA9" "e");
        return 0;
    }
    if (r == EXT_INVALIDE) {
        signaler(c, R_MALFORME, MAL_FORME "donn\xC3\xA9" "es compress\xC3\xA9" "es invalides");
        return 0;
    }
    if (r == EXT_FIN && produit < x->usize) {
        signaler(c, R_MALFORME, MAL_FORME "taille r\xC3\xA9" "elle inf\xC3\xA9rieure \xC3\xA0 la "
                 "taille annonc\xC3\xA9" "e");
        return 0;
    }
    return 1;
}

/* Décompresse x en entier dans un tampon alloué (*tampon, à libérer). Renvoie 1 si c'est fait. */
static int extraire_entier(Contexte *c, const unsigned char *d, const Entree *x,
                           unsigned char **tampon, size_t *taille)
{
    *tampon = NULL;
    if (x->usize > ZIP_MEMBRE_MAX || (uint64_t)x->usize + 1 > c->budget->octets) {
        signaler(c, R_TROP_GROS, "membre d'archive trop gros pour \xC3\xAAtre inspect\xC3\xA9 "
                 "(limite de d\xC3\xA9" "compression)");
        return 0;
    }
    size_t cap = (size_t)x->usize + 1;
    unsigned char *t = malloc(cap);
    if (t == NULL) {
        fixer_code(c, SM_ERR_MEMOIRE);
        return 0;
    }
    size_t produit;
    int r = extraire(d + x->donnees, x->csize, x->methode, t, cap, &produit);
    c->budget->octets -= produit;
    if (!verifier_extraction(c, x, r, produit)) {
        free(t);
        return 0;
    }
    *tampon = t;
    *taille = produit;
    return 1;
}

/* Contenu entier de x dans *contenu : l'aperçu s'il est complet, sinon une décompression dans
 * *tampon (à libérer). Renvoie 1 si c'est fait (sinon une alerte est ajoutée). */
static int contenu_entier(Contexte *c, const unsigned char *d, const Entree *x,
                          const unsigned char *apercu, size_t lg, int complet,
                          const unsigned char **contenu, size_t *taille, unsigned char **tampon)
{
    *tampon = NULL;
    *contenu = apercu;
    *taille = lg;
    if (complet)
        return 1;
    if (!extraire_entier(c, d, x, tampon, taille))
        return 0;
    *contenu = *tampon;
    return 1;
}

static int dans(const char *type, const char *const *liste, size_t nb)
{
    for (size_t i = 0; i < nb; i++)
        if (strcmp(type, liste[i]) == 0)
            return 1;
    return 0;
}

static int inspecter(const unsigned char *d, size_t n, int profondeur, int niveau, int document,
                     unsigned *vues, BudgetZip *budget, InfoZip *info, ListeAlertes *alertes);

static void signaler_imbrication(Contexte *c)
{
    int max = c->budget->seuils.profondeur_max;
    signaler(c, R_IMBRICATION, "archives imbriqu\xC3\xA9" "es sur plus de %d niveau%s", max,
             max > 1 ? "x" : "");
}

/* Contrôles sur le contenu d'une entrée, d'après son aperçu (lg octets ; complet si c'est toute
 * l'entrée). */
static void examiner_membre(Contexte *c, const unsigned char *d, const Entree *x,
                            const unsigned char *apercu, size_t lg, int complet, InfoZip *info)
{
    static const char *const ARCHIVES[] = { "zip", "rar", "7z", "gz", "cab", "iso" };
    const char *type = magic_type_reel(apercu, lg);
    if (strcmp(type, "exe") == 0 || strcmp(type, "elf") == 0) {
        if (contenu_executable_bloque(c, x->nom, x->lg_nom))
            signaler(c, R_CONTENU_EXEC, "contenu ex\xC3\xA9" "cutable (%s) dans l'archive ZIP",
                     type);
        else
            signaler(c, R_CONTENU_EXEC_MOYEN, "contenu ex\xC3\xA9" "cutable (%s) dans un dossier "
                     "de compilation de l'archive ZIP", type);
        return;
    }
    if (egal_mot(x->nom, x->lg_nom, "[content_types].xml")) {
        const unsigned char *t;
        size_t n;
        unsigned char *tampon;
        if (!contenu_entier(c, d, x, apercu, lg, complet, &t, &n, &tampon))
            return;
        if (contient_mot(t, n, "vbaproject") || contient_mot(t, n, "macrosheet")) {
            info->a_macro_vba = 1;
            signaler(c, R_MACRO, "macro Office (type de contenu d\xC3\xA9" "clar\xC3\xA9)");
        }
        free(tampon);
        return;
    }
    int texte_ou_inconnu = strcmp(type, "inconnu") == 0 || strcmp(type, "texte") == 0;
    const char *autre = texte_ou_inconnu ? pieces_archive_autre(apercu, lg) : NULL;
    int archive = autre != NULL || dans(type, ARCHIVES, sizeof ARCHIVES / sizeof ARCHIVES[0]);
    if (archive && strcmp(type, "zip") != 0) {
        if (c->profondeur + 1 > c->budget->seuils.profondeur_max)
            signaler_imbrication(c);
        else
            signaler(c, R_NON_INSPECTABLE, "archive %s imbriqu\xC3\xA9" "e non inspectable",
                     autre != NULL ? autre : type);
        return;
    }
    /* Un ZIP imbriqué n'est jugé qu'une fois son répertoire lu (document OOXML ou archive),
     * sauf si le plafond de niveaux est déjà atteint. */
    if (archive && c->niveau + 1 > ZIP_NIVEAUX_MAX) {
        signaler_imbrication(c);
        return;
    }

    /* Une archive ZIP précédée d'autres données (décalages ajustés comme par « zip -A », marque
     * PK\x07\x08…) ne commence pas par sa signature, mais les lecteurs la trouvent par sa fin et
     * l'ouvrent. Sous un nom d'archive ou de document ZIP, le membre est lu en entier pour la
     * chercher ; sous un autre nom, seulement s'il l'est déjà. */
    ExamenNom ex;
    pieces_examiner_nom((const char *)x->nom, x->lg_nom, &ex);
    int nom_zip = pieces_ext_zip(ex.ext);
    int ole = strcmp(type, "ole") == 0;

    /* Archive ou image disque reconnue à son seul nom (VHD fixe, tar v7…) ; un ZIP sous un nom
     * d'image disque aussi, Windows le monterait comme une image. */
    if (pieces_ext_non_inspectable(ex.ext) && (!archive || pieces_ext_image_disque(ex.ext))) {
        char e[PIECES_EXT_MAX];
        pieces_ext_sure(ex.ext, e);
        signaler(c, R_NON_INSPECTABLE, "archive ou image disque .%s non inspectable dans "
                 "l'archive ZIP", e);
    }
    if (!archive && !ole) {
        if (!nom_zip) {
            if (complet && zip_fin_presente(apercu, lg))
                signaler(c, R_MALFORME, MAL_FORME "archive ZIP pr\xC3\xA9" "c\xC3\xA9" "d\xC3\xA9" "e "
                         "d'autres donn\xC3\xA9" "es");
            return;
        }
        const unsigned char *t;
        size_t n;
        unsigned char *tampon;
        if (!contenu_entier(c, d, x, apercu, lg, complet, &t, &n, &tampon))
            return;
        char e[PIECES_EXT_MAX];
        pieces_ext_sure(ex.ext, e);
        if (zip_fin_presente(t, n))
            signaler(c, R_MALFORME, MAL_FORME "archive ZIP pr\xC3\xA9" "c\xC3\xA9" "d\xC3\xA9" "e "
                     "d'autres donn\xC3\xA9" "es");
        else if (!pieces_type_compatible(ex.ext, type))
            signaler(c, texte_ou_inconnu ? R_TYPE_MOYEN : R_TYPE, "extension .%s mais contenu %s "
                     "dans l'archive ZIP", e, strcmp(type, "inconnu") == 0 ? "non reconnu" : type);
        free(tampon);
        return;
    }
    if (nom_zip && !pieces_type_compatible(ex.ext, type)) {
        char e[PIECES_EXT_MAX];
        pieces_ext_sure(ex.ext, e);
        signaler(c, R_TYPE, "extension .%s mais contenu %s dans l'archive ZIP", e, type);
    }

    /* ZIP ou OLE2 imbriqué : il faut le membre entier. */
    const unsigned char *contenu;
    size_t taille;
    unsigned char *tampon;
    if (!contenu_entier(c, d, x, apercu, lg, complet, &contenu, &taille, &tampon))
        return;
    if (archive) {
        InfoZip sous;
        int r = inspecter(contenu, taille, c->profondeur + 1, c->niveau + 1,
                          pieces_ext_ooxml(ex.ext), c->vues, c->budget, &sous,
                          c->alertes);
        if (sous.a_macro_vba)
            info->a_macro_vba = 1;
        fixer_code(c, r);
    } else {
        InfoOle io;
        pieces_ole_examiner(contenu, taille, &io);
        if (io.macro) {
            info->a_macro_vba = 1;
            signaler(c, R_MACRO, "macro Office (projet VBA) dans l'archive ZIP");
        } else if (io.chiffre) {
            signaler(c, R_NON_INSPECTABLE, "document Office prot\xC3\xA9g\xC3\xA9 par mot de passe "
                     "dans l'archive ZIP");
        } else if (io.pieces_msg) {
            signaler(c, R_NON_INSPECTABLE, "\xC3\xA9l\xC3\xA9ment Outlook avec pi\xC3\xA8" "ces "
                     "jointes dans l'archive ZIP");
        } else if (io.illisible) {
            signaler(c, R_NON_INSPECTABLE, "document Office dont un flux est illisible dans "
                     "l'archive ZIP");
        }
        if (io.paquet_executable)
            signaler(c, R_CONTENU_EXEC, "programme incorpor\xC3\xA9 dans un document Office "
                     "(objet Package) de l'archive ZIP");
        else if (io.paquet)
            signaler(c, R_PAQUET, "fichier incorpor\xC3\xA9 dans un document Office (objet "
                     "Package) de l'archive ZIP");
    }
    free(tampon);
}

/* Décompresse l'aperçu de chaque entrée (ZIP_APERCU octets au plus, l'entrée entière si elle
 * est plus petite) et examine son contenu. S'arrête à la première alerte haute. */
static void inspecter_contenu(Contexte *c, const unsigned char *d, const Entree *e, size_t nb,
                              InfoZip *info)
{
    unsigned char *apercu = malloc(ZIP_APERCU + 1);
    if (apercu == NULL) {
        fixer_code(c, SM_ERR_MEMOIRE);
        return;
    }
    for (size_t i = 0; i < nb && c->code == SM_OK; i++) {
        const Entree *x = &e[i];
        if (x->chiffre || x->usize == 0)
            continue;
        int complet = x->usize <= ZIP_APERCU;
        size_t cap = complet ? (size_t)x->usize + 1 : ZIP_APERCU;
        if (cap > c->budget->octets) {
            /* Le membre pourrait être une archive : on échoue fermé. */
            signaler(c, R_TROP_GROS, "budget de d\xC3\xA9" "compression \xC3\xA9puis\xC3\xA9");
            break;
        }
        size_t produit;
        int r = extraire(d + x->donnees, x->csize, x->methode, apercu, cap, &produit);
        c->budget->octets -= produit;
        if (!verifier_extraction(c, x, r, produit))
            break;
        examiner_membre(c, d, x, apercu, produit, complet, info);
    }
    free(apercu);
}

/* ---------- Point d'entrée ---------- */

/* profondeur : niveaux d'archives, celle-ci comprise si ce n'est pas un document OOXML ; niveau :
 * niveaux de ZIP, celui-ci compris ; document : le nom de l'archive est celui d'un document OOXML
 * (ou inconnu) ; vues : règles déjà signalées pour la pièce jointe. */
static int inspecter(const unsigned char *d, size_t n, int profondeur, int niveau, int document,
                     unsigned *vues, BudgetZip *budget, InfoZip *info, ListeAlertes *alertes)
{
    memset(info, 0, sizeof *info);
    Contexte c = { alertes, budget, profondeur, niveau, vues, SM_OK, 0, document, 0 };
    char t1[32], t2[32];

    if (niveau > ZIP_NIVEAUX_MAX) {
        signaler_imbrication(&c);
        return c.code;
    }
    size_t fin = 0;
    const char *raison;
    if (!trouver_fin(d, n, &fin, &raison)) {
        signaler(&c, R_MALFORME, MAL_FORME "%s", raison);
        return c.code;
    }
    const unsigned char *f = d + fin;
    uint32_t disque = lire16(f + 4), disque_cd = lire16(f + 6);
    uint32_t nb_disque = lire16(f + 8), nb = lire16(f + 10);
    uint32_t taille_cd = lire32(f + 12), debut_cd = lire32(f + 16);
    if (nb_disque == 0xFFFFu || nb == 0xFFFFu || taille_cd == 0xFFFFFFFFu || debut_cd == 0xFFFFFFFFu
        || (fin >= 20 && lire32(d + fin - 20) == SIG_LOCALISATEUR_ZIP64)) {
        signaler(&c, R_ZIP64, "archive ZIP64 non prise en charge");
        return c.code;
    }
    if (disque != 0 || disque_cd != 0 || nb_disque != nb) {
        signaler(&c, R_MULTIVOLUME, "archive ZIP en plusieurs volumes non prise en charge");
        return c.code;
    }
    if (nb > c.budget->seuils.nb_max) {
        signaler(&c, R_NB, "archive ZIP de %s fichiers (limite %s)", milliers(nb, t1),
                 milliers(c.budget->seuils.nb_max, t2));
        return c.code;
    }
    if ((uint64_t)debut_cd + taille_cd != fin) {
        signaler(&c, R_MALFORME, MAL_FORME "r\xC3\xA9pertoire central mal plac\xC3\xA9");
        return c.code;
    }
    if (nb == 0 && fin != 0) {
        signaler(&c, R_MALFORME, MAL_FORME "donn\xC3\xA9" "es avant une archive vide");
        return c.code;
    }
    if (nb > budget->entrees) {
        signaler(&c, R_TROP_GROS, "archive ZIP non inspect\xC3\xA9" "e (budget d'examen "
                 "\xC3\xA9puis\xC3\xA9)");
        return c.code;
    }
    budget->entrees -= nb;
    info->nb_entrees = nb;
    c.nb_entrees = nb;

    Entree *e = calloc(nb > 0 ? nb : 1, sizeof *e);
    if (e == NULL)
        return SM_ERR_MEMOIRE;
    if (lire_repertoire(&c, d, debut_cd, taille_cd, e, nb, info)) {
        /* Un document OOXML n'est pas un niveau d'archive : ses membres restent au niveau de
         * l'archive qui le contient. Il faut un nom de document et sa partie principale ; un
         * « [Content_Types].xml » vide dans un ZIP ordinaire ne fait pas gagner de niveau. */
        if (info->ooxml && c.document && c.partie_principale)
            c.profondeur--;
        if (c.profondeur > c.budget->seuils.profondeur_max) {
            signaler_imbrication(&c);
        } else {
            verifier_plages(&c, d, debut_cd, e, nb, info);
            if (c.code == SM_OK)
                inspecter_contenu(&c, d, e, nb, info);
        }
    }
    free(e);
    return c.code;
}

int zip_inspecter_budget(const unsigned char *d, size_t n, int profondeur, BudgetZip *budget,
                         InfoZip *info, ListeAlertes *alertes)
{
    if (d == NULL || budget == NULL || info == NULL || alertes == NULL)
        return SM_ERR_ARGUMENT;
    if (profondeur < 1)
        profondeur = 1;
    unsigned vues = 0;
    return inspecter(d, n, profondeur, profondeur, 1, &vues, budget, info, alertes);
}

int zip_inspecter_piece(const unsigned char *d, size_t n, const char *ext, BudgetZip *budget,
                        InfoZip *info, ListeAlertes *alertes)
{
    if (d == NULL || ext == NULL || budget == NULL || info == NULL || alertes == NULL)
        return SM_ERR_ARGUMENT;
    unsigned vues = 0;
    return inspecter(d, n, 1, 1, pieces_ext_ooxml(ext), &vues, budget, info, alertes);
}

int zip_inspecter(const unsigned char *d, size_t n, int profondeur, InfoZip *info,
                  ListeAlertes *alertes)
{
    BudgetZip b;
    zip_budget_init(&b);
    return zip_inspecter_budget(d, n, profondeur, &b, info, alertes);
}
