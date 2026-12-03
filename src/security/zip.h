/*
 * zip.h — inspection d'une archive ZIP par son répertoire central (cahier des charges §7.2,
 * §12), couche "pj".
 *
 * Le répertoire central est lu à la main, avec des bornes strictes, avant toute décompression :
 * nombre d'entrées, taille totale annoncée, taux de compression de chaque entrée, chemins
 * dangereux, noms exécutables, macros Office (vbaProject.bin), chevauchements (chaque en-tête
 * local est relu et comparé au répertoire central). Une archive rejetée à cette étape n'est
 * jamais décompressée.
 *
 * zlib ne sert qu'à décompresser (deflate brut, windowBits −15), et seulement ce qu'il faut
 * inspecter : les ZIP_APERCU premiers octets de chaque membre (type réel par les magic bytes) et,
 * en entier, les archives et conteneurs OLE2 imbriqués ainsi que [Content_Types].xml. La
 * décompression s'arrête dès que la taille réelle dépasse la taille annoncée. Le budget (octets
 * décompressés et entrées examinées, partagé par toutes les pièces d'un e-mail) borne la mémoire
 * et le temps.
 *
 * Gravités (décisions de la phase 2, règle R2 des revues) : tout rejet est « haute », y compris
 * une archive ou un membre que les limites de SupMail (ZIP_MEMBRE_MAX, budget) empêchent de lire
 * (zip_trop_gros : ces limites, l'attaquant les choisit) ; une entrée chiffrée ou une archive d'un
 * autre format imbriquée (RAR, 7z…) sont « moyenne » (non inspectable).
 * Exécutables (règle R1) : un nom exécutable ou de script est « haute » à la racine d'une archive
 * ou dans une archive de 3 entrées ou moins, « moyenne » dans un dossier d'une archive plus grande
 * (projet de TP) ; un contenu MZ ou ELF est « haute », sauf sous un dossier de compilation ou de
 * dépendances (bin, obj, build, venv, node_modules…) d'une archive de plus de 3 entrées. Double
 * extension et caractère de direction restent « haute » partout.
 * Les détails ne contiennent jamais de nom de fichier, seulement des extensions et des nombres.
 */
#ifndef SUPMAIL_ZIP_H
#define SUPMAIL_ZIP_H

#include <stddef.h>
#include <stdint.h>

#include "security/rapport.h"

/* Seuils de rejet (§7.2). */
#define ZIP_RATIO_MAX       100u                          /* taux d'une entrée : rejet au-delà */
#define ZIP_TOTAL_MAX       (500ull * 1024u * 1024u)      /* taille décompressée annoncée */
#define ZIP_NB_MAX          1000u                         /* entrées de l'archive */
#define ZIP_PROFONDEUR_MAX  2                             /* niveaux d'archives : rejet au-delà */
#define ZIP_NIVEAUX_MAX     4                             /* niveaux de ZIP, documents OOXML compris */

/* Décompression contrôlée. */
#define ZIP_APERCU          (4u * 1024u)                  /* début d'un membre, pour son type */
#define ZIP_MEMBRE_MAX      (20u * 1024u * 1024u)         /* membre décompressé en entier */
#define ZIP_BUDGET_OCTETS   (50u * 1024u * 1024u)         /* par e-mail */
#define ZIP_BUDGET_ENTREES  20000u                        /* par e-mail, archives imbriquées comprises */

/* Seuils de rejet du §7.2, réglables (la phase 5 les lit dans les réglages). Les valeurs ne sont
 * jamais lues dans une archive : ratio_max tient sur 32 bits, comme les tailles d'une archive sans
 * ZIP64, et le produit ratio_max × taille compressée ne peut donc pas déborder. */
typedef struct {
    uint32_t ratio_max;        /* taux d'une entrée : rejet au-delà (ZIP_RATIO_MAX) */
    uint64_t total_max;        /* taille décompressée annoncée : rejet au-delà (ZIP_TOTAL_MAX) */
    size_t   nb_max;           /* entrées d'une archive : rejet au-delà (ZIP_NB_MAX) */
    int      profondeur_max;   /* niveaux d'archives : rejet au-delà (ZIP_PROFONDEUR_MAX) */
} SeuilsZip;

