/*
 * test_pieces.c — pare-feu des pièces jointes (cahier des charges §7.2) : magic bytes,
 * répertoire central ZIP, décompression bornée, noms dangereux, macros Office.
 * Les archives sont fabriquées en mémoire (outils_zip.h).
 */
#include "mini_test.h"
#include "security/magic.h"

#include <stdlib.h>
#include <string.h>

/* ---------- magic bytes ---------- */

#define TYPE(octets) magic_type_reel((const unsigned char *)(octets), sizeof(octets) - 1)

static void test_pieces_magic_signatures(void)
{
    VERIFIER_EGAL_TEXTE(TYPE("%PDF-1.7\n%\xE2\xE3\xCF\xD3\n"), "pdf");
    VERIFIER_EGAL_TEXTE(TYPE("\x89PNG\r\n\x1A\n\0\0\0\rIHDR"), "png");
    VERIFIER_EGAL_TEXTE(TYPE("\xFF\xD8\xFF\xE0\0\x10JFIF"), "jpeg");
    VERIFIER_EGAL_TEXTE(TYPE("GIF89a\x01\0\x01\0"), "gif");
    VERIFIER_EGAL_TEXTE(TYPE("GIF87a\x01\0\x01\0"), "gif");
    VERIFIER_EGAL_TEXTE(TYPE("PK\x03\x04\x14\0\0\0\x08\0"), "zip");
    VERIFIER_EGAL_TEXTE(TYPE("PK\x05\x06\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0"), "zip");
    VERIFIER_EGAL_TEXTE(TYPE("\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1\0\0"), "ole");
    VERIFIER_EGAL_TEXTE(TYPE("MZ\x90\0\x03\0\0\0\x04\0"), "exe");
    VERIFIER_EGAL_TEXTE(TYPE("\x7F" "ELF\x02\x01\x01"), "elf");
    VERIFIER_EGAL_TEXTE(TYPE("{\\rtf1\\ansi"), "rtf");
    VERIFIER_EGAL_TEXTE(TYPE("Rar!\x1A\x07\x01\0"), "rar");
    VERIFIER_EGAL_TEXTE(TYPE("Rar!\x1A\x07\0"), "rar");
    VERIFIER_EGAL_TEXTE(TYPE("7z\xBC\xAF\x27\x1C\0\x04"), "7z");
    VERIFIER_EGAL_TEXTE(TYPE("\x1F\x8B\x08\0\0\0\0\0"), "gz");
    VERIFIER_EGAL_TEXTE(TYPE("MSCF\0\0\0\0\x10\0\0\0"), "cab");
}

static void test_pieces_magic_bmp(void)
{
    /* En-tête BMP : "BM", taille, réservés nuls, décalage, taille de l'en-tête DIB (40). */
    static const unsigned char bmp[30] = { 'B', 'M', 0x3A, 0, 0, 0, 0, 0, 0, 0, 0x36, 0, 0, 0,
                                           40, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 24, 0 };
    VERIFIER_EGAL_TEXTE(magic_type_reel(bmp, sizeof bmp), "bmp");
    /* Un texte qui commence par « BM » n'est pas une image. */
    VERIFIER_EGAL_TEXTE(TYPE("BMW et Mercedes : comparatif des moteurs"), "texte");
}

static void test_pieces_magic_iso(void)
{
    size_t n = 0x8000 + 2048;
    unsigned char *iso = calloc(1, n);
    VERIFIER(iso != NULL);
    if (iso == NULL)
        return;
    memcpy(iso + 0x8001, "CD001", 5);
    iso[0x8000] = 1;
    VERIFIER_EGAL_TEXTE(magic_type_reel(iso, n), "iso");
    /* Tronqué juste avant la signature : pas d'ISO, et aucune lecture hors du tampon. */
    VERIFIER(strcmp(magic_type_reel(iso, 0x8004), "iso") != 0);
    free(iso);
}

static void test_pieces_magic_texte_html_ics(void)
{
    VERIFIER_EGAL_TEXTE(TYPE("Bonjour,\r\nVoici le compte rendu.\r\n\tFin\n"), "texte");
    VERIFIER_EGAL_TEXTE(TYPE("caf\xC3\xA9 cr\xC3\xA8me"), "texte");         /* UTF-8 */
    VERIFIER_EGAL_TEXTE(TYPE("caf\xE9 cr\xE8me"), "texte");                 /* windows-1252 */
    VERIFIER_EGAL_TEXTE(TYPE("\xFF\xFE" "a\0b\0"), "texte");                 /* UTF-16 LE */
    VERIFIER_EGAL_TEXTE(TYPE("<!DOCTYPE html><html><body>x</body></html>"), "html");
    VERIFIER_EGAL_TEXTE(TYPE("\xEF\xBB\xBF  \r\n<HTML><head>"), "html");
    VERIFIER_EGAL_TEXTE(TYPE("<script>alert(1)</script>"), "html");
    VERIFIER_EGAL_TEXTE(TYPE("BEGIN:VCALENDAR\r\nVERSION:2.0\r\n"), "ics");
    VERIFIER_EGAL_TEXTE(TYPE("\r\nbegin:vcalendar\r\n"), "ics");
    VERIFIER_EGAL_TEXTE(TYPE("binaire\0\x01\x02"), "inconnu");
    VERIFIER_EGAL_TEXTE(TYPE("texte puis \x1B[31m rouge"), "inconnu");
    VERIFIER_EGAL_TEXTE(magic_type_reel((const unsigned char *)"", 0), "inconnu");
    VERIFIER_EGAL_TEXTE(magic_type_reel(NULL, 0), "inconnu");
}

static void test_pieces_magic_prefixes_courts(void)
{
    /* Signatures tronquées : aucune lecture au-delà de n. */
    VERIFIER_EGAL_TEXTE(TYPE("%PD"), "texte");
    VERIFIER(strcmp(TYPE("\x89PN"), "png") != 0);
    VERIFIER_EGAL_TEXTE(TYPE("\xD0\xCF\x11\xE0"), "inconnu");
    VERIFIER_EGAL_TEXTE(TYPE("PK\x03"), "inconnu");
    VERIFIER_EGAL_TEXTE(TYPE("M"), "texte");
    /* « MZ » suffit : un exécutable n'a pas besoin d'en-tête PE pour être bloqué. */
    VERIFIER_EGAL_TEXTE(TYPE("MZ"), "exe");
}

void suite_pieces(void)
{
    LANCER(test_pieces_magic_signatures);
    LANCER(test_pieces_magic_bmp);
    LANCER(test_pieces_magic_iso);
    LANCER(test_pieces_magic_texte_html_ics);
    LANCER(test_pieces_magic_prefixes_courts);
}
