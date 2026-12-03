/*
 * test_pieces.c — pare-feu des pièces jointes (cahier des charges §7.2) : magic bytes,
 * répertoire central ZIP, décompression bornée, noms dangereux, macros Office.
 * Les archives sont fabriquées en mémoire (outils_zip.h).
 */
#include "mini_test.h"
#include "outils_zip.h"
#include "security/magic.h"
#include "security/pieces.h"
#include "security/zip.h"
#include "util/chaine.h"
#include "util/erreurs.h"

#include <stdio.h>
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
    /* Images d'appareils et de navigateurs récents (règle R3). */
    VERIFIER_EGAL_TEXTE(TYPE("RIFF\x24\0\0\0WEBPVP8 \x18\0\0\0"), "webp");
    VERIFIER_EGAL_TEXTE(TYPE("\0\0\0\x18" "ftypheic\0\0\0\0mif1heic"), "heic");
    VERIFIER_EGAL_TEXTE(TYPE("\0\0\0\x18" "ftypmif1\0\0\0\0mif1heic"), "heic");
    VERIFIER_EGAL_TEXTE(TYPE("\0\0\0\x1C" "ftypavif\0\0\0\0avifmif1"), "avif");
    VERIFIER_EGAL_TEXTE(TYPE("II*\0\x08\0\0\0\x0E\0"), "tiff");
    VERIFIER_EGAL_TEXTE(TYPE("MM\0*\0\0\0\x08\0\x0E"), "tiff");
    /* Vidéo MP4 (même boîte ftyp), fichier RIFF d'un autre format : pas des images. */
    VERIFIER_EGAL_TEXTE(TYPE("\0\0\0\x18" "ftypisom\0\0\x02\0isomiso2"), "inconnu");
    VERIFIER_EGAL_TEXTE(TYPE("RIFF\x24\0\0\0WAVEfmt \x10\0\0\0"), "inconnu");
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
    /* Codes couleur ANSI (ESC) d'une sortie de programme, fin de fichier DOS (0x1A) : du texte.
     * (Revue : l'ancienne attente « inconnu » mettait ces sorties en quarantaine sous .txt.) */
    VERIFIER_EGAL_TEXTE(TYPE("texte puis \x1B[31m rouge\x1B[0m"), "texte");
    VERIFIER_EGAL_TEXTE(TYPE("ancien fichier DOS\r\n\x1A"), "texte");
    VERIFIER_EGAL_TEXTE(TYPE("cloche\x07"), "inconnu");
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

static void test_pieces_ole_message_outlook(void)
{
    /* Élément Outlook (.msg) : ses pièces jointes sont des stockages __attach_version1.0_#… */
    Chaine c;
    chaine_init(&c);
    const char *msg[] = { "__substg1.0_0037001F", "__attach_version1.0_#00000000",
                          "__properties_version1.0" };
    const int types[] = { 2, 1, 2 };
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(msg, types, 3, &c), 0);
    InfoOle io;
    pieces_ole_examiner((const unsigned char *)c.donnees, c.taille, &io);
    VERIFIER(io.pieces_msg);
    VERIFIER(!io.macro && !io.chiffre);
    /* Sans pièce jointe : rien à signaler. */
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(msg, types, 1, &c), 0);
    pieces_ole_examiner((const unsigned char *)c.donnees, c.taille, &io);
    VERIFIER(!io.pieces_msg);
    chaine_liberer(&c);
}

/* ---------- flux OLE2 : classeurs Excel et présentations PowerPoint ---------- */

static void ajouter_biff(Chaine *c, unsigned type, const void *donnees, size_t lg)
{
    unsigned char h[4] = { (unsigned char)type, (unsigned char)(type >> 8), (unsigned char)lg,
                           (unsigned char)(lg >> 8) };
    chaine_ajouter(c, h, 4);
    if (lg > 0)
        chaine_ajouter(c, donnees, lg);
}

/* Flux Workbook BIFF8 : BOF, [FILEPASS], remplissage octets d'enregistrements quelconques, une
 * feuille de type dt (0 : feuille de calcul, 1 : feuille de macros Excel 4.0), [nom intégré
 * Auto_Open], EOF. */
static void classeur(Chaine *c, size_t remplissage, int dt, int auto_open, int filepass)
{
    chaine_vider(c);
    static const unsigned char bof[16] = { 0x00, 0x06, 0x05, 0x00 };
    ajouter_biff(c, 0x0809, bof, sizeof bof);
    if (filepass) {
        static const unsigned char fp[6] = { 1, 0, 1, 0, 1, 0 };
        ajouter_biff(c, 0x002F, fp, sizeof fp);
    }
    unsigned char bloc[1000];
    memset(bloc, 'r', sizeof bloc);
    while (remplissage > 0) {
        size_t m = remplissage < sizeof bloc ? remplissage : sizeof bloc;
        ajouter_biff(c, 0x00FC, bloc, m);
        remplissage -= m;
    }
    unsigned char feuille[14] = { 0, 0, 0, 0, 0x02, (unsigned char)dt, 6, 0,
                                  'M', 'a', 'c', 'r', 'o', '1' };
    ajouter_biff(c, 0x0085, feuille, sizeof feuille);
    if (auto_open) {
        /* Lbl : fBuiltin (0x0020), cch 1, nom intégré 0x01 (Auto_Open) en caractères 8 bits. */
        static const unsigned char lbl[16] = { 0x20, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x01 };
        ajouter_biff(c, 0x0018, lbl, sizeof lbl);
    }
    ajouter_biff(c, 0x000A, NULL, 0);
}

static void ajouter_ppt(Chaine *c, unsigned ver, unsigned type, uint32_t lg)
{
    unsigned char h[8] = { (unsigned char)ver, 0, (unsigned char)type, (unsigned char)(type >> 8),
                           (unsigned char)lg, (unsigned char)(lg >> 8), (unsigned char)(lg >> 16),
                           (unsigned char)(lg >> 24) };
    chaine_ajouter(c, h, 8);
}

/* Flux « PowerPoint Document » : objet incorporé de remplissage octets, puis DocumentContainer
 * { DocumentAtom, [DocInfoListContainer { VBAInfoContainer { VBAInfoAtom } }] }. */
static void presentation(Chaine *c, size_t remplissage, int vba)
{
    chaine_vider(c);
    if (remplissage > 0) {
        ajouter_ppt(c, 0x00, 0x1011, (uint32_t)remplissage);
        for (size_t i = 0; i < remplissage; i++)
            chaine_ajouter_octet(c, 'p');
    }
    static const unsigned char zeros[40] = { 0 };
    ajouter_ppt(c, 0x0F, 0x03E8, 48 + (vba ? 36 : 0));
    ajouter_ppt(c, 0x01, 0x03E9, 40);
    chaine_ajouter(c, zeros, 40);
    if (vba) {
        static const unsigned char atome[12] = { 1, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0 };
        ajouter_ppt(c, 0x0F, 0x07D0, 28);
        ajouter_ppt(c, 0x0F, 0x03FF, 20);
        ajouter_ppt(c, 0x02, 0x0400, 12);
        chaine_ajouter(c, atome, sizeof atome);
    }
}

/* Fichier OLE2 avec le seul flux nom = s. */
static int ole_un_flux(const char *nom, const Chaine *s, int inverse, Chaine *c)
{
    MtEntreeOle e[2] = { { nom, 2, (const unsigned char *)s->donnees, s->taille },
                         { "\x05" "SummaryInformation", 2, (const unsigned char *)"\xFE\xFF", 2 } };
    return mt_ole_fabriquer_flux(e, 2, inverse, c);
}

static void ajouter_u32(Chaine *c, uint32_t v)
{
    unsigned char b[4] = { (unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16),
                           (unsigned char)(v >> 24) };
    chaine_ajouter(c, b, 4);
}

/* Flux « \x01Ole10Native » d'un objet Package (Insertion > Objet > Package) : taille, nom
 * affiché, chemin d'origine, chemin temporaire, données ; puis, si unicode n'est pas NULL, les
 * trois noms en UTF-16 (le Packager récent les préfère aux noms ANSI). */
static void paquet(Chaine *c, const char *nom, const char *chemin, const void *donnees, size_t lg,
                   const char *unicode)
{
    Chaine corps;
    chaine_init(&corps);
    chaine_ajouter(&corps, "\x02\0", 2);
    chaine_ajouter(&corps, nom, strlen(nom) + 1);
    chaine_ajouter(&corps, chemin, strlen(chemin) + 1);
    ajouter_u32(&corps, 0x00030000u);
    ajouter_u32(&corps, (uint32_t)strlen(chemin) + 1);
    chaine_ajouter(&corps, chemin, strlen(chemin) + 1);
    ajouter_u32(&corps, (uint32_t)lg);
    chaine_ajouter(&corps, donnees, lg);
    for (int k = 0; unicode != NULL && k < 3; k++) {
        ajouter_u32(&corps, (uint32_t)strlen(unicode));
        for (size_t i = 0; unicode[i] != '\0'; i++) {
            chaine_ajouter_octet(&corps, (unsigned char)unicode[i]);
            chaine_ajouter_octet(&corps, 0);
        }
    }
    chaine_vider(c);
    ajouter_u32(c, (uint32_t)corps.taille);
    chaine_ajouter(c, corps.donnees, corps.taille);
    chaine_liberer(&corps);
}

static InfoOle examiner_ole(const Chaine *c)
{
    InfoOle io;
    unsigned char *copie = malloc(c->taille ? c->taille : 1);
    memset(&io, 0x55, sizeof io);
    if (copie == NULL)
        return io;
    memcpy(copie, c->donnees, c->taille);
    pieces_ole_examiner(copie, c->taille, &io);
    free(copie);
    return io;
}

static void test_pieces_ole_flux(void)
{
    /* Macros Excel 4.0 (XLM) : feuille de macros (BoundSheet de type 1) dans le flux Workbook,
     * sans stockage VBA. Flux dans le mini-flux, puis dans des secteurs chaînés à l'envers. */
    Chaine s, c;
    chaine_init(&s);
    chaine_init(&c);
    for (int grand = 0; grand <= 1; grand++) {
        size_t remplissage = grand ? 9000 : 100;
        classeur(&s, remplissage, 1, 0, 0);
        VERIFIER_EGAL_ENTIER(ole_un_flux("Workbook", &s, grand, &c), 0);
        InfoOle io = examiner_ole(&c);
        VERIFIER(io.macro);
        VERIFIER(!io.chiffre && !io.illisible);
        /* Feuille de calcul ordinaire : rien. */
        classeur(&s, remplissage, 0, 0, 0);
        VERIFIER_EGAL_ENTIER(ole_un_flux("Workbook", &s, grand, &c), 0);
        io = examiner_ole(&c);
        VERIFIER(!io.macro && !io.chiffre && !io.illisible);
        /* Nom intégré Auto_Open. */
        classeur(&s, remplissage, 0, 1, 0);
        VERIFIER_EGAL_ENTIER(ole_un_flux("Workbook", &s, grand, &c), 0);
        VERIFIER(examiner_ole(&c).macro);
        /* Classeur chiffré (FILEPASS) : le type des feuilles est chiffré, non inspectable. */
        classeur(&s, remplissage, 0, 0, 1);
        VERIFIER_EGAL_ENTIER(ole_un_flux("Workbook", &s, grand, &c), 0);
        VERIFIER(examiner_ole(&c).chiffre);
        /* Classeur Excel 95 : flux Book. */
        classeur(&s, remplissage, 1, 0, 0);
        VERIFIER_EGAL_ENTIER(ole_un_flux("Book", &s, grand, &c), 0);
        VERIFIER(examiner_ole(&c).macro);

        /* PowerPoint 97-2003 : le projet VBA est compressé dans le flux « PowerPoint Document »,
         * annoncé par un VBAInfoContainer. */
        presentation(&s, grand ? 9000 : 100, 1);
        VERIFIER_EGAL_ENTIER(ole_un_flux("PowerPoint Document", &s, grand, &c), 0);
        io = examiner_ole(&c);
        VERIFIER(io.macro);
        presentation(&s, grand ? 9000 : 100, 0);
        VERIFIER_EGAL_ENTIER(ole_un_flux("PowerPoint Document", &s, grand, &c), 0);
        io = examiner_ole(&c);
        VERIFIER(!io.macro && !io.illisible);
    }

    /* Flux illisible (taille plus grande que le fichier, premier secteur hors du fichier) : on ne
     * peut pas dire s'il contient des macros. Entrée 1 du répertoire (secteur 1). */
    classeur(&s, 9000, 1, 0, 0);
    VERIFIER_EGAL_ENTIER(ole_un_flux("Workbook", &s, 0, &c), 0);
    unsigned char *entree = (unsigned char *)c.donnees + 512 + 512 + 128;
    VERIFIER_EGAL_ENTIER(entree[0], 'W');
    unsigned char sauve[8];
    memcpy(sauve, entree + 116, 8);
    memcpy(entree + 120, "\xFF\xFF\xFF\x7F", 4);
    InfoOle io = examiner_ole(&c);
    VERIFIER(io.illisible);
    memcpy(entree + 116, "\xF0\xFF\xFF\x0F", 4);
    memcpy(entree + 120, sauve + 4, 4);
    io = examiner_ole(&c);
    VERIFIER(io.illisible);
    memcpy(entree + 116, sauve, 8);
    VERIFIER(examiner_ole(&c).macro);

    /* Flux Workbook qui ne commence pas par BOF (Excel le refuse) : octets d'un autre fichier, par
     * exemple un classeur incorporé lu avec la FAT du conteneur. Illisible, pas analysé en BIFF :
     * son « BoundSheet » de type 1 ne compte pas. */
    classeur(&s, 100, 1, 0, 0);
    ((unsigned char *)s.donnees)[0] = 0x10;
    VERIFIER_EGAL_ENTIER(ole_un_flux("Workbook", &s, 0, &c), 0);
    io = examiner_ole(&c);
    VERIFIER(io.illisible && !io.macro);

    /* Chaque préfixe et des mutations d'octets : aucune lecture hors du tampon, aucune boucle. */
    for (int k = 0; k < 2; k++) {
        if (k == 0)
            classeur(&s, 9000, 1, 1, 0);
        else
            presentation(&s, 9000, 1);
        VERIFIER_EGAL_ENTIER(ole_un_flux(k == 0 ? "Workbook" : "PowerPoint Document", &s, 1, &c),
                             0);
        Chaine p;
        chaine_init(&p);
        for (size_t n = 0; n <= c.taille; n += 7) {
            chaine_vider(&p);
            chaine_ajouter(&p, c.donnees, n);
            examiner_ole(&p);
        }
        uint32_t graine = 99;
        for (int m = 0; m < 3000; m++) {
            chaine_vider(&p);
            chaine_ajouter(&p, c.donnees, c.taille);
            for (int o = 0; o < 3; o++) {
                graine = graine * 1103515245u + 12345u;
                size_t pos = (graine >> 8) % (k == 0 ? 2048 : c.taille);   /* en-tête, FAT, répertoire */
                graine = graine * 1103515245u + 12345u;
                p.donnees[pos] = (char)(graine >> 16);
            }
            examiner_ole(&p);
        }
        chaine_liberer(&p);
    }
    chaine_liberer(&s);
    chaine_liberer(&c);
}

/* ---------- autres conteneurs ---------- */

