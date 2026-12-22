# Jeu d'évaluation synthétique

Ces 30 e-mails sont **fabriqués** pour mesurer SupMail (`supmail evaluer`, `supmail mesurer`).
Ce ne sont pas de vrais messages et ils ne contiennent aucune donnée réelle :

- les expéditeurs sont des services ou des rôles (« Scolarité », « Direction des études »,
  « Club Robotique »…), pas des personnes ; les adresses en `@supcom.tn` imitent celles d'une
  école, les autres sont inventées (`…exemple…@gmail.com`, domaines `*-exemple.tn`,
  `supc0m.tn` pour l'imitation) ; le destinataire est toujours `etudiants@supcom.tn` ;
- aucun nom de personne, aucun numéro, aucun lien réel ;
- chaque fichier porte l'en-tête `X-SupMail-Synthetique: oui (...)` et un Message-ID en
  `@synthetique.supmail.invalid`. SupMail lit les fichiers de ce dossier comme des copies
  importées, sans croire leurs en-têtes `X-SupMail-*` : cet en-tête sert à un lecteur, pas au tri.

Ce jeu ne remplace pas le jeu du §13 du cahier des charges (environ 50 vrais e-mails anonymisés
et 20 pièges) : il permet de lancer les mesures et de vérifier la commande. Ses chiffres sont
optimistes, puisque les e-mails ont été écrits en connaissant les règles.

## Contenu

| Catégorie | Fichiers | Remarques |
|---|---|---|
| COURS | 01 à 03 | support de cours, changement de salle, séance de rattrapage |
| DEVOIR | 04 à 06 | compte rendu de TP, mini-projet, rappel de Moodle |
| EXAMEN | 07 à 10 | DS, calendrier HTML, rattrapage annoncé par la scolarité, invitation .ics |
| ADMINISTRATION | 11 à 14 | attestations, réinscription, emploi du temps, frais et bourses |
| CLUB | 15 à 17 | IEEE et Enactus depuis Gmail, Club Robotique depuis supcom.tn |
| ÉVÉNEMENT | 18 à 20 | forum entreprises, conférence, remise des diplômes |
| OPPORTUNITÉ | 21 à 23 | stages d'été, sujets de PFE d'une entreprise, échange Erasmus+ |
| PERSONNEL | 24, 25 | Gmail et Yahoo |
| PUBLICITÉ | 26, 27 | offre d'opérateur, formation (avec `List-Unsubscribe`) |
| SUSPECT | 28, 29 | domaine sosie (`supc0m.tn`), « Scolarité SUP'COM » depuis Gmail |
| INCONNU | 30 | accusé de réception d'une plateforme |

Cas ambigus voulus :

- `09` : un examen de rattrapage annoncé par la scolarité (l'expéditeur fait penser à
  ADMINISTRATION) ;
- `13` : l'emploi du temps, envoyé par la direction des études (ADMINISTRATION, pas COURS) ;
- `15` : un vrai club écrit depuis Gmail avec « SUP'COM » dans le nom affiché : la sécurité y
  voit un faux nom (gravité moyenne, décision R4) et classe l'e-mail SUSPECT ; l'étiquette dit
  CLUB, ce qui mesure ce faux positif ;
- `22` et `27` : une entreprise qui propose des PFE (OPPORTUNITÉ) face à une formation payante
  (PUBLICITÉ) ;
- `08` (texte et HTML, deux dates), `10` (la même date dans le texte et dans le .ics : un seul
  événement attendu) et des dates écrites de plusieurs façons (« mardi 15 décembre (10h30 à
  12h) », « le dimanche 20 décembre 2026 à 23h59 »…).

## etiquettes.csv

Une ligne par e-mail, en UTF-8, séparateur `;`, avec une ligne d'en-tête :

```
fichier;categorie;evenements_attendus
07-examen-ds-signal.eml;EXAMEN;2026-12-03 09:00
08-examen-calendrier-session.eml;EXAMEN;2027-01-04 08:30|2027-01-06 08:30
11-admin-attestations.eml;ADMINISTRATION;
```

- `fichier` : un nom seul, qui finit par `.eml` (pas de dossier ni de `..`) ;
- `categorie` : COURS, DEVOIR, EXAMEN, ADMINISTRATION, CLUB, EVENEMENT, OPPORTUNITE, PERSONNEL,
  PUBLICITE, SUSPECT ou INCONNU ;
- `evenements_attendus` : vide, ou des dates séparées par `|`, à l'heure de Tunis :
  `AAAA-MM-JJ HH:MM` (un événement doit commencer à cette minute) ou `AAAA-MM-JJ` (un événement
  doit commencer ce jour-là). Les e-mails sans date utile restent sans événement attendu : le
  rappel ne compte que les dates attendues retrouvées.

## Lancer les mesures

```
supmail evaluer --sans-ia tests/evaluation
supmail evaluer tests/evaluation --rapport resultats.md
supmail mesurer tests/evaluation
```

Sans `--sans-ia`, llama-server doit tourner (`scripts\lancer-ia.ps1`) ; sinon les modes avec IA
affichent « IA indisponible » et seules les règles sont mesurées. Rien n'est enregistré dans la
base : elle ne sert qu'à lire les réglages (règles actives, sécurité, adresse de l'IA).

Pour ajouter un e-mail, copiez-le dans ce dossier, anonymisez-le (aucun nom, aucune adresse
personnelle, aucun numéro) et ajoutez sa ligne à `etiquettes.csv`.

Un fichier exporté par la macro d'Outlook (`SupMail_ExporterSelection`) est lu lui aussi comme
une copie importée : ses en-têtes `X-SupMail-Entetes` et `X-SupMail-Recu` sont ignorés. Les dates
des événements partent alors de l'en-tête `Date`, et un e-mail dont la macro a reconstruit les
en-têtes sans adresse SMTP d'expéditeur (`X-SupMail-Expediteur: sans-adresse-smtp`, un expéditeur
interne d'Exchange) ou sans `Date` est mis en quarantaine (en-têtes manquants) : il garde l'avis
des règles et ne part pas à l'IA, alors que `surveiller` le laisserait passer. Écartez ces
e-mails du jeu, ou comptez-les à part.
