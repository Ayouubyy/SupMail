/*
 * mime.c — analyse de l'arbre MIME d'un e-mail (RFC 2045, 2046).
 *
 * Un e-mail est une « entité » : des en-têtes puis un corps. Si son type est
 * multipart/…, le corps est découpé par une « frontière » (boundary) en
 * sous-entités, analysées récursivement. Les entités « feuilles » deviennent
 * le corps texte, le corps HTML, ou des pièces jointes.
 *
 * Un message transféré (message/rfc822) est gardé comme pièce jointe, puis
 * analysé lui aussi, sur un seul niveau : son texte va dans texte_inclus, ses
 * pièces jointes sont ajoutées avec le préfixe « <nom du message>/ ». Un message
 * transféré dans un message transféré reste une pièce opaque, comme une pièce
 * message/rfc822 qui ne commence pas par un en-tête (un .msg Outlook binaire, du
 * texte). Les limites de profondeur et de nombre de parties comptent tout,
 * message transféré compris.
 */
#include "mime/email.h"
#include "mime/adresses.h"
#include "mime/avertissements.h"
#include "mime/charset.h"
#include "mime/dates.h"
#include "mime/decodage.h"
#include "mime/html_texte.h"
#include "mime/mots_encodes.h"
#include "mime/parametres.h"
#include "util/erreurs.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* État de l'analyse d'un e-mail. */
typedef struct {
    Arene       *a;
    Email       *e;
    PieceJointe *pieces;        /* tableau temporaire (malloc), recopié dans l'arène à la fin */
    size_t       nb_pieces;
    size_t       capacite;
    size_t       nb_feuilles;
    size_t       nb_entites;    /* feuilles + multiparts, borné par MIME_ENTITES_MAX */
    /* Message transféré en cours d'analyse (NULL hors d'un message transféré). */
    const char  *message_inclus;   /* nom de sa pièce, préfixe des pièces qu'il contient */
    char        *inclus_texte;     /* son premier text/plain */
    char        *inclus_html;      /* son premier text/html */
    Chaine       texte_inclus;     /* texte de tous les messages transférés (Email.texte_inclus) */
} Analyse;

static int commence_par_insensible(const char *s, const char *prefixe)
{
    for (; *prefixe != '\0'; s++, prefixe++)
        if (tolower((unsigned char)*s) != *prefixe)
            return 0;
    return 1;
}

/* Copie de s sans blancs autour ni chevrons < >. */
static char *sans_chevrons(Arene *a, const char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    const char *ouvre = strchr(s, '<');
    if (ouvre != NULL) {
        const char *ferme = strchr(ouvre, '>');
        if (ferme != NULL)
            return arene_strndup(a, ouvre + 1, (size_t)(ferme - ouvre - 1));
    }
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t'))
        n--;
    return arene_strndup(a, s, n);
}

/* ---- Identité de l'e-mail (en-têtes de premier niveau) ---- */

/* Longueur de la ligne MIME_MARQUE_IMPORT (CRLF ou LF seul) au début de s, 0 si absente. */
static size_t longueur_marque_import(const char *s, size_t n)
{
    size_t lg = sizeof MIME_MARQUE_IMPORT - 3;   /* sans "\r\n" ni NUL */
    if (n <= lg || memcmp(s, MIME_MARQUE_IMPORT, lg) != 0)
        return 0;
    if (s[lg] == '\n')
        return lg + 1;
    if (s[lg] == '\r' && n > lg + 1 && s[lg + 1] == '\n')
        return lg + 2;
    return 0;
}

/* Valeur d'un en-tête X-SupMail-* : seulement dans un fichier de la macro, jamais dans une copie
 * importée (voir MIME_MARQUE_IMPORT). */
static const char *entete_supmail(const Email *e, const char *nom)
{
    return e->importe ? NULL : entetes_trouver(&e->entetes, nom);
}