static void test_pieces_archives_autres(void)
{
    unsigned char tar[600];
    memset(tar, 0, sizeof tar);
    memcpy(tar, "devoir.txt", 10);
    memcpy(tar + 257, "ustar\0" "00", 8);
    VERIFIER_EGAL_TEXTE(pieces_archive_autre(tar, sizeof tar), "tar");
    VERIFIER(pieces_archive_autre(tar, 261) == NULL);
    VERIFIER_EGAL_TEXTE(pieces_archive_autre((const unsigned char *)"BZh91AY&SY\0\0", 12), "bz2");
    VERIFIER(pieces_archive_autre((const unsigned char *)"BZh bonjour", 11) == NULL);
    VERIFIER_EGAL_TEXTE(pieces_archive_autre((const unsigned char *)"\xFD" "7zXZ\0\0\x04", 8), "xz");
    VERIFIER_EGAL_TEXTE(pieces_archive_autre((const unsigned char *)"\x78\x9F\x3E\x22\x01\0", 6),
                        "tnef");
    VERIFIER_EGAL_TEXTE(pieces_archive_autre((const unsigned char *)"\x28\xB5\x2F\xFD\0", 5), "zst");
    VERIFIER_EGAL_TEXTE(pieces_archive_autre((const unsigned char *)"vhdxfile\0\0", 10), "vhdx");
    VERIFIER(pieces_archive_autre((const unsigned char *)"Bonjour", 7) == NULL);
    VERIFIER(pieces_archive_autre(NULL, 0) == NULL);

    /* VHD : pied de 512 octets « conectix » à la fin (disque fixe : secteur de démarrage au début),
     * recopié au début d'un disque dynamique. */
    unsigned char vhd[2048];
    memset(vhd, 0, sizeof vhd);
    vhd[510] = 0x55;
    vhd[511] = 0xAA;
    memcpy(vhd + sizeof vhd - 512, "conectix", 8);
    VERIFIER_EGAL_TEXTE(pieces_archive_autre(vhd, sizeof vhd), "vhd");
    VERIFIER_EGAL_TEXTE(pieces_archive_autre((const unsigned char *)"conectix\0\0", 10), "vhd");
    memmove(vhd + 1000, vhd + sizeof vhd - 512, 8);
    memset(vhd + sizeof vhd - 512, 0, 8);
    VERIFIER(pieces_archive_autre(vhd, sizeof vhd) == NULL);
}

/* ---------- archives ZIP ---------- */

static const char TEXTE[] =
    "Compte rendu du TP de traitement du signal : mesures, courbes et conclusions.\n";
#define LG_TEXTE (sizeof TEXTE - 1)
static const unsigned char MZ_COURT[] = "MZ\x90\0\x03\0\0\0\x04\0\0\0\xFF\xFF\0\0";

static const AlerteSecu *alerte(const ListeAlertes *l, const char *regle)
{
    for (size_t i = 0; i < l->nb; i++)
        if (strcmp(l->liste[i].regle, regle) == 0)
            return &l->liste[i];
    return NULL;
}

/* Octets pseudo-aléatoires (incompressibles), reproductibles. */
static void remplir_alea(unsigned char *t, size_t n, uint32_t graine)
{
    for (size_t i = 0; i < n; i++) {
        graine = graine * 1103515245u + 12345u;
        t[i] = (unsigned char)(graine >> 16);
    }
}

/* Inspecte une copie exacte de c (ASan voit le moindre débordement). */
static int inspecter_budget(const Chaine *c, int profondeur, BudgetZip *b, InfoZip *info,
                            ListeAlertes *l)
{
    unsigned char *copie = malloc(c->taille ? c->taille : 1);
    if (copie == NULL)
        return -1;
    memcpy(copie, c->donnees, c->taille);
    int r = zip_inspecter_budget(copie, c->taille, profondeur, b, info, l);
    free(copie);
    return r;
}

static int inspecter(const Chaine *c, InfoZip *info, ListeAlertes *l)
{
    BudgetZip b;
    zip_budget_init(&b);
    return inspecter_budget(c, 1, &b, info, l);
}

/* Fabrique l'archive, l'inspecte et vérifie le code et l'alerte attendus (regle NULL : aucune
 * alerte). Aucun détail d'alerte ne contient de nom d'entrée (donnée personnelle). */
#define VERIFIER_ZIP(e, nb, o, code, regle, g) verifier_zip((e), (nb), (o), (code), (regle), (g), __LINE__)

static void verifier_zip(const MtEntreeZip *e, size_t nb, const MtOptionsZip *o, int code,
                         const char *regle, Gravite g, int ligne)
{
    Chaine c;
    chaine_init(&c);
    mt_verifier(mt_zip_fabriquer(e, nb, o, &c) == 0, "mt_zip_fabriquer", __FILE__, ligne);
    ListeAlertes l;
    alertes_init(&l);
    InfoZip info;
    int r = inspecter(&c, &info, &l);
    mt_egal_entier(r, code, "zip_inspecter", "code attendu", __FILE__, ligne);
    if (regle == NULL) {
        mt_egal_entier((long long)l.nb, 0, "nombre d'alertes", "0", __FILE__, ligne);
    } else {
        const AlerteSecu *a = alerte(&l, regle);
        mt_verifier(a != NULL, regle, __FILE__, ligne);
        if (a != NULL) {
            mt_egal_texte(a->couche, "pj", "couche", "\"pj\"", __FILE__, ligne);
            mt_egal_entier(a->gravite, g, "gravite", "gravite attendue", __FILE__, ligne);
        }
    }
    for (size_t i = 0; i < l.nb; i++)
        for (size_t k = 0; k < nb; k++)
            if (strlen(e[k].nom) >= 4)
                mt_verifier(strstr(l.liste[i].detail, e[k].nom) == NULL,
                            "nom d'entr\xC3\xA9" "e absent du d\xC3\xA9tail", __FILE__, ligne);
    alertes_liberer(&l);
    chaine_liberer(&c);
}

static void test_pieces_zip_propre(void)
{
    MtEntreeZip e[4] = {
        mt_zip_entree("cours/", "", 0),
        mt_zip_entree("cours/chapitre1.txt", TEXTE, LG_TEXTE),
        mt_zip_entree("notes.txt", TEXTE, LG_TEXTE),
        mt_zip_entree("annexe.txt", TEXTE, LG_TEXTE),
    };
    e[0].methode = 0;
    e[2].methode = 0;
    e[3].drapeaux = 8;   /* descripteur de données après le contenu */
    VERIFIER_ZIP(e, 4, NULL, SM_OK, NULL, 0);

    Chaine c;
    chaine_init(&c);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(e, 4, NULL, &c), 0);
    ListeAlertes l;
    alertes_init(&l);
    InfoZip info;
    VERIFIER_EGAL_ENTIER(inspecter(&c, &info, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(info.nb_entrees, 4);
    VERIFIER_EGAL_ENTIER(info.total_annonce, 3 * LG_TEXTE);
    VERIFIER(!info.ooxml && !info.a_macro_vba);

    /* Interface du plan : budget propre à l'appel. */
    VERIFIER_EGAL_ENTIER(zip_inspecter((const unsigned char *)c.donnees, c.taille, 1, &info, &l),
                         SM_OK);
    VERIFIER_EGAL_ENTIER(l.nb, 0);

    /* Archive vide : seulement la fin du répertoire central. */
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(NULL, 0, NULL, &c), 0);
    VERIFIER_EGAL_ENTIER(inspecter(&c, &info, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(info.nb_entrees, 0);
    VERIFIER_EGAL_ENTIER(l.nb, 0);

    VERIFIER_EGAL_ENTIER(zip_inspecter(NULL, 10, 1, &info, &l), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(zip_inspecter((const unsigned char *)c.donnees, c.taille, 1, NULL, &l),
                         SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(zip_inspecter((const unsigned char *)c.donnees, c.taille, 1, &info, NULL),
                         SM_ERR_ARGUMENT);
    alertes_liberer(&l);
    chaine_liberer(&c);
}

static void test_pieces_zip_ratio(void)
{
    /* Taux annoncé de 1 200 pour 1 : rejet avant toute décompression. */
    static unsigned char brut[1000];
    memset(brut, 'x', sizeof brut);
    MtEntreeZip e = mt_zip_entree("donnees.bin", brut, sizeof brut);
    e.brut = 1;
    e.usize = 1200000;
    Chaine c;
    chaine_init(&c);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&e, 1, NULL, &c), 0);
    ListeAlertes l;
    alertes_init(&l);
    InfoZip info;
    BudgetZip b;
    zip_budget_init(&b);
    VERIFIER_EGAL_ENTIER(inspecter_budget(&c, 1, &b, &info, &l), SM_ERR_LIMITE);
    const AlerteSecu *a = alerte(&l, "zip_ratio");
    VERIFIER(a != NULL);
    if (a != NULL) {
        VERIFIER_EGAL_TEXTE(a->detail, "archive ZIP 1 200 pour 1");
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_HAUTE);
    }
    VERIFIER_EGAL_ENTIER(b.octets, ZIP_BUDGET_OCTETS);   /* rien n'a été décompressé */
    alertes_liberer(&l);

    /* Vraie bombe : 1 Mio de zéros compressés (taux d'environ 1 000). */
    unsigned char *zeros = calloc(1, 1u << 20);
    VERIFIER(zeros != NULL);
    e = mt_zip_entree("zeros.txt", zeros, 1u << 20);
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_LIMITE, "zip_ratio", GRAV_HAUTE);
    free(zeros);

    /* Taille compressée nulle pour un contenu annoncé : taux infini. */
    e = mt_zip_entree("vide.txt", NULL, 0);
    e.brut = 1;
    e.usize = 5000;
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_LIMITE, "zip_ratio", GRAV_HAUTE);

    /* Exactement 100 pour 1 : accepté (entrée chiffrée, donc jamais décompressée). */
    e = mt_zip_entree("cent.bin", brut, sizeof brut);
    e.brut = 1;
    e.usize = 100000;
    e.drapeaux = 1;
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&e, 1, NULL, &c), 0);
    VERIFIER_EGAL_ENTIER(inspecter(&c, &info, &l), SM_OK);
    VERIFIER(alerte(&l, "zip_ratio") == NULL);
    alertes_liberer(&l);
    chaine_liberer(&c);
}

static void test_pieces_zip_taille_totale(void)
{
    /* 6 entrées de 1 Mio qui annoncent 100 Mio chacune (taux exactement 100) : 600 Mio. */
    size_t m = (size_t)1 << 20;
    unsigned char *bloc = malloc(m);
    VERIFIER(bloc != NULL);
    if (bloc == NULL)
        return;
    memset(bloc, 'a', m);
    static const char *const noms[6] = { "p1.bin", "p2.bin", "p3.bin", "p4.bin", "p5.bin", "p6.bin" };
    MtEntreeZip e[6];
    for (size_t i = 0; i < 6; i++) {
        e[i] = mt_zip_entree(noms[i], bloc, m);
        e[i].brut = 1;
        e[i].usize = 100 * (int64_t)m;
    }
    Chaine c;
    chaine_init(&c);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(e, 6, NULL, &c), 0);
    ListeAlertes l;
    alertes_init(&l);
    InfoZip info;
    BudgetZip b;
    zip_budget_init(&b);
    VERIFIER_EGAL_ENTIER(inspecter_budget(&c, 1, &b, &info, &l), SM_ERR_LIMITE);
    const AlerteSecu *a = alerte(&l, "zip_taille_totale");
    VERIFIER(a != NULL);
    if (a != NULL) {
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_HAUTE);
        VERIFIER(strstr(a->detail, "600") != NULL);
    }
    VERIFIER(alerte(&l, "zip_ratio") == NULL);
    VERIFIER_EGAL_ENTIER(b.octets, ZIP_BUDGET_OCTETS);
    alertes_liberer(&l);
    chaine_liberer(&c);
    free(bloc);
}

static void test_pieces_zip_nb_fichiers(void)
{
    size_t nb = 1500;
    MtEntreeZip *e = malloc(nb * sizeof *e);
    char (*noms)[16] = malloc(nb * sizeof *noms);
    VERIFIER(e != NULL && noms != NULL);
    if (e == NULL || noms == NULL) {
        free(e);
        free(noms);
        return;
    }
    for (size_t i = 0; i < nb; i++) {
        snprintf(noms[i], sizeof noms[i], "f%04u.txt", (unsigned)i);
        e[i] = mt_zip_entree(noms[i], "", 0);
        e[i].methode = 0;
    }
    VERIFIER_ZIP(e, 1500, NULL, SM_ERR_LIMITE, "zip_nb_fichiers", GRAV_HAUTE);
    VERIFIER_ZIP(e, 1001, NULL, SM_ERR_LIMITE, "zip_nb_fichiers", GRAV_HAUTE);
    VERIFIER_ZIP(e, 1000, NULL, SM_OK, NULL, 0);
    free(e);
    free(noms);
}

static void test_pieces_zip_chevauchement(void)
{
    MtEntreeZip e[2] = { mt_zip_entree("a.txt", TEXTE, LG_TEXTE),
                         mt_zip_entree("b.txt", TEXTE, LG_TEXTE) };
    /* Deux entrées qui désignent le même en-tête local. */
    e[1].decalage = 0;
    VERIFIER_ZIP(e, 2, NULL, SM_ERR_LIMITE, "zip_chevauchement", GRAV_HAUTE);

    /* La première entrée annonce plus de données qu'elle n'en a : elle recouvre la seconde (bombe
     * à fichiers chevauchants). */
    e[1].decalage = -1;
    e[0].methode = 0;
    e[0].csize = e[0].usize = (int64_t)LG_TEXTE + 40;
    Chaine c;
    chaine_init(&c);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(e, 2, NULL, &c), 0);
    ListeAlertes l;
    alertes_init(&l);
    InfoZip info;
    BudgetZip b;
    zip_budget_init(&b);
    VERIFIER_EGAL_ENTIER(inspecter_budget(&c, 1, &b, &info, &l), SM_ERR_LIMITE);
    VERIFIER(alerte(&l, "zip_chevauchement") != NULL);
    VERIFIER_EGAL_ENTIER(b.octets, ZIP_BUDGET_OCTETS);
    alertes_liberer(&l);
    chaine_liberer(&c);

    /* La dernière entrée déborde sur le répertoire central. */
    e[0].methode = 8;
    e[0].csize = e[0].usize = -1;
    e[1].methode = 0;
    e[1].csize = e[1].usize = (int64_t)LG_TEXTE + 10;
    VERIFIER_ZIP(e, 2, NULL, SM_ERR_LIMITE, "zip_chevauchement", GRAV_HAUTE);
}

static void test_pieces_zip_chemins(void)
{
    static const char *const dangereux[] = {
        "../evil.txt", "a/../../evil.txt", "C:\\x.txt", "c:x.txt", "/etc/passwd",
        "\\\\serveur\\partage\\x.txt", "dossier\\..\\..\\x.txt", "a/.. /b.txt", "a/.../b.txt",
        "flux.txt:cache", "",
    };
    for (size_t i = 0; i < sizeof dangereux / sizeof dangereux[0]; i++) {
        MtEntreeZip e = mt_zip_entree(dangereux[i], TEXTE, LG_TEXTE);
        e.methode = 0;
        VERIFIER_ZIP(&e, 1, NULL, SM_ERR_LIMITE, "zip_chemin", GRAV_HAUTE);
    }
    /* Caractère de contrôle (hors octet nul) : Windows le refuse et 7-Zip le remplace, sans
     * danger ; le fichier « Icon\r » d'un dossier macOS en est un. Moyenne, d'après la revue (il
     * figurait avant dans la liste des chemins dangereux, gravité haute). */
    static const char *const controle[] = { "nom\x01.txt", "projet/Icon\r", "a\x1B[0m.txt" };
    for (size_t i = 0; i < sizeof controle / sizeof controle[0]; i++) {
        MtEntreeZip e = mt_zip_entree(controle[i], TEXTE, LG_TEXTE);
        VERIFIER_ZIP(&e, 1, NULL, SM_OK, "zip_chemin", GRAV_MOYENNE);
    }
    static const char *const sains[] = {
        "..fichier.txt", "dossier/fichier..txt", "a/./b.txt", "a/b/", "x.y/z.txt",
        "r\xC3\xA9sum\xC3\xA9.txt",
    };
    for (size_t i = 0; i < sizeof sains / sizeof sains[0]; i++) {
        MtEntreeZip e = mt_zip_entree(sains[i], TEXTE, LG_TEXTE);
        VERIFIER_ZIP(&e, 1, NULL, SM_OK, NULL, 0);
    }

    /* Lien symbolique Unix (mode 0120000 dans les attributs externes). */
    MtEntreeZip e = mt_zip_entree("raccourci", "../../etc", 9);
    e.methode = 0;
    e.systeme = 3;
    e.attributs = 0120777u << 16;
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_LIMITE, "zip_chemin", GRAV_HAUTE);
    /* Mêmes bits venant de Windows (système 0) : ce ne sont pas des modes Unix. */
    e.systeme = 0;
    VERIFIER_ZIP(&e, 1, NULL, SM_OK, NULL, 0);
}

