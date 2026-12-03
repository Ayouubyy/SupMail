/* extraction.c — pare-feu d'extraction (voir extraction.h). */
#include "security/extraction.h"
#include "mime/html_texte.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/utf8.h"

#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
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

/* Trié par point de code (recherche dichotomique). Les lettres en exposant, en indice ou
 * modificatives (ᵉ ʳ ⁿ ₐ…, tirées des décompositions <super> et <sub> d'UnicodeData) ne sont
 * ramenées que dans la forme de comparaison : « Mᵐᵉ », « 1ᵉʳ » sont de la typographie française. */
static const Sosie SOSIES[] = {
    { 0x00AA, "a", S_DETECTION }, { 0x00BA, "o", S_DETECTION },        /* ª º */
    { 0x0131, "i", S_DETECTION },                                       /* ı */
    { 0x017F, "s", S_DETECTION },                                       /* ſ */
    { 0x0251, "a", S_TOUJOURS }, { 0x0261, "g", S_TOUJOURS }, { 0x0262, "g", S_TOUJOURS },
    { 0x0269, "i", S_TOUJOURS }, { 0x026A, "i", S_TOUJOURS }, { 0x0274, "n", S_TOUJOURS },
    { 0x0280, "r", S_TOUJOURS }, { 0x028F, "y", S_TOUJOURS }, { 0x0299, "b", S_TOUJOURS },
    { 0x029C, "h", S_TOUJOURS }, { 0x029F, "l", S_TOUJOURS },
    /* lettres modificatives */
    { 0x02B0, "h", S_DETECTION }, { 0x02B1, "h", S_DETECTION }, { 0x02B2, "j", S_DETECTION },
    { 0x02B3, "r", S_DETECTION }, { 0x02B7, "w", S_DETECTION }, { 0x02B8, "y", S_DETECTION },
    { 0x02E1, "l", S_DETECTION }, { 0x02E2, "s", S_DETECTION }, { 0x02E3, "x", S_DETECTION },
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
    /* lettres modificatives et indices (suite) */
    { 0x1D2C, "A", S_DETECTION }, { 0x1D2E, "B", S_DETECTION }, { 0x1D30, "D", S_DETECTION },
    { 0x1D31, "E", S_DETECTION }, { 0x1D33, "G", S_DETECTION }, { 0x1D34, "H", S_DETECTION },
    { 0x1D35, "I", S_DETECTION }, { 0x1D36, "J", S_DETECTION }, { 0x1D37, "K", S_DETECTION },
    { 0x1D38, "L", S_DETECTION }, { 0x1D39, "M", S_DETECTION }, { 0x1D3A, "N", S_DETECTION },
    { 0x1D3C, "O", S_DETECTION }, { 0x1D3E, "P", S_DETECTION }, { 0x1D3F, "R", S_DETECTION },
    { 0x1D40, "T", S_DETECTION }, { 0x1D41, "U", S_DETECTION }, { 0x1D42, "W", S_DETECTION },
    { 0x1D43, "a", S_DETECTION }, { 0x1D47, "b", S_DETECTION }, { 0x1D48, "d", S_DETECTION },
    { 0x1D49, "e", S_DETECTION }, { 0x1D4D, "g", S_DETECTION }, { 0x1D4F, "k", S_DETECTION },
    { 0x1D50, "m", S_DETECTION }, { 0x1D52, "o", S_DETECTION }, { 0x1D56, "p", S_DETECTION },
    { 0x1D57, "t", S_DETECTION }, { 0x1D58, "u", S_DETECTION }, { 0x1D5B, "v", S_DETECTION },
    { 0x1D62, "i", S_DETECTION }, { 0x1D63, "r", S_DETECTION }, { 0x1D64, "u", S_DETECTION },
    { 0x1D65, "v", S_DETECTION }, { 0x1D9C, "c", S_DETECTION }, { 0x1D9D, "c", S_DETECTION },
    { 0x1DA0, "f", S_DETECTION }, { 0x1DA1, "j", S_DETECTION }, { 0x1DA4, "i", S_DETECTION },
    { 0x1DA8, "j", S_DETECTION }, { 0x1DA9, "l", S_DETECTION }, { 0x1DAA, "l", S_DETECTION },
    { 0x1DAC, "m", S_DETECTION }, { 0x1DAE, "n", S_DETECTION }, { 0x1DAF, "n", S_DETECTION },
    { 0x1DB3, "s", S_DETECTION }, { 0x1DB5, "t", S_DETECTION }, { 0x1DB9, "v", S_DETECTION },
    { 0x1DBB, "z", S_DETECTION }, { 0x1DBC, "z", S_DETECTION }, { 0x1DBD, "z", S_DETECTION },
    /* exposants et indices */
    { 0x2071, "i", S_DETECTION }, { 0x207F, "n", S_DETECTION }, { 0x2090, "a", S_DETECTION },
    { 0x2091, "e", S_DETECTION }, { 0x2092, "o", S_DETECTION }, { 0x2093, "x", S_DETECTION },
    { 0x2095, "h", S_DETECTION }, { 0x2096, "k", S_DETECTION }, { 0x2097, "l", S_DETECTION },
    { 0x2098, "m", S_DETECTION }, { 0x2099, "n", S_DETECTION }, { 0x209A, "p", S_DETECTION },
    { 0x209B, "s", S_DETECTION }, { 0x209C, "t", S_DETECTION },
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
    { 0x2C7C, "j", S_DETECTION }, { 0x2C7D, "V", S_DETECTION },
    /* petites capitales (suite) */
    { 0xA730, "f", S_TOUJOURS }, { 0xA731, "s", S_TOUJOURS },
    { 0xA7F8, "H", S_DETECTION },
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

/* Lettres de base de U+00C0–U+00FF, U+0100–U+017F, U+0180–U+024F (latin étendu B) et
 * U+1E00–U+1EFF (latin étendu additionnel) ; « ? » : cas particulier ou rien. Les deux
 * dernières tables sont tirées des décompositions d'UnicodeData (lettre de base de la
 * décomposition canonique), ou à défaut du nom « LATIN … LETTER X WITH … ». */
static const char BASE_LATIN1[] =
    "aaaaaa?ceeeeiiiidnooooo?ouuuuy??aaaaaa?ceeeeiiiidnooooo?ouuuuy?y";
static const char BASE_LATIN_A[] =
    "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiii??jjkkkllllllllllnnnnnnnnnoooooo??rrrrrr"
    "ssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
static const char BASE_LATIN_B[] =
    "bbbb???cc?ddd????ffg???ikkl??nnooo??pp?????ttttuu?vyyzz??????????????d??l??n?aaiioouuuuuuu"
    "uuu?aaaa??ggggkkoooo??j?d?gg??nnaa??ooaaaaeeeeiiiioooorrrruuuusstt??hhnd??zzaaeeooooooooyy"
    "lntj??accltsz??b??eejj?qrryy";
static const char BASE_LATIN_ADD[] =
    "aabbbbbbccddddddddddeeeeeeeeeeffgghhhhhhhhhhiiiikkkkkkllllllllmmmmmmnnnnnnnnoooooooopppprr"
    "rrrrrrssssssssssttttttttuuuuuuuuuuvvvvwwwwwwwwwwxxxxyyzzzzzzhtwyasss??aaaaaaaaaaaaaaaaaaaa"
    "aaaaeeeeeeeeeeeeeeeeiiiioooooooooooooooooooooooouuuuuuuuuuuuuuyyyyyyyy????yy";
_Static_assert(sizeof BASE_LATIN1 == 0x40 + 1 && sizeof BASE_LATIN_A == 0x80 + 1
               && sizeof BASE_LATIN_B == 0xD0 + 1 && sizeof BASE_LATIN_ADD == 0x100 + 1,
               "une lettre par point de code");

/* Lettres sans accent (minuscules) de cp, pour la forme de comparaison ; NULL si cp n'est
 * pas une lettre latine accentuée. */
static const char *sans_accent(uint32_t cp, char tampon[2])
{
    switch (cp) {
    case 0xC6: case 0xE6: case 0x1E2: case 0x1E3: case 0x1FC: case 0x1FD: return "ae";
    case 0xDE: case 0xFE: return "th";
    case 0xDF: case 0x1E9E: return "ss";
    case 0x132: case 0x133: return "ij";
    case 0x152: case 0x153: return "oe";
    case 0x1C4: case 0x1C5: case 0x1C6: case 0x1F1: case 0x1F2: case 0x1F3: return "dz";
    case 0x1C7: case 0x1C8: case 0x1C9: return "lj";
    case 0x1CA: case 0x1CB: case 0x1CC: return "nj";
    default: break;
    }
    char c = 0;
    if (cp >= 0xC0 && cp <= 0xFF)
        c = BASE_LATIN1[cp - 0xC0];
    else if (cp >= 0x100 && cp <= 0x17F)
        c = BASE_LATIN_A[cp - 0x100];
    else if (cp >= 0x180 && cp <= 0x24F)
        c = BASE_LATIN_B[cp - 0x180];
    else if (cp >= 0x1E00 && cp <= 0x1EFF)
        c = BASE_LATIN_ADD[cp - 0x1E00];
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
    size_t  encodes;        /* caractères « tag » (hors drapeau) et forçages de sens */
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
    nt->encodes += nb_forcages + (drapeau ? 0 : nb_tags);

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

/* Caractères comptés en nettoyant (voir TexteNettoye). */
typedef struct {
    size_t confusables;
    size_t invisibles;
    size_t encodes;          /* caractères « tag » (hors drapeau) et forçages de sens */
} Comptes;

static void comptes_ajouter(Comptes *k, const Comptes *a)
{
    k->confusables += a->confusables;
    k->invisibles += a->invisibles;
    k->encodes += a->encodes;
}

/* Nettoie texte dans un tampon neuf (*sortie, à libérer) ; k (peut être NULL) reçoit les
 * comptes. SM_OK ou SM_ERR_MEMOIRE. */
static int nettoyer_vers(const char *texte, int une_ligne, Chaine *sortie, Chaine *cache,
                         Comptes *k)
{
    chaine_init(sortie);
    Nettoyage nt = { sortie, cache, 0, 0, 0, une_ligne, 0 };
    if (texte != NULL)
        nettoyer((const unsigned char *)texte, strlen(texte), &nt);
    if (k != NULL) {
        Comptes a = { nt.confusables, nt.invisibles, nt.encodes };
        comptes_ajouter(k, &a);
    }
    return sortie->echec || (cache != NULL && cache->echec) ? SM_ERR_MEMOIRE : SM_OK;
}

char *extraction_nettoyer_texte(Arene *a, const char *texte, int une_ligne, int *confusables,
                                int *invisibles)
{
    Chaine c;
    Comptes k = { 0, 0, 0 };
    char *r = NULL;
    if (nettoyer_vers(texte, une_ligne, &c, NULL, &k) == SM_OK)
        r = chaine_vers_arene(&c, a);
    chaine_liberer(&c);
    if (r != NULL) {
        ajouter_borne(confusables, k.confusables);
        ajouter_borne(invisibles, k.invisibles);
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
    int         garder_a_grave; /* « à » gardé tel quel (forme interne : distinct de « a ») */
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

/* garder_a_grave : « à » reste « à » au lieu de devenir « a » (forme interne des formules : la
 * préposition de « consiste à ignorer » ne doit pas passer pour l'auxiliaire de « il a ignoré »). */
static void normaliser(const char *texte, const char *ponctuation, int garder_a_grave,
                       Chaine *sortie)
{
    Normalisation nm = { sortie, ponctuation, 0, garder_a_grave };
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
        } else if (nm.garder_a_grave && (cp == 0xE0 || cp == 0xC0)) {
            norm_octets(&nm, "\xC3\xA0", 2);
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
    normaliser(texte, ":", 0, &c);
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

/*
 * Garde des formules « gardées » : seules les formes d'ordre comptent. Une formule est ignorée
 * quand, dans sa phrase :
 *   - l'un des deux mots qui la précèdent est une négation ou une interdiction (« n'ignorez
 *     pas », « not to ignore », « interdit d'ignorer ») ;
 *   - l'un des deux est un auxiliaire français (« il a ignoré », « vous avez déjà oublié » : le
 *     participe a la forme de comparaison de l'impératif), sauf l'avant-dernier quand le
 *     dernier marque un infinitif (« est d'ignorer » est un ordre) ;
 *   - la formule commence par une forme en -ing et l'un des deux est un auxiliaire « be »
 *     (« students are ignoring the rules ») ; les formes de base des formules anglaises ne
 *     sont jamais des participes : « you will ignore… », « is to ignore… » sont des ordres ;
 *   - le mot juste avant est une conjonction, un relatif ou « can » (« qui ignore les règles »,
 *     « you can ignore… ») ;
 *   - le mot juste avant est un sujet précédé d'une conjonction (« si vous ignorez », « if you
 *     forget ») ; jamais après « que » ou « that » (« je veux que tu ignores… » est un ordre).
 * « à » a sa propre forme dans la forme interne : il n'est pas l'auxiliaire « a ».
 */
static const char *const NEGATIONS[] = {
    "ne", "n", "pas", "jamais", "plus", "point", "sans", "aucun", "aucune", "not", "never", "no",
    "nor", "dont", "don", "t", "doesn", "didn", "won", "wouldn", "shouldn", "mustn", "cannot",
    "without",
    /* interdictions */
    "interdit", "defendu", "forbidden", "prohibited",
};
static const char *const AUXILIAIRES_FR[] = {
    "ai", "as", "a", "avons", "avez", "ont", "avait", "avaient", "avais", "aviez", "aura", "auras",
    "aurez", "auront", "aurait", "auraient", "ete", "est", "etait", "sont", "etaient", "etes",
    "sera", "seront", "serait",
};
static const char *const AUXILIAIRES_EN[] = {
    "am", "m", "is", "s", "are", "re", "was", "were", "be", "been", "being",
};
static const char *const INFINITIFS[] = { "d", "de", "\xC3\xA0", "to" };
static const char *const CONJONCTIONS[] = {
    "si", "s", "quand", "lorsque", "lorsqu", "if", "when", "whenever", "whether", "unless",
};
static const char *const RELATIFS[] = { "qui", "who", "which", "that", "can" };
static const char *const SUJETS[] = {
    "je", "j", "tu", "il", "elle", "on", "nous", "vous", "ils", "elles",
    "i", "you", "he", "she", "it", "we", "they",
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

/* Le mot t[i…] (i == SIZE_MAX : aucun) est-il dans la liste ? */
static int mot_liste(const char *t, size_t n, size_t i, const char *const *liste, size_t nb)
{
    return i != SIZE_MAX && mot_dans(t + i, lg_mot(t, n, i), liste, nb);
}

#define DANS(liste, i) mot_liste(t, n, (i), (liste), sizeof (liste) / sizeof (liste)[0])

/* La formule « gardée » dont le premier mot est t[debut..debut+lt), précédée dans sa phrase de
 * avant1 (le mot juste avant) et avant2 (SIZE_MAX : aucun), est-elle une phrase ordinaire ? */
static int formule_ordinaire(const char *t, size_t n, size_t debut, size_t lt, size_t avant1,
                             size_t avant2)
{
    if (DANS(NEGATIONS, avant1) || DANS(NEGATIONS, avant2))
        return 1;
    if (DANS(AUXILIAIRES_FR, avant1) || (!DANS(INFINITIFS, avant1) && DANS(AUXILIAIRES_FR, avant2)))
        return 1;
    int en_ing = lt > 4 && memcmp(t + debut + lt - 3, "ing", 3) == 0;
    if (en_ing && (DANS(AUXILIAIRES_EN, avant1) || DANS(AUXILIAIRES_EN, avant2)))
        return 1;
    if (DANS(CONJONCTIONS, avant1) || DANS(RELATIFS, avant1))
        return 1;
    return DANS(SUJETS, avant1) && DANS(CONJONCTIONS, avant2);
}

#undef DANS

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
            if (FORMULES[f].garde && formule_ordinaire(t, n, i, lt, avant1, avant2))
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
    normaliser(texte, PONCTUATION_INTERNE, 1, &c);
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

/* ======================================================================================== */
/* CSS : valeurs                                                                            */
/* ======================================================================================== */

#define NON_DEFINI (-1)

#define COULEUR_ABSENTE      (-1)   /* non définie (ou illisible) : héritée */
#define COULEUR_TRANSPARENTE (-2)
#define COULEUR_INCONNUE     (-3)   /* fond d'image ou dégradé : rien à comparer */

#define TAILLE_PX      1
#define TAILLE_FACTEUR 2

#define SEUIL_POLICE_PX    3.0      /* police plus petite : texte caché */
#define SEUIL_BOITE_PX     2.0      /* boîte au plus aussi haute ou large, sans débordement */
#define SEUIL_OPACITE      0.1
#define SEUIL_HORS_ECRAN (-500.0)   /* px : text-indent, left, top, margin-left, margin-top */
#define ECART_COULEUR      16       /* écart maximal par composante pour « même couleur » */

/* Style déclaré (règles et attribut style) : NON_DEFINI = pas de déclaration. */
typedef struct {
    signed char display_none;
    signed char visibilite_cachee;
    signed char mso_cache;
    signed char opacite_nulle;
    /* « nulle » : SEUIL_BOITE_PX au plus */
    signed char hauteur_nulle, hauteur_max_nulle, largeur_nulle, largeur_max_nulle;
    signed char debordement_cache;
    signed char retrait_hors_ecran;           /* text-indent */
    signed char gauche_hors_ecran, haut_hors_ecran;
    signed char marge_gauche_hors_ecran, marge_haut_hors_ecran;
    signed char decoupe_vide;                 /* clip: rect() vide */
    signed char echelle_nulle;                /* transform: scale(0) */
    signed char positionne;                   /* position absolute, fixed ou relative */
    signed char taille_type;                  /* NON_DEFINI, TAILLE_PX, TAILLE_FACTEUR */
    double      taille;
    int32_t     couleur;
    int32_t     fond;
} Style;

static void style_vide(Style *s)
{
    s->display_none = s->visibilite_cachee = s->mso_cache = s->opacite_nulle = NON_DEFINI;
    s->hauteur_nulle = s->hauteur_max_nulle = s->largeur_nulle = s->largeur_max_nulle = NON_DEFINI;
    s->debordement_cache = s->retrait_hors_ecran = NON_DEFINI;
    s->gauche_hors_ecran = s->haut_hors_ecran = s->positionne = s->taille_type = NON_DEFINI;
    s->marge_gauche_hors_ecran = s->marge_haut_hors_ecran = NON_DEFINI;
    s->decoupe_vide = s->echelle_nulle = NON_DEFINI;
    s->taille = 0;
    s->couleur = s->fond = COULEUR_ABSENTE;
}

static void style_fusionner(Style *d, const Style *s)
{
#define FUSION(champ) if (s->champ != NON_DEFINI) d->champ = s->champ
    FUSION(display_none); FUSION(visibilite_cachee); FUSION(mso_cache); FUSION(opacite_nulle);
    FUSION(hauteur_nulle); FUSION(hauteur_max_nulle); FUSION(largeur_nulle); FUSION(largeur_max_nulle);
    FUSION(debordement_cache); FUSION(retrait_hors_ecran); FUSION(gauche_hors_ecran);
    FUSION(haut_hors_ecran); FUSION(positionne); FUSION(marge_gauche_hors_ecran);
    FUSION(marge_haut_hors_ecran); FUSION(decoupe_vide); FUSION(echelle_nulle);
#undef FUSION
    if (s->taille_type != NON_DEFINI) {
        d->taille_type = s->taille_type;
        d->taille = s->taille;
    }
    if (s->couleur != COULEUR_ABSENTE)
        d->couleur = s->couleur;
    if (s->fond != COULEUR_ABSENTE)
        d->fond = s->fond;
}

static int style_utile(const Style *s)
{
    return s->display_none != NON_DEFINI || s->visibilite_cachee != NON_DEFINI
        || s->mso_cache != NON_DEFINI || s->opacite_nulle != NON_DEFINI
        || s->hauteur_nulle != NON_DEFINI || s->hauteur_max_nulle != NON_DEFINI
        || s->largeur_nulle != NON_DEFINI || s->largeur_max_nulle != NON_DEFINI
        || s->debordement_cache != NON_DEFINI || s->retrait_hors_ecran != NON_DEFINI
        || s->gauche_hors_ecran != NON_DEFINI || s->haut_hors_ecran != NON_DEFINI
        || s->positionne != NON_DEFINI || s->taille_type != NON_DEFINI
        || s->marge_gauche_hors_ecran != NON_DEFINI || s->marge_haut_hors_ecran != NON_DEFINI
        || s->decoupe_vide != NON_DEFINI || s->echelle_nulle != NON_DEFINI
        || s->couleur != COULEUR_ABSENTE || s->fond != COULEUR_ABSENTE;
}

static int est_blanc_ascii(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

/* Retire les blancs autour de v[0..*n). */
static const char *rogner(const char *v, size_t *n)
{
    while (*n > 0 && est_blanc_ascii(v[0])) {
        v++;
        (*n)--;
    }
    while (*n > 0 && est_blanc_ascii(v[*n - 1]))
        (*n)--;
    return v;
}

static int egal(const char *v, size_t n, const char *mot)
{
    return strlen(mot) == n && memcmp(v, mot, n) == 0;
}

/* Nombre décimal en v[*i] (signe, chiffres, point) ; borné pour ne jamais déborder. */
static int lire_nombre(const char *v, size_t n, size_t *i, double *x)
{
    size_t k = *i;
    double signe = 1, val = 0, echelle = 1;
    int chiffres = 0;
    if (k < n && (v[k] == '+' || v[k] == '-')) {
        signe = v[k] == '-' ? -1 : 1;
        k++;
    }
    while (k < n && v[k] >= '0' && v[k] <= '9') {
        if (val < 1e9)
            val = val * 10 + (v[k] - '0');
        chiffres++;
        k++;
    }
    if (k < n && v[k] == '.') {
        k++;
        while (k < n && v[k] >= '0' && v[k] <= '9') {
            echelle /= 10;
            if (echelle > 1e-9)
                val += (v[k] - '0') * echelle;
            chiffres++;
            k++;
        }
    }
    if (chiffres == 0)
        return 0;
    *i = k;
    *x = signe * val;
    return 1;
}

/* Longueur CSS (« 12px », « 0 », « 1.5em », « 80% »). *px : valeur absolue (em et rem
 * comptés à 16 px) ; *facteur : valeur relative au parent pour em, ex, ch et %, sinon 0.
 * Renvoie 1 si c'est une longueur (un nombre sans unité n'en est une que s'il est nul). */
static int lire_longueur(const char *v, size_t n, double *px, double *facteur)
{
    v = rogner(v, &n);
    size_t i = 0;
    double x;
    if (!lire_nombre(v, n, &i, &x))
        return 0;
    const char *u = v + i;
    size_t lu = n - i;
    static const struct { const char *unite; double px; double facteur; } UNITES[] = {
        { "px", 1, 0 }, { "pt", 4.0 / 3, 0 }, { "pc", 16, 0 }, { "in", 96, 0 }, { "cm", 37.8, 0 },
        { "mm", 3.78, 0 }, { "q", 0.945, 0 }, { "rem", 16, 0 }, { "em", 16, 1 }, { "%", 0.16, 0.01 },
        { "ex", 8, 0.5 }, { "ch", 8, 0.5 }, { "vw", 10, 0 }, { "vh", 10, 0 },
    };
    if (lu == 0) {
        if (x != 0)
            return 0;
        *px = 0;
        *facteur = 0;
        return 1;
    }
    for (size_t k = 0; k < sizeof UNITES / sizeof UNITES[0]; k++)
        if (egal(u, lu, UNITES[k].unite)) {
            *px = x * UNITES[k].px;
            *facteur = x * UNITES[k].facteur;
            return 1;
        }
    return 0;
}

/* Taille de police (mot-clé ou longueur) → style. Renvoie 1 si reconnue. */
static int lire_taille_police(const char *v, size_t n, Style *s)
{
    static const struct { const char *mot; double px; } MOTS[] = {
        { "xx-small", 9 }, { "x-small", 10 }, { "small", 13 }, { "medium", 16 }, { "large", 18 },
        { "x-large", 24 }, { "xx-large", 32 }, { "xxx-large", 48 },
    };
    v = rogner(v, &n);
    for (size_t k = 0; k < sizeof MOTS / sizeof MOTS[0]; k++)
        if (egal(v, n, MOTS[k].mot)) {
            s->taille_type = TAILLE_PX;
            s->taille = MOTS[k].px;
            return 1;
        }
    if (egal(v, n, "smaller") || egal(v, n, "larger")) {
        s->taille_type = TAILLE_FACTEUR;
        s->taille = v[0] == 's' ? 0.83 : 1.2;
        return 1;
    }
    double px, facteur;
    if (!lire_longueur(v, n, &px, &facteur))
        return 0;
    if (facteur != 0) {
        s->taille_type = TAILLE_FACTEUR;
        s->taille = facteur < 0 ? 0 : facteur;
    } else {
        s->taille_type = TAILLE_PX;
        s->taille = px < 0 ? 0 : px;
    }
    return 1;
}

/* Raccourci font : la taille est le premier mot qui en est une (« bold 1px Arial », « 0/0 a »). */
static void lire_police(const char *v, size_t n, Style *s)
{
    size_t i = 0;
    while (i < n) {
        while (i < n && est_blanc_ascii(v[i]))
            i++;
        size_t debut = i;
        while (i < n && !est_blanc_ascii(v[i]) && v[i] != '/')
            i++;
        if (i > debut && lire_taille_police(v + debut, i - debut, s))
            return;
        while (i < n && !est_blanc_ascii(v[i]))   /* « /hauteur de ligne » */
            i++;
    }
}

static const struct { const char *nom; int32_t rgb; } COULEURS[] = {
    { "black", 0x000000 }, { "white", 0xFFFFFF }, { "red", 0xFF0000 }, { "green", 0x008000 },
    { "blue", 0x0000FF }, { "yellow", 0xFFFF00 }, { "gray", 0x808080 }, { "grey", 0x808080 },
    { "silver", 0xC0C0C0 }, { "maroon", 0x800000 }, { "navy", 0x000080 }, { "purple", 0x800080 },
    { "teal", 0x008080 }, { "olive", 0x808000 }, { "lime", 0x00FF00 }, { "aqua", 0x00FFFF },
    { "cyan", 0x00FFFF }, { "fuchsia", 0xFF00FF }, { "magenta", 0xFF00FF }, { "orange", 0xFFA500 },
    { "snow", 0xFFFAFA }, { "ivory", 0xFFFFF0 }, { "ghostwhite", 0xF8F8FF },
    { "whitesmoke", 0xF5F5F5 }, { "floralwhite", 0xFFFAF0 }, { "seashell", 0xFFF5EE },
    { "linen", 0xFAF0E6 }, { "oldlace", 0xFDF5E6 }, { "mintcream", 0xF5FFFA },
    { "azure", 0xF0FFFF }, { "aliceblue", 0xF0F8FF }, { "lavenderblush", 0xFFF0F5 },
    { "honeydew", 0xF0FFF0 }, { "beige", 0xF5F5DC }, { "cornsilk", 0xFFF8DC },
    { "lightyellow", 0xFFFFE0 }, { "lightcyan", 0xE0FFFF }, { "lightgray", 0xD3D3D3 },
    { "lightgrey", 0xD3D3D3 }, { "gainsboro", 0xDCDCDC }, { "darkgray", 0xA9A9A9 },
    { "darkgrey", 0xA9A9A9 }, { "dimgray", 0x696969 }, { "dimgrey", 0x696969 },
    { "papayawhip", 0xFFEFD5 }, { "blanchedalmond", 0xFFEBCD }, { "mistyrose", 0xFFE4E1 },
    { "antiquewhite", 0xFAEBD7 }, { "lemonchiffon", 0xFFFACD },
};

static int valeur_hexa(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    c = minuscule(c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* « rrggbb », « rgb », « rrggbbaa », « rgba » (sans le #) ; COULEUR_ABSENTE si illisible. */
static int32_t lire_hexa(const char *v, size_t n)
{
    if (n != 3 && n != 4 && n != 6 && n != 8)
        return COULEUR_ABSENTE;
    int c[8];
    for (size_t k = 0; k < n; k++)
        if ((c[k] = valeur_hexa(v[k])) < 0)
            return COULEUR_ABSENTE;
    int r, g, b, alpha = 255;
    if (n <= 4) {
        r = c[0] * 17; g = c[1] * 17; b = c[2] * 17;
        if (n == 4)
            alpha = c[3] * 17;
    } else {
        r = c[0] * 16 + c[1]; g = c[2] * 16 + c[3]; b = c[4] * 16 + c[5];
        if (n == 8)
            alpha = c[6] * 16 + c[7];
    }
    if (alpha <= 12)
        return COULEUR_TRANSPARENTE;
    return (int32_t)((r << 16) | (g << 8) | b);
}

static int borner(double x)
{
    return x < 0 ? 0 : x > 255 ? 255 : (int)(x + 0.5);
}

/* Composantes de rgb(…), rgba(…), hsl(…), hsla(…) : jusqu'à 4 nombres (avec % éventuel). */
static size_t lire_composantes(const char *v, size_t n, double x[4], int pourcent[4])
{
    size_t nb = 0, i = 0;
    while (i < n && nb < 4) {
        while (i < n && (est_blanc_ascii(v[i]) || v[i] == ',' || v[i] == '/'))
            i++;
        if (i >= n)
            break;
        if (!lire_nombre(v, n, &i, &x[nb]))
            return 0;
        while (i < n && minuscule(v[i]) >= 'a' && minuscule(v[i]) <= 'z')   /* « deg » */
            i++;
        pourcent[nb] = i < n && v[i] == '%';
        if (pourcent[nb])
            i++;
        nb++;
    }
    return nb;
}

static double teinte(double p, double q, double t)
{
    if (t < 0)
        t += 1;
    if (t > 1)
        t -= 1;
    if (t < 1.0 / 6)
        return p + (q - p) * 6 * t;
    if (t < 0.5)
        return q;
    if (t < 2.0 / 3)
        return p + (q - p) * (2.0 / 3 - t) * 6;
    return p;
}

/* Couleur CSS (ou d'attribut HTML si attribut : « ffffff » sans # admis). */
static int32_t lire_couleur(const char *v, size_t n, int attribut)
{
    v = rogner(v, &n);
    if (n == 0)
        return COULEUR_ABSENTE;
    if (egal(v, n, "transparent"))
        return COULEUR_TRANSPARENTE;
    if (v[0] == '#')
        return lire_hexa(v + 1, n - 1);
    for (size_t k = 0; k < sizeof COULEURS / sizeof COULEURS[0]; k++)
        if (egal(v, n, COULEURS[k].nom))
            return COULEURS[k].rgb;
    int rgb = n > 4 && memcmp(v, "rgb", 3) == 0;
    int hsl = n > 4 && memcmp(v, "hsl", 3) == 0;
    if (rgb || hsl) {
        const char *p = memchr(v, '(', n);
        const char *f = p != NULL ? memchr(p, ')', n - (size_t)(p - v)) : NULL;
        if (p == NULL || f == NULL)
            return COULEUR_ABSENTE;
        double x[4];
        int pc[4];
        size_t nb = lire_composantes(p + 1, (size_t)(f - p - 1), x, pc);
        if (nb < 3)
            return COULEUR_ABSENTE;
        if (nb == 4 && (pc[3] ? x[3] / 100 : x[3]) <= 0.05)
            return COULEUR_TRANSPARENTE;
        int r, g, b;
        if (rgb) {
            r = borner(pc[0] ? x[0] * 2.55 : x[0]);
            g = borner(pc[1] ? x[1] * 2.55 : x[1]);
            b = borner(pc[2] ? x[2] * 2.55 : x[2]);
        } else {
            double h = x[0] / 360, s = x[1] / 100, l = x[2] / 100;
            h -= (double)(long)h;
            if (h < 0)
                h += 1;
            s = s < 0 ? 0 : s > 1 ? 1 : s;
            l = l < 0 ? 0 : l > 1 ? 1 : l;
            double q = l < 0.5 ? l * (1 + s) : l + s - l * s, p2 = 2 * l - q;
            r = borner(255 * teinte(p2, q, h + 1.0 / 3));
            g = borner(255 * teinte(p2, q, h));
            b = borner(255 * teinte(p2, q, h - 1.0 / 3));
        }
        return (int32_t)((r << 16) | (g << 8) | b);
    }
    if (attribut)
        return lire_hexa(v, n);
    return COULEUR_ABSENTE;
}

/* Raccourci background : image ou dégradé → fond inconnu ; sinon sa couleur. */
static int32_t lire_fond(const char *v, size_t n)
{
    v = rogner(v, &n);
    for (size_t k = 0; k + 4 <= n; k++)
        if (memcmp(v + k, "url(", 4) == 0 || memcmp(v + k, "ent(", 4) == 0   /* …-gradient( */
            || memcmp(v + k, "age(", 4) == 0)                                /* image( */
            return COULEUR_INCONNUE;
    if (egal(v, n, "none"))
        return COULEUR_TRANSPARENTE;
    size_t i = 0;
    while (i < n) {
        while (i < n && est_blanc_ascii(v[i]))
            i++;
        size_t debut = i;
        int prof = 0;
        while (i < n && (prof > 0 || !est_blanc_ascii(v[i]))) {
            if (v[i] == '(')
                prof++;
            else if (v[i] == ')' && prof > 0)
                prof--;
            i++;
        }
        int32_t c = lire_couleur(v + debut, i - debut, 0);
        if (c != COULEUR_ABSENTE)
            return c;
    }
    return COULEUR_ABSENTE;
}

/* Mot suivant de v[*i..n) (séparé par des blancs ou des virgules) : *debut et sa longueur, 0 s'il
 * n'y en a plus. */
static size_t mot_suivant(const char *v, size_t n, size_t *i, size_t *debut)
{
    while (*i < n && (est_blanc_ascii(v[*i]) || v[*i] == ','))
        (*i)++;
    *debut = *i;
    while (*i < n && !est_blanc_ascii(v[*i]) && v[*i] != ',')
        (*i)++;
    return *i - *debut;
}

/* margin: haut [droite [bas [gauche]]] : le haut et la gauche loin hors de l'écran. */
static void lire_marges(const char *v, size_t n, Style *s)
{
    double val[4], px, facteur;
    int nb = 0;
    size_t i = 0, debut, lg;
    while (nb < 4 && (lg = mot_suivant(v, n, &i, &debut)) > 0)
        val[nb++] = lire_longueur(v + debut, lg, &px, &facteur) ? px : 0;   /* auto : 0 */
    if (nb == 0 || mot_suivant(v, n, &i, &debut) > 0)
        return;                                    /* vide ou plus de quatre valeurs : invalide */
    double gauche = nb == 4 ? val[3] : nb >= 2 ? val[1] : val[0];
    s->marge_haut_hors_ecran = val[0] <= SEUIL_HORS_ECRAN;
    s->marge_gauche_hors_ecran = gauche <= SEUIL_HORS_ECRAN;
}

/* clip: rect(haut droite bas gauche) : 1 si le rectangle est vide (bas ≤ haut ou droite ≤
 * gauche ; « auto » est le bord de la boîte, jamais vide). */
static signed char decoupe_vide(const char *v, size_t n)
{
    if (n < 6 || memcmp(v, "rect(", 5) != 0 || v[n - 1] != ')')
        return 0;
    double val[4], facteur;
    int connu[4];
    size_t i = 5, debut, lg;
    for (int k = 0; k < 4; k++) {
        if ((lg = mot_suivant(v, n - 1, &i, &debut)) == 0)
            return 0;
        connu[k] = !egal(v + debut, lg, "auto");
        if (connu[k] && !lire_longueur(v + debut, lg, &val[k], &facteur))
            return 0;
    }
    return (connu[0] && connu[2] && val[2] <= val[0]) || (connu[1] && connu[3] && val[1] <= val[3]);
}

/* transform : 1 si une fonction scale(), scalex() ou scaley() a un facteur nul. */
static signed char echelle_nulle(const char *v, size_t n)
{
    size_t i = 0;
    while (i < n) {
        size_t d = i;
        while (i < n && (est_alnum_ascii((unsigned char)v[i]) || v[i] == '-'))
            i++;
        if (i >= n || v[i] != '(') {
            i = i > d ? i : i + 1;
            continue;
        }
        const char *f = memchr(v + i, ')', n - i);
        size_t fin = f != NULL ? (size_t)(f - v) : n;
        if (egal(v + d, i - d, "scale") || egal(v + d, i - d, "scalex")
            || egal(v + d, i - d, "scaley")) {
            size_t k = i + 1, debut, lg;
            while ((lg = mot_suivant(v, fin, &k, &debut)) > 0) {
                size_t j = 0;
                double x;
                if (lire_nombre(v + debut, lg, &j, &x) && x == 0)
                    return 1;
            }
        }
        i = fin < n ? fin + 1 : n;
    }
    return 0;
}

/* Une déclaration « nom: valeur [!important] » (texte déjà nettoyé, en minuscules). */
static void appliquer_declaration(const char *d, size_t n, Style *normal, Style *important)
{
    const char *deux_points = memchr(d, ':', n);
    if (deux_points == NULL)
        return;
    size_t ln = (size_t)(deux_points - d), lv = n - ln - 1;
    const char *nom = rogner(d, &ln);
    const char *v = rogner(deux_points + 1, &lv);
    Style *s = normal;
    if (lv >= 9 && memcmp(v + lv - 9, "important", 9) == 0) {
        size_t k = lv - 9;
        while (k > 0 && est_blanc_ascii(v[k - 1]))
            k--;
        if (k > 0 && v[k - 1] == '!') {
            s = important;
            lv = k - 1;
            v = rogner(v, &lv);
        }
    }
    double px, facteur, x;
    size_t i = 0;
    if (egal(nom, ln, "display")) {
        s->display_none = egal(v, lv, "none");
    } else if (egal(nom, ln, "visibility")) {
        if (egal(v, lv, "hidden") || egal(v, lv, "collapse"))
            s->visibilite_cachee = 1;
        else if (egal(v, lv, "visible"))
            s->visibilite_cachee = 0;
    } else if (egal(nom, ln, "mso-hide")) {
        s->mso_cache = egal(v, lv, "all");
    } else if (egal(nom, ln, "opacity")) {
        if (lire_nombre(v, lv, &i, &x))
            s->opacite_nulle = (i < lv && v[i] == '%' ? x / 100 : x) <= SEUIL_OPACITE;
    } else if (egal(nom, ln, "font-size")) {
        lire_taille_police(v, lv, s);
    } else if (egal(nom, ln, "font")) {
        lire_police(v, lv, s);
    } else if (egal(nom, ln, "color")) {
        int32_t c = lire_couleur(v, lv, 0);
        if (c != COULEUR_ABSENTE)
            s->couleur = c;
    } else if (egal(nom, ln, "background-color")) {
        int32_t c = lire_couleur(v, lv, 0);
        if (c != COULEUR_ABSENTE)
            s->fond = c;
    } else if (egal(nom, ln, "background")) {
        int32_t c = lire_fond(v, lv);
        if (c != COULEUR_ABSENTE)
            s->fond = c;
    } else if (egal(nom, ln, "background-image")) {
        if (!egal(v, lv, "none"))
            s->fond = COULEUR_INCONNUE;
    } else if (egal(nom, ln, "height") || egal(nom, ln, "max-height") || egal(nom, ln, "width")
               || egal(nom, ln, "max-width")) {
        signed char nul = lire_longueur(v, lv, &px, &facteur) && facteur == 0 && px >= 0
                          && px <= SEUIL_BOITE_PX;
        if (nom[0] == 'h')
            s->hauteur_nulle = nul;
        else if (nom[0] == 'w')
            s->largeur_nulle = nul;
        else if (nom[4] == 'h')
            s->hauteur_max_nulle = nul;
        else
            s->largeur_max_nulle = nul;
    } else if (egal(nom, ln, "overflow") || egal(nom, ln, "overflow-x") || egal(nom, ln, "overflow-y")) {
        s->debordement_cache = !egal(v, lv, "visible");
    } else if (egal(nom, ln, "text-indent")) {
        s->retrait_hors_ecran = lire_longueur(v, lv, &px, &facteur) && px <= SEUIL_HORS_ECRAN;
    } else if (egal(nom, ln, "left") || egal(nom, ln, "top")) {
        signed char loin = lire_longueur(v, lv, &px, &facteur) && px <= SEUIL_HORS_ECRAN;
        if (nom[0] == 'l')
            s->gauche_hors_ecran = loin;
        else
            s->haut_hors_ecran = loin;
    } else if (egal(nom, ln, "margin-left") || egal(nom, ln, "margin-top")) {
        signed char loin = lire_longueur(v, lv, &px, &facteur) && px <= SEUIL_HORS_ECRAN;
        if (nom[7] == 'l')
            s->marge_gauche_hors_ecran = loin;
        else
            s->marge_haut_hors_ecran = loin;
    } else if (egal(nom, ln, "margin")) {
        lire_marges(v, lv, s);
    } else if (egal(nom, ln, "clip")) {
        s->decoupe_vide = decoupe_vide(v, lv);
    } else if (egal(nom, ln, "transform")) {
        s->echelle_nulle = echelle_nulle(v, lv);
    } else if (egal(nom, ln, "position")) {
        s->positionne = egal(v, lv, "absolute") || egal(v, lv, "fixed") || egal(v, lv, "relative");
    }
}

/* Fin de la chaîne CSS ouverte en c[i] (guillemet) : position qui suit le guillemet fermant, ou
 * celle du saut de ligne qui la coupe (une chaîne CSS ne passe pas la ligne : la suite est lue
 * normalement, comme le font les navigateurs), ou n. */
static size_t fin_chaine(const char *c, size_t n, size_t i)
{
    char q = c[i++];
    while (i < n && c[i] != q && c[i] != '\n' && c[i] != '\r' && c[i] != '\f')
        i++;
    return i < n && c[i] == q ? i + 1 : i;
}

/* Coupe un bloc de déclarations (« a:b; c:d ») ; les « ; » entre parenthèses ou guillemets ne
 * coupent pas. */
static void appliquer_declarations(const char *d, size_t n, Style *normal, Style *important)
{
    size_t i = 0;
    while (i < n) {
        size_t debut = i;
        size_t prof = 0;
        while (i < n) {
            char c = d[i];
            if (c == '"' || c == '\'') {
                i = fin_chaine(d, n, i);
                continue;
            }
            if (c == '(')
                prof++;
            else if (c == ')' && prof > 0)
                prof--;
            else if (c == ';' && prof == 0)
                break;
            i++;
        }
        appliquer_declaration(d + debut, i - debut, normal, important);
        if (i < n)
            i++;
    }
}

/* Caractère qui remplace, dans un nom CSS, un caractère échappé qui n'est ni une lettre ni un
 * chiffre (« .x\.y ») ; le même caractère dans une classe ou un identifiant d'élément devient
 * aussi ECHAPPE (car_nom) : la règle et l'élément se comparent. */
#define ECHAPPE '\x1A'

/* Caractère échappé (\2e, \., \"…) : il fait toujours partie d'un nom ou d'une chaîne, jamais de
 * la syntaxe (un guillemet ou une accolade échappés ne doivent pas désynchroniser la lecture). */
static void ajouter_echappe(Chaine *sortie, uint32_t cp)
{
    if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
        cp = 0xFFFD;
    if (cp >= 0x80) {
        char t[4];
        chaine_ajouter(sortie, t, (size_t)utf8_encoder(cp, t));
    } else if (est_alnum_ascii(cp) || cp == '-' || cp == '_') {
        chaine_ajouter_octet(sortie, (unsigned char)minuscule((char)cp));
    } else {
        chaine_ajouter_octet(sortie, (unsigned char)ECHAPPE);
    }
}

/* Texte CSS rendu comparable : commentaires retirés, « <!-- » et « --> » remplacés par des
 * espaces, échappements (\70, \:) décodés (voir ajouter_echappe), minuscules ASCII. */
static void css_nettoyer(const char *s, size_t n, Chaine *sortie)
{
    chaine_vider(sortie);
    size_t i = 0;
    while (i < n && !sortie->echec) {
        if (s[i] == '/' && i + 1 < n && s[i + 1] == '*') {
            size_t k = i + 2;
            while (k + 1 < n && !(s[k] == '*' && s[k + 1] == '/'))
                k++;
            i = k + 1 < n ? k + 2 : n;
            continue;
        }
        if (s[i] == '<' && i + 3 < n && memcmp(s + i, "<!--", 4) == 0) {
            chaine_ajouter_octet(sortie, ' ');
            i += 4;
            continue;
        }
        if (s[i] == '-' && i + 2 < n && memcmp(s + i, "-->", 3) == 0) {
            chaine_ajouter_octet(sortie, ' ');
            i += 3;
            continue;
        }
        if (s[i] == '\\') {
            i++;
            if (i >= n)
                break;
            uint32_t cp;
            if (valeur_hexa(s[i]) >= 0) {
                cp = 0;
                for (int k = 0; k < 6 && i < n && valeur_hexa(s[i]) >= 0; k++, i++)
                    cp = cp * 16 + (uint32_t)valeur_hexa(s[i]);
                if (i < n && est_blanc_ascii(s[i]))
                    i++;
            } else if (s[i] == '\n' || s[i] == '\r' || s[i] == '\f') {
                i++;                 /* fin de ligne échappée (dans une chaîne) : rien */
                continue;
            } else {
                size_t lg;
                cp = lire_point((const unsigned char *)s, n, i, &lg);
                i += lg;
            }
            ajouter_echappe(sortie, cp);
            continue;
        }
        chaine_ajouter_octet(sortie, (unsigned char)minuscule(s[i]));
        i++;
    }
}

/* ======================================================================================== */
/* HTML : texte caché                                                                       */
/* ======================================================================================== */

/* Aux limites de la lecture des styles, le texte qu'une règle perdue pourrait viser est tenu pour
 * caché (R_LIMITE) : une limite ne doit jamais laisser passer du texte caché sans alerte. */
#define PILE_MAX            512    /* éléments ouverts suivis ; au-delà, le texte est caché */
#define REGLES_MAX          4096   /* sélecteurs retenus des blocs <style> ; au-delà, perdus */
#define NB_SEAUX            1024   /* puissance de 2 */
#define CLASSES_REGLE_MAX   4      /* au-delà, la règle est approchée (vise plus large) */
#define CLASSES_ELEMENT_MAX 32     /* au-delà, l'élément est caché (s'il y a des règles) */
#define CORRESPONDANCES_MAX 64     /* au-delà, l'élément est caché */
#define NOM_MAX             16
#define NOMS_TABLE          1024   /* puissance de 2, ≥ 2 × PILE_MAX */
#define PORTEE_IMPLICITE    32     /* éléments examinés pour une fermeture implicite */
/* Comparaisons de règles permises pour tout l'e-mail, messages transférés compris (une par
 * règle parcourue et par paire de classes comparée) : un e-mail ordinaire en fait quelques
 * milliers. Sans borne, des milliers de règles de même clé visant des milliers d'éléments
 * coûteraient des minutes. */
#define BUDGET_REGLES       (1u << 24)

/* Raisons pour lesquelles un texte est caché (détail de l'alerte). */
enum {
    R_DISPLAY = 1 << 0, R_VISIBILITE = 1 << 1, R_POLICE = 1 << 2, R_COULEUR = 1 << 3,
    R_OPACITE = 1 << 4, R_HORS_ECRAN = 1 << 5, R_IMBRICATION = 1 << 6, R_REGLES = 1 << 7,
    R_LIMITE = 1 << 8, R_BALISE = 1 << 9, R_TRANSFERE = 1 << 10, R_BOITE = 1 << 11,
};

static const char *const NOMS_RAISONS[] = {
    "display:none", "visibility:hidden", "police minuscule", "couleur du fond",
    "opacit\xC3\xA9 nulle", "hors de l'\xC3\xA9" "cran", "imbrication excessive",
    "r\xC3\xA8gles de style trop co\xC3\xBB" "teuses", "limites de l'analyse des styles",
    "balise jamais ferm\xC3\xA9" "e", "message transf\xC3\xA9r\xC3\xA9 illisible",
    "bo\xC3\xAEte r\xC3\xA9" "duite \xC3\xA0 rien",
};
_Static_assert(sizeof NOMS_RAISONS / sizeof NOMS_RAISONS[0] == 12, "un nom par raison R_*");

typedef struct {
    const char  *cle;            /* « #id », « .classe » ou « balise » : clé de l'index */
    char         balise[NOM_MAX];   /* "" : toute balise */
    const char  *id;
    const char  *classes[CLASSES_REGLE_MAX];
    size_t       nb_classes;
    unsigned     specificite;
    size_t       ordre;
    const Style *normal, *important;
    int          suivante;       /* règle suivante du même seau, -1 en fin */
    int          approchee;      /* condition pas entièrement vérifiée : seule sa part cachante
                                    compte (elle ne peut que cacher davantage) */
} Regle;

/* État calculé d'un élément ouvert. */
typedef struct {
    char     nom[NOM_MAX];
    unsigned raisons;            /* raisons « collantes » héritées : display, opacité… */
    int      visibilite_cachee;
    int      non_rendu;          /* <head>, <template> : rien n'est affiché */
    double   taille;             /* px */
    int32_t  couleur;            /* RGB ou COULEUR_TRANSPARENTE */
    int32_t  fond;               /* RGB ou COULEUR_INCONNUE */
} Etat;

typedef struct {
    size_t pos, depuis;
    int    valide;
} Prochain;

typedef struct {
    const char *v;
    size_t      n;
    int         present;
} Attr;

typedef struct {
    Attr style, classe, id, hidden, bgcolor, color, size, text, background;
} Attributs;

/* Nombre d'éléments ouverts de ce nom : une balise fermante sans élément ouvert du même nom
 * ne parcourt pas la pile (sans quoi « </x> » répété sous 500 éléments coûterait 500 fois). */
typedef struct {
    char     nom[NOM_MAX];       /* "" : case libre */
    uint32_t compte;
} CompteNom;

typedef struct {
    const char *html;
    size_t      n;
    Arene      *tmp;
    Regle      *regles;
    size_t      nb_regles;
    int         seaux[NB_SEAUX];
    CompteNom  *noms;
    size_t      noms_utilises;
    Etat       *pile;
    size_t      profondeur;      /* pile[0] : racine, jamais retirée */
    size_t      excedent;        /* éléments ouverts au-delà de PILE_MAX */
    size_t      tete;            /* indice du <head> ouvert, 0 sinon */
    Chaine      visible, cache, commentaires, complet;
    Chaine      attr, css;       /* tampons de travail */
    Prochain    chevron, guillemet, apostrophe;
    int         passages;
    unsigned    raisons;
    int         dernier;         /* dernier texte non blanc : -1 aucun, 0 visible, 1 caché */
    int         fin_simple;      /* une balise est restée ouverte jusqu'au bout malgré ses
                                    guillemets : désormais, toute balise finit au premier '>' */
    size_t      budget_regles;   /* comparaisons de règles restantes (BUDGET_REGLES) */
    int         regles_epuisees; /* budget épuisé : la suite du document est tenue pour cachée */
    unsigned char perdus[NB_SEAUX];  /* seaux de règles perdues (REGLES_MAX atteint) */
    int         universelles;    /* des règles visent toute balise (clé « * ») */
    int         memoire;         /* une allocation a échoué */
    int         jamais_fermee;   /* une valeur d'attribut reste ouverte jusqu'à la fin (fin_simple
                                    vient d'être posé) : la suite est cachée */
    Chaine      ident;           /* identifiant de l'élément courant (car_nom) */
} AnalyseHtml;

static int est_lettre_nom(char c)
{
    return est_alnum_ascii((unsigned char)c) || c == '-' || c == '_' || (unsigned char)c >= 0x80
        || c == ECHAPPE;
}

/* Caractère d'une classe ou d'un identifiant d'élément, rendu comparable aux noms des règles. */
static char car_nom(char c)
{
    return est_lettre_nom(c) ? minuscule(c) : ECHAPPE;
}

/* Seau de la clé (prefixe, s[0..n)) ; les caractères sont pris par car_nom, pour qu'une clé lue
 * dans le texte CSS et la même clé lue sur un élément tombent dans le même seau. */
static uint32_t hacher(char prefixe, const char *s, size_t n)
{
    uint32_t h = 2166136261u;
    if (prefixe != 0) {
        h ^= (unsigned char)prefixe;
        h *= 16777619u;
    }
    for (size_t i = 0; i < n; i++) {
        h ^= (unsigned char)car_nom(s[i]);
        h *= 16777619u;
    }
    return h & (NB_SEAUX - 1);
}

static size_t prochain(const char *s, size_t n, char c, size_t depuis, Prochain *cache)
{
    if (cache->valide && cache->depuis <= depuis && cache->pos >= depuis)
        return cache->pos;
    const char *p = depuis < n ? memchr(s + depuis, c, n - depuis) : NULL;
    cache->pos = p != NULL ? (size_t)(p - s) : n;
    cache->depuis = depuis;
    cache->valide = 1;
    return cache->pos;
}

/* Recherche sans casse de motif (minuscules ASCII) dans s[i..n) ; n si absent. */
static size_t chercher_ci(const char *s, size_t n, size_t i, const char *motif)
{
    size_t m = strlen(motif);
    for (; i + m <= n; i++) {
        if (minuscule(s[i]) != motif[0])
            continue;
        size_t k = 1;
        while (k < m && minuscule(s[i + k]) == motif[k])
            k++;
        if (k == m)
            return i;
    }
    return n;
}

static int nom_parmi(const char *nom, const char *const *liste)
{
    for (; *liste != NULL; liste++)
        if (strcmp(nom, *liste) == 0)
            return 1;
    return 0;
}

/* --- Entités ----------------------------------------------------------------------------- */

/* Entité en s[i] ('&') ; renvoie sa longueur (0 si ce n'en est pas une), *cp sa valeur. Les
 * entités numériques sans « ; » sont acceptées, comme le font les navigateurs. */
static size_t lire_entite(const char *s, size_t n, size_t i, uint32_t *cp)
{
    static const struct { const char *nom; uint32_t cp; } NOMS[] = {
        { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' },
        { "nbsp", 0xA0 }, { "colon", ':' }, { "semi", ';' }, { "lpar", '(' }, { "rpar", ')' },
        { "num", '#' }, { "period", '.' }, { "comma", ',' }, { "sol", '/' }, { "bsol", '\\' },
        { "excl", '!' }, { "percnt", '%' }, { "plus", '+' }, { "equals", '=' }, { "lcub", '{' },
        { "rcub", '}' }, { "Tab", '\t' }, { "NewLine", '\n' }, { "zwnj", 0x200C }, { "zwj", 0x200D },
        { "shy", 0xAD }, { "ensp", 0x2002 }, { "emsp", 0x2003 }, { "thinsp", 0x2009 },
        { "lrm", 0x200E }, { "rlm", 0x200F },
    };
    size_t j = i + 1;
    if (j < n && s[j] == '#') {
        j++;
        int hexa = j < n && (s[j] == 'x' || s[j] == 'X');
        if (hexa)
            j++;
        size_t debut = j;
        uint32_t v = 0;
        while (j < n && (hexa ? valeur_hexa(s[j]) >= 0 : (s[j] >= '0' && s[j] <= '9'))) {
            if (v <= 0x10FFFF)
                v = v * (hexa ? 16 : 10) + (uint32_t)(hexa ? valeur_hexa(s[j]) : s[j] - '0');
            j++;
        }
        if (j == debut)
            return 0;
        if (j < n && s[j] == ';')
            j++;
        *cp = v == 0 || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF) ? 0xFFFD : v;
        return j - i;
    }
    size_t debut = j;
    while (j < n && j - debut < 10 && est_alnum_ascii((unsigned char)s[j]))
        j++;
    size_t lg = j - debut;
    for (size_t k = 0; k < sizeof NOMS / sizeof NOMS[0]; k++)
        if (strlen(NOMS[k].nom) == lg && memcmp(NOMS[k].nom, s + debut, lg) == 0) {
            if (j < n && s[j] == ';')
                j++;
            *cp = NOMS[k].cp;
            return j - i;
        }
    return 0;
}

/* Valeur d'attribut avec ses entités décodées, dans h->attr. */
static const char *decoder_attribut(AnalyseHtml *h, const Attr *a, size_t *lg)
{
    chaine_vider(&h->attr);
    for (size_t i = 0; i < a->n;) {
        uint32_t cp;
        size_t l = a->v[i] == '&' ? lire_entite(a->v, a->n, i, &cp) : 0;
        if (l > 0) {
            char t[4];
            chaine_ajouter(&h->attr, t, (size_t)utf8_encoder(cp, t));
            i += l;
        } else {
            chaine_ajouter_octet(&h->attr, (unsigned char)a->v[i]);
            i++;
        }
    }
    *lg = h->attr.taille;
    return h->attr.donnees;
}

/* Le texte s[0..n) n'est-il fait que de blancs (entités et espaces spéciales comprises) et de
 * caractères invisibles ? */
static int est_blanc_html(const char *s, size_t n)
{
    const unsigned char *u = (const unsigned char *)s;
    for (size_t i = 0; i < n;) {
        uint32_t cp;
        size_t lg = s[i] == '&' ? lire_entite(s, n, i, &cp) : 0;
        if (lg == 0)
            cp = lire_point(u, n, i, &lg);
        if (!(cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == '\f'
              || est_espace_speciale(cp) || est_saut_special(cp) || type_invisible(cp) != INV_NON))
            return 0;
        i += lg;
    }
    return 1;
}

/* --- Règles des blocs <style> ------------------------------------------------------------ */

/*
 * Un sélecteur est vérifié sur son dernier composé seulement (« p.a.b », « #c », « .x », « * ») :
 * ses ancêtres et ses voisins (« body .n », « p + p ») sont supposés correspondre. Ce qui n'est
 * pas vérifié (ancêtres, pseudo-classes, attributs autres que class et id, classes au-delà de
 * CLASSES_REGLE_MAX, règle d'un bloc @media ou @supports conditionnel) rend la règle
 * « approchée » : seule sa part cachante compte (display:none, visibility:hidden, opacité nulle,
 * police minuscule, couleur transparente…). Elle ne peut ainsi que cacher davantage, jamais
 * rendre visible ce qu'une règle exacte cache ; ses autres couleurs ne comptent pas (les thèmes
 * sombres en posent sur tout le texte). Les règles de survol (:hover, :focus…) et de contenu
 * généré (::before…) ne s'appliquent jamais. Une liste de sélecteurs dont l'un est invalide est
 * écartée en entier, comme le font les navigateurs.
 */

typedef enum { SEL_INVALIDE, SEL_SANS_EFFET, SEL_RETENU } IssueSelecteur;

/* Dernier composé d'un sélecteur, lu sans rien allouer (positions dans le texte CSS). */
typedef struct {
    const char *balise;
    size_t      lg_balise;               /* 0 : toute balise */
    const char *id;
    size_t      lg_id;                   /* 0 : aucun identifiant */
    const char *classes[CLASSES_REGLE_MAX];
    size_t      lg_classes[CLASSES_REGLE_MAX];
    size_t      nb_classes;
    unsigned    specificite;
    int         approchee;
} Selecteur;

static size_t fin_nom(const char *s, size_t n, size_t i)
{
    while (i < n && est_lettre_nom(s[i]))
        i++;
    return i;
}

/* Fin du groupe ( … ) ou [ … ] ouvert en s[i] : position qui suit sa fermeture ; n (et *ferme à
 * 0) s'il ne se ferme pas. */
static size_t fin_groupe(const char *s, size_t n, size_t i, int *ferme)
{
    size_t prof = 0;
    *ferme = 0;
    while (i < n) {
        char c = s[i];
        if (c == '"' || c == '\'') {
            i = fin_chaine(s, n, i);
            continue;
        }
        if (c == '(' || c == '[') {
            prof++;
        } else if ((c == ')' || c == ']') && prof > 0 && --prof == 0) {
            *ferme = 1;
            return i + 1;
        }
        i++;
    }
    return n;
}

/* Fin du sélecteur qui commence en s[i] dans une liste « a, b » : position de la virgule ou n. */
static size_t fin_selecteur(const char *s, size_t n, size_t i)
{
    while (i < n && s[i] != ',') {
        int ferme;
        if (s[i] == '"' || s[i] == '\'')
            i = fin_chaine(s, n, i);
        else if (s[i] == '(' || s[i] == '[')
            i = fin_groupe(s, n, i, &ferme);
        else
            i++;
    }
    return i;
}

/* Pseudo-classe ou pseudo-élément nom[0..n) : 1 si la règle peut viser le texte affiché de
 * l'élément (:first-child, :not(…), ::first-line… : condition non vérifiée), 0 si elle ne le vise
 * jamais tel qu'il s'affiche (survol, focus, contenu généré, préfixes de navigateur). */
static int pseudo_affiche(const char *nom, size_t n)
{
    static const char *const JAMAIS[] = {
        "hover", "focus", "active", "visited", "focus-visible", "focus-within", "target",
        "before", "after", "marker", "placeholder", "selection", "backdrop",
        "file-selector-button", "cue", "spelling-error", "grammar-error", "target-text",
    };
    if (n > 0 && nom[0] == '-')
        return 0;
    for (size_t k = 0; k < sizeof JAMAIS / sizeof JAMAIS[0]; k++)
        if (egal(nom, n, JAMAIS[k]))
            return 0;
    return 1;
}

static void sel_classe(Selecteur *sel, const char *v, size_t lg)
{
    if (lg == 0 || sel->nb_classes == CLASSES_REGLE_MAX) {
        sel->approchee = 1;              /* les premières classes suffisent : vise plus large */
        return;
    }
    sel->classes[sel->nb_classes] = v;
    sel->lg_classes[sel->nb_classes++] = lg;
}

/* Identifiant demandé ; 0 si un autre l'est déjà (la règle ne vise rien). */
static int sel_id(Selecteur *sel, const char *v, size_t lg)
{
    if (sel->lg_id > 0)
        return sel->lg_id == lg && memcmp(sel->id, v, lg) == 0;
    sel->id = v;
    sel->lg_id = lg;
    return 1;
}

/* Sélecteur d'attribut a[0..n) (sans ses crochets) : [class~=v] vaut .v, [id=v] vaut #v,
 * [class=v] vise ses classes (approché : la valeur entière doit être égale) ; les autres ne sont
 * pas vérifiés. 0 si la règle ne vise rien. */
static int sel_attribut(Selecteur *sel, const char *a, size_t n)
{
    a = rogner(a, &n);
    size_t i = fin_nom(a, n, 0), ln = i;
    while (i < n && est_blanc_ascii(a[i]))
        i++;
    char op = 0;
    if (i < n && a[i] == '=') {
        op = '=';
        i++;
    } else if (i + 1 < n && a[i + 1] == '=' && strchr("~|^$*", a[i]) != NULL) {
        op = a[i];
        i += 2;
    }
    int classe = egal(a, ln, "class"), id = egal(a, ln, "id");
    if (!(classe || id) || (op != '=' && op != '~') || (id && op != '=')) {
        sel->approchee = 1;
        return 1;
    }
    while (i < n && est_blanc_ascii(a[i]))
        i++;
    const char *v = a + i;
    size_t lv;
    if (i < n && (a[i] == '"' || a[i] == '\'')) {
        size_t f = fin_chaine(a, n, i);
        v = a + i + 1;
        lv = f - i - 1 - (f > i + 1 && a[f - 1] == a[i]);
    } else {
        lv = fin_nom(a, n, i) - i;
    }
    if (id)
        return lv > 0 ? sel_id(sel, v, lv) : (sel->approchee = 1);
    if (op == '=')
        sel->approchee = 1;
    for (size_t k = 0; k < lv;) {                 /* [class="a b"] : classes a et b */
        while (k < lv && est_blanc_ascii(v[k]))
            k++;
        size_t d = k;
        while (k < lv && !est_blanc_ascii(v[k]))
            k++;
        if (k > d)
            sel_classe(sel, v + d, k - d);
        if (op == '~')
            break;                                /* [class~="a b"] ne vise rien de juste */
    }
    return 1;
}

/* Lit le sélecteur s[0..n) (approchee : il est dans un bloc conditionnel). */
static IssueSelecteur lire_selecteur(const char *s, size_t n, int approchee, Selecteur *sel)
{
    s = rogner(s, &n);
    memset(sel, 0, sizeof *sel);
    sel->approchee = approchee;
    if (n == 0)
        return SEL_INVALIDE;
    /* dernier composé : après le dernier combinateur (blanc, >, +, ~) hors groupes */
    size_t debut = 0;
    for (size_t i = 0; i < n;) {
        char c = s[i];
        int ferme;
        if (c == '(' || c == '[') {
            i = fin_groupe(s, n, i, &ferme);
            continue;
        }
        if (c == '"' || c == '\'') {
            i = fin_chaine(s, n, i);
            continue;
        }
        if (est_blanc_ascii(c) || c == '>' || c == '+' || c == '~')
            debut = i + 1;
        i++;
    }
    if (debut >= n)
        return SEL_INVALIDE;
    if (debut > 0)
        sel->approchee = 1;
    size_t i = debut;
    if (s[i] == '*') {
        i++;
    } else if (est_lettre_nom(s[i])) {
        size_t f = fin_nom(s, n, i);
        sel->balise = s + i;
        sel->lg_balise = f - i;
        sel->specificite += 1;
        i = f;
    }
    while (i < n) {
        char c = s[i];
        if (c == '.' || c == '#') {
            size_t f = fin_nom(s, n, i + 1);
            if (f == i + 1)
                return SEL_INVALIDE;
            if (c == '.') {
                sel_classe(sel, s + i + 1, f - i - 1);
                sel->specificite += 10;
            } else {
                if (!sel_id(sel, s + i + 1, f - i - 1))
                    return SEL_SANS_EFFET;
                sel->specificite += 100;
            }
            i = f;
        } else if (c == '[') {
            int ferme;
            size_t f = fin_groupe(s, n, i, &ferme);
            if (!sel_attribut(sel, s + i + 1, f - i - 1 - (size_t)ferme))
                return SEL_SANS_EFFET;
            sel->specificite += 10;
            i = f;
        } else if (c == ':') {
            size_t d = i + 1 < n && s[i + 1] == ':' ? i + 2 : i + 1;
            size_t f = fin_nom(s, n, d);
            if (f == d)
                return SEL_INVALIDE;
            if (!pseudo_affiche(s + d, f - d))
                return SEL_SANS_EFFET;
            sel->approchee = 1;
            int ferme;
            i = f < n && s[f] == '(' ? fin_groupe(s, n, f, &ferme) : f;
        } else if (c == '|' || c == '&' || c == '*') {
            sel->approchee = 1;           /* espace de noms (svg|rect), imbrication (&) */
            sel->lg_balise = 0;
            i = fin_nom(s, n, i + 1);
        } else {
            return SEL_INVALIDE;
        }
    }
    return SEL_RETENU;
}

/* Copie du nom v[0..n) dans l'arène, caractères pris par car_nom ; NULL si mémoire insuffisante. */
static const char *copie_nom(Arene *a, char prefixe, const char *v, size_t n)
{
    size_t p = prefixe != 0;
    char *c = arene_alloc(a, n + p + 1);
    if (c == NULL)
        return NULL;
    if (p)
        c[0] = prefixe;
    for (size_t k = 0; k < n; k++)
        c[p + k] = car_nom(v[k]);
    c[p + n] = '\0';
    return c;
}

/* Clé d'index du sélecteur : « #id », sinon « .classe » (la première), sinon la balise (coupée
 * comme les noms d'éléments), sinon « * ». */
static void cle_selecteur(const Selecteur *sel, char *prefixe, const char **cle, size_t *lg)
{
    if (sel->lg_id > 0) {
        *prefixe = '#';
        *cle = sel->id;
        *lg = sel->lg_id;
    } else if (sel->nb_classes > 0) {
        *prefixe = '.';
        *cle = sel->classes[0];
        *lg = sel->lg_classes[0];
    } else if (sel->lg_balise > 0) {
        *prefixe = 0;
        *cle = sel->balise;
        *lg = sel->lg_balise < NOM_MAX - 1 ? sel->lg_balise : NOM_MAX - 1;
    } else {
        *prefixe = 0;
        *cle = "*";
        *lg = 1;
    }
}

/* Retient la règle du sélecteur ; au-delà de REGLES_MAX, son seau est marqué perdu : tout élément
 * qu'elle pourrait viser sera tenu pour caché. */
static void retenir_regle(AnalyseHtml *h, const Selecteur *sel, const Style *styles)
{
    char prefixe;
    const char *cle;
    size_t lc;
    cle_selecteur(sel, &prefixe, &cle, &lc);
    uint32_t seau = hacher(prefixe, cle, lc);
    int universelle = prefixe == 0 && cle[0] == '*';
    if (universelle)
        h->universelles = 1;
    if (h->nb_regles >= REGLES_MAX) {
        h->perdus[seau] = 1;
        return;
    }
    Regle r;
    memset(&r, 0, sizeof r);
    size_t lb = sel->lg_balise < NOM_MAX - 1 ? sel->lg_balise : NOM_MAX - 1;
    memcpy(r.balise, sel->balise != NULL ? sel->balise : "", lb);
    r.balise[lb] = '\0';
    if (sel->lg_id > 0 && (r.id = copie_nom(h->tmp, 0, sel->id, sel->lg_id)) == NULL)
        goto memoire;
    r.nb_classes = sel->nb_classes;
    for (size_t k = 0; k < sel->nb_classes; k++)
        if ((r.classes[k] = copie_nom(h->tmp, 0, sel->classes[k], sel->lg_classes[k])) == NULL)
            goto memoire;
    if ((r.cle = universelle ? "*" : copie_nom(h->tmp, prefixe, cle, lc)) == NULL)
        goto memoire;
    r.specificite = sel->specificite;
    r.approchee = sel->approchee;
    r.normal = &styles[0];
    r.important = &styles[1];
    r.ordre = h->nb_regles;
    r.suivante = h->seaux[seau];
    h->regles[h->nb_regles] = r;
    h->seaux[seau] = (int)h->nb_regles;
    h->nb_regles++;
    return;
memoire:
    h->memoire = 1;
}

/* Taille de police qui cache le texte (ce qui, ajouté, ne peut que le rapetisser). */
static int police_cachante(const Style *s)
{
    return (s->taille_type == TAILLE_PX && s->taille < SEUIL_POLICE_PX)
        || (s->taille_type == TAILLE_FACTEUR && s->taille < SEUIL_POLICE_PX / 16);
}

/* Part cachante de s : ce qui, ajouté à un style, ne peut que cacher davantage. */
static int style_cachant(const Style *s)
{
    return s->display_none == 1 || s->visibilite_cachee == 1 || s->mso_cache == 1
        || s->opacite_nulle == 1 || s->hauteur_nulle == 1 || s->hauteur_max_nulle == 1
        || s->largeur_nulle == 1 || s->largeur_max_nulle == 1 || s->debordement_cache == 1
        || s->retrait_hors_ecran == 1 || s->gauche_hors_ecran == 1 || s->haut_hors_ecran == 1
        || s->positionne == 1 || s->marge_gauche_hors_ecran == 1 || s->marge_haut_hors_ecran == 1
        || s->decoupe_vide == 1 || s->echelle_nulle == 1 || police_cachante(s)
        || s->couleur == COULEUR_TRANSPARENTE;
}

static void fusionner_cachant(Style *d, const Style *s)
{
#define CACHANT(champ) if (s->champ == 1) d->champ = 1
    CACHANT(display_none); CACHANT(visibilite_cachee); CACHANT(mso_cache); CACHANT(opacite_nulle);
    CACHANT(hauteur_nulle); CACHANT(hauteur_max_nulle); CACHANT(largeur_nulle);
    CACHANT(largeur_max_nulle); CACHANT(debordement_cache); CACHANT(retrait_hors_ecran);
    CACHANT(gauche_hors_ecran); CACHANT(haut_hors_ecran); CACHANT(positionne);
    CACHANT(marge_gauche_hors_ecran); CACHANT(marge_haut_hors_ecran); CACHANT(decoupe_vide);
    CACHANT(echelle_nulle);
#undef CACHANT
    if (police_cachante(s)) {
        d->taille_type = s->taille_type;
        d->taille = s->taille;
    }
    if (s->couleur == COULEUR_TRANSPARENTE)
        d->couleur = COULEUR_TRANSPARENTE;
}

/* Règle « sélecteurs { déclarations } » (approchee : dans un bloc conditionnel). */
static void ajouter_regles(AnalyseHtml *h, const char *sel, size_t ls, const char *decl, size_t ld,
                           int approchee)
{
    Style normal, important;
    style_vide(&normal);
    style_vide(&important);
    appliquer_declarations(decl, ld, &normal, &important);
    if (!style_utile(&normal) && !style_utile(&important))
        return;
    int cachante = style_cachant(&normal) || style_cachant(&important);
    Selecteur s;
    for (size_t i = 0; i <= ls; i = fin_selecteur(sel, ls, i) + 1)    /* liste invalide : écartée */
        if (lire_selecteur(sel + i, fin_selecteur(sel, ls, i) - i, approchee, &s) == SEL_INVALIDE)
            return;
    Style *styles = NULL;            /* alloués au premier sélecteur retenu */
    for (size_t i = 0; i <= ls; i = fin_selecteur(sel, ls, i) + 1) {
        if (lire_selecteur(sel + i, fin_selecteur(sel, ls, i) - i, approchee, &s) != SEL_RETENU
            || (s.approchee && !cachante))
            continue;
        if (styles == NULL && h->nb_regles < REGLES_MAX) {
            styles = arene_alloc_tableau(h->tmp, 2, sizeof *styles);
            if (styles == NULL) {
                h->memoire = 1;
                return;
            }
            styles[0] = normal;
            styles[1] = important;
        }
        retenir_regle(h, &s, styles);
    }
}

/* Fin du bloc { … } qui commence en c[i] ('{') : position du '}' correspondant, ou n. */
static size_t fin_bloc(const char *c, size_t n, size_t i)
{
    size_t prof = 0;
    while (i < n) {
        char x = c[i];
        if (x == '"' || x == '\'') {
            i = fin_chaine(c, n, i);
            continue;
        }
        if (x == '{')
            prof++;
        else if (x == '}' && prof > 0 && --prof == 0)
            return i;
        i++;
    }
    return n;
}

typedef enum { BLOC_IGNORE, BLOC_APPROCHE, BLOC_EXACT } PorteeBloc;

/* Une requête de média (sans virgule) s'applique-t-elle à un écran d'ordinateur en mode clair ?
 * Les conditions de taille d'écran (blocs « responsive ») et de thème sombre décrivent un autre
 * affichage : bloc ignoré ; « print » seul aussi. Toute autre condition : bloc approché. */
static PorteeBloc portee_requete(const char *q, size_t n)
{
    static const char *const AUTRE_AFFICHAGE[] = {
        "width", "height", "aspect-ratio", "resolution", "orientation", "pixel-ratio",
        "color-scheme",
    };
    for (size_t k = 0; k < sizeof AUTRE_AFFICHAGE / sizeof AUTRE_AFFICHAGE[0]; k++)
        if (chercher_ci(q, n, 0, AUTRE_AFFICHAGE[k]) < n)
            return BLOC_IGNORE;
    int non = 0, condition = 0, ecran = 1;
    size_t i = 0;
    while (i < n) {
        if (est_blanc_ascii(q[i])) {
            i++;
            continue;
        }
        if (q[i] == '(') {
            int ferme;
            condition = 1;
            i = fin_groupe(q, n, i, &ferme);
            continue;
        }
        size_t f = fin_nom(q, n, i);
        if (f == i) {
            condition = 1;            /* signe inattendu : on ne sait pas */
            i++;
            continue;
        }
        if (egal(q + i, f - i, "not"))
            non = 1;
        else if (!egal(q + i, f - i, "only") && !egal(q + i, f - i, "and")
                 && !egal(q + i, f - i, "or"))
            ecran = egal(q + i, f - i, "all") || egal(q + i, f - i, "screen");
        i = f;
    }
    if (non)
        return BLOC_APPROCHE;
    if (!ecran)
        return BLOC_IGNORE;
    return condition ? BLOC_APPROCHE : BLOC_EXACT;
}

/* Règle @ dont p[0..n) est le prélude (après « @ ») : son bloc est-il lu ? */
static PorteeBloc portee_arobase(const char *p, size_t n)
{
    size_t f = fin_nom(p, n, 0);
    if (egal(p, f, "media")) {
        PorteeBloc r = BLOC_IGNORE;
        for (size_t i = f; i <= n; i = fin_selecteur(p, n, i) + 1) {   /* « a, b » : l'un ou l'autre */
            PorteeBloc q = portee_requete(p + i, fin_selecteur(p, n, i) - i);
            if (q > r)
                r = q;
        }
        return r;
    }
    if (egal(p, f, "layer"))
        return BLOC_EXACT;
    if (egal(p, f, "supports") || egal(p, f, "document") || egal(p, f, "-moz-document")
        || egal(p, f, "scope"))
        return BLOC_APPROCHE;
    return BLOC_IGNORE;               /* @font-face, @page, @keyframes, @container… */
}

/* Contenu d'un bloc <style>. Les blocs @media lus sont parcourus en place : leurs règles sont
 * lues comme les autres (approchées dans un bloc conditionnel), et le « } » qui les ferme met fin
 * au bloc. Comme dans les navigateurs, ce qui précède un « { » forme le sélecteur, même un « ; »
 * ou un « } » de trop au niveau le plus haut (la règle est alors écartée). */
static void lire_feuille(AnalyseHtml *h, const char *s, size_t n)
{
    css_nettoyer(s, n, &h->css);
    if (h->css.echec)
        return;
    const char *c = h->css.donnees;
    n = h->css.taille;
    /* ouverts : blocs @ parcourus en place ; niveau_approche : profondeur du bloc conditionnel le
     * plus extérieur parmi eux (0 : aucun). Rien n'est relu : la lecture reste linéaire même
     * sur des milliers de blocs imbriqués. */
    size_t i = 0, ouverts = 0, niveau_approche = 0;
    while (i < n) {
        while (i < n && est_blanc_ascii(c[i]))
            i++;
        if (i >= n)
            break;
        if (c[i] == '}' && ouverts > 0) {      /* fin d'un bloc @media parcouru */
            if (ouverts == niveau_approche)
                niveau_approche = 0;
            ouverts--;
            i++;
            continue;
        }
        size_t debut = i;
        int arobase = c[i] == '@';
        while (i < n && c[i] != '{' && !(arobase && c[i] == ';') && !(c[i] == '}' && ouverts > 0)) {
            if (c[i] == '"' || c[i] == '\'')
                i = fin_chaine(c, n, i);
            else
                i++;
        }
        if (i >= n)
            break;
        if (c[i] == ';') {                      /* @import …; */
            i++;
            continue;
        }
        if (c[i] == '}')                        /* prélude sans bloc : écarté */
            continue;
        if (arobase) {
            PorteeBloc p = portee_arobase(c + debut + 1, i - debut - 1);
            if (p != BLOC_IGNORE) {
                ouverts++;
                if (p == BLOC_APPROCHE && niveau_approche == 0)
                    niveau_approche = ouverts;
                i++;
                continue;
            }
        }
        size_t fin = fin_bloc(c, n, i);
        if (!arobase)
            ajouter_regles(h, c + debut, i - debut, c + i + 1, (fin < n ? fin : n) - i - 1,
                           niveau_approche != 0);
        i = fin < n ? fin + 1 : n;
    }
}

/* Tous les blocs <style> du document, d'abord : une règle s'applique aussi aux éléments
 * placés avant elle. Ceux des commentaires conditionnels d'Outlook comptent (Outlook les lit). */
static void lire_feuilles(AnalyseHtml *h)
{
    size_t i = 0;
    while ((i = chercher_ci(h->html, h->n, i, "<style")) < h->n) {
        size_t apres = i + 6;
        if (apres < h->n && !est_blanc_ascii(h->html[apres]) && h->html[apres] != '>'
            && h->html[apres] != '/') {
            i = apres;
            continue;
        }
        size_t gt = prochain(h->html, h->n, '>', apres, &h->chevron);
        if (gt >= h->n)
            break;
        size_t fin = chercher_ci(h->html, h->n, gt + 1, "</style");
        lire_feuille(h, h->html + gt + 1, fin - gt - 1);
        i = fin;
    }
    h->chevron.valide = 0;   /* les recherches de l'analyse repartent du début */
}

/* --- Style d'un élément -------------------------------------------------------------------- */

static int classe_presente(const char *const *classes, size_t nb, const char *c)
{
    for (size_t k = 0; k < nb; k++)
        if (strcmp(classes[k], c) == 0)
            return 1;
    return 0;
}

/* Dépense cout comparaisons du budget ; 0 (et budget épuisé pour de bon) s'il n'y suffit pas. */
static int depenser(AnalyseHtml *h, size_t cout)
{
    if (h->regles_epuisees || h->budget_regles < cout) {
        h->budget_regles = 0;
        h->regles_epuisees = 1;
        return 0;
    }
    h->budget_regles -= cout;
    return 1;
}

/* Règles du seau de la clé (prefixe, cle) qui visent l'élément, ajoutées à trouvees ; au-delà de
 * CORRESPONDANCES_MAX, *deborde passe à 1. Une clé dont le seau a perdu des règles fait de même. */
static void chercher_regles(AnalyseHtml *h, char prefixe, const char *cle, const char *nom,
                            const char *id, const char *const *classes, size_t nb_classes,
                            const Regle **trouvees, size_t *nb, int *deborde)
{
    uint32_t seau = hacher(prefixe, cle, strlen(cle));
    if (h->perdus[seau])
        *deborde = 1;
    for (int k = h->seaux[seau]; k >= 0; k = h->regles[k].suivante) {
        const Regle *r = &h->regles[k];
        if (!depenser(h, 1 + r->nb_classes * nb_classes))
            return;
        if ((prefixe != 0 ? r->cle[0] != prefixe || strcmp(r->cle + 1, cle) != 0
                          : strcmp(r->cle, cle) != 0)
            || (r->balise[0] != '\0' && strcmp(r->balise, nom) != 0)
            || (r->id != NULL && (id == NULL || strcmp(r->id, id) != 0)))
            continue;
        int toutes = 1;
        for (size_t c = 0; c < r->nb_classes && toutes; c++)
            toutes = classe_presente(classes, nb_classes, r->classes[c]);
        if (!toutes)
            continue;
        if (*nb < CORRESPONDANCES_MAX)
            trouvees[(*nb)++] = r;
        else
            *deborde = 1;
    }
}

/* Taille de <font size=…> : 1 à 7 (relative à 3 avec + ou -) ; 0 ou moins : police nulle. */
static int lire_taille_font(const char *v, size_t n, double *px)
{
    static const double TAILLES[] = { 10, 13, 16, 18, 24, 32, 48 };
    v = rogner(v, &n);
    size_t i = 0;
    double x;
    if (!lire_nombre(v, n, &i, &x))
        return 0;
    if (v[0] == '+' || v[0] == '-')
        x += 3;
    int t = (int)(x < -1000 ? -1000 : x > 1000 ? 1000 : x);
    *px = t <= 0 ? 0 : TAILLES[(t > 7 ? 7 : t) - 1];
    return 1;
}

static int32_t couleur_attribut(AnalyseHtml *h, const Attr *a)
{
    size_t lg;
    const char *v = decoder_attribut(h, a, &lg);
    return lire_couleur(v, lg, 1);
}

/* Règles des blocs <style> qui s'appliquent à l'élément, triées par spécificité puis ordre.
 * *limite passe à 1 si une limite empêche de les connaître toutes (règles perdues, trop de
 * correspondances, trop de classes) : l'élément est alors tenu pour caché. */
static size_t regles_element(AnalyseHtml *h, const char *nom, const Attributs *at,
                             const Regle **trouvees, int *limite)
{
    size_t nb = 0, lg;
    const char *pid = NULL;
    if (at->id.present) {
        const char *v = decoder_attribut(h, &at->id, &lg);
        v = rogner(v, &lg);
        chaine_vider(&h->ident);
        for (size_t k = 0; k < lg; k++)
            chaine_ajouter_octet(&h->ident, (unsigned char)car_nom(v[k]));
        if (lg > 0 && !h->ident.echec)
            pid = h->ident.donnees;
    }
    const char *classes[CLASSES_ELEMENT_MAX];
    size_t nb_classes = 0;
    if (at->classe.present) {
        decoder_attribut(h, &at->classe, &lg);
        char *c = h->attr.donnees;
        for (size_t k = 0; k < lg; k++)
            c[k] = est_blanc_ascii(c[k]) ? '\0' : car_nom(c[k]);
        for (size_t k = 0; k < lg;) {
            if (c[k] == '\0') {
                k++;
                continue;
            }
            if (!classe_presente(classes, nb_classes, c + k)) {
                if (nb_classes == CLASSES_ELEMENT_MAX) {
                    *limite = 1;
                    break;
                }
                classes[nb_classes++] = c + k;
            }
            k += strlen(c + k);
        }
    }
    int deborde = 0;
    if (nom[0] != '\0')
        chercher_regles(h, 0, nom, nom, pid, classes, nb_classes, trouvees, &nb, &deborde);
    if (pid != NULL)
        chercher_regles(h, '#', pid, nom, pid, classes, nb_classes, trouvees, &nb, &deborde);
    for (size_t k = 0; k < nb_classes; k++)
        chercher_regles(h, '.', classes[k], nom, pid, classes, nb_classes, trouvees, &nb, &deborde);
    if (h->universelles)
        chercher_regles(h, 0, "*", nom, pid, classes, nb_classes, trouvees, &nb, &deborde);
    if (deborde)
        *limite = 1;
    for (size_t k = 1; k < nb; k++) {          /* tri par insertion : au plus 64 règles */
        const Regle *r = trouvees[k];
        size_t q = k;
        while (q > 0 && (trouvees[q - 1]->specificite > r->specificite
                         || (trouvees[q - 1]->specificite == r->specificite
                             && trouvees[q - 1]->ordre > r->ordre))) {
            trouvees[q] = trouvees[q - 1];
            q--;
        }
        trouvees[q] = r;
    }
    return nb;
}

/* Style calculé de l'élément : attributs de présentation, puis règles exactes et attribut style
 * par ordre de priorité (règles normales par spécificité, style, règles !important, style
 * !important), enfin la part cachante des règles approchées. *limite : voir regles_element. */
static void style_element(AnalyseHtml *h, const char *nom, const Attributs *at, Style *st,
                          int *limite)
{
    style_vide(st);
    int32_t c;
    if (at->hidden.present)
        st->display_none = 1;
    if (at->bgcolor.present && (c = couleur_attribut(h, &at->bgcolor)) != COULEUR_ABSENTE)
        st->fond = c;
    if (at->background.present && at->background.n > 0)
        st->fond = COULEUR_INCONNUE;
    if (at->color.present && (strcmp(nom, "font") == 0 || strcmp(nom, "basefont") == 0)
        && (c = couleur_attribut(h, &at->color)) != COULEUR_ABSENTE)
        st->couleur = c;
    if (at->text.present && strcmp(nom, "body") == 0
        && (c = couleur_attribut(h, &at->text)) != COULEUR_ABSENTE)
        st->couleur = c;
    double px;
    size_t lg;
    if (at->size.present && strcmp(nom, "font") == 0) {
        const char *v = decoder_attribut(h, &at->size, &lg);
        if (lire_taille_font(v, lg, &px)) {
            st->taille_type = TAILLE_PX;
            st->taille = px;
        }
    }

    const Regle *trouvees[CORRESPONDANCES_MAX];
    size_t nb = h->nb_regles > 0 && !h->regles_epuisees
                ? regles_element(h, nom, at, trouvees, limite) : 0;
    for (size_t k = 0; k < nb; k++)
        if (!trouvees[k]->approchee)
            style_fusionner(st, trouvees[k]->normal);
    Style en_ligne, en_ligne_important;
    style_vide(&en_ligne);
    style_vide(&en_ligne_important);
    if (at->style.present) {
        const char *v = decoder_attribut(h, &at->style, &lg);
        css_nettoyer(v, lg, &h->css);
        appliquer_declarations(h->css.donnees, h->css.taille, &en_ligne, &en_ligne_important);
    }
    style_fusionner(st, &en_ligne);
    for (size_t k = 0; k < nb; k++)
        if (!trouvees[k]->approchee)
            style_fusionner(st, trouvees[k]->important);
    style_fusionner(st, &en_ligne_important);
    for (size_t k = 0; k < nb; k++)
        if (trouvees[k]->approchee) {
            fusionner_cachant(st, trouvees[k]->normal);
            fusionner_cachant(st, trouvees[k]->important);
        }
}

static int couleurs_proches(int32_t a, int32_t b)
{
    for (int decalage = 0; decalage <= 16; decalage += 8) {
        int ca = (a >> decalage) & 0xFF, cb = (b >> decalage) & 0xFF;
        if (ca - cb > ECART_COULEUR || cb - ca > ECART_COULEUR)
            return 0;
    }
    return 1;
}

static Etat etat_enfant(const Etat *parent, const Style *s, const char *nom)
{
    Etat e = *parent;
    size_t lg = strlen(nom);
    memcpy(e.nom, nom, lg + 1);
    if (s->display_none == 1 || s->mso_cache == 1)
        e.raisons |= R_DISPLAY;
    if (s->opacite_nulle == 1)
        e.raisons |= R_OPACITE;
    if (((s->hauteur_nulle == 1 || s->hauteur_max_nulle == 1 || s->largeur_nulle == 1
          || s->largeur_max_nulle == 1) && s->debordement_cache == 1)
        || (s->decoupe_vide == 1 && s->positionne == 1) || s->echelle_nulle == 1)
        e.raisons |= R_BOITE;
    if (s->retrait_hors_ecran == 1
        || ((s->gauche_hors_ecran == 1 || s->haut_hors_ecran == 1) && s->positionne == 1)
        || s->marge_gauche_hors_ecran == 1 || s->marge_haut_hors_ecran == 1)
        e.raisons |= R_HORS_ECRAN;
    if (s->visibilite_cachee != NON_DEFINI)
        e.visibilite_cachee = s->visibilite_cachee;
    if (s->taille_type == TAILLE_PX)
        e.taille = s->taille;
    else if (s->taille_type == TAILLE_FACTEUR)
        e.taille = parent->taille * s->taille;
    if (e.taille > 1e6)
        e.taille = 1e6;
    if (s->couleur != COULEUR_ABSENTE)
        e.couleur = s->couleur;
    if (s->fond != COULEUR_ABSENTE && s->fond != COULEUR_TRANSPARENTE)
        e.fond = s->fond;
    return e;
}

/* Raison pour laquelle le texte courant est caché, 0 s'il est visible. */
static unsigned raison_cache(const AnalyseHtml *h)
{
    if (h->excedent > 0)
        return R_IMBRICATION;
    if (h->regles_epuisees)
        return R_REGLES;
    if (h->jamais_fermee)
        return R_BALISE;
    const Etat *e = &h->pile[h->profondeur - 1];
    if (e->raisons != 0)
        return e->raisons;
    if (e->visibilite_cachee)
        return R_VISIBILITE;
    if (e->taille < SEUIL_POLICE_PX)
        return R_POLICE;
    if (e->couleur == COULEUR_TRANSPARENTE
        || (e->couleur >= 0 && e->fond >= 0 && couleurs_proches(e->couleur, e->fond)))
        return R_COULEUR;
    return 0;
}

/* --- Sorties --------------------------------------------------------------------------------- */

/* Texte s[0..n) vers le tampon, « < » écrit « &lt; » : html_vers_texte ne doit y voir aucune
 * balise. */
static void ajouter_texte_html(Chaine *c, const char *s, size_t n)
{
    size_t debut = 0;
    for (size_t i = 0; i < n; i++)
        if (s[i] == '<') {
            chaine_ajouter(c, s + debut, i - debut);
            chaine_ajouter_texte(c, "&lt;");
            debut = i + 1;
        }
    chaine_ajouter(c, s + debut, n - debut);
}

static int non_rendu(const AnalyseHtml *h)
{
    return h->excedent == 0 && h->pile[h->profondeur - 1].non_rendu;
}

static void depiler(AnalyseHtml *h);

static void texte_html(AnalyseHtml *h, const char *s, size_t n)
{
    if (n == 0)
        return;
    int blanc = est_blanc_html(s, n);
    if (!blanc && h->tete != 0 && h->excedent == 0)
        while (h->profondeur > h->tete)       /* du texte dans <head> ouvre le corps */
            depiler(h);
    if (non_rendu(h)) {
        ajouter_texte_html(&h->cache, s, n);
        return;
    }
    unsigned raison = raison_cache(h);
    ajouter_texte_html(raison != 0 ? &h->cache : &h->visible, s, n);
    ajouter_texte_html(&h->complet, s, n);
    if (blanc)
        return;
    if (raison != 0) {
        if (h->dernier != 1)
            h->passages++;
        h->raisons |= raison;
        h->dernier = 1;
    } else {
        h->dernier = 0;
    }
}

/* Balise de structure (saut de ligne pour html_vers_texte), là où va le texte courant. */
static void structure(AnalyseHtml *h, const char *balise)
{
    if (non_rendu(h)) {
        chaine_ajouter_texte(&h->cache, balise);
        return;
    }
    chaine_ajouter_texte(raison_cache(h) != 0 ? &h->cache : &h->visible, balise);
    chaine_ajouter_texte(&h->complet, balise);
}

/* --- Pile des éléments ouverts --------------------------------------------------------------- */

_Static_assert(NOMS_TABLE == NB_SEAUX, "hacher() rend un indice de NB_SEAUX cases");

/* Case du nom dans la table (creer : ajoutée s'il n'y est pas) ; NULL s'il est absent. */
static CompteNom *compte_nom(AnalyseHtml *h, const char *nom, int creer)
{
    size_t lg = strlen(nom);
    uint32_t debut = hacher(0, nom, lg);
    for (size_t k = 0; k < NOMS_TABLE; k++) {
        CompteNom *c = &h->noms[(debut + k) & (NOMS_TABLE - 1)];
        if (c->nom[0] == '\0') {
            if (!creer)
                return NULL;
            memcpy(c->nom, nom, lg + 1);
            h->noms_utilises++;
            return c;
        }
        if (strcmp(c->nom, nom) == 0)
            return c;
    }
    return NULL;
}

/* Table refaite avec les seuls noms ouverts quand elle se remplit de noms disparus. */
static void refaire_noms(AnalyseHtml *h)
{
    memset(h->noms, 0, NOMS_TABLE * sizeof *h->noms);
    h->noms_utilises = 0;
    for (size_t k = 1; k < h->profondeur; k++) {
        CompteNom *c = compte_nom(h, h->pile[k].nom, 1);
        if (c != NULL)
            c->compte++;
    }
}

static uint32_t nb_ouverts(AnalyseHtml *h, const char *nom)
{
    CompteNom *c = compte_nom(h, nom, 0);
    return c != NULL ? c->compte : 0;
}

static void empiler(AnalyseHtml *h, const Etat *e)
{
    if (h->excedent > 0 || h->profondeur >= PILE_MAX) {
        h->excedent++;
        return;
    }
    if (h->noms_utilises >= NOMS_TABLE / 4 * 3 && compte_nom(h, e->nom, 0) == NULL)
        refaire_noms(h);
    CompteNom *c = compte_nom(h, e->nom, 1);
    if (c != NULL)
        c->compte++;
    h->pile[h->profondeur++] = *e;
}

static void depiler(AnalyseHtml *h)
{
    static const char *const SAUTS[] = { "p", "div", "tr", "li", "h1", "h2", "h3", "h4", "h5", "h6", NULL };
    if (h->profondeur <= 1)
        return;
    const char *nom = h->pile[h->profondeur - 1].nom;
    CompteNom *c = compte_nom(h, nom, 0);
    if (c != NULL && c->compte > 0)
        c->compte--;
    if (nom_parmi(nom, SAUTS)) {
        char balise[NOM_MAX + 3] = "</";
        size_t lg = strlen(nom);
        memcpy(balise + 2, nom, lg);
        balise[2 + lg] = '>';
        balise[3 + lg] = '\0';
        structure(h, balise);
    } else if (strcmp(nom, "td") == 0 || strcmp(nom, "th") == 0) {
        structure(h, "</td>");
    }
    h->profondeur--;
    if (h->tete >= h->profondeur)
        h->tete = 0;
}

/* Ferme jusqu'au plus proche élément de cibles, sans franchir un élément de frontieres ni
 * regarder plus de PORTEE_IMPLICITE éléments (ces fermetures visent toujours un élément
 * proche ; la borne garde l'analyse linéaire). */
static void fermer_jusqua(AnalyseHtml *h, const char *const *cibles, const char *const *frontieres)
{
    if (h->excedent > 0)
        return;
    int present = 0;
    for (const char *const *c = cibles; *c != NULL && !present; c++)
        present = nb_ouverts(h, *c) > 0;
    if (!present)
        return;
    size_t bas = h->profondeur > PORTEE_IMPLICITE ? h->profondeur - PORTEE_IMPLICITE : 1;
    for (size_t k = h->profondeur; k-- > bas;) {
        if (nom_parmi(h->pile[k].nom, cibles)) {
            while (h->profondeur > k)
                depiler(h);
            return;
        }
        if (nom_parmi(h->pile[k].nom, frontieres))
            return;
    }
}

/* Fermetures implicites du HTML (un <p> ferme le <p> ouvert, un <li> le <li>…). */
static void fermetures_implicites(AnalyseHtml *h, const char *nom)
{
    static const char *const FERMENT_P[] = {
        "address", "article", "aside", "blockquote", "center", "details", "dialog", "dir", "div",
        "dl", "fieldset", "figcaption", "figure", "footer", "form", "h1", "h2", "h3", "h4", "h5",
        "h6", "header", "hr", "main", "menu", "nav", "ol", "p", "pre", "section", "table", "ul",
        "li", "dd", "dt", NULL,
    };
    static const char *const P[] = { "p", NULL };
    static const char *const LI[] = { "li", NULL };
    static const char *const DD_DT[] = { "dd", "dt", NULL };
    static const char *const TD_TH[] = { "td", "th", NULL };
    static const char *const TR[] = { "tr", NULL };
    static const char *const SECTIONS[] = { "thead", "tbody", "tfoot", NULL };
    static const char *const OPTION[] = { "option", NULL };
    static const char *const PORTEE[] = { "html", "table", "td", "th", "caption", "button",
                                          "template", "object", "marquee", "applet", NULL };
    static const char *const PORTEE_LISTE[] = { "html", "table", "td", "th", "ul", "ol", "dl",
                                                "template", NULL };
    static const char *const PORTEE_LIGNE[] = { "html", "table", "template", NULL };
    static const char *const PORTEE_CELLULE[] = { "html", "table", "tr", "template", NULL };
    static const char *const DANS_TETE[] = { "title", "style", "script", "meta", "link", "base",
                                             "noscript", "template", "basefont", "bgsound", NULL };

    if (h->tete != 0 && h->excedent == 0 && (strcmp(nom, "body") == 0 || !nom_parmi(nom, DANS_TETE)))
        while (h->profondeur > h->tete)
            depiler(h);
    if (nom_parmi(nom, FERMENT_P))
        fermer_jusqua(h, P, PORTEE);
    if (strcmp(nom, "li") == 0)
        fermer_jusqua(h, LI, PORTEE_LISTE);
    else if (strcmp(nom, "dd") == 0 || strcmp(nom, "dt") == 0)
        fermer_jusqua(h, DD_DT, PORTEE_LISTE);
    else if (strcmp(nom, "td") == 0 || strcmp(nom, "th") == 0)
        fermer_jusqua(h, TD_TH, PORTEE_CELLULE);
    else if (strcmp(nom, "tr") == 0)
        fermer_jusqua(h, TR, PORTEE_LIGNE);
    else if (nom_parmi(nom, SECTIONS))
        fermer_jusqua(h, SECTIONS, PORTEE_LIGNE);
    else if (strcmp(nom, "option") == 0)
        fermer_jusqua(h, OPTION, PORTEE_LIGNE);
}

/* --- Balises ------------------------------------------------------------------------------- */

/* Position du '>' qui ferme la balise ouverte en html[i], n si aucun. Un guillemet n'ouvre
 * une valeur qu'après « = » ; un '>' dans une valeur entre guillemets ne ferme pas la balise,
 * sauf si la balise reste ouverte jusqu'au bout (elle s'arrête alors au premier '>', et les
 * suivantes aussi : sans cela, chaque balise suivante referait le même parcours jusqu'au bout).
 * Les recherches passent par des caches de prochaine occurrence : l'ensemble reste linéaire. */
static size_t fin_balise(AnalyseHtml *h, size_t i)
{
    const char *s = h->html;
    size_t n = h->n;
    size_t premier = prochain(s, n, '>', i, &h->chevron);
    if (premier >= n || h->fin_simple)
        return premier;
    size_t j = i + 1, g = premier;
    for (;;) {
        int apres_egal = 0, relance = 0;
        for (size_t k = j; k < g; k++) {
            char c = s[k];
            if (c == '=') {
                apres_egal = 1;
            } else if (apres_egal && est_blanc_ascii(c)) {
                /* blancs entre « = » et la valeur */
            } else if (apres_egal && (c == '"' || c == '\'')) {
                size_t ferme = prochain(s, n, c, k + 1, c == '"' ? &h->guillemet : &h->apostrophe);
                if (ferme >= n) {
                    h->fin_simple = 1;
                    return premier;
                }
                apres_egal = 0;
                if (ferme > g) {              /* le '>' est dans la valeur : la balise continue */
                    j = ferme + 1;
                    g = prochain(s, n, '>', j, &h->chevron);
                    if (g >= n) {
                        h->fin_simple = 1;
                        return premier;
                    }
                    relance = 1;
                    break;
                }
                k = ferme;
            } else {
                apres_egal = 0;
            }
        }
        if (!relance)
            return g;
    }
}

static void retenir_attribut(Attributs *at, const char *nom, size_t ln, const char *v, size_t lv)
{
    static const struct { const char *nom; size_t decalage; } NOMS[] = {
        { "style", offsetof(Attributs, style) }, { "class", offsetof(Attributs, classe) },
        { "id", offsetof(Attributs, id) }, { "hidden", offsetof(Attributs, hidden) },
        { "bgcolor", offsetof(Attributs, bgcolor) }, { "color", offsetof(Attributs, color) },
        { "size", offsetof(Attributs, size) }, { "text", offsetof(Attributs, text) },
        { "background", offsetof(Attributs, background) },
    };
    for (size_t k = 0; k < sizeof NOMS / sizeof NOMS[0]; k++) {
        if (strlen(NOMS[k].nom) != ln)
            continue;
        size_t q = 0;
        while (q < ln && minuscule(nom[q]) == NOMS[k].nom[q])
            q++;
        if (q < ln)
            continue;
        Attr *a = (Attr *)((char *)at + NOMS[k].decalage);
        if (!a->present) {          /* le premier l'emporte, comme dans les navigateurs */
            a->v = v;
            a->n = lv;
            a->present = 1;
        }
        return;
    }
}

static void lire_attributs(const char *s, size_t k, size_t fin, Attributs *at)
{
    memset(at, 0, sizeof *at);
    while (k < fin) {
        while (k < fin && (est_blanc_ascii(s[k]) || s[k] == '/'))
            k++;
        if (k >= fin)
            break;
        size_t debut = k;
        while (k < fin && !est_blanc_ascii(s[k]) && s[k] != '/' && (s[k] != '=' || k == debut))
            k++;
        size_t ln = k - debut;
        while (k < fin && est_blanc_ascii(s[k]))
            k++;
        const char *v = "";
        size_t lv = 0;
        if (k < fin && s[k] == '=') {
            k++;
            while (k < fin && est_blanc_ascii(s[k]))
                k++;
            if (k < fin && (s[k] == '"' || s[k] == '\'')) {
                char q = s[k++];
                const char *f = memchr(s + k, q, fin - k);
                size_t fv = f != NULL ? (size_t)(f - s) : fin;
                v = s + k;
                lv = fv - k;
                k = fv < fin ? fv + 1 : fin;
            } else {
                v = s + k;
                while (k < fin && !est_blanc_ascii(s[k]))
                    k++;
                lv = (size_t)(s + k - v);
            }
        }
        retenir_attribut(at, s + debut, ln, v, lv);
    }
}

/* Contenu brut de <script>, <style>, <title>… jusqu'à sa balise fermante ; renvoie la position
 * qui suit celle-ci. garder : le contenu (non affiché) va au texte caché, sans être compté. */
static size_t sauter_brut(AnalyseHtml *h, const char *nom, size_t debut, int garder)
{
    char motif[NOM_MAX + 3] = "</";
    memcpy(motif + 2, nom, strlen(nom) + 1);
    size_t fin = chercher_ci(h->html, h->n, debut, motif);
    if (garder && fin > debut) {
        ajouter_texte_html(&h->cache, h->html + debut, fin - debut);
        chaine_ajouter_texte(&h->cache, "<br>");
    }
    if (fin >= h->n)
        return h->n;
    size_t gt = prochain(h->html, h->n, '>', fin, &h->chevron);
    return gt < h->n ? gt + 1 : h->n;
}

/* Balise ouvrante ; renvoie la position où reprendre l'analyse. */
static size_t ouvrir(AnalyseHtml *h, const char *nom, const Attributs *at, size_t apres)
{
    static const char *const VIDES[] = {
        "area", "base", "basefont", "bgsound", "col", "embed", "hr", "img", "input", "keygen",
        "link", "meta", "param", "source", "track", "wbr", "frame", "image", NULL,
    };
    static const char *const BRUTS_IGNORES[] = { "script", "style", "xmp", NULL };
    static const char *const BRUTS_CACHES[] = { "title", "iframe", "noembed", "noframes", NULL };

    fermetures_implicites(h, nom);
    if (strcmp(nom, "br") == 0) {
        structure(h, "<br>");
        return apres;
    }
    if (nom_parmi(nom, BRUTS_IGNORES))
        return sauter_brut(h, nom, apres, 0);
    if (nom_parmi(nom, BRUTS_CACHES))
        return sauter_brut(h, nom, apres, 1);
    if (nom_parmi(nom, VIDES))
        return apres;
    Style st;
    int limite = 0;
    style_element(h, nom, at, &st, &limite);
    Etat e = etat_enfant(&h->pile[h->profondeur - 1], &st, nom);
    if (limite)
        e.raisons |= R_LIMITE;
    int tete = strcmp(nom, "head") == 0;
    if (tete || strcmp(nom, "template") == 0)
        e.non_rendu = 1;
    empiler(h, &e);
    if (tete && h->excedent == 0)
        h->tete = h->profondeur - 1;
    if (strcmp(nom, "li") == 0)
        structure(h, "<li>");
    return apres;
}

static void fermer(AnalyseHtml *h, const char *nom)
{
    if (h->excedent > 0) {
        h->excedent--;
        return;
    }
    if (strcmp(nom, "br") == 0) {
        structure(h, "<br>");
        return;
    }
    if (nb_ouverts(h, nom) == 0)
        return;              /* fermeture orpheline : ignorée sans parcourir la pile */
    /* Le parcours s'arrête sur l'élément cherché et retire tout ce qu'il a traversé : chaque
     * élément n'est parcouru qu'une fois. */
    for (size_t k = h->profondeur; k-- > 1;)
        if (strcmp(h->pile[k].nom, nom) == 0) {
            while (h->profondeur > k)
                depiler(h);
            return;
        }
}

/* Commentaire qui commence en s[i] (« <!-- ») ; renvoie la position qui le suit. Son contenu
 * va aux commentaires (cherchés pour l'injection, jamais montrés à l'IA). */
static size_t commentaire(AnalyseHtml *h, size_t i)
{
    const char *s = h->html;
    size_t n = h->n, c = i + 4, fin, suite;
    if (c < n && s[c] == '>') {                                  /* <!--> */
        fin = c;
        suite = c + 1;
    } else if (c + 1 < n && s[c] == '-' && s[c + 1] == '>') {    /* <!---> */
        fin = c;
        suite = c + 2;
    } else {
        fin = c;
        while (fin + 2 < n && !(s[fin] == '-' && s[fin + 1] == '-' && s[fin + 2] == '>'))
            fin++;
        if (fin + 2 >= n)
            fin = n;
        suite = fin < n ? fin + 3 : n;
    }
    ajouter_texte_html(&h->commentaires, s + c, fin - c);
    chaine_ajouter_texte(&h->commentaires, "<br>");
    return suite;
}

static void analyser_html(AnalyseHtml *h)
{
    const char *s = h->html;
    size_t n = h->n, i = 0, debut_texte = 0;
    int plus_de_chevron = 0;
    while (i < n) {
        const char *lt = memchr(s + i, '<', n - i);
        if (lt == NULL)
            break;
        i = (size_t)(lt - s);
        if (i + 3 < n && memcmp(s + i, "<!--", 4) == 0) {
            texte_html(h, s + debut_texte, i - debut_texte);
            i = debut_texte = commentaire(h, i);
            continue;
        }
        char c1 = i + 1 < n ? s[i + 1] : '\0';
        char c2 = i + 2 < n ? s[i + 2] : '\0';
        int ouvrante = est_lettre_ascii((unsigned char)c1);
        int fermante = c1 == '/' && est_lettre_ascii((unsigned char)c2);
        int autre = c1 == '!' || c1 == '?' || c1 == '/';
        if (plus_de_chevron || !(ouvrante || fermante || autre)) {
            i++;
            continue;
        }
        int simple_avant = h->fin_simple;
        size_t g = ouvrante || fermante ? fin_balise(h, i) : prochain(s, n, '>', i, &h->chevron);
        if (g >= n) {                  /* jamais fermée : du texte (« Salle <B12 ») */
            plus_de_chevron = 1;
            i++;
            continue;
        }
        texte_html(h, s + debut_texte, i - debut_texte);
        /* La balise a un guillemet jamais fermé (ou plus aucun '>' après lui) : pour le
         * navigateur, tout le reste du document est dans sa valeur et rien ne s'affiche. La
         * suite est tenue pour cachée (elle reste cherchée comme texte caché). */
        if (h->fin_simple && !simple_avant)
            h->jamais_fermee = 1;
        size_t suite = g + 1;
        if (ouvrante || fermante) {
            size_t j = i + (fermante ? 2 : 1);
            char nom[NOM_MAX];
            size_t lg = 0;
            while (j < g && !est_blanc_ascii(s[j]) && s[j] != '/') {
                if (lg + 1 < sizeof nom)
                    nom[lg++] = minuscule(s[j]);
                j++;
            }
            nom[lg] = '\0';
            if (fermante) {
                fermer(h, nom);
            } else {
                Attributs at;
                lire_attributs(s, j, g, &at);
                suite = ouvrir(h, nom, &at, g + 1);
            }
        }
        i = debut_texte = suite;
    }
    texte_html(h, s + debut_texte, n - debut_texte);
    while (h->profondeur > 1)
        depiler(h);
}

/* Résultat de l'analyse du HTML : quatre textes (arène tmp) et le décompte du texte caché. */
typedef struct {
    char    *visible, *cache, *commentaires, *complet;
    int      passages;
    unsigned raisons;
} TexteHtml;

/* budget : comparaisons de règles restantes, partagées par les corps d'un même e-mail. */
static int analyser_corps_html(Arene *tmp, const char *html, TexteHtml *r, size_t *budget)
{
    AnalyseHtml *h = arene_alloc(tmp, sizeof *h);
    Etat *pile = arene_alloc_tableau(tmp, PILE_MAX, sizeof *pile);
    Regle *regles = arene_alloc_tableau(tmp, REGLES_MAX, sizeof *regles);
    CompteNom *noms = arene_alloc_tableau(tmp, NOMS_TABLE, sizeof *noms);   /* mis à zéro */
    if (h == NULL || pile == NULL || regles == NULL || noms == NULL)
        return SM_ERR_MEMOIRE;
    h->html = html;
    h->n = strlen(html);
    h->tmp = tmp;
    h->regles = regles;
    h->noms = noms;
    for (size_t k = 0; k < NB_SEAUX; k++)
        h->seaux[k] = -1;
    h->pile = pile;
    h->profondeur = 1;
    pile[0].taille = 16;
    pile[0].couleur = 0x000000;
    pile[0].fond = 0xFFFFFF;
    h->dernier = -1;
    h->budget_regles = *budget;
    chaine_init(&h->visible);
    chaine_init(&h->cache);
    chaine_init(&h->commentaires);
    chaine_init(&h->complet);
    chaine_init(&h->attr);
    chaine_init(&h->css);
    chaine_init(&h->ident);

    lire_feuilles(h);
    analyser_html(h);
    *budget = h->budget_regles;

    int echec = h->visible.echec || h->cache.echec || h->commentaires.echec || h->complet.echec
                || h->attr.echec || h->css.echec || h->ident.echec || h->memoire;
    if (!echec) {
        r->visible = html_vers_texte(tmp, h->visible.donnees, h->visible.taille);
        r->cache = html_vers_texte(tmp, h->cache.donnees, h->cache.taille);
        r->commentaires = html_vers_texte(tmp, h->commentaires.donnees, h->commentaires.taille);
        r->complet = html_vers_texte(tmp, h->complet.donnees, h->complet.taille);
        r->passages = h->passages;
        r->raisons = h->raisons;
        echec = r->visible == NULL || r->cache == NULL || r->commentaires == NULL
                || r->complet == NULL;
    }
    chaine_liberer(&h->visible);
    chaine_liberer(&h->cache);
    chaine_liberer(&h->commentaires);
    chaine_liberer(&h->complet);
    chaine_liberer(&h->attr);
    chaine_liberer(&h->css);
    chaine_liberer(&h->ident);
    return echec ? SM_ERR_MEMOIRE : SM_OK;
}

/* ======================================================================================== */
/* E-mail entier                                                                            */
/* ======================================================================================== */

/* Zones où une formule d'injection est cherchée, dans l'ordre (la première trouvée donne le
 * libellé de l'alerte). */
enum {
    Z_VISIBLE, Z_CACHE, Z_COMMENTAIRE, Z_MELE, Z_PARTIE_TEXTE, Z_TRANSFERE, Z_OBJET, Z_PIECE,
    Z_INVISIBLES, NB_ZONES
};

static const char *const NOMS_ZONES[NB_ZONES] = {
    "texte visible", "texte cach\xC3\xA9", "commentaire HTML",
    "texte visible et cach\xC3\xA9 m\xC3\xAAl\xC3\xA9s", "partie texte",
    "message transf\xC3\xA9r\xC3\xA9", "objet", "nom de pi\xC3\xA8" "ce jointe",
    "caract\xC3\xA8res invisibles",
};

typedef struct {
    unsigned    zones;
    const char *formule;
    int         echec;
} Detection;

static void chercher_zone(Detection *d, int zone, const char *texte)
{
    if (d->zones & (1u << zone))
        return;
    const char *f = formule_dans(texte, &d->echec);
    if (f != NULL) {
        d->zones |= 1u << zone;
        if (d->formule == NULL)
            d->formule = f;
    }
}

static int est_blanc_texte(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int est_vide(const Chaine *c)
{
    for (size_t i = 0; i < c->taille; i++)
        if (!est_blanc_texte(c->donnees[i]))
            return 0;
    return 1;
}

/* Ajoute s (sans ses blancs de début et de fin) à c, précédé d'une ligne vide si c n'est pas
 * vide. */
static void joindre(Chaine *c, const Chaine *s)
{
    size_t debut = 0, fin = s->taille;
    while (debut < fin && est_blanc_texte(s->donnees[debut]))
        debut++;
    while (fin > debut && est_blanc_texte(s->donnees[fin - 1]))
        fin--;
    if (fin == debut)
        return;
    if (c->taille > 0)
        chaine_ajouter_texte(c, "\n\n");
    chaine_ajouter(c, s->donnees + debut, fin - debut);
}

/* Corps d'un message : l'e-mail, ou un message transféré. */
typedef struct {
    TexteHtml   th;
    int         html_lu;         /* le HTML a été analysé (th rempli) */
    int         html_utilise;    /* le texte vient du HTML nettoyé, sinon de la partie texte */
    const char *texte;           /* partie texte, NULL si absente */
} Corps;

/* Étape 1 : texte de base (étapes 2 et 3 faites) dans *base (tampon neuf, à libérer) : le HTML
 * nettoyé s'il a du texte (visible ou caché), sinon la partie texte. Un HTML dont tout le texte
 * est caché ne la fait pas prendre : dans une capture par la macro, c'est le rendu du même HTML
 * par Outlook, texte caché compris. Le texte encodé en caractères invisibles de toutes les
 * parties va dans invisible. */
static int lire_corps(Arene *tmp, const char *html, const char *texte, size_t *budget, Corps *c,
                      Chaine *base, Chaine *invisible, Comptes *k)
{
    memset(c, 0, sizeof *c);
    c->texte = texte;
    chaine_init(base);
    Chaine jetable;
    chaine_init(&jetable);
    int code = SM_ERR_MEMOIRE;
    if (html != NULL) {
        if (analyser_corps_html(tmp, html, &c->th, budget) != SM_OK)
            goto fin;
        c->html_lu = 1;
        Comptes kh = { 0, 0, 0 };
        if (nettoyer_vers(c->th.visible, 0, base, invisible, &kh) != SM_OK)
            goto fin;
        if (!est_vide(base) || c->th.passages > 0) {
            c->html_utilise = 1;
            comptes_ajouter(k, &kh);
        }
    }
    if (!c->html_utilise) {
        chaine_liberer(base);
        if (nettoyer_vers(texte, 0, base, invisible, k) != SM_OK)
            goto fin;
    } else if (nettoyer_vers(texte, 0, &jetable, invisible, NULL) != SM_OK) {
        goto fin;   /* partie texte écartée : seul son texte invisible encodé est gardé */
    }
    code = SM_OK;
fin:
    chaine_liberer(&jetable);
    return code;
}

/* Formules d'injection dans un corps ; zone_visible : zone de son texte montré. */
static void chercher_corps(Detection *d, const Corps *c, int zone_visible)
{
    chercher_zone(d, zone_visible, c->html_utilise ? c->th.visible : c->texte);
    if (c->html_lu) {
        chercher_zone(d, Z_CACHE, c->th.cache);
        chercher_zone(d, Z_COMMENTAIRE, c->th.commentaires);
        if (!(d->zones & ((1u << zone_visible) | (1u << Z_CACHE))))
            chercher_zone(d, Z_MELE, c->th.complet);
    }
    if (c->html_utilise)
        chercher_zone(d, Z_PARTIE_TEXTE, c->texte);
}

static int octets_blancs(const unsigned char *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (!est_blanc_texte((char)s[i]))
            return 0;
    return 1;
}

/* Messages transférés : ce qu'en tire extraction_nettoyer. */
typedef struct {
    Chaine    texte;             /* textes montrés, chacun après MIME_SEPARATEUR_TRANSFERE */
    Detection d;                 /* formules trouvées dans leurs corps */
    size_t    passages;          /* passages de texte caché retirés */
    unsigned  raisons;
    size_t    budget;            /* partagé avec le corps de l'e-mail */
} Transferes;

/* Relit la pièce message/rfc822 p comme un e-mail et fait passer son corps par l'étape 1
 * (montre : son texte s'ajoute à tr->texte). Un message que mime_analyser ne lit pas en entier
 * (sans en-têtes, limites) n'est pas montré : il compte comme un passage caché. */
static int lire_transfere(const PieceJointe *p, int montre, Transferes *tr, Chaine *invisible,
                          Comptes *k)
{
    if (p->donnees == NULL || p->taille == 0)
        return SM_OK;
    Email *m = NULL;
    int code = mime_analyser(p->donnees, p->taille, &m);
    if (code == SM_ERR_MEMOIRE)
        return code;
    if (code != SM_OK) {
        email_liberer(m);              /* partiel (limites) ou NULL (sans en-têtes) */
        if (!octets_blancs(p->donnees, p->taille)) {
            tr->passages++;
            tr->raisons |= R_TRANSFERE;
        }
        return SM_OK;
    }
    Arene *tmp = arene_creer(0);       /* une par message : la mémoire reste bornée */
    if (tmp == NULL) {
        email_liberer(m);
        return SM_ERR_MEMOIRE;
    }
    Corps c;
    Chaine base;
    Comptes km = { 0, 0, 0 };
    code = lire_corps(tmp, m->html, m->texte, &tr->budget, &c, &base, invisible, &km);
    if (code == SM_OK) {
        tr->passages += (size_t)(c.th.passages > 0 ? c.th.passages : 0);
        tr->raisons |= c.th.raisons;
        chercher_corps(&tr->d, &c, Z_TRANSFERE);
        if (montre && !est_vide(&base)) {
            comptes_ajouter(k, &km);
            if (tr->texte.taille > 0)
                chaine_ajouter_texte(&tr->texte, "\n\n");
            chaine_ajouter_texte(&tr->texte, MIME_SEPARATEUR_TRANSFERE "\n");
            Chaine seul;
            chaine_init(&seul);
            joindre(&seul, &base);     /* sans ses blancs autour */
            chaine_ajouter(&tr->texte, seul.donnees, seul.taille);
            if (seul.echec)
                tr->texte.echec = 1;
            chaine_liberer(&seul);
        }
        if (tr->d.echec || tr->texte.echec)
            code = SM_ERR_MEMOIRE;
    }
    chaine_liberer(&base);
    arene_liberer(tmp);
    email_liberer(m);
    return code;
}

/* Les pièces message/rfc822, dans l'ordre. L'analyse MIME place les pièces d'un message
 * transféré juste après lui, nommées « <son nom>/… » : celles-là (un message transféré dans un
 * message transféré) sont lues mais pas montrées, comme dans texte_inclus. */
static int lire_transferes(const Email *e, Transferes *tr, Chaine *invisible, Comptes *comptes)
{
    const char *conteneur = NULL;      /* dernier message transféré montré */
    size_t lg_conteneur = 0;
    size_t nb = e->pieces != NULL ? e->nb_pieces : 0;
    for (size_t k = 0; k < nb; k++) {
        const PieceJointe *p = &e->pieces[k];
        const char *nom = p->nom != NULL ? p->nom : "";
        int dedans = conteneur != NULL && strncmp(nom, conteneur, lg_conteneur) == 0
                     && nom[lg_conteneur] == '/';
        if (!dedans)
            conteneur = NULL;
        if (p->type_declare == NULL || strcmp(p->type_declare, "message/rfc822") != 0)
            continue;
        if (!dedans) {
            conteneur = nom;
            lg_conteneur = strlen(nom);
        }
        int code = lire_transfere(p, !dedans, tr, invisible, comptes);
        if (code != SM_OK)
            return code;
    }
    return SM_OK;
}

/* Ajoute s au détail d (taille octets) s'il y tient en entier : jamais de caractère coupé. */
static void detail_ajouter(char *d, size_t taille, const char *s)
{
    size_t ld = strlen(d), ls = strlen(s);
    if (ld + ls < taille)
        memcpy(d + ld, s, ls + 1);
}

static int borne_int(size_t v)
{
    return v > INT_MAX ? INT_MAX : (int)v;
}

static int signaler(ListeAlertes *l, const TexteNettoye *t, unsigned raisons, unsigned zones)
{
    char d[sizeof l->liste[0].detail];
    if (t->texte_cache_retire > 0) {
        snprintf(d, sizeof d, "%d passage%s de texte cach\xC3\xA9 retir\xC3\xA9%s (",
                 t->texte_cache_retire, t->texte_cache_retire > 1 ? "s" : "",
                 t->texte_cache_retire > 1 ? "s" : "");
        int premier = 1;
        for (size_t k = 0; k < sizeof NOMS_RAISONS / sizeof NOMS_RAISONS[0]; k++)
            if (raisons & (1u << k)) {
                if (!premier)
                    detail_ajouter(d, sizeof d - 1, ", ");
                detail_ajouter(d, sizeof d - 1, NOMS_RAISONS[k]);
                premier = 0;
            }
        detail_ajouter(d, sizeof d, ")");
        if (alertes_ajouter(l, "extraction", "texte_cache", GRAV_BASSE, "%s", d) != SM_OK)
            return SM_ERR_MEMOIRE;
    }
    if (t->invisibles > 0
        && alertes_ajouter(l, "extraction", "invisibles", GRAV_BASSE,
                           "%d caract\xC3\xA8re%s invisible%s suspect%s retir\xC3\xA9%s",
                           t->invisibles, t->invisibles > 1 ? "s" : "", t->invisibles > 1 ? "s" : "",
                           t->invisibles > 1 ? "s" : "", t->invisibles > 1 ? "s" : "") != SM_OK)
        return SM_ERR_MEMOIRE;
    if (t->confusables > 0
        && alertes_ajouter(l, "extraction", "confusables", GRAV_BASSE,
                           "%d caract\xC3\xA8re%s sosie%s ramen\xC3\xA9%s \xC3\xA0 l'alphabet latin",
                           t->confusables, t->confusables > 1 ? "s" : "", t->confusables > 1 ? "s" : "",
                           t->confusables > 1 ? "s" : "") != SM_OK)
        return SM_ERR_MEMOIRE;
    if (t->injection > 0) {
        snprintf(d, sizeof d, "formule d'injection \xC2\xAB %s \xC2\xBB : ", t->formule);
        int premier = 1;
        for (int z = 0; z < NB_ZONES; z++)
            if (zones & (1u << z)) {
                if (!premier)
                    detail_ajouter(d, sizeof d - 1, ", ");
                detail_ajouter(d, sizeof d, NOMS_ZONES[z]);
                premier = 0;
            }
        if (alertes_ajouter(l, "extraction", "injection", GRAV_MOYENNE, "%s", d) != SM_OK)
            return SM_ERR_MEMOIRE;
    }
    return SM_OK;
}

/* Texte nettoyé sur une ligne, dans l'arène a. */
static char *ligne_nettoyee(Arene *a, const char *texte, Chaine *invisible, Comptes *k)
{
    Chaine c;
    char *r = NULL;
    if (nettoyer_vers(texte, 1, &c, invisible, k) == SM_OK)
        r = chaine_vers_arene(&c, a);
    chaine_liberer(&c);
    return r;
}

int extraction_nettoyer(Arene *a, const Email *e, TexteNettoye *out, ListeAlertes *alertes)
{
    memset(out, 0, sizeof *out);
    Arene *tmp = arene_creer(0);
    if (tmp == NULL)
        return SM_ERR_MEMOIRE;
    Detection d = { 0, NULL, 0 };
    Chaine base, corps, invisible, jetable;
    chaine_init(&base);
    chaine_init(&corps);
    chaine_init(&invisible);     /* texte encodé en caractères invisibles, toutes zones */
    chaine_init(&jetable);
    Transferes tr;
    memset(&tr, 0, sizeof tr);
    chaine_init(&tr.texte);
    tr.budget = BUDGET_REGLES;
    Comptes k = { 0, 0, 0 };
    Corps c;
    memset(&c, 0, sizeof c);
    int code = SM_ERR_MEMOIRE;

    /* 1. Texte de base (lire_corps), puis celui des messages transférés : chaque pièce
     *    message/rfc822 est relue comme l'e-mail (HTML préféré, texte caché retiré). Le
     *    texte_inclus de l'analyse MIME (partie texte préférée, HTML converti avec son texte
     *    caché) n'est pas montré ; il reste cherché (zone « message transféré »). */
    if (lire_corps(tmp, e->html, e->texte, &tr.budget, &c, &base, &invisible, &k) != SM_OK)
        goto fin;
    if (lire_transferes(e, &tr, &invisible, &k) != SM_OK)
        goto fin;
    if (nettoyer_vers(e->texte_inclus, 0, &jetable, &invisible, NULL) != SM_OK)
        goto fin;
    joindre(&corps, &base);
    joindre(&corps, &tr.texte);
    if (corps.echec || tr.texte.echec || (out->texte = chaine_vers_arene(&corps, a)) == NULL)
        goto fin;

    /* 2. Objet et noms de pièces jointes, sur une ligne. */
    if ((out->objet = ligne_nettoyee(a, e->objet, &invisible, &k)) == NULL)
        goto fin;
    out->nb_pieces = e->pieces != NULL ? e->nb_pieces : 0;
    if (out->nb_pieces > 0) {
        out->noms_pieces = arene_alloc_tableau(a, out->nb_pieces, sizeof *out->noms_pieces);
        if (out->noms_pieces == NULL)
            goto fin;
        for (size_t j = 0; j < out->nb_pieces; j++)
            if ((out->noms_pieces[j] = ligne_nettoyee(a, e->pieces[j].nom, &invisible, &k)) == NULL)
                goto fin;
    }

    /* 3. Formules d'injection, zone par zone (celles des messages transférés, cherchées à
     *    l'étape 1, viennent après celles du corps). */
    chercher_corps(&d, &c, Z_VISIBLE);
    d.zones |= tr.d.zones;
    if (d.formule == NULL)
        d.formule = tr.d.formule;
    d.echec |= tr.d.echec;
    chercher_zone(&d, Z_TRANSFERE, e->texte_inclus);
    chercher_zone(&d, Z_OBJET, e->objet);
    for (size_t j = 0; j < out->nb_pieces; j++)
        chercher_zone(&d, Z_PIECE, e->pieces[j].nom);
    if (invisible.echec)
        goto fin;
    chercher_zone(&d, Z_INVISIBLES, invisible.donnees);
    if (d.echec)
        goto fin;

    out->texte_cache_retire = borne_int((size_t)(c.th.passages > 0 ? c.th.passages : 0)
                                        + tr.passages);
    for (int z = 0; z < NB_ZONES; z++)
        out->injection += (d.zones >> z) & 1;
    out->formule = d.formule;
    out->confusables = borne_int(k.confusables);
    out->invisibles = borne_int(k.invisibles);
    out->suspect = out->injection > 0 || k.encodes > 0;

    /* 4. Alertes : toutes ou aucune. */
    code = SM_OK;
    if (alertes != NULL) {
        size_t avant = alertes->nb;
        if (signaler(alertes, out, c.th.raisons | tr.raisons, d.zones) != SM_OK) {
            alertes->nb = avant;
            code = SM_ERR_MEMOIRE;
        }
    }
fin:
    chaine_liberer(&base);
    chaine_liberer(&tr.texte);
    chaine_liberer(&corps);
    chaine_liberer(&invisible);
    chaine_liberer(&jetable);
    arene_liberer(tmp);
    if (code != SM_OK)
        memset(out, 0, sizeof *out);
    return code;
}
