/* relecteur.c — agent f : relectures de b et c en cas de désaccord (voir relecteur.h). */
#include "agents/relecteur.h"
#include "util/erreurs.h"

#include <stdio.h>
#include <string.h>

#define INSTANT_MAX 253402300799LL   /* 9999-12-31T23:59:59Z */

static const char *nom(Categorie c)
{
    return categorie_valide((int)c) ? categorie_nom(c) : "?";
}

/* a et b en désaccord : b a une réponse de l'IA, a un avis, et ce n'est pas le même. */
static int en_desaccord(const Classification *regles, const ResultatCategorie *b)
{
    return b->source == SOURCE_IA && regles->categorie != CAT_INCONNU &&
           b->classification.categorie != regles->categorie;
}

static int relire_b(const ContexteIa *ctx, Arene *a, const PromptEntree *entree,
                    const Classification *regles, int tres_sure, ResultatCategorie *b,
                    ResultatRelecteur *out)
{
    if (!en_desaccord(regles, b))
        return SM_OK;
    out->ia_initiale = b->classification.categorie;
    Categorie precedente = b->classification.categorie;
    for (int i = 0; !tres_sure && i < RELECTEUR_RELANCES_MAX; i++) {
        Classification nouvelle = b->classification;
        DemandeIa d;
        int code = agent_categorie_relire(ctx, a, entree, regles, precedente, &nouvelle, &d);
        if (code != SM_OK)
            return code;
        if (d.issue == IA_ISSUE_SANS_IA)
            break;   /* pas d'IA, ou plus de budget : rien n'a été relu */
        out->relectures_b++;
        if (d.issue != IA_ISSUE_ACCEPTEE)
            continue;   /* rejetée : la réponse précédente reste */
        b->classification = nouvelle;
        if (nouvelle.categorie == regles->categorie || nouvelle.categorie == precedente)
            break;   /* b rejoint les règles, ou confirme sa réponse */
        precedente = nouvelle.categorie;
    }
    out->desaccord = en_desaccord(regles, b);
    if (out->desaccord)
        snprintf(out->note, sizeof out->note, "relecture : l'IA %s %s",
                 out->relectures_b > 0 ? "maintient" : "proposait", nom(b->classification.categorie));
    else
        snprintf(out->note, sizeof out->note, "relecture : l'IA rejoint les r\xC3\xA8gles (%s)",
                 nom(regles->categorie));
    return SM_OK;
}

static int relire_c(const ContexteIa *ctx, Arene *a, const PromptEntree *entree, int64_t reception,
                    ResultatEvenements *c, ResultatRelecteur *out)
{
    for (int i = 0; c->contradictions > 0 && i < RELECTEUR_RELANCES_MAX; i++) {
        unsigned char avant[AGENT_EVENEMENTS_REGLES_MAX];
        memcpy(avant, c->contredite, sizeof avant);
        DemandeIa d;
        int code = agent_evenements_relire(ctx, a, entree, reception, c, &d);
        if (code != SM_OK)
            return code;
        if (d.issue == IA_ISSUE_SANS_IA)
            break;
        out->relectures_c++;
        if (d.issue == IA_ISSUE_ACCEPTEE && memcmp(avant, c->contredite, sizeof avant) == 0)
            break;   /* les mêmes dates restent contredites : la même demande, la même réponse */
    }
    return SM_OK;
}

int relecteur_relire(const ContexteIa *ctx, Arene *a, const PromptEntree *entree,
                     const Classification *regles, int tres_sure, int64_t reception,
                     ResultatCategorie *b, ResultatEvenements *c, ResultatRelecteur *out)
{
    if (out != NULL) {
        memset(out, 0, sizeof *out);
        out->ia_initiale = CAT_INCONNU;
    }
    if (a == NULL || entree == NULL || regles == NULL || out == NULL || reception < 1 ||
        reception > INSTANT_MAX)
        return SM_ERR_ARGUMENT;
    if (regles->categorie == CAT_SUSPECT)
        return SM_OK;   /* F8 : rien d'un e-mail signalé ne repart à l'IA */
    if (b != NULL && !b->suspect) {
        int code = relire_b(ctx, a, entree, regles, tres_sure, b, out);
        if (code != SM_OK)
            return code;
    }
    if (c != NULL && !c->suspect)
        return relire_c(ctx, a, entree, reception, c, out);
    return SM_OK;
}
