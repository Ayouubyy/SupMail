/* evaluation.c — « supmail evaluer » et « supmail mesurer » (voir evaluation.h). */
#include "cli/evaluation.h"
#include "agents/agents_ia.h"
#include "ai_client/client_ia.h"
#include "intake/traitement.h"
#include "mime/email.h"
#include "storage/stockage.h"
#include "util/erreurs.h"
#include "util/plateforme.h"
#include "util/temps.h"
#include "util/utf8.h"

#include <stdlib.h>
#include <string.h>

/* ---- etiquettes.csv ---- */

static int blanc(char c)
{
    return c == ' ' || c == '\t';
}

/* [*d, *f[ sans les blancs autour. */
static void rogner(const char **d, const char **f)
{
    while (*d < *f && blanc(**d))
        (*d)++;
    while (*f > *d && blanc((*f)[-1]))
        (*f)--;
}

static int egal_sans_casse(const char *a, size_t n, const char *b)
{
    if (strlen(b) != n)
        return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char x = (unsigned char)a[i], y = (unsigned char)b[i];
        if ((x >= 'A' && x <= 'Z' ? x + 32 : x) != (y >= 'A' && y <= 'Z' ? y + 32 : y))
            return 0;
    }
    return 1;
}

/* Nom réservé de Windows avant le premier point (« con.eml », « COM1.eml ») : un périphérique. */
static int nom_reserve(const char *s, size_t n)
{
    static const char *const NOMS[] = { "con", "prn", "aux", "nul", "conin$", "conout$" };
    size_t b = 0;
    while (b < n && s[b] != '.')
        b++;
    while (b > 0 && s[b - 1] == ' ')
        b--;
    for (size_t i = 0; i < sizeof NOMS / sizeof NOMS[0]; i++)
        if (egal_sans_casse(s, b, NOMS[i]))
            return 1;
    return b == 4 && (egal_sans_casse(s, 3, "com") || egal_sans_casse(s, 3, "lpt")) && s[3] >= '0' && s[3] <= '9';
}

/* Un nom seul qui finit par .eml : ni dossier, ni « .. », ni caractère interdit ou nom réservé
 * sous Windows, ni nom caché (« .x.eml »). Les contrôles et l'UTF-8 sont vérifiés pour toute la
 * ligne. */
static int nom_valide(const char *s, size_t n)
{
    if (n <= 4 || n > EVAL_NOM_OCTETS_MAX || s[0] == '.' || !egal_sans_casse(s + n - 4, 4, ".eml")
        || nom_reserve(s, n))
        return 0;
    for (size_t i = 0; i < n; i++)
        if (strchr("/\\:|`*?\"<>", s[i]) != NULL || (s[i] == '.' && i + 1 < n && s[i + 1] == '.'))
            return 0;
    return 1;
}

/* « AAAA-MM-JJ » ou « AAAA-MM-JJ HH:MM », heure de Tunis. */
static int lire_date(const char *s, size_t n, DateAttendue *d)
{
    char jour[11];
    if (n != 10 && n != 16)
        return 0;
    memcpy(jour, s, 10);
    jour[10] = '\0';
    int64_t minuit = 0;
    if (!temps_jour_tunis(jour, &minuit))
        return 0;
    d->debut = minuit;
    d->journee = n == 10;
    if (n == 10)
        return 1;
    const char *h = s + 11;
    for (int i = 0; i < 5; i++)
        if (i != 2 && (h[i] < '0' || h[i] > '9'))
            return 0;
    int heure = (h[0] - '0') * 10 + (h[1] - '0'), minute = (h[3] - '0') * 10 + (h[4] - '0');
    if (s[10] != ' ' || h[2] != ':' || heure > 23 || minute > 59)
        return 0;
    d->debut += heure * 3600 + minute * 60;
    return 1;
}

