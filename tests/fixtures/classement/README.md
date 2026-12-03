# E-mails de test du classement (agent a)

Un e-mail réaliste par catégorie, plus un e-mail qu'aucune règle ne reconnaît. `tests/test_regles.c`
les classe avec les règles par défaut (`regles_par_defaut`) et vérifie la catégorie, la confiance,
une étiquette et un morceau de la justification. Ils sont dans un sous-dossier pour rester hors du
corpus de `test_fixtures.c` (pas de fichier `.attendu`). Toutes les personnes, adresses et
entreprises sont fictives. Fins de ligne CRLF (`.gitattributes` : `-text`).

| Fichier | Catégorie attendue | Ce qui la donne |
|---|---|---|
| `cours.eml` | COURS | « support », « chapitre », « TD », domaine supcom.tn ; pièce PDF |
| `devoir.eml` | DEVOIR | « TP », « compte rendu », « à rendre », « date limite » ; quoted-printable |
| `examen.eml` | EXAMEN | « convocation », « session principale », « calendrier des examens » ; texte + HTML |
| `administration.eml` | ADMINISTRATION | règle d'expéditeur scolarite@supcom.tn + « attestation », « réinscription » |
| `club.eml` | CLUB | règle « GDG » dans le nom affiché (adresse gmail.com), « assemblée générale » |
| `evenement.eml` | ÉVÉNEMENT | « invitation », « conférence », pièce `invitation.ics` (format de la macro) |
| `opportunite.eml` | OPPORTUNITÉ | « offre », « stage », « PFE », « candidature » |
| `personnel.eml` | PERSONNEL | adresse gmail.com et aucun autre indice |
| `publicite.eml` | PUBLICITÉ | « soldes », « % », « newsletter », en-tête `List-Unsubscribe` |
| `inconnu.eml` | INCONNU | aucun indice (confiance 0,3) |
