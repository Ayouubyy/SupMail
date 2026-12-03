/* pieces.c — pare-feu des pièces jointes (voir pieces.h). */
#include "security/pieces.h"
#include "security/magic.h"
#include "util/erreurs.h"
#include "util/format.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ---------- Listes d'extensions ---------- */

/* Exécutables et scripts que Windows lance d'un double clic (§7.2 : .exe, .bat, .js, .vbs, .scr,
 * plus les variantes courantes des campagnes de logiciels malveillants). */
static const char *const EXT_EXECUTABLES[] = {
    "exe", "bat", "cmd", "com", "pif", "scr", "cpl", "msi", "msp", "mst", "msc",
    "js", "jse", "vbs", "vbe", "vb", "wsf", "wsh", "wsc", "ws", "hta", "sct",
    "ps1", "ps1xml", "ps2", "ps2xml", "psc1", "psc2", "psm1", "psd1",
    "msh", "msh1", "msh2", "mshxml", "msh1xml", "msh2xml",
    "jar", "lnk", "url", "scf", "reg", "inf", "dll", "ocx", "sys", "drv", "chm", "hlp",
    "application", "appref-ms", "gadget", "shb", "shs", "xll", "iqy", "slk",
    "settingcontent-ms", "library-ms", "appx", "appxbundle", "msix", "msixbundle", "diagcab",
};

/* Extensions de documents : celles qu'une double extension cherche à faire croire. */
static const char *const EXT_DOCUMENTS[] = {
    "pdf", "doc", "docx", "docm", "dot", "dotx", "xls", "xlsx", "xlsm", "xlsb", "ppt", "pptx",
    "pptm", "pps", "ppsx", "odt", "ods", "odp", "rtf", "txt", "csv", "md", "jpg", "jpeg", "png",
    "gif", "bmp", "tif", "tiff", "webp", "heic", "svg", "zip", "rar", "7z", "mp3", "mp4", "avi",
    "mov", "mkv", "wav", "htm", "html", "ics", "eml", "msg", "xml", "json", "epub", "vsd", "vsdx",
};

/* Extensions qu'un lecteur ouvre comme une archive ZIP : archives et paquets, documents OOXML et
 * OpenDocument. */
static const char *const EXT_ZIP[] = {
    "zip", "zipx", "jar", "war", "ear", "apk", "aab", "xpi", "epub", "cbz", "kmz", "whl", "nupkg",
    "vsix", "ipa", "xps", "oxps", "3mf",
    "docx", "docm", "dotx", "dotm", "xlsx", "xlsm", "xltx", "xltm", "xlsb", "xlam",
    "pptx", "pptm", "potx", "potm", "ppsx", "ppsm", "ppam", "sldx", "sldm", "thmx",
    "vsdx", "vsdm", "vstx", "vstm",
    "odt", "ods", "odp", "odg", "odf", "ott", "ots", "otp", "otg",
};

static int dans_liste(const char *ext, const char *const *liste, size_t nb)
{
    if (ext[0] == '\0')
        return 0;
    for (size_t i = 0; i < nb; i++)
        if (strcmp(ext, liste[i]) == 0)
            return 1;
    return 0;
}

#define NB(t) (sizeof(t) / sizeof((t)[0]))

const char *verdict_texte(Verdict v)
{
    switch (v) {
    case VERDICT_SUSPECT:         return "suspect";
    case VERDICT_BLOQUE:          return "bloque";
    case VERDICT_NON_INSPECTABLE: return "non_inspectable";
    default:                      return "sain";
    }
}

/* ---------- Noms ---------- */

