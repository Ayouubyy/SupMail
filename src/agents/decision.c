/* decision.c — règles de décision du §8 et mode sans IA (voir decision.h). */
#include "agents/decision.h"
#include "util/erreurs.h"
#include "util/journal.h"
#include "util/utf8.h"

#include <stdio.h>
#include <string.h>

const char *decision_regle_nom(RegleDecision r)
{
    switch (r) {
    case DECISION_SUSPECT:    return "suspect";
    case DECISION_ACCORD:     return "accord";
    case DECISION_REGLE_SURE: return "regle_sure";
    case DECISION_IA:         return "ia";
    case DECISION_REGLES:     break;
    }
    return "regles";
}

static float borner(float x)
{
    if (!(x >= 0.0f))   /* NaN compris */
        return 0.0f;
    return x > 1.0f ? 1.0f : x;
}

/* SUSPECT (F8) : le résultat des règles s'il l'est déjà, sinon reconstruit. */
static void suspect_rendre(const Classification *regles, Classification *out)
{
    if (regles->categorie == CAT_SUSPECT) {
        *out = *regles;
        return;
    }
    memset(out, 0, sizeof *out);
    out->categorie = CAT_SUSPECT;
    out->confiance = 1.0f;
    snprintf(out->justification, sizeof out->justification,
             "signal\xC3\xA9 par les contr\xC3\xB4les de s\xC3\xA9" "curit\xC3\xA9");
}

/* Longueur (octets) du préfixe UTF-8 valide de s, au plus max octets. */
static size_t prefixe_valide(const char *s, size_t max)
{
    size_t i = 0;
    while (i < max && s[i] != '\0') {
        size_t l = utf8_sequence_valide((const unsigned char *)s + i, max - i);
        if (l == 0)
            break;
        i += l;
    }
    return i;
}

/*
 * justification ← note + " ; " + justification, coupée à CLASSIFICATION_JUSTIFICATION_POINTS
 * points de code (et à la taille du tableau). La note (UTF-8 valide seulement : elle s'arrête au
 * premier octet invalide) passe d'abord.
 */
static void noter_justification(Classification *c, const char *note)
{
    char tampon[2 * (sizeof c->justification - 1) + 3 + 1];   /* note, " ; ", justification, NUL */
    size_t n = 0;
    size_t ln = prefixe_valide(note, sizeof c->justification - 1);
    memcpy(tampon, note, ln);
    n = ln;
    size_t lj = prefixe_valide(c->justification, sizeof c->justification - 1);
    if (lj > 0) {
        memcpy(tampon + n, " ; ", 3);
        n += 3;
        memcpy(tampon + n, c->justification, lj);
        n += lj;
    }
    tampon[n] = '\0';
    size_t coupe = utf8_couper(tampon, CLASSIFICATION_JUSTIFICATION_POINTS);
    while (coupe >= sizeof c->justification) {   /* points de 4 octets : la taille d'abord */
        coupe--;
        while (coupe > 0 && ((unsigned char)tampon[coupe] & 0xC0) == 0x80)
            coupe--;
    }
    while (coupe > 0 && tampon[coupe - 1] == ' ')
        coupe--;
    memcpy(c->justification, tampon, coupe);
    c->justification[coupe] = '\0';
}

