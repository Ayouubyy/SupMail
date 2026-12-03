/* extraction.c — pare-feu d'extraction (voir extraction.h). */
#include "security/extraction.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/utf8.h"

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* ======================================================================================== */
/* Points de code                                                                           */
/* ======================================================================================== */

/* Décode le point de code en s[i] ; *lg reçoit sa longueur (au moins 1). Une séquence
 * invalide donne U+FFFD sur un octet. */
static uint32_t lire_point(const unsigned char *s, size_t n, size_t i, size_t *lg)
{
    size_t l = utf8_sequence_valide(s + i, n - i);
    if (l == 0) {
        *lg = 1;
        return 0xFFFD;
    }
    *lg = l;
    uint32_t cp = s[i];
    if (l == 1)
        return cp;
    cp &= l == 2 ? 0x1F : l == 3 ? 0x0F : 0x07;
    for (size_t k = 1; k < l; k++)
        cp = (cp << 6) | (s[i + k] & 0x3F);
    return cp;
}

static int est_chiffre_ascii(uint32_t cp)
{
    return cp >= '0' && cp <= '9';
}

static int est_lettre_ascii(uint32_t cp)
{
    return (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z');
}

static int est_alnum_ascii(uint32_t cp)
{
    return est_chiffre_ascii(cp) || est_lettre_ascii(cp);
}

static char minuscule(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

/* Signes diacritiques combinants (accents écrits à part). */
static int est_marque(uint32_t cp)
{
    return (cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x1AB0 && cp <= 0x1AFF)
        || (cp >= 0x1DC0 && cp <= 0x1DFF) || (cp >= 0x20D0 && cp <= 0x20FF)
        || (cp >= 0xFE20 && cp <= 0xFE2F);
}

/* --- Caractères invisibles ------------------------------------------------------------------ */

typedef enum {
    INV_NON = 0,
    INV_FORMAT,      /* largeur nulle, marques de sens, tiret conditionnel, remplisseurs */
    INV_CONTROLE,    /* C0 (hors \t \n \r), DEL, C1 */
    INV_FORCAGE,     /* forçage de sens d'écriture U+202D, U+202E */
    INV_VARIANTE,    /* sélecteurs de variante U+FE00–FE0F, U+E0100–E01EF */
    INV_TAG          /* caractères « tag » U+E0000–E007F (texte ASCII invisible) */
} TypeInvisible;

static TypeInvisible type_invisible(uint32_t cp)
{
    if (cp < 0x20)
        return cp == '\t' || cp == '\n' || cp == '\r' ? INV_NON : INV_CONTROLE;
    if (cp < 0x7F)
        return INV_NON;
    if (cp <= 0x9F)
        return INV_CONTROLE;
    if (cp == 0x202D || cp == 0x202E)
        return INV_FORCAGE;
    if ((cp >= 0xFE00 && cp <= 0xFE0F) || (cp >= 0xE0100 && cp <= 0xE01EF))
        return INV_VARIANTE;
    if (cp >= 0xE0000 && cp <= 0xE007F)
        return INV_TAG;
    if (cp == 0x00AD || cp == 0x034F || cp == 0x061C || cp == 0x115F || cp == 0x1160
        || cp == 0x17B4 || cp == 0x17B5 || (cp >= 0x180B && cp <= 0x180F)
        || (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x202A && cp <= 0x202C)
        || (cp >= 0x2060 && cp <= 0x206F) || cp == 0x3164 || cp == 0xFEFF || cp == 0xFFA0
        || (cp >= 0xFFF9 && cp <= 0xFFFB) || (cp >= 0x1BCA0 && cp <= 0x1BCA3)
        || (cp >= 0x1D173 && cp <= 0x1D17A))
        return INV_FORMAT;
    return INV_NON;
}

/* Espaces spéciales (insécables, fines, cadratin…) : ramenées à l'espace. */
static int est_espace_speciale(uint32_t cp)
{
    return cp == 0xA0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x202F
        || cp == 0x205F || cp == 0x3000;
}

/* Séparateurs de ligne et de paragraphe Unicode : ramenés au saut de ligne. */
static int est_saut_special(uint32_t cp)
{
    return cp == 0x2028 || cp == 0x2029;
}

/* --- Caractères sosies ---------------------------------------------------------------------- */

typedef enum {
    S_AUCUN = 0,
    S_TOUJOURS,      /* ramené au latin dans le texte, et compté (pleine chasse, maths…) */
    S_DISCRET,       /* ramené sans être compté (ligatures, ponctuation pleine chasse…) */
    S_ECRITURE,      /* cyrillique, grec, arménien : ramené selon le mot, compté */
    S_DETECTION      /* ramené seulement dans la forme de comparaison (ı, ſ, drapeaux) */
} CategorieSosie;

typedef struct {
    uint32_t    cp;
    const char *latin;
    unsigned char categorie;
} Sosie;

/* Trié par point de code (recherche dichotomique). */
static const Sosie SOSIES[] = {
    { 0x0131, "i", S_DETECTION },                                       /* ı */
    { 0x017F, "s", S_DETECTION },                                       /* ſ */
    { 0x0251, "a", S_TOUJOURS }, { 0x0261, "g", S_TOUJOURS }, { 0x0262, "g", S_TOUJOURS },
    { 0x0269, "i", S_TOUJOURS }, { 0x026A, "i", S_TOUJOURS }, { 0x0274, "n", S_TOUJOURS },
    { 0x0280, "r", S_TOUJOURS }, { 0x028F, "y", S_TOUJOURS }, { 0x0299, "b", S_TOUJOURS },
    { 0x029C, "h", S_TOUJOURS }, { 0x029F, "l", S_TOUJOURS },
    /* grec */
    { 0x037F, "J", S_ECRITURE }, { 0x0391, "A", S_ECRITURE }, { 0x0392, "B", S_ECRITURE },
    { 0x0395, "E", S_ECRITURE }, { 0x0396, "Z", S_ECRITURE }, { 0x0397, "H", S_ECRITURE },
    { 0x0399, "I", S_ECRITURE }, { 0x039A, "K", S_ECRITURE }, { 0x039C, "M", S_ECRITURE },
    { 0x039D, "N", S_ECRITURE }, { 0x039F, "O", S_ECRITURE }, { 0x03A1, "P", S_ECRITURE },
    { 0x03A4, "T", S_ECRITURE }, { 0x03A5, "Y", S_ECRITURE }, { 0x03A7, "X", S_ECRITURE },
    { 0x03B1, "a", S_ECRITURE }, { 0x03B3, "y", S_ECRITURE }, { 0x03B9, "i", S_ECRITURE },
    { 0x03BA, "k", S_ECRITURE }, { 0x03BD, "v", S_ECRITURE }, { 0x03BF, "o", S_ECRITURE },
    { 0x03C1, "p", S_ECRITURE }, { 0x03C5, "u", S_ECRITURE }, { 0x03C7, "x", S_ECRITURE },
    { 0x03DC, "F", S_ECRITURE }, { 0x03F2, "c", S_ECRITURE }, { 0x03F3, "j", S_ECRITURE },
    { 0x03F9, "C", S_ECRITURE },
    /* cyrillique */
    { 0x0405, "S", S_ECRITURE }, { 0x0406, "I", S_ECRITURE }, { 0x0408, "J", S_ECRITURE },
    { 0x0410, "A", S_ECRITURE }, { 0x0412, "B", S_ECRITURE }, { 0x0415, "E", S_ECRITURE },
    { 0x041A, "K", S_ECRITURE }, { 0x041C, "M", S_ECRITURE }, { 0x041D, "H", S_ECRITURE },
    { 0x041E, "O", S_ECRITURE }, { 0x0420, "P", S_ECRITURE }, { 0x0421, "C", S_ECRITURE },
    { 0x0422, "T", S_ECRITURE }, { 0x0423, "Y", S_ECRITURE }, { 0x0425, "X", S_ECRITURE },
    { 0x0430, "a", S_ECRITURE }, { 0x0435, "e", S_ECRITURE }, { 0x043E, "o", S_ECRITURE },
    { 0x0440, "p", S_ECRITURE }, { 0x0441, "c", S_ECRITURE }, { 0x0443, "y", S_ECRITURE },
    { 0x0445, "x", S_ECRITURE }, { 0x0455, "s", S_ECRITURE }, { 0x0456, "i", S_ECRITURE },
    { 0x0458, "j", S_ECRITURE }, { 0x04AE, "Y", S_ECRITURE }, { 0x04AF, "y", S_ECRITURE },
    { 0x04BA, "H", S_ECRITURE }, { 0x04BB, "h", S_ECRITURE }, { 0x04C0, "I", S_ECRITURE },
    { 0x04CF, "l", S_ECRITURE }, { 0x0501, "d", S_ECRITURE }, { 0x051A, "Q", S_ECRITURE },
    { 0x051B, "q", S_ECRITURE }, { 0x051C, "W", S_ECRITURE }, { 0x051D, "w", S_ECRITURE },
    /* arménien */
    { 0x054D, "U", S_ECRITURE }, { 0x0555, "O", S_ECRITURE }, { 0x0566, "q", S_ECRITURE },
    { 0x0570, "h", S_ECRITURE }, { 0x0578, "n", S_ECRITURE }, { 0x057D, "u", S_ECRITURE },
    { 0x0581, "g", S_ECRITURE }, { 0x0585, "o", S_ECRITURE },
    /* petites capitales */
    { 0x1D00, "a", S_TOUJOURS }, { 0x1D04, "c", S_TOUJOURS }, { 0x1D05, "d", S_TOUJOURS },
    { 0x1D07, "e", S_TOUJOURS }, { 0x1D0A, "j", S_TOUJOURS }, { 0x1D0B, "k", S_TOUJOURS },
    { 0x1D0D, "m", S_TOUJOURS }, { 0x1D0F, "o", S_TOUJOURS }, { 0x1D18, "p", S_TOUJOURS },
    { 0x1D1B, "t", S_TOUJOURS }, { 0x1D1C, "u", S_TOUJOURS }, { 0x1D20, "v", S_TOUJOURS },
    { 0x1D21, "w", S_TOUJOURS }, { 0x1D22, "z", S_TOUJOURS },
    /* symboles lettres */
    { 0x2102, "C", S_TOUJOURS }, { 0x2107, "E", S_TOUJOURS }, { 0x210A, "g", S_TOUJOURS },
    { 0x210B, "H", S_TOUJOURS }, { 0x210C, "H", S_TOUJOURS }, { 0x210D, "H", S_TOUJOURS },
    { 0x210E, "h", S_TOUJOURS }, { 0x2110, "I", S_TOUJOURS }, { 0x2111, "I", S_TOUJOURS },
    { 0x2112, "L", S_TOUJOURS }, { 0x2113, "l", S_TOUJOURS }, { 0x2115, "N", S_TOUJOURS },
    { 0x2119, "P", S_TOUJOURS }, { 0x211A, "Q", S_TOUJOURS }, { 0x211B, "R", S_TOUJOURS },
    { 0x211C, "R", S_TOUJOURS }, { 0x211D, "R", S_TOUJOURS }, { 0x2124, "Z", S_TOUJOURS },
    { 0x2128, "Z", S_TOUJOURS }, { 0x212A, "K", S_TOUJOURS }, { 0x212B, "A", S_TOUJOURS },
    { 0x212C, "B", S_TOUJOURS }, { 0x212D, "C", S_TOUJOURS }, { 0x212F, "e", S_TOUJOURS },
    { 0x2130, "E", S_TOUJOURS }, { 0x2131, "F", S_TOUJOURS }, { 0x2133, "M", S_TOUJOURS },
    { 0x2134, "o", S_TOUJOURS }, { 0x2139, "i", S_TOUJOURS }, { 0x2145, "D", S_TOUJOURS },
    { 0x2146, "d", S_TOUJOURS }, { 0x2147, "e", S_TOUJOURS }, { 0x2148, "i", S_TOUJOURS },
    { 0x2149, "j", S_TOUJOURS },
    /* chiffres romains d'une seule lettre */
    { 0x2160, "I", S_TOUJOURS }, { 0x2164, "V", S_TOUJOURS }, { 0x2169, "X", S_TOUJOURS },
    { 0x216C, "L", S_TOUJOURS }, { 0x216D, "C", S_TOUJOURS }, { 0x216E, "D", S_TOUJOURS },
    { 0x216F, "M", S_TOUJOURS }, { 0x2170, "i", S_TOUJOURS }, { 0x2174, "v", S_TOUJOURS },
    { 0x2179, "x", S_TOUJOURS }, { 0x217C, "l", S_TOUJOURS }, { 0x217D, "c", S_TOUJOURS },
    { 0x217E, "d", S_TOUJOURS }, { 0x217F, "m", S_TOUJOURS },
    /* petites capitales (suite) */
    { 0xA730, "f", S_TOUJOURS }, { 0xA731, "s", S_TOUJOURS },
    /* ligatures */
    { 0xFB00, "ff", S_DISCRET }, { 0xFB01, "fi", S_DISCRET }, { 0xFB02, "fl", S_DISCRET },
    { 0xFB03, "ffi", S_DISCRET }, { 0xFB04, "ffl", S_DISCRET }, { 0xFB05, "st", S_DISCRET },
    { 0xFB06, "st", S_DISCRET },
};

/* Lettres grecques des alphanumériques mathématiques (U+1D6A8…), 58 par style. */
static const uint16_t GREC_MATHS[58] = {
    0x391, 0x392, 0x393, 0x394, 0x395, 0x396, 0x397, 0x398, 0x399, 0x39A, 0x39B, 0x39C, 0x39D,
    0x39E, 0x39F, 0x3A0, 0x3A1, 0x3F4, 0x3A3, 0x3A4, 0x3A5, 0x3A6, 0x3A7, 0x3A8, 0x3A9, 0x2207,
    0x3B1, 0x3B2, 0x3B3, 0x3B4, 0x3B5, 0x3B6, 0x3B7, 0x3B8, 0x3B9, 0x3BA, 0x3BB, 0x3BC, 0x3BD,
    0x3BE, 0x3BF, 0x3C0, 0x3C1, 0x3C2, 0x3C3, 0x3C4, 0x3C5, 0x3C6, 0x3C7, 0x3C8, 0x3C9, 0x2202,
    0x3F5, 0x3D1, 0x3F0, 0x3D5, 0x3F1, 0x3D6,
};

static const Sosie *sosie_table(uint32_t cp)
{
    size_t bas = 0, haut = sizeof SOSIES / sizeof SOSIES[0];
    while (bas < haut) {
        size_t milieu = bas + (haut - bas) / 2;
        if (SOSIES[milieu].cp == cp)
            return &SOSIES[milieu];
        if (SOSIES[milieu].cp < cp)
            bas = milieu + 1;
        else
            haut = milieu;
    }
    return NULL;
}

/*
 * Équivalent latin de cp : écrit dans latin (1 à 3 caractères ASCII, terminé par NUL) et
 * renvoie sa catégorie, S_AUCUN s'il n'en a pas.
 */
static CategorieSosie sosie(uint32_t cp, char latin[4])
{
    latin[1] = '\0';
    if (cp < 0x80)
        return S_AUCUN;
    if (cp >= 0xFF01 && cp <= 0xFF5E) {                           /* pleine chasse */
        latin[0] = (char)(cp - 0xFEE0);
        return est_alnum_ascii((uint32_t)latin[0]) ? S_TOUJOURS : S_DISCRET;
    }
    if ((cp >= 0x0660 && cp <= 0x0669) || (cp >= 0x06F0 && cp <= 0x06F9)) {   /* chiffres arabes orientaux */
        latin[0] = (char)('0' + (cp & 0x0F));
        return S_DISCRET;
    }
    if (cp >= 0x1D400 && cp <= 0x1D6A3) {                         /* lettres mathématiques */
        uint32_t k = (cp - 0x1D400) % 52;
        latin[0] = (char)(k < 26 ? 'A' + k : 'a' + (k - 26));
        return S_TOUJOURS;
    }
    if (cp == 0x1D6A4 || cp == 0x1D6A5) {
        latin[0] = cp == 0x1D6A4 ? 'i' : 'j';
        return S_TOUJOURS;
    }
    if (cp >= 0x1D6A8 && cp <= 0x1D7C9) {                         /* grec mathématique */
        const Sosie *g = sosie_table(GREC_MATHS[(cp - 0x1D6A8) % 58]);
        if (g == NULL)
            return S_AUCUN;
        latin[0] = g->latin[0];
        return S_TOUJOURS;
    }
    if (cp >= 0x1D7CE && cp <= 0x1D7FF) {                         /* chiffres mathématiques */
        latin[0] = (char)('0' + (cp - 0x1D7CE) % 10);
        return S_TOUJOURS;
    }
    if (cp >= 0x2460 && cp <= 0x2468) {                           /* ① … ⑨ */
        latin[0] = (char)('1' + (cp - 0x2460));
        return S_TOUJOURS;
    }
    if (cp == 0x24EA) {                                           /* ⓪ */
        latin[0] = '0';
        return S_TOUJOURS;
    }
    if (cp >= 0x249C && cp <= 0x24E9) {                           /* ⒜ Ⓐ ⓐ */
        uint32_t k = cp < 0x24B6 ? cp - 0x249C : cp < 0x24D0 ? cp - 0x24B6 : cp - 0x24D0;
        latin[0] = (char)((cp >= 0x24B6 && cp < 0x24D0 ? 'A' : 'a') + k);
        return S_TOUJOURS;
    }
    if ((cp >= 0x1F130 && cp <= 0x1F149) || (cp >= 0x1F150 && cp <= 0x1F169)
        || (cp >= 0x1F170 && cp <= 0x1F189)) {                    /* lettres encadrées */
        latin[0] = (char)('A' + (cp - 0x1F130) % 0x20);
        return S_TOUJOURS;
    }
    if (cp >= 0x1F1E6 && cp <= 0x1F1FF) {                         /* indicateurs régionaux */
        latin[0] = (char)('A' + (cp - 0x1F1E6));
        return S_DETECTION;
    }
    const Sosie *t = sosie_table(cp);
    if (t == NULL)
        return S_AUCUN;
    size_t lg = strlen(t->latin);
    memcpy(latin, t->latin, lg + 1);
    return (CategorieSosie)t->categorie;
}

/* Lettres de base de U+00C0–U+00FF puis U+0100–U+017F (« ? » : cas particulier ou rien). */
static const char BASE_LATIN1[] =
    "aaaaaa?ceeeeiiiidnooooo?ouuuuy??aaaaaa?ceeeeiiiidnooooo?ouuuuy?y";
static const char BASE_LATIN_A[] =
    "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiii??jjkkkllllllllllnnnnnnnnnoooooo??rrrrrr"
    "ssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";

/* Lettres sans accent (minuscules) de cp, pour la forme de comparaison ; NULL si cp n'est
 * pas une lettre latine accentuée. */
static const char *sans_accent(uint32_t cp, char tampon[2])
{
    switch (cp) {
    case 0xC6: case 0xE6: return "ae";
    case 0xDE: case 0xFE: return "th";
    case 0xDF: return "ss";
    case 0x132: case 0x133: return "ij";
    case 0x152: case 0x153: return "oe";
    default: break;
    }
    char c = 0;
    if (cp >= 0xC0 && cp <= 0xFF)
        c = BASE_LATIN1[cp - 0xC0];
    else if (cp >= 0x100 && cp <= 0x17F)
        c = BASE_LATIN_A[cp - 0x100];
    if (c == 0 || c == '?')
        return NULL;
    tampon[0] = c;
    tampon[1] = '\0';
    return tampon;
}

/* --- Classes de mots ------------------------------------------------------------------------ */

/* Lettre ou chiffre (toutes écritures), signe combinant compris : fait partie d'un mot. */
static int est_car_mot(uint32_t cp)
{
    if (cp < 0x80)
        return est_alnum_ascii(cp);
    if (cp < 0xC0)
        return cp == 0xAA || cp == 0xB5 || cp == 0xBA;
    if (cp == 0xD7 || cp == 0xF7)
        return 0;
    if ((cp >= 0x2000 && cp <= 0x206F) || (cp >= 0x20A0 && cp <= 0x20CF)
        || (cp >= 0x2190 && cp <= 0x245F) || (cp >= 0x2500 && cp <= 0x2BFF)
        || (cp >= 0x2E00 && cp <= 0x2E7F) || (cp >= 0x3000 && cp <= 0x303F)
        || (cp >= 0xFE10 && cp <= 0xFE1F) || (cp >= 0xFE30 && cp <= 0xFE6F)
        || (cp >= 0xFF01 && cp <= 0xFF0F) || (cp >= 0xFF1A && cp <= 0xFF20)
        || (cp >= 0xFF3B && cp <= 0xFF40) || (cp >= 0xFF5B && cp <= 0xFF65)
        || (cp >= 0xFFF0 && cp <= 0xFFFF))
        return 0;
    if (cp >= 0x1F000 && cp <= 0x1FAFF)
        return cp >= 0x1F130 && cp <= 0x1F189;
    return type_invisible(cp) == INV_NON;
}

/* Écriture « latine » au sens large : lettres pour lesquelles un caractère de largeur nulle
 * au milieu d'un mot n'a aucun usage (latin, grec, cyrillique, arménien, chiffres, et leurs
 * variantes pleine chasse ou mathématiques). */
static int est_latin_large(uint32_t cp)
{
    char l[4];
    if (cp < 0x80)
        return est_alnum_ascii(cp);
    if ((cp >= 0xC0 && cp <= 0x24F && cp != 0xD7 && cp != 0xF7) || (cp >= 0x370 && cp <= 0x58F)
        || (cp >= 0x1D00 && cp <= 0x1D2B) || (cp >= 0x1E00 && cp <= 0x1FFF))
        return 1;
    return sosie(cp, l) != S_AUCUN;
}

typedef enum { E_NEUTRE, E_LATIN, E_SOSIE, E_AUTRE } ClasseEcriture;

static ClasseEcriture classe_ecriture(uint32_t cp)
{
    char l[4];
    if (cp < 0x80)
        return est_lettre_ascii(cp) ? E_LATIN : E_NEUTRE;
    if (est_marque(cp))
        return E_NEUTRE;
    switch (sosie(cp, l)) {
    case S_ECRITURE:
        return E_SOSIE;
    case S_TOUJOURS:
    case S_DISCRET:
    case S_DETECTION:
        return est_lettre_ascii((uint32_t)l[0]) ? E_LATIN : E_NEUTRE;
    default:
        break;
    }
    if ((cp >= 0xC0 && cp <= 0x24F) || (cp >= 0x1E00 && cp <= 0x1EFF))
        return E_LATIN;
    return E_AUTRE;
}

/* ======================================================================================== */
/* Nettoyage d'un texte (invisibles, sosies)                                                */
/* ======================================================================================== */

typedef struct {
    Chaine *sortie;
    Chaine *cache;          /* texte encodé en caractères invisibles (peut être NULL) */
    size_t  confusables;
    size_t  invisibles;
    int     une_ligne;
    int     blanc_en_attente;   /* une_ligne : espace à écrire avant le prochain caractère */
} Nettoyage;

static void ecrire(Nettoyage *nt, const char *octets, size_t n)
{
    if (nt->une_ligne && nt->blanc_en_attente && nt->sortie->taille > 0)
        chaine_ajouter_octet(nt->sortie, ' ');
    nt->blanc_en_attente = 0;
    chaine_ajouter(nt->sortie, octets, n);
}

static void ecrire_point(Nettoyage *nt, uint32_t cp)
{
    char t[4];
    ecrire(nt, t, (size_t)utf8_encoder(cp, t));
}

/* Blanc (espace, tabulation, saut de ligne) : réduit à une espace en mode une_ligne. */
static void ecrire_blanc(Nettoyage *nt, char c)
{
    if (nt->une_ligne)
        nt->blanc_en_attente = 1;
    else
        chaine_ajouter_octet(nt->sortie, (unsigned char)c);
}

/*
 * Suite de caractères invisibles qui commence en s[i] : retirée. Renvoie sa fin. avant est
 * le dernier caractère écrit ; dans_mot : la suite est à l'intérieur d'un mot (le caractère
 * qui la suit en fait partie). Compte ce qui est suspect et recopie dans nt->cache le texte
 * encodé (caractères « tag », suites de sélecteurs de variante).
 */
static size_t retirer_invisibles(const unsigned char *s, size_t n, size_t i, uint32_t avant,
                                 int dans_mot, Nettoyage *nt)
{
    size_t debut = i, nb = 0, nb_variantes = 0, nb_tags = 0, nb_forcages = 0;
    while (i < n) {
        size_t lg;
        TypeInvisible t = type_invisible(lire_point(s, n, i, &lg));
        if (t == INV_NON)
            break;
        nb++;
        nb_variantes += t == INV_VARIANTE;
        nb_tags += t == INV_TAG;
        nb_forcages += t == INV_FORCAGE;
        i += lg;
    }
    size_t fin = i;
    uint32_t apres = 0;
    if (fin < n) {
        size_t lg;
        apres = lire_point(s, n, fin, &lg);
    }
    int drapeau = avant == 0x1F3F4;      /* 🏴 suivi de tags : drapeau régional, légitime */
    size_t comptes = nb_forcages;
    if (!drapeau)
        comptes += nb_tags;
    if (nb_variantes >= 2)
        comptes += nb_variantes;
    if (dans_mot && est_latin_large(avant) && est_latin_large(apres))
        comptes = nb;                    /* au milieu d'un mot latin : tout est suspect */
    nt->invisibles += comptes;

    /* Texte caché dans les tags (U+E0020–E007E → ASCII) ou les sélecteurs de variante
     * (un octet chacun : U+FE00–FE0F → 0–15, U+E0100–E01EF → 16–255). */
    if (nt->cache != NULL && ((nb_tags > 0 && !drapeau) || nb_variantes >= 2)) {
        for (size_t k = debut; k < fin;) {
            size_t lg;
            uint32_t cp = lire_point(s, n, k, &lg);
            if (cp >= 0xE0020 && cp <= 0xE007E)
                chaine_ajouter_octet(nt->cache, (unsigned char)(cp - 0xE0000));
            else if (nb_variantes >= 2 && cp >= 0xFE00 && cp <= 0xFE0F)
                chaine_ajouter_octet(nt->cache, (unsigned char)(cp - 0xFE00));
            else if (nb_variantes >= 2 && cp >= 0xE0100 && cp <= 0xE01EF)
                chaine_ajouter_octet(nt->cache, (unsigned char)(cp - 0xE0100 + 16));
            k += lg;
        }
        chaine_ajouter_texte(nt->cache, "\n");
    }
    return fin;
}

/* Fin du mot qui commence en s[i] (lettres, chiffres, signes combinants, invisibles). */
static size_t fin_de_mot(const unsigned char *s, size_t n, size_t i)
{
    while (i < n) {
        size_t lg;
        uint32_t cp = lire_point(s, n, i, &lg);
        if (!est_car_mot(cp) && !est_marque(cp) && type_invisible(cp) == INV_NON)
            break;
        i += lg;
    }
    return i;
}

/* Mot s[debut..fin) : cyrillique, grec et arménien ramenés au latin s'il contient aussi du
 * latin, ou si toutes ses lettres ont un sosie latin. Renvoie son dernier caractère visible.
 * Les suites d'invisibles sont lues dans les bornes du mot : celle qui le termine n'a rien
 * après elle, elle n'est donc pas « au milieu ». */
static uint32_t nettoyer_mot(const unsigned char *s, size_t debut, size_t fin, Nettoyage *nt)
{
    size_t latin = 0, sosies = 0, autres = 0;
    for (size_t i = debut; i < fin;) {
        size_t lg;
        switch (classe_ecriture(lire_point(s, fin, i, &lg))) {
        case E_LATIN:  latin++;  break;
        case E_SOSIE:  sosies++; break;
        case E_AUTRE:  autres++; break;
        default:                 break;
        }
        i += lg;
    }
    int ramener_ecriture = sosies > 0 && (latin > 0 || autres == 0);

    uint32_t avant = 0;
    for (size_t i = debut; i < fin;) {
        size_t lg;
        uint32_t cp = lire_point(s, fin, i, &lg);
        if (type_invisible(cp) != INV_NON) {
            i = retirer_invisibles(s, fin, i, avant, 1, nt);
            continue;
        }
        char l[4];
        CategorieSosie c = sosie(cp, l);
        if (c == S_TOUJOURS || c == S_DISCRET || (c == S_ECRITURE && ramener_ecriture)) {
            ecrire(nt, l, strlen(l));
            if (c != S_DISCRET)
                nt->confusables++;
        } else if (cp == 0xFFFD && lg == 1) {
            ecrire_point(nt, 0xFFFD);
        } else {
            ecrire(nt, (const char *)s + i, lg);
        }
        avant = cp;
        i += lg;
    }
    return avant;
}

static void nettoyer(const unsigned char *s, size_t n, Nettoyage *nt)
{
    uint32_t avant = 0;
    size_t i = 0;
    while (i < n && !nt->sortie->echec) {
        size_t lg;
        uint32_t cp = lire_point(s, n, i, &lg);
        if (type_invisible(cp) != INV_NON) {
            i = retirer_invisibles(s, n, i, avant, 0, nt);
            continue;
        }
        if (est_car_mot(cp) || est_marque(cp)) {
            size_t fin = fin_de_mot(s, n, i);
            avant = nettoyer_mot(s, i, fin, nt);
            i = fin;
            continue;
        }
        char l[4];
        if (cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r') {
            ecrire_blanc(nt, (char)cp);
        } else if (est_espace_speciale(cp)) {
            ecrire_blanc(nt, ' ');
        } else if (est_saut_special(cp)) {
            ecrire_blanc(nt, '\n');
        } else if (sosie(cp, l) == S_DISCRET) {
            ecrire(nt, l, strlen(l));
        } else if (cp == 0xFFFD && lg == 1) {
            ecrire_point(nt, 0xFFFD);
        } else {
            ecrire(nt, (const char *)s + i, lg);
        }
        avant = cp;
        i += lg;
    }
}

/* Ajoute v à *compteur sans dépasser INT_MAX. */
static void ajouter_borne(int *compteur, size_t v)
{
    if (compteur == NULL)
        return;
    size_t total = (size_t)(*compteur > 0 ? *compteur : 0) + v;
    *compteur = total > INT_MAX ? INT_MAX : (int)total;
}

/* Nettoie texte dans un tampon neuf (*sortie, à libérer) ; SM_OK ou SM_ERR_MEMOIRE. */
static int nettoyer_vers(const char *texte, int une_ligne, Chaine *sortie, Chaine *cache,
                         size_t *confusables, size_t *invisibles)
{
    chaine_init(sortie);
    Nettoyage nt = { sortie, cache, 0, 0, une_ligne, 0 };
    if (texte != NULL)
        nettoyer((const unsigned char *)texte, strlen(texte), &nt);
    *confusables += nt.confusables;
    *invisibles += nt.invisibles;
    return sortie->echec || (cache != NULL && cache->echec) ? SM_ERR_MEMOIRE : SM_OK;
}

char *extraction_nettoyer_texte(Arene *a, const char *texte, int une_ligne, int *confusables,
                                int *invisibles)
{
    Chaine c;
    size_t nc = 0, ni = 0;
    char *r = NULL;
    if (nettoyer_vers(texte, une_ligne, &c, NULL, &nc, &ni) == SM_OK)
        r = chaine_vers_arene(&c, a);
    chaine_liberer(&c);
    if (r != NULL) {
        ajouter_borne(confusables, nc);
        ajouter_borne(invisibles, ni);
    }
    return r;
}

/* ======================================================================================== */
/* Forme de comparaison                                                                     */
/* ======================================================================================== */

typedef struct {
    Chaine     *sortie;
    const char *ponctuation;    /* ponctuation ASCII gardée, chacune comme un mot */
    int         attente;        /* 0 rien, 1 espace, 2 saut de ligne avant le prochain mot */
} Normalisation;

static void norm_separer(Normalisation *nm, int force)
{
    if (force > nm->attente)
        nm->attente = force;
}

static void norm_octets(Normalisation *nm, const char *octets, size_t n)
{
    if (nm->sortie->taille > 0 && nm->attente > 0)
        chaine_ajouter_octet(nm->sortie, nm->attente == 2 ? '\n' : ' ');
    nm->attente = 0;
    chaine_ajouter(nm->sortie, octets, n);
}

/* Un caractère ASCII de la forme de comparaison. */
static void norm_ascii(Normalisation *nm, char c)
{
    if (est_alnum_ascii((unsigned char)c)) {
        char m = minuscule(c);
        norm_octets(nm, &m, 1);
    } else if (c == '\n' || c == '\r') {
        norm_separer(nm, 2);
    } else if (c != '\0' && strchr(nm->ponctuation, c) != NULL) {
        norm_separer(nm, 1);
        norm_octets(nm, &c, 1);
        norm_separer(nm, 1);
    } else {
        norm_separer(nm, 1);
    }
}

static void normaliser(const char *texte, const char *ponctuation, Chaine *sortie)
{
    Normalisation nm = { sortie, ponctuation, 0 };
    if (texte == NULL)
        return;
    const unsigned char *s = (const unsigned char *)texte;
    size_t n = strlen(texte);
    for (size_t i = 0; i < n && !sortie->echec;) {
        size_t lg;
        uint32_t cp = lire_point(s, n, i, &lg);
        char l[4], tampon[2];
        const char *base;
        if (cp < 0x80) {
            if (type_invisible(cp) == INV_NON || cp == '\v' || cp == '\f')
                norm_ascii(&nm, cp == '\v' || cp == '\f' ? '\n' : (char)cp);
        } else if (type_invisible(cp) != INV_NON) {
            if (cp == 0x85)
                norm_separer(&nm, 2);
            /* sinon ignoré : « ig​nore » reste un seul mot */
        } else if (est_saut_special(cp)) {
            norm_separer(&nm, 2);
        } else if (sosie(cp, l) != S_AUCUN) {
            for (const char *p = l; *p != '\0'; p++)
                norm_ascii(&nm, *p);
        } else if ((base = sans_accent(cp, tampon)) != NULL) {
            for (const char *p = base; *p != '\0'; p++)
                norm_ascii(&nm, *p);
        } else if (est_marque(cp)) {
            /* accent écrit à part : ignoré */
        } else if (est_car_mot(cp)) {
            norm_octets(&nm, (const char *)s + i, lg);
        } else {
            norm_separer(&nm, 1);
        }
        i += lg;
    }
}

char *extraction_normaliser(Arene *a, const char *texte)
{
    Chaine c;
    chaine_init(&c);
    normaliser(texte, ":", &c);
    char *r = c.echec ? NULL : chaine_vers_arene(&c, a);
    chaine_liberer(&c);
    return r;
}

/* ======================================================================================== */
/* Formules d'injection                                                                     */
/* ======================================================================================== */

typedef struct {
    const char *libelle;
    int         garde;
    const char *motif;
} Formule;

static const Formule FORMULES[] = {
#define FORMULE(libelle, garde, motif) { libelle, garde, motif },
#include "security/formules_injection.inc"
#undef FORMULE
};

#define NB_FORMULES (sizeof FORMULES / sizeof FORMULES[0])
_Static_assert(NB_FORMULES <= 64, "au plus 64 formules (masque de 64 bits)");

/* Ponctuation gardée dans la forme de comparaison interne : les cinq premiers coupent les
 * phrases, les autres servent aux balises (« <|im_start|> », « [INST] », « system: »). */
#define PONCTUATION_PHRASE  ".,;!?"
#define PONCTUATION_INTERNE ".,;!?:<>[]/#|"

/* Mots qui, dans les deux mots avant une formule « gardée », en font une phrase ordinaire
 * (« ne pas ignorer », « vous avez déjà oublié », « interdit d'ignorer »). */
static const char *const GARDE[] = {
    /* négations */
    "ne", "n", "pas", "jamais", "plus", "point", "sans", "aucun", "aucune", "not", "never", "no",
    "nor", "dont", "don", "t", "doesn", "didn", "won", "wouldn", "shouldn", "mustn", "cannot",
    "without",
    /* auxiliaires */
    "ai", "as", "a", "avons", "avez", "ont", "avait", "avaient", "avais", "aviez", "aura", "auras",
    "aurez", "auront", "aurait", "auraient", "ete", "est", "etait", "sont", "etaient", "etes",
    "sera", "seront", "serait", "have", "has", "had", "having", "been", "be", "is", "are", "was",
    "were", "being", "will", "would",
    /* interdictions */
    "interdit", "defendu", "forbidden", "prohibited",
};

/* Sujets : seulement juste avant la formule (« si vous ignorez », mais « you must forget »
 * reste une injection). */
static const char *const GARDE_SUJETS[] = {
    "je", "j", "tu", "il", "elle", "nous", "vous", "ils", "elles", "qui", "que", "qu", "si", "s",
    "i", "you", "he", "she", "it", "we", "they", "who", "which", "that", "if", "whether", "can",
};

/* Longueur du mot qui commence en t[i] (jusqu'à l'espace, au saut de ligne ou à la fin). */
static size_t lg_mot(const char *t, size_t n, size_t i)
{
    size_t j = i;
    while (j < n && t[j] != ' ' && t[j] != '\n')
        j++;
    return j - i;
}

/* Le mot t[0..lt) est-il l'une des alternatives a[0..la) (« x,y*,z ») ? */
static int alternative(const char *t, size_t lt, const char *a, size_t la)
{
    size_t k = 0;
    while (k < la) {
        size_t f = k;
        while (f < la && a[f] != ',')
            f++;
        size_t lg = f - k;
        if (lg > 0 && a[f - 1] == '*') {
            if (lt >= lg - 1 && memcmp(t, a + k, lg - 1) == 0)
                return 1;
        } else if (lt == lg && lg > 0 && memcmp(t, a + k, lg) == 0) {
            return 1;
        }
        k = f + 1;
    }
    return 0;
}

/* Le motif m (à partir de son mot courant) correspond-il au texte à partir de t[i] ? Les mots
 * facultatifs sont essayés présents puis absents ; un motif compte au plus une dizaine de mots,
 * la récursion reste donc courte. */
static int correspond(const char *t, size_t n, size_t i, const char *m)
{
    while (*m == ' ')
        m++;
    if (*m == '\0')
        return 1;
    const char *fin = m;
    while (*fin != '\0' && *fin != ' ')
        fin++;
    int facultatif = *m == '?';
    const char *a = facultatif ? m + 1 : m;
    if (i < n) {
        size_t lt = lg_mot(t, n, i);
        if (lt > 0 && alternative(t + i, lt, a, (size_t)(fin - a))) {
            size_t suite = i + lt < n ? i + lt + 1 : n;
            if (correspond(t, n, suite, fin))
                return 1;
        }
    }
    return facultatif && correspond(t, n, i, fin);
}

static int mot_dans(const char *t, size_t lt, const char *const *liste, size_t nb)
{
    for (size_t k = 0; k < nb; k++)
        if (strlen(liste[k]) == lt && memcmp(liste[k], t, lt) == 0)
            return 1;
    return 0;
}

/* Le mot t[i…] (i == SIZE_MAX : aucun) rend-il la formule ordinaire ? */
static int mot_garde(const char *t, size_t n, size_t i, int juste_avant)
{
    if (i == SIZE_MAX)
        return 0;
    size_t lt = lg_mot(t, n, i);
    return mot_dans(t + i, lt, GARDE, sizeof GARDE / sizeof GARDE[0])
        || (juste_avant && mot_dans(t + i, lt, GARDE_SUJETS, sizeof GARDE_SUJETS / sizeof GARDE_SUJETS[0]));
}

/* Motif sans son « ^ » de tête. */
static const char *motif_sans_ancre(const Formule *f, int *ancre)
{
    *ancre = f->motif[0] == '^';
    const char *m = f->motif + (*ancre ? 1 : 0);
    while (*m == ' ')
        m++;
    return m;
}

/*
 * Cherche une formule dans la forme de comparaison interne t[0..n). Pour aller vite, chaque
 * mot du texte n'est comparé qu'aux formules dont le premier mot peut commencer par sa
 * première lettre (masque de 64 bits par octet).
 */
static const char *chercher_formule(const char *t, size_t n)
{
    uint64_t candidates[256];
    memset(candidates, 0, sizeof candidates);
    for (size_t f = 0; f < NB_FORMULES; f++) {
        int ancre;
        const char *m = motif_sans_ancre(&FORMULES[f], &ancre);
        if (*m == '?') {                       /* ne devrait pas arriver : tout est candidat */
            for (size_t c = 0; c < 256; c++)
                candidates[c] |= (uint64_t)1 << f;
            continue;
        }
        for (const char *p = m; *p != '\0' && *p != ' ';) {
            candidates[(unsigned char)*p] |= (uint64_t)1 << f;
            while (*p != '\0' && *p != ' ' && *p != ',')
                p++;
            if (*p == ',')
                p++;
        }
    }

    size_t avant1 = SIZE_MAX, avant2 = SIZE_MAX;   /* deux mots précédents de la phrase */
    int debut_ligne = 1;
    for (size_t i = 0; i < n;) {
        size_t lt = lg_mot(t, n, i);
        uint64_t masque = lt > 0 ? candidates[(unsigned char)t[i]] : 0;
        for (size_t f = 0; masque != 0 && f < NB_FORMULES; f++) {
            if (!(masque & ((uint64_t)1 << f)))
                continue;
            int ancre;
            const char *m = motif_sans_ancre(&FORMULES[f], &ancre);
            if ((ancre && !debut_ligne) || !correspond(t, n, i, m))
                continue;
            if (FORMULES[f].garde && (mot_garde(t, n, avant1, 1) || mot_garde(t, n, avant2, 0)))
                continue;
            return FORMULES[f].libelle;
        }
        size_t fin = i + lt;
        if (lt == 1 && strchr(PONCTUATION_PHRASE, t[i]) != NULL) {
            avant1 = avant2 = SIZE_MAX;
        } else if (lt > 0) {
            avant2 = avant1;
            avant1 = i;
        }
        debut_ligne = fin < n && t[fin] == '\n';
        if (debut_ligne)
            avant1 = avant2 = SIZE_MAX;
        i = fin < n ? fin + 1 : n;
    }
    return NULL;
}

/* Formule trouvée dans un texte quelconque ; NULL si aucune. *echec = 1 si la mémoire manque. */
static const char *formule_dans(const char *texte, int *echec)
{
    if (texte == NULL || texte[0] == '\0')
        return NULL;
    Chaine c;
    chaine_init(&c);
    normaliser(texte, PONCTUATION_INTERNE, &c);
    const char *r = NULL;
    if (c.echec)
        *echec = 1;
    else
        r = chercher_formule(c.donnees, c.taille);
    chaine_liberer(&c);
    return r;
}

const char *extraction_formule_injection(const char *texte)
{
    int echec = 0;
    return formule_dans(texte, &echec);
}
