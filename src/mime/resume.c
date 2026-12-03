/*
 * resume.c — résumé texte d'un e-mail analysé.
 * Sert aux tests (fichiers .attendu) et à la commande « supmail analyser ».
 */
#include "mime/avertissements.h"
#include "mime/email.h"
#include "util/erreurs.h"
#include "util/utf8.h"

#include <string.h>

#define DEBUT_TEXTE_MAX 80   /* octets */

/* Première ligne du texte (CR retiré), coupée à 80 octets sans casser un caractère UTF-8. */
static void ajouter_debut_texte(Chaine *sortie, const char *texte)
{
    if (texte == NULL)
        return;
    size_t fin = strcspn(texte, "\r\n");
    size_t lg = 0;
    while (lg < fin) {
        size_t pas = utf8_couper(texte + lg, 1);
        if (pas == 0 || lg + pas > fin || lg + pas > DEBUT_TEXTE_MAX)
            break;
        lg += pas;
    }
    chaine_ajouter(sortie, texte, lg);
}

void email_resumer(const Email *e, int code, Chaine *sortie)
{
    chaine_printf(sortie, "resultat: %s\n", sm_code_texte(code));
    if (e == NULL)
        return;
    chaine_printf(sortie, "message_id: %s\n", e->message_id);
    chaine_printf(sortie, "de_nom: %s\n", e->de_nom);
    chaine_printf(sortie, "de_adresse: %s\n", e->de_adresse);
    chaine_printf(sortie, "domaine: %s\n", e->domaine);
    chaine_printf(sortie, "objet: %s\n", e->objet);
    chaine_printf(sortie, "date_envoi: %lld\n", (long long)e->date_envoi);
    chaine_printf(sortie, "date_reception: %lld\n", (long long)e->date_reception);
    chaine_ajouter_texte(sortie, "texte_debut: ");
    ajouter_debut_texte(sortie, e->texte);
    chaine_ajouter_texte(sortie, "\n");
    if (e->texte_inclus != NULL) {
        /* Seulement s'il y a un message transféré : première ligne après le séparateur. */
        const char *apres = strchr(e->texte_inclus, '\n');
        chaine_ajouter_texte(sortie, "texte_inclus_debut: ");
        ajouter_debut_texte(sortie, apres ? apres + 1 : e->texte_inclus);
        chaine_ajouter_texte(sortie, "\n");
    }
    chaine_printf(sortie, "html_present: %d\n", e->html != NULL);
    chaine_printf(sortie, "profondeur_max: %d\n", e->profondeur_max);
    chaine_printf(sortie, "nb_pieces: %zu\n", e->nb_pieces);
    for (size_t i = 0; i < e->nb_pieces; i++) {
        const PieceJointe *p = &e->pieces[i];
        chaine_printf(sortie, "piece: %s | %s | %zu | %d\n", p->nom, p->type_declare, p->taille, p->en_ligne);
    }
    chaine_ajouter_texte(sortie, "avertissements: ");
    avertissements_texte(e->avertissements, sortie);
    chaine_ajouter_texte(sortie, "\n");
}
