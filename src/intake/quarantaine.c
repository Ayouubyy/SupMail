/* quarantaine.c — copie nettoyée d'un e-mail en quarantaine (voir quarantaine.h). */
#include "intake/quarantaine.h"
#include "mime/encodage.h"
#include "util/erreurs.h"
#include "util/plateforme.h"
#include "util/sha256.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define FRONTIERE     "=_SupMail_quarantaine_"
#define FRONTIERE_ALT "=_SupMail_alt"          /* ne sépare que des parties en base64 */
#define LIGNE_PLIAGE  900                      /* au-delà, on replie au prochain blanc (998 max) */

static int egal_insensible(const char *a, const char *b)
{
    for (; *a != '\0' && *b != '\0'; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
    return *a == *b;
}

/* Nom de champ réécrit tel quel : ASCII imprimable sans « : » (RFC 5322 §2.2). */
static int nom_entete_sur(const char *nom)
{
    if (nom == NULL || nom[0] == '\0')
        return 0;
    for (const unsigned char *p = (const unsigned char *)nom; *p != '\0'; p++)
        if (*p < 33 || *p > 126 || *p == ':')
            return 0;
    return 1;
}

/* En-têtes réécrits par la copie, ou qu'elle ne doit pas recopier. */
static int entete_reecrit(const char *nom)
{
    static const char *const NOMS[] = { "MIME-Version", "Content-Type", "Content-Transfer-Encoding",
                                        "Content-Disposition", "X-SupMail-Quarantaine" };
    for (size_t i = 0; i < sizeof NOMS / sizeof NOMS[0]; i++)
        if (egal_insensible(nom, NOMS[i]))
            return 1;
    return 0;
}

/* « nom: valeur » replié au premier blanc après LIGNE_PLIAGE colonnes (le blanc ouvre la ligne
 * suivante : la valeur dépliée reste identique). CR, LF et NUL ne peuvent pas y être (valeur
 * dépliée) ; on les remplace quand même par une espace. */
static void ecrire_entete(Chaine *c, const char *nom, const char *valeur)
{
    chaine_ajouter_texte(c, nom);
    chaine_ajouter_texte(c, ": ");
    size_t col = strlen(nom) + 2;
    for (const char *p = valeur; *p != '\0'; p++) {
        char ch = (*p == '\r' || *p == '\n') ? ' ' : *p;
        if ((ch == ' ' || ch == '\t') && col >= LIGNE_PLIAGE) {
            chaine_ajouter_texte(c, "\r\n");
            col = 0;
        }
        chaine_ajouter_octet(c, (unsigned char)ch);
        col++;
    }
    chaine_ajouter_texte(c, "\r\n");
}

/* Type annoncé gardé s'il est de la forme type/sous-type en caractères sûrs. */
static int type_sur(const char *t)
{
    if (t == NULL)
        return 0;
    size_t n = strlen(t), barres = 0;
    if (n == 0 || n > 100 || t[0] == '/' || t[n - 1] == '/')
        return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)t[i];
        if (ch == '/')
            barres++;
        else if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')
                   || strchr("!#$&^_.+-", ch) != NULL))
            return 0;
    }
    return barres == 1;
}

static int cid_sur(const char *cid)
{
    if (cid == NULL)
        return 0;
    size_t n = strlen(cid);
    if (n == 0 || n > 200)
        return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)cid[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')
              || (ch != '\0' && strchr(".@_$%+=-", ch) != NULL)))
            return 0;
    }
    return 1;
}

static int est_message(const PieceJointe *p)
{
    return p->type_declare != NULL && strcmp(p->type_declare, "message/rfc822") == 0;
}

static int retiree(const RapportSecurite *r, size_t k)
{
    return r->verdicts != NULL && r->verdicts[k].verdict == VERDICT_BLOQUE;
}

static int pour_la_copie(const RapportSecurite *r, size_t k)
{
    return r->conteneurs == NULL || r->conteneurs[k] == 0;
}

