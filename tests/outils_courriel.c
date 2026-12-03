/* outils_courriel.c — e-mails fabriqués pour les tests (voir outils_courriel.h). */
#include "outils_courriel.h"
#include "mime/encodage.h"
#include "util/erreurs.h"

#include <stdio.h>
#include <string.h>

#define FRONTIERE_ALT "=_mt_alt"

static void partie_texte(Chaine *c, const char *type, const char *texte)
{
    chaine_printf(c, "Content-Type: %s; charset=utf-8\r\nContent-Transfer-Encoding: base64\r\n\r\n",
                  type);
    encodage_base64(c, texte, strlen(texte));
}

static void corps(Chaine *c, const char *texte, const char *html)
{
    if (texte != NULL && html != NULL) {
        chaine_ajouter_texte(c, "Content-Type: multipart/alternative; boundary=\"" FRONTIERE_ALT
                                "\"\r\n\r\n--" FRONTIERE_ALT "\r\n");
        partie_texte(c, "text/plain", texte);
        chaine_ajouter_texte(c, "--" FRONTIERE_ALT "\r\n");
        partie_texte(c, "text/html", html);
        chaine_ajouter_texte(c, "--" FRONTIERE_ALT "--\r\n");
    } else if (html != NULL) {
        partie_texte(c, "text/html", html);
    } else {
        partie_texte(c, "text/plain", texte != NULL ? texte : "");
    }
}

static int contient(const void *d, size_t n, const char *motif)
{
    size_t m = strlen(motif);
    const unsigned char *p = d;
    for (size_t i = 0; d != NULL && m <= n && i <= n - m; i++)
        if (memcmp(p + i, motif, m) == 0)
            return 1;
    return 0;
}

int mt_courriel(Chaine *sortie, const char *entetes, const char *texte, const char *html,
                const MtPiece *pieces, size_t nb)
{
    chaine_vider(sortie);
    sortie->echec = 0;
    chaine_ajouter_texte(sortie, entetes != NULL ? entetes : "");
    chaine_ajouter_texte(sortie, "MIME-Version: 1.0\r\n");
    if (nb == 0) {
        corps(sortie, texte, html);
        return sortie->echec ? -1 : 0;
    }
    /* Frontière absente des messages joints tels quels (un message transféré a la sienne). */
    char frontiere[32];
    for (unsigned k = 0;; k++) {
        snprintf(frontiere, sizeof frontiere, "=_mt_mixte_%u", k);
        size_t i = 0;
        while (i < nb && !contient(pieces[i].donnees, pieces[i].taille, frontiere))
            i++;
        if (i == nb)
            break;
    }
    chaine_printf(sortie, "Content-Type: multipart/mixed; boundary=\"%s\"\r\n\r\n--%s\r\n",
                  frontiere, frontiere);
    corps(sortie, texte, html);
    for (size_t i = 0; i < nb; i++) {
        const MtPiece *p = &pieces[i];
        int message = p->type != NULL && strcmp(p->type, "message/rfc822") == 0;
        chaine_printf(sortie, "--%s\r\nContent-Type: %s\r\nContent-Disposition: attachment",
                      frontiere, p->type != NULL ? p->type : "application/octet-stream");
        if (p->nom != NULL)
            encodage_parametre(sortie, "filename", p->nom);
        if (message) {
            chaine_ajouter_texte(sortie, "\r\n\r\n");
            chaine_ajouter(sortie, p->donnees, p->taille);
            chaine_ajouter_texte(sortie, "\r\n");
        } else {
            chaine_ajouter_texte(sortie, "\r\nContent-Transfer-Encoding: base64\r\n\r\n");
            encodage_base64(sortie, p->donnees, p->taille);
        }
    }
    chaine_printf(sortie, "--%s--\r\n", frontiere);
    return sortie->echec ? -1 : 0;
}
