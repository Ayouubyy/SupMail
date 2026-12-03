/*
 * pieces.h — pare-feu des pièces jointes (cahier des charges §7.2), couche "pj".
 *
 * Pour chaque pièce : type réel par les magic bytes (magic.h), comparé à l'extension du nom ;
 * nom piégé (extension exécutable, double extension, caractère de direction U+202E…) ;
 * contenu exécutable ; archives ZIP inspectées par leur répertoire central (zip.h) ; macros
 * Office (OOXML : vbaProject.bin ; OLE2 : répertoire _VBA_PROJECT / VBA / Macros, macros Excel
 * 4.0 et projet VBA de PowerPoint lus dans leurs flux) ; objet Package incorporé ; formats
 * qu'on ne sait pas ouvrir (entrée chiffrée, RAR, 7z, ISO, gz, CAB, Office protégé).
 *
 * Gravités (décisions de la phase 2 et des revues R1, R2, R3) : tout ce qui bloque est « haute »
 * (quarantaine) ; une pièce non inspectable, un exécutable rangé dans un projet zippé, un contenu
 * seulement textuel ou inconnu sous une extension qui en attend un autre sont « moyenne » (à
 * vérifier). Le détail des alertes et la raison ne
 * contiennent jamais le nom du fichier (donnée personnelle), seulement ses extensions.
 */
#ifndef SUPMAIL_PIECES_H
#define SUPMAIL_PIECES_H

#include <stddef.h>
#include <stdint.h>

#include "security/rapport.h"
#include "security/zip.h"

/* VERDICT_NON_ANALYSE : pièce que SupMail n'a jamais reçue (la macro ne l'a pas exportée, en-tête
 * X-SupMail-PJ-Ignoree) ; elle reste dans Outlook sans être passée par le pare-feu. pieces_analyser
 * ne le rend jamais (securite.h le pose). */
typedef enum {
    VERDICT_SAIN, VERDICT_SUSPECT, VERDICT_BLOQUE, VERDICT_NON_INSPECTABLE, VERDICT_NON_ANALYSE
} Verdict;

typedef struct {
    const char *type_reel;   /* chaîne statique de magic_type_reel() */
    Verdict     verdict;
    char        raison[160]; /* courte raison en français, "" si sain */
} VerdictPiece;

/* "sain", "suspect", "bloque", "non_inspectable" ou "non_analyse". */
const char *verdict_texte(Verdict v);

/*
 * Analyse une pièce : nom (UTF-8, peut être NULL) et ses n octets décodés. Remplit *v et ajoute
 * les alertes de la couche "pj". Verdict : une alerte haute → bloque ; sinon une partie non
 * inspectée (alerte non_inspectable ou zip_chiffre) → non_inspectable ; sinon une autre alerte
 * (moyenne : exécutable dans un projet zippé, contenu non reconnu sous l'extension, caractère de
 * contrôle dans un nom…) → suspect ; sinon sain. La raison est le détail de la première alerte
 * qui décide du verdict.
 * Renvoie SM_OK (archive rejetée comprise : c'est un verdict, pas une erreur), SM_ERR_ARGUMENT,
 * ou SM_ERR_MEMOIRE (alors *v vaut bloque : on échoue fermé).
 * Budget de décompression propre à cette pièce (zip_budget_init).
 */
int pieces_analyser(const char *nom, const unsigned char *d, size_t n, VerdictPiece *v,
                    ListeAlertes *alertes);

/* Comme pieces_analyser, avec le budget partagé par toutes les pièces d'un e-mail : l'appelant
 * l'initialise une fois (zip_budget_init) et le passe à chaque pièce. Budget épuisé : une archive
 * qu'il reste à lire est bloquée (zip_trop_gros, haute). */
int pieces_analyser_budget(const char *nom, const unsigned char *d, size_t n, BudgetZip *budget,
                           VerdictPiece *v, ListeAlertes *alertes);

/* ---- Aides partagées avec zip.c (noms des membres d'archive, conteneurs OLE2). ---- */

#define PIECES_EXT_MAX 24   /* taille des tampons d'extension, NUL compris */

