/* magic.c — type réel d'un fichier d'après ses premiers octets (voir magic.h). */
#include "security/magic.h"

#include <string.h>

#define FENETRE_TEXTE 4096   /* octets examinés pour décider « texte » */

/* d commence-t-il par les m octets de sig ? */
static int commence_par(const unsigned char *d, size_t n, const char *sig, size_t m)
{
    return n >= m && memcmp(d, sig, m) == 0;
}

static unsigned char minuscule(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + ('a' - 'A')) : c;
}

/* Comme commence_par, sans tenir compte de la casse (mot doit être en minuscules). */
static int commence_par_mot(const unsigned char *d, size_t n, const char *mot)
{
    size_t m = strlen(mot);
    if (n < m)
        return 0;
    for (size_t i = 0; i < m; i++)
        if (minuscule(d[i]) != (unsigned char)mot[i])
            return 0;
    return 1;
}

/* BMP : "BM", 4 octets réservés nuls, puis une taille d'en-tête DIB connue. « BM » seul est trop
 * courant au début d'un texte. */
static int est_bmp(const unsigned char *d, size_t n)
{
    if (n < 18 || d[0] != 'B' || d[1] != 'M')
        return 0;
    if (d[6] != 0 || d[7] != 0 || d[8] != 0 || d[9] != 0)
        return 0;
    unsigned long dib = (unsigned long)d[14] | ((unsigned long)d[15] << 8)
                      | ((unsigned long)d[16] << 16) | ((unsigned long)d[17] << 24);
    return dib == 12 || dib == 40 || dib == 52 || dib == 56 || dib == 64 || dib == 108 || dib == 124;
}

/* ISO 9660 ("CD001") ou UDF ("BEA01") : descripteur de volume au secteur 16 (octet 0x8000). */
int magic_est_iso(const unsigned char *d, size_t n)
{
    const size_t pos = 0x8001;
    if (d == NULL || n < pos + 5)
        return 0;
    return memcmp(d + pos, "CD001", 5) == 0 || memcmp(d + pos, "BEA01", 5) == 0;
}

/* Aucun caractère de contrôle (hors \t \n \v \f \r, ESC des codes couleur ANSI et 0x1A, fin de
 * fichier DOS) dans la fenêtre : texte, en UTF-8 ou dans un jeu de caractères 8 bits. */
static int semble_texte(const unsigned char *d, size_t n)
{
    size_t m = n < FENETRE_TEXTE ? n : FENETRE_TEXTE;
    for (size_t i = 0; i < m; i++) {
        unsigned char c = d[i];
        if ((c < 0x20 && (c < 0x09 || c > 0x0D) && c != 0x1A && c != 0x1B) || c == 0x7F)
            return 0;
    }
    return 1;
}

/* Boîte « ftyp » d'ISO BMFF (octets 4 à 7) : marque principale d'image HEIF ou AVIF. Une vidéo
 * MP4 ou QuickTime a la même boîte avec une autre marque. */
static const char *image_heif(const unsigned char *d, size_t n)
{
    if (n < 12 || memcmp(d + 4, "ftyp", 4) != 0)
        return NULL;
    static const char *const HEIC[] = { "heic", "heix", "hevc", "hevx", "heim", "heis", "mif1",
                                        "msf1" };
    for (size_t i = 0; i < sizeof HEIC / sizeof HEIC[0]; i++)
        if (memcmp(d + 8, HEIC[i], 4) == 0)
            return "heic";
    if (memcmp(d + 8, "avif", 4) == 0 || memcmp(d + 8, "avis", 4) == 0)
        return "avif";
    return NULL;
}

int magic_pdf_decale(const unsigned char *d, size_t n)
{
    if (d == NULL)
        return 0;
    size_t m = n < 1024 ? n : 1024;
    for (size_t i = 0; i + 5 <= m; i++)
        if (memcmp(d + i, "%PDF-", 5) == 0)
            return 1;
    return 0;
}

const char *magic_type_reel(const unsigned char *d, size_t n)
{
    if (d == NULL || n == 0)
        return "inconnu";

    /* Signatures binaires, toutes au début du fichier. */
    if (commence_par(d, n, "%PDF", 4))                                 return "pdf";
    if (commence_par(d, n, "\x89PNG\r\n\x1A\n", 8))                    return "png";
    if (commence_par(d, n, "\xFF\xD8\xFF", 3))                         return "jpeg";
    if (commence_par(d, n, "GIF87a", 6) || commence_par(d, n, "GIF89a", 6)) return "gif";
    if (commence_par(d, n, "PK\x03\x04", 4) || commence_par(d, n, "PK\x05\x06", 4)) return "zip";
    if (commence_par(d, n, "\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1", 8))     return "ole";
    /* « MZ » suffit : un en-tête DOS valide n'exige rien d'autre que le chargeur de Windows lit. */
    if (commence_par(d, n, "MZ", 2))                                   return "exe";
    if (commence_par(d, n, "\x7F" "ELF", 4))                           return "elf";
    if (commence_par(d, n, "{\\rtf", 5))                               return "rtf";
    if (commence_par(d, n, "Rar!\x1A\x07", 6))                         return "rar";
    if (commence_par(d, n, "7z\xBC\xAF\x27\x1C", 6))                   return "7z";
    if (commence_par(d, n, "\x1F\x8B", 2))                             return "gz";
    if (commence_par(d, n, "MSCF\0\0\0\0", 8))                         return "cab";
    if (est_bmp(d, n))                                                 return "bmp";
    if (n >= 12 && commence_par(d, n, "RIFF", 4) && memcmp(d + 8, "WEBP", 4) == 0) return "webp";
    if (commence_par(d, n, "II*\0", 4) || commence_par(d, n, "MM\0*", 4)) return "tiff";
    const char *heif = image_heif(d, n);
    if (heif != NULL)                                                  return heif;
    if (magic_est_iso(d, n))                                           return "iso";

    /* Texte UTF-16 (marque d'ordre des octets) : il contient des octets nuls. */
    if (commence_par(d, n, "\xFF\xFE", 2) || commence_par(d, n, "\xFE\xFF", 2))
        return "texte";

    if (!semble_texte(d, n))
        return "inconnu";

    /* Formats texte : on saute la marque UTF-8 et les blancs du début. */
    size_t i = commence_par(d, n, "\xEF\xBB\xBF", 3) ? 3 : 0;
    while (i < n && (d[i] == ' ' || d[i] == '\t' || d[i] == '\r' || d[i] == '\n'))
        i++;
    const unsigned char *t = d + i;
    size_t m = n - i;
    if (commence_par_mot(t, m, "begin:vcalendar"))
        return "ics";
    static const char *const balises[] = { "<!doctype html", "<html", "<head", "<body", "<script",
                                           "<meta", "<title", "<iframe", "<frameset" };
    for (size_t k = 0; k < sizeof balises / sizeof balises[0]; k++)
        if (commence_par_mot(t, m, balises[k]))
            return "html";
    return "texte";
}
