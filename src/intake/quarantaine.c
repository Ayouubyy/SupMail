/* quarantaine.c — copie nettoyée d'un e-mail en quarantaine (voir quarantaine.h). */
#include "intake/quarantaine.h"
#include "mime/encodage.h"
#include "util/erreurs.h"
#include "util/plateforme.h"
#include "util/sha256.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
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

/* ---------- Noms dans quarantaine/ ---------- */

char *quarantaine_nom(const char *dossier, const char *nom, unsigned rang)
{
    if (dossier == NULL || nom == NULL || rang == 0)
        return NULL;
    if (rang == 1)
        return pf_joindre(dossier, nom);
    /* « base-rang.ext » : l'extension est après le dernier point (pas un point de tête). */
    const char *point = strrchr(nom, '.');
    size_t lg_base = point != NULL && point != nom ? (size_t)(point - nom) : strlen(nom);
    const char *ext = nom + lg_base;
    char suffixe[16];
    int ns = snprintf(suffixe, sizeof suffixe, "-%u", rang);
    if (ns < 0 || (size_t)ns >= sizeof suffixe)
        return NULL;
    size_t lg_ext = strlen(ext);
    if (lg_base > SIZE_MAX - (size_t)ns - lg_ext - 1)
        return NULL;
    size_t n = lg_base + (size_t)ns + lg_ext;
    char *autre = malloc(n + 1);
    if (autre == NULL)
        return NULL;
    memcpy(autre, nom, lg_base);
    memcpy(autre + lg_base, suffixe, (size_t)ns);
    memcpy(autre + lg_base + (size_t)ns, ext, lg_ext + 1);
    char *r = pf_joindre(dossier, autre);
    free(autre);
    return r;
}

/* Crée le fichier chemin, exclusivement : NULL s'il existe déjà (*pris = 1) ou en cas d'erreur
 * (*pris = 0). La vérification préalable couvre une bibliothèque C qui ignorerait le « x ». */
static FILE *creer_exclusif(const char *chemin, int *pris)
{
    *pris = 0;
    if (pf_existe(chemin)) {
        *pris = 1;
        return NULL;
    }
    FILE *f = pf_fopen(chemin, "wbx");
    if (f == NULL)
        *pris = pf_existe(chemin);
    return f;
}

int quarantaine_ecrire(const char *dossier, const char *nom, const Email *e, const RapportSecurite *r,
                       char **chemin)
{
    if (chemin != NULL)
        *chemin = NULL;
    if (dossier == NULL || nom == NULL || chemin == NULL)
        return SM_ERR_ARGUMENT;
    Chaine c;
    chaine_init(&c);
    int code = quarantaine_copie(e, r, &c);
    if (code != SM_OK) {
        chaine_liberer(&c);
        return code;
    }
    FILE *f = NULL;
    char *cree = NULL;
    code = SM_ERR_ES;
    for (unsigned rang = 1; rang <= QUARANTAINE_NOMS_MAX; rang++) {
        cree = quarantaine_nom(dossier, nom, rang);
        if (cree == NULL) {
            code = SM_ERR_MEMOIRE;
            break;
        }
        int pris = 0;
        f = creer_exclusif(cree, &pris);
        if (f != NULL || !pris)
            break;                     /* créé, ou erreur qui n'est pas un nom pris */
        free(cree);
        cree = NULL;
    }
    if (f != NULL) {
        /* Sur le disque avant de rendre la main : l'appelant retire ensuite l'original (revue). */
        int ok = c.taille == 0 || fwrite(c.donnees, 1, c.taille, f) == c.taille;
        if (ok && pf_synchroniser(f) != SM_OK)
            ok = 0;
        if (fclose(f) != 0)
            ok = 0;
        if (ok && pf_synchroniser_dossier(dossier) != SM_OK)
            ok = 0;
        if (ok) {
            *chemin = cree;
            cree = NULL;
            code = SM_OK;
        } else {
            pf_supprimer(cree);        /* le fichier que cet appel vient de créer, et lui seul */
        }
    }
    free(cree);
    chaine_liberer(&c);
    return code;
}

int quarantaine_deplacer(const char *source, const char *dossier, const char *nom, char **chemin)
{
    if (chemin != NULL)
        *chemin = NULL;
    if (source == NULL || dossier == NULL || nom == NULL)
        return SM_ERR_ARGUMENT;
    for (unsigned rang = 1; rang <= QUARANTAINE_NOMS_MAX; rang++) {
        char *dest = quarantaine_nom(dossier, nom, rang);
        if (dest == NULL)
            return SM_ERR_MEMOIRE;
        /* pf_renommer refuse un nom pris (sans fenêtre sous POSIX : link) ; il reconnaît aussi le
         * fichier laissé sous ses deux noms par un arrêt brutal pendant un déplacement précédent. */
        if (pf_renommer(source, dest) == SM_OK) {
            if (chemin != NULL)
                *chemin = dest;
            else
                free(dest);
            return SM_OK;
        }
        int pris = pf_existe(dest);
        free(dest);
        if (!pris || !pf_existe(source))
            return SM_ERR_ES;          /* autre erreur : on ne cherche pas plus loin */
    }
    return SM_ERR_ES;
}
