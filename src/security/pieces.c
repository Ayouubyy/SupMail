/* pieces.c — pare-feu des pièces jointes (voir pieces.h). */
#include "security/pieces.h"
#include "security/magic.h"
#include "util/erreurs.h"
#include "util/format.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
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
    case VERDICT_NON_ANALYSE:     return "non_analyse";
    default:                     return "sain";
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

#define OLE_ENTREE   128
#define OLE_COUPURE  4096u   /* un flux plus petit est rangé dans le mini-flux (MS-CFB) */
#define OLE_MINI     64u     /* taille d'un mini-secteur */

static uint32_t lu16(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t lu32(const unsigned char *p)
{
    return lu16(p) | (lu16(p + 2) << 16);
}

/* Lecteur des flux d'un conteneur OLE2 (MS-CFB). Toute position et toute taille viennent du
 * fichier : chacune est bornée par n avant usage. */
typedef struct {
    const unsigned char *d;
    size_t         n;
    unsigned       decalage;     /* log2 de la taille d'un secteur : 9 ou 12 */
    size_t         secteur;
    int            version;
    uint32_t      *fat;          /* numéros des secteurs de la FAT, dans l'ordre (DIFAT) */
    size_t         nb_fat;
    uint32_t       rep, minifat, nb_minifat;
    unsigned char *mini;         /* mini-flux (flux de l'entrée racine), lu à la première demande */
    uint64_t       taille_mini;
    unsigned char *mfat;         /* mini-FAT */
    uint64_t       taille_mfat;
    int            mini_lu;      /* 0 : pas encore ; 1 : lu ; -1 : illisible */
    uint64_t       lus;          /* octets de flux déjà lus (bornés : voir OLE_LECTURES) */
} Cfb;

/* Les flux d'un fichier sain tiennent dans le fichier : au-delà de 2 n + 1 Mio lus, des entrées
 * désignent les mêmes secteurs pour faire travailler l'analyse. */
#define OLE_LECTURES(n) (2 * (uint64_t)(n) + (1u << 20))

/* Adresse du secteur s et nombre de ses octets présents dans le fichier ; NULL s'il est dehors. */
static const unsigned char *secteur(const Cfb *f, uint32_t s, size_t *dispo)
{
    uint64_t off = ((uint64_t)s + 1) << f->decalage;
    if (off >= f->n)
        return NULL;
    size_t reste = f->n - (size_t)off;
    *dispo = reste < f->secteur ? reste : f->secteur;
    return f->d + off;
}

/* Secteur qui suit s dans sa chaîne (FAT). */
static int suivant(const Cfb *f, uint32_t s, uint32_t *suiv)
{
    size_t par = f->secteur / 4;
    size_t idx = s / par, off = (s % par) * 4;
    size_t dispo;
    if (idx >= f->nb_fat)
        return 0;
    const unsigned char *p = secteur(f, f->fat[idx], &dispo);
    if (p == NULL || off + 4 > dispo)
        return 0;
    *suiv = lu32(p + off);
    return 1;
}

static void cfb_fermer(Cfb *f)
{
    free(f->fat);
    free(f->mini);
    free(f->mfat);
    f->fat = NULL;
    f->mini = f->mfat = NULL;
}

/* Lit l'en-tête et la DIFAT. Renvoie 1, ou 0 si la structure est invalide ou la mémoire manque. */
static int cfb_ouvrir(Cfb *f, const unsigned char *d, size_t n)
{
    memset(f, 0, sizeof *f);
    f->d = d;
    f->n = n;
    if (n < 512 || memcmp(d, "\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1", 8) != 0)
        return 0;
    unsigned decalage = (unsigned)lu16(d + 0x1E);
    if ((decalage != 9 && decalage != 12) || lu16(d + 0x20) != 6 || lu32(d + 0x38) != OLE_COUPURE)
        return 0;
    f->decalage = decalage;
    f->secteur = (size_t)1 << decalage;
    f->version = (int)lu16(d + 0x1A);
    size_t nb_secteurs = n / f->secteur;
    uint32_t nb_fat = lu32(d + 0x2C);
    if (nb_fat > nb_secteurs)
        return 0;
    f->fat = malloc((nb_fat > 0 ? nb_fat : 1) * sizeof *f->fat);
    if (f->fat == NULL)
        return 0;
    size_t k = 0;
    for (; k < nb_fat && k < 109; k++)
        f->fat[k] = lu32(d + 0x4C + 4 * k);
    uint32_t s = lu32(d + 0x44);
    size_t par = f->secteur / 4;
    for (size_t tours = 0; k < nb_fat; tours++) {
        size_t dispo;
        const unsigned char *p = secteur(f, s, &dispo);
        if (p == NULL || dispo < f->secteur || tours > nb_secteurs) {
            cfb_fermer(f);
            return 0;
        }
        for (size_t i = 0; i + 1 < par && k < nb_fat; i++)
            f->fat[k++] = lu32(p + 4 * i);
        s = lu32(p + 4 * (par - 1));
    }
    f->nb_fat = nb_fat;
    f->rep = lu32(d + 0x30);
    f->minifat = lu32(d + 0x3C);
    f->nb_minifat = lu32(d + 0x40);
    return 1;
}

/* Taille annoncée par l'entrée de répertoire e (32 bits en version 3, 64 en version 4). */
static uint64_t taille_entree(const Cfb *f, const unsigned char *e)
{
    uint64_t t = lu32(e + 0x78);
    if (f->version == 4)
        t |= (uint64_t)lu32(e + 0x7C) << 32;
    return t;
}

static int compter_lecture(Cfb *f, uint64_t taille)
{
    if (taille > f->n || f->lus + taille > OLE_LECTURES(f->n))
        return 0;
    f->lus += taille;
    return 1;
}

/* Lit les taille octets de la chaîne de secteurs qui commence en s ; *sortie à libérer. */
static int lire_chaine(Cfb *f, uint32_t s, uint64_t taille, unsigned char **sortie)
{
    *sortie = NULL;
    if (!compter_lecture(f, taille))
        return 0;
    unsigned char *t = malloc(taille > 0 ? (size_t)taille : 1);
    if (t == NULL)
        return 0;
    size_t lu = 0;
    while (lu < taille) {
        size_t dispo, m = taille - lu < f->secteur ? (size_t)(taille - lu) : f->secteur;
        const unsigned char *p = secteur(f, s, &dispo);
        if (p == NULL || dispo < m) {
            free(t);
            return 0;
        }
        memcpy(t + lu, p, m);
        lu += m;   /* taille <= n : au plus n / secteur + 1 tours, même sur une chaîne en boucle */
        if (lu < taille && !suivant(f, s, &s)) {
            free(t);
            return 0;
        }
    }
    *sortie = t;
    return 1;
}

/* Charge le mini-flux (flux de l'entrée racine, première entrée du répertoire) et la mini-FAT. */
static int charger_mini(Cfb *f)
{
    if (f->mini_lu != 0)
        return f->mini_lu > 0;
    f->mini_lu = -1;
    size_t dispo;
    const unsigned char *r = secteur(f, f->rep, &dispo);
    if (r == NULL || dispo < OLE_ENTREE || r[66] != 5)
        return 0;
    uint64_t taille = taille_entree(f, r);
    if (!lire_chaine(f, lu32(r + 0x74), taille, &f->mini))
        return 0;
    f->taille_mini = taille;
    uint64_t taille_mfat = (uint64_t)f->nb_minifat * f->secteur;
    if (!lire_chaine(f, f->minifat, taille_mfat, &f->mfat))
        return 0;
    f->taille_mfat = taille_mfat;
    f->mini_lu = 1;
    return 1;
}

/* Lit les taille octets de la chaîne de mini-secteurs qui commence en s. */
static int lire_mini(Cfb *f, uint32_t s, uint64_t taille, unsigned char **sortie)
{
    *sortie = NULL;
    if (!charger_mini(f) || taille > f->taille_mini || !compter_lecture(f, taille))
        return 0;
    unsigned char *t = malloc(taille > 0 ? (size_t)taille : 1);
    if (t == NULL)
        return 0;
    size_t lu = 0;
    while (lu < taille) {
        uint64_t off = (uint64_t)s * OLE_MINI;
        size_t m = taille - lu < OLE_MINI ? (size_t)(taille - lu) : OLE_MINI;
        if (off + m > f->taille_mini) {
            free(t);
            return 0;
        }
        memcpy(t + lu, f->mini + off, m);
        lu += m;
        if (lu < taille) {
            if ((uint64_t)s * 4 + 4 > f->taille_mfat) {
                free(t);
                return 0;
            }
            s = lu32(f->mfat + (size_t)s * 4);
        }
    }
    *sortie = t;
    return 1;
}

/* Lit le flux de l'entrée de répertoire e : *sortie (à libérer, NULL si vide) et *taille. */
static int lire_flux(Cfb *f, const unsigned char *e, unsigned char **sortie, size_t *taille)
{
    *sortie = NULL;
    *taille = 0;
    uint64_t t = taille_entree(f, e);
    if (t == 0)
        return 1;
    if (t > f->n)
        return 0;
    *taille = (size_t)t;
    uint32_t debut = lu32(e + 0x74);
    return t < OLE_COUPURE ? lire_mini(f, debut, t, sortie) : lire_chaine(f, debut, t, sortie);
}

/* Enregistrements BIFF (flux Workbook ou Book), lus dans l'ordre comme Excel : BoundSheet
 * (0x0085) de type 1 (feuille de macros Excel 4.0) ou 6 (module VBA d'Excel 5) ; nom intégré
 * Auto_Open ou Auto_Close (Lbl 0x0018) ; FilePass (0x002F, classeur chiffré). Excel refuse un
 * flux qui ne commence pas par BOF (0x0809, ou 0x0409 / 0x0209 des versions anciennes) : ces
 * octets viennent d'ailleurs (classeur incorporé lu avec la FAT du conteneur), flux illisible. */
static void examiner_biff(const unsigned char *s, size_t n, InfoOle *io)
{
    if (n < 4 || (lu16(s) != 0x0809 && lu16(s) != 0x0409 && lu16(s) != 0x0209)) {
        io->illisible = 1;
        return;
    }
    size_t p = 0;
    while (n - p >= 4) {
        uint32_t type = lu16(s + p), lg = lu16(s + p + 2);
        if (n - p - 4 < lg)
            break;
        const unsigned char *r = s + p + 4;
        if (type == 0x0085 && lg >= 6 && (r[5] == 0x01 || r[5] == 0x06))
            io->macro = 1;
        if (type == 0x0018 && lg >= 16 && (lu16(r) & 0x0020) != 0) {
            uint32_t car = r[15];
            if ((r[14] & 1) != 0)
                car = lg >= 17 ? lu16(r + 15) : 0;
            if (car == 0x01 || car == 0x02)
                io->macro = 1;
        }
        if (type == 0x002F)
            io->chiffre = 1;
        p += 4 + lg;
    }
}

/* Flux « PowerPoint Document » : en-tête d'enregistrement conteneur (recVer 0xF) VBAInfoContainer
 * (0x03FF, projet VBA) ou CryptSession10Container (0x2F14, présentation chiffrée), cherché à
 * chaque octet : PowerPoint y arrive par des décalages, pas par un parcours depuis le début. */
static void examiner_ppt(const unsigned char *s, size_t n, InfoOle *io)
{
    for (size_t p = 0; n >= 8 && p <= n - 8; p++) {
        if ((s[p] & 0x0F) != 0x0F)
            continue;
        uint32_t type = lu16(s + p + 2);
        if ((type != 0x03FF && type != 0x2F14) || lu32(s + p + 4) > n - p - 8)
            continue;
        if (type == 0x03FF)
            io->macro = 1;
        else
            io->chiffre = 1;
    }
}

/* Nom d'un fichier incorporé : exécutable, double extension ou caractère de direction ? */
static int nom_executable(const char *nom, size_t n)
{
    ExamenNom ex;
    pieces_examiner_nom(nom, n, &ex);
    return ex.executable || ex.double_extension || ex.bidi != 0;
}

/* Nom UTF-16LE de m caractères en s, converti en UTF-8 : seuls ses 512 derniers caractères (où
 * sont le nom de fichier et son extension), une paire de substitution devenant « ? ». */
static int nom_utf16_executable(const unsigned char *s, size_t m)
{
    char t[512 * 3];
    size_t k = 0, i = m > 512 ? m - 512 : 0;
    for (; i < m; i++) {
        uint32_t c = lu16(s + 2 * i);
        if (c >= 0xD800 && c <= 0xDFFF)
            c = '?';
        if (c < 0x80) {
            t[k++] = (char)c;
        } else if (c < 0x800) {
            t[k++] = (char)(0xC0 | (c >> 6));
            t[k++] = (char)(0x80 | (c & 0x3F));
        } else {
            t[k++] = (char)(0xE0 | (c >> 12));
            t[k++] = (char)(0x80 | ((c >> 6) & 0x3F));
            t[k++] = (char)(0x80 | (c & 0x3F));
        }
    }
    return nom_executable(t, k);
}

/* Chaîne terminée par un octet nul qui commence en s[*p] : vérifie son nom et avance *p après
 * le nul. Renvoie 0 si elle n'est pas terminée avant n. */
static int paquet_nom(const unsigned char *s, size_t n, size_t *p, InfoOle *io)
{
    const unsigned char *z = *p < n ? memchr(s + *p, 0, n - *p) : NULL;
    size_t lg = z != NULL ? (size_t)(z - (s + *p)) : n - (*p < n ? *p : n);
    if (*p < n && nom_executable((const char *)s + *p, lg))
        io->paquet_executable = 1;
    if (z == NULL)
        return 0;
    *p += lg + 1;
    return 1;
}

/* Flux \x01Ole10Native d'un objet Package : taille (4), drapeaux (2), nom affiché, chemin
 * d'origine (chaînes terminées par un nul), 4 octets, taille et chemin temporaire, taille et
 * données du fichier ; puis les trois noms en UTF-16 (taille en caractères et caractères), que
 * le Packager récent préfère. Chaque champ est borné par n ; un flux tronqué est examiné
 * jusqu'où il va. */
static void examiner_paquet(const unsigned char *s, size_t n, InfoOle *io)
{
    size_t p = 6;
    if (n < p || !paquet_nom(s, n, &p, io) || !paquet_nom(s, n, &p, io) || n - p < 8)
        return;
    p += 8;   /* 4 octets inconnus, taille du chemin temporaire (redite par son nul final) */
    if (!paquet_nom(s, n, &p, io) || n - p < 4)
        return;
    uint32_t taille = lu32(s + p);
    p += 4;
    if (n - p >= 2 && s[p] == 'M' && s[p + 1] == 'Z')
        io->paquet_executable = 1;
    if (taille > n - p)
        return;
    p += taille;
    for (int k = 0; k < 3 && n - p >= 4; k++) {
        uint32_t m = lu32(s + p);
        p += 4;
        if (m > (n - p) / 2)
            return;
        if (nom_utf16_executable(s + p, m))
            io->paquet_executable = 1;
        p += 2 * (size_t)m;
    }
}

void pieces_ole_examiner(const unsigned char *d, size_t n, InfoOle *io)
{
    io->macro = 0;
    io->chiffre = 0;
    io->pieces_msg = 0;
    io->illisible = 0;
    io->paquet = 0;
    io->paquet_executable = 0;
    if (d == NULL)
        return;
    static const char *const MACROS[] = { "_vba_project", "_vba_project_cur", "vba", "macros" };
    static const char *const CHIFFRE[] = { "encryptedpackage", "encryptioninfo", "encryptedsummary" };
    static const char PIECE_MSG[] = "__attach_version1.0_";
    Cfb f;
    int ouvert = 0;   /* 0 : pas encore ; 1 : ouvert ; -1 : structure illisible */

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

        int biff = type == 2 && (strcmp(nom, "workbook") == 0 || strcmp(nom, "book") == 0);
        int ppt = type == 2 && strcmp(nom, "powerpoint document") == 0;
        int natif = type == 2 && strcmp(nom, "\x01" "ole10native") == 0;
        if (natif)
            io->paquet = 1;
        if (!biff && !ppt && !natif)
            continue;
        if (ouvert == 0)
            ouvert = cfb_ouvrir(&f, d, n) ? 1 : -1;
        unsigned char *flux = NULL;
        size_t taille = 0;
        if (ouvert < 0 || !lire_flux(&f, e, &flux, &taille))
            io->illisible = 1;
        else if (biff)
            examiner_biff(flux, taille, io);
        else if (ppt)
            examiner_ppt(flux, taille, io);
        else
            examiner_paquet(flux, taille, io);
        free(flux);
    }
    if (ouvert > 0)
        cfb_fermer(&f);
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
 * .doc / .xls (exports courants des applications web). Un contenu qui n'est que du texte ou
 * un format inconnu sous une extension qui en attend un autre donne une alerte moyenne (règle
 * R3) ; un PDF dont « %PDF- » est décalé (magic_pdf_decale) est accepté sous .pdf. */
#define IMAGES "png,jpeg,gif,bmp,webp,tiff,heic,avif"
#define OOXML  "zip,ole"

static const struct {
    const char *ext;
    const char *types;
} ATTENDUS[] = {
    { "pdf", "pdf" },
    { "png", IMAGES }, { "jpg", IMAGES }, { "jpeg", IMAGES }, { "jpe", IMAGES },
    { "jfif", IMAGES }, { "gif", IMAGES }, { "bmp", IMAGES }, { "webp", IMAGES },
    { "tif", IMAGES }, { "tiff", IMAGES }, { "heic", IMAGES }, { "heif", IMAGES },
    { "avif", IMAGES },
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

/* Documents Office Open XML (paquets OPC de Word, Excel, PowerPoint, Visio). */
static const char *const EXT_OOXML[] = {
    "docx", "docm", "dotx", "dotm", "xlsx", "xlsm", "xltx", "xltm", "xlsb", "xlam",
    "pptx", "pptm", "potx", "potm", "ppsx", "ppsm", "ppam", "sldx", "sldm", "thmx",
    "vsdx", "vsdm", "vstx", "vstm", "vssx", "vssm",
};

int pieces_ext_ooxml(const char *ext)
{
    return ext != NULL && dans_liste(ext, EXT_OOXML, NB(EXT_OOXML));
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
        int faible = strcmp(type, "inconnu") == 0 || strcmp(type, "texte") == 0;
        if (!(faible && strcmp(ex.ext, "pdf") == 0 && magic_pdf_decale(d, n)))
            ajouter(&an, "type_incoherent", faible ? GRAV_MOYENNE : GRAV_HAUTE, "extension .%s "
                    "mais contenu %s", ext, strcmp(type, "inconnu") == 0 ? "non reconnu" : type);
    }

    /* Conteneurs. */
    int non_inspectable = 0;
    const char *autre = NULL;
    if (strcmp(type, "zip") == 0) {
        InfoZip info;
        int r = zip_inspecter_piece(d, n, ex.ext, budget, &info, alertes);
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
        if (io.paquet_executable)
            ajouter(&an, "contenu_executable", GRAV_HAUTE, "programme incorpor\xC3\xA9 dans le "
                    "document Office (objet Package)");
        else if (io.paquet)
            ajouter(&an, "objet_incorpore", GRAV_MOYENNE, "fichier incorpor\xC3\xA9 dans le "
                    "document Office (objet Package), ouvert d'un double clic");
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
        if (io.illisible && !io.macro && !io.chiffre) {
            ajouter(&an, "non_inspectable", GRAV_MOYENNE, "document Office dont un flux est "
                    "illisible, non inspectable");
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

    /* Verdict : la plus grave des alertes ajoutées pour cette pièce. Sans alerte haute, une
     * partie non inspectée (non_inspectable, zip_chiffre) l'emporte : la pièce est
     * non inspectable ; les autres alertes (exécutable dans un projet, contenu non reconnu…)
     * la rendent suspecte. */
    const AlerteSecu *pire = NULL, *non_lu = NULL;
    for (size_t i = debut; i < alertes->nb; i++) {
        const AlerteSecu *a = &alertes->liste[i];
        if (pire == NULL || a->gravite > pire->gravite)
            pire = a;
        if (non_lu == NULL && (strcmp(a->regle, "non_inspectable") == 0
                               || strcmp(a->regle, "zip_chiffre") == 0))
            non_lu = a;
    }
    if (pire != NULL) {
        if (pire->gravite == GRAV_HAUTE) {
            v->verdict = VERDICT_BLOQUE;
        } else if (non_lu != NULL) {
            v->verdict = VERDICT_NON_INSPECTABLE;
            pire = non_lu;
        } else {
            v->verdict = VERDICT_SUSPECT;
        }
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