static void test_pieces_zip_noms_membres(void)
{
    MtEntreeZip e = mt_zip_entree("setup.exe", TEXTE, LG_TEXTE);
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_LIMITE, "extension_executable", GRAV_HAUTE);
    e.nom = "dossier/script.vbs";
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_LIMITE, "extension_executable", GRAV_HAUTE);
    e.nom = "devoir.pdf.exe";
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_LIMITE, "double_extension", GRAV_HAUTE);
    e.nom = "rapport\xE2\x80\xAE" "fdp.exe";
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_LIMITE, "nom_bidi", GRAV_HAUTE);
    e.nom = "cours.pdf";
    VERIFIER_ZIP(&e, 1, NULL, SM_OK, NULL, 0);
}

static void test_pieces_zip_executables_projet(void)
{
    /* Règle R1 : dans une archive de plus de 3 entrées, un exécutable ou un script rangé dans un
     * dossier est courant (projet de TP) : moyenne. À la racine, ou dans une petite archive (le
     * leurre « double-cliquez »), il reste haute. */
    MtEntreeZip e[5] = {
        mt_zip_entree("tp/README.md", TEXTE, LG_TEXTE),
        mt_zip_entree("tp/index.html", "<html></html>", 13),
        mt_zip_entree("tp/style.css", "body{}", 6),
        mt_zip_entree("tp/js/script.js", "alert(1);", 9),
        mt_zip_entree("tp/gradlew.bat", "@echo off\r\n", 11),
    };
    VERIFIER_ZIP(e, 5, NULL, SM_OK, "extension_executable", GRAV_MOYENNE);
    e[3].nom = "script.js";
    VERIFIER_ZIP(e, 5, NULL, SM_ERR_LIMITE, "extension_executable", GRAV_HAUTE);
    e[3].nom = "./script.js";
    VERIFIER_ZIP(e, 5, NULL, SM_ERR_LIMITE, "extension_executable", GRAV_HAUTE);
    e[3].nom = "tp/js/script.js";
    /* Trois entrées ou moins : haute même dans un dossier. */
    VERIFIER_ZIP(e + 2, 3, NULL, SM_ERR_LIMITE, "extension_executable", GRAV_HAUTE);
    /* Double extension et caractère de direction : haute partout. */
    e[4].nom = "tp/devoir.pdf.exe";
    VERIFIER_ZIP(e, 5, NULL, SM_ERR_LIMITE, "double_extension", GRAV_HAUTE);
    e[4].nom = "tp/rapport\xE2\x80\xAE" "fdp.txt";
    VERIFIER_ZIP(e, 5, NULL, SM_ERR_LIMITE, "nom_bidi", GRAV_HAUTE);

    /* Contenu MZ : haute, sauf sous un dossier de compilation ou de dépendances d'une archive de
     * plus de 3 entrées. */
    e[4] = mt_zip_entree("tp/outils/app.exe", MZ_COURT, sizeof MZ_COURT - 1);
    VERIFIER_ZIP(e, 5, NULL, SM_ERR_LIMITE, "contenu_executable", GRAV_HAUTE);
    static const char *const build[] = {
        "tp/venv/Scripts/python.exe", "Projet/Bin/Debug/app.exe", "tp/obj/x.dll",
        "tp/.venv/Lib/site-packages/x/_core.pyd", "tp/node_modules/.bin/esbuild",
        "tp/target/release/outil.exe", "tp/dist/app.exe", "tp/out/a.exe", "tp/build/a.exe",
        "tp/Release/a.exe", "tp/__pycache__/a.exe", "tp/.git/hooks/a.exe",
    };
    for (size_t i = 0; i < sizeof build / sizeof build[0]; i++) {
        e[4].nom = build[i];
        VERIFIER_ZIP(e, 5, NULL, SM_OK, "contenu_executable", GRAV_MOYENNE);
    }
    e[4].nom = "tp/venv/Scripts/python.exe";
    VERIFIER_ZIP(e, 5, NULL, SM_OK, "extension_executable", GRAV_MOYENNE);
    /* Même chemin dans une petite archive, ou à la racine, ou sous un nom de fichier « bin » qui
     * n'est pas un dossier : haute. */
    MtEntreeZip petite[3] = { e[0], e[1], e[4] };
    petite[2].nom = "tp/venv/Lib/x/_core.pyd";
    VERIFIER_ZIP(petite, 3, NULL, SM_ERR_LIMITE, "contenu_executable", GRAV_HAUTE);
    e[4].nom = "photo.jpg";
    VERIFIER_ZIP(e, 5, NULL, SM_ERR_LIMITE, "contenu_executable", GRAV_HAUTE);
    e[4].nom = "tp/bin";
    VERIFIER_ZIP(e, 5, NULL, SM_ERR_LIMITE, "contenu_executable", GRAV_HAUTE);
}

static void test_pieces_zip_contenu_executable(void)
{
    static const unsigned char mz[] = "MZ\x90\0\x03\0\0\0\x04\0\0\0\xFF\xFF\0\0";
    MtEntreeZip e = mt_zip_entree("photo.jpg", mz, sizeof mz - 1);
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_LIMITE, "contenu_executable", GRAV_HAUTE);
    e.methode = 0;
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_LIMITE, "contenu_executable", GRAV_HAUTE);
    static const unsigned char elf[] = "\x7F" "ELF\x02\x01\x01\0\0\0";
    e = mt_zip_entree("lisezmoi", elf, sizeof elf - 1);
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_LIMITE, "contenu_executable", GRAV_HAUTE);
}

static void test_pieces_zip_imbrication(void)
{
    Chaine interne, milieu, externe;
    chaine_init(&interne);
    chaine_init(&milieu);
    chaine_init(&externe);
    ListeAlertes l;
    alertes_init(&l);
    InfoZip info;

    MtEntreeZip e = mt_zip_entree("a.txt", TEXTE, LG_TEXTE);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&e, 1, NULL, &interne), 0);
    MtEntreeZip m = mt_zip_entree("interne.zip", interne.donnees, interne.taille);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&m, 1, NULL, &milieu), 0);

    /* Deux niveaux : accepté. */
    VERIFIER_EGAL_ENTIER(inspecter(&milieu, &info, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(l.nb, 0);

    /* Trois niveaux : rejeté. */
    MtEntreeZip x = mt_zip_entree("milieu.zip", milieu.donnees, milieu.taille);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&x, 1, NULL, &externe), 0);
    VERIFIER_EGAL_ENTIER(inspecter(&externe, &info, &l), SM_ERR_LIMITE);
    const AlerteSecu *a = alerte(&l, "zip_imbrication");
    VERIFIER(a != NULL);
    if (a != NULL)
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_HAUTE);
    alertes_liberer(&l);

    /* Archive déguisée sous un autre nom : reconnue par ses magic bytes. */
    x.nom = "photo.jpg";
    x.methode = 0;
    VERIFIER_ZIP(&x, 1, NULL, SM_ERR_LIMITE, "zip_imbrication", GRAV_HAUTE);

    /* Profondeur de départ déjà trop grande. */
    BudgetZip b;
    zip_budget_init(&b);
    VERIFIER_EGAL_ENTIER(inspecter_budget(&interne, ZIP_PROFONDEUR_MAX + 1, &b, &info, &l),
                         SM_ERR_LIMITE);
    VERIFIER(alerte(&l, "zip_imbrication") != NULL);
    alertes_liberer(&l);
    /* Profondeur de départ inférieure à 1 : comptée comme 1 (pas de niveau gagné). */
    x.nom = "milieu.zip";
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&x, 1, NULL, &externe), 0);
    VERIFIER_EGAL_ENTIER(inspecter_budget(&externe, 0, &b, &info, &l), SM_ERR_LIMITE);
    VERIFIER_EGAL_ENTIER(inspecter_budget(&externe, -5, &b, &info, &l), SM_ERR_LIMITE);
    alertes_liberer(&l);

    /* Contenu interdit dans une archive imbriquée. */
    e.nom = "setup.exe";
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&e, 1, NULL, &interne), 0);
    m = mt_zip_entree("interne.zip", interne.donnees, interne.taille);
    VERIFIER_ZIP(&m, 1, NULL, SM_ERR_LIMITE, "extension_executable", GRAV_HAUTE);

    /* Archive imbriquée de plus de ZIP_APERCU octets : son répertoire central est au-delà de
     * l'aperçu, elle est décompressée en entier pour être inspectée. */
    size_t grand = 100 * 1024;
    unsigned char *alea = malloc(grand);
    VERIFIER(alea != NULL);
    if (alea != NULL) {
        remplir_alea(alea, grand, 7);
        MtEntreeZip g[2] = { mt_zip_entree("donnees.bin", alea, grand),
                             mt_zip_entree("setup.exe", TEXTE, LG_TEXTE) };
        VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(g, 2, NULL, &interne), 0);
        VERIFIER(interne.taille > ZIP_APERCU);
        m = mt_zip_entree("gros.zip", interne.donnees, interne.taille);
        VERIFIER_ZIP(&m, 1, NULL, SM_ERR_LIMITE, "extension_executable", GRAV_HAUTE);
        g[1].nom = "fin.txt";
        VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(g, 2, NULL, &interne), 0);
        m = mt_zip_entree("gros.zip", interne.donnees, interne.taille);
        VERIFIER_ZIP(&m, 1, NULL, SM_OK, NULL, 0);
        free(alea);
    }
    chaine_liberer(&interne);
    chaine_liberer(&milieu);
    chaine_liberer(&externe);
}

static void test_pieces_zip_depassement(void)
{
    /* 2 000 octets réels, 100 annoncés : la décompression s'arrête au 101e octet. */
    char texte[2000];
    for (size_t i = 0; i < sizeof texte; i++)
        texte[i] = TEXTE[i % LG_TEXTE];
    MtEntreeZip e = mt_zip_entree("a.txt", texte, sizeof texte);
    e.usize = 100;
    Chaine c;
    chaine_init(&c);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&e, 1, NULL, &c), 0);
    ListeAlertes l;
    alertes_init(&l);
    InfoZip info;
    BudgetZip b;
    zip_budget_init(&b);
    VERIFIER_EGAL_ENTIER(inspecter_budget(&c, 1, &b, &info, &l), SM_ERR_LIMITE);
    const AlerteSecu *a = alerte(&l, "zip_depassement");
    VERIFIER(a != NULL);
    if (a != NULL)
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_HAUTE);
    VERIFIER(ZIP_BUDGET_OCTETS - b.octets <= 101);
    alertes_liberer(&l);
    chaine_liberer(&c);

    /* Contenu plus petit qu'annoncé : archive mal formée. */
    e = mt_zip_entree("a.txt", TEXTE, LG_TEXTE);
    e.usize = 5000;
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);

    /* Flux deflate invalide (bloc de type 3). */
    e = mt_zip_entree("a.txt", "\xFF\xFF\xFF\xFF", 4);
    e.brut = 1;
    e.usize = 10;
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);

    /* Flux deflate tronqué. */
    e = mt_zip_entree("a.txt", "\x02", 1);
    e.brut = 1;
    e.usize = 10;
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);

    /* Archive imbriquée de plus de ZIP_APERCU octets dont la taille annoncée est trop petite : le
     * dépassement est vu pendant la décompression complète. */
    size_t grand = 100 * 1024;
    unsigned char *alea = malloc(grand);
    VERIFIER(alea != NULL);
    if (alea != NULL) {
        remplir_alea(alea, grand, 11);
        MtEntreeZip g = mt_zip_entree("donnees.bin", alea, grand);
        g.methode = 0;
        Chaine interne;
        chaine_init(&interne);
        VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&g, 1, NULL, &interne), 0);
        MtEntreeZip m = mt_zip_entree("interne.zip", interne.donnees, interne.taille);
        m.usize = (int64_t)interne.taille - 10;
        VERIFIER_ZIP(&m, 1, NULL, SM_ERR_LIMITE, "zip_depassement", GRAV_HAUTE);
        chaine_liberer(&interne);
        free(alea);
    }
}

static void test_pieces_zip_chiffre_et_methode(void)
{
    unsigned char alea[64];
    remplir_alea(alea, sizeof alea, 3);
    MtEntreeZip e = mt_zip_entree("sujet.pdf", alea, sizeof alea);
    e.brut = 1;
    e.drapeaux = 1;
    e.usize = 500;
    Chaine c;
    chaine_init(&c);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&e, 1, NULL, &c), 0);
    ListeAlertes l;
    alertes_init(&l);
    InfoZip info;
    BudgetZip b;
    zip_budget_init(&b);
    VERIFIER_EGAL_ENTIER(inspecter_budget(&c, 1, &b, &info, &l), SM_OK);
    const AlerteSecu *a = alerte(&l, "zip_chiffre");
    VERIFIER(a != NULL);
    if (a != NULL)
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_MOYENNE);
    VERIFIER_EGAL_ENTIER(b.octets, ZIP_BUDGET_OCTETS);
    alertes_liberer(&l);
    chaine_liberer(&c);

    /* Le nom reste visible quand le contenu est chiffré. */
    e.nom = "setup.exe";
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_LIMITE, "extension_executable", GRAV_HAUTE);
    /* Chiffrement AES (méthode 99). */
    e.nom = "sujet.pdf";
    e.methode = 99;
    VERIFIER_ZIP(&e, 1, NULL, SM_OK, "zip_chiffre", GRAV_MOYENNE);

    /* Méthode non prise en charge (bzip2). */
    e = mt_zip_entree("a.txt", alea, sizeof alea);
    e.brut = 1;
    e.methode = 12;
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_FORMAT, "zip_methode", GRAV_HAUTE);
}

static void test_pieces_zip_drapeaux_chiffrement(void)
{
    /* Bit 6 (chiffrement fort) ou bit 13 sans le bit 0 : 7-Zip, l'Explorateur et Python ne lisent
     * que le bit 0 et extraient l'entrée en clair. Ce n'est pas une entrée chiffrée (qu'on ne
     * pourrait pas inspecter) : archive mal formée, bloquée. */
    static const unsigned char mz[] = "MZ\x90\0\x03\0\0\0\x04\0\0\0\xFF\xFF\0\0";
    MtEntreeZip e = mt_zip_entree("rapport.txt", mz, sizeof mz - 1);
    e.drapeaux = 0x0040;
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);
    e.drapeaux = 0x2000;
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);

    /* Chiffrement fort avec le bit 0 : entrée chiffrée, non inspectable. */
    unsigned char alea[64];
    remplir_alea(alea, sizeof alea, 13);
    e = mt_zip_entree("sujet.pdf", alea, sizeof alea);
    e.brut = 1;
    e.usize = 500;
    e.drapeaux = 0x0041;
    VERIFIER_ZIP(&e, 1, NULL, SM_OK, "zip_chiffre", GRAV_MOYENNE);

    /* Bits 6 ou 13 différents entre l'en-tête local et le répertoire central. */
    e.drapeaux_local = 0x0001;
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);
    e.drapeaux = 0x0001;
    e.drapeaux_local = 0x2001;
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);
}