/* Les dates de [d, f[ séparées par « | » ; motif statique, NULL si tout va bien. */
static const char *lire_dates(const char *d, const char *f, Etiquette *e)
{
    rogner(&d, &f);
    if (d == f)
        return NULL;
    for (;;) {
        const char *barre = memchr(d, '|', (size_t)(f - d));
        const char *fin = barre != NULL ? barre : f, *debut = d;
        rogner(&debut, &fin);
        if (e->nb_attendus == EVAL_ATTENDUS_MAX)
            return "trop de dates attendues (20 au plus par e-mail)";
        if (!lire_date(debut, (size_t)(fin - debut), &e->attendus[e->nb_attendus++]))
            return "date attendue invalide (AAAA-MM-JJ ou AAAA-MM-JJ HH:MM, heure de Tunis, s\xC3\xA9"
                   "par\xC3\xA9" "es par \xC2\xAB | \xC2\xBB)";
        if (barre == NULL)
            return NULL;
        d = barre + 1;
    }
}

/* Contrôles (sauf la tabulation) et UTF-8 de la ligne ; motif, NULL si elle est propre. */
static const char *verifier_octets(const unsigned char *s, size_t n)
{
    for (size_t i = 0; i < n;) {
        if ((s[i] < 0x20 && s[i] != '\t') || s[i] == 0x7F)
            return "caract\xC3\xA8re de contr\xC3\xB4le";
        size_t k = s[i] < 0x80 ? 1 : utf8_sequence_valide(s + i, n - i);
        if (k == 0)
            return "texte qui n'est pas de l'UTF-8";
        i += k;
    }
    return NULL;
}

/* Une ligne non vide ; motif, NULL si elle est acceptée (*e rempli) ou si c'est l'en-tête
 * (*entete = 1). */
static const char *lire_ligne(const char *s, size_t n, size_t num, Arene *a, const Etiquette *t, size_t nb,
                              Etiquette *e, int *entete, int *memoire)
{
    const char *motif = verifier_octets((const unsigned char *)s, n);
    if (motif != NULL)
        return motif;
    const char *p1 = memchr(s, ';', n);
    const char *p2 = p1 != NULL ? memchr(p1 + 1, ';', (size_t)(s + n - p1 - 1)) : NULL;
    if (p2 == NULL || memchr(p2 + 1, ';', (size_t)(s + n - p2 - 1)) != NULL)
        return "3 champs s\xC3\xA9par\xC3\xA9s par \xC2\xAB ; \xC2\xBB attendus "
               "(fichier;categorie;evenements_attendus)";
    const char *d = s, *f = p1;
    rogner(&d, &f);
    if (nb == 0 && egal_sans_casse(d, (size_t)(f - d), "fichier")) {
        *entete = 1;
        return NULL;
    }
    size_t lg = (size_t)(f - d);
    if (!nom_valide(d, lg))
        return "nom de fichier refus\xC3\xA9 (un nom seul, sans dossier ni \xC2\xAB .. \xC2\xBB, qui finit par .eml)";
    for (size_t i = 0; i < nb; i++)
        if (egal_sans_casse(d, lg, t[i].fichier))
            return "fichier d\xC3\xA9j\xC3\xA0 \xC3\xA9tiquet\xC3\xA9 plus haut";
    memset(e, 0, sizeof *e);
    e->ligne = num;
    if ((e->fichier = arene_strndup(a, d, lg)) == NULL) {
        *memoire = 1;
        return "m\xC3\xA9moire insuffisante";
    }
    const char *cd = p1 + 1, *cf = p2;
    rogner(&cd, &cf);
    char nom[32];
    size_t lc = (size_t)(cf - cd);
    if (lc == 0 || lc >= sizeof nom)
        return "cat\xC3\xA9gorie inconnue (COURS, DEVOIR, EXAMEN, ADMINISTRATION, CLUB, EVENEMENT, "
               "OPPORTUNITE, PERSONNEL, PUBLICITE, SUSPECT ou INCONNU)";
    memcpy(nom, cd, lc);
    nom[lc] = '\0';
    if (categorie_depuis_nom(nom, &e->categorie) != SM_OK)
        return "cat\xC3\xA9gorie inconnue (COURS, DEVOIR, EXAMEN, ADMINISTRATION, CLUB, EVENEMENT, "
               "OPPORTUNITE, PERSONNEL, PUBLICITE, SUSPECT ou INCONNU)";
    return lire_dates(p2 + 1, s + n, e);
}