typedef struct {
    char     ext[PIECES_EXT_MAX];        /* dernière extension, minuscules, "" si aucune */
    char     ext_avant[PIECES_EXT_MAX];  /* extension précédente ("pdf" dans devoir.pdf.exe) */
    int      executable;                 /* ext est exécutable ou script (.exe, .js, .scr…) */
    int      double_extension;           /* ext_avant de document suivie d'une ext exécutable */
    uint32_t bidi;                       /* premier caractère de direction trouvé (U+202E…), 0 sinon */
} ExamenNom;

/* Examine les n octets d'un nom (chemin accepté : seul le dernier composant compte). Comme
 * Windows, ignore les points et espaces de fin (« virus.exe. » est un .exe). */
void pieces_examiner_nom(const char *nom, size_t n, ExamenNom *ex);

/* Copie ext dans dst (taille >= PIECES_EXT_MAX) en ne gardant que [a-z0-9-] (les autres octets
 * deviennent '?') : sûr pour un détail d'alerte. */
void pieces_ext_sure(const char *ext, char *dst);

/* ext (minuscules, comme ExamenNom.ext) est-elle ouverte comme une archive ZIP : zip, jar, docx,
 * xlsx, pptx, odt, epub… ? */
int pieces_ext_zip(const char *ext);

/* ext est-elle celle d'un document Office Open XML : docx, xlsm, pptx, vsdx… ? */
int pieces_ext_ooxml(const char *ext);

/* Le type réel « type » (magic_type_reel) est-il attendu sous l'extension ext ? Une extension
 * sans attente connue accepte tout. */
int pieces_type_compatible(const char *ext, const char *type);

/* Archive ou image disque qu'on ne sait pas ouvrir : rar, 7z, gz, tar, iso, img, vhd… */
int pieces_ext_non_inspectable(const char *ext);

/* Image disque que Windows monte d'un double clic : iso, img, vhd, vhdx. Un ZIP sous ce nom reste
 * non inspectable (le système le lirait comme une image). */
int pieces_ext_image_disque(const char *ext);

typedef struct {
    int macro;        /* entrée _VBA_PROJECT, _VBA_PROJECT_CUR, VBA ou Macros ; feuille de macros
                         Excel 4.0 ou nom Auto_Open/Auto_Close d'un classeur ; projet VBA d'une
                         présentation PowerPoint 97-2003 */
    int chiffre;      /* Office protégé par mot de passe : entrée EncryptedPackage, EncryptionInfo ou
                         EncryptedSummary, classeur FILEPASS, présentation chiffrée */
    int pieces_msg;   /* élément Outlook (.msg) avec pièces jointes (stockage __attach_version1.0_#…) */
    int illisible;    /* flux à examiner (Workbook, Book, PowerPoint Document, Ole10Native)
                         impossible à lire, ou classeur qui ne commence pas par BOF */
    int paquet;       /* objet Package (flux \x01Ole10Native) : un fichier incorporé que le double
                         clic sur l'icône extrait et ouvre */
    int paquet_executable; /* ce fichier a un nom d'exécutable (nom affiché, chemin d'origine ou
                              temporaire, en ANSI ou en UTF-16) ou commence par MZ */
} InfoOle;

/* Parcourt le répertoire d'un conteneur OLE2 (CFB). Les secteurs font 512 ou 4096 octets : toute
 * entrée de répertoire (128 octets) est alignée sur 128 octets dans le fichier. On examine donc
 * chaque emplacement aligné après l'en-tête, sans suivre la FAT : une entrée lisible par Office
 * ne peut pas échapper au parcours. Les flux Workbook / Book (enregistrements BIFF : feuille de
 * macros, Auto_Open, FILEPASS), PowerPoint Document (VBAInfoContainer) et \x01Ole10Native (objet
 * Package : noms et début du fichier incorporé) sont lus en suivant la FAT ou la mini-FAT,
 * chaque lecture bornée par la taille du fichier (2 n + 1 Mio lus en tout au plus). */
void pieces_ole_examiner(const unsigned char *d, size_t n, InfoOle *io);

/* Conteneurs que magic_type_reel() ne nomme pas et qu'on ne sait pas ouvrir : "tar" (ustar à
 * l'octet 257), "bz2", "xz", "zst", "vhdx" et "vhd" (disques virtuels ; le pied « conectix » d'un
 * VHD fixe est à la fin de d), "tnef" (winmail.dat) ; NULL sinon. */
const char *pieces_archive_autre(const unsigned char *d, size_t n);

#endif