int decision_classer(const Classification *regles, int tres_sure, const ResultatCategorie *ia,
                     int suspect, const char *note, Decision *out)
{
    if (out != NULL)
        memset(out, 0, sizeof *out);
    if (regles == NULL || out == NULL)
        return SM_ERR_ARGUMENT;
    out->source = SOURCE_REGLE;

    /* 1. F8 : la sécurité l'emporte sur tout. */
    if (suspect || regles->categorie == CAT_SUSPECT || (ia != NULL && ia->suspect)) {
        suspect_rendre(regles, &out->classification);
        out->classification.confiance = borner(out->classification.confiance);
        out->regle = DECISION_SUSPECT;
        return SM_OK;
    }

    if (ia == NULL || ia->source != SOURCE_IA) {
        /* 2. Pas de réponse de l'IA acceptée. */
        out->classification = *regles;
        out->regle = DECISION_REGLES;
        out->a_verifier = ia != NULL && ia->a_verifier;
    } else if (ia->classification.categorie == regles->categorie) {
        /* 3. Accord : confiance augmentée. */
        float a = borner(regles->confiance), b = borner(ia->classification.confiance);
        float c = (a > b ? a : b) + DECISION_BONUS_ACCORD;
        out->classification = ia->classification;
        out->classification.confiance = c > DECISION_CONFIANCE_MAX ? DECISION_CONFIANCE_MAX : c;
        out->source = SOURCE_IA;
        out->regle = DECISION_ACCORD;
    } else if (tres_sure) {
        /* 4. Règle très sûre : elle l'emporte, avec la note de l'agent f. */
        out->classification = *regles;
        char defaut[64];
        if (note == NULL || note[0] == '\0') {
            const char *nom = categorie_valide((int)ia->classification.categorie)
                                  ? categorie_nom(ia->classification.categorie) : "?";
            snprintf(defaut, sizeof defaut, "l'IA proposait %s", nom);
            note = defaut;
        }
        noter_justification(&out->classification, note);
        out->regle = DECISION_REGLE_SURE;
    } else {
        /* 5. La réponse gardée de l'IA. */
        out->classification = ia->classification;
        out->source = SOURCE_IA;
        out->regle = DECISION_IA;
    }
    out->classification.confiance = borner(out->classification.confiance);
    if (out->classification.confiance < DECISION_SEUIL)   /* F9 */
        out->a_verifier = 1;
    return SM_OK;
}

/* ---- Mode sans IA ---- */

void mode_ia_init(ModeIa *m)
{
    if (m != NULL)
        m->etat = MODE_IA_INCONNU;
}

int mode_ia_sans_ia(const ModeIa *m)
{
    return m == NULL || m->etat != MODE_IA_AVEC;
}

int mode_ia_noter(ModeIa *m, EtatModeIa etat, IaCause cause)
{
    if (m == NULL || etat == MODE_IA_INCONNU)
        return 0;
    if (etat != MODE_IA_AVEC && etat != MODE_IA_DESACTIVEE && etat != MODE_IA_INDISPONIBLE)
        etat = MODE_IA_INDISPONIBLE;
    int avant = m->etat == MODE_IA_INCONNU ? -1 : m->etat == MODE_IA_AVEC;
    int apres = etat == MODE_IA_AVEC;
    m->etat = etat;
    if (avant == apres)
        return 0;
    if (apres)
        journal_ecrire(J_INFO, "IA locale : disponible, classement avec l'IA");
    else if (etat == MODE_IA_DESACTIVEE)
        journal_ecrire(J_INFO, "IA locale : mode sans IA (d\xC3\xA9sactiv\xC3\xA9" "e : --sans-ia ou r\xC3\xA9glages)");
    else
        journal_ecrire(J_INFO, "IA locale : mode sans IA (serveur indisponible : %s)",
                       client_ia_cause_texte(cause));
    return 1;
}

EtatModeIa mode_ia_etat(const ContexteIa *ctx, IaCause *cause)
{
    if (cause != NULL)
        *cause = IA_CAUSE_AUCUNE;
    if (ctx == NULL || ctx->client == NULL)
        return MODE_IA_DESACTIVEE;
    if (client_ia_disponible(ctx->client))
        return MODE_IA_AVEC;
    if (cause != NULL)
        *cause = client_ia_cause(ctx->client);
    return MODE_IA_INDISPONIBLE;
}

int mode_ia_observer(ModeIa *m, const ContexteIa *ctx)
{
    IaCause cause = IA_CAUSE_AUCUNE;
    EtatModeIa etat = mode_ia_etat(ctx, &cause);
    mode_ia_noter(m, etat, cause);
    return etat == MODE_IA_AVEC;
}