int evaluation_lire_etiquettes(const char *texte, size_t n, Arene *a, Etiquette **t, size_t *nb,
                               size_t *ligne, const char **motif)
{
    size_t ligne_x;
    const char *motif_x;
    if (ligne == NULL)
        ligne = &ligne_x;
    if (motif == NULL)
        motif = &motif_x;
    *ligne = 0;
    *motif = NULL;
    if (t != NULL)
        *t = NULL;
    if (nb != NULL)
        *nb = 0;
    if ((texte == NULL && n > 0) || a == NULL || t == NULL || nb == NULL)
        return SM_ERR_ARGUMENT;
    if (n > EVAL_CSV_OCTETS_MAX) {
        *motif = "fichier trop gros (1 Mio au plus)";
        return SM_ERR_TAILLE;
    }
    if (n >= 3 && memcmp(texte, "\xEF\xBB\xBF", 3) == 0) {   /* BOM d'un tableur */
        texte += 3;
        n -= 3;
    }
    size_t lignes = 1;
    for (size_t i = 0; i < n && lignes <= EVAL_LIGNES_MAX; i++)
        lignes += texte[i] == '\n';
    Etiquette *tab = arene_alloc_tableau(a, lignes, sizeof *tab);
    if (tab == NULL)
        return SM_ERR_MEMOIRE;
    size_t k = 0, num = 0;
    for (size_t i = 0; i < n;) {
        const char *lf = memchr(texte + i, '\n', n - i);
        size_t fin = lf != NULL ? (size_t)(lf - texte) : n, lg = fin - i;
        num++;
        if (num > EVAL_LIGNES_MAX) {
            *motif = "trop de lignes (10 000 au plus)";
            break;
        }
        if (lg > 0 && texte[i + lg - 1] == '\r')
            lg--;
        if (lg > EVAL_LIGNE_OCTETS_MAX) {
            *motif = "ligne trop longue (4 096 octets au plus)";
            break;
        }
        const char *d = texte + i, *f = d + lg;
        rogner(&d, &f);
        int entete = 0, memoire = 0;
        if (d < f) {
            *motif = lire_ligne(texte + i, lg, num, a, tab, k, &tab[k], &entete, &memoire);
            if (memoire)
                return SM_ERR_MEMOIRE;
            if (*motif != NULL)
                break;
            k += !entete;
        }
        i = fin + 1;
    }
    if (*motif != NULL) {
        *ligne = num;
        return SM_ERR_FORMAT;
    }
    if (k == 0) {
        *motif = "aucun e-mail \xC3\xA9tiquet\xC3\xA9";
        return SM_ERR_FORMAT;
    }
    *t = tab;
    *nb = k;
    return SM_OK;
}

int evaluation_lister(const char *dossier, Arene *a, Etiquette **t, size_t *nb)
{
    if (t != NULL)
        *t = NULL;
    if (nb != NULL)
        *nb = 0;
    if (dossier == NULL || a == NULL || t == NULL || nb == NULL)
        return SM_ERR_ARGUMENT;
    ListeFichiers l;
    int code = pf_lister(dossier, ".eml", &l);
    if (code != SM_OK)
        return code;
    Etiquette *tab = arene_alloc_tableau(a, l.nb + 1, sizeof *tab);
    for (size_t i = 0; tab != NULL && i < l.nb; i++) {
        tab[i].categorie = CAT_INCONNU;
        tab[i].ligne = i + 1;
        if ((tab[i].fichier = arene_strdup(a, l.noms[i])) == NULL)
            tab = NULL;
    }
    if (tab != NULL) {
        *t = tab;
        *nb = l.nb;
    }
    pf_liste_liberer(&l);
    return tab != NULL ? SM_OK : SM_ERR_MEMOIRE;
}

