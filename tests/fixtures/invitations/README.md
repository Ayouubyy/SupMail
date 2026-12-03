# Invitations de test (agenda, de bout en bout)

Une convocation à un examen et sa vie : report, annulations, plus une échéance d'une journée.
`tests/test_bout_en_bout.c` les fait passer, dans cet ordre, par l'intake, l'orchestrateur et la
base, puis lit le tableau de bord par l'API. Toutes les personnes, adresses et organisations sont
fictives. Fins de ligne CRLF (`.gitattributes` : `-text`). Hors du corpus de `test_fixtures.c`
(sous-dossier, pas de fichier `.attendu`).

Les quatre messages de l'examen portent le même UID (celui d'Outlook, 112 caractères, plié sur
deux lignes).

| Fichier | Forme | Attendu |
|---|---|---|
| `01-examen-convocation.eml` | Outlook : `multipart/alternative`, texte en ISO-8859-1 quoted-printable, `text/calendar; method=REQUEST` en base64, VTIMEZONE « W. Central Africa Standard Time », VALARM, lignes pliées, SEQUENCE 0 | EXAMEN, traité ; un examen le 15 décembre 2026 de 9 h à 11 h (heure de Tunis), salle B12 |
| `02-examen-report.eml` | même expéditeur, `text/calendar` en 8 bits, SEQUENCE 1 | EXAMEN ; l'événement de 01 est annulé, le nouveau a lieu le 16 décembre, amphithéâtre A |
| `03-examen-annulation.eml` | même expéditeur, `METHOD:CANCEL`, `STATUS:CANCELLED`, SEQUENCE 2, TZID sans VTIMEZONE | EXAMEN, aucun événement ; l'examen du 16 est annulé |
| `04-annulation-autre-expediteur.eml` | annulation du même UID envoyée d'une adresse gmail.com (ORGANIZER recopié), pièce `annulation.ics` | rien n'est annulé : seul l'expéditeur d'origine peut annuler |
| `05-tp-journee.eml` | pièce `tp-reseaux.ics` en base64, `METHOD:PUBLISH`, `DTSTART;VALUE=DATE` | DEVOIR, traité ; une échéance « journée » le 18 décembre (de minuit à minuit, heure de Tunis) |
| `06-annulation-usurpee.eml` | annulation au nom du bon expéditeur, envoyée d'un serveur quelconque, avec une pièce `planning.pdf.exe` | quarantaine (double extension), SUSPECT, rien n'est annulé |

Témoins (`test_bout_en_bout_annulations_temoins`) : 04 avec le bon expéditeur, et 06 sans sa pièce
exécutable, annulent bien l'examen. C'est donc l'expéditeur, puis le statut SUSPECT, qui arrêtent
les vrais 04 et 06.
