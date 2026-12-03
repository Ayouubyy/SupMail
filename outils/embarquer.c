/*
 * embarquer.c — intègre les fichiers du tableau de bord (src/web/static/) au programme.
 *
 * Outil de construction, compilé et lancé par make (voir Makefile) avec le même compilateur que
 * SupMail : aucune autre dépendance (ni Python, ni xxd). Il écrit un fichier C qui définit le
 * tableau RESSOURCES_INTEGREES déclaré dans src/web/ressources_integrees.h :
 *
 *   embarquer <sortie.c> <nom> <type> <fichier> [<nom> <type> <fichier>]...
 *
 *   nom      nom servi, « index.html » pour l'adresse « /index.html » (sans « / » au début :
 *            MSYS2 réécrirait l'argument en chemin Windows) ; lettres, chiffres, « . _ - » ;
 *   type     valeur de l'en-tête Content-Type ;
 *   fichier  fichier à intégrer, lu en binaire : ses octets sont livrés tels quels.
 *
 * Chaque fichier devient une liste de chaînes C (une par ligne, coupée à MORCEAU_MAX octets :
 * ISO C ne garantit pas les littéraux de plus de 4095 caractères). Une coupure ne tombe jamais
 * au milieu de la marque du jeton, que ressource_assembler cherche morceau par morceau. Tout
 * octet hors de l'ASCII imprimable est écrit en octal (3 chiffres : un chiffre qui suit ne s'y
 * rattache pas), « ? » est échappé (trigraphes). Un octet NUL est refusé (les morceaux sont des
 * chaînes terminées par NUL), comme un fichier de plus de FICHIER_MAX octets.
 *
 * En cas d'erreur : message sur stderr, code de sortie 1, fichier de sortie supprimé.
 *
 * Tests : tests/test_ressources_embarquer.c inclut ce fichier avec EMBARQUER_SANS_MAIN défini.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FICHIER_MAX   (4u * 1024u * 1024u)
#define MORCEAU_MAX   1024u
#define MARQUE_JETON  "{{JETON}}"          /* RESSOURCE_MARQUE_JETON (src/web/ressources.h) */
#define NB_MAX        32

static int lire_fichier(const char *chemin, unsigned char **donnees, size_t *taille)
{
    *donnees = NULL;
    *taille = 0;
    FILE *f = fopen(chemin, "rb");
    if (f == NULL) {
        fprintf(stderr, "embarquer : impossible d'ouvrir %s\n", chemin);
        return 0;
    }
    size_t cap = 4096, n = 0;
    unsigned char *d = malloc(cap);
    int ok = d != NULL;
    while (ok) {
        if (n == cap) {
            if (cap >= FICHIER_MAX) {
                fprintf(stderr, "embarquer : %s dépasse %u octets\n", chemin, FICHIER_MAX);
                ok = 0;
                break;
            }
            size_t nouvelle = cap * 2 > FICHIER_MAX ? FICHIER_MAX : cap * 2;
            unsigned char *p = realloc(d, nouvelle);
            if (p == NULL) {
                ok = 0;
                break;
            }
            d = p;
            cap = nouvelle;
        }
        size_t lu = fread(d + n, 1, cap - n, f);
        n += lu;
        if (lu == 0) {
            if (ferror(f)) {
                fprintf(stderr, "embarquer : lecture de %s impossible\n", chemin);
                ok = 0;
            }
            break;
        }
    }
    fclose(f);
    if (ok && n > FICHIER_MAX) {
        fprintf(stderr, "embarquer : %s dépasse %u octets\n", chemin, FICHIER_MAX);
        ok = 0;
    }
    if (ok && memchr(d, '\0', n) != NULL) {
        fprintf(stderr, "embarquer : %s contient un octet NUL\n", chemin);
        ok = 0;
    }
    if (!ok) {
        free(d);
        return 0;
    }
    *donnees = d;
    *taille = n;
    return 1;
}

/* Écrit les octets [debut, fin) comme une chaîne C sur une ligne. */
static void ecrire_morceau(FILE *s, const unsigned char *d, size_t debut, size_t fin)
{
    fputs("    \"", s);
    for (size_t i = debut; i < fin; i++) {
        unsigned char o = d[i];
        if (o == '\n')
            fputs("\\n", s);
        else if (o == '\t')
            fputs("\\t", s);
        else if (o == '"' || o == '\\' || o == '?')
            fprintf(s, "\\%c", o);
        else if (o >= 0x20 && o < 0x7F)
            fputc(o, s);
        else
            fprintf(s, "\\%03o", (unsigned)o);
    }
    fputs("\",\n", s);
}