/* ---- Exécution ---- */

/* Dates attendues de e retrouvées parmi les nb événements (chacun ne sert qu'une fois). */
static size_t retrouver(const Etiquette *e, const EnregistrementEvenement *ev, size_t nb)
{
    unsigned char pris[ORCHESTRATEUR_EVENEMENTS_MAX];
    size_t n = 0;
    if (nb > ORCHESTRATEUR_EVENEMENTS_MAX)
        nb = ORCHESTRATEUR_EVENEMENTS_MAX;
    memset(pris, 0, nb);
    for (size_t k = 0; k < e->nb_attendus; k++) {
        const DateAttendue *d = &e->attendus[k];
        for (size_t j = 0; j < nb; j++) {
            int ok = !ev[j].annule   /* ancienne date d'un report : pas un rendez-vous */
                  && (d->journee ? temps_minuit_tunis(ev[j].debut) == d->debut
                                 : ev[j].debut / 60 == d->debut / 60);
            if (ok && !pris[j]) {
                pris[j] = 1;
                n++;
                break;
            }
        }
    }
    return n;
}

/* Un e-mail (octets NULL : trop gros) dans un mode ; ajoute son résultat à *m. */
static int evaluer_un(const OptionsEvaluation *o, const CrochetsAgents *c, int evenements,
                      const unsigned char *octets, size_t n, const Etiquette *et, MesureMode *m,
                      Categorie *obtenue)
{
    uint64_t debut = pf_horloge_us();
    Email *e = NULL;
    int code = octets != NULL ? mime_analyser(octets, n, &e) : SM_ERR_TAILLE;
    Categorie cat = CAT_SUSPECT;   /* l'intake le met en quarantaine */
    const char *source = "regle";
    size_t retrouves = 0;
    if (code == SM_OK) {
        OptionsOrchestrateur oo;
        orchestrateur_options_defaut(&oo);
        oo.securite = o->securite;
        oo.regles = o->regles;
        oo.empreinte = "evaluation";
        oo.reception = intake_date_reception(e);
        oo.agents = *c;
        ResultatOrchestrateur r;
        code = orchestrateur_analyser(e->arene, e, &oo, &r);
        if (code == SM_OK) {
            cat = r.classement->categorie;
            source = r.source;
            retrouves = retrouver(et, r.evenements, r.nb_evenements);
        }
        orchestrateur_liberer(&r);
    } else if (code == SM_ERR_FORMAT || code == SM_ERR_PROFONDEUR || code == SM_ERR_LIMITE
               || code == SM_ERR_TAILLE) {
        code = SM_OK;
    }
    uint64_t duree = pf_horloge_us() - debut;
    email_liberer(e);
    if (code != SM_OK)
        return code;
    if (!categorie_valide((int)cat))
        cat = CAT_INCONNU;
    *obtenue = cat;
    m->nb++;
    m->justes += cat == et->categorie;
    m->confusion[et->categorie][cat]++;
    m->par_ia += strcmp(source, "ia") == 0;
    if (evenements) {
        m->attendus += et->nb_attendus;
        m->retrouves += retrouves;
    }
    m->duree_us += duree;
    if (duree > m->duree_max_us)
        m->duree_max_us = duree;
    return SM_OK;
}

/* Le fichier comme une copie importée : MIME_MARQUE_IMPORT puis son contenu (malloc). Trop gros :
 * SM_OK et *octets NULL. */