/* Une pièce écrite telle quelle (message transféré gardé) contient-elle motif ? */
static int contient(const unsigned char *d, size_t n, const char *motif)
{
    size_t m = strlen(motif);
    for (size_t i = 0; d != NULL && m <= n && i <= n - m; i++)
        if (d[i] == (unsigned char)motif[0] && memcmp(d + i, motif, m) == 0)
            return 1;
    return 0;
}

static int frontiere_libre(const Email *e, const RapportSecurite *r, const char *f)
{
    for (size_t k = 0; k < e->nb_pieces; k++) {
        const PieceJointe *p = &e->pieces[k];
        if (pour_la_copie(r, k) && !retiree(r, k) && est_message(p) && contient(p->donnees, p->taille, f))
            return 0;
    }
    return 1;
}

/* Frontière absente des messages écrits tels quels : FRONTIERE "0", sinon dérivée de l'empreinte
 * de leur contenu (un message ne peut pas contenir l'empreinte de lui-même). */
static int choisir_frontiere(const Email *e, const RapportSecurite *r, char f[64])
{
    snprintf(f, 64, FRONTIERE "0");
    if (frontiere_libre(e, r, f))
        return SM_OK;
    for (unsigned essai = 0; essai < 8; essai++) {
        Sha256 s;
        sha256_init(&s);
        for (size_t k = 0; k < e->nb_pieces; k++)
            if (e->pieces[k].donnees != NULL)
                sha256_maj(&s, e->pieces[k].donnees, e->pieces[k].taille);
        sha256_maj(&s, &essai, sizeof essai);
        unsigned char condensat[32];
        sha256_fin(&s, condensat);
        char hex[17];
        octets_vers_hex(condensat, 8, hex);
        snprintf(f, 64, FRONTIERE "%s", hex);
        if (frontiere_libre(e, r, f))
            return SM_OK;
    }
    return SM_ERR_FORMAT;
}

static void partie_texte(Chaine *c, const char *type, const char *texte)
{
    chaine_ajouter_texte(c, "Content-Type: ");
    chaine_ajouter_texte(c, type);
    chaine_ajouter_texte(c, "; charset=utf-8\r\nContent-Transfer-Encoding: base64\r\n\r\n");
    encodage_base64(c, texte, strlen(texte));
}

static void ecrire_corps(Chaine *c, const Email *e)
{
    if (e->texte != NULL && e->html != NULL) {
        chaine_ajouter_texte(c, "Content-Type: multipart/alternative; boundary=\"" FRONTIERE_ALT
                                "\"\r\n\r\n--" FRONTIERE_ALT "\r\n");
        partie_texte(c, "text/plain", e->texte);
        chaine_ajouter_texte(c, "--" FRONTIERE_ALT "\r\n");
        partie_texte(c, "text/html", e->html);
        chaine_ajouter_texte(c, "--" FRONTIERE_ALT "--\r\n");
    } else if (e->html != NULL) {
        partie_texte(c, "text/html", e->html);
    } else {
        partie_texte(c, "text/plain", e->texte != NULL ? e->texte : "");
    }
}

/* Note qui remplace une pièce retirée. */
static void ecrire_note(Chaine *c, const PieceJointe *p, const VerdictPiece *v)
{
    const char *nom = p->nom != NULL && p->nom[0] != '\0' ? p->nom : "piece";
    char hex[65];
    if (p->donnees != NULL)
        sha256_hex(p->donnees, p->taille, hex);
    else
        sha256_hex("", 0, hex);
    Chaine note, nom_note;
    chaine_init(&note);
    chaine_init(&nom_note);
    chaine_printf(&note, "Pi\xC3\xA8" "ce jointe retir\xC3\xA9" "e par SupMail (quarantaine).\r\n"
                         "Nom : %s\r\nTaille : %zu octets\r\nSHA-256 : %s\r\nRaison : %s\r\n",
                  nom, p->taille, hex, v->raison);
    chaine_printf(&nom_note, "%s.supmail-retiree.txt", nom);
    chaine_ajouter_texte(c, "Content-Type: text/plain; charset=utf-8\r\nContent-Disposition: attachment");
    encodage_parametre(c, "filename", nom_note.donnees != NULL ? nom_note.donnees : "piece.txt");
    chaine_ajouter_texte(c, "\r\nContent-Transfer-Encoding: base64\r\n\r\n");
    encodage_base64(c, note.donnees != NULL ? note.donnees : "", note.taille);
    if (note.echec || nom_note.echec)
        c->echec = 1;
    chaine_liberer(&note);
    chaine_liberer(&nom_note);
}

