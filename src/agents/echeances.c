/* echeances.c — type d'un événement et priorité d'une échéance (voir echeances.h). */
#include "agents/echeances.h"
#include "util/utf8.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define JOUR ((uint64_t)86400)

/* Mots-clés normalisés (minuscules, sans accents, un espace entre les mots). Le pluriel en -s
 * est accepté pour le dernier mot ; les pluriels des deux mots sont écrits à part. */

/* Exclusions, cherchées d'abord (décision R7) : à SUP'COM, une séance ou un cours de rattrapage
 * est un cours, pas l'examen de rattrapage ; une remise de diplômes ou de prix est une
 * cérémonie, pas la remise d'un travail. */
static const char *const MOTS_AUTRE[] = {
    "seance de rattrapage", "seances de rattrapage", "cours de rattrapage",
    "remise des diplomes", "remise des prix", "ceremonie", NULL
};
static const char *const MOTS_EXAMEN[] = {
    "examen", "ds", "devoir surveille", "devoirs surveilles", "controle", "partiel",
    "rattrapage", "exam", "midterm", NULL
};
static const char *const MOTS_DEVOIR[] = {
    "tp", "devoir", "rendu", "remise", "compte rendu", "comptes rendus", "date limite",
    "dates limites", "homework", "assignment", "deadline", "submission", NULL
};
static const char *const MOTS_ATELIER[] = {
    "atelier", "workshop", "formation", "seance", "training", NULL
};

/* Lettres latines accentuées U+00C0 à U+00FF sans accent ; NULL : séparateur (× ÷ Þ þ). */
static const char *const LATIN1[64] = {
    "a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i",
    "d", "n", "o", "o", "o", "o", "o", NULL, "o", "u", "u", "u", "u", "y", NULL, "ss",
    "a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i",
    "d", "n", "o", "o", "o", "o", "o", NULL, "o", "u", "u", "u", "u", "y", NULL, "y",
};

/* Équivalent sans accent ni majuscule du point de code cp, NULL si ce n'est pas une lettre
 * (ou un chiffre) connue : il sépare alors les mots. */
static const char *replier(uint32_t cp, char ascii[2])
{
    if ((cp >= 'a' && cp <= 'z') || (cp >= '0' && cp <= '9')) {
        ascii[0] = (char)cp;
        ascii[1] = '\0';
        return ascii;
    }
    if (cp >= 'A' && cp <= 'Z') {
        ascii[0] = (char)(cp - 'A' + 'a');
        ascii[1] = '\0';
        return ascii;
    }
    if (cp >= 0xC0 && cp <= 0xFF)
        return LATIN1[cp - 0xC0];
    if (cp == 0x152 || cp == 0x153)
        return "oe";
    if (cp == 0x178)
        return "y";
    return NULL;
}

/* Point de code de la séquence valide s de longueur l (1 à 4). */
static uint32_t decoder(const unsigned char *s, size_t l)
{
    if (l == 1)
        return s[0];
    uint32_t cp = s[0] & (0x7Fu >> l);
    for (size_t i = 1; i < l; i++)
        cp = cp << 6 | (s[i] & 0x3Fu);
    return cp;
}

static int est_chiffre(char c)
{
    return c >= '0' && c <= '9';
}

/*
 * Texte normalisé : lettres et chiffres sans accents ni majuscules, tout le reste réduit à un
 * espace, avec un espace au début et à la fin (« Contrôle n°2 » → « controle n 2 »). Un espace
 * sépare aussi lettres et chiffres collés (« DS1 » → « ds 1 », « 2A » → « 2 a ») : un titre
 * numéroté garde son mot-clé. Chaque point de code de l octets donne au plus l octets, plus un
 * espace devant : 2 octets par octet lu au plus. NULL si mémoire insuffisante.
 */
