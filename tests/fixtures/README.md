# E-mails de test

Chaque `NN-nom.eml` a un `NN-nom.attendu` écrit à la main : le résumé que `email_resumer()` doit produire.
Les fichiers gardent leurs octets exacts (`.gitattributes` : `-text`) : tous en CRLF, sauf
`10-fins-de-ligne-lf.eml` (LF seul). Toutes les personnes et adresses sont fictives.

## Format produit par la macro (07, 08, 09, 18)

Correspondance entre les en-têtes et parties écrits par `capture/SupMailCapture.bas` et les fixtures :

| Écrit par la macro | Procédure | Fixtures |
|---|---|---|
| En-têtes Internet d'origine, sans `MIME-Version`, `Content-Type`, `Content-Transfer-Encoding` ni `X-SupMail-*` venus de l'extérieur. Sont aussi retirées les lignes qui ne sont pas des champs (bannière) et les lignes vides du début ; s'il ne reste aucun `From:`, ce sont les en-têtes reconstruits qui sont écrits | `EntetesTransport`, `NettoyerEntetes`, `NomChampValide` | 07, 08 |
| `X-SupMail-Type-Origine:` (ancien Content-Type) | `NettoyerEntetes` | 07, 08 |
| `From`, `To`, `Cc`, `Subject`, `Date`, `Message-ID` reconstruits + `X-SupMail-Entetes: synthetiques`. Adresses en `"Nom" <adresse>` (nom entre guillemets s'il est en ASCII, mot encodé sinon ; `<adresse>` seule si le nom manque ou répète l'adresse), `To` et `Cc` tirés des destinataires (adresses SMTP), `Date` à la seconde (`PR_CLIENT_SUBMIT_TIME`). Sans adresse SMTP pour l'expéditeur : `From: "Nom" <>` et `X-SupMail-Expediteur: sans-adresse-smtp` | `EntetesSynthetiques`, `BoiteAuxLettres`, `AdresseSmtpExpediteur`, `ListeDestinataires` | 09 |
| `X-SupMail-PJ-Ignoree: nom; raison=taille\|type\|erreur` | `PreparerPiece`, `PreparerInvitation` | 09 |
| `X-SupMail-Corps: indisponible` (e-mail chiffré : en-têtes seuls, aucune partie) | `SupMail_Capturer`, `LireCorps` | 18 |
| `X-SupMail-Capture: 1`, `X-SupMail-Type: mail\|reunion`, `X-SupMail-Recu:` (UTC à la seconde, lu dans `PR_MESSAGE_DELIVERY_TIME`) | `SupMail_Capturer`, `HeureReception`, `DateRfc5322` | 07, 08, 09, 18 |
| `Content-Type: multipart/mixed; boundary="=_SupMail_<16 hex>"` | `SupMail_Capturer`, `Hexa` | 07, 08, 09, 18 |
| `multipart/alternative` de frontière `<frontière>_alt` : `text/plain` puis `text/html`, UTF-8, base64 | `SupMail_Capturer`, `Base64Utf8` | 07, 08 (texte seul : 09) |
| Pièce jointe : type MIME annoncé (`PR_ATTACH_MIME_TAG`, sinon d'après l'extension), `Content-Disposition: attachment\|inline; filename="…"` (mot encodé `=?UTF-8?B?…?=` si accents ; `inline` seulement si le HTML cite `cid:<id>` ou si Outlook cache la pièce), `Content-ID` s'il existe, base64 | `PreparerPiece`, `TypeSelonExtension`, `EcrirePiece`, `NomParametre`, `Base64Fichier` | 07 |
| Élément Outlook joint (« Transférer comme pièce jointe ») : fichier `.msg` (format Outlook, pas RFC 822), nommé d'après son titre, en `application/vnd.ms-outlook` | `PreparerPiece`, `NomElementInclus` | aucune |
| `invitation.ics` en `text/calendar; method=REQUEST; charset=utf-8` (invitation) ou `method=CANCEL` (annulation, `IPM.Schedule.Meeting.Canceled`) : c'est la classe du message Outlook qui fixe la méthode annoncée, la ligne `METHOD` du fichier peut différer | `PreparerInvitation`, `MethodeReunion`, `EcrirePiece` | 08 (invitation) |

La fixture 18 est un e-mail chiffré dont Outlook n'a pas pu lire le corps, écrit à la main dans le
format de la macro (pas encore vérifié sur un vrai e-mail chiffré) : l'analyseur pose
`AV_CORPS_INDISPONIBLE`, enregistré avec l'e-mail pour la phase 2. Le numéro 17 est réservé à la
capture réelle anonymisée (tâche 21).

La fixture 16 est le **même message** que la 07, tel qu'Outlook sur le web l'exporte : elle vérifie que
les deux chemins donnent la même empreinte (un seul enregistrement).

La fixture 19 transfère un e-mail « comme pièce jointe » (`message/rfc822`, comme Outlook sur le web) :
le message transféré est décodé sur un niveau. Son texte apparaît dans `texte_inclus_debut` (ligne
présente seulement quand il y en a un) et ses pièces jointes sont nommées `message.eml/<nom>`, à
côté de la pièce `message.eml` elle-même.
