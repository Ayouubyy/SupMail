## Résultats de l'évaluation

30 e-mail(s) étiqueté(s). Temps d'un e-mail : analyse MIME, sécurité et agents (sans lecture du disque ni écriture en base).

| Mode | Bonnes catégories | Précision | Objectif | Rappel des événements | Temps moyen par e-mail | Temps max |
|---|---:|---:|---:|---:|---:|---:|
| Règles seules | 28 / 30 | 93,3 % | ≥ 65 % | 18 / 19 (94,7 %) | 0,2 ms | 0,4 ms |
| IA seule | IA indisponible | — | — | — | — | — |
| Combiné (règles + IA) | IA indisponible | — | ≥ 85 % | — | — | — |

### Précision par catégorie attendue

| Catégorie attendue | E-mails | Règles seules | IA seule | Combiné |
|---|---:|---:|---:|---:|
| COURS | 3 | 3 / 3 (100,0 %) | — | — |
| DEVOIR | 3 | 3 / 3 (100,0 %) | — | — |
| EXAMEN | 4 | 3 / 4 (75,0 %) | — | — |
| ADMINISTRATION | 4 | 4 / 4 (100,0 %) | — | — |
| CLUB | 3 | 2 / 3 (66,7 %) | — | — |
| ÉVÉNEMENT | 3 | 3 / 3 (100,0 %) | — | — |
| OPPORTUNITÉ | 3 | 3 / 3 (100,0 %) | — | — |
| PERSONNEL | 2 | 2 / 2 (100,0 %) | — | — |
| PUBLICITÉ | 2 | 2 / 2 (100,0 %) | — | — |
| SUSPECT | 2 | 2 / 2 (100,0 %) | — | — |
| INCONNU | 1 | 1 / 1 (100,0 %) | — | — |

### Matrice de confusion : règles seules

Lignes : catégorie attendue ; colonnes : catégorie obtenue.

| Attendue \ Obtenue | COURS | DEVOIR | EXAMEN | ADMINISTRATION | CLUB | ÉVÉNEMENT | OPPORTUNITÉ | PERSONNEL | PUBLICITÉ | SUSPECT | INCONNU |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| COURS | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| DEVOIR | 0 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| EXAMEN | 0 | 0 | 3 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| ADMINISTRATION | 0 | 0 | 0 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| CLUB | 0 | 0 | 0 | 0 | 2 | 0 | 0 | 0 | 0 | 1 | 0 |
| ÉVÉNEMENT | 0 | 0 | 0 | 0 | 0 | 3 | 0 | 0 | 0 | 0 | 0 |
| OPPORTUNITÉ | 0 | 0 | 0 | 0 | 0 | 0 | 3 | 0 | 0 | 0 | 0 |
| PERSONNEL | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 2 | 0 | 0 | 0 |
| PUBLICITÉ | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 2 | 0 | 0 |
| SUSPECT | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 2 | 0 |
| INCONNU | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 1 |

### E-mails mal classés : règles seules

- `09-examen-session-rattrapage.eml` : attendu EXAMEN, obtenu ADMINISTRATION
- `15-club-ieee-assemblee.eml` : attendu CLUB, obtenu SUSPECT