/* Fin du morceau qui commence en debut : après le prochain saut de ligne, au plus MORCEAU_MAX
 * octets plus loin, sans couper la marque du jeton. */
static size_t fin_morceau(const unsigned char *d, size_t n, size_t debut)
{
    size_t limite = n - debut > MORCEAU_MAX ? debut + MORCEAU_MAX : n;
    for (size_t i = debut; i < limite; i++)
        if (d[i] == '\n')
            return i + 1;
    if (limite == n)
        return n;
    const size_t m = strlen(MARQUE_JETON);
    /* Une marque qui commence avant limite et finit après : couper juste avant elle. */
    for (size_t k = limite > debut + m ? limite - m + 1 : debut + 1; k < limite; k++)
        if (n - k >= m && memcmp(d + k, MARQUE_JETON, m) == 0)
            return k;
    return limite;
}

/* Type : ASCII imprimable sans « " », « \ » ni « ? » (recopié tel quel dans une chaîne C). */
static int argument_valide(const char *a)
{
    if (*a == '\0')
        return 0;
    for (const char *p = a; *p != '\0'; p++)
        if (*p < 0x20 || *p >= 0x7F || *p == '"' || *p == '\\' || *p == '?')
            return 0;
    return 1;
}

/* Nom servi : lettres, chiffres, « . », « _ », « - », sans « . » au début. */
static int nom_valide(const char *a)
{
    if (*a == '\0' || *a == '.')
        return 0;
    for (const char *p = a; *p != '\0'; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') ||
              *p == '.' || *p == '_' || *p == '-'))
            return 0;
    return 1;
}

/* Ferme la sortie ; 1 si toutes les écritures ont réussi. Une écriture ratée en cours de route
 * (disque plein) laisse l'indicateur d'erreur du flux, même si la dernière vidange réussit : il
 * est lu avant fclose. */
static int fermer_sortie(FILE *s)
{
    int ok = !ferror(s);
    if (fclose(s) != 0)
        ok = 0;
    return ok;
}

/* Corps du programme : code de sortie 0 ou 1. */
static int embarquer(int argc, char **argv)
{
    if (argc < 5 || (argc - 2) % 3 != 0 || (argc - 2) / 3 > NB_MAX) {
        fprintf(stderr, "usage : embarquer <sortie.c> <nom> <type> <fichier> [...]\n");
        return 1;
    }
    const char *sortie = argv[1];
    int nb = (argc - 2) / 3;
    for (int i = 0; i < nb; i++)
        if (!nom_valide(argv[2 + 3 * i]) ||
            !argument_valide(argv[3 + 3 * i])) {
            fprintf(stderr, "embarquer : nom ou type invalide (%d)\n", i + 1);
            return 1;
        }

    FILE *s = fopen(sortie, "wb");
    if (s == NULL) {
        fprintf(stderr, "embarquer : impossible d'écrire %s\n", sortie);
        return 1;
    }
    fputs("/* Fichier produit par outils/embarquer.c à partir de src/web/static/ : ne pas le\n"
          " * modifier, il est réécrit à chaque construction. */\n"
          "#include \"web/ressources_integrees.h\"\n\n"
          "#include <stddef.h>\n", s);
    int ok = 1;
    for (int i = 0; i < nb && ok; i++) {
        const char *fichier = argv[4 + 3 * i];
        unsigned char *d;
        size_t n;
        if (!lire_fichier(fichier, &d, &n)) {
            ok = 0;
            break;
        }
        fprintf(s, "\n/* /%s */\nstatic const char *const MORCEAUX_%d[] = {\n", argv[2 + 3 * i], i);
        for (size_t debut = 0; debut < n;) {
            size_t fin = fin_morceau(d, n, debut);
            ecrire_morceau(s, d, debut, fin);
            debut = fin;
        }
        fputs("    NULL\n};\n", s);
        free(d);
    }
    if (ok) {
        fputs("\nconst Ressource RESSOURCES_INTEGREES[] = {\n", s);
        for (int i = 0; i < nb; i++)
            fprintf(s, "    { \"/%s\", \"%s\", MORCEAUX_%d },\n", argv[2 + 3 * i], argv[3 + 3 * i], i);
        fprintf(s, "};\n\nconst size_t RESSOURCES_INTEGREES_NB = %d;\n", nb);
    }
    if (!fermer_sortie(s))
        ok = 0;
    if (!ok) {
        remove(sortie);
        return 1;
    }
    return 0;
}

#ifndef EMBARQUER_SANS_MAIN
int main(int argc, char **argv)
{
    return embarquer(argc, argv);
}
#endif
