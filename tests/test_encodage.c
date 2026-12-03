/* test_encodage.c — écriture MIME : base64 en lignes, paramètres RFC 2231. */
#include "mini_test.h"
#include "mime/decodage.h"
#include "mime/encodage.h"
#include "util/chaine.h"
#include "util/erreurs.h"

#include <stdlib.h>
#include <string.h>

static void verifier_b64(const char *entree, const char *attendu)
{
    Chaine c;
    chaine_init(&c);
    VERIFIER_EGAL_ENTIER(encodage_base64(&c, entree, strlen(entree)), SM_OK);
    VERIFIER_EGAL_TEXTE(c.donnees != NULL ? c.donnees : "", attendu);
    chaine_liberer(&c);
}

static void test_encodage_base64_vecteurs(void)
{
    verifier_b64("", "");
    verifier_b64("f", "Zg==\r\n");
    verifier_b64("fo", "Zm8=\r\n");
    verifier_b64("foo", "Zm9v\r\n");
    verifier_b64("foob", "Zm9vYg==\r\n");
    verifier_b64("foobar", "Zm9vYmFy\r\n");
}

/* Lignes de 76 caractères au plus (RFC 2045), chacune finie par CRLF ; aller-retour exact. */
static void test_encodage_base64_lignes(void)
{
    unsigned char d[1000];
    for (size_t i = 0; i < sizeof d; i++)
        d[i] = (unsigned char)(i * 37u + 11u);
    size_t tailles[] = { 1, 56, 57, 58, 114, 1000 };
    for (size_t k = 0; k < sizeof tailles / sizeof tailles[0]; k++) {
        size_t n = tailles[k];
        Chaine c;
        chaine_init(&c);
        VERIFIER_EGAL_ENTIER(encodage_base64(&c, d, n), SM_OK);
        VERIFIER_EGAL_ENTIER(c.taille, encodage_base64_taille(n));
        size_t debut = 0;
        for (size_t i = 0; i + 1 < c.taille; i++) {
            if (c.donnees[i] == '\r') {
                VERIFIER(c.donnees[i + 1] == '\n');
                VERIFIER(i - debut <= 76);
                debut = i + 2;
            }
        }
        VERIFIER(c.taille >= 2 && c.donnees[c.taille - 2] == '\r' && c.donnees[c.taille - 1] == '\n');
        unsigned char *retour = malloc(base64_taille_max(c.taille));
        int invalide = 0;
        size_t m = retour ? base64_decoder(c.donnees, c.taille, retour, &invalide) : 0;
        VERIFIER_EGAL_OCTETS(retour, m, d, n);
        VERIFIER_EGAL_ENTIER(invalide, 0);
        free(retour);
        chaine_liberer(&c);
    }
    /* 57 octets : exactement une ligne de 76 caractères. */
    VERIFIER_EGAL_ENTIER(encodage_base64_taille(57), 78);
    VERIFIER_EGAL_ENTIER(encodage_base64_taille(58), 78 + 6);
    VERIFIER_EGAL_ENTIER(encodage_base64_taille(0), 0);
    /* Taille qui déborderait : 0, et l'encodage refuse. */
    VERIFIER_EGAL_ENTIER(encodage_base64_taille((size_t)-1), 0);
}

static void verifier_param(const char *nom, const char *valeur, const char *attendu)
{
    Chaine c;
    chaine_init(&c);
    VERIFIER_EGAL_ENTIER(encodage_parametre(&c, nom, valeur), SM_OK);
    VERIFIER_EGAL_TEXTE(c.donnees != NULL ? c.donnees : "", attendu);
    chaine_liberer(&c);
}

/* Paramètre RFC 2231 : seuls les attr-char restent tels quels ; tout le reste (accents, espaces,
 * guillemets, point-virgule, fins de ligne) est écrit %XX : la valeur ne peut pas casser l'en-tête. */
static void test_encodage_parametre_rfc2231(void)
{
    verifier_param("filename", "devoir.pdf", "; filename*=utf-8''devoir.pdf");
    verifier_param("name", "\xC3\xA9t\xC3\xA9 2026.pdf", "; name*=utf-8''%C3%A9t%C3%A9%202026.pdf");
    verifier_param("filename", "a\"b;c\r\nX-Pirate: 1", "; filename*=utf-8''a%22b%3Bc%0D%0AX-Pirate%3A%201");
    verifier_param("filename", "", "; filename*=utf-8''");
    Chaine c;
    chaine_init(&c);
    VERIFIER_EGAL_ENTIER(encodage_parametre(&c, "filename", NULL), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(encodage_parametre(&c, NULL, "x"), SM_ERR_ARGUMENT);
    chaine_liberer(&c);
}

void suite_encodage(void)
{
    LANCER(test_encodage_base64_vecteurs);
    LANCER(test_encodage_base64_lignes);
    LANCER(test_encodage_parametre_rfc2231);
}