typedef struct {
    uint64_t  octets;    /* octets qu'on peut encore décompresser */
    size_t    entrees;   /* entrées de répertoire central qu'on peut encore examiner */
    SeuilsZip seuils;    /* seuils appliqués à toutes les archives de l'e-mail */
} BudgetZip;

/* Budget d'un e-mail : ZIP_BUDGET_OCTETS et ZIP_BUDGET_ENTREES, seuils du cahier des charges
 * (ZIP_RATIO_MAX, ZIP_TOTAL_MAX, ZIP_NB_MAX, ZIP_PROFONDEUR_MAX). */
void zip_budget_init(BudgetZip *b);

typedef struct {
    size_t   nb_entrees;      /* entrées du répertoire central de cette archive */
    uint64_t total_annonce;   /* somme des tailles décompressées annoncées */
    int      a_macro_vba;     /* macro Office trouvée (ici ou dans une archive imbriquée) */
    int      ooxml;           /* « [Content_Types].xml » à la racine : docx, xlsx, pptx… */
} InfoZip;

/*
 * Inspecte l'archive d[0..n). profondeur : 1 pour une pièce jointe (moins de 1 compte comme 1),
 * +1 par archive imbriquée ; une archive au-delà de ZIP_PROFONDEUR_MAX est rejetée. Un document
 * OOXML (membre au nom de document docx, xlsx, pptx… avec « [Content_Types].xml » et sa partie
 * principale word/document.xml, xl/workbook.xml, ppt/presentation.xml…) n'est pas un niveau
 * d'archive : un rapport zippé dont le docx incorpore un graphique Excel (zip → docx → xlsx) est
 * accepté ; il est inspecté comme les autres, et ZIP_NIVEAUX_MAX borne le nombre total de ZIP
 * emboîtés. Le nom de d n'étant pas connu ici, d lui-même peut être un tel document.
 * Ajoute les alertes de la couche "pj" (au plus une par règle pour d et ses archives
 * imbriquées). Renvoie :
 *   SM_OK          aucune alerte haute (une alerte moyenne « non inspectable » reste possible) ;
 *   SM_ERR_FORMAT  archive mal formée ou non prise en charge (ZIP64, plusieurs volumes, méthode) ;
 *   SM_ERR_LIMITE  seuil dépassé ou contenu interdit (taux, taille, nombre, imbrication,
 *                  chevauchement, chemin, exécutable, macro, archive trop grosse pour le
 *                  budget…) ;
 *   SM_ERR_MEMOIRE, SM_ERR_ARGUMENT.
 * Budget propre à cet appel : zip_budget_init().
 */
int zip_inspecter(const unsigned char *d, size_t n, int profondeur, InfoZip *info,
                  ListeAlertes *alertes);

/* Comme zip_inspecter, avec un budget partagé (diminué de ce qui est décompressé et examiné). */
int zip_inspecter_budget(const unsigned char *d, size_t n, int profondeur, BudgetZip *budget,
                         InfoZip *info, ListeAlertes *alertes);

/* Comme zip_inspecter_budget pour une pièce jointe (profondeur 1) dont l'extension, en
 * minuscules, est ext ("" si aucune) : d n'est un document OOXML que sous une extension de
 * document (pieces_ext_ooxml). */
int zip_inspecter_piece(const unsigned char *d, size_t n, const char *ext, BudgetZip *budget,
                        InfoZip *info, ListeAlertes *alertes);

/* Une fin de répertoire central se termine-t-elle exactement à la fin de d[0..n) ? Les lecteurs
 * ZIP cherchent l'archive par sa fin : ils ouvrent alors ces données comme une archive, même si
 * elles ne commencent pas par une signature ZIP (données ajoutées devant, « zip -A »). */
int zip_fin_presente(const unsigned char *d, size_t n);

#endif
