/*
 * format.h — vérification des chaînes de format de type printf par le compilateur.
 *
 * Sous MinGW, « format(printf) » suit les règles de l'ancienne bibliothèque
 * Microsoft (pas de %zu ni %lld) ; « gnu_printf » suit le C99, que la
 * bibliothèque UCRT utilisée ici sait afficher.
 */
#ifndef SUPMAIL_FORMAT_H
#define SUPMAIL_FORMAT_H

#if defined(__MINGW32__)
#define SM_FORMAT_PRINTF(fmt, args) __attribute__((format(gnu_printf, fmt, args)))
#elif defined(__GNUC__)
#define SM_FORMAT_PRINTF(fmt, args) __attribute__((format(printf, fmt, args)))
#else
#define SM_FORMAT_PRINTF(fmt, args)
#endif

#endif