static void test_pieces_zip_fin_repertoire(void)
{
    MtEntreeZip e = mt_zip_entree("a.txt", TEXTE, LG_TEXTE);
    MtOptionsZip o = mt_zip_options();

    /* Commentaire de 65 535 octets (le maximum) : la fin du répertoire central est trouvée. */
    unsigned char *com = malloc(65535);
    VERIFIER(com != NULL);
    if (com == NULL)
        return;
    memset(com, 'c', 65535);
    o.commentaire = com;
    o.taille_commentaire = 65535;
    VERIFIER_ZIP(&e, 1, &o, SM_OK, NULL, 0);

    /* Plus de 64 Kio après la fin du répertoire central : introuvable, archive rejetée. */
    o.taille_commentaire = 100;
    o.queue = 70000;
    VERIFIER_ZIP(&e, 1, &o, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);

    /* Quelques octets après le commentaire annoncé. */
    o.queue = 5;
    VERIFIER_ZIP(&e, 1, &o, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);

    /* Une seconde fin de répertoire (vide) cachée dans le commentaire : deux lectures possibles,
     * archive rejetée. */
    unsigned char faux[22];
    memset(faux, 0, sizeof faux);
    memcpy(faux, "PK\x05\x06", 4);
    o.commentaire = faux;
    o.taille_commentaire = sizeof faux;
    o.queue = 0;
    VERIFIER_ZIP(&e, 1, &o, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);
    free(com);

    /* Trop court pour une fin de répertoire central. */
    ListeAlertes l;
    alertes_init(&l);
    InfoZip info;
    VERIFIER_EGAL_ENTIER(zip_inspecter((const unsigned char *)"PK\x05\x06", 4, 1, &info, &l),
                         SM_ERR_FORMAT);
    VERIFIER(alerte(&l, "zip_malforme") != NULL);
    alertes_liberer(&l);

    /* Plusieurs volumes. */
    o = mt_zip_options();
    o.disque = 1;
    VERIFIER_ZIP(&e, 1, &o, SM_ERR_FORMAT, "zip_multivolume", GRAV_HAUTE);
}

static void test_pieces_zip_zip64(void)
{
    MtEntreeZip e = mt_zip_entree("a.txt", TEXTE, LG_TEXTE);
    e.methode = 0;
    e.usize = e.csize = 0xFFFFFFFF;
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_FORMAT, "zip64", GRAV_HAUTE);

    static const unsigned char extra64[20] = { 0x01, 0x00, 16, 0 };
    e = mt_zip_entree("a.txt", TEXTE, LG_TEXTE);
    e.extra = extra64;
    e.taille_extra = sizeof extra64;
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_FORMAT, "zip64", GRAV_HAUTE);

    /* Un autre champ extra (horodatage) est accepté. */
    static const unsigned char extra_ut[9] = { 0x55, 0x54, 5, 0, 1, 0x10, 0x20, 0x30, 0x40 };
    e.extra = extra_ut;
    e.taille_extra = sizeof extra_ut;
    VERIFIER_ZIP(&e, 1, NULL, SM_OK, NULL, 0);
}

static void test_pieces_zip_entetes_incoherents(void)
{
    /* Nom différent dans l'en-tête local : deux extracteurs verraient deux fichiers différents. */
    MtEntreeZip e[2] = { mt_zip_entree("rapport.txt", TEXTE, LG_TEXTE),
                         mt_zip_entree("annexe.txt", TEXTE, LG_TEXTE) };
    e[0].nom_local = "rapport.exe";
    VERIFIER_ZIP(e, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);
    e[0].nom_local = NULL;

    /* Nombre d'entrées annoncé différent du répertoire central. */
    MtOptionsZip o = mt_zip_options();
    o.nb_annonce = 3;
    VERIFIER_ZIP(e, 2, &o, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);
    o.nb_annonce = 1;
    VERIFIER_ZIP(e, 2, &o, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);

    /* Entrée stockée dont les deux tailles diffèrent. */
    e[0].methode = 0;
    e[0].usize = (int64_t)LG_TEXTE + 1;
    VERIFIER_ZIP(e, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);

    /* En-tête local hors de l'archive. */
    e[0] = mt_zip_entree("rapport.txt", TEXTE, LG_TEXTE);
    e[0].decalage = 0x7FFFFFF0;
    VERIFIER_ZIP(e, 1, NULL, SM_ERR_LIMITE, "zip_chevauchement", GRAV_HAUTE);
}

static void test_pieces_zip_nom_unicode(void)
{
    /* Champ extra 0x7075 (nom Unicode d'Info-ZIP) : 7-Zip, WinRAR et libarchive affichent et
     * extraient ce nom au lieu du nom principal. Un script sans contenu reconnaissable passerait
     * sous un nom de texte. */
    static const char JSCRIPT[] = "WScript.Echo(\"bonjour\");\r\n";
    unsigned char x[128];
    MtEntreeZip e = mt_zip_entree("notes.txt", JSCRIPT, sizeof JSCRIPT - 1);
    e.taille_extra = mt_zip_extra_unicode(x, sizeof x, "notes.txt", "notes.js");
    e.extra = x;
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);

    /* Même nom : accepté. */
    e.taille_extra = mt_zip_extra_unicode(x, sizeof x, "notes.txt", "notes.txt");
    VERIFIER_ZIP(&e, 1, NULL, SM_OK, NULL, 0);

    /* Seulement dans l'en-tête local (lu par les extracteurs en flux). */
    static const unsigned char rien[1] = { 0 };
    e.extra_local = x;
    e.taille_extra_local = mt_zip_extra_unicode(x, sizeof x, "notes.txt", "notes.js");
    e.extra = rien;
    e.taille_extra = 0;
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);
    e.extra_local = NULL;
    e.taille_extra_local = 0;

    /* Zip d'Info-ZIP sous Windows : nom principal dans la page de code OEM (é = 0x82), nom Unicode
     * en UTF-8. Mêmes caractères : accepté. */
    e = mt_zip_entree("r\x82sum\x82.txt", TEXTE, LG_TEXTE);
    e.taille_extra = mt_zip_extra_unicode(x, sizeof x, "r\x82sum\x82.txt",
                                          "r\xC3\xA9sum\xC3\xA9.txt");
    e.extra = x;
    VERIFIER_ZIP(&e, 1, NULL, SM_OK, NULL, 0);
    /* Les caractères non ASCII du nom Unicode sont examinés : U+202E. */
    e = mt_zip_entree("rapport\x82.txt", TEXTE, LG_TEXTE);
    e.taille_extra = mt_zip_extra_unicode(x, sizeof x, "rapport\x82.txt",
                                          "rapport\xE2\x80\xAE.txt");
    e.extra = x;
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_LIMITE, "nom_bidi", GRAV_HAUTE);
    /* Extension ou chemin différents derrière un nom OEM. */
    e.taille_extra = mt_zip_extra_unicode(x, sizeof x, "rapport\x82.txt", "rapport\xC3\xA9.exe");
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);
    e.taille_extra = mt_zip_extra_unicode(x, sizeof x, "rapport\x82.txt", "../rapport\xC3\xA9.txt");
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);

    /* Bloc 0x7075 trop court pour sa version et son CRC. */
    static const unsigned char court[7] = { 0x75, 0x70, 3, 0, 1, 0, 0 };
    e = mt_zip_entree("notes.txt", TEXTE, LG_TEXTE);
    e.extra = court;
    e.taille_extra = sizeof court;
    VERIFIER_ZIP(&e, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);
}

static const char TYPES_DOCX[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
    "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
    "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
    "<Override PartName=\"/word/document.xml\" ContentType=\"application/"
    "vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/></Types>";
static const char TYPES_DOCM[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
    "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
    "<Default Extension=\"bin\" ContentType=\"application/vnd.ms-office.vbaProject\"/>"
    "<Default Extension=\"xml\" ContentType=\"application/xml\"/></Types>";
static const char RELS[] = "<?xml version=\"1.0\"?><Relationships/>";
static const char DOCUMENT[] = "<?xml version=\"1.0\"?><w:document><w:body/></w:document>";

/* docx minimal ; supplement (nom, contenu) ajouté s'il n'est pas NULL. */
static int fabriquer_docx(const char *types, const char *nom_sup, const Chaine *sup, Chaine *c)
{
    MtEntreeZip e[4] = { mt_zip_entree("[Content_Types].xml", types, strlen(types)),
                         mt_zip_entree("_rels/.rels", RELS, sizeof RELS - 1),
                         mt_zip_entree("word/document.xml", DOCUMENT, sizeof DOCUMENT - 1),
                         mt_zip_entree("", "", 0) };
    size_t nb = 3;
    if (nom_sup != NULL) {
        e[3] = mt_zip_entree(nom_sup, sup->donnees, sup->taille);
        nb = 4;
    }
    return mt_zip_fabriquer(e, nb, NULL, c);
}

static void test_pieces_zip_ooxml_macros(void)
{
    Chaine docx, ole;
    chaine_init(&docx);
    chaine_init(&ole);
    ListeAlertes l;
    alertes_init(&l);
    InfoZip info;

    /* docx propre. */
    VERIFIER_EGAL_ENTIER(fabriquer_docx(TYPES_DOCX, NULL, NULL, &docx), 0);
    VERIFIER_EGAL_ENTIER(inspecter(&docx, &info, &l), SM_OK);
    VERIFIER(info.ooxml);
    VERIFIER(!info.a_macro_vba);
    VERIFIER_EGAL_ENTIER(l.nb, 0);

    /* docm : word/vbaProject.bin, repéré dans le répertoire central sans rien décompresser. */
    const char *vba[] = { "VBA", "_VBA_PROJECT", "dir" };
    const int types_vba[] = { 1, 2, 2 };
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(vba, types_vba, 3, &ole), 0);
    VERIFIER_EGAL_ENTIER(fabriquer_docx(TYPES_DOCX, "word/vbaProject.bin", &ole, &docx), 0);
    BudgetZip b;
    zip_budget_init(&b);
    VERIFIER_EGAL_ENTIER(inspecter_budget(&docx, 1, &b, &info, &l), SM_ERR_LIMITE);
    VERIFIER(info.ooxml && info.a_macro_vba);
    const AlerteSecu *a = alerte(&l, "macro_office");
    VERIFIER(a != NULL);
    if (a != NULL)
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(b.octets, ZIP_BUDGET_OCTETS);
    alertes_liberer(&l);

    /* Rapport zippé dont le docx contient un graphique Excel (xlsx incorporé) : un document OOXML
     * n'est pas un niveau d'archive, zip → docx → xlsx est accepté. */
    {
        Chaine xlsx, rapport, zip;
        chaine_init(&xlsx);
        chaine_init(&rapport);
        chaine_init(&zip);
        VERIFIER_EGAL_ENTIER(fabriquer_docx(TYPES_DOCX, NULL, NULL, &xlsx), 0);
        VERIFIER_EGAL_ENTIER(fabriquer_docx(TYPES_DOCX, "word/embeddings/Feuille1.xlsx", &xlsx,
                                            &rapport), 0);
        MtEntreeZip r = mt_zip_entree("rendu/rapport.docx", rapport.donnees, rapport.taille);
        VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&r, 1, NULL, &zip), 0);
        VERIFIER_EGAL_ENTIER(inspecter(&zip, &info, &l), SM_OK);
        VERIFIER_EGAL_ENTIER(l.nb, 0);
        /* zip → zip → docx : deux niveaux d'archives seulement. */
        MtEntreeZip z = mt_zip_entree("rendu.zip", zip.donnees, zip.taille);
        Chaine zip2;
        chaine_init(&zip2);
        VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&z, 1, NULL, &zip2), 0);
        VERIFIER_EGAL_ENTIER(inspecter(&zip2, &info, &l), SM_OK);
        VERIFIER_EGAL_ENTIER(l.nb, 0);
        /* Mais un ZIP ordinaire caché dans ce docx serait un troisième niveau d'archive. */
        Chaine interne;
        chaine_init(&interne);
        MtEntreeZip a = mt_zip_entree("a.txt", TEXTE, LG_TEXTE);
        VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&a, 1, NULL, &interne), 0);
        VERIFIER_EGAL_ENTIER(fabriquer_docx(TYPES_DOCX, "word/media/image1.png", &interne,
                                            &rapport), 0);
        r = mt_zip_entree("rendu/rapport.docx", rapport.donnees, rapport.taille);
        VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&r, 1, NULL, &zip), 0);
        z = mt_zip_entree("rendu.zip", zip.donnees, zip.taille);
        VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&z, 1, NULL, &zip2), 0);
        VERIFIER_EGAL_ENTIER(inspecter(&zip2, &info, &l), SM_ERR_LIMITE);
        VERIFIER(alerte(&l, "zip_imbrication") != NULL);
        alertes_liberer(&l);

        /* Documents OOXML emboîtés sans fin : plafond de ZIP_NIVEAUX_MAX niveaux en tout. */
        VERIFIER_EGAL_ENTIER(fabriquer_docx(TYPES_DOCX, NULL, NULL, &xlsx), 0);
        for (int k = 0; k < ZIP_NIVEAUX_MAX; k++) {
            VERIFIER_EGAL_ENTIER(fabriquer_docx(TYPES_DOCX, "word/embeddings/objet.docx", &xlsx,
                                                &rapport), 0);
            chaine_vider(&xlsx);
            chaine_ajouter(&xlsx, rapport.donnees, rapport.taille);
        }
        VERIFIER_EGAL_ENTIER(inspecter(&xlsx, &info, &l), SM_ERR_LIMITE);
        VERIFIER(alerte(&l, "zip_imbrication") != NULL);
        alertes_liberer(&l);
        chaine_liberer(&interne);
        chaine_liberer(&zip2);
        chaine_liberer(&xlsx);
        chaine_liberer(&rapport);
        chaine_liberer(&zip);
    }

    /* Projet VBA renommé : retrouvé par le contenu (conteneur OLE2 avec _VBA_PROJECT). */
    VERIFIER_EGAL_ENTIER(fabriquer_docx(TYPES_DOCX, "word/donnees.bin", &ole, &docx), 0);
    VERIFIER_EGAL_ENTIER(inspecter(&docx, &info, &l), SM_ERR_LIMITE);
    VERIFIER(info.a_macro_vba);
    VERIFIER(alerte(&l, "macro_office") != NULL);
    alertes_liberer(&l);

    /* Type de contenu vbaProject déclaré dans [Content_Types].xml. */
    VERIFIER_EGAL_ENTIER(fabriquer_docx(TYPES_DOCM, NULL, NULL, &docx), 0);
    VERIFIER_EGAL_ENTIER(inspecter(&docx, &info, &l), SM_ERR_LIMITE);
    VERIFIER(alerte(&l, "macro_office") != NULL);
    alertes_liberer(&l);

    /* Feuille de macros Excel 4.0 (xlsm). */
    Chaine feuille;
    chaine_init(&feuille);
    chaine_ajouter_texte(&feuille, "<xm:macrosheet/>");
    VERIFIER_EGAL_ENTIER(fabriquer_docx(TYPES_DOCX, "xl/macrosheets/sheet1.xml", &feuille, &docx),
                         0);
    VERIFIER_EGAL_ENTIER(inspecter(&docx, &info, &l), SM_ERR_LIMITE);
    VERIFIER(alerte(&l, "macro_office") != NULL);
    alertes_liberer(&l);
    chaine_liberer(&feuille);

    /* Objet OLE incorporé sans macro : accepté. */
    const char *objet[] = { "\x01" "CompObj", "Contents" };
    const int types_objet[] = { 2, 2 };
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(objet, types_objet, 2, &ole), 0);
    VERIFIER_EGAL_ENTIER(fabriquer_docx(TYPES_DOCX, "word/embeddings/oleObject1.bin", &ole, &docx),
                         0);
    VERIFIER_EGAL_ENTIER(inspecter(&docx, &info, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(l.nb, 0);

    /* Archive imbriquée qui contient un docm : la macro remonte. */
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(vba, types_vba, 3, &ole), 0);
    VERIFIER_EGAL_ENTIER(fabriquer_docx(TYPES_DOCX, "word/vbaProject.bin", &ole, &docx), 0);
    MtEntreeZip m = mt_zip_entree("cours.docm", docx.donnees, docx.taille);
    Chaine externe;
    chaine_init(&externe);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&m, 1, NULL, &externe), 0);
    VERIFIER_EGAL_ENTIER(inspecter(&externe, &info, &l), SM_ERR_LIMITE);
    VERIFIER(info.a_macro_vba);
    VERIFIER(!info.ooxml);
    VERIFIER(alerte(&l, "macro_office") != NULL);
    alertes_liberer(&l);
    chaine_liberer(&externe);

    chaine_liberer(&docx);
    chaine_liberer(&ole);
}