static char minuscule(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

/* Copie une extension de lg octets en minuscules ; trop longue ou vide : "". */
static void copier_ext(const char *s, size_t lg, char *dst)
{
    dst[0] = '\0';
    if (lg == 0 || lg >= PIECES_EXT_MAX)
        return;
    for (size_t i = 0; i < lg; i++)
        dst[i] = minuscule(s[i]);
    dst[lg] = '\0';
}

/* Position du dernier '.' de s[debut, fin), ou (size_t)-1. */
static size_t dernier_point(const char *s, size_t debut, size_t fin)
{
    for (size_t i = fin; i > debut; i--)
        if (s[i - 1] == '.')
            return i - 1;
    return (size_t)-1;
}

/* Recule fin tant que s[fin - 1] est un point ou une espace (Windows les ignore en fin de nom). */
static size_t sans_points_ni_espaces(const char *s, size_t debut, size_t fin)
{
    while (fin > debut && (s[fin - 1] == '.' || s[fin - 1] == ' '))
        fin--;
    return fin;
}

/* Caractères qui changent l'ordre d'affichage : enchâssements et forçages U+202A–202E, isolats
 * U+2066–2069. Les marques U+200E/200F et les lettres arabes restent permises. */
static uint32_t premier_bidi(const unsigned char *s, size_t n)
{
    for (size_t i = 0; i + 2 < n; i++) {
        if (s[i] != 0xE2 || (s[i + 1] & 0xC0) != 0x80 || (s[i + 2] & 0xC0) != 0x80)
            continue;
        uint32_t cp = ((uint32_t)(s[i] & 0x0F) << 12) | ((uint32_t)(s[i + 1] & 0x3F) << 6)
                    | (uint32_t)(s[i + 2] & 0x3F);
        if ((cp >= 0x202A && cp <= 0x202E) || (cp >= 0x2066 && cp <= 0x2069))
            return cp;
    }
    return 0;
}

void pieces_examiner_nom(const char *nom, size_t n, ExamenNom *ex)
{
    memset(ex, 0, sizeof *ex);
    if (nom == NULL)
        return;
    ex->bidi = premier_bidi((const unsigned char *)nom, n);

    size_t debut = 0;
    for (size_t i = 0; i < n; i++)
        if (nom[i] == '/' || nom[i] == '\\')
            debut = i + 1;
    size_t fin = sans_points_ni_espaces(nom, debut, n);
    size_t point = dernier_point(nom, debut, fin);
    if (point == (size_t)-1)
        return;
    copier_ext(nom + point + 1, fin - point - 1, ex->ext);

    size_t fin_avant = sans_points_ni_espaces(nom, debut, point);
    size_t point_avant = dernier_point(nom, debut, fin_avant);
    if (point_avant != (size_t)-1)
        copier_ext(nom + point_avant + 1, fin_avant - point_avant - 1, ex->ext_avant);

    ex->executable = dans_liste(ex->ext, EXT_EXECUTABLES, NB(EXT_EXECUTABLES));
    ex->double_extension = ex->executable
                        && dans_liste(ex->ext_avant, EXT_DOCUMENTS, NB(EXT_DOCUMENTS));
}

void pieces_ext_sure(const char *ext, char *dst)
{
    size_t i = 0;
    for (; i < PIECES_EXT_MAX - 1 && ext[i] != '\0'; i++) {
        char c = minuscule(ext[i]);
        dst[i] = ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') ? c : '?';
    }
    dst[i] = '\0';
}

/* ---------- Conteneurs OLE2 ---------- */

#define OLE_ENTREE 128

void pieces_ole_examiner(const unsigned char *d, size_t n, InfoOle *io)
{
    io->macro = 0;
    io->chiffre = 0;
    io->pieces_msg = 0;
    if (d == NULL)
        return;
    static const char *const MACROS[] = { "_vba_project", "_vba_project_cur", "vba", "macros" };
    static const char *const CHIFFRE[] = { "encryptedpackage", "encryptioninfo" };
    static const char PIECE_MSG[] = "__attach_version1.0_";

    for (size_t pos = 512; pos <= n && n - pos >= OLE_ENTREE; pos += OLE_ENTREE) {
        const unsigned char *e = d + pos;
        unsigned lg = (unsigned)e[64] | ((unsigned)e[65] << 8);   /* octets, NUL final compris */
        unsigned type = e[66], couleur = e[67];
        if (lg < 4 || lg > 64 || lg % 2 != 0 || couleur > 1 || (type != 1 && type != 2 && type != 5))
            continue;
        if (e[lg - 2] != 0 || e[lg - 1] != 0)
            continue;
        char nom[32];
        size_t nc = lg / 2 - 1;
        int valide = 1;
        for (size_t i = 0; i < nc; i++) {
            unsigned c = (unsigned)e[2 * i] | ((unsigned)e[2 * i + 1] << 8);
            if (c == 0) {
                valide = 0;
                break;
            }
            nom[i] = c < 0x80 ? minuscule((char)c) : '?';
        }
        if (!valide)
            continue;
        nom[nc] = '\0';
        if (dans_liste(nom, MACROS, NB(MACROS)))
            io->macro = 1;
        if (dans_liste(nom, CHIFFRE, NB(CHIFFRE)))
            io->chiffre = 1;
        if (type == 1 && strncmp(nom, PIECE_MSG, sizeof PIECE_MSG - 1) == 0)
            io->pieces_msg = 1;
    }
}

/* ---------- Autres conteneurs ---------- */

static int commence_par(const unsigned char *d, size_t n, const char *sig, size_t m)
{
    return n >= m && memcmp(d, sig, m) == 0;
}

const char *pieces_archive_autre(const unsigned char *d, size_t n)
{
    if (d == NULL)
        return NULL;
    if (n >= 262 && memcmp(d + 257, "ustar", 5) == 0)
        return "tar";
    /* bzip2 : « BZh » + taille de bloc '1'..'9' + signature de bloc (décimales de pi). */
    if (n >= 10 && commence_par(d, n, "BZh", 3) && d[3] >= '1' && d[3] <= '9'
        && memcmp(d + 4, "1AY&SY", 6) == 0)
        return "bz2";
    if (commence_par(d, n, "\xFD" "7zXZ\0", 6))
        return "xz";
    if (commence_par(d, n, "\x28\xB5\x2F\xFD", 4))
        return "zst";
    if (commence_par(d, n, "vhdxfile", 8))
        return "vhdx";
    /* VHD : pied « conectix » dans les 512 (anciennement 511) derniers octets, recopié au début
     * d'un disque dynamique ; un disque fixe commence par son secteur de démarrage. */
    if (commence_par(d, n, "conectix", 8)
        || (n >= 512 && memcmp(d + n - 512, "conectix", 8) == 0)
        || (n >= 511 && memcmp(d + n - 511, "conectix", 8) == 0))
        return "vhd";
    if (commence_par(d, n, "\x78\x9F\x3E\x22", 4))
        return "tnef";
    return NULL;
}

/* ---------- Analyse d'une pièce ---------- */

/* Type réel attendu pour une extension : liste de types de magic_type_reel() séparés par des
 * virgules. Une extension absente de la table n'a pas d'attente (on ne sait pas lire son type).
 * Tolérances voulues : une image d'un autre format reste une image ; un OOXML protégé par mot de
 * passe est un conteneur OLE2 ; Word et Excel ouvrent aussi du RTF, du HTML ou du CSV nommés
 * .doc / .xls (exports courants des applications web). */
#define IMAGES "png,jpeg,gif,bmp"
#define OOXML  "zip,ole"

static const struct {
    const char *ext;
    const char *types;
} ATTENDUS[] = {
    { "pdf", "pdf" },
    { "png", IMAGES }, { "jpg", IMAGES }, { "jpeg", IMAGES }, { "jpe", IMAGES },
    { "jfif", IMAGES }, { "gif", IMAGES }, { "bmp", IMAGES },
    { "zip", "zip" },
    { "docx", OOXML }, { "docm", OOXML }, { "dotx", OOXML }, { "dotm", OOXML },
    { "xlsx", OOXML }, { "xlsm", OOXML }, { "xltx", OOXML }, { "xltm", OOXML }, { "xlsb", OOXML },
    { "pptx", OOXML }, { "pptm", OOXML }, { "potx", OOXML }, { "ppsx", OOXML }, { "ppsm", OOXML },
    { "odt", "zip" }, { "ods", "zip" }, { "odp", "zip" }, { "odg", "zip" }, { "epub", "zip" },
    { "doc", "ole,rtf,zip,html" }, { "dot", "ole,rtf,zip,html" },
    { "xls", "ole,zip,html,texte" }, { "xlt", "ole,zip,html,texte" },
    { "ppt", "ole,zip" }, { "pps", "ole,zip" }, { "pot", "ole,zip" },
    { "msg", "ole" },
    { "rtf", "rtf" },
    { "ics", "ics" },
    { "htm", "html,texte" }, { "html", "html,texte" },
    { "txt", "texte,html,ics" }, { "csv", "texte" }, { "xml", "texte,html" },
    { "json", "texte" }, { "svg", "texte,html" },
    { "rar", "rar" }, { "7z", "7z" }, { "gz", "gz" }, { "tgz", "gz" }, { "iso", "iso" },
    { "cab", "cab" },
};

/* Archives et images disque qu'on ne sait pas ouvrir, reconnues à leur extension quand leur
 * contenu ne l'a pas été (Windows monte .img et .vhd d'un double clic). */
static const char *const EXT_NON_INSPECTABLES[] = {
    "rar", "7z", "gz", "tgz", "bz2", "tbz", "tbz2", "xz", "txz", "zst", "tar", "lz", "lzh", "lha",
    "arj", "ace", "z", "cab", "iso", "img", "vhd", "vhdx",
};

/* type figure-t-il dans la liste « a,b,c » ? */
static int type_dans(const char *type, const char *liste)
{
    size_t m = strlen(type);
    for (const char *p = liste; *p != '\0';) {
        const char *fin = strchr(p, ',');
        size_t lg = fin != NULL ? (size_t)(fin - p) : strlen(p);
        if (lg == m && memcmp(p, type, m) == 0)
            return 1;
        if (fin == NULL)
            break;
        p = fin + 1;
    }
    return 0;
}

int pieces_type_compatible(const char *ext, const char *type)
{
    if (ext == NULL || type == NULL)
        return 1;
    for (size_t i = 0; i < NB(ATTENDUS); i++)
        if (strcmp(ext, ATTENDUS[i].ext) == 0)
            return type_dans(type, ATTENDUS[i].types);
    return 1;
}

int pieces_ext_zip(const char *ext)
{
    return ext != NULL && dans_liste(ext, EXT_ZIP, NB(EXT_ZIP));
}

/* Images disque que Windows monte d'un double clic. */
static const char *const EXT_IMAGES_DISQUE[] = { "iso", "img", "vhd", "vhdx" };

int pieces_ext_non_inspectable(const char *ext)
{
    return ext != NULL && dans_liste(ext, EXT_NON_INSPECTABLES, NB(EXT_NON_INSPECTABLES));
}

int pieces_ext_image_disque(const char *ext)
{
    return ext != NULL && dans_liste(ext, EXT_IMAGES_DISQUE, NB(EXT_IMAGES_DISQUE));
}

typedef struct {
    ListeAlertes *alertes;
    int           code;
} Analyse;

static void ajouter(Analyse *an, const char *regle, Gravite g, const char *fmt, ...)
    SM_FORMAT_PRINTF(4, 5);

/* Alerte de la couche "pj" ; regle est une chaîne statique. */
static void ajouter(Analyse *an, const char *regle, Gravite g, const char *fmt, ...)
{
    char detail[sizeof(((AlerteSecu *)0)->detail)];
    va_list args;
    va_start(args, fmt);
    vsnprintf(detail, sizeof detail, fmt, args);
    va_end(args);
    if (alertes_ajouter(an->alertes, "pj", regle, g, "%s", detail) != SM_OK)
        an->code = SM_ERR_MEMOIRE;
}

int pieces_analyser_budget(const char *nom, const unsigned char *d, size_t n, BudgetZip *budget,
                           VerdictPiece *v, ListeAlertes *alertes)
{
    if (v == NULL || alertes == NULL || budget == NULL || (d == NULL && n > 0))
        return SM_ERR_ARGUMENT;
    const char *type = magic_type_reel(d, n);
    v->type_reel = type;
    v->verdict = VERDICT_SAIN;
    v->raison[0] = '\0';
    Analyse an = { alertes, SM_OK };
    size_t debut = alertes->nb;

    /* Le nom. */
    ExamenNom ex;
    pieces_examiner_nom(nom, nom != NULL ? strlen(nom) : 0, &ex);
    char ext[PIECES_EXT_MAX], ext_avant[PIECES_EXT_MAX];
    pieces_ext_sure(ex.ext, ext);
    pieces_ext_sure(ex.ext_avant, ext_avant);
    if (ex.bidi != 0)
        ajouter(&an, "nom_bidi", GRAV_HAUTE, "nom de pi\xC3\xA8" "ce avec caract\xC3\xA8re de "
                "direction U+%04X", (unsigned)ex.bidi);
    if (ex.double_extension)
        ajouter(&an, "double_extension", GRAV_HAUTE, "double extension .%s.%s", ext_avant, ext);
    else if (ex.executable)
        ajouter(&an, "extension_executable", GRAV_HAUTE, "pi\xC3\xA8" "ce ex\xC3\xA9" "cutable .%s",
                ext);

    /* Le contenu, comparé à l'extension (inutile si l'extension est déjà bloquée). Une archive ZIP
     * précédée d'autres données (décalages ajustés, marque PK\x07\x08…) ne commence pas par sa
     * signature, mais 7-Zip, WinRAR et l'Explorateur la trouvent par sa fin et l'ouvrent. */
    int contenu_executable = strcmp(type, "exe") == 0 || strcmp(type, "elf") == 0;
    if (!ex.executable && contenu_executable) {
        if (ext[0] != '\0')
            ajouter(&an, "contenu_executable", GRAV_HAUTE, "contenu ex\xC3\xA9" "cutable (%s) sous "
                    "l'extension .%s", type, ext);
        else
            ajouter(&an, "contenu_executable", GRAV_HAUTE, "contenu ex\xC3\xA9" "cutable (%s)", type);
    } else if (!contenu_executable && strcmp(type, "zip") != 0 && zip_fin_presente(d, n)) {
        ajouter(&an, "zip_malforme", GRAV_HAUTE, "archive ZIP pr\xC3\xA9" "c\xC3\xA9" "d\xC3\xA9" "e "
                "d'autres donn\xC3\xA9" "es");
    } else if (!ex.executable && n > 0 && !pieces_type_compatible(ex.ext, type)) {
        ajouter(&an, "type_incoherent", GRAV_HAUTE, "extension .%s mais contenu %s", ext,
                strcmp(type, "inconnu") == 0 ? "non reconnu" : type);
    }

    /* Conteneurs. */
    int non_inspectable = 0;
    const char *autre = NULL;
    if (strcmp(type, "zip") == 0) {
        InfoZip info;
        int r = zip_inspecter_budget(d, n, 1, budget, &info, alertes);
        if (r == SM_ERR_MEMOIRE)
            an.code = SM_ERR_MEMOIRE;
        /* L'extension d'archive ne compte plus, le contenu a été lu ; sauf sous un nom d'image
         * disque, que Windows monterait sans lire le ZIP. Un descripteur ISO caché dans le ZIP
         * (polyglotte) se monte aussi. */
        non_inspectable = !pieces_ext_image_disque(ex.ext);
        if (magic_est_iso(d, n))
            ajouter(&an, "non_inspectable", GRAV_MOYENNE, "image disque ISO cach\xC3\xA9" "e dans "
                    "une archive ZIP");
    } else if (strcmp(type, "ole") == 0) {
        InfoOle io;
        pieces_ole_examiner(d, n, &io);
        if (io.macro)
            ajouter(&an, "macro_office", GRAV_HAUTE, "macro Office (projet VBA)");
        if (io.chiffre) {
            ajouter(&an, "non_inspectable", GRAV_MOYENNE, "document Office prot\xC3\xA9g\xC3\xA9 "
                    "par mot de passe, non inspectable");
            non_inspectable = 1;
        }
        if (io.pieces_msg) {
            ajouter(&an, "non_inspectable", GRAV_MOYENNE, "\xC3\xA9l\xC3\xA9ment Outlook dont les "
                    "pi\xC3\xA8" "ces jointes ne sont pas inspect\xC3\xA9" "es");
            non_inspectable = 1;
        }
    } else if (strcmp(type, "rar") == 0 || strcmp(type, "7z") == 0 || strcmp(type, "gz") == 0
               || strcmp(type, "iso") == 0 || strcmp(type, "cab") == 0) {
        ajouter(&an, "non_inspectable", GRAV_MOYENNE, "archive %s non inspectable", type);
        non_inspectable = 1;
    } else if ((strcmp(type, "inconnu") == 0 || strcmp(type, "texte") == 0)
               && (autre = pieces_archive_autre(d, n)) != NULL) {
        if (strcmp(autre, "tnef") == 0)
            ajouter(&an, "non_inspectable", GRAV_MOYENNE, "conteneur TNEF d'Outlook non "
                    "inspectable");
        else
            ajouter(&an, "non_inspectable", GRAV_MOYENNE, "archive %s non inspectable", autre);
        non_inspectable = 1;
    }
    if (!non_inspectable && dans_liste(ex.ext, EXT_NON_INSPECTABLES, NB(EXT_NON_INSPECTABLES)))
        ajouter(&an, "non_inspectable", GRAV_MOYENNE, "archive ou image disque .%s non "
                "inspectable", ext);

    /* Verdict : la plus grave des alertes ajoutées pour cette pièce. */
    const AlerteSecu *pire = NULL;
    for (size_t i = debut; i < alertes->nb; i++)
        if (pire == NULL || alertes->liste[i].gravite > pire->gravite)
            pire = &alertes->liste[i];
    if (pire != NULL) {
        v->verdict = pire->gravite == GRAV_HAUTE     ? VERDICT_BLOQUE
                   : pire->gravite == GRAV_MOYENNE   ? VERDICT_NON_INSPECTABLE
                                                     : VERDICT_SUSPECT;
        snprintf(v->raison, sizeof v->raison, "%s", pire->detail);
    }
    if (an.code == SM_ERR_MEMOIRE) {
        v->verdict = VERDICT_BLOQUE;
        if (v->raison[0] == '\0')
            snprintf(v->raison, sizeof v->raison, "analyse impossible (m\xC3\xA9moire insuffisante)");
    }
    return an.code;
}

int pieces_analyser(const char *nom, const unsigned char *d, size_t n, VerdictPiece *v,
                    ListeAlertes *alertes)
{
    BudgetZip b;
    zip_budget_init(&b);
    return pieces_analyser_budget(nom, d, n, &b, v, alertes);
}