static int lire_copie(const char *dossier, const char *nom, uint64_t max, unsigned char **octets,
                      size_t *n)
{
    *octets = NULL;
    *n = 0;
    char *chemin = pf_joindre(dossier, nom);
    if (chemin == NULL)
        return SM_ERR_MEMOIRE;
    unsigned char *brut = NULL;
    size_t lu = 0;
    int code = pf_existe(chemin) ? pf_lire_fichier(chemin, max, &brut, &lu) : SM_ERR_INTROUVABLE;
    free(chemin);
    if (code == SM_ERR_TAILLE)
        return SM_OK;
    if (code != SM_OK)
        return code;
    size_t marque = sizeof MIME_MARQUE_IMPORT - 1;
    unsigned char *copie = lu < SIZE_MAX - marque ? malloc(marque + lu + 1) : NULL;
    if (copie != NULL) {
        memcpy(copie, MIME_MARQUE_IMPORT, marque);
        memcpy(copie + marque, brut, lu);
        copie[marque + lu] = '\0';
        *octets = copie;
        *n = marque + lu;
    }
    free(brut);
    return copie != NULL ? SM_OK : SM_ERR_MEMOIRE;
}

/* GET /health de llama-server, une fois. */
static EtatIaEvaluation sonder_ia(const OptionsEvaluation *o)
{
    if (o->url_ia == NULL)
        return EVAL_SANS_IA;
    ClientIa *c = NULL;
    int ok = client_ia_creer(&c, o->url_ia, o->boucle, 0) == SM_OK && client_ia_verifier(c);
    client_ia_liberer(c);
    return ok ? EVAL_IA_DISPONIBLE : EVAL_IA_INDISPONIBLE;
}

int evaluation_executer(const OptionsEvaluation *o, const Etiquette *t, size_t nb, Arene *a,
                        ResultatEvaluation *r, size_t *fautif)
{
    if (r != NULL)
        memset(r, 0, sizeof *r);
    if (fautif != NULL)
        *fautif = 0;
    if (o == NULL || o->dossier == NULL || (t == NULL && nb > 0) || a == NULL || r == NULL)
        return SM_ERR_ARGUMENT;
    unsigned modes = o->modes != 0 ? o->modes : (1u << EVAL_NB_MODES) - 1;
    uint64_t max = o->securite != NULL ? o->securite->taille_email_max : SECURITE_TAILLE_EMAIL_MAX;
    r->obtenues = arene_alloc_tableau(a, nb + 1, EVAL_NB_MODES * sizeof *r->obtenues);
    if (r->obtenues == NULL)
        return SM_ERR_MEMOIRE;
    r->ia = sonder_ia(o);
    Stockage *s = NULL;
    int code = stockage_ouvrir(&s, ":memory:");   /* réglages neufs, sans corrections */
    if (code == SM_OK && o->url_ia != NULL)
        code = stockage_ecrire_reglage(s, AGENTS_IA_REGLAGE_URL, o->url_ia);
    AgentsIa *x[EVAL_NB_MODES] = { NULL, NULL, NULL };
    CrochetsAgents c[EVAL_NB_MODES];
    for (int m = 0; code == SM_OK && m < EVAL_NB_MODES; m++) {
        if (!(modes & 1u << m) || (m != EVAL_REGLES && r->ia != EVAL_IA_DISPONIBLE))
            continue;
        code = agents_ia_creer(&x[m], s, o->securite, o->boucle, m == EVAL_REGLES);
        if (code != SM_OK)
            break;
        agents_ia_sans_cache(x[m]);   /* chaque mode, chaque e-mail : un vrai appel au modèle */
        if (m == EVAL_IA_SEULE)
            agents_ia_ia_seule(x[m]);
        c[m] = *agents_ia_crochets(x[m]);
        if (m == EVAL_IA_SEULE)
            c[m].evenements = NULL;   /* l'agent c n'est pas mesuré seul */
        r->modes[m].mesure = 1;
    }
    for (size_t i = 0; code == SM_OK && i < nb; i++) {
        unsigned char *octets = NULL;
        size_t n = 0;
        code = lire_copie(o->dossier, t[i].fichier, max, &octets, &n);
        if (code != SM_OK && fautif != NULL)
            *fautif = i;
        for (int m = 0; code == SM_OK && m < EVAL_NB_MODES; m++)
            if (r->modes[m].mesure)
                code = evaluer_un(o, &c[m], m != EVAL_IA_SEULE, octets, n, &t[i], &r->modes[m],
                                  &r->obtenues[i * EVAL_NB_MODES + (size_t)m]);
        free(octets);
        r->nb = i + 1;
    }
    for (int m = 0; m < EVAL_NB_MODES; m++)
        agents_ia_liberer(x[m]);
    stockage_fermer(s);
    return code;
}

