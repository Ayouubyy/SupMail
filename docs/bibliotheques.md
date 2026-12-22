# Bibliothèques externes de SupMail (à faire valider par l'encadrant)

Le cahier des charges (§12) liste les bibliothèques permises « à valider avec l'encadrant », et le
§14.3 prévoit un repli si l'une d'elles est refusée. Ce document présente la liste réellement
utilisée par le code, pour cette validation. Rien n'a encore été validé : la décision est à noter
en bas de page.

État du dépôt au moment de la rédaction : branche `p6-docs`, `make` et `make test` (727 tests,
0 échec) sous MSYS2 UCRT64, GCC 16.2.0.

## 1. Bibliothèques intégrées au programme

`supmail.exe` est un seul fichier, sans DLL : le code de `third_party/` est compilé avec le
programme (avertissements coupés, comme pour du code qui n'est pas le nôtre), et zlib est liée
statiquement. Chaque dossier de `third_party/` contient la licence d'origine et un fichier
`VERSION` (version, adresse d'origine, empreinte des fichiers).

| Bibliothèque | Version | Licence | Où | Pourquoi |
|---|---|---|---|---|
| SQLite | 3.54.1 (amalgamation `sqlite-amalgamation-3540100.zip`) | domaine public | `third_party/sqlite/`, utilisé seulement par `src/storage/stockage_sqlite.c` | base locale `supmail.db` (§9) : e-mails, pièces jointes, alertes, classements, événements, règles, corrections, cache de l'IA, réglages ; transactions, donc pas d'e-mail perdu à moitié enregistré (§11 fiabilité) |
| mongoose | 7.24 (étiquette `7.24`, commit `91b87a6b`) | **GPLv2 ou licence commerciale** (Cesanta) ; SupMail l'utilise sous GPLv2 | `third_party/mongoose/`, utilisé par `src/web/serveur.c` et `src/ai_client/client_ia.c` | (1) serveur du tableau de bord sur 127.0.0.1 (§10) ; (2) client HTTP vers `llama-server` sur 127.0.0.1, à la place de libcurl (voir §3) |
| cJSON | 1.7.19 (étiquette `v1.7.19`, commit `c859b25d`) | MIT | `third_party/cjson/`, utilisé par le garde-fou (`src/agents/garde_fou.c`), le client d'IA, l'API web, le stockage (étiquettes) et la CLI | lire la réponse JSON de l'IA avant les contrôles du §7.6 ; écrire le JSON de l'API avec un échappement sûr ; lire le corps des requêtes du tableau de bord |
| zlib | 1.4 (paquet MSYS2 `mingw-w64-ucrt-x86_64-zlib` 1.4-2 sur la machine de développement) ; sous Linux, le paquet `zlib1g-dev` de Debian 12 (conteneur de `make test-linux`) | licence zlib | paquet système, pas dans `third_party/` ; utilisé seulement par `src/security/zip.c` | décompression **bornée** des membres d'archive (§7.2) : un aperçu de 4 Kio par membre pour ses magic bytes, et les archives imbriquées en entier sous un plafond ; la décompression s'arrête dès que la taille réelle dépasse la taille annoncée |

Bibliothèques système de Windows liées par le `Makefile` (fournies avec Windows, pas des
dépendances à valider) : `bcrypt` (nombres aléatoires du système, par exemple pour les délimiteurs des
prompts), `ws2_32` et `iphlpapi` (sockets, pour mongoose).

## 2. Programme externe : llama.cpp (`llama-server`)

| | |
|---|---|
| Rôle | exécuter le modèle d'IA local (§8) ; SupMail lui parle en HTTP sur `127.0.0.1:8081` |
| Intégration | **aucune** : ni compilé ni lié avec SupMail. C'est un programme à part, que l'étudiant installe et lance avec `scripts/installer-ia.ps1` et `scripts/lancer-ia.ps1` |
| Version | non figée : la dernière version publiée au moment de l'installation, ou celle donnée par `-VersionLlama bNNNN` ; archive Windows officielle « cpu » de `github.com/ggml-org/llama.cpp`, vérifiée par SHA-256 |
| Licence | MIT |
| Modèle | Qwen2.5-3B-Instruct, GGUF Q4_K_M (environ 2 Go) ; Qwen2.5-1.5B-Instruct avec `-Modele 1.5b`. Licence du modèle à vérifier sur sa page Hugging Face au moment du téléchargement (le 1.5B et le 3B n'ont pas la même licence). |
| Sans lui | mode sans IA (règles, `.ics`, dates à règles, priorités, sentinelle) : SupMail reste utilisable |

Rien n'est téléchargé tant que l'étudiant ne lance pas lui-même `installer-ia.ps1`, et SupMail ne
démarre jamais `llama-server`.

## 3. Écarts avec la liste du §12

- **libcurl n'est pas utilisée.** Le §12 la prévoit pour les requêtes vers `llama-server`. Sous
  Windows, libcurl apporte une dizaine de DLL (TLS compris) pour une connexion qui ne sort jamais
  de 127.0.0.1 ; mongoose, déjà nécessaire pour le tableau de bord, a un client HTTP, et les tests
  font tourner un faux `llama-server` dans la même boucle (`tests/faux_llama.c`). Le client refuse
  toute adresse qui n'est pas une adresse de bouclage (`test_client_ia_url`). Cet écart est à
  valider avec le reste.
- **ncurses / PDCurses n'est pas utilisée.** Le §10 la cite comme repli du tableau de bord ; elle
  n'est pas dans le tableau du §12. Elle ne servirait que si mongoose était refusée (voir §5).

## 4. Licence du projet

mongoose n'est diffusée que sous GPL version 2 (ou sous licence commerciale payante). Un programme
qui l'intègre ne peut être distribué que sous des conditions compatibles avec la GPLv2. Décision
R10 du projet : le code de SupMail (tout ce qui n'est pas dans `third_party/`) est publié sous
**GPL-2.0-or-later**, avec le texte de la GPLv2 dans `LICENSE` ; le programme compilé, pris dans
son ensemble, est distribué sous GPLv2 avec son code source. SQLite (domaine public), cJSON (MIT)
et zlib (licence zlib) sont compatibles avec la GPLv2. Passer en GPL-2.0-only ne demande que de
modifier une phrase du README.

Conséquence à signaler à l'encadrant : le dépôt est public et sous GPL ; une diffusion fermée de
SupMail demanderait la licence commerciale de mongoose ou le repli ci-dessous.

## 5. Replis si une bibliothèque est refusée (§14.3)

| Refusée | Ce qui est perdu | Repli | Coût estimé |
|---|---|---|---|
| SQLite | la base `supmail.db` | fichiers binaires de structures derrière la même interface `src/storage/stockage.h` (aucun autre module n'inclut `sqlite3.h`) : réécrire `stockage_sqlite.c` (2 447 lignes aujourd'hui), avec écriture dans un fichier temporaire puis renommage pour ne rien perdre en cas d'arrêt | le plus lourd : index, transactions et requêtes (À faire, calendrier, corrections) à refaire à la main |
| mongoose | le tableau de bord web **et** le client HTTP de l'IA | tableau de bord : interface en terminal ncurses (PDCurses sous Windows, à faire valider aussi) sur `stockage.h` ; en attendant, la CLI (`lister`, `afficher`, `resume`, `exporter-ics`) reste disponible, mais elle ne permet pas de corriger une catégorie. Client de l'IA : libcurl (prévue au §12) ou un petit client HTTP/1.1 écrit à la main sur une socket vers 127.0.0.1 | moyen à lourd : `src/web/` (2 721 lignes, en-têtes compris) et la page `src/web/static/` ne servent plus ; le client (`client_ia.c`, 674 lignes) est à adapter |
| cJSON | lecture et écriture du JSON | analyseur JSON écrit à la main, limité à ce que le garde-fou accepte (objet, tableaux, chaînes, nombres, booléens, profondeur bornée), passé dans le banc de mutations de `tests/test_robustesse.c` ; écriture du JSON de l'API à la main avec échappement | moyen : le garde-fou (`garde_fou.c`, 783 lignes) et `api.c` changent |
| zlib | la décompression bornée | écrire un inflate borné (RFC 1951) dans `src/security/`, ou se limiter au répertoire central : noms, tailles annoncées, taux, nombre de fichiers, chevauchements et chemins restent contrôlés sans décompresser, mais plus le contenu des membres (programme caché sous un nom de document, archive imbriquée) ; une archive imbriquée compressée deviendrait non inspectable | faible à moyen ; sans inflate, protection plus faible contre les archives imbriquées |
| llama.cpp | l'IA locale (§8) | mode sans IA, déjà en place (`--sans-ia`, réglage `ia_active`) ; F7 et F11 par l'IA sont perdus, la précision visée (85 %) a peu de chances d'être atteinte avec les seules règles | aucun code à écrire |

## 6. Décision de l'encadrant

À remplir par l'étudiant après l'entretien.

| Bibliothèque | Acceptée / refusée | Remarque |
|---|---|---|
| SQLite | | |
| mongoose (serveur web et client HTTP) | | |
| cJSON | | |
| zlib | | |
| llama.cpp (`llama-server`, programme externe) | | |
| Écart : libcurl remplacée par mongoose | | |
| Licence du projet GPL-2.0-or-later | | |

Date de l'entretien : ____ — Encadrant : ____
