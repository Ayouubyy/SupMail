/* pieces.c — pare-feu des pièces jointes (voir pieces.h). */
#include "security/pieces.h"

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
    if (commence_par(d, n, "\x78\x9F\x3E\x22", 4))
        return "tnef";
    return NULL;
}