/* ---- Markdown ---- */

#define TIRET "\xE2\x80\x94"   /* — */

static const char *const NOMS_MODES[EVAL_NB_MODES] = {
    "R\xC3\xA8gles seules", "IA seule", "Combin\xC3\xA9 (r\xC3\xA8gles + IA)"
};
static const char *const OBJECTIFS[EVAL_NB_MODES] = { "\xE2\x89\xA5 65 %", TIRET, "\xE2\x89\xA5 85 %" };

/* « 66,7 % » : num / den en pour cent, au dixième le plus proche (den > 0). */
static void pour_cent(Chaine *c, size_t num, size_t den)
{
    unsigned long long d = (unsigned long long)num * 1000u + den / 2;
    d /= den;
    chaine_printf(c, "%llu,%llu %%", d / 10, d % 10);
}

/* « 1,5 ms » ou, à partir d'une seconde, « 1,23 s » (arrondis). */
static void duree(Chaine *c, uint64_t us)
{
    unsigned long long dixiemes_ms = ((unsigned long long)us + 50) / 100;
    if (dixiemes_ms < 10000) {
        chaine_printf(c, "%llu,%llu ms", dixiemes_ms / 10, dixiemes_ms % 10);
        return;
    }
    unsigned long long centiemes = ((unsigned long long)us + 5000) / 10000;
    chaine_printf(c, "%llu,%02llu s", centiemes / 100, centiemes % 100);
}

/* Ce que montre la case d'un mode qui n'a pas été lancé. */
static const char *pas_lance(const ResultatEvaluation *r)
{
    return r->ia == EVAL_SANS_IA ? "non mesur\xC3\xA9 (--sans-ia)" : "IA indisponible";
}

static void moyenne_max(Chaine *c, const MesureMode *m)
{
    chaine_ajouter_texte(c, " | ");
    duree(c, m->nb > 0 ? m->duree_us / m->nb : 0);
    chaine_ajouter_texte(c, " | ");
    duree(c, m->duree_max_us);
    chaine_ajouter_texte(c, " |");
}

