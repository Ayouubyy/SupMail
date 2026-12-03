/*
 * test_pieces.c — pare-feu des pièces jointes (cahier des charges §7.2) : magic bytes,
 * répertoire central ZIP, décompression bornée, noms dangereux, macros Office.
 * Les archives sont fabriquées en mémoire (outils_zip.h).
 */
#include "mini_test.h"
#include "outils_zip.h"
#include "security/magic.h"
#include "security/pieces.h"
#include "util/chaine.h"
#include "util/erreurs.h"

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

/* ---------- noms de fichiers ---------- */

static ExamenNom examiner(const char *nom)
{
    ExamenNom ex;
    pieces_examiner_nom(nom, strlen(nom), &ex);
    return ex;
}

static void test_pieces_nom_extensions(void)
{
    ExamenNom ex = examiner("rapport.PDF");
    VERIFIER_EGAL_TEXTE(ex.ext, "pdf");
    VERIFIER_EGAL_TEXTE(ex.ext_avant, "");
    VERIFIER(!ex.executable && !ex.double_extension && ex.bidi == 0);

    ex = examiner("sans_extension");
    VERIFIER_EGAL_TEXTE(ex.ext, "");

    ex = examiner("VIRUS.EXE");
    VERIFIER_EGAL_TEXTE(ex.ext, "exe");
    VERIFIER(ex.executable);
    VERIFIER(!ex.double_extension);

    /* Windows ignore les points et espaces de fin. */
    ex = examiner("virus.exe. . ");
    VERIFIER_EGAL_TEXTE(ex.ext, "exe");
    VERIFIER(ex.executable);

    /* Seul le dernier composant d'un chemin compte. */
    ex = examiner("dossier.pdf/sous\\script.vbs");
    VERIFIER_EGAL_TEXTE(ex.ext, "vbs");
    VERIFIER_EGAL_TEXTE(ex.ext_avant, "");
    VERIFIER(ex.executable);

    const char *executables[] = { "a.bat", "a.js", "a.scr", "a.cmd", "a.com", "a.pif", "a.msi",
                                  "a.ps1", "a.hta", "a.jar", "a.lnk", "a.wsf", "a.vbe", "a.jse",
                                  "a.cpl", "a.reg", "a.dll" };
    for (size_t i = 0; i < sizeof executables / sizeof executables[0]; i++)
        VERIFIER(examiner(executables[i]).executable);
    const char *documents[] = { "a.pdf", "a.docx", "a.txt", "a.zip", "a.png", "a.ics", "a.json" };
    for (size_t i = 0; i < sizeof documents / sizeof documents[0]; i++)
        VERIFIER(!examiner(documents[i]).executable);
}

static void test_pieces_nom_double_extension(void)
{
    ExamenNom ex = examiner("devoir.pdf.exe");
    VERIFIER(ex.double_extension);
    VERIFIER(ex.executable);
    VERIFIER_EGAL_TEXTE(ex.ext_avant, "pdf");
    VERIFIER_EGAL_TEXTE(ex.ext, "exe");

    /* Espaces pour repousser l'extension réelle hors de la vue. */
    ex = examiner("photo.JPG                                   .scr");
    VERIFIER(ex.double_extension);
    VERIFIER_EGAL_TEXTE(ex.ext_avant, "jpg");

    ex = examiner("cours.docx..js");
    VERIFIER(ex.double_extension);

    /* Un nom à points qui n'est pas une extension de document : pas de double extension. */
    ex = examiner("setup.v2.exe");
    VERIFIER(ex.executable);
    VERIFIER(!ex.double_extension);

    /* Document après document : rien. */
    ex = examiner("archive.tar.gz");
    VERIFIER(!ex.double_extension && !ex.executable);
    ex = examiner("devoir.exe.pdf");
    VERIFIER(!ex.double_extension && !ex.executable);
}

static void test_pieces_nom_bidi(void)
{
    /* « rapport<U+202E>fdp.exe » s'affiche « rapportexe.pdf ». */
    ExamenNom ex = examiner("rapport\xE2\x80\xAE" "fdp.exe");
    VERIFIER_EGAL_ENTIER(ex.bidi, 0x202E);
    VERIFIER(ex.executable);
    VERIFIER_EGAL_ENTIER(examiner("a\xE2\x80\xAD" "b.txt").bidi, 0x202D);
    VERIFIER_EGAL_ENTIER(examiner("a\xE2\x81\xA7" "b.txt").bidi, 0x2067);
    /* Lettres arabes, marques LRM/RLM : légitimes. */
    VERIFIER_EGAL_ENTIER(examiner("\xD8\xAA\xD9\x82\xD8\xB1\xD9\x8A\xD8\xB1.pdf").bidi, 0);
    VERIFIER_EGAL_ENTIER(examiner("a\xE2\x80\x8F" "b.pdf").bidi, 0);
    /* Séquence tronquée en fin de nom : aucune lecture au-delà. */
    VERIFIER_EGAL_ENTIER(examiner("abc\xE2\x80").bidi, 0);
}

