/*
 * magic.h — type réel d'un fichier d'après ses premiers octets (« magic bytes », §7.2, §12).
 *
 * Le nom et le type MIME annoncés ne sont jamais crus : seul le contenu compte. La
 * table des signatures est écrite à la main ; aucune lecture ne dépasse n octets.
 */
#ifndef SUPMAIL_MAGIC_H
#define SUPMAIL_MAGIC_H

#include <stddef.h>

/*
 * Renvoie une chaîne statique :
 *   "pdf", "png", "jpeg", "gif", "bmp", "webp", "tiff", "heic" (HEIF), "avif",
 *   "zip" (y compris docx, xlsx, pptx, odt, jar…), "ole" (conteneur OLE2/CFB : doc, xls, ppt,
 *   msg…), "exe" (MZ), "elf", "rtf", "ics", "html", "texte", "rar", "7z", "gz", "iso", "cab",
 *   ou "inconnu" (n == 0 compris).
 * "texte" : pas de caractère de contrôle (hors tabulation, fins de ligne, ESC des couleurs ANSI
 * et 0x1A de fin de fichier DOS) dans les 4 premiers Kio, ou marque d'ordre UTF-16.
 */
const char *magic_type_reel(const unsigned char *d, size_t n);

/* « %PDF- » dans les 1 024 premiers octets : les lecteurs PDF ouvrent un fichier ainsi précédé
 * d'une marque UTF-8, de fins de ligne ou d'autres octets (magic_type_reel ne dit "pdf" que
 * pour une signature à l'octet 0). */
int magic_pdf_decale(const unsigned char *d, size_t n);

/* Descripteur de volume ISO 9660 ou UDF à l'octet 0x8000 : vrai même quand d commence par une
 * autre signature (un ZIP peut être aussi une image ISO montable). */
int magic_est_iso(const unsigned char *d, size_t n);

#endif