/* Le document OOXML n'est pas un niveau d'archive que s'il en est un : extension OOXML et partie
 * principale (word/document.xml…), pas un simple « [Content_Types].xml » vide. */
static void test_pieces_zip_ooxml_niveau(void)
{
    static const char *const MILIEUX[][3] = {
        /* nom du membre, partie principale (NULL : aucune), niveau gagné */
        { "a.docx", NULL, "non" },
        { "a.zip", "word/document.xml", "non" },
        { "a.docx", "word/document.xml", "oui" },
        { "a.xlsx", "xl/workbook.xml", "oui" },
    };
    ListeAlertes l;
    alertes_init(&l);
    InfoZip info;
    Chaine bas, milieu, haut;
    chaine_init(&bas);
    chaine_init(&milieu);
    chaine_init(&haut);
    MtEntreeZip t = mt_zip_entree("a.txt", TEXTE, LG_TEXTE);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&t, 1, NULL, &bas), 0);
    for (size_t i = 0; i < sizeof MILIEUX / sizeof MILIEUX[0]; i++) {
        /* x.zip ⊃ milieu ⊃ b.zip ⊃ a.txt : trois niveaux, sauf si milieu est un vrai document. */
        MtEntreeZip m[3] = { mt_zip_entree("[Content_Types].xml", "", 0),
                             mt_zip_entree("word/media/b.zip", bas.donnees, bas.taille),
                             mt_zip_entree(MILIEUX[i][1] != NULL ? MILIEUX[i][1] : "", DOCUMENT,
                                           sizeof DOCUMENT - 1) };
        VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(m, MILIEUX[i][1] != NULL ? 3 : 2, NULL, &milieu), 0);
        MtEntreeZip h = mt_zip_entree(MILIEUX[i][0], milieu.donnees, milieu.taille);
        VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&h, 1, NULL, &haut), 0);
        int document = strcmp(MILIEUX[i][2], "oui") == 0;
        VERIFIER_EGAL_ENTIER(inspecter(&haut, &info, &l), (document ? SM_OK : SM_ERR_LIMITE));
        VERIFIER((alerte(&l, "zip_imbrication") != NULL) == !document);
        alertes_liberer(&l);
    }
    /* rendu.zip ⊃ a.zip ⊃ b.zip ⊃ c.zip, rendu.zip et a.zip avec un « [Content_Types].xml » vide :
     * quatre niveaux. */
    MtEntreeZip m[2] = { mt_zip_entree("[Content_Types].xml", "", 0),
                         mt_zip_entree("b.zip", NULL, 0) };
    MtEntreeZip c = mt_zip_entree("c.zip", bas.donnees, bas.taille);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&c, 1, NULL, &milieu), 0);
    m[1] = mt_zip_entree("b.zip", milieu.donnees, milieu.taille);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(m, 2, NULL, &haut), 0);
    m[1] = mt_zip_entree("a.zip", haut.donnees, haut.taille);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(m, 2, NULL, &milieu), 0);
    VERIFIER_EGAL_ENTIER(inspecter(&milieu, &info, &l), SM_ERR_LIMITE);
    VERIFIER(alerte(&l, "zip_imbrication") != NULL);
    alertes_liberer(&l);

    /* Pièce jointe : seul son nom dit si c'est un document. pj ⊃ a.zip ⊃ b.zip ⊃ a.txt, pj avec
     * [Content_Types].xml et word/document.xml : trois niveaux sous rendu.zip, deux sous
     * rapport.docx. */
    MtEntreeZip b = mt_zip_entree("b.zip", bas.donnees, bas.taille);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&b, 1, NULL, &milieu), 0);
    MtEntreeZip a = mt_zip_entree("word/media/a.zip", milieu.donnees, milieu.taille);
    MtEntreeZip p[3] = { mt_zip_entree("[Content_Types].xml", TYPES_DOCX, sizeof TYPES_DOCX - 1),
                         mt_zip_entree("word/document.xml", DOCUMENT, sizeof DOCUMENT - 1), a };
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(p, 3, NULL, &haut), 0);
    VerdictPiece v;
    VERIFIER_EGAL_ENTIER(pieces_analyser("rendu.zip", (const unsigned char *)haut.donnees,
                                         haut.taille, &v, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    VERIFIER(alerte(&l, "zip_imbrication") != NULL);
    alertes_liberer(&l);
    VERIFIER_EGAL_ENTIER(pieces_analyser("rapport.docx", (const unsigned char *)haut.donnees,
                                         haut.taille, &v, &l), SM_OK);
    VERIFIER(alerte(&l, "zip_imbrication") == NULL);
    alertes_liberer(&l);
    chaine_liberer(&bas);
    chaine_liberer(&milieu);
    chaine_liberer(&haut);
}

/* Une alerte par règle et par pièce jointe, même répétée dans mille archives imbriquées. */
static void test_pieces_zip_alertes_par_piece(void)
{
    Chaine petit, externe;
    chaine_init(&petit);
    chaine_init(&externe);
    MtEntreeZip e = mt_zip_entree("secret.txt", TEXTE, LG_TEXTE);
    e.drapeaux = 1;
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&e, 1, NULL, &petit), 0);
    enum { NB = 40 };
    MtEntreeZip m[NB];
    char noms[NB][16];
    for (size_t i = 0; i < NB; i++) {
        snprintf(noms[i], sizeof noms[i], "td%u.zip", (unsigned)i);
        m[i] = mt_zip_entree(noms[i], petit.donnees, petit.taille);
    }
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(m, NB, NULL, &externe), 0);
    ListeAlertes l;
    alertes_init(&l);
    InfoZip info;
    VERIFIER_EGAL_ENTIER(inspecter(&externe, &info, &l), SM_OK);
    size_t nb = 0;
    for (size_t i = 0; i < l.nb; i++)
        if (strcmp(l.liste[i].regle, "zip_chiffre") == 0)
            nb++;
    VERIFIER_EGAL_ENTIER(nb, 1);
    alertes_liberer(&l);
    chaine_liberer(&petit);
    chaine_liberer(&externe);
}

static void test_pieces_zip_non_inspectable(void)
{
    /* Archive RAR ou tar dans un ZIP : on ne sait pas l'ouvrir. */
    static const unsigned char rar[] = "Rar!\x1A\x07\x01\0\x33\x92\xB5\xE5\x0A\x01\x05\x06\0\x05";
    MtEntreeZip e = mt_zip_entree("cours.rar", rar, sizeof rar - 1);
    VERIFIER_ZIP(&e, 1, NULL, SM_OK, "non_inspectable", GRAV_MOYENNE);
    unsigned char tar[1024];
    memset(tar, 0, sizeof tar);
    memcpy(tar, "devoir.txt", 10);
    memcpy(tar + 257, "ustar\0" "00", 8);
    e = mt_zip_entree("cours.tar", tar, sizeof tar);
    VERIFIER_ZIP(&e, 1, NULL, SM_OK, "non_inspectable", GRAV_MOYENNE);

    /* Document Office protégé par mot de passe dans l'archive. */
    const char *chiffre[] = { "EncryptionInfo", "EncryptedPackage" };
    const int types[] = { 2, 2 };
    Chaine ole;
    chaine_init(&ole);
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(chiffre, types, 2, &ole), 0);
    e = mt_zip_entree("note.docx", ole.donnees, ole.taille);
    VERIFIER_ZIP(&e, 1, NULL, SM_OK, "non_inspectable", GRAV_MOYENNE);
    chaine_liberer(&ole);

    /* Images disque et archives reconnues à leur seul nom : un VHD fixe n'a pas de signature au
     * début, un tar v7 non plus ; Windows monte .vhd, .img et .iso d'un double clic. */
    unsigned char disque[8192];
    remplir_alea(disque, sizeof disque, 21);
    disque[510] = 0x55;
    disque[511] = 0xAA;
    static const char *const images[] = { "cours/cours.vhd", "cours.img", "cours.iso", "td.vhdx" };
    for (size_t i = 0; i < sizeof images / sizeof images[0]; i++) {
        e = mt_zip_entree(images[i], disque, sizeof disque);
        VERIFIER_ZIP(&e, 1, NULL, SM_OK, "non_inspectable", GRAV_MOYENNE);
    }
    unsigned char v7[1024];
    memset(v7, 0, sizeof v7);
    memcpy(v7, "devoir.txt", 10);
    memcpy(v7 + 100, "0000644\0", 8);
    e = mt_zip_entree("rendu.tar", v7, sizeof v7);
    VERIFIER_ZIP(&e, 1, NULL, SM_OK, "non_inspectable", GRAV_MOYENNE);

    /* Un ZIP propre sous un nom d'image disque : inspecté, et non inspectable quand même (Windows
     * le monterait comme une image). */
    Chaine interne;
    chaine_init(&interne);
    MtEntreeZip a = mt_zip_entree("a.txt", TEXTE, LG_TEXTE);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&a, 1, NULL, &interne), 0);
    e = mt_zip_entree("facture.img", interne.donnees, interne.taille);
    VERIFIER_ZIP(&e, 1, NULL, SM_OK, "non_inspectable", GRAV_MOYENNE);
    /* Sous un nom d'archive qu'on ne sait pas ouvrir, un ZIP est simplement inspecté. */
    e.nom = "cours.rar";
    VERIFIER_ZIP(&e, 1, NULL, SM_OK, NULL, 0);
    chaine_liberer(&interne);
}

/* Les seuils du §7.2 viennent du budget de l'e-mail (zip_budget_init : valeurs du cahier des
 * charges) : la phase 5 les lira dans les réglages. Inspecte c avec les seuils donnés ; renvoie le
 * code et laisse les alertes dans l. */
static int inspecter_seuils(const Chaine *c, const SeuilsZip *s, ListeAlertes *l)
{
    BudgetZip b;
    zip_budget_init(&b);
    if (s != NULL)
        b.seuils = *s;
    InfoZip info;
    return inspecter_budget(c, 1, &b, &info, l);
}