static void test_pieces_nom_ext_sure(void)
{
    char sure[PIECES_EXT_MAX];
    pieces_ext_sure("exe", sure);
    VERIFIER_EGAL_TEXTE(sure, "exe");
    pieces_ext_sure("a<b>\xC3\xA9", sure);
    VERIFIER_EGAL_TEXTE(sure, "a?b???");
    ExamenNom ex = examiner("x.extension-bien-trop-longue-pour-le-tampon");
    VERIFIER(strlen(ex.ext) < PIECES_EXT_MAX);
}

/* ---------- conteneurs OLE2 ---------- */

static void test_pieces_ole_macros(void)
{
    Chaine c;
    chaine_init(&c);
    const char *propre[] = { "WordDocument", "1Table", "\x05SummaryInformation" };
    const int types_propre[] = { 2, 2, 2 };
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(propre, types_propre, 3, &c), 0);
    InfoOle io;
    pieces_ole_examiner((const unsigned char *)c.donnees, c.taille, &io);
    VERIFIER(!io.macro && !io.chiffre);

    const char *macro[] = { "WordDocument", "Macros", "VBA", "_VBA_PROJECT", "dir" };
    const int types_macro[] = { 2, 1, 1, 2, 2 };
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(macro, types_macro, 5, &c), 0);
    pieces_ole_examiner((const unsigned char *)c.donnees, c.taille, &io);
    VERIFIER(io.macro);
    VERIFIER(!io.chiffre);

    /* Excel : stockage _VBA_PROJECT_CUR, nom en majuscules ou minuscules. */
    const char *excel[] = { "Workbook", "_vba_project_cur" };
    const int types_excel[] = { 2, 1 };
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(excel, types_excel, 2, &c), 0);
    pieces_ole_examiner((const unsigned char *)c.donnees, c.taille, &io);
    VERIFIER(io.macro);

    /* docx protégé par mot de passe : conteneur OLE2 avec EncryptedPackage. */
    const char *chiffre[] = { "EncryptionInfo", "EncryptedPackage" };
    const int types_chiffre[] = { 2, 2 };
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(chiffre, types_chiffre, 2, &c), 0);
    pieces_ole_examiner((const unsigned char *)c.donnees, c.taille, &io);
    VERIFIER(io.chiffre);
    VERIFIER(!io.macro);

    /* Tronqué au milieu d'une entrée : la dernière entrée incomplète est ignorée, sans lecture hors
     * du tampon. */
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(macro, types_macro, 5, &c), 0);
    for (size_t n = 0; n <= c.taille; n++) {
        unsigned char *copie = malloc(n ? n : 1);
        memcpy(copie, c.donnees, n);
        pieces_ole_examiner(copie, n, &io);
        free(copie);
    }
    chaine_liberer(&c);
}

static void test_pieces_ole_texte_vba_ignore(void)
{
    /* « _VBA_PROJECT » écrit dans le texte d'un flux, hors d'une entrée valide (longueur et type
     * incohérents) : pas de macro. */
    Chaine c;
    chaine_init(&c);
    const char *noms[] = { "WordDocument" };
    const int types[] = { 2 };
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(noms, types, 1, &c), 0);
    unsigned char faux[128];
    memset(faux, 0, sizeof faux);
    const char *t = "_VBA_PROJECT";
    for (size_t i = 0; t[i]; i++)
        faux[2 * i] = (unsigned char)t[i];
    faux[64] = 26;
    faux[66] = 7;   /* type inconnu */
    chaine_ajouter(&c, faux, sizeof faux);
    InfoOle io;
    pieces_ole_examiner((const unsigned char *)c.donnees, c.taille, &io);
    VERIFIER(!io.macro);
    chaine_liberer(&c);
}

void suite_pieces(void)
{
    LANCER(test_pieces_magic_signatures);
    LANCER(test_pieces_magic_bmp);
    LANCER(test_pieces_magic_iso);
    LANCER(test_pieces_magic_texte_html_ics);
    LANCER(test_pieces_magic_prefixes_courts);
    LANCER(test_pieces_nom_extensions);
    LANCER(test_pieces_nom_double_extension);
    LANCER(test_pieces_nom_bidi);
    LANCER(test_pieces_nom_ext_sure);
    LANCER(test_pieces_ole_macros);
    LANCER(test_pieces_ole_texte_vba_ignore);
}