static void ecrire_piece(Chaine *c, const PieceJointe *p)
{
    int message = est_message(p);
    chaine_ajouter_texte(c, "Content-Type: ");
    chaine_ajouter_texte(c, type_sur(p->type_declare) ? p->type_declare : "application/octet-stream");
    chaine_ajouter_texte(c, "\r\nContent-Disposition: ");
    chaine_ajouter_texte(c, p->en_ligne ? "inline" : "attachment");
    if (p->nom != NULL)
        encodage_parametre(c, "filename", p->nom);
    if (cid_sur(p->content_id)) {
        chaine_ajouter_texte(c, "\r\nContent-ID: <");
        chaine_ajouter_texte(c, p->content_id);
        chaine_ajouter_texte(c, ">");
    }
    if (message) {
        /* RFC 2046 §5.2.1 : un message/rfc822 n'est pas encodé ; la frontière a été choisie pour
         * ne pas y figurer. */
        chaine_ajouter_texte(c, "\r\n\r\n");
        if (p->donnees != NULL)
            chaine_ajouter(c, p->donnees, p->taille);
        chaine_ajouter_texte(c, "\r\n");
    } else {
        chaine_ajouter_texte(c, "\r\nContent-Transfer-Encoding: base64\r\n\r\n");
        if (p->donnees != NULL)
            encodage_base64(c, p->donnees, p->taille);
    }
}

int quarantaine_copie(const Email *e, const RapportSecurite *r, Chaine *sortie)
{
    if (e == NULL || r == NULL || sortie == NULL || (e->nb_pieces > 0 && e->pieces == NULL))
        return SM_ERR_ARGUMENT;
    chaine_vider(sortie);
    sortie->echec = 0;
    char frontiere[64];
    if (choisir_frontiere(e, r, frontiere) != SM_OK)
        return SM_ERR_FORMAT;
    size_t retirees = 0;
    for (size_t k = 0; k < e->nb_pieces; k++)
        if (pour_la_copie(r, k) && retiree(r, k))
            retirees++;

    if (e->importe)
        chaine_ajouter_texte(sortie, MIME_MARQUE_IMPORT);
    for (size_t i = 0; i < e->entetes.nb; i++) {
        const Entete *h = &e->entetes.liste[i];
        if (nom_entete_sur(h->nom) && !entete_reecrit(h->nom))
            ecrire_entete(sortie, h->nom, h->valeur != NULL ? h->valeur : "");
    }
    chaine_printf(sortie, "X-SupMail-Quarantaine: copie-nettoyee; pieces-retirees=%zu\r\n", retirees);
    chaine_printf(sortie, "MIME-Version: 1.0\r\nContent-Type: multipart/mixed; boundary=\"%s\"\r\n\r\n",
                  frontiere);
    chaine_printf(sortie, "--%s\r\n", frontiere);
    ecrire_corps(sortie, e);
    for (size_t k = 0; k < e->nb_pieces; k++) {
        if (!pour_la_copie(r, k))
            continue;
        chaine_printf(sortie, "--%s\r\n", frontiere);
        if (retiree(r, k))
            ecrire_note(sortie, &e->pieces[k], &r->verdicts[k]);
        else
            ecrire_piece(sortie, &e->pieces[k]);
    }
    chaine_printf(sortie, "--%s--\r\n", frontiere);
    return sortie->echec ? SM_ERR_MEMOIRE : SM_OK;
}

int quarantaine_ecrire(const char *chemin, const Email *e, const RapportSecurite *r)
{
    if (chemin == NULL)
        return SM_ERR_ARGUMENT;
    Chaine c;
    chaine_init(&c);
    int code = quarantaine_copie(e, r, &c);
    if (code == SM_OK)
        code = pf_ecrire_fichier(chemin, c.donnees != NULL ? c.donnees : "", c.taille);
    chaine_liberer(&c);
    return code;
}