static int remplir_identite(Analyse *an)
{
    Email *e = an->e;
    Arene *a = an->a;
    const BlocEntetes *b = &e->entetes;

    const char *mid = entetes_trouver(b, "Message-ID");
    e->message_id = mid ? sans_chevrons(a, mid) : arene_strdup(a, "");
    if (mid == NULL || e->message_id == NULL || e->message_id[0] == '\0')
        e->avertissements |= AV_SANS_MESSAGE_ID;

    const char *from = entetes_trouver(b, "From");
    Adresse adr;
    if (from != NULL && adresse_analyser_from(a, from, &adr, &e->avertissements) == SM_OK) {
        e->de_nom = adr.nom;
        e->de_adresse = adr.adresse;
        e->domaine = adr.domaine;
    } else {
        e->de_nom = arene_strdup(a, "");
        e->de_adresse = arene_strdup(a, "");
        e->domaine = arene_strdup(a, "");
    }

    const char *objet = entetes_trouver(b, "Subject");
    e->objet = objet ? mots_encodes_decoder(a, objet, &e->avertissements) : arene_strdup(a, "");

    const char *date = entetes_trouver(b, "Date");
    if (date == NULL)
        e->avertissements |= AV_SANS_DATE;
    else if (date_rfc5322(date, &e->date_envoi) != SM_OK) {
        e->date_envoi = 0;
        e->avertissements |= AV_DATE_INVALIDE;
    }

    const char *recu = entete_supmail(e, "X-SupMail-Recu");
    if (recu == NULL || date_rfc5322(recu, &e->date_reception) != SM_OK)
        e->date_reception = 0;

    const char *synth = entete_supmail(e, "X-SupMail-Entetes");
    if (synth != NULL && strstr(synth, "synthetiques") != NULL)
        e->avertissements |= AV_ENTETES_SYNTHETIQUES;
    if (entete_supmail(e, "X-SupMail-PJ-Ignoree") != NULL)
        e->avertissements |= AV_PJ_IGNOREE;
    const char *corps = entete_supmail(e, "X-SupMail-Corps");
    if (corps != NULL && strstr(corps, "indisponible") != NULL)
        e->avertissements |= AV_CORPS_INDISPONIBLE;
    /* Copie importée qui porte quand même des en-têtes X-SupMail-* : quelqu'un a pu les forger. */
    for (size_t i = 0; e->importe && i < b->nb; i++)
        if (commence_par_insensible(b->liste[i].nom, "x-supmail-"))
            e->avertissements |= AV_X_SUPMAIL_IGNORES;

    if (e->message_id == NULL || e->de_nom == NULL || e->de_adresse == NULL
        || e->domaine == NULL || e->objet == NULL)
        return SM_ERR_MEMOIRE;
    return SM_OK;
}

/* ---- Feuilles ---- */

/* Décode le corps d'une feuille selon son Content-Transfer-Encoding ; résultat dans l'arène. */
static unsigned char *decoder_corps(Analyse *an, const BlocEntetes *h, const char *corps, size_t n,
                                    size_t *taille)
{
    const char *cte = entetes_trouver(h, "Content-Transfer-Encoding");
    char propre[32] = "";
    if (cte != NULL) {
        while (*cte == ' ' || *cte == '\t')
            cte++;
        size_t i = 0;
        while (cte[i] != '\0' && cte[i] != ' ' && cte[i] != ';' && i + 1 < sizeof propre) {
            propre[i] = (char)tolower((unsigned char)cte[i]);
            i++;
        }
        propre[i] = '\0';
    }
    unsigned char *sortie;
    if (strcmp(propre, "base64") == 0) {
        sortie = arene_alloc(an->a, base64_taille_max(n) + 1);
        if (sortie == NULL)
            return NULL;
        int invalide = 0;
        *taille = base64_decoder(corps, n, sortie, &invalide);
        if (invalide)
            an->e->avertissements |= AV_BASE64_INVALIDE;
    } else if (strcmp(propre, "quoted-printable") == 0) {
        sortie = arene_alloc(an->a, n + 1);
        if (sortie == NULL)
            return NULL;
        *taille = qp_decoder(corps, n, sortie, 0);
    } else {
        sortie = arene_alloc(an->a, n + 1);   /* 7bit, 8bit, binary ou inconnu : tel quel */
        if (sortie == NULL)
            return NULL;
        memcpy(sortie, corps, n);
        *taille = n;
    }
    return sortie;
}

