/* porte.c — porte d'entrée (voir porte.h). */
#include "security/porte.h"
#include "mime/avertissements.h"
#include "util/erreurs.h"

#define COUCHE "porte"

static int non_vide(const char *s)
{
    return s != NULL && s[0] != '\0';
}

/* Pièces dont la taille décodée dépasse pj_max : une seule alerte, qui donne leur nombre et la
 * plus grosse (rang à partir de 1). */
static int verifier_tailles(const Email *e, uint64_t pj_max, ListeAlertes *alertes)
{
    if (e->pieces == NULL)
        return SM_OK;
    size_t nb = 0, rang = 0;
    uint64_t plus_grosse = 0;
    for (size_t i = 0; i < e->nb_pieces; i++) {
        uint64_t taille = (uint64_t)e->pieces[i].taille;
        if (taille <= pj_max)
            continue;
        nb++;
        if (taille > plus_grosse) {
            plus_grosse = taille;
            rang = i + 1;
        }
    }
    if (nb == 0)
        return SM_OK;
    return alertes_ajouter(alertes, COUCHE, "pj_trop_grosse", GRAV_HAUTE,
                           "%zu piece%s au-dela de %llu octets ; la plus grosse : piece %zu, %llu octets",
                           nb, nb > 1 ? "s" : "", (unsigned long long)pj_max, rang,
                           (unsigned long long)plus_grosse);
}

/* Toutes les pièces comptent, images en ligne et pièces des messages transférés comprises. Le
 * détail dit combien sont « en ligne » (Content-Disposition: inline ou Content-ID). */
static int verifier_nombre(const Email *e, size_t nb_pj_max, ListeAlertes *alertes)
{
    if (e->nb_pieces <= nb_pj_max)
        return SM_OK;
    size_t en_ligne = 0;
    for (size_t i = 0; e->pieces != NULL && i < e->nb_pieces; i++)
        if (e->pieces[i].en_ligne || e->pieces[i].content_id != NULL)
            en_ligne++;
    return alertes_ajouter(alertes, COUCHE, "trop_de_pj", GRAV_HAUTE,
                           "%zu pieces jointes, dont %zu en ligne (maximum %zu)",
                           e->nb_pieces, en_ligne, nb_pj_max);
}

/* From avec une adresse lisible, et Date ou X-SupMail-Recu. */
static int verifier_entetes(const Email *e, ListeAlertes *alertes)
{
    /* En-têtes reconstruits par la macro : AV_ENTETES_SYNTHETIQUES n'est jamais posé dans une copie
     * importée (mime.c ignore alors X-SupMail-Entetes) ; le test sur importe double la garde. */
    if ((e->avertissements & AV_ENTETES_SYNTHETIQUES) && !e->importe)
        return SM_OK;

    int from_ok = non_vide(e->de_adresse);
    int date_ok = e->date_envoi != 0
               || non_vide(entetes_trouver(&e->entetes, "Date"))
               || (!e->importe && (e->date_reception != 0
                                   || non_vide(entetes_trouver(&e->entetes, "X-SupMail-Recu"))));
    if (from_ok && date_ok)
        return SM_OK;

    const char *from = "";
    if (!from_ok)
        from = entetes_trouver(&e->entetes, "From") == NULL ? "From absent" : "From sans adresse lisible";
    return alertes_ajouter(alertes, COUCHE, "entetes_manquants", GRAV_HAUTE, "%s%s%s", from,
                           !from_ok && !date_ok ? " ; " : "",
                           date_ok ? "" : "ni Date ni X-SupMail-Recu");
}

int porte_verifier(const Email *e, const ConfigPorte *c, ListeAlertes *alertes)
{
    if (e == NULL || alertes == NULL)
        return SM_ERR_ARGUMENT;
    ConfigPorte defaut = { PORTE_PJ_MAX_DEFAUT, PORTE_NB_PJ_MAX_DEFAUT };
    if (c == NULL)
        c = &defaut;

    int code = verifier_tailles(e, c->pj_max, alertes);
    if (code == SM_OK)
        code = verifier_nombre(e, c->nb_pj_max, alertes);
    if (code == SM_OK)
        code = verifier_entetes(e, alertes);
    return code;
}
