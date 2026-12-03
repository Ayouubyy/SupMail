/* outils_zip.c — archives ZIP et conteneurs OLE2 fabriqués en mémoire (voir outils_zip.h). */
#include "outils_zip.h"

#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static void ecrire16(Chaine *c, uint32_t v)
{
    unsigned char o[2] = { (unsigned char)v, (unsigned char)(v >> 8) };
    chaine_ajouter(c, o, 2);
}

static void ecrire32(Chaine *c, uint32_t v)
{
    unsigned char o[4] = { (unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16),
                           (unsigned char)(v >> 24) };
    chaine_ajouter(c, o, 4);
}

MtEntreeZip mt_zip_entree(const char *nom, const void *donnees, size_t taille)
{
    MtEntreeZip e;
    memset(&e, 0, sizeof e);
    e.nom = nom;
    e.donnees = donnees;
    e.taille = taille;
    e.methode = 8;
    e.usize = -1;
    e.csize = -1;
    e.decalage = -1;
    e.drapeaux_local = -1;
    return e;
}

MtOptionsZip mt_zip_options(void)
{
    MtOptionsZip o;
    memset(&o, 0, sizeof o);
    o.nb_annonce = -1;
    return o;
}

/* Deflate brut (sans en-tête zlib), comme dans un ZIP. *sortie est allouée (free). */
static int comprimer(const unsigned char *d, size_t n, unsigned char **sortie, size_t *ns)
{
    z_stream z;
    memset(&z, 0, sizeof z);
    if (deflateInit2(&z, 9, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK)
        return -1;
    uLong borne = deflateBound(&z, (uLong)n);
    unsigned char *tampon = malloc(borne + 1);
    if (tampon == NULL) {
        deflateEnd(&z);
        return -1;
    }
    z.next_in = (Bytef *)(uintptr_t)d;
    z.avail_in = (uInt)n;
    z.next_out = tampon;
    z.avail_out = (uInt)borne;
    int r = deflate(&z, Z_FINISH);
    *ns = (size_t)z.total_out;
    deflateEnd(&z);
    if (r != Z_STREAM_END) {
        free(tampon);
        return -1;
    }
    *sortie = tampon;
    return 0;
}

typedef struct {
    uint32_t crc, csize, usize, decalage;
} Ecrit;

int mt_zip_fabriquer(const MtEntreeZip *e, size_t nb, const MtOptionsZip *o, Chaine *sortie)
{
    MtOptionsZip defaut = mt_zip_options();
    if (o == NULL)
        o = &defaut;
    chaine_vider(sortie);
    Ecrit *ecrits = calloc(nb ? nb : 1, sizeof *ecrits);
    if (ecrits == NULL)
        return -1;

    for (size_t i = 0; i < nb; i++) {
        const MtEntreeZip *x = &e[i];
        const unsigned char *donnees = x->donnees;
        size_t taille_donnees = x->taille;
        unsigned char *comprime = NULL;
        if (x->methode == 8 && !x->brut) {
            if (comprimer(x->donnees, x->taille, &comprime, &taille_donnees) != 0) {
                free(ecrits);
                return -1;
            }
            donnees = comprime;
        }
        uint32_t crc = (uint32_t)crc32(0L, x->donnees, (uInt)x->taille);
        uint32_t usize = x->usize >= 0 ? (uint32_t)x->usize : (uint32_t)x->taille;
        uint32_t csize = x->csize >= 0 ? (uint32_t)x->csize : (uint32_t)taille_donnees;
        ecrits[i].crc = crc;
        ecrits[i].usize = usize;
        ecrits[i].csize = csize;
        ecrits[i].decalage = x->decalage >= 0 ? (uint32_t)x->decalage : (uint32_t)sortie->taille;

        const char *nom_local = x->nom_local ? x->nom_local : x->nom;
        uint32_t drapeaux_local = x->drapeaux_local >= 0 ? (uint32_t)x->drapeaux_local : x->drapeaux;
        int descripteur = (drapeaux_local & 8) != 0;
        ecrire32(sortie, 0x04034b50);
        ecrire16(sortie, 20);
        ecrire16(sortie, drapeaux_local);
        ecrire16(sortie, x->methode);
        ecrire16(sortie, 0);
        ecrire16(sortie, 0x21);
        ecrire32(sortie, descripteur ? 0 : crc);
        ecrire32(sortie, descripteur ? 0 : csize);
        ecrire32(sortie, descripteur ? 0 : usize);
        const unsigned char *extra_local = x->extra_local ? x->extra_local : x->extra;
        size_t taille_extra_local = x->extra_local ? x->taille_extra_local : x->taille_extra;
        ecrire16(sortie, (uint32_t)strlen(nom_local));
        ecrire16(sortie, (uint32_t)taille_extra_local);
        chaine_ajouter(sortie, nom_local, strlen(nom_local));
        if (taille_extra_local)
            chaine_ajouter(sortie, extra_local, taille_extra_local);
        if (taille_donnees)
            chaine_ajouter(sortie, donnees, taille_donnees);
        if (descripteur) {
            ecrire32(sortie, 0x08074b50);
            ecrire32(sortie, crc);
            ecrire32(sortie, csize);
            ecrire32(sortie, usize);
        }
        free(comprime);
    }

    uint32_t debut_cd = (uint32_t)sortie->taille;
    for (size_t i = 0; i < nb; i++) {
        const MtEntreeZip *x = &e[i];
        ecrire32(sortie, 0x02014b50);
        ecrire16(sortie, ((uint32_t)x->systeme << 8) | 20);
        ecrire16(sortie, 20);
        ecrire16(sortie, x->drapeaux);
        ecrire16(sortie, x->methode);
        ecrire16(sortie, 0);
        ecrire16(sortie, 0x21);
        ecrire32(sortie, ecrits[i].crc);
        ecrire32(sortie, ecrits[i].csize);
        ecrire32(sortie, ecrits[i].usize);
        ecrire16(sortie, (uint32_t)strlen(x->nom));
        ecrire16(sortie, (uint32_t)x->taille_extra);
        ecrire16(sortie, 0);
        ecrire16(sortie, 0);
        ecrire16(sortie, 0);
        ecrire32(sortie, x->attributs);
        ecrire32(sortie, ecrits[i].decalage);
        chaine_ajouter(sortie, x->nom, strlen(x->nom));
        if (x->taille_extra)
            chaine_ajouter(sortie, x->extra, x->taille_extra);
    }
    uint32_t taille_cd = (uint32_t)sortie->taille - debut_cd;
    uint32_t nb_annonce = o->nb_annonce >= 0 ? (uint32_t)o->nb_annonce : (uint32_t)nb;

    ecrire32(sortie, 0x06054b50);
    ecrire16(sortie, o->disque);
    ecrire16(sortie, o->disque);
    ecrire16(sortie, nb_annonce);
    ecrire16(sortie, nb_annonce);
    ecrire32(sortie, taille_cd);
    ecrire32(sortie, debut_cd);
    ecrire16(sortie, (uint32_t)o->taille_commentaire);
    if (o->taille_commentaire)
        chaine_ajouter(sortie, o->commentaire, o->taille_commentaire);
    for (size_t i = 0; i < o->queue; i++)
        chaine_ajouter_octet(sortie, 'J');
    free(ecrits);
    return sortie->echec ? -1 : 0;
}

size_t mt_zip_extra_unicode(unsigned char *dst, size_t cap, const char *nom, const char *nom_unicode)
{
    size_t lg = strlen(nom_unicode);
    if (lg > 0xFFFF - 5 || cap < 9 + lg)
        return 0;
    uint32_t crc = (uint32_t)crc32(0L, (const Bytef *)nom, (uInt)strlen(nom));
    size_t bloc = 5 + lg;
    dst[0] = 0x75;
    dst[1] = 0x70;
    dst[2] = (unsigned char)bloc;
    dst[3] = (unsigned char)(bloc >> 8);
    dst[4] = 1;
    for (int i = 0; i < 4; i++)
        dst[5 + i] = (unsigned char)(crc >> (8 * i));
    memcpy(dst + 9, nom_unicode, lg);
    return 4 + bloc;
}

static uint32_t lu16(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t lu32(const unsigned char *p)
{
    return lu16(p) | (lu16(p + 2) << 16);
}

static void pose32(unsigned char *p, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        p[i] = (unsigned char)(v >> (8 * i));
}

int mt_zip_prefixer(Chaine *zip, const void *prefixe, size_t lg)
{
    if (zip->taille < 22)
        return -1;
    unsigned char *z = (unsigned char *)zip->donnees;
    unsigned char *f = z + zip->taille - 22;
    if (lu32(f) != 0x06054b50)
        return -1;
    uint32_t nb = lu16(f + 10), debut_cd = lu32(f + 16);
    size_t p = debut_cd;
    for (uint32_t i = 0; i < nb; i++) {
        if (p + 46 > zip->taille || lu32(z + p) != 0x02014b50)
            return -1;
        pose32(z + p + 42, lu32(z + p + 42) + (uint32_t)lg);
        p += 46 + lu16(z + p + 28) + lu16(z + p + 30) + lu16(z + p + 32);
    }
    pose32(f + 16, debut_cd + (uint32_t)lg);
    Chaine t;
    chaine_init(&t);
    chaine_ajouter(&t, prefixe, lg);
    chaine_ajouter(&t, zip->donnees, zip->taille);
    if (t.echec) {
        chaine_liberer(&t);
        return -1;
    }
    chaine_liberer(zip);
    *zip = t;
    return 0;
}

/* Une entrée de répertoire OLE2 : nom UTF-16LE, longueur en octets (NUL compris), type, couleur. */
static void entree_ole(Chaine *c, const char *nom, int type)
{
    unsigned char e[128];
    memset(e, 0, sizeof e);
    size_t lg = strlen(nom);
    if (lg > 31)
        lg = 31;
    for (size_t i = 0; i < lg; i++)
        e[2 * i] = (unsigned char)nom[i];
    e[64] = (unsigned char)((lg + 1) * 2);
    e[66] = (unsigned char)type;
    e[67] = 1;                                          /* noir */
    memset(e + 68, 0xFF, 12);                           /* frères gauche/droit, enfant : aucun */
    chaine_ajouter(c, e, sizeof e);
}

int mt_ole_fabriquer(const char *const *noms, const int *types, size_t nb, Chaine *sortie)
{
    chaine_vider(sortie);
    unsigned char h[512];
    memset(h, 0, sizeof h);
    memcpy(h, "\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1", 8);
    h[0x18] = 0x3E;                                     /* version mineure */
    h[0x1A] = 3;                                        /* version 3 : secteurs de 512 octets */
    h[0x1C] = 0xFE;
    h[0x1D] = 0xFF;                                     /* ordre des octets */
    h[0x1E] = 9;                                        /* 2^9 = 512 */
    h[0x20] = 6;                                        /* mini-secteurs de 64 octets */
    h[0x2C] = 1;                                        /* un secteur de FAT */
    h[0x30] = 0;                                        /* répertoire au secteur 0 */
    h[0x39] = 0x10;                                     /* seuil du mini-flux : 4096 */
    memset(h + 0x3C, 0xFF, 4);
    memset(h + 0x44, 0xFF, 4);
    memset(h + 0x4C, 0xFF, 512 - 0x4C);
    h[0x4C] = 1;                                        /* FAT au secteur 1 */
    h[0x4D] = h[0x4E] = h[0x4F] = 0;
    chaine_ajouter(sortie, h, sizeof h);
    entree_ole(sortie, "Root Entry", 5);
    for (size_t i = 0; i < nb; i++)
        entree_ole(sortie, noms[i], types[i]);
    while ((sortie->taille - 512) % 512 != 0)
        chaine_ajouter_octet(sortie, 0);
    return sortie->echec ? -1 : 0;
}

/* Entrée de répertoire OLE2 complète dans e[0..128). */
static void ecrire_entree_ole(unsigned char *e, const char *nom, int type, uint32_t debut,
                              uint32_t taille, uint32_t droit, uint32_t enfant)
{
    memset(e, 0, 128);
    size_t lg = strlen(nom);
    if (lg > 31)
        lg = 31;
    for (size_t i = 0; i < lg; i++)
        e[2 * i] = (unsigned char)nom[i];
    e[64] = (unsigned char)((lg + 1) * 2);
    e[66] = (unsigned char)type;
    e[67] = 1;
    pose32(e + 68, 0xFFFFFFFFu);                        /* frère gauche */
    pose32(e + 72, droit);
    pose32(e + 76, enfant);
    pose32(e + 116, debut);
    pose32(e + 120, taille);
}

int mt_ole_fabriquer_flux(const MtEntreeOle *e, size_t nb, int inverse, Chaine *sortie)
{
    enum { S = 512, M = 64, COUPURE = 4096, PAR = S / 4 };
    const uint32_t LIBRE = 0xFFFFFFFFu, FIN = 0xFFFFFFFEu, SECT_FAT = 0xFFFFFFFDu;
    chaine_vider(sortie);
    uint32_t *debut = calloc(nb ? nb : 1, sizeof *debut);
    if (debut == NULL)
        return -1;
    size_t total_mini = 0, regulier = 0;
    for (size_t i = 0; i < nb; i++) {
        if (e[i].type != 2 || e[i].taille == 0)
            continue;
        if (e[i].taille < COUPURE) {
            debut[i] = (uint32_t)total_mini;
            total_mini += (e[i].taille + M - 1) / M;
        } else {
            regulier += (e[i].taille + S - 1) / S;
        }
    }
    size_t conteneur = (total_mini * M + S - 1) / S;
    size_t minifat = (total_mini * 4 + S - 1) / S;
    size_t repertoire = ((nb + 1) * 128 + S - 1) / S;
    size_t donnees = repertoire + minifat + conteneur + regulier;
    size_t nb_fat = 1;
    while (nb_fat * PAR < donnees + nb_fat)
        nb_fat++;
    size_t total = nb_fat + donnees;
    unsigned char *f = calloc(S * (1 + total), 1);
    uint32_t *fat = malloc(nb_fat * PAR * sizeof *fat);
    uint32_t *mfat = malloc((minifat ? minifat : 1) * PAR * sizeof *mfat);
    if (nb_fat > 109 || f == NULL || fat == NULL || mfat == NULL) {
        free(debut);
        free(f);
        free(fat);
        free(mfat);
        return -1;
    }
#define SECTEUR(i) (f + S * ((i) + 1))
    for (size_t k = 0; k < nb_fat * PAR; k++)
        fat[k] = LIBRE;
    for (size_t k = 0; k < (minifat ? minifat : 1) * PAR; k++)
        mfat[k] = LIBRE;
    for (size_t k = 0; k < nb_fat; k++)
        fat[k] = SECT_FAT;
    size_t s_rep = nb_fat, s_minifat = s_rep + repertoire, s_cont = s_minifat + minifat;
    size_t s_reg = s_cont + conteneur;
    const size_t chaines[3][2] = { { s_rep, repertoire }, { s_minifat, minifat },
                                   { s_cont, conteneur } };
    for (size_t c = 0; c < 3; c++)
        for (size_t k = 0; k < chaines[c][1]; k++)
            fat[chaines[c][0] + k] = k + 1 < chaines[c][1] ? (uint32_t)(chaines[c][0] + k + 1) : FIN;

    size_t prochain = s_reg;
    for (size_t i = 0; i < nb; i++) {
        if (e[i].type != 2 || e[i].taille == 0)
            continue;
        if (e[i].taille < COUPURE) {
            size_t cnt = (e[i].taille + M - 1) / M;
            for (size_t k = 0; k < cnt; k++)
                mfat[debut[i] + k] = k + 1 < cnt ? (uint32_t)(debut[i] + k + 1) : FIN;
            memcpy(SECTEUR(s_cont) + (size_t)debut[i] * M, e[i].donnees, e[i].taille);
            continue;
        }
        size_t cnt = (e[i].taille + S - 1) / S;
        for (size_t k = 0; k < cnt; k++) {
            size_t phys = inverse ? prochain + cnt - 1 - k : prochain + k;
            size_t suivant = inverse ? phys - 1 : phys + 1;
            fat[phys] = k + 1 < cnt ? (uint32_t)suivant : FIN;
            size_t m = e[i].taille - k * S < (size_t)S ? e[i].taille - k * S : (size_t)S;
            memcpy(SECTEUR(phys), e[i].donnees + k * S, m);
        }
        debut[i] = (uint32_t)(inverse ? prochain + cnt - 1 : prochain);
        prochain += cnt;
    }
    for (size_t k = 0; k < nb_fat * PAR; k++)
        pose32(SECTEUR(0) + 4 * k, fat[k]);
    for (size_t k = 0; k < minifat * PAR; k++)
        pose32(SECTEUR(s_minifat) + 4 * k, mfat[k]);

    unsigned char *h = f;
    memcpy(h, "\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1", 8);
    h[0x18] = 0x3E;
    h[0x1A] = 3;
    h[0x1C] = 0xFE;
    h[0x1D] = 0xFF;
    h[0x1E] = 9;
    h[0x20] = 6;
    pose32(h + 0x2C, (uint32_t)nb_fat);
    pose32(h + 0x30, (uint32_t)s_rep);
    pose32(h + 0x38, COUPURE);
    pose32(h + 0x3C, minifat ? (uint32_t)s_minifat : FIN);
    pose32(h + 0x40, (uint32_t)minifat);
    pose32(h + 0x44, FIN);
    pose32(h + 0x48, 0);
    for (size_t k = 0; k < 109; k++)
        pose32(h + 0x4C + 4 * k, k < nb_fat ? (uint32_t)k : LIBRE);

    unsigned char *rep = SECTEUR(s_rep);
    ecrire_entree_ole(rep, "Root Entry", 5, conteneur ? (uint32_t)s_cont : FIN,
                      (uint32_t)(total_mini * M), LIBRE, nb ? 1u : LIBRE);
    for (size_t i = 0; i < nb; i++)
        ecrire_entree_ole(rep + 128 * (i + 1), e[i].nom, e[i].type, e[i].type == 2 ? debut[i] : 0,
                          e[i].type == 2 ? (uint32_t)e[i].taille : 0,
                          i + 1 < nb ? (uint32_t)(i + 2) : LIBRE, LIBRE);
#undef SECTEUR
    chaine_ajouter(sortie, f, S * (1 + total));
    free(debut);
    free(f);
    free(fat);
    free(mfat);
    return sortie->echec ? -1 : 0;
}