static void test_pieces_zip_seuils_reglables(void)
{
    BudgetZip b;
    zip_budget_init(&b);
    VERIFIER_EGAL_ENTIER(b.seuils.ratio_max, ZIP_RATIO_MAX);
    VERIFIER_EGAL_ENTIER(b.seuils.total_max, ZIP_TOTAL_MAX);
    VERIFIER_EGAL_ENTIER(b.seuils.nb_max, ZIP_NB_MAX);
    VERIFIER_EGAL_ENTIER(b.seuils.profondeur_max, ZIP_PROFONDEUR_MAX);

    /* Taux d'environ 500 pour 1 : refusé par défaut, accepté avec un seuil de 1 000. */
    static unsigned char zeros[20000];
    MtEntreeZip z = mt_zip_entree("mesures.csv", zeros, sizeof zeros);
    Chaine c;
    chaine_init(&c);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&z, 1, NULL, &c), 0);
    ListeAlertes l;
    alertes_init(&l);
    VERIFIER_EGAL_ENTIER(inspecter_seuils(&c, NULL, &l), SM_ERR_LIMITE);
    VERIFIER(alerte(&l, "zip_ratio") != NULL);
    alertes_liberer(&l);
    SeuilsZip s = b.seuils;
    s.ratio_max = 1000;
    VERIFIER_EGAL_ENTIER(inspecter_seuils(&c, &s, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    alertes_liberer(&l);

    /* Trois entrées de LG_TEXTE octets : nombre et taille totale. */
    MtEntreeZip e[3] = { mt_zip_entree("a.txt", TEXTE, LG_TEXTE),
                         mt_zip_entree("b.txt", TEXTE, LG_TEXTE),
                         mt_zip_entree("c.txt", TEXTE, LG_TEXTE) };
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(e, 3, NULL, &c), 0);
    VERIFIER_EGAL_ENTIER(inspecter_seuils(&c, NULL, &l), SM_OK);
    alertes_liberer(&l);
    s = b.seuils;
    s.nb_max = 2;
    VERIFIER_EGAL_ENTIER(inspecter_seuils(&c, &s, &l), SM_ERR_LIMITE);
    VERIFIER(alerte(&l, "zip_nb_fichiers") != NULL);
    alertes_liberer(&l);
    s = b.seuils;
    s.total_max = 2 * LG_TEXTE;
    VERIFIER_EGAL_ENTIER(inspecter_seuils(&c, &s, &l), SM_ERR_LIMITE);
    VERIFIER(alerte(&l, "zip_taille_totale") != NULL);
    alertes_liberer(&l);

    /* Une archive dans une archive : deux niveaux, acceptés par défaut, refusés avec 1. */
    Chaine interne;
    chaine_init(&interne);
    MtEntreeZip a = mt_zip_entree("a.txt", TEXTE, LG_TEXTE);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&a, 1, NULL, &interne), 0);
    MtEntreeZip x = mt_zip_entree("annexes.zip", interne.donnees, interne.taille);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&x, 1, NULL, &c), 0);
    VERIFIER_EGAL_ENTIER(inspecter_seuils(&c, NULL, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    alertes_liberer(&l);
    s = b.seuils;
    s.profondeur_max = 1;
    VERIFIER_EGAL_ENTIER(inspecter_seuils(&c, &s, &l), SM_ERR_LIMITE);
    const AlerteSecu *imb = alerte(&l, "zip_imbrication");
    VERIFIER(imb != NULL && strstr(imb->detail, "plus de 1 niveau") != NULL);
    alertes_liberer(&l);
    chaine_liberer(&interne);
    chaine_liberer(&c);
}

static void test_pieces_zip_budget(void)
{
    MtEntreeZip e[2] = { mt_zip_entree("a.txt", TEXTE, LG_TEXTE),
                         mt_zip_entree("b.txt", TEXTE, LG_TEXTE) };
    Chaine c;
    chaine_init(&c);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(e, 2, NULL, &c), 0);
    ListeAlertes l;
    alertes_init(&l);
    InfoZip info;

    /* Plus assez d'octets à décompresser : rien n'est décompressé, et l'archive est bloquée (règle
     * R2 : l'attaquant choisit les limites de SupMail, une archive qu'elles empêchent de lire
     * n'est pas « à vérifier » mais refusée). */
    BudgetZip b;
    zip_budget_init(&b);
    b.octets = 10;
    VERIFIER_EGAL_ENTIER(inspecter_budget(&c, 1, &b, &info, &l), SM_ERR_LIMITE);
    const AlerteSecu *a = alerte(&l, "zip_trop_gros");
    VERIFIER(a != NULL);
    if (a != NULL)
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_HAUTE);
    VERIFIER_EGAL_ENTIER(l.nb, 1);   /* une seule alerte par règle et par archive */
    VERIFIER_EGAL_ENTIER(b.octets, 10);
    alertes_liberer(&l);

    /* Plus assez d'entrées à examiner : bloquée aussi. */
    b.octets = ZIP_BUDGET_OCTETS;
    b.entrees = 1;
    VERIFIER_EGAL_ENTIER(inspecter_budget(&c, 1, &b, &info, &l), SM_ERR_LIMITE);
    a = alerte(&l, "zip_trop_gros");
    VERIFIER(a != NULL);
    if (a != NULL)
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_HAUTE);
    alertes_liberer(&l);

    /* Le budget diminue de ce qui est décompressé et examiné. */
    zip_budget_init(&b);
    VERIFIER_EGAL_ENTIER(inspecter_budget(&c, 1, &b, &info, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(b.octets, ZIP_BUDGET_OCTETS - 2 * LG_TEXTE);
    VERIFIER_EGAL_ENTIER(b.entrees, ZIP_BUDGET_ENTREES - 2);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    alertes_liberer(&l);
    chaine_liberer(&c);
}

static void test_pieces_zip_limites_propres(void)
{
    /* Règle R2 : un ZIP ou un OLE2 imbriqué que les limites de SupMail (taille d'un membre, budget
     * d'octets) empêchent d'inspecter est bloqué (zip_trop_gros), pas « à vérifier ». */
    Chaine interne, c;
    chaine_init(&interne);
    chaine_init(&c);
    ListeAlertes l;
    alertes_init(&l);
    InfoZip info;
    size_t grand = 300 * 1024;
    unsigned char *alea = malloc(grand);
    VERIFIER(alea != NULL);
    if (alea == NULL)
        return;
    remplir_alea(alea, grand, 17);

    /* td.zip annonce plus de ZIP_MEMBRE_MAX octets (taux sous 100) : facture.exe n'est jamais lu. */
    MtEntreeZip g[2] = { mt_zip_entree("remplissage.bin", alea, grand),
                         mt_zip_entree("facture.exe", MZ_COURT, sizeof MZ_COURT - 1) };
    g[0].methode = 0;
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(g, 2, NULL, &interne), 0);
    MtEntreeZip m = mt_zip_entree("td.zip", interne.donnees, interne.taille);
    m.usize = (int64_t)ZIP_MEMBRE_MAX + 1;
    VERIFIER_ZIP(&m, 1, NULL, SM_ERR_LIMITE, "zip_trop_gros", GRAV_HAUTE);

    /* Même chose pour un projet VBA renommé (conteneur OLE2) dans un docm. */
    Chaine ole;
    chaine_init(&ole);
    const char *vba[] = { "VBA", "_VBA_PROJECT", "dir" };
    const int types_vba[] = { 1, 2, 2 };
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(vba, types_vba, 3, &ole), 0);
    chaine_ajouter(&ole, alea, grand);
    m = mt_zip_entree("word/donnees.bin", ole.donnees, ole.taille);
    m.usize = (int64_t)ZIP_MEMBRE_MAX + 1;
    VERIFIER_ZIP(&m, 1, NULL, SM_ERR_LIMITE, "zip_trop_gros", GRAV_HAUTE);
    chaine_liberer(&ole);

    /* Le budget restant suffit pour l'aperçu, pas pour l'archive imbriquée entière. */
    m = mt_zip_entree("td.zip", interne.donnees, interne.taille);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&m, 1, NULL, &c), 0);
    BudgetZip b;
    zip_budget_init(&b);
    b.octets = ZIP_APERCU + 100;
    VERIFIER_EGAL_ENTIER(inspecter_budget(&c, 1, &b, &info, &l), SM_ERR_LIMITE);
    VERIFIER(alerte(&l, "zip_trop_gros") != NULL);
    alertes_liberer(&l);
    /* Avec le budget entier, facture.exe est vu. */
    zip_budget_init(&b);
    VERIFIER_EGAL_ENTIER(inspecter_budget(&c, 1, &b, &info, &l), SM_ERR_LIMITE);
    VERIFIER(alerte(&l, "extension_executable") != NULL);
    alertes_liberer(&l);

    /* Le budget n'est entamé que par l'aperçu des membres ordinaires (le type se lit au début) : les
     * images d'un rapport ne l'épuisent pas. */
    MtEntreeZip images[2] = { mt_zip_entree("media/image1.png", alea, grand),
                              mt_zip_entree("media/image2.png", alea + 1, grand - 1) };
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(images, 2, NULL, &c), 0);
    zip_budget_init(&b);
    VERIFIER_EGAL_ENTIER(inspecter_budget(&c, 1, &b, &info, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(ZIP_BUDGET_OCTETS - b.octets, 2 * ZIP_APERCU);
    VERIFIER(ZIP_APERCU <= 8 * 1024);
    alertes_liberer(&l);

    /* [Content_Types].xml plus grand que l'aperçu : lu en entier, la macro déclarée à la fin est
     * vue. */
    Chaine types;
    chaine_init(&types);
    chaine_ajouter_texte(&types, "<?xml version=\"1.0\"?><Types>");
    for (int k = 0; k < 200; k++)
        chaine_printf(&types, "<Override PartName=\"/word/media/image%d.png\" "
                      "ContentType=\"image/png\"/>", k);
    chaine_ajouter_texte(&types, "<Default Extension=\"bin\" "
                         "ContentType=\"application/vnd.ms-office.vbaProject\"/></Types>");
    VERIFIER(types.taille > ZIP_APERCU);
    VERIFIER_EGAL_ENTIER(fabriquer_docx(types.donnees, NULL, NULL, &c), 0);
    VERIFIER_EGAL_ENTIER(inspecter(&c, &info, &l), SM_ERR_LIMITE);
    VERIFIER(alerte(&l, "macro_office") != NULL);
    alertes_liberer(&l);
    chaine_liberer(&types);

    free(alea);
    chaine_liberer(&interne);
    chaine_liberer(&c);
}

static void test_pieces_zip_robustesse(void)
{
    /* Archive riche (imbrication, descripteur, dossier, commentaire), puis chacun de ses préfixes et
     * des milliers de mutations d'un octet : aucun plantage, aucune lecture hors du tampon. */
    Chaine interne, c;
    chaine_init(&interne);
    chaine_init(&c);
    MtEntreeZip i1 = mt_zip_entree("a.txt", TEXTE, LG_TEXTE);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&i1, 1, NULL, &interne), 0);
    MtEntreeZip e[4] = { mt_zip_entree("[Content_Types].xml", TYPES_DOCX, sizeof TYPES_DOCX - 1),
                         mt_zip_entree("interne.zip", interne.donnees, interne.taille),
                         mt_zip_entree("b.txt", TEXTE, LG_TEXTE),
                         mt_zip_entree("c/", "", 0) };
    e[2].drapeaux = 8;
    e[3].methode = 0;
    MtOptionsZip o = mt_zip_options();
    o.commentaire = (const unsigned char *)"commentaire";
    o.taille_commentaire = 11;
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(e, 4, &o, &c), 0);

    ListeAlertes l;
    alertes_init(&l);
    InfoZip info;
    VERIFIER_EGAL_ENTIER(inspecter(&c, &info, &l), SM_OK);
    alertes_liberer(&l);

    Chaine p;
    chaine_init(&p);
    int prefixes_rejetes = 1;
    for (size_t n = 0; n < c.taille; n++) {
        chaine_vider(&p);
        chaine_ajouter(&p, c.donnees, n);
        if (inspecter(&p, &info, &l) == SM_OK)
            prefixes_rejetes = 0;
        alertes_liberer(&l);
    }
    VERIFIER(prefixes_rejetes);

    int codes_connus = 1;
    static const unsigned char mutations[3] = { 0x00, 0xFF, 0x80 };
    for (size_t i = 0; i < c.taille; i++)
        for (size_t k = 0; k < 3; k++) {
            chaine_vider(&p);
            chaine_ajouter(&p, c.donnees, c.taille);
            p.donnees[i] = (char)(mutations[k] ^ (k == 2 ? (unsigned char)p.donnees[i] : 0));
            int r = inspecter(&p, &info, &l);
            codes_connus &= r == SM_OK || r == SM_ERR_FORMAT || r == SM_ERR_LIMITE;
            alertes_liberer(&l);
        }

    /* Comme tests/test_robustesse.c : SUPMAIL_STRESS mutations aléatoires de 1 à 4 octets (2000
     * par défaut, graine fixe), pour ASan et Valgrind. */
    const char *env = getenv("SUPMAIL_STRESS");
    long nb_mutations = env != NULL ? strtol(env, NULL, 10) : 2000;
    uint32_t graine = 2026;
    for (long m = 0; m < nb_mutations; m++) {
        chaine_vider(&p);
        chaine_ajouter(&p, c.donnees, c.taille);
        graine = graine * 1103515245u + 12345u;
        unsigned nb_octets = 1 + (graine >> 8) % 4;
        for (unsigned k = 0; k < nb_octets; k++) {
            graine = graine * 1103515245u + 12345u;
            size_t pos = (graine >> 8) % c.taille;
            graine = graine * 1103515245u + 12345u;
            p.donnees[pos] = (char)(graine >> 16);
        }
        int r = inspecter(&p, &info, &l);
        codes_connus &= r == SM_OK || r == SM_ERR_FORMAT || r == SM_ERR_LIMITE;
        alertes_liberer(&l);
    }
    VERIFIER(codes_connus);
    chaine_liberer(&p);
    chaine_liberer(&interne);
    chaine_liberer(&c);
}

/* ---------- analyse d'une pièce (pieces_analyser) ---------- */

static const unsigned char PDF[] = "%PDF-1.7\n1 0 obj\n<< /Type /Catalog >>\nendobj\n%%EOF\n";
static const unsigned char PNG[] = "\x89PNG\r\n\x1A\n\0\0\0\rIHDR\0\0\0\x01\0\0\0\x01\x08\x02\0\0\0";
static const unsigned char MZ[] = "MZ\x90\0\x03\0\0\0\x04\0\0\0\xFF\xFF\0\0\xB8\0\0\0";

/* Analyse une copie exacte de d[0..n) ; vérifie que le nom n'apparaît ni dans la raison ni dans
 * les détails des alertes ajoutées. */
#define ANALYSER(nom, d, n, l) analyser((nom), (d), (n), (l), __LINE__)

static VerdictPiece analyser(const char *nom, const void *d, size_t n, ListeAlertes *l, int ligne)
{
    VerdictPiece v;
    memset(&v, 0, sizeof v);
    unsigned char *copie = malloc(n ? n : 1);
    if (copie == NULL)
        return v;
    if (n > 0)
        memcpy(copie, d, n);
    size_t avant = l->nb;
    int r = pieces_analyser(nom, copie, n, &v, l);
    mt_egal_entier(r, SM_OK, "pieces_analyser", "SM_OK", __FILE__, ligne);
    free(copie);
    if (nom != NULL && strlen(nom) >= 4) {
        mt_verifier(strstr(v.raison, nom) == NULL, "nom absent de la raison", __FILE__, ligne);
        for (size_t i = avant; i < l->nb; i++) {
            mt_verifier(strstr(l->liste[i].detail, nom) == NULL, "nom absent du d\xC3\xA9tail",
                        __FILE__, ligne);
            mt_egal_texte(l->liste[i].couche, "pj", "couche", "\"pj\"", __FILE__, ligne);
        }
    }
    return v;
}

static void test_pieces_analyse_saines(void)
{
    ListeAlertes l;
    alertes_init(&l);
    VerdictPiece v = ANALYSER("cours.pdf", PDF, sizeof PDF - 1, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SAIN);
    VERIFIER_EGAL_TEXTE(v.type_reel, "pdf");
    VERIFIER_EGAL_TEXTE(v.raison, "");

    v = ANALYSER("photo.PNG", PNG, sizeof PNG - 1, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SAIN);
    VERIFIER_EGAL_TEXTE(v.type_reel, "png");
    /* Une image d'un autre format que son extension reste une image. */
    v = ANALYSER("photo.jpg", PNG, sizeof PNG - 1, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SAIN);
    /* Formats d'image récents (règle R3) : WebP, HEIC d'iPhone, AVIF, TIFF. */
    static const struct {
        const char *nom;
        const char *octets;
        size_t      lg;
    } IMAGES_RECENTES[] = {
        { "photo.jpg", "RIFF\x24\0\0\0WEBPVP8 \x18\0\0\0", 20 },
        { "IMG_0042.jpg", "\0\0\0\x18" "ftypheic\0\0\0\0mif1heic", 24 },
        { "IMG_0042.heic", "\0\0\0\x18" "ftypheic\0\0\0\0mif1heic", 24 },
        { "image.avif", "\0\0\0\x1C" "ftypavif\0\0\0\0avifmif1", 24 },
        { "scan.tif", "II*\0\x08\0\0\0\x0E\0", 10 },
        { "scan.png", "MM\0*\0\0\0\x08\0\x0E", 10 },
        { "image.webp", "RIFF\x24\0\0\0WEBPVP8 \x18\0\0\0", 20 },
    };
    for (size_t i = 0; i < sizeof IMAGES_RECENTES / sizeof IMAGES_RECENTES[0]; i++) {
        v = ANALYSER(IMAGES_RECENTES[i].nom, IMAGES_RECENTES[i].octets, IMAGES_RECENTES[i].lg, &l);
        VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SAIN);
    }
    /* PDF précédé d'une marque UTF-8 ou d'une fin de ligne : les lecteurs cherchent « %PDF- »
     * dans les 1 024 premiers octets. */
    static const char PDF_BOM[] = "\xEF\xBB\xBF%PDF-1.4\n1 0 obj\n<<>>\nendobj\n%%EOF\n";
    static const char PDF_CRLF[] = "\r\n%PDF-1.4\n%\xE2\xE3\xCF\xD3\n1 0 obj\n<<>>\nendobj\n";
    v = ANALYSER("attestation.pdf", PDF_BOM, sizeof PDF_BOM - 1, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SAIN);
    v = ANALYSER("attestation.pdf", PDF_CRLF, sizeof PDF_CRLF - 1, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SAIN);
    /* Sortie de programme avec des couleurs ANSI. */
    v = ANALYSER("sortie.txt", "make: \x1B[32mok\x1B[0m\n", 18, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SAIN);
    VERIFIER_EGAL_ENTIER(l.nb, 0);

    Chaine c;
    chaine_init(&c);
    VERIFIER_EGAL_ENTIER(fabriquer_docx(TYPES_DOCX, NULL, NULL, &c), 0);
    v = ANALYSER("rapport.docx", c.donnees, c.taille, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SAIN);
    VERIFIER_EGAL_TEXTE(v.type_reel, "zip");

    const char *propre[] = { "WordDocument", "1Table" };
    const int types[] = { 2, 2 };
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(propre, types, 2, &c), 0);
    v = ANALYSER("td.doc", c.donnees, c.taille, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SAIN);
    VERIFIER_EGAL_TEXTE(v.type_reel, "ole");
    chaine_liberer(&c);

    v = ANALYSER("notes.txt", TEXTE, LG_TEXTE, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SAIN);
    v = ANALYSER("invitation.ics", "BEGIN:VCALENDAR\r\nEND:VCALENDAR\r\n", 32, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SAIN);
    VERIFIER_EGAL_TEXTE(v.type_reel, "ics");
    v = ANALYSER("page.html", "<p>Bonjour</p>", 14, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SAIN);
    v = ANALYSER(NULL, PDF, sizeof PDF - 1, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SAIN);
    v = ANALYSER("sans_extension", PDF, sizeof PDF - 1, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SAIN);
    /* Fichier vide : rien à comparer. */
    v = ANALYSER("vide.pdf", "", 0, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SAIN);
    VERIFIER_EGAL_TEXTE(v.type_reel, "inconnu");
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    alertes_liberer(&l);
}

