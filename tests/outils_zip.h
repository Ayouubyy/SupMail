/*
 * outils_zip.h — fabrique, en mémoire, d'archives ZIP (y compris piégées) et de conteneurs OLE2
 * minimaux, pour les tests du pare-feu des pièces jointes. Utilise zlib (deflate) et crc32.
 */
#ifndef OUTILS_ZIP_H
#define OUTILS_ZIP_H

#include <stddef.h>
#include <stdint.h>

#include "util/chaine.h"

typedef struct {
    const char          *nom;           /* nom dans le répertoire central */
    const char          *nom_local;     /* NULL : même nom dans l'en-tête local */
    const unsigned char *donnees;       /* contenu non compressé (ou déjà « compressé » si brut) */
    size_t               taille;
    uint16_t             methode;       /* 0 stocké, 8 deflate, autre : données brutes */
    int                  brut;          /* 1 : donnees copiées telles quelles (pas de deflate) */
    uint16_t             drapeaux;      /* bit 0 chiffré, bit 3 descripteur de données */
    int32_t              drapeaux_local; /* < 0 : comme drapeaux ; sinon ceux de l'en-tête local */
    int64_t              usize;         /* < 0 : réelle ; sinon taille non compressée annoncée */
    int64_t              csize;         /* < 0 : réelle ; sinon taille compressée annoncée */
    int64_t              decalage;      /* < 0 : réel ; sinon décalage de l'en-tête local annoncé */
    const unsigned char *extra;         /* champ extra, écrit dans le CD et l'en-tête local */
    size_t               taille_extra;
    const unsigned char *extra_local;   /* non NULL : champ extra de l'en-tête local (au lieu d'extra) */
    size_t               taille_extra_local;
    uint8_t             systeme;       /* système d'origine (octet haut de « version made by ») : 3 = Unix */
    uint32_t             attributs;     /* attributs externes (mode Unix dans les 16 bits hauts) */
} MtEntreeZip;

typedef struct {
    int64_t              nb_annonce;    /* < 0 : nombre réel d'entrées */
    const unsigned char *commentaire;
    size_t               taille_commentaire;
    size_t               queue;         /* octets ajoutés après l'EOCD (non comptés dans le commentaire) */
    uint16_t             disque;        /* numéro de disque (archive multi-volume si != 0) */
} MtOptionsZip;

/* Entrée par défaut : deflate réel, tailles et décalage réels, aucun extra. */
MtEntreeZip mt_zip_entree(const char *nom, const void *donnees, size_t taille);

/* Écrit dans dst (cap octets) un bloc extra 0x7075 (nom Unicode d'Info-ZIP) : version 1, CRC32 de
 * nom, puis nom_unicode. Renvoie sa taille, 0 si cap est trop petit. */
size_t mt_zip_extra_unicode(unsigned char *dst, size_t cap, const char *nom, const char *nom_unicode);

/* Ajoute lg octets devant l'archive zip (fabriquée par mt_zip_fabriquer, sans commentaire) et
 * décale ses décalages absolus d'autant, comme « zip -A » : les lecteurs l'ouvrent toujours.
 * Renvoie 0 si tout va bien. */
int mt_zip_prefixer(Chaine *zip, const void *prefixe, size_t lg);

/* Options par défaut : aucun commentaire, rien après l'EOCD. */
MtOptionsZip mt_zip_options(void);

/* Écrit l'archive dans sortie (vidée d'abord). o peut être NULL. Renvoie 0 si tout va bien. */
int mt_zip_fabriquer(const MtEntreeZip *e, size_t nb, const MtOptionsZip *o, Chaine *sortie);

/* Conteneur OLE2 : en-tête de 512 octets puis un répertoire avec « Root Entry » et les entrées
 * noms[i] (types[i] : 1 stockage, 2 flux), complété par des zéros à un multiple de 512 octets. */
int mt_ole_fabriquer(const char *const *noms, const int *types, size_t nb, Chaine *sortie);

typedef struct {
    const char          *nom;
    int                  type;      /* 1 stockage, 2 flux */
    const unsigned char *donnees;   /* contenu d'un flux */
    size_t               taille;
} MtEntreeOle;

/* Conteneur OLE2 version 3 (secteurs de 512 octets) complet : FAT, répertoire, mini-FAT et
 * contenu des flux. Un flux de moins de 4 096 octets va dans le mini-flux, les autres dans des
 * secteurs ordinaires, chaînés de la fin vers le début si inverse (il faut suivre la FAT). */
int mt_ole_fabriquer_flux(const MtEntreeOle *e, size_t nb, int inverse, Chaine *sortie);

#endif
