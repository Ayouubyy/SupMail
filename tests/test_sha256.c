/* test_sha256.c — SHA-256 contre les vecteurs de test du NIST. */
#include "mini_test.h"
#include "util/sha256.h"

#include <stdlib.h>
#include <string.h>

static void test_sha256_vide(void)
{
    char hex[65];
    sha256_hex("", 0, hex);
    VERIFIER_EGAL_TEXTE(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
}

static void test_sha256_abc(void)
{
    char hex[65];
    sha256_hex("abc", 3, hex);
    VERIFIER_EGAL_TEXTE(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

static void test_sha256_deux_blocs(void)
{
    const char *m = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    char hex[65];
    sha256_hex(m, strlen(m), hex);
    VERIFIER_EGAL_TEXTE(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

static void test_sha256_million_a_par_morceaux(void)
{
    static const size_t morceaux[] = { 1, 63, 64, 65, 1000 };
    char a[1000];
    memset(a, 'a', sizeof a);
    Sha256 s;
    sha256_init(&s);
    size_t reste = 1000000, i = 0;
    while (reste > 0) {
        size_t n = morceaux[i++ % 5];
        if (n > reste)
            n = reste;
        sha256_maj(&s, a, n);
        reste -= n;
    }
    unsigned char condensat[32];
    char hex[65];
    sha256_fin(&s, condensat);
    octets_vers_hex(condensat, 32, hex);
    VERIFIER_EGAL_TEXTE(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

void suite_sha256(void)
{
    LANCER(test_sha256_vide);
    LANCER(test_sha256_abc);
    LANCER(test_sha256_deux_blocs);
    LANCER(test_sha256_million_a_par_morceaux);
}