static int ajouter_piece(Analyse *an, const PieceJointe *p)
{
    if (an->nb_pieces == an->capacite) {
        size_t nouvelle = an->capacite == 0 ? 8 : an->capacite * 2;
        PieceJointe *t = realloc(an->pieces, nouvelle * sizeof *t);
        if (t == NULL)
            return SM_ERR_MEMOIRE;
        an->pieces = t;
        an->capacite = nouvelle;
    }
    an->pieces[an->nb_pieces++] = *p;
    return SM_OK;
}

static int analyser_message_inclus(Analyse *an, const char *nom, const unsigned char *octets,
                                   size_t taille, int profondeur);

/* "prefixe/nom" dans l'arène. */
static char *nom_prefixe(Arene *a, const char *prefixe, const char *nom)
{
    size_t lp = strlen(prefixe), ln = strlen(nom);
    char *r = arene_alloc(a, lp + ln + 2);
    if (r == NULL)
        return NULL;
    memcpy(r, prefixe, lp);
    r[lp] = '/';
    memcpy(r + lp + 1, nom, ln + 1);
    return r;
}

static int analyser_feuille(Analyse *an, const BlocEntetes *h, const ValeurStructuree *type,
                            const char *corps, size_t n, int profondeur)
{
    if (++an->nb_feuilles > MIME_PARTIES_MAX)
        return SM_ERR_LIMITE;
    Email *e = an->e;

    ValeurStructuree dispo = { NULL, NULL, 0 };
    const char *cd = entetes_trouver(h, "Content-Disposition");
    if (cd != NULL && parametres_analyser(an->a, cd, &dispo, &e->avertissements) != SM_OK)
        return SM_ERR_MEMOIRE;
    int piece_jointe = dispo.valeur_principale != NULL && strcmp(dispo.valeur_principale, "attachment") == 0;

    size_t taille = 0;
    unsigned char *octets = decoder_corps(an, h, corps, n, &taille);
    if (octets == NULL)
        return SM_ERR_MEMOIRE;

    const char *mime = type->valeur_principale;
    int est_texte = strcmp(mime, "text/plain") == 0;
    int est_html = strcmp(mime, "text/html") == 0;
    /* Corps texte et HTML : ceux de l'e-mail, ou ceux du message transféré en cours d'analyse. */
    char **cible_texte = an->message_inclus ? &an->inclus_texte : &e->texte;
    char **cible_html = an->message_inclus ? &an->inclus_html : &e->html;
    if (!piece_jointe && ((est_texte && *cible_texte == NULL) || (est_html && *cible_html == NULL))) {
        JeuCaracteres cs = charset_identifier(parametres_trouver(type, "charset"));
        char *texte = charset_vers_utf8(an->a, octets, taille, cs, &e->avertissements);
        if (texte == NULL)
            return SM_ERR_MEMOIRE;
        if (est_texte)
            *cible_texte = texte;
        else
            *cible_html = texte;
        return SM_OK;
    }

    int est_message = strcmp(mime, "message/rfc822") == 0;
    PieceJointe p;
    memset(&p, 0, sizeof p);
    const char *nom = dispo.valeur_principale ? parametres_trouver(&dispo, "filename") : NULL;
    if (nom == NULL || nom[0] == '\0')
        nom = parametres_trouver(type, "name");
    char defaut[32];
    if (nom == NULL || nom[0] == '\0') {
        if (est_message) {
            nom = "message.eml";
        } else {
            snprintf(defaut, sizeof defaut, "sans_nom_%zu", an->nb_pieces + 1);
            nom = defaut;
        }
    }
    /* Pièce d'un message transféré : « message.eml/rapport.pdf ». */
    p.nom = an->message_inclus ? nom_prefixe(an->a, an->message_inclus, nom) : arene_strdup(an->a, nom);
    p.type_declare = arene_strdup(an->a, mime[0] != '\0' ? mime : "application/octet-stream");
    const char *cid = entetes_trouver(h, "Content-ID");
    p.content_id = cid ? sans_chevrons(an->a, cid) : NULL;
    p.en_ligne = dispo.valeur_principale != NULL && strcmp(dispo.valeur_principale, "inline") == 0;
    p.donnees = octets;
    p.taille = taille;
    /* Invitation : méthode annoncée (la macro la tire de la classe du message Outlook ; la ligne
     * METHOD du fichier peut différer). Gardée en majuscules ASCII, pour ics_analyser. */
    const char *methode = strcmp(mime, "text/calendar") == 0 ? parametres_trouver(type, "method") : NULL;
    if (methode != NULL && methode[0] != '\0') {
        p.methode = arene_strdup(an->a, methode);
        if (p.methode == NULL)
            return SM_ERR_MEMOIRE;
        for (char *c = p.methode; *c != '\0'; c++)
            if (*c >= 'a' && *c <= 'z')
                *c = (char)(*c - 'a' + 'A');
    }
    if (p.nom == NULL || p.type_declare == NULL || (cid != NULL && p.content_id == NULL))
        return SM_ERR_MEMOIRE;
    int code = ajouter_piece(an, &p);
    /* Message transféré : gardé comme pièce, puis analysé lui aussi (un seul niveau). */
    if (code == SM_OK && est_message && an->message_inclus == NULL)
        code = analyser_message_inclus(an, p.nom, octets, taille, profondeur);
    return code;
}

