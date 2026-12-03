/*
 * outils_courriel.h — fabrique, en mémoire, d'e-mails complets (.eml) pour les tests des couches
 * de sécurité et pour les fichiers piégés de tests/fixtures/pieges/.
 */
#ifndef OUTILS_COURRIEL_H
#define OUTILS_COURRIEL_H

#include <stddef.h>

#include "util/chaine.h"

/* En-têtes d'un e-mail ordinaire de la scolarité (sans MIME-Version ni Content-Type). */
#define MT_ENTETES_SCOLARITE                                                                       \
    "From: =?utf-8?Q?Scolarit=C3=A9?= <scolarite@supcom.tn>\r\n"                                   \
    "To: etudiant@supcom.tn\r\n"                                                                   \
    "Subject: Essai\r\n"                                                                           \
    "Date: Tue, 01 Dec 2026 10:00:00 +0100\r\n"                                                    \
    "Message-ID: <essai@supcom.tn>\r\n"

typedef struct {
    const char *nom;       /* NULL : sans nom */
    const char *type;      /* type annoncé, ex. "application/pdf" */
    const void *donnees;
    size_t      taille;
} MtPiece;

/*
 * Écrit dans sortie (vidée d'abord) un e-mail : les lignes d'en-têtes entetes (« Nom: valeur\r\n »),
 * puis le corps : texte (text/plain) et/ou html (text/html), en multipart/alternative s'il y a les
 * deux, et les pièces, en multipart/mixed s'il y en a. Corps et pièces en base64, sauf une pièce
 * message/rfc822, écrite telle quelle. Le nom d'une pièce est écrit en paramètre RFC 2231.
 * Renvoie 0 si tout va bien.
 */
int mt_courriel(Chaine *sortie, const char *entetes, const char *texte, const char *html,
                const MtPiece *pieces, size_t nb);

#endif
