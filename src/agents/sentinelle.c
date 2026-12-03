/* sentinelle.c — agent e : toutes les couches de sécurité appliquées (voir sentinelle.h). */
#include "agents/sentinelle.h"
#include "util/erreurs.h"

#include <stdio.h>
#include <string.h>

static const struct {
    unsigned    bit;
    const char *nom;
} COUCHES[] = {
    { SECURITE_PORTE, "porte" },           { SECURITE_PJ, "pj" },
    { SECURITE_EXPEDITEUR, "expediteur" }, { SECURITE_EXTRACTION, "extraction" },
    { SECURITE_MASQUAGE, "masquage" },
};

unsigned sentinelle_manquantes(const RapportSecurite *r)
{
    return r == NULL ? SECURITE_TOUTES : SECURITE_TOUTES & ~r->couches;
}

/* Quarantaine : statut, gravité, SUSPECT et alerte (noms des couches seulement). */
static int mettre_en_quarantaine(RapportSecurite *r, unsigned manquantes)
{
    r->statut = "quarantaine";
    r->gravite = GRAV_HAUTE;
    r->suspect = 1;
    char noms[96];
    size_t l = 0;
    noms[0] = '\0';
    for (size_t i = 0; i < sizeof COUCHES / sizeof COUCHES[0]; i++) {
        if (!(manquantes & COUCHES[i].bit))
            continue;
        int n = snprintf(noms + l, sizeof noms - l, "%s%s", l > 0 ? ", " : "", COUCHES[i].nom);
        if (n < 0 || (size_t)n >= sizeof noms - l)
            break;
        l += (size_t)n;
    }
    return alertes_ajouter(&r->alertes, SENTINELLE_COUCHE, SENTINELLE_REGLE, GRAV_HAUTE,
                           "couches manquantes : %s", noms);
}

int sentinelle_controler(RapportSecurite *r, SentinelleRelancer relancer, void *contexte,
                         ResultatSentinelle *out)
{
    if (out != NULL) {
        memset(out, 0, sizeof *out);
        out->verdict = SENTINELLE_QUARANTAINE;
        out->manquantes = SECURITE_TOUTES;
    }
    if (r == NULL || out == NULL)
        return SM_ERR_ARGUMENT;

    out->manquantes = sentinelle_manquantes(r);
    if (out->manquantes == 0) {
        out->verdict = SENTINELLE_OK;
        return SM_OK;
    }
    if (relancer != NULL) {   /* l'e-mail repart au début, une seule fois */
        out->relances = 1;
        int code = relancer(contexte, r);
        if (code != SM_OK)
            return code;
        out->manquantes = sentinelle_manquantes(r);
        if (out->manquantes == 0) {
            out->verdict = SENTINELLE_RELANCE_OK;
            return SM_OK;
        }
    }
    return mettre_en_quarantaine(r, out->manquantes) == SM_OK ? SM_OK : SM_ERR_MEMOIRE;
}
