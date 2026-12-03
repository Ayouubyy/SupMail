/* test_terminal.c — texte d'un e-mail affiché sans danger dans un terminal. */
#include "mini_test.h"
#include "util/arene.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/terminal.h"

#include <string.h>

static void verifier_nettoyage(const char *s, size_t n, unsigned options, const char *attendu)
{
    Chaine c;
    chaine_init(&c);
    chaine_ajouter_texte(&c, "<");   /* le texte est ajouté, pas recopié par-dessus */
    VERIFIER_EGAL_ENTIER(terminal_nettoyer(&c, s, n, options), SM_OK);
    VERIFIER(c.donnees != NULL && c.donnees[0] == '<');
    if (c.donnees != NULL)
        VERIFIER_EGAL_TEXTE(c.donnees + 1, attendu);
    chaine_liberer(&c);
}

#define NETTOYER(s, opt, attendu) verifier_nettoyage((s), sizeof(s) - 1, (opt), (attendu))

/* Séquences d'échappement : ESC, CSI sur 8 bits, OSC, DEL, NUL. */
static void test_terminal_controles(void)
{
    NETTOYER("a\x1b[2Jb", 0, "a?[2Jb");
    NETTOYER("x\xC2\x9B" "31mz", 0, "x?31mz");                   /* U+009B (CSI) */
    NETTOYER("t\x1b]0;titre\x07" "fin", 0, "t?]0;titre?fin");    /* OSC … BEL */
    NETTOYER("\x7f", 0, "?");
    NETTOYER("a\0b", 0, "a?b");                                    /* NUL dans les n octets */
    NETTOYER("n\xC2\x85l", TERMINAL_LIGNES, "n?l");                /* U+0085 (NEL) */
    NETTOYER("\x01\x1f", TERMINAL_LIGNES, "??");
}

/* Une ligne : retours et tabulations deviennent des espaces (pas de fausse ligne « Statut : »). */
static void test_terminal_une_ligne(void)
{
    NETTOYER("l1\nStatut : recu\tz\r", 0, "l1 Statut : recu z ");
}

/* Plusieurs lignes (extrait) : \n et \t gardés, \r\n devient \n, un \r seul est remplacé. */
static void test_terminal_lignes(void)
{
    NETTOYER("l1\r\nl2\tz\rw", TERMINAL_LIGNES, "l1\nl2\tz?w");
    NETTOYER("fin\r", TERMINAL_LIGNES, "fin?");
}

/* Le texte ordinaire passe tel quel : accents, espace insécable, tiret, emoji. */
static void test_terminal_texte_ordinaire(void)
{
    const char *s = "R\xC3\xA9union \xC3\xA9t\xC3\xA9\xC2\xA0\xE2\x80\x94 ok \xF0\x9F\x93\x85";
    verifier_nettoyage(s, strlen(s), 0, s);
    verifier_nettoyage(s, strlen(s), TERMINAL_LIGNES, s);
}

/* Octets qui ne forment pas de l'UTF-8 valide : un '?' par octet. */
static void test_terminal_utf8_invalide(void)
{
    NETTOYER("\xff\xc3", 0, "??");
    NETTOYER("a\xC0\xAF" "b", 0, "a??b");             /* forme trop longue de '/' */
    NETTOYER("\xED\xA0\x80", 0, "???");               /* demi-code */
    NETTOYER("\xE2\x82", 0, "??");                    /* séquence tronquée */
}

/* Contrôles bidirectionnels (RLO dans un nom de pièce) : l'ordre affiché reste l'ordre réel. */
static void test_terminal_bidi(void)
{
    NETTOYER("devoir\xE2\x80\xAE" "fdp.exe", 0, "devoir?fdp.exe");   /* U+202E */
    NETTOYER("\xE2\x80\xAA" "a\xE2\x81\xA6" "b\xE2\x81\xA9", 0, "?a?b?");
    NETTOYER("\xE2\x80\xA9", 0, "\xE2\x80\xA9");                    /* U+2029 : pas un contrôle bidi */
}

static void test_terminal_texte_arene(void)
{
    Arene *a = arene_creer(0);
    VERIFIER(a != NULL);
    const char *t = terminal_texte(a, "Objet\x1b[31m", 0);
    VERIFIER(t != NULL);
    if (t != NULL)
        VERIFIER_EGAL_TEXTE(t, "Objet?[31m");
    t = terminal_texte(a, NULL, 0);
    VERIFIER(t != NULL);
    if (t != NULL)
        VERIFIER_EGAL_TEXTE(t, "");
    arene_liberer(a);
    VERIFIER_EGAL_ENTIER(terminal_nettoyer(NULL, "x", 1, 0), SM_ERR_ARGUMENT);
}

void suite_terminal(void)
{
    LANCER(test_terminal_controles);
    LANCER(test_terminal_une_ligne);
    LANCER(test_terminal_lignes);
    LANCER(test_terminal_texte_ordinaire);
    LANCER(test_terminal_utf8_invalide);
    LANCER(test_terminal_bidi);
    LANCER(test_terminal_texte_arene);
}
