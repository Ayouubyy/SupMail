/* empreinte.c — empreinte canonique d'un e-mail (voir empreinte.h). */
#include "intake/empreinte.h"
#include "agents/ics.h"
#include "mime/dates.h"
#include "mime/html_texte.h"
#include "util/arene.h"
#include "util/erreurs.h"
#include "util/sha256.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void ajouter(Sha256 *s, const char *texte)
{
    sha256_maj(s, texte, strlen(texte));
}

static void ajouter_minuscules(Sha256 *s, const char *texte)
{
    for (const char *p = texte; *p != '\0'; p++) {
        char c = (char)tolower((unsigned char)*p);
        sha256_maj(s, &c, 1);
    }
}

static int est_blanc(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* Texte sans blancs autour, chaque suite de blancs (espaces, tabulations, sauts de ligne laissés
 * par le pliage) réduite à une espace : « Rappel  TP3\t et DS » → « Rappel TP3 et DS ». */
static void ajouter_blancs_reduits(Sha256 *s, const char *texte)
{
    int blanc_en_attente = 0, debut = 1;
    for (const char *p = texte; *p != '\0'; p++) {
        if (est_blanc(*p)) {
            blanc_en_attente = !debut;
            continue;
        }
        if (blanc_en_attente)
            sha256_maj(s, " ", 1);
        sha256_maj(s, p, 1);
        blanc_en_attente = 0;
        debut = 0;
    }
}

/* invitation.ics que la macro régénère pour chaque réunion capturée : sa taille change d'une
 * capture à l'autre (réunion acceptée entre-temps…), on ne la compte pas dans la liste. */
static int invitation_regeneree(const PieceJointe *p)
{
    return strcmp(p->nom, "invitation.ics") == 0 && p->type_declare != NULL
        && strcmp(p->type_declare, "text/calendar") == 0;
}

/* Contexte du tri : qsort ne transmet pas de paramètre, on trie des pointeurs. */
static int comparer_pieces(const void *a, const void *b)
{
    const PieceJointe *pa = *(const PieceJointe *const *)a;
    const PieceJointe *pb = *(const PieceJointe *const *)b;
    int c = strcmp(pa->nom, pb->nom);
    if (c != 0)
        return c;
    return (pa->taille > pb->taille) - (pa->taille < pb->taille);
}

/* v1 : champs bruts (Date tel qu'écrit, objet tel quel, toutes les pièces) ; sinon v2. */
static int calculer(const Email *e, int v1, char hex[65])
{
    const PieceJointe **tri = NULL;
    if (e->nb_pieces > 0) {
        tri = malloc(e->nb_pieces * sizeof *tri);
        if (tri == NULL)
            return SM_ERR_MEMOIRE;
        for (size_t i = 0; i < e->nb_pieces; i++)
            tri[i] = &e->pieces[i];
        qsort(tri, e->nb_pieces, sizeof *tri, comparer_pieces);
    }

    Sha256 s;
    sha256_init(&s);
    ajouter(&s, v1 ? "supmail-empreinte-v1\n" : "supmail-empreinte-v2\n");
    ajouter_minuscules(&s, e->message_id ? e->message_id : "");
    ajouter(&s, "\n");
    if (v1) {
        const char *date = entetes_trouver(&e->entetes, "Date");
        ajouter(&s, date ? date : "");
    } else if (e->date_envoi != 0) {
        /* Date analysée : le pliage, le jour de la semaine ou le fuseau d'écriture ne comptent plus. */
        char date[32];
        snprintf(date, sizeof date, "%lld", (long long)e->date_envoi);
        ajouter(&s, date);
    } else {
        /* Date absente ou illisible : son texte, blancs réduits, départage encore deux e-mails. */
        const char *date = entetes_trouver(&e->entetes, "Date");
        ajouter_blancs_reduits(&s, date ? date : "");
    }
    ajouter(&s, "\n");
    ajouter_minuscules(&s, e->de_adresse ? e->de_adresse : "");
    ajouter(&s, "\n");
    if (v1)
        ajouter(&s, e->objet ? e->objet : "");
    else
        ajouter_blancs_reduits(&s, e->objet ? e->objet : "");
    ajouter(&s, "\n");
    for (size_t i = 0; i < e->nb_pieces; i++) {
        if (!v1 && invitation_regeneree(tri[i]))
            continue;
        char taille[32];
        snprintf(taille, sizeof taille, "\t%llu\n", (unsigned long long)tri[i]->taille);
        ajouter(&s, tri[i]->nom);
        ajouter(&s, taille);
    }
    /* Sans Message-ID, les champs ci-dessus n'identifient pas assez l'e-mail (deux rappels de la
     * scolarité peuvent avoir mêmes date, expéditeur et objet) : on ajoute le contenu. Mieux vaut
     * une ligne en double qu'un e-mail supprimé à tort comme doublon. */
    if (e->message_id == NULL || e->message_id[0] == '\0') {
        ajouter(&s, "contenu\n");
        ajouter(&s, e->texte ? e->texte : "");
        ajouter(&s, "\n");
        ajouter(&s, e->html ? e->html : "");
        ajouter(&s, "\n");
        for (size_t i = 0; i < e->nb_pieces; i++)
            sha256_maj(&s, tri[i]->donnees, tri[i]->taille);
    }
    free(tri);

    unsigned char condensat[32];
    sha256_fin(&s, condensat);
    octets_vers_hex(condensat, 32, hex);
    return SM_OK;
}

int empreinte_calculer(const Email *e, char hex[65])
{
    return calculer(e, 0, hex);
}

int empreinte_calculer_utc(const Email *e, char hex[65])
{
    const char *date = entetes_trouver(&e->entetes, "Date");
    if (date == NULL || !date_rfc5322_sans_fuseau(date))
        return SM_ERR_INTROUVABLE;
    Email ancien = *e;   /* copie superficielle : seule la date d'envoi change */
    ancien.date_envoi += 3600;
    return calculer(&ancien, 0, hex);
}

int empreinte_calculer_v1(const Email *e, char hex[65])
{
    return calculer(e, 1, hex);
}

/* Comme ajouter_blancs_reduits, sur n octets, l'espace insécable U+00A0 (C2 A0) comptant aussi
 * comme un blanc : Outlook en met dans le texte qu'il tire du HTML (&nbsp;). */
static void ajouter_corps_reduit(Sha256 *s, const char *texte, size_t n)
{
    int blanc_en_attente = 0, debut = 1;
    for (size_t i = 0; i < n; i++) {
        int insecable = texte[i] == '\xC2' && i + 1 < n && texte[i + 1] == '\xA0';
        if (est_blanc(texte[i]) || insecable) {
            blanc_en_attente = !debut;
            if (insecable)
                i++;
            continue;
        }
        if (blanc_en_attente)
            sha256_maj(s, " ", 1);
        sha256_maj(s, &texte[i], 1);
        blanc_en_attente = 0;
        debut = 0;
    }
}

/* Champs utiles des réunions d'une invitation.ics régénérée par la macro, lus par ics_analyser
 * (méthode annoncée par le Content-Type comprise) : ce qui changerait dans l'agenda de l'étudiant.
 * Les octets du fichier ne comptent pas : ils changent d'une capture à l'autre (réponse PARTSTAT,
 * DTSTAMP, propriétés X-…). *a est créée au besoin. SM_OK ou SM_ERR_MEMOIRE. */
static int ajouter_invitation(Sha256 *s, Arene **a, const PieceJointe *p)
{
    if (*a == NULL && (*a = arene_creer(0)) == NULL)
        return SM_ERR_MEMOIRE;
    EvenementIcs *evts = NULL;
    size_t nb = 0;
    int code = (p->donnees != NULL && p->taille > 0)
             ? ics_analyser(*a, p->donnees, p->taille, p->methode, &evts, &nb)
             : SM_ERR_FORMAT;
    if (code == SM_ERR_MEMOIRE || code == SM_ERR_ARGUMENT)
        return SM_ERR_MEMOIRE;
    char ligne[160];
    snprintf(ligne, sizeof ligne, "invitation\t%s\t%zu\n",
             code == SM_OK ? "lue" : code == SM_ERR_LIMITE ? "limite" : "illisible", nb);
    ajouter(s, ligne);
    for (size_t i = 0; evts != NULL && i < nb; i++) {
        const EvenementIcs *x = &evts[i];
        /* UID, titre et lieu tiennent sur une ligne (ics.h) : chaque champ finit par "\n". */
        ajouter(s, "uid\t");
        ajouter(s, x->uid);
        snprintf(ligne, sizeof ligne, "\n%d\t%lld\t%d\t%d\t%lld\t%lld\t%d\ntitre\t",
                 x->exception, (long long)x->occurrence, x->sequence, x->annule,
                 (long long)x->debut, (long long)x->fin, x->journee);
        ajouter(s, ligne);
        ajouter(s, x->titre);
        ajouter(s, "\nlieu\t");
        ajouter(s, x->lieu);
        ajouter(s, "\n");
    }
    return SM_OK;
}

int empreinte_contenu(const Email *e, char hex[65])
{
    hex[0] = '\0';
    const PieceJointe **tri = NULL;
    if (e->nb_pieces > 0) {
        if (e->nb_pieces > SIZE_MAX / sizeof *tri)
            return SM_ERR_MEMOIRE;
        tri = malloc(e->nb_pieces * sizeof *tri);
        if (tri == NULL)
            return SM_ERR_MEMOIRE;
        for (size_t i = 0; i < e->nb_pieces; i++)
            tri[i] = &e->pieces[i];
        qsort(tri, e->nb_pieces, sizeof *tri, comparer_pieces);
    }
    /* Le HTML devient du texte dans une arène à part : l'e-mail n'est pas modifié. */
    char *html = NULL;
    Arene *a = NULL;
    if (e->html != NULL && e->html[0] != '\0') {
        a = arene_creer(0);
        html = a != NULL ? html_vers_texte(a, e->html, strlen(e->html)) : NULL;
        if (html == NULL) {
            arene_liberer(a);
            free(tri);
            return SM_ERR_MEMOIRE;
        }
    }

    Sha256 s;
    sha256_init(&s);
    ajouter(&s, "supmail-contenu-v1\n");
    if (e->texte != NULL)
        ajouter_corps_reduit(&s, e->texte, strlen(e->texte));
    ajouter(&s, "\n");
    if (html != NULL)
        ajouter_corps_reduit(&s, html, strlen(html));
    ajouter(&s, "\n");
    int code = SM_OK;
    for (size_t i = 0; code == SM_OK && i < e->nb_pieces; i++) {
        if (invitation_regeneree(tri[i])) {
            code = ajouter_invitation(&s, &a, tri[i]);
            continue;
        }
        char taille[32];
        snprintf(taille, sizeof taille, "\t%llu\n", (unsigned long long)tri[i]->taille);
        ajouter(&s, tri[i]->nom);
        ajouter(&s, taille);
        if (tri[i]->taille > 0 && tri[i]->donnees != NULL)
            sha256_maj(&s, tri[i]->donnees, tri[i]->taille);
        ajouter(&s, "\n");
    }
    arene_liberer(a);
    free(tri);
    if (code != SM_OK)
        return code;

    unsigned char condensat[32];
    sha256_fin(&s, condensat);
    octets_vers_hex(condensat, 32, hex);
    return SM_OK;
}

void empreinte_variante(const char *empreinte, const char *contenu, char hex[65])
{
    Sha256 s;
    sha256_init(&s);
    ajouter(&s, "supmail-variante-v1\n");
    ajouter(&s, empreinte ? empreinte : "");
    ajouter(&s, "\n");
    ajouter(&s, contenu ? contenu : "");
    unsigned char condensat[32];
    sha256_fin(&s, condensat);
    octets_vers_hex(condensat, 32, hex);
}

void empreinte_brute(const unsigned char *donnees, size_t n, char hex[65])
{
    sha256_hex(donnees, n, hex);
}

void empreinte_trop_gros(const char *nom, uint64_t taille, char hex[65])
{
    char tampon[1024];
    int n = snprintf(tampon, sizeof tampon, "trop-gros\n%s\n%llu", nom, (unsigned long long)taille);
    if (n < 0)
        n = 0;
    if ((size_t)n >= sizeof tampon)
        n = (int)sizeof tampon - 1;
    sha256_hex(tampon, (size_t)n, hex);
}