static void test_pieces_analyse_noms_pieges(void)
{
    ListeAlertes l;
    alertes_init(&l);
    VerdictPiece v = ANALYSER("devoir.pdf.exe", MZ, sizeof MZ - 1, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    VERIFIER_EGAL_TEXTE(v.type_reel, "exe");
    const AlerteSecu *a = alerte(&l, "double_extension");
    VERIFIER(a != NULL);
    if (a != NULL) {
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_HAUTE);
        VERIFIER_EGAL_TEXTE(v.raison, a->detail);
        VERIFIER(strstr(a->detail, ".pdf.exe") != NULL);
    }
    alertes_liberer(&l);

    /* « rapport<U+202E>fdp.exe » s'affiche « rapportexe.pdf ». */
    v = ANALYSER("rapport\xE2\x80\xAE" "fdp.exe", MZ, sizeof MZ - 1, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    VERIFIER(alerte(&l, "nom_bidi") != NULL);
    VERIFIER(alerte(&l, "extension_executable") != NULL);
    alertes_liberer(&l);

    /* Caractère de direction dans un nom de document : bloqué aussi. */
    v = ANALYSER("devoir\xE2\x80\xAE" "txt.pdf", PDF, sizeof PDF - 1, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    VERIFIER(alerte(&l, "nom_bidi") != NULL);
    alertes_liberer(&l);

    const char *executables[] = { "script.js", "macro.vbs", "lancer.bat", "ecran.scr", "a.exe",
                                  "installer.msi", "raccourci.lnk", "outil.ps1", "page.hta" };
    for (size_t i = 0; i < sizeof executables / sizeof executables[0]; i++) {
        v = ANALYSER(executables[i], TEXTE, LG_TEXTE, &l);
        VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
        VERIFIER(alerte(&l, "extension_executable") != NULL);
        alertes_liberer(&l);
    }
    alertes_liberer(&l);
}

static void test_pieces_analyse_contenu(void)
{
    ListeAlertes l;
    alertes_init(&l);
    /* Faux PDF : un exécutable sous l'extension .pdf. */
    VerdictPiece v = ANALYSER("cours.pdf", MZ, sizeof MZ - 1, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    VERIFIER_EGAL_TEXTE(v.type_reel, "exe");
    const AlerteSecu *a = alerte(&l, "contenu_executable");
    VERIFIER(a != NULL);
    if (a != NULL)
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_HAUTE);
    alertes_liberer(&l);

    /* Exécutable sans extension, ELF. */
    v = ANALYSER("programme", MZ, sizeof MZ - 1, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    VERIFIER(alerte(&l, "contenu_executable") != NULL);
    alertes_liberer(&l);
    v = ANALYSER("lisezmoi.txt", "\x7F" "ELF\x02\x01\x01\0", 8, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    alertes_liberer(&l);

    /* Extension et contenu qui ne correspondent pas. */
    v = ANALYSER("cours.pdf", PNG, sizeof PNG - 1, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    a = alerte(&l, "type_incoherent");
    VERIFIER(a != NULL);
    if (a != NULL) {
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_HAUTE);
        VERIFIER(strstr(a->detail, "pdf") != NULL && strstr(a->detail, "png") != NULL);
    }
    alertes_liberer(&l);
    unsigned char alea[256];
    remplir_alea(alea, sizeof alea, 5);
    /* Règle R3 : un contenu qui n'est que du texte ou un format inconnu n'est pas dangereux sous
     * une extension qui en attend un autre ; alerte moyenne, verdict suspect (à vérifier). Cette
     * attente était « bloque » avant la décision R3. */
    v = ANALYSER("photo.jpg", alea, sizeof alea, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SUSPECT);
    a = alerte(&l, "type_incoherent");
    VERIFIER(a != NULL);
    if (a != NULL)
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_MOYENNE);
    alertes_liberer(&l);
    static const char HTML_WORD[] = "<style>td{border:1px}</style><table><tr><td>12</td></tr>";
    v = ANALYSER("releve.doc", HTML_WORD, sizeof HTML_WORD - 1, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SUSPECT);
    alertes_liberer(&l);
    v = ANALYSER("cours.pdf", TEXTE, LG_TEXTE, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SUSPECT);
    alertes_liberer(&l);
    /* « %PDF- » au-delà des 1 024 premiers octets : les lecteurs ne le trouvent pas. */
    char loin[1100 + sizeof PDF];
    memset(loin, ' ', 1100);
    memcpy(loin + 1100, PDF, sizeof PDF);
    v = ANALYSER("cours.pdf", loin, sizeof loin - 1, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SUSPECT);
    alertes_liberer(&l);
    /* Contenu d'un type reconnu (et dangereux sous ce nom) : toujours bloqué. */
    v = ANALYSER("rapport.docx", PDF, sizeof PDF - 1, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    alertes_liberer(&l);
    v = ANALYSER("notes.txt", PDF, sizeof PDF - 1, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    alertes_liberer(&l);
    v = ANALYSER("cours.pdf", "<html><body>x</body></html>", 27, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    alertes_liberer(&l);
    /* Une archive tar sous .pdf : contenu non reconnu (moyenne) et archive non inspectable ; le
     * verdict dit ce qui manque, non inspectable. */
    unsigned char tar[512] = { 'a', '.', 't', 'x', 't' };
    memcpy(tar + 257, "ustar\0" "00", 8);
    v = ANALYSER("cours.pdf", tar, sizeof tar, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_NON_INSPECTABLE);
    VERIFIER(alerte(&l, "type_incoherent") != NULL);
    VERIFIER(alerte(&l, "non_inspectable") != NULL);
    alertes_liberer(&l);

    /* TP web zippé (règle R1) : script dans un dossier d'un projet de plus de 3 entrées, lu en
     * entier ; à vérifier, mais pas « non inspectable ». */
    MtEntreeZip projet[4] = { mt_zip_entree("tp/index.html", "<p>TP</p>", 9),
                              mt_zip_entree("tp/style.css", "p{}", 3),
                              mt_zip_entree("tp/js/script.js", "alert(1);", 9),
                              mt_zip_entree("tp/README.txt", TEXTE, LG_TEXTE) };
    Chaine zip;
    chaine_init(&zip);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(projet, 4, NULL, &zip), 0);
    v = ANALYSER("tp_web.zip", zip.donnees, zip.taille, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SUSPECT);
    a = alerte(&l, "extension_executable");
    VERIFIER(a != NULL);
    if (a != NULL)
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_MOYENNE);
    alertes_liberer(&l);
    chaine_liberer(&zip);
}

/* Objet Package (flux « \x01Ole10Native ») : un double clic sur son icône dans Word extrait le
 * fichier incorporé et l'ouvre avec son programme. */
static void test_pieces_ole_paquet(void)
{
    Chaine p, ole, docx;
    chaine_init(&p);
    chaine_init(&ole);
    chaine_init(&docx);
    ListeAlertes l;
    alertes_init(&l);
    static const struct {
        const char *nom, *chemin;
        const char *donnees;
        size_t      lg;
        const char *unicode;
        int         executable;
    } CAS[] = {
        { "notes.txt", "C:\\TP\\notes.txt", "Compte rendu", 12, NULL, 0 },
        { "facture.pdf", "C:\\x\\facture.exe", "%PDF-1.4", 8, NULL, 1 },
        { "rapport.pdf", "C:\\x\\rapport.pdf", "MZ\x90\0\x03\0\0\0", 8, NULL, 1 },
        { "lancer.bat", "C:\\x\\lancer.bat", "@echo off", 9, NULL, 1 },
        { "notes.txt", "C:\\TP\\notes.txt", "Compte rendu", 12, "C:\\x\\notes.js", 1 },
        { "rapport\xE2\x80\xAE" "fdp.exe", "rapport.txt", "texte", 5, NULL, 1 },
    };
    for (size_t i = 0; i < sizeof CAS / sizeof CAS[0]; i++) {
        paquet(&p, CAS[i].nom, CAS[i].chemin, CAS[i].donnees, CAS[i].lg, CAS[i].unicode);
        VERIFIER_EGAL_ENTIER(ole_un_flux("\x01Ole10Native", &p, 0, &ole), 0);
        InfoOle io = examiner_ole(&ole);
        VERIFIER(io.paquet);
        VERIFIER_EGAL_ENTIER(io.paquet_executable, CAS[i].executable);
        VERIFIER(!io.illisible);

        /* Document Word 97-2003, puis objet incorporé dans un docx. */
        VerdictPiece v = ANALYSER("rapport.doc", ole.donnees, ole.taille, &l);
        VERIFIER_EGAL_ENTIER(v.verdict, CAS[i].executable ? VERDICT_BLOQUE : VERDICT_SUSPECT);
        VERIFIER(alerte(&l, CAS[i].executable ? "contenu_executable" : "objet_incorpore") != NULL);
        alertes_liberer(&l);
        VERIFIER_EGAL_ENTIER(fabriquer_docx(TYPES_DOCX, "word/embeddings/oleObject1.bin", &ole,
                                            &docx), 0);
        v = ANALYSER("rapport.docx", docx.donnees, docx.taille, &l);
        VERIFIER_EGAL_ENTIER(v.verdict, CAS[i].executable ? VERDICT_BLOQUE : VERDICT_SUSPECT);
        const AlerteSecu *a = alerte(&l, CAS[i].executable ? "contenu_executable"
                                                             : "objet_incorpore");
        VERIFIER(a != NULL);
        if (a != NULL)
            VERIFIER_EGAL_ENTIER(a->gravite, CAS[i].executable ? GRAV_HAUTE : GRAV_MOYENNE);
        alertes_liberer(&l);
    }

    /* Flux tronqué à chaque longueur : aucune lecture hors du flux, objet toujours signalé. */
    paquet(&p, "facture.pdf", "C:\\x\\facture.pdf", "MZ\x90\0", 4, "C:\\x\\facture.pdf");
    Chaine t;
    chaine_init(&t);
    for (size_t k = 0; k <= p.taille; k++) {
        chaine_vider(&t);
        chaine_ajouter(&t, p.donnees, k);
        VERIFIER_EGAL_ENTIER(ole_un_flux("\x01Ole10Native", &t, 0, &ole), 0);
        InfoOle io = examiner_ole(&ole);
        VERIFIER(io.paquet || io.illisible);
    }
    chaine_liberer(&t);
    chaine_liberer(&p);
    chaine_liberer(&ole);
    chaine_liberer(&docx);
}

static void test_pieces_analyse_macros(void)
{
    ListeAlertes l;
    alertes_init(&l);
    Chaine ole, docx;
    chaine_init(&ole);
    chaine_init(&docx);

    /* Document Word avec macro (§13) : docm et doc. */
    const char *vba[] = { "VBA", "_VBA_PROJECT", "dir" };
    const int types_vba[] = { 1, 2, 2 };
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(vba, types_vba, 3, &ole), 0);
    VERIFIER_EGAL_ENTIER(fabriquer_docx(TYPES_DOCX, "word/vbaProject.bin", &ole, &docx), 0);
    VerdictPiece v = ANALYSER("cours.docx", docx.donnees, docx.taille, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    VERIFIER(alerte(&l, "macro_office") != NULL);
    alertes_liberer(&l);

    const char *doc[] = { "WordDocument", "Macros", "VBA", "_VBA_PROJECT" };
    const int types_doc[] = { 2, 1, 1, 2 };
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(doc, types_doc, 4, &ole), 0);
    v = ANALYSER("td.doc", ole.donnees, ole.taille, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    VERIFIER_EGAL_TEXTE(v.type_reel, "ole");
    const AlerteSecu *a = alerte(&l, "macro_office");
    VERIFIER(a != NULL);
    if (a != NULL)
        VERIFIER_EGAL_ENTIER(a->gravite, GRAV_HAUTE);
    alertes_liberer(&l);

    /* Classeur avec feuille de macros Excel 4.0, présentation 97-2003 avec projet VBA : pièces
     * jointes et membres d'archive. */
    Chaine s, zip;
    chaine_init(&s);
    chaine_init(&zip);
    classeur(&s, 9000, 1, 0, 0);
    VERIFIER_EGAL_ENTIER(ole_un_flux("Workbook", &s, 1, &ole), 0);
    v = ANALYSER("facture.xls", ole.donnees, ole.taille, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    VERIFIER(alerte(&l, "macro_office") != NULL);
    alertes_liberer(&l);
    MtEntreeZip m = mt_zip_entree("td/facture.xls", ole.donnees, ole.taille);
    VERIFIER_ZIP(&m, 1, NULL, SM_ERR_LIMITE, "macro_office", GRAV_HAUTE);
    presentation(&s, 100, 1);
    VERIFIER_EGAL_ENTIER(ole_un_flux("PowerPoint Document", &s, 0, &ole), 0);
    v = ANALYSER("cours.pps", ole.donnees, ole.taille, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    VERIFIER(alerte(&l, "macro_office") != NULL);
    alertes_liberer(&l);

    /* Classeur chiffré ou illisible : non inspectable. */
    classeur(&s, 9000, 0, 0, 1);
    VERIFIER_EGAL_ENTIER(ole_un_flux("Workbook", &s, 0, &ole), 0);
    v = ANALYSER("notes.xls", ole.donnees, ole.taille, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_NON_INSPECTABLE);
    alertes_liberer(&l);
    classeur(&s, 9000, 1, 0, 0);
    VERIFIER_EGAL_ENTIER(ole_un_flux("Workbook", &s, 0, &ole), 0);
    memcpy(ole.donnees + 512 + 512 + 128 + 120, "\xFF\xFF\xFF\x7F", 4);
    v = ANALYSER("notes.xls", ole.donnees, ole.taille, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_NON_INSPECTABLE);
    VERIFIER(alerte(&l, "non_inspectable") != NULL);
    alertes_liberer(&l);
    m = mt_zip_entree("td/notes.xls", ole.donnees, ole.taille);
    VERIFIER_ZIP(&m, 1, NULL, SM_OK, "non_inspectable", GRAV_MOYENNE);
    chaine_liberer(&s);
    chaine_liberer(&zip);

    chaine_liberer(&ole);
    chaine_liberer(&docx);
}

static void test_pieces_analyse_bombe(void)
{
    static unsigned char brut[1000];
    memset(brut, 'x', sizeof brut);
    MtEntreeZip e = mt_zip_entree("donnees.bin", brut, sizeof brut);
    e.brut = 1;
    e.usize = 1200000;
    Chaine c;
    chaine_init(&c);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&e, 1, NULL, &c), 0);
    ListeAlertes l;
    alertes_init(&l);
    VerdictPiece v = ANALYSER("cours.zip", c.donnees, c.taille, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    VERIFIER_EGAL_TEXTE(v.type_reel, "zip");
    VERIFIER_EGAL_TEXTE(v.raison, "archive ZIP 1 200 pour 1");
    alertes_liberer(&l);

    /* Archive mal formée : bloquée aussi (on échoue fermé). */
    v = ANALYSER("cours.zip", c.donnees, c.taille - 1, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    VERIFIER(alerte(&l, "zip_malforme") != NULL);
    alertes_liberer(&l);
    chaine_liberer(&c);
}

/* zip contenant facture.exe, précédé de prefixe[0..lg) avec ses décalages ajustés. */
static int zip_prefixe(const void *prefixe, size_t lg, Chaine *c)
{
    MtEntreeZip f = mt_zip_entree("facture.exe", MZ_COURT, sizeof MZ_COURT - 1);
    if (mt_zip_fabriquer(&f, 1, NULL, c) != 0)
        return -1;
    return mt_zip_prefixer(c, prefixe, lg);
}

static void test_pieces_zip_archive_prefixee(void)
{
    /* Un ZIP précédé d'autres données, décalages ajustés (« zip -A ») : 7-Zip, WinRAR et
     * l'Explorateur le trouvent par sa fin et l'ouvrent, alors que ses magic bytes ne disent pas
     * « zip ». */
    static const char BONJOUR[] = "Bonjour tout le monde\n";
    Chaine interne, c;
    chaine_init(&interne);
    chaine_init(&c);
    ListeAlertes l;
    alertes_init(&l);
    InfoZip info;
    VERIFIER_EGAL_ENTIER(zip_prefixe(BONJOUR, sizeof BONJOUR - 1, &interne), 0);
    VERIFIER_EGAL_TEXTE(magic_type_reel((const unsigned char *)interne.donnees, interne.taille),
                        "inconnu");
    MtEntreeZip m = mt_zip_entree("td.zip", interne.donnees, interne.taille);
    VERIFIER_ZIP(&m, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);
    /* Sous un autre nom aussi, quand le membre est lu en entier. */
    m.nom = "notes.txt";
    VERIFIER_ZIP(&m, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);

    /* Préfixe plus long que l'aperçu : un nom d'archive ou de document OOXML fait lire le membre
     * en entier. */
    char prefixe[ZIP_APERCU + 1000];
    for (size_t i = 0; i < sizeof prefixe; i++)
        prefixe[i] = TEXTE[i % LG_TEXTE];
    VERIFIER_EGAL_ENTIER(zip_prefixe(prefixe, sizeof prefixe, &interne), 0);
    VERIFIER_EGAL_TEXTE(magic_type_reel((const unsigned char *)interne.donnees, interne.taille),
                        "texte");
    m = mt_zip_entree("td.zip", interne.donnees, interne.taille);
    VERIFIER_ZIP(&m, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);
    m.nom = "cours/rapport.docx";
    VERIFIER_ZIP(&m, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);

    /* Marque de segmentation PK\x07\x08 en tête : refusée explicitement. */
    VERIFIER_EGAL_ENTIER(zip_prefixe("PK\x07\x08", 4, &interne), 0);
    m = mt_zip_entree("td.zip", interne.donnees, interne.taille);
    VERIFIER_ZIP(&m, 1, NULL, SM_ERR_FORMAT, "zip_malforme", GRAV_HAUTE);

    /* PK\x03\x04 au début, mais le premier en-tête du répertoire central est plus loin : l'en-tête
     * de l'octet 0 n'est vu que des extracteurs en flux. */
    static const unsigned char cache[30] = { 'P', 'K', 3, 4, 20 };
    MtEntreeZip a = mt_zip_entree("a.txt", TEXTE, LG_TEXTE);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&a, 1, NULL, &c), 0);
    VERIFIER_EGAL_ENTIER(mt_zip_prefixer(&c, cache, sizeof cache), 0);
    VERIFIER_EGAL_TEXTE(magic_type_reel((const unsigned char *)c.donnees, c.taille), "zip");
    VERIFIER_EGAL_ENTIER(inspecter(&c, &info, &l), SM_ERR_FORMAT);
    VERIFIER(alerte(&l, "zip_malforme") != NULL);
    alertes_liberer(&l);
    /* Archive vide précédée de données. */
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(NULL, 0, NULL, &c), 0);
    VERIFIER_EGAL_ENTIER(mt_zip_prefixer(&c, cache, sizeof cache), 0);
    VERIFIER_EGAL_ENTIER(inspecter(&c, &info, &l), SM_ERR_FORMAT);
    VERIFIER(alerte(&l, "zip_malforme") != NULL);
    alertes_liberer(&l);

    /* Nom d'archive sans archive : extension et contenu incohérents, comme pour une pièce ; du
     * texte n'est pas dangereux (règle R3 : moyenne), un PDF sous .docx l'est davantage. */
    m = mt_zip_entree("td.zip", TEXTE, LG_TEXTE);
    VERIFIER_ZIP(&m, 1, NULL, SM_OK, "type_incoherent", GRAV_MOYENNE);
    static const char PDF_COURT[] = "%PDF-1.7\n%%EOF\n";
    m = mt_zip_entree("rapport.docx", PDF_COURT, sizeof PDF_COURT - 1);
    VERIFIER_ZIP(&m, 1, NULL, SM_ERR_LIMITE, "type_incoherent", GRAV_HAUTE);

    /* Pièces jointes. */
    VERIFIER_EGAL_ENTIER(zip_prefixe(BONJOUR, sizeof BONJOUR - 1, &interne), 0);
    VerdictPiece v = ANALYSER("td.zip", interne.donnees, interne.taille, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    VERIFIER(alerte(&l, "zip_malforme") != NULL);
    alertes_liberer(&l);
    v = ANALYSER("notes.txt", interne.donnees, interne.taille, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    VERIFIER(alerte(&l, "zip_malforme") != NULL);
    alertes_liberer(&l);
    VERIFIER_EGAL_ENTIER(zip_prefixe("PK\x07\x08", 4, &interne), 0);
    v = ANALYSER("td.zip", interne.donnees, interne.taille, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    VERIFIER(alerte(&l, "zip_malforme") != NULL);
    alertes_liberer(&l);

    chaine_liberer(&interne);
    chaine_liberer(&c);
}

static void test_pieces_analyse_non_inspectables(void)
{
    ListeAlertes l;
    alertes_init(&l);
    struct { const char *nom; const char *contenu; size_t n; const char *type; } cas[] = {
        { "cours.rar", "Rar!\x1A\x07\x01\0\x33\x92", 10, "rar" },
        { "cours.7z", "7z\xBC\xAF\x27\x1C\0\x04", 8, "7z" },
        { "cours.gz", "\x1F\x8B\x08\0\0\0\0\0", 8, "gz" },
        { "cours.cab", "MSCF\0\0\0\0\x10\0\0\0", 12, "cab" },
        { "winmail.dat", "\x78\x9F\x3E\x22\x01\0\x01\x90\x08", 9, "inconnu" },
        { "disque.img", "\0\0\0\0\0\0\0\0", 8, "inconnu" },
        { "archive.tar.xz", "\xFD" "7zXZ\0\0\x04\xE6", 8, "inconnu" },
    };
    for (size_t i = 0; i < sizeof cas / sizeof cas[0]; i++) {
        VerdictPiece v = ANALYSER(cas[i].nom, cas[i].contenu, cas[i].n, &l);
        VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_NON_INSPECTABLE);
        VERIFIER_EGAL_TEXTE(v.type_reel, cas[i].type);
        const AlerteSecu *a = alerte(&l, "non_inspectable");
        VERIFIER(a != NULL);
        if (a != NULL)
            VERIFIER_EGAL_ENTIER(a->gravite, GRAV_MOYENNE);
        VERIFIER(v.raison[0] != '\0');
        alertes_liberer(&l);
    }

    /* Image ISO. */
    size_t n = 0x8000 + 2048;
    unsigned char *iso = calloc(1, n);
    VERIFIER(iso != NULL);
    if (iso != NULL) {
        memcpy(iso + 0x8001, "CD001", 5);
        VerdictPiece v = ANALYSER("logiciel.iso", iso, n, &l);
        VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_NON_INSPECTABLE);
        alertes_liberer(&l);
        free(iso);
    }

    /* Archive tar (ustar). */
    unsigned char tar[1024];
    memset(tar, 0, sizeof tar);
    memcpy(tar, "devoir.txt", 10);
    memcpy(tar + 257, "ustar\0" "00", 8);
    VerdictPiece v = ANALYSER("rendu.tar", tar, sizeof tar, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_NON_INSPECTABLE);
    alertes_liberer(&l);

    /* docx protégé par mot de passe (conteneur OLE2 avec EncryptedPackage). */
    Chaine c;
    chaine_init(&c);
    const char *chiffre[] = { "EncryptionInfo", "EncryptedPackage" };
    const int types[] = { 2, 2 };
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(chiffre, types, 2, &c), 0);
    v = ANALYSER("note.docx", c.donnees, c.taille, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_NON_INSPECTABLE);
    VERIFIER(alerte(&l, "type_incoherent") == NULL);
    alertes_liberer(&l);

    /* Élément Outlook avec pièces jointes. */
    const char *msg[] = { "__substg1.0_0037001F", "__attach_version1.0_#00000000" };
    const int types_msg[] = { 2, 1 };
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(msg, types_msg, 2, &c), 0);
    v = ANALYSER("transfert.msg", c.donnees, c.taille, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_NON_INSPECTABLE);
    alertes_liberer(&l);

    /* ZIP dont une entrée est chiffrée. */
    unsigned char alea[64];
    remplir_alea(alea, sizeof alea, 9);
    MtEntreeZip e = mt_zip_entree("sujet.pdf", alea, sizeof alea);
    e.brut = 1;
    e.drapeaux = 1;
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&e, 1, NULL, &c), 0);
    v = ANALYSER("sujet.zip", c.donnees, c.taille, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_NON_INSPECTABLE);
    VERIFIER(alerte(&l, "zip_chiffre") != NULL);
    alertes_liberer(&l);

    /* Non inspectable, mais un nom exécutable reste bloqué. */
    v = ANALYSER("setup.exe", "Rar!\x1A\x07\x01\0", 8, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    alertes_liberer(&l);

    /* ZIP propre sous un nom d'image disque : Windows le monterait, son contenu lu comme ZIP ne
     * dit rien de ce que verrait le lecteur d'images. (.iso attend en plus un contenu ISO : un ZIP
     * y est incohérent, donc bloqué.) */
    MtEntreeZip a = mt_zip_entree("a.txt", TEXTE, LG_TEXTE);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&a, 1, NULL, &c), 0);
    static const char *const images[] = { "facture.img", "facture.iso", "facture.vhd",
                                          "facture.vhdx" };
    for (size_t i = 0; i < sizeof images / sizeof images[0]; i++) {
        v = ANALYSER(images[i], c.donnees, c.taille, &l);
        VERIFIER_EGAL_ENTIER(v.verdict, i == 1 ? VERDICT_BLOQUE : VERDICT_NON_INSPECTABLE);
        VERIFIER(alerte(&l, "non_inspectable") != NULL);
        alertes_liberer(&l);
    }

    /* Polyglotte ZIP et ISO 9660 : descripteur de volume à l'octet 0x8000 d'un ZIP propre. */
    size_t taille_iso = 0x8000 + 2048;
    unsigned char *poly = calloc(1, taille_iso);
    VERIFIER(poly != NULL);
    if (poly != NULL) {
        MtEntreeZip b = mt_zip_entree("donnees.bin", poly, taille_iso);
        b.methode = 0;
        size_t debut = 30 + strlen("donnees.bin");   /* les données suivent l'en-tête local */
        poly[0x8000 - debut] = 1;
        memcpy(poly + 0x8001 - debut, "CD001", 5);
        VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&b, 1, NULL, &c), 0);
        v = ANALYSER("cours.zip", c.donnees, c.taille, &l);
        VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_NON_INSPECTABLE);
        VERIFIER(alerte(&l, "non_inspectable") != NULL);
        alertes_liberer(&l);
        free(poly);
    }

    /* VHD fixe sous un autre nom : reconnu à son pied « conectix ». */
    unsigned char vhd[4096];
    remplir_alea(vhd, sizeof vhd, 23);
    memcpy(vhd + sizeof vhd - 512, "conectix", 8);
    v = ANALYSER("sauvegarde.bin", vhd, sizeof vhd, &l);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_NON_INSPECTABLE);
    VERIFIER(alerte(&l, "non_inspectable") != NULL);
    alertes_liberer(&l);
    chaine_liberer(&c);
}