static char *normaliser(const char *texte)
{
    size_t n = strlen(texte);
    if (n > (SIZE_MAX - 3) / 2)
        return NULL;
    char *sortie = malloc(2 * n + 3);
    if (sortie == NULL)
        return NULL;
    const unsigned char *s = (const unsigned char *)texte;
    size_t j = 0;
    sortie[j++] = ' ';
    for (size_t i = 0; i < n;) {
        size_t l = utf8_sequence_valide(s + i, n - i);
        char ascii[2];
        const char *r = l > 0 ? replier(decoder(s + i, l), ascii) : NULL;
        i += l > 0 ? l : 1;
        if (r == NULL) {
            if (sortie[j - 1] != ' ')
                sortie[j++] = ' ';
            continue;
        }
        if (sortie[j - 1] != ' ' && est_chiffre(sortie[j - 1]) != est_chiffre(r[0]))
            sortie[j++] = ' ';
        for (; *r != '\0'; r++)
            sortie[j++] = *r;
    }
    if (sortie[j - 1] != ' ')
        sortie[j++] = ' ';
    sortie[j] = '\0';
    return sortie;
}

/* 1 si le texte normalisé contient l'un des mots (mot entier, ou suivi d'un « s »). */
static int contient(const char *normalise, const char *const *mots)
{
    char motif[40];
    for (; *mots != NULL; mots++) {
        size_t l = strlen(*mots);
        if (l + 4 > sizeof motif)
            continue;
        motif[0] = ' ';
        memcpy(motif + 1, *mots, l);
        motif[l + 1] = ' ';
        motif[l + 2] = '\0';
        if (strstr(normalise, motif) != NULL)
            return 1;
        motif[l + 1] = 's';
        motif[l + 2] = ' ';
        motif[l + 3] = '\0';
        if (strstr(normalise, motif) != NULL)
            return 1;
    }
    return 0;
}

/* 1 si le texte contient un mot-clé ou une exclusion, et *t reçoit le type qu'il donne ; 0 sinon
 * (texte NULL, aucun mot-clé, mémoire insuffisante), *t inchangé. */
static int type_texte(const char *texte, TypeEvenement *t)
{
    if (texte == NULL)
        return 0;
    char *normalise = normaliser(texte);
    if (normalise == NULL)
        return 0;
    int trouve = 1;
    if (contient(normalise, MOTS_AUTRE))
        *t = EVT_AUTRE;
    else if (contient(normalise, MOTS_EXAMEN))
        *t = EVT_EXAMEN;
    else if (contient(normalise, MOTS_DEVOIR))
        *t = EVT_DEVOIR;
    else if (contient(normalise, MOTS_ATELIER))
        *t = EVT_ATELIER;
    else
        trouve = 0;
    free(normalise);
    return trouve;
}

TypeEvenement evenement_type(const char *titre, const char *description)
{
    TypeEvenement t = EVT_AUTRE;
    if (!type_texte(titre, &t))
        type_texte(description, &t);
    return t;
}

Priorite echeance_priorite(TypeEvenement t, int64_t debut, int64_t fin, int64_t maintenant)
{
    /* Terminé (fin exclue) ; sans durée, ou fin incohérente, dès que debut est passé. */
    int termine = fin > debut ? maintenant >= fin : maintenant > debut;
    if (termine)
        return PRIO_BASSE;
    /* En cours : délai nul. À venir : écart exact en non signé, debut - maintenant pouvant
     * dépasser INT64_MAX. */
    uint64_t delai = debut <= maintenant ? 0 : (uint64_t)debut - (uint64_t)maintenant;
    switch (t) {
    case EVT_EXAMEN:
        return delai <= 3 * JOUR ? PRIO_HAUTE : delai <= 14 * JOUR ? PRIO_NORMALE : PRIO_BASSE;
    case EVT_DEVOIR:
        return delai <= 3 * JOUR ? PRIO_HAUTE : delai <= 7 * JOUR ? PRIO_NORMALE : PRIO_BASSE;
    default:
        return delai <= 2 * JOUR ? PRIO_NORMALE : PRIO_BASSE;
    }
}

const char *evenement_type_nom(TypeEvenement t)
{
    switch (t) {
    case EVT_EXAMEN:  return "examen";
    case EVT_DEVOIR:  return "devoir";
    case EVT_ATELIER: return "atelier";
    default:          return "autre";
    }
}

const char *priorite_nom(Priorite p)
{
    switch (p) {
    case PRIO_HAUTE:   return "haute";
    case PRIO_NORMALE: return "normale";
    default:           return "basse";
    }
}