int evaluation_rapport(const ResultatEvaluation *r, const Etiquette *t, Chaine *c)
{
    if (r == NULL || c == NULL || (t == NULL && r->nb > 0) || (r->obtenues == NULL && r->nb > 0))
        return SM_ERR_ARGUMENT;
    const MesureMode *ms = r->modes;
    chaine_printf(c, "## R\xC3\xA9sultats de l'\xC3\xA9valuation\n\n"
                     "%zu e-mail(s) \xC3\xA9tiquet\xC3\xA9(s). Temps d'un e-mail : analyse MIME, s\xC3\xA9" "curit\xC3\xA9 et "
                     "agents (sans lecture du disque ni \xC3\xA9" "criture en base).\n\n"
                     "| Mode | Bonnes cat\xC3\xA9gories | Pr\xC3\xA9" "cision | Objectif | Rappel des \xC3\xA9v\xC3\xA9nements "
                     "| Temps moyen par e-mail | Temps max |\n|---|---:|---:|---:|---:|---:|---:|\n",
                  r->nb);
    for (int m = 0; m < EVAL_NB_MODES; m++) {
        if (!ms[m].mesure) {
            chaine_printf(c, "| %s | %s | " TIRET " | %s | " TIRET " | " TIRET " | " TIRET " |\n", NOMS_MODES[m],
                          pas_lance(r), OBJECTIFS[m]);
            continue;
        }
        chaine_printf(c, "| %s | %zu / %zu | ", NOMS_MODES[m], ms[m].justes, ms[m].nb);
        if (ms[m].nb > 0)
            pour_cent(c, ms[m].justes, ms[m].nb);
        else
            chaine_ajouter_texte(c, TIRET);
        chaine_printf(c, " | %s | ", OBJECTIFS[m]);
        if (m != EVAL_IA_SEULE && ms[m].attendus > 0) {
            chaine_printf(c, "%zu / %zu (", ms[m].retrouves, ms[m].attendus);
            pour_cent(c, ms[m].retrouves, ms[m].attendus);
            chaine_ajouter_texte(c, ")");
        } else {
            chaine_ajouter_texte(c, TIRET);
        }
        moyenne_max(c, &ms[m]);
        chaine_ajouter_texte(c, "\n");
    }
    if (ms[EVAL_IA_SEULE].mesure || ms[EVAL_COMBINE].mesure) {
        chaine_ajouter_texte(c, "\nCat\xC3\xA9gorie donn\xC3\xA9" "e par l'IA :");
        if (ms[EVAL_IA_SEULE].mesure)
            chaine_printf(c, " IA seule %zu / %zu%s", ms[EVAL_IA_SEULE].par_ia, ms[EVAL_IA_SEULE].nb,
                          ms[EVAL_COMBINE].mesure ? "," : "");
        if (ms[EVAL_COMBINE].mesure)
            chaine_printf(c, " combin\xC3\xA9 %zu / %zu", ms[EVAL_COMBINE].par_ia, ms[EVAL_COMBINE].nb);
        chaine_ajouter_texte(c, " (les autres : e-mail signal\xC3\xA9 par la s\xC3\xA9" "curit\xC3\xA9, r\xC3\xA8gle tr\xC3\xA8s "
                                "s\xC3\xBBre en mode combin\xC3\xA9, ou r\xC3\xA9ponse de l'IA absente ou refus\xC3\xA9" "e).\n");
    }

    chaine_ajouter_texte(c, "\n### Pr\xC3\xA9" "cision par cat\xC3\xA9gorie attendue\n\n"
                            "| Cat\xC3\xA9gorie attendue | E-mails | R\xC3\xA8gles seules | IA seule | Combin\xC3\xA9 |\n"
                            "|---|---:|---:|---:|---:|\n");
    for (int k = 0; k < CAT_NB; k++) {
        size_t total = 0;
        for (size_t i = 0; i < r->nb; i++)
            total += t[i].categorie == (Categorie)k;
        if (total == 0)
            continue;
        chaine_printf(c, "| %s | %zu |", categorie_libelle((Categorie)k), total);
        for (int m = 0; m < EVAL_NB_MODES; m++) {
            if (!ms[m].mesure) {
                chaine_ajouter_texte(c, " " TIRET " |");
                continue;
            }
            chaine_printf(c, " %zu / %zu (", ms[m].confusion[k][k], total);
            pour_cent(c, ms[m].confusion[k][k], total);
            chaine_ajouter_texte(c, ") |");
        }
        chaine_ajouter_texte(c, "\n");
    }

    for (int m = 0; m < EVAL_NB_MODES; m++) {
        if (!ms[m].mesure)
            continue;
        chaine_printf(c, "\n### Matrice de confusion : %s%s\n\nLignes : cat\xC3\xA9gorie attendue ; colonnes : "
                         "cat\xC3\xA9gorie obtenue.\n\n| Attendue \\ Obtenue |",
                      m == EVAL_REGLES ? "r\xC3\xA8gles seules" : m == EVAL_IA_SEULE ? "IA seule" : "combin\xC3\xA9",
                      "");
        for (int k = 0; k < CAT_NB; k++)
            chaine_printf(c, " %s |", categorie_libelle((Categorie)k));
        chaine_ajouter_texte(c, "\n|---|");
        for (int k = 0; k < CAT_NB; k++)
            chaine_ajouter_texte(c, "---:|");
        chaine_ajouter_texte(c, "\n");
        for (int k = 0; k < CAT_NB; k++) {
            size_t ligne = 0;
            for (int j = 0; j < CAT_NB; j++)
                ligne += ms[m].confusion[k][j];
            if (ligne == 0)
                continue;
            chaine_printf(c, "| %s |", categorie_libelle((Categorie)k));
            for (int j = 0; j < CAT_NB; j++)
                chaine_printf(c, " %zu |", ms[m].confusion[k][j]);
            chaine_ajouter_texte(c, "\n");
        }
        chaine_printf(c, "\n### E-mails mal class\xC3\xA9s : %s\n\n",
                      m == EVAL_REGLES ? "r\xC3\xA8gles seules" : m == EVAL_IA_SEULE ? "IA seule" : "combin\xC3\xA9");
        size_t erreurs = 0;
        for (size_t i = 0; i < r->nb; i++) {
            Categorie obtenue = r->obtenues[i * EVAL_NB_MODES + (size_t)m];
            if (obtenue == t[i].categorie)
                continue;
            erreurs++;
            chaine_printf(c, "- `%s` : attendu %s, obtenu %s\n", t[i].fichier, categorie_libelle(t[i].categorie),
                          categorie_libelle(obtenue));
        }
        if (erreurs == 0)
            chaine_ajouter_texte(c, "Aucun.\n");
    }
    return c->echec ? SM_ERR_MEMOIRE : SM_OK;   /* chaine.h : un échec arrête les ajouts suivants */
}