static void test_pieces_analyse_budget_et_arguments(void)
{
    Chaine c;
    chaine_init(&c);
    MtEntreeZip e = mt_zip_entree("a.txt", TEXTE, LG_TEXTE);
    VERIFIER_EGAL_ENTIER(mt_zip_fabriquer(&e, 1, NULL, &c), 0);
    ListeAlertes l;
    alertes_init(&l);
    VerdictPiece v;

    /* Budget partagé par les pièces d'un e-mail. */
    BudgetZip b;
    zip_budget_init(&b);
    VERIFIER_EGAL_ENTIER(pieces_analyser_budget("a.zip", (const unsigned char *)c.donnees, c.taille,
                                                &b, &v, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SAIN);
    VERIFIER_EGAL_ENTIER(b.octets, ZIP_BUDGET_OCTETS - LG_TEXTE);
    /* Budget épuisé : l'archive n'est pas lue, elle est bloquée (règle R2). */
    b.octets = 10;
    VERIFIER_EGAL_ENTIER(pieces_analyser_budget("b.zip", (const unsigned char *)c.donnees, c.taille,
                                                &b, &v, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_BLOQUE);
    VERIFIER(alerte(&l, "zip_trop_gros") != NULL);
    alertes_liberer(&l);

    VERIFIER_EGAL_ENTIER(pieces_analyser("a.zip", (const unsigned char *)c.donnees, c.taille, NULL,
                                         &l), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(pieces_analyser("a.zip", (const unsigned char *)c.donnees, c.taille, &v,
                                         NULL), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(pieces_analyser("a.zip", NULL, 10, &v, &l), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(pieces_analyser_budget("a.zip", (const unsigned char *)c.donnees, c.taille,
                                                NULL, &v, &l), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(pieces_analyser("vide.txt", NULL, 0, &v, &l), SM_OK);
    VERIFIER_EGAL_ENTIER(v.verdict, VERDICT_SAIN);
    VERIFIER_EGAL_ENTIER(l.nb, 0);
    chaine_liberer(&c);

    VERIFIER_EGAL_TEXTE(verdict_texte(VERDICT_SAIN), "sain");
    VERIFIER_EGAL_TEXTE(verdict_texte(VERDICT_SUSPECT), "suspect");
    VERIFIER_EGAL_TEXTE(verdict_texte(VERDICT_BLOQUE), "bloque");
    VERIFIER_EGAL_TEXTE(verdict_texte(VERDICT_NON_INSPECTABLE), "non_inspectable");
    /* Pièce que la macro n'a pas exportée (X-SupMail-PJ-Ignoree) : SupMail ne l'a jamais vue. */
    VERIFIER_EGAL_TEXTE(verdict_texte(VERDICT_NON_ANALYSE), "non_analyse");
}

static void test_pieces_analyse_robustesse(void)
{
    /* Chaque préfixe d'un docx et d'un conteneur OLE2, sous plusieurs noms : aucun plantage, et
     * jamais « sain » pour un docx tronqué. */
    Chaine docx, ole;
    chaine_init(&docx);
    chaine_init(&ole);
    VERIFIER_EGAL_ENTIER(fabriquer_docx(TYPES_DOCX, NULL, NULL, &docx), 0);
    const char *vba[] = { "WordDocument", "VBA", "_VBA_PROJECT" };
    const int types[] = { 2, 1, 2 };
    VERIFIER_EGAL_ENTIER(mt_ole_fabriquer(vba, types, 3, &ole), 0);
    ListeAlertes l;
    alertes_init(&l);
    VerdictPiece v;
    int docx_tronque_sain = 0;
    for (size_t n = 0; n < docx.taille; n++) {
        unsigned char *copie = malloc(n ? n : 1);
        memcpy(copie, docx.donnees, n);
        pieces_analyser("rapport.docx", copie, n, &v, &l);
        if (n > 0 && v.verdict == VERDICT_SAIN)
            docx_tronque_sain = 1;
        alertes_liberer(&l);
        free(copie);
    }
    VERIFIER(!docx_tronque_sain);
    for (size_t n = 0; n <= ole.taille; n++) {
        unsigned char *copie = malloc(n ? n : 1);
        memcpy(copie, ole.donnees, n);
        pieces_analyser("td.doc", copie, n, &v, &l);
        alertes_liberer(&l);
        free(copie);
    }
    chaine_liberer(&docx);
    chaine_liberer(&ole);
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
    LANCER(test_pieces_ole_message_outlook);
    LANCER(test_pieces_ole_flux);
    LANCER(test_pieces_archives_autres);
    LANCER(test_pieces_zip_propre);
    LANCER(test_pieces_zip_ratio);
    LANCER(test_pieces_zip_taille_totale);
    LANCER(test_pieces_zip_nb_fichiers);
    LANCER(test_pieces_zip_chevauchement);
    LANCER(test_pieces_zip_chemins);
    LANCER(test_pieces_zip_noms_membres);
    LANCER(test_pieces_zip_contenu_executable);
    LANCER(test_pieces_zip_executables_projet);
    LANCER(test_pieces_zip_imbrication);
    LANCER(test_pieces_zip_depassement);
    LANCER(test_pieces_zip_chiffre_et_methode);
    LANCER(test_pieces_zip_drapeaux_chiffrement);
    LANCER(test_pieces_zip_fin_repertoire);
    LANCER(test_pieces_zip_zip64);
    LANCER(test_pieces_zip_entetes_incoherents);
    LANCER(test_pieces_zip_nom_unicode);
    LANCER(test_pieces_zip_ooxml_macros);
    LANCER(test_pieces_zip_ooxml_niveau);
    LANCER(test_pieces_zip_alertes_par_piece);
    LANCER(test_pieces_zip_non_inspectable);
    LANCER(test_pieces_zip_budget);
    LANCER(test_pieces_zip_seuils_reglables);
    LANCER(test_pieces_zip_limites_propres);
    LANCER(test_pieces_zip_robustesse);
    LANCER(test_pieces_analyse_saines);
    LANCER(test_pieces_analyse_noms_pieges);
    LANCER(test_pieces_analyse_contenu);
    LANCER(test_pieces_ole_paquet);
    LANCER(test_pieces_analyse_macros);
    LANCER(test_pieces_analyse_bombe);
    LANCER(test_pieces_zip_archive_prefixee);
    LANCER(test_pieces_analyse_non_inspectables);
    LANCER(test_pieces_analyse_budget_et_arguments);
    LANCER(test_pieces_analyse_robustesse);
}
