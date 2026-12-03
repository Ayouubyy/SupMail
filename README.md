# SupMail — trieur intelligent d'e-mails Outlook (phase 1 : fondations)

SupMail trie localement les e-mails Outlook d'un étudiant de SUP'COM, en C, sans connexion réseau
ni mot de passe. Le cahier des charges complet est dans [docs/cahier-des-charges.pdf](docs/cahier-des-charges.pdf).

**Ce que fait la phase 1** (semaines 1–2 du planning) :

- une macro VBA, dans Outlook classique, enregistre chaque e-mail reçu au format `.eml` dans un dossier de dépôt (F1) ;
- le programme C surveille ce dossier et traite chaque fichier une seule fois, sans jamais perdre un e-mail (F2) ;
- il décode en-têtes, corps texte et HTML, base64, quoted-printable, jeux de caractères et pièces jointes (F3) ;
- un import manuel traite un dossier de fichiers `.eml` (F4) ;
- tout est enregistré dans une base SQLite locale.

Les couches de sécurité, le classement, l'IA locale, le calendrier et le tableau de bord arrivent dans les phases suivantes.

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
| `lister [-n N]` | Affiche les N derniers e-mails enregistrés (20 par défaut). |
| `afficher <id>` | Affiche un e-mail enregistré, ses pièces jointes et ses alertes. |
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
quarantaine/   fichiers refusés (illisibles, trop gros…), jamais supprimés
traites/       fichiers traités, seulement avec --conserver
journal/       supmail.log (programme) et capture.log (macro)
supmail.db     base SQLite
```

Un fichier ne quitte `depot/` qu'une fois ses données enregistrées, ou s'il s'agit d'un doublon.
En cas d'erreur (base occupée, disque plein), il reste en place et est réessayé de plus en plus
rarement, puis immédiatement au redémarrage.

## Capture dans Outlook

Voir [capture/GUIDE_ACTIVATION.md](capture/GUIDE_ACTIVATION.md) pour installer la macro dans Outlook classique.

## Organisation du code

```
capture/      macro VBA et guide d'activation
src/util/     arène, tampons, SHA-256, UTF-8, dates, couche plateforme, journal
src/mime/     en-têtes, RFC 2047/2231, base64, quoted-printable, jeux de caractères, arbre MIME, HTML → texte
src/intake/   empreinte, traitement d'un fichier, surveillance du dépôt, import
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