int evaluation_rapport_mesure(const ResultatEvaluation *r, uint64_t memoire_pic, Chaine *c)
{
    if (r == NULL || c == NULL)
        return SM_ERR_ARGUMENT;
    chaine_printf(c, "## Mesures de performance\n\n"
                     "%zu e-mail(s). Temps d'un e-mail : analyse MIME, s\xC3\xA9" "curit\xC3\xA9 et agents (sans lecture "
                     "du disque ni \xC3\xA9" "criture en base).\n\n"
                     "| Mode | Temps moyen par e-mail | Temps max | Objectif |\n|---|---:|---:|---:|\n",
                  r->nb);
    static const int MODES[] = { EVAL_REGLES, EVAL_COMBINE };
    static const char *const NOMS[] = { "R\xC3\xA8gles seules", "Avec l'IA (combin\xC3\xA9)" };
    static const char *const BUTS[] = { "< 0,5 s", "< 10 s" };
    for (int k = 0; k < 2; k++) {
        const MesureMode *m = &r->modes[MODES[k]];
        if (m->mesure) {
            chaine_printf(c, "| %s", NOMS[k]);
            moyenne_max(c, m);
            chaine_printf(c, " %s |\n", BUTS[k]);
        } else {
            chaine_printf(c, "| %s | %s | " TIRET " | %s |\n", NOMS[k], pas_lance(r), BUTS[k]);
        }
    }
    unsigned long long dixiemes = ((unsigned long long)(memoire_pic >> 10) * 10u + 512u) >> 10;   /* Kio : pas de débordement */
    chaine_ajouter_texte(c, "\nPic de m\xC3\xA9moire du processus supmail : ");
    if (memoire_pic == 0)
        chaine_ajouter_texte(c, "inconnu");
    else
        chaine_printf(c, "%llu,%llu Mio", dixiemes / 10, dixiemes % 10);
    chaine_ajouter_texte(c, " (objectif : moins de 4 Go au total avec le mod\xC3\xA8le ; la m\xC3\xA9moire de "
                            "llama-server se mesure \xC3\xA0 part, avec scripts/mesurer-ia.ps1).\n");
    return c->echec ? SM_ERR_MEMOIRE : SM_OK;   /* chaine.h : un échec arrête les ajouts suivants */
}
