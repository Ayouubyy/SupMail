/*
 * mini_test.h — petit cadre de tests unitaires écrit pour SupMail.
 *
 * Chaque fichier tests/test_<module>.c expose une fonction suite_<module>()
 * qui appelle LANCER(test_x) pour chacun de ses tests. tests/test_main.c
 * appelle toutes les suites puis mt_resume().
 *
 * Une vérification qui échoue affiche « ÉCHEC fichier:ligne: expression »
 * et le test continue : on voit toutes les erreurs d'un coup.
 */
#ifndef MINI_TEST_H
#define MINI_TEST_H

#include <stddef.h>

void mt_lancer(const char *nom, void (*f)(void));
void mt_verifier(int ok, const char *expr, const char *fichier, int ligne);
void mt_egal_entier(long long a, long long b, const char *ea, const char *eb,
                    const char *fichier, int ligne);
void mt_egal_texte(const char *a, const char *b, const char *ea, const char *eb,
                   const char *fichier, int ligne);
void mt_egal_octets(const void *a, size_t na, const void *b, size_t nb,
                    const char *ea, const char *eb, const char *fichier, int ligne);
int  mt_resume(void);
void mt_definir_filtre(const char *prefixe);

#define LANCER(f) mt_lancer(#f, f)
#define VERIFIER(c) mt_verifier(!!(c), #c, __FILE__, __LINE__)
#define VERIFIER_EGAL_ENTIER(a, b) \
    mt_egal_entier((long long)(a), (long long)(b), #a, #b, __FILE__, __LINE__)
#define VERIFIER_EGAL_TEXTE(a, b) mt_egal_texte((a), (b), #a, #b, __FILE__, __LINE__)
#define VERIFIER_EGAL_OCTETS(a, na, b, nb) \
    mt_egal_octets((a), (na), (b), (nb), #a, #b, __FILE__, __LINE__)

#endif