/* ---- Entités et multiparts ---- */

static int analyser_entite(Analyse *an, const BlocEntetes *h, const char *corps, size_t n, int profondeur);

static int est_blanc_texte(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* Analyse le message transféré contenu dans une pièce message/rfc822 nommée nom : ses pièces
 * s'ajoutent (préfixe « nom/ »), son texte (ou son HTML converti) s'ajoute à texte_inclus.
 * Ses en-têtes sont lus comme ceux d'un e-mail entier : sans aucun champ en tête, ce n'est pas un
 * e-mail (un .msg Outlook binaire, du texte) et la pièce reste opaque, sans texte inclus. */
static int analyser_message_inclus(Analyse *an, const char *nom, const unsigned char *octets,
                                   size_t taille, int profondeur)
{
    const char *src = (const char *)octets;
    BlocEntetes h;
    size_t debut = 0;
    int code = entetes_analyser(an->a, src, taille, 1, &h, &debut);
    if (code == SM_ERR_FORMAT)
        return SM_OK;
    if (code != SM_OK)
        return code;
    an->message_inclus = nom;
    an->inclus_texte = NULL;
    an->inclus_html = NULL;
    code = analyser_entite(an, &h, src + debut, taille - debut, profondeur);
    an->message_inclus = NULL;
    if (code != SM_OK)
        return code;

    const char *texte = an->inclus_texte;
    size_t lg = texte ? strlen(texte) : 0;
    while (lg > 0 && est_blanc_texte(*texte)) {
        texte++;
        lg--;
    }
    if (lg == 0 && an->inclus_html != NULL) {
        texte = html_vers_texte(an->a, an->inclus_html, strlen(an->inclus_html));
        if (texte == NULL)
            return SM_ERR_MEMOIRE;
        lg = strlen(texte);
        while (lg > 0 && est_blanc_texte(*texte)) {
            texte++;
            lg--;
        }
    }
    while (lg > 0 && est_blanc_texte(texte[lg - 1]))
        lg--;
    if (lg == 0)
        return SM_OK;
    if (an->texte_inclus.taille > 0)
        chaine_ajouter_texte(&an->texte_inclus, "\n\n");
    chaine_ajouter_texte(&an->texte_inclus, MIME_SEPARATEUR_TRANSFERE "\n");
    chaine_ajouter(&an->texte_inclus, texte, lg);
    return an->texte_inclus.echec ? SM_ERR_MEMOIRE : SM_OK;
}

/* Une ligne commençant en s[pos] est-elle un délimiteur « --frontiere » ? 1 = ouvrant, 2 = fermant. */
static int est_delimiteur(const char *s, size_t n, size_t pos, const char *frontiere, size_t lg)
{
    if (n - pos < 2 + lg || s[pos] != '-' || s[pos + 1] != '-' || memcmp(s + pos + 2, frontiere, lg) != 0)
        return 0;
    size_t p = pos + 2 + lg;
    int fermant = 0;
    if (n - p >= 2 && s[p] == '-' && s[p + 1] == '-') {
        fermant = 1;
        p += 2;
    }
    /* Après la frontière : seulement des blancs jusqu'à la fin de ligne. */
    while (p < n && (s[p] == ' ' || s[p] == '\t'))
        p++;
    if (p < n && s[p] != '\r' && s[p] != '\n')
        return 0;
    return fermant ? 2 : 1;
}

static int analyser_multipart(Analyse *an, const char *corps, size_t n, const char *frontiere, int profondeur)
{
    size_t lg = strlen(frontiere);
    size_t pos = 0;
    /* Début de la partie en cours (size_t : un long ne fait que 32 bits sous Windows) ;
     * AUCUNE_PARTIE avant le premier délimiteur. */
    const size_t AUCUNE_PARTIE = SIZE_MAX;
    size_t debut_partie = AUCUNE_PARTIE;
    int ferme = 0;

    while (pos < n) {
        const char *lf = memchr(corps + pos, '\n', n - pos);
        size_t suivante = lf ? (size_t)(lf - corps) + 1 : n;
        int d = est_delimiteur(corps, n, pos, frontiere, lg);
        if (d != 0) {
            if (debut_partie != AUCUNE_PARTIE) {
                /* Le saut de ligne avant le délimiteur lui appartient. */
                size_t fin = pos;
                if (fin > debut_partie && corps[fin - 1] == '\n')
                    fin--;
                if (fin > debut_partie && corps[fin - 1] == '\r')
                    fin--;
                const char *partie = corps + debut_partie;
                size_t lg_partie = fin - debut_partie;
                BlocEntetes h;
                size_t debut_corps;
                int code = entetes_analyser(an->a, partie, lg_partie, 0, &h, &debut_corps);
                if (code == SM_OK)
                    code = analyser_entite(an, &h, partie + debut_corps, lg_partie - debut_corps, profondeur);
                if (code != SM_OK)
                    return code;
            }
            if (d == 2) {
                ferme = 1;
                break;
            }
            debut_partie = suivante;
        }
        pos = suivante;
    }

    if (!ferme) {
        an->e->avertissements |= AV_FRONTIERE_NON_FERMEE;
        if (debut_partie != AUCUNE_PARTIE && debut_partie < n) {
            const char *partie = corps + debut_partie;
            size_t lg_partie = n - debut_partie;
            BlocEntetes h;
            size_t debut_corps;
            int code = entetes_analyser(an->a, partie, lg_partie, 0, &h, &debut_corps);
            if (code == SM_OK)
                code = analyser_entite(an, &h, partie + debut_corps, lg_partie - debut_corps, profondeur);
            return code;
        }
    }
    return SM_OK;
}

static int analyser_entite(Analyse *an, const BlocEntetes *h, const char *corps, size_t n, int profondeur)
{
    if (++an->nb_entites > MIME_ENTITES_MAX)
        return SM_ERR_LIMITE;
    ValeurStructuree type;
    const char *ct = entetes_trouver(h, "Content-Type");
    if (parametres_analyser(an->a, ct ? ct : "text/plain; charset=us-ascii", &type,
                            &an->e->avertissements) != SM_OK)
        return SM_ERR_MEMOIRE;
    if (type.valeur_principale[0] == '\0')
        type.valeur_principale = "text/plain";

    const char *frontiere = parametres_trouver(&type, "boundary");
    if (commence_par_insensible(type.valeur_principale, "multipart/") && frontiere != NULL && frontiere[0] != '\0') {
        if (profondeur + 1 > MIME_PROFONDEUR_MAX)
            return SM_ERR_PROFONDEUR;
        if (profondeur + 1 > an->e->profondeur_max)
            an->e->profondeur_max = profondeur + 1;
        /* Aucun délimiteur du tout : on garde le corps comme texte. */
        size_t lg = strlen(frontiere);
        int trouve = 0;
        for (size_t pos = 0; pos < n && !trouve;) {
            trouve = est_delimiteur(corps, n, pos, frontiere, lg) != 0;
            const char *lf = memchr(corps + pos, '\n', n - pos);
            pos = lf ? (size_t)(lf - corps) + 1 : n;
        }
        if (!trouve) {
            an->e->avertissements |= AV_FRONTIERE_NON_FERMEE;
            type.valeur_principale = "text/plain";
            type.nb = 0;
            return analyser_feuille(an, h, &type, corps, n, profondeur);
        }
        return analyser_multipart(an, corps, n, frontiere, profondeur + 1);
    }
    if (commence_par_insensible(type.valeur_principale, "multipart/"))
        type.valeur_principale = "text/plain";   /* multipart sans frontière */
    return analyser_feuille(an, h, &type, corps, n, profondeur);
}

/* ---- Point d'entrée ---- */

int mime_analyser(const unsigned char *src, size_t n, Email **email)
{
    *email = NULL;
    Arene *a = arene_creer(0);
    if (a == NULL)
        return SM_ERR_MEMOIRE;
    Email *e = arene_alloc(a, sizeof *e);
    if (e == NULL) {
        arene_liberer(a);
        return SM_ERR_MEMOIRE;
    }
    e->arene = a;

    const char *texte = (const char *)src;
    /* Copie faite par « importer » : la marque n'appartient pas à l'e-mail (répétée si le fichier
     * a été réimporté). */
    for (size_t marque; (marque = longueur_marque_import(texte, n)) > 0;) {
        texte += marque;
        n -= marque;
        e->importe = 1;
    }
    size_t debut_corps = 0;
    int code = entetes_analyser(a, texte, n, 1, &e->entetes, &debut_corps);
    if (code == SM_ERR_FORMAT || code == SM_ERR_MEMOIRE) {
        arene_liberer(a);
        return code;
    }

    Analyse an;
    memset(&an, 0, sizeof an);
    an.a = a;
    an.e = e;
    chaine_init(&an.texte_inclus);
    int code_identite = remplir_identite(&an);
    if (code_identite != SM_OK) {
        arene_liberer(a);
        return code_identite;
    }
    if (code == SM_OK)
        code = analyser_entite(&an, &e->entetes, texte + debut_corps, n - debut_corps, 0);

    if (code == SM_OK && an.nb_pieces > 0) {
        e->pieces = arene_alloc_tableau(a, an.nb_pieces, sizeof *e->pieces);
        if (e->pieces == NULL)
            code = SM_ERR_MEMOIRE;
        else {
            memcpy(e->pieces, an.pieces, an.nb_pieces * sizeof *e->pieces);
            e->nb_pieces = an.nb_pieces;
        }
    }
    free(an.pieces);
    if (code == SM_OK && an.texte_inclus.taille > 0) {
        e->texte_inclus = an.texte_inclus.echec ? NULL : chaine_vers_arene(&an.texte_inclus, a);
        if (e->texte_inclus == NULL)
            code = SM_ERR_MEMOIRE;
    }
    chaine_liberer(&an.texte_inclus);

    if (code == SM_ERR_MEMOIRE) {
        arene_liberer(a);
        return code;
    }
    if (code != SM_OK) {
        /* E-mail partiel : on garde l'identité, rien du contenu. */
        e->texte = NULL;
        e->html = NULL;
        e->texte_inclus = NULL;
        e->pieces = NULL;
        e->nb_pieces = 0;
    }
    *email = e;
    return code;
}

void email_liberer(Email *e)
{
    if (e != NULL)
        arene_liberer(e->arene);   /* l'Email lui-même vit dans son arène */
}
