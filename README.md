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

## Tableau de bord

Le tableau de bord est une page web locale, servie par SupMail lui-même sur `http://127.0.0.1:8080`
(jamais sur le réseau). Tout tient sur un écran, en quatre blocs :

| Bloc | Contenu |
|---|---|
| **Nouveautés** | nombre d'e-mails reçus par catégorie depuis la dernière visite (tous, à la première). La visite n'est enregistrée qu'une fois les compteurs affichés à l'écran ; ils restent valables tant que la page est ouverte. |
| **À faire (7 jours)** | examens et devoirs des sept prochains jours, priorité haute d'abord : jour et heure (heure de Tunis), lieu, priorité. Le titre ouvre l'e-mail d'origine. **Supprimer** retire un événement mal détecté, en deux temps (Supprimer, puis Confirmer la suppression). |
| **À vérifier** | e-mails au statut « à vérifier » (classement peu sûr, ou alerte de sécurité moyenne) : expéditeur, objet, catégorie, étiquettes, confiance, justification. **Confirmer** garde la catégorie ; la liste des catégories corrige en deux clics (ouvrir, choisir), sans autre confirmation ; **Ignorer** range l'e-mail sans changer sa catégorie. Chaque changement de catégorie est noté dans le journal des corrections. |
| **Quarantaine** | e-mails bloqués par les couches de sécurité, avec la raison de chaque alerte en français (« Bombe de décompression : archive ZIP 1 200 pour 1 », « Domaine sosie supc0m.tn »). Aucun bouton ne les libère ; l'original reste dans Outlook. |

Un clic sur l'objet d'un e-mail ouvre son détail : extrait nettoyé et masqué, pièces jointes et leur
verdict, alertes, événements détectés, avec les mêmes actions. **Tous les e-mails** liste l'ensemble,
50 par page, filtrable par statut et par catégorie ; chaque ligne montre l'expéditeur, l'objet, la
catégorie, le statut, les étiquettes, la confiance et la justification.

La page s'actualise toutes les 30 secondes, sauf pendant qu'une liste de catégories est ouverte. Si
SupMail est arrêté, un bandeau le dit et propose de réessayer ; si SupMail a été relancé depuis
l'ouverture de la page, il faut la recharger. Tout se fait au clavier : une catégorie choisie avec les
flèches n'est envoyée qu'avec Entrée (Échap annule), et le focus ne quitte jamais le bloc où l'on
agit : il passe à la ligne qui prend la place de l'e-mail traité. Le thème clair ou sombre suit celui du système.

**Sécurité de la page.** Le HTML d'un e-mail n'est jamais affiché, seulement son extrait nettoyé et
masqué. Toute donnée venue d'un e-mail est insérée comme du texte, jamais interprétée ; les caractères
de contrôle et ceux qui retournent le sens d'écriture apparaissent sous la forme `[U+202E]`. La page ne
charge rien d'extérieur et n'a ni script ni style en ligne (politique CSP `default-src 'self'`) ;
chacune de ses requêtes porte le jeton tiré au démarrage du serveur.

**Fichiers.** `index.html`, `app.js` et `style.css` sont dans `src/web/static/`. `make` les intègre au
programme (`outils/embarquer.c` les écrit en chaînes C dans `build/gen/`) : `supmail.exe` reste un seul
fichier. `make test` vérifie que le contenu servi est identique, octet pour octet, à ces fichiers et
qu'il respecte les règles ci-dessus ; `make test-ui` (facultatif, demande Node.js) fait tourner `app.js`
dans un faux navigateur, face à une fausse API.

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
