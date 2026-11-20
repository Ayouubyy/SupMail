/* test_decodage.c — décodeurs base64 et quoted-printable. */
#include "mini_test.h"
#include "mime/decodage.h"

#include <string.h>

/* Décode s en base64 ; vérifie le résultat et le drapeau « invalide ». */
#define B64(s, attendu, n_attendu, inv_attendu)                                   \
    do {                                                                          \
        unsigned char sortie_[256];                                               \
        int invalide_ = 0;                                                        \
        size_t n_ = base64_decoder((s), strlen(s), sortie_, &invalide_);          \
        VERIFIER(n_ <= base64_taille_max(strlen(s)));                             \
        VERIFIER_EGAL_OCTETS(sortie_, n_, (attendu), (n_attendu));                \
        VERIFIER_EGAL_ENTIER(invalide_, (inv_attendu));                           \
    } while (0)

#define QP(s, entete, attendu)                                                    \
    do {                                                                          \
        unsigned char sortie_[256];                                               \
        size_t n_ = qp_decoder((s), strlen(s), sortie_, (entete));                \
        VERIFIER(n_ <= strlen(s));                                                \
        VERIFIER_EGAL_OCTETS(sortie_, n_, (attendu), strlen(attendu));            \
    } while (0)

static void test_base64_vecteurs_rfc4648(void)
{
    B64("", "", 0, 0);
    B64("Zg==", "f", 1, 0);
    B64("Zm8=", "fo", 2, 0);
    B64("Zm9v", "foo", 3, 0);
    B64("Zm9vYg==", "foob", 4, 0);
    B64("Zm9vYmE=", "fooba", 5, 0);
    B64("Zm9vYmFy", "foobar", 6, 0);
}

static void test_base64_tolerances(void)
{
    B64("TW\r\nFu", "Man", 3, 0);
    B64("TW Fu\t", "Man", 3, 0);
    B64("TWE", "Ma", 2, 0);                         /* remplissage absent */
    B64("TW*Fu", "Man", 3, 1);
    B64("TWE=garbage", "Ma", 2, 1);
    B64("TWE=\r\n", "Ma", 2, 0);
    B64("TQ==", "M", 1, 0);
    B64("T", "", 0, 1);                             /* un caractère seul ne fait aucun octet */
    B64("SGVsbG8gV29ybGQ*", "Hello World", 11, 1);
    B64("Q2Fmw6k=", "Caf\xC3\xA9", 5, 0);
    B64("+/+/", "\xFB\xFF\xBF", 3, 0);
}

static void test_qp_corps(void)
{
    QP("Caf=C3=A9", 0, "Caf\xC3\xA9");
    QP("a=\r\nb", 0, "ab");
    QP("a=\nb", 0, "ab");
    QP("=c3=a9", 0, "\xC3\xA9");
    QP("=ZZ", 0, "=ZZ");
    QP("=4", 0, "=4");
    QP("abc=", 0, "abc");
    QP("a_b", 0, "a_b");
    QP("ligne 1\r\nligne 2", 0, "ligne 1\r\nligne 2");
}

static void test_qp_mode_entete(void)
{
    QP("Caf=C3=A9_cr=C3=A8me", 1, "Caf\xC3\xA9 cr\xC3\xA8me");
    QP("R=E9union_du_club", 1, "R\xE9union du club");
}

void suite_decodage(void)
{
    LANCER(test_base64_vecteurs_rfc4648);
    LANCER(test_base64_tolerances);
    LANCER(test_qp_corps);
    LANCER(test_qp_mode_entete);
}
