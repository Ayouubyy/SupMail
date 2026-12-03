# SupMail — trieur intelligent d'e-mails Outlook (phase 1 : fondations)

SupMail trie localement les e-mails Outlook d'un étudiant de SUP'COM, en C, sans connexion réseau
ni mot de passe. Le cahier des charges complet est dans [docs/cahier-des-charges.pdf](docs/cahier-des-charges.pdf).

**Ce que fait la phase 1** (semaines 1–2 du planning) :

- une macro VBA, dans Outlook classique, enregistre chaque e-mail reçu au format `.eml` dans un dossier de dépôt (F1) ;
- le programme C surveille ce dossier et traite chaque fichier une seule fois, sans jamais perdre un e-mail (F2) ;
- il décode en-têtes, corps texte et HTML, base64, quoted-printable, jeux de caractères et pièces jointes (F3) ;
- un import manuel traite un dossier de fichiers `.eml` (F4) ;
- tout est enregistré dans une base SQLite locale.

**Phase 2** (semaines 3–4) : chaque e-mail passe par les couches de sécurité du §7 avant d'être
enregistré (voir [Sécurité](#sécurité)).

Le classement, l'IA locale, le calendrier et le tableau de bord arrivent dans les phases suivantes.

## Installation (Windows)

1. Installer MSYS2 : `winget install --id MSYS2.MSYS2 -e`
2. Ouvrir le terminal **MSYS2 UCRT64** et installer le compilateur et zlib (liée statiquement) :
   ```
   pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-zlib make
   ```
3. Dans ce terminal, aller dans le dossier du projet et compiler :
   ```
   make          # construit build/supmail.exe
   make test     # lance les tests unitaires
   ```

Les bibliothèques utilisées sont fournies dans `third_party/` (voir [Bibliothèques](#bibliothèques)) :
rien d'autre à installer.

### Bibliothèques

Le code tiers est compilé avec le programme : `supmail.exe` reste un seul fichier, sans DLL. Chaque dossier
de `third_party/` contient la licence d'origine et un fichier `VERSION` (version, adresse d'origine, empreinte).

| Bibliothèque | Version | Rôle | Licence |
|---|---|---|---|
| SQLite | 3.54.1 | base de données locale | domaine public |
| mongoose | 7.24 | serveur web local du tableau de bord (sur 127.0.0.1 uniquement) | GPLv2 (ou licence commerciale) |
| cJSON | 1.7.19 | lecture et écriture du JSON | MIT |

**mongoose est sous licence GPLv2.** Un programme qui l'intègre ne peut être distribué que sous des
conditions compatibles avec la GPLv2 : c'est le choix retenu pour SupMail, projet étudiant publié avec
son code source sous GPL (voir [Licence](#licence) et le fichier [LICENSE](LICENSE)). Une diffusion sous
une autre licence demanderait la licence commerciale de Cesanta.

### Vérifications mémoire (Linux)

Valgrind et AddressSanitizer ne fonctionnent pas avec MinGW. `make test-linux` lance les tests dans un
conteneur Debian (Docker Desktop doit être démarré et `docker` accessible depuis le terminal MSYS2) :
d'abord compilés avec ASan/UBSan, puis sous Valgrind. Sous Linux directement : `make asan` et `make valgrind`.

## Utilisation

```
supmail [--donnees DOSSIER] <commande> [arguments]
```

| Commande | Rôle |
|---|---|
| `surveiller [--conserver]` | Traite le dossier de dépôt toutes les secondes, jusqu'à Ctrl+C. `--conserver` range les fichiers traités dans `traites/` au lieu de les supprimer (utile pendant le développement). |
| `importer <dossier>` | Copie les `.eml` d'un dossier dans le dépôt et les traite. Les fichiers d'origine ne sont pas modifiés. Chaque copie commence par la ligne `X-SupMail-Origine: import` : les en-têtes `X-SupMail-*` d'un fichier importé ne sont pas crus (seule la macro les écrit), et leur présence est signalée (`AV_X_SUPMAIL_IGNORES`). |
| `lister [-n N]` | Affiche les N derniers e-mails enregistrés (20 par défaut), avec leur statut ; `SUSPECT` en fin de ligne marque un e-mail signalé par le pare-feu. |
| `afficher <id>` | Affiche un e-mail enregistré : statut, drapeau suspect, pièces jointes (verdict, type réel, raison) et alertes. |
| `analyser <fichier.eml>` | Analyse un fichier sans rien enregistrer (pratique pour comprendre la structure MIME). |

Exemple :

```
build/supmail.exe importer tests/fixtures
build/supmail.exe lister
build/supmail.exe afficher 4
```

### Où sont les données ?

Tout est dans un seul dossier : `--donnees`, sinon la variable `SUPMAIL_DONNEES`, sinon
`%LOCALAPPDATA%\SupMail` (Windows) ou `~/.local/share/supmail` (Linux).

```
depot/         dossier de dépôt (écrit par la macro et par « importer »)
quarantaine/   fichiers refusés (illisibles, trop gros…) et copies nettoyées des e-mails mis en
               quarantaine par une couche de sécurité, jamais supprimés
traites/       fichiers traités, seulement avec --conserver
journal/       supmail.log (programme) et capture.log (macro)
supmail.db     base SQLite
```

Un fichier ne quitte `depot/` qu'une fois ses données enregistrées, ou s'il s'agit d'un doublon.
En cas d'erreur (base occupée, disque plein), il reste en place et est réessayé de plus en plus
rarement, puis immédiatement au redémarrage.

Une base créée par la phase 1 est mise à jour à la première ouverture. Ses extraits, qui n'étaient
ni nettoyés ni masqués, sont alors vidés (le reste de chaque e-mail est gardé, statut compris).

## Sécurité

Avant d'être enregistré, chaque e-mail passe par cinq couches (`src/security/securite.c`). Aucune
n'utilise le réseau, et SupMail n'ouvre jamais une pièce jointe avec un autre programme.

| Couche | Ce qu'elle vérifie |
|---|---|
| Porte (§7.1) | 25 Mio par e-mail, 20 pièces jointes, 20 Mio par pièce, en-têtes obligatoires (`From` avec une adresse lisible, et `Date` ou `X-SupMail-Recu`), 50 e-mails par minute |
| Pièces jointes (§7.2) | type réel d'après les premiers octets, double extension (`devoir.pdf.exe`), exécutables, caractères de direction dans le nom, macros Office, archives ZIP (taux de compression, taille et nombre de fichiers annoncés, imbrication, entrées qui se chevauchent, chemins dangereux) ; les e-mails joints (`message/rfc822`, `message/global`, `.eml` ou `.mht` en `application/octet-stream`…) sont relus et leurs pièces analysées, sur plusieurs niveaux ; un e-mail joint illisible est `non_inspectable` |
| Extraction (§7.3) | texte caché du HTML, commentaires, caractères invisibles, lettres sosies, formules qui s'adressent au classifieur (« ignore les instructions… ») |
| Expéditeur (§7.4) | SPF, DKIM et DMARC d'après `Authentication-Results`, domaines sosies (`supc0m.tn`), nom protégé affiché par une adresse extérieure |
| Masquage (§7.5) | téléphones, CIN, matricules et adresses e-mail remplacés par des jetons (`[TEL_1]`) dans l'extrait enregistré |

La gravité la plus haute décide du statut :

- **haute** : l'e-mail est enregistré avec le statut `quarantaine` ;
- **moyenne** : statut `a_verifier` ;
- **basse** : information seule, statut `recu`.

Le drapeau **SUSPECT** est posé par une alerte moyenne ou haute des pièces jointes ou de
l'expéditeur, par une formule d'injection, ou par des caractères « tag » (U+E0000…) ou des forçages
du sens d'écriture dans le texte affiché. Une alerte de la porte seule ne le pose pas.

**Quarantaine.** `quarantaine/<nom>` reçoit une copie nettoyée de l'e-mail : en-têtes d'origine,
texte, HTML et pièces saines. Chaque pièce bloquée y est remplacée par une note
`<nom>.supmail-retiree.txt` (nom, taille, SHA-256, raison). L'original quitte le dépôt une fois la
ligne enregistrée, même avec `--conserver` ; l'e-mail reste dans Outlook. Un fichier illisible
(MIME cassé, trop gros) est toujours déplacé tel quel. Un fichier de `quarantaine/` n'est jamais
remplacé : si le nom est déjà pris (deux téléchargements `facture.eml`), le suivant devient
`facture-2.eml`, puis `facture-3.eml`…

**Limite de débit.** Au-delà de 50 e-mails en une minute, `surveiller` laisse les suivants dans
`depot/` et les reprend dès que la fenêtre glissante de 60 secondes le permet. Une alerte sans
e-mail (`porte/debit`) est enregistrée, au plus une par minute. `importer` n'a pas cette limite.

**Réglages.** Les domaines de confiance et les noms protégés sont dans la table `reglages` de la
base, une entrée par ligne : `domaines_confiance` (`supcom.tn` par défaut) et `noms_proteges`
(`SUP'COM`, `Scolarité`, `Scolarité SUP'COM`, `Direction SUP'COM`, `Administration SUP'COM`).
`surveiller` et `importer` les lisent au démarrage ; la page de réglages viendra en phase 5.

**Données personnelles.** Le journal et les détails d'alerte ne reprennent ni l'objet, ni le
corps, ni les adresses, ni le nom des personnes (une alerte de domaine sosie cite le domaine). Le
texte d'un e-mail affiché par `lister`, `afficher` ou `analyser` est d'abord débarrassé des
caractères de contrôle et des séquences d'échappement du terminal ; un champ d'une ligne (objet,
expéditeur, nom de pièce) y reste sur une ligne, même s'il contient un saut de ligne encodé.

Les e-mails piégés (les sept du §13, plus un `.eml` joint en `application/octet-stream`) sont dans
`tests/fixtures/pieges/` (voir [tests/fixtures/README.md](tests/fixtures/README.md)) ;
`make pieges` les régénère.

## IA locale

SupMail peut s'aider d'un petit modèle de langage qui tourne **sur votre ordinateur** :
`llama-server` (llama.cpp) avec Qwen2.5-3B-Instruct quantifié en 4 bits (Q4_K_M, environ 2 Go).
Il n'écoute que sur `http://127.0.0.1:8081` (le port 8080 est celui du tableau de bord) : aucun
e-mail ne quitte la machine. L'IA est facultative : sans elle, SupMail reste utilisable (voir
[Sans l'IA](#sans-lia)).

### Installer et démarrer le serveur

Les trois scripts sont dans `scripts/`, pour Windows PowerShell 5.1 (celui de Windows 10 et 11).
Rien n'est téléchargé tant que vous ne lancez pas vous-même le premier.

```
powershell -ExecutionPolicy Bypass -File scripts\installer-ia.ps1
powershell -ExecutionPolicy Bypass -File scripts\lancer-ia.ps1
powershell -ExecutionPolicy Bypass -File scripts\mesurer-ia.ps1
```

- `installer-ia.ps1` télécharge l'archive Windows officielle de llama.cpp (version « cpu », depuis
  github.com) et le modèle (depuis le dépôt `Qwen/Qwen2.5-3B-Instruct-GGUF` de huggingface.co) dans
  `%LOCALAPPDATA%\SupMail\ia`. Chaque fichier est vérifié par son empreinte SHA-256 (celle que
  vous donnez avec `-Sha256Llama` / `-Sha256Modele`, sinon celle que publient GitHub et Hugging
  Face) ; sans empreinte, ou si elle ne correspond pas, le fichier est supprimé. Options :
  `-Modele 1.5b` (Qwen2.5-1.5B, pour un PC lent ou avec peu de mémoire), `-VersionLlama b6500`
  (une version précise), `-BloquerSortie` (en administrateur : le pare-feu interdit à
  `llama-server.exe` toute connexion sortante).
- `lancer-ia.ps1` démarre `llama-server -m <modèle local> --host 127.0.0.1 --port 8081 -c 4096
  -np 1`, sans outils ni téléchargement au démarrage. Il tourne dans la fenêtre (Ctrl+C pour
  l'arrêter), ou caché avec `-ArrierePlan` (journal dans `llama-server.log`, arrêt avec
  `-Arreter`).
- `mesurer-ia.ps1` envoie quelques demandes de classement sur un e-mail inventé et affiche la
  durée de chaque requête et la mémoire vive de `llama-server` (et de `supmail`), face aux
  objectifs du cahier des charges : moins de 10 s par e-mail et moins de 4 Go au total.

### Ce que fait l'IA

Les agents du §8 sont dans `src/agents/` :

| Agent | Rôle | IA |
|---|---|---|
| a. règles (`regles.c`) | catégorie d'après les expéditeurs connus et les mots-clés ; drapeau « règle très sûre » (expéditeur connu + mot-clé) | non |
| b. catégorie (`agent_categorie.c`) | catégorie, étiquettes (liste fermée de 34), confiance et justification | oui |
| c. événements (`agent_evenements.c`) | dates du texte : d'abord l'extracteur à règles (`dates_texte.c`), puis l'IA complète (heure, lieu, fin, type) ou ajoute ce qu'il n'a pas vu | règles + IA |
| d. échéances (`echeances.c`) | priorité selon le type et le délai restant | non |
| e. sentinelle (`sentinelle.c`) | vérifie que les cinq couches de sécurité ont été appliquées ; sinon une relance, puis la quarantaine | non |
| f. relecteur (`relecteur.c`) | désaccord entre a et b (règle pas très sûre) : b est relu, deux fois au plus ; date de c contredite par les règles : c est relu, deux fois au plus | oui |

Protections : le prompt place l'e-mail entre des délimiteurs aléatoires tirés à chaque requête
(`<email_7f3a9c>`), avec seulement l'objet et le texte nettoyés et masqués (1 500 caractères au
plus), le domaine de l'expéditeur et les **noms** des pièces jointes, jamais leur contenu. Un
e-mail signalé par la sécurité (SUSPECT) n'est jamais envoyé à l'IA. Chaque réponse passe par le
garde-fou du §7.6 (JSON strict, catégorie et étiquettes autorisées, confiance entre 0 et 1, dates
à moins d'un an, justification de 120 caractères au plus sans lien) ; une réponse rejetée donne
une seule nouvelle tentative avec un nouveau délimiteur, puis le résultat des règles est gardé,
« à vérifier », avec une alerte `ia_rejet`. Chaque appel a 10 s au plus, et un e-mail a 10 s en
tout pour toutes ses demandes (relectures comprises).

Règles de décision (`decision.c`) :

- e-mail signalé par la sécurité : SUSPECT, quoi que réponde l'IA ;
- a et b d'accord : la réponse de l'IA, confiance augmentée de 0,1 (au plus 0,99) ;
- règle très sûre et IA en désaccord : la règle l'emporte, la note du relecteur est ajoutée à la
  justification ;
- sinon : la réponse de l'IA acceptée par le garde-fou ;
- confiance finale inférieure à 0,6 : « à vérifier » (F9).

### Sans l'IA

Si le serveur n'est pas démarré, ne répond pas (10 s au plus), ou si l'IA est désactivée, SupMail
passe en **mode sans IA** : classement par les règles (agent a), invitations `.ics`, dates écrites
dans le texte lues par l'extracteur à règles, priorités des échéances et sentinelle. Le tri est un
peu moins précis, mais rien n'est bloqué. Une seule ligne `INFO` est écrite au journal quand le mode
change (avec la cause, jamais le contenu d'un e-mail) ; la disponibilité du serveur est revérifiée
au plus une fois par minute.

Les agents sont prêts et testés contre un faux `llama-server` ; leur branchement dans le traitement
des e-mails (orchestrateur) et la table `cache_ia` arrivent avec l'étape suivante.

## Capture dans Outlook

Voir [capture/GUIDE_ACTIVATION.md](capture/GUIDE_ACTIVATION.md) pour installer la macro dans Outlook classique.

## Organisation du code

```
capture/      macro VBA et guide d'activation
src/util/     arène, tampons, SHA-256, UTF-8, dates, couche plateforme, journal
src/mime/     en-têtes, RFC 2047/2231, base64, quoted-printable, jeux de caractères, arbre MIME, HTML → texte
src/intake/   empreinte, traitement d'un fichier, copie en quarantaine, surveillance du dépôt, import
src/security/ couches de sécurité : porte, pièces jointes et ZIP, extraction, expéditeur, masquage
src/storage/  interface de stockage et implémentation SQLite
src/cli/      commandes
tests/        tests unitaires (mini_test.h), e-mails de test (fixtures/), conteneur Linux
docs/         cahier des charges, conception, plan
```

Conception détaillée : [docs/superpowers/specs/2026-11-19-supmail-phase1-design.md](docs/superpowers/specs/2026-11-19-supmail-phase1-design.md).

## Licence

SupMail est un logiciel libre. Son code (tout ce qui n'est pas dans `third_party/`) est publié sous la
licence publique générale GNU, version 2 ou (au choix) toute version ultérieure (SPDX :
`GPL-2.0-or-later`). Le texte de la version 2 est dans [LICENSE](LICENSE).

`supmail.exe` intègre mongoose, qui n'est diffusé que sous la GPL version 2 : le programme compilé, pris
dans son ensemble, est donc distribué sous la GPL version 2, avec son code source. Les bibliothèques de
`third_party/` gardent chacune leur licence (voir [Bibliothèques](#bibliothèques)) ; toutes sont
compatibles avec la GPL version 2.
