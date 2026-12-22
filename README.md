# SupMail — trieur intelligent d'e-mails Outlook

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

**Phase 3** (version minimale) : chaque e-mail reçoit une catégorie (règles et mots-clés, sans IA
pour l'instant), ses invitations `.ics` deviennent des événements avec une priorité, et un tableau
de bord local, sur `http://127.0.0.1:8080`, montre et laisse corriger le tout (voir
[Tableau de bord](#tableau-de-bord)).

**Phase 4** : une IA locale facultative (llama.cpp) propose catégorie, étiquettes et dates ; sans
elle, SupMail reste utilisable (voir [IA locale](#ia-locale)). **Phase 5** : calendrier, export
`.ics`, règles apprises, résumé du jour et page de réglages. **Phase 6** : les 23 e-mails piégés du
§13, l'évaluation de la précision et les mesures, le brouillon du rapport (voir
[Résultats](#résultats)).

## Installation (Windows)

1. Installer MSYS2 : `winget install --id MSYS2.MSYS2 -e`
2. Ouvrir le terminal **MSYS2 UCRT64** (pas « MSYS2 MSYS ») et installer le compilateur, `make` et
   zlib (liée statiquement) :
   ```
   pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-zlib make
   ```
3. Dans ce terminal, récupérer le code (`git clone <adresse du dépôt>`, avec `pacman -S git` si
   git manque, ou une archive décompressée), aller dans le dossier du projet et compiler :
   ```
   make          # construit build/supmail.exe (environ 1 min 30 s la première fois : SQLite)
   make test     # lance les tests ; dernière ligne attendue : « 727 tests, 0 échecs »
   ```
4. Essayer sans Outlook : importer les e-mails de test et ouvrir le tableau de bord.
   ```
   build/supmail.exe importer tests/fixtures
   build/supmail.exe surveiller      # puis ouvrir http://127.0.0.1:8080/ ; Ctrl+C pour arrêter
   ```
   Ces commandes écrivent dans le vrai dossier de données (`%LOCALAPPDATA%\SupMail`) ; ajouter
   `--donnees build/essai` juste après `build/supmail.exe` pour essayer ailleurs.
5. Facultatif :
   - capture automatique dans Outlook classique : [capture/GUIDE_ACTIVATION.md](capture/GUIDE_ACTIVATION.md) ;
   - IA locale : [Installer et démarrer le serveur](#installer-et-démarrer-le-serveur) ;
   - `make test-ui` : tests de la page, avec Node.js (`winget install OpenJS.NodeJS.LTS`) ;
   - `make test-linux` : vérifications mémoire, avec Docker Desktop (voir plus bas).

Les bibliothèques utilisées sont fournies dans `third_party/`, sauf zlib qui vient du paquet MSYS2
de l'étape 2 (voir [Bibliothèques](#bibliothèques)) : rien d'autre à installer. Ces étapes ont été
refaites sur un clone neuf le 22/12/2026 (GCC 16.2.0, zlib 1.4) : `make` puis `make test`, 727
tests, 0 échec.

### Bibliothèques

Le code tiers est compilé avec le programme : `supmail.exe` reste un seul fichier, sans DLL. Chaque dossier
de `third_party/` contient la licence d'origine et un fichier `VERSION` (version, adresse d'origine, empreinte).

| Bibliothèque | Version | Rôle | Licence |
|---|---|---|---|
| SQLite | 3.54.1 | base de données locale | domaine public |
| mongoose | 7.24 | serveur web local du tableau de bord (sur 127.0.0.1 uniquement) | GPLv2 (ou licence commerciale) |
| cJSON | 1.7.19 | lecture et écriture du JSON | MIT |
| zlib | 1.4 (paquet MSYS2) | décompression bornée des archives (§7.2), liée statiquement | licence zlib |

La liste à faire valider par l'encadrant (§12), avec llama.cpp, l'écart libcurl → mongoose et le repli
du §14.3 pour chaque bibliothèque, est dans [docs/bibliotheques.md](docs/bibliotheques.md).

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
| `surveiller [--conserver] [--port N] [--sans-web] [--sans-ia]` | Traite le dossier de dépôt toutes les secondes et sert le tableau de bord sur `http://127.0.0.1:N` (8080 par défaut) dans la même boucle, jusqu'à Ctrl+C. `--sans-web` : sans tableau de bord. `--sans-ia` : sans l'IA locale (voir [Sans l'IA](#sans-lia)). `--conserver` range les fichiers traités dans `traites/` au lieu de les supprimer (utile pendant le développement). |
| `tableau [--port N]` | Sert le tableau de bord seul, sans traiter le dépôt, jusqu'à Ctrl+C. Il peut tourner à côté d'un `surveiller --sans-web`. |
| `importer [--sans-ia] <dossier>` | Copie les `.eml` d'un dossier dans le dépôt et les traite (`--sans-ia` : sans l'IA locale). Les fichiers d'origine ne sont pas modifiés. Chaque copie commence par la ligne `X-SupMail-Origine: import` : les en-têtes `X-SupMail-*` d'un fichier importé ne sont pas crus (seule la macro les écrit), et leur présence est signalée (`AV_X_SUPMAIL_IGNORES`). |
| `lister [-n N]` | Affiche les N derniers e-mails enregistrés (20 par défaut) : statut, pièces jointes, `SUSPECT` pour un e-mail signalé par le pare-feu, catégorie et confiance (ou « non classé »), nombre d'événements, `ignoré` ; la justification du classement suit sur une ligne en retrait. |
| `afficher <id>` | Affiche un e-mail enregistré : statut, drapeau suspect, catégorie (confiance, source : `regle`, `ia` ou `utilisateur`), étiquettes, justification, événements (date, type, priorité, lieu, annulé ou retenu), pièces jointes (verdict, type réel, raison) et alertes. |
| `analyser <fichier.eml>` | Analyse un fichier sans rien enregistrer (pratique pour comprendre la structure MIME). |
| `exporter-ics <fichier>` | Écrit les événements actifs (ni annulés ni retenus) dans un calendrier `.ics` (RFC 5545) à importer dans Google Agenda, Outlook ou le calendrier du téléphone : heures en UTC, journées entières en dates, rappel la veille pour les examens et les devoirs. |
| `resume [--jour AAAA-MM-JJ]` | Résumé du jour (aujourd'hui par défaut, heure de Tunis) : e-mails reçus ce jour-là par catégorie, puis examens et devoirs des 7 jours qui commencent ce jour-là, priorité haute d'abord. C'est le même résumé que la carte « Résumé du jour » du tableau de bord. |
| `reclasser` | Classe avec les règles actives les e-mails enregistrés sans classement (avant la phase 3) : objet, expéditeur et extrait enregistrés (le corps n'est plus là). Un e-mail suspect ou peu sûr (confiance sous 0,6) passe « à vérifier ». Une seconde exécution ne trouve plus rien à faire. |
| `evaluer [--sans-ia] [--rapport <fichier.md>] <dossier>` | Mesure la précision du tri sur un jeu étiqueté (fichiers `.eml` et `etiquettes.csv`) : règles seules, IA seule et combiné, précision par catégorie, matrice de confusion, rappel des événements, temps par e-mail. `--rapport` écrit le tableau en Markdown. Rien n'est enregistré. Voir [Évaluation et mesures](#évaluation-et-mesures). |
| `mesurer [--sans-ia] <dossier>` | Temps moyen et maximal par e-mail, règles seules et avec l'IA, et pic de mémoire de `supmail`, sur les `.eml` d'un dossier. Rien n'est enregistré. |

**Port.** De 1024 à 65535 ; `--port 0` laisse le système choisir un port libre (l'adresse est
affichée). Les ports privilégiés, dont 80, sont refusés (code 2). Un port déjà pris (un autre
`supmail` ?) donne un message en français et le code 1 : choisir un autre port, ou
`surveiller --sans-web`. Ctrl+C ferme le serveur, la base et le verrou avant de quitter.

Exemple :

```
build/supmail.exe importer tests/fixtures
build/supmail.exe lister
build/supmail.exe afficher 4
build/supmail.exe resume --jour 2026-12-03
build/supmail.exe exporter-ics agenda.ics
build/supmail.exe surveiller            # puis ouvrir http://127.0.0.1:8080/
```

### Où sont les données ?

Tout est dans un seul dossier : `--donnees`, sinon la variable `SUPMAIL_DONNEES`, sinon
`%LOCALAPPDATA%\SupMail` (Windows) ou `~/.local/share/supmail` (Linux).

```
depot/         dossier de dépôt (écrit par la macro et par « importer ») ; voir le réglage
               dossier_depot
quarantaine/   fichiers refusés (illisibles, trop gros…) et copies nettoyées des e-mails mis en
               quarantaine par une couche de sécurité, jamais supprimés
traites/       fichiers traités, seulement avec --conserver
journal/       supmail.log (programme) et capture.log (macro)
tmp/           copies de travail de la macro pendant une capture (jamais lu par supmail)
supmail.db     base SQLite
```

Un fichier ne quitte `depot/` qu'une fois ses données enregistrées, ou s'il s'agit d'un doublon.
En cas d'erreur (base occupée, disque plein), il reste en place et est réessayé de plus en plus
rarement, puis immédiatement au redémarrage.

Une base créée par la phase 1 est mise à jour à la première ouverture. Ses extraits, qui n'étaient
ni nettoyés ni masqués, sont alors vidés (le reste de chaque e-mail est gardé, statut compris).
Les e-mails enregistrés avant la phase 3 restent « non classés » : ils n'ont ni catégorie ni
événement ; `supmail reclasser` les classe ensuite avec les règles (sans événement : les pièces
`.ics` ne sont plus là).

## Tableau de bord

Le tableau de bord est une page web locale, servie par SupMail lui-même sur `http://127.0.0.1:8080`
(jamais sur le réseau). Elle a quatre onglets : **Tableau de bord**, **Tous les e-mails**,
**Calendrier** et **Réglages**. Le premier tient sur un écran :

| Bloc | Contenu |
|---|---|
| **Règles proposées** | quand vous avez corrigé plusieurs fois les e-mails d'un même expéditeur vers la même catégorie, un bandeau propose « Règle proposée : expéditeur → catégorie ». **Activer** crée la règle, **Refuser** l'écarte. Le bandeau n'apparaît que s'il y a une proposition. |
| **Nouveautés** | nombre d'e-mails reçus par catégorie depuis la dernière visite (tous, à la première). La visite n'est enregistrée qu'une fois les compteurs affichés à l'écran ; ils restent valables tant que la page est ouverte. |
| **Résumé du jour** | e-mails reçus aujourd'hui par catégorie (seulement celles qui en ont) et prochaines échéances ; le titre d'une échéance ouvre l'e-mail d'origine. |
| **À faire (7 jours)** | examens et devoirs des sept prochains jours, priorité haute d'abord : jour et heure (heure de Tunis), lieu, priorité. Le titre ouvre l'e-mail d'origine. **Supprimer** retire un événement mal détecté, en deux temps (Supprimer, puis Confirmer la suppression). |
| **À vérifier** | e-mails au statut « à vérifier » (classement peu sûr, ou alerte de sécurité moyenne) : expéditeur, objet, catégorie, étiquettes, confiance, justification. **Confirmer** garde la catégorie ; la liste des catégories corrige en deux clics (ouvrir, choisir), sans autre confirmation ; **Ignorer** range l'e-mail sans changer sa catégorie. Chaque changement de catégorie est noté dans le journal des corrections. |
| **Quarantaine** | e-mails bloqués par les couches de sécurité, avec la raison de chaque alerte en français (« Bombe de décompression : archive ZIP 1 200 pour 1 », « Domaine sosie supc0m.tn »). Aucun bouton ne les libère ; l'original reste dans Outlook. |

Un clic sur l'objet d'un e-mail ouvre son détail : extrait nettoyé et masqué, pièces jointes et leur
verdict, alertes, événements détectés, avec les mêmes actions. **Tous les e-mails** liste l'ensemble,
50 par page, filtrable par statut et par catégorie ; chaque ligne montre l'expéditeur, l'objet, la
catégorie, le statut, les étiquettes, la confiance et la justification.

**Calendrier.** Les événements détectés, par mois (du lundi au dimanche) ou par semaine, avec
Précédent, Aujourd'hui et Suivant. La semaine est une grille horaire de 07:00 à 20:00 : chaque
événement y tient la hauteur de sa durée (une heure s'il n'a pas de fin ; avant 07:00 ou après
20:00, il est ramené au bord, sa vraie heure écrite dessus), les journées entières sont dans un
bandeau en haut, et les événements qui se chevauchent sont côte à côte. Au clavier et au lecteur
d'écran, chaque jour se lit dans l'ordre des heures. Chaque type a sa couleur et son nom écrit en
toutes lettres : examen en rouge, devoir en orange, atelier en bleu, autre en gris (la légende le
rappelle). Un
événement annulé est barré, en pointillés ; un événement **retenu** (tiré d'un e-mail suspect, en
attente de vérification) est hachuré. Un clic ouvre sa fiche : date, heures, lieu, priorité,
provenance (invitation .ics, date lue dans le texte, modifié par vous), lien vers l'e-mail d'origine.
**Modifier** change sur place le titre, la date, les heures, la journée entière et le lieu ; les
contrôles du serveur (dates à moins d'un an, fin après le début, 160 caractères au plus) sont faits
avant l'envoi et une erreur s'affiche à côté du champ concerné. **Supprimer** marche en deux temps,
comme dans À faire. **Exporter (.ics)** télécharge `supmail.ics`, à importer dans l'agenda du
téléphone (Google Agenda, Calendrier d'iOS). Sur un petit écran (moins de 48rem, 768 pixels), le
mois devient la liste des jours qui ont un événement, et la semaine la liste de ses sept jours.

**Réglages.** Le dossier de dépôt et le modèle d'IA (`.gguf`), en chemins absolus ; l'IA oui ou
non ; les cinq seuils de sécurité (taille d'un e-mail, taille d'une pièce jointe, nombre de pièces
jointes, taux de compression d'une archive, e-mails par minute), chacun avec ses limites affichées
et vérifiées. Seuls les réglages changés sont envoyés. Le dossier de dépôt n'est lu qu'au démarrage
de SupMail, ce que rappelle une note sous le champ ; une fois changé, il porte la mention
« Modifié : prendra effet au prochain démarrage » jusqu'au rechargement de la page. Dessous, les
**règles de classement** (condition, valeur, catégorie, origine, nombre d'utilisations) : ajouter,
modifier sur place (Entrée enregistre, Échap annule), activer ou désactiver d'une case à cocher,
supprimer en deux temps. Une règle de domaine peut n'avoir aucune catégorie : c'est la règle qui
reconnaît le domaine de l'école ; Suspect n'est jamais proposé, seule la sécurité le décide. Enfin
le **journal des alertes** de sécurité, 50 par page, en lecture seule, avec un lien vers l'e-mail
concerné quand il y en a un.

La page s'actualise toutes les 30 secondes, sauf pendant qu'une liste de catégories est ouverte. Si
SupMail est arrêté, un bandeau le dit et propose de réessayer ; si SupMail a été relancé depuis
l'ouverture de la page, il faut la recharger. Tout se fait au clavier : une catégorie choisie avec les
flèches n'est envoyée qu'avec Entrée (Échap annule), et le focus ne quitte jamais le bloc où l'on
agit : il passe à la ligne qui prend la place de l'e-mail traité. Échap ferme aussi la fiche d'un
événement. Pendant qu'une action attend la réponse de SupMail, les boutons de cet e-mail, de cet
événement ou de cette règle restent inactifs, même si la page se redessine entre-temps : un double
clic n'envoie jamais deux fois la même demande. Le thème clair ou sombre suit celui du système ; la
page reste utilisable dès 360 pixels de large.

**Sécurité de la page.** Le HTML d'un e-mail n'est jamais affiché, seulement son extrait nettoyé et
masqué. Toute donnée venue d'un e-mail est insérée comme du texte, jamais interprétée ; les caractères
de contrôle et ceux qui retournent le sens d'écriture apparaissent sous la forme `[U+202E]`. La page ne
charge rien d'extérieur et n'a ni script ni style en ligne (politique CSP `default-src 'self'`) ;
chacune de ses requêtes porte le jeton tiré au démarrage du serveur, y compris le téléchargement du
fichier `.ics` (fait par la page elle-même, puis remis au navigateur).

**Fichiers.** `index.html`, `app.js` et `style.css` sont dans `src/web/static/`. `make` les intègre au
programme (`outils/embarquer.c` les écrit en chaînes C dans `build/gen/`) : `supmail.exe` reste un seul
fichier. `make test` vérifie que le contenu servi est identique, octet pour octet, à ces fichiers et
qu'il respecte les règles ci-dessus ; `make test-ui` (facultatif, demande Node.js) fait tourner `app.js`
dans un faux navigateur, face à une fausse API.

## Classement, agenda et doublons

Sur une fiche, l'étudiant peut **changer la catégorie** (la correction est gardée, source
`utilisateur`), **confirmer** un e-mail à vérifier, l'**ignorer**, ou **supprimer un événement**
détecté à tort (il reste annulé tant qu'aucune mise à jour de l'invitation n'arrive). Changer la catégorie,
confirmer et ignorer passent l'e-mail en `traite`, sauf un e-mail en quarantaine, qui y reste : le
tableau de bord ne sort rien de quarantaine (confirmer ou ignorer un e-mail en quarantaine le
laisse en quarantaine).

**Classement.** Dix catégories : COURS, DEVOIR, EXAMEN, ADMINISTRATION, CLUB, ÉVÉNEMENT,
OPPORTUNITÉ, PERSONNEL, PUBLICITÉ et SUSPECT, plus INCONNU quand rien ne reconnaît l'e-mail. Les
mots-clés de chaque catégorie (sans accents ni casse, mots entiers) sont dans le programme ; les
règles d'expéditeur, de domaine et de nom sont dans la table `regles` de la base, qui reçoit à sa
création `scolarite@supcom.tn` → ADMINISTRATION, le domaine `supcom.tn` et les noms des clubs
(GDG, ENACTUS, IEEE…) → CLUB. Le classement lit l'objet et le texte nettoyés par le pare-feu,
jamais le corps brut. Un e-mail SUSPECT est classé SUSPECT et rien d'autre.
Statut final, du plus grave au moins grave :

- `quarantaine` : une couche de sécurité l'a décidé ;
- `a_verifier` : alerte moyenne, e-mail SUSPECT, ou confiance du classement sous 0,6 ;
- `traite` : tout le reste.

Un club qui écrit depuis une adresse gmail.com avec « SUP'COM » dans son nom affiché déclenche
l'alerte `faux_nom` : il arrive SUSPECT dans « À vérifier », et l'étudiant le reclasse en CLUB.

**Agenda.** Chaque partie `text/calendar` et chaque pièce `.ics` devient un événement (titre,
début, fin, journée entière, lieu, type examen / devoir / atelier / autre). Fuseaux d'Outlook
(VTIMEZONE), heures UTC, dates seules et lignes pliées sont compris ; une heure sans fuseau est à
l'heure de Tunis. Une mise à jour (même UID, SEQUENCE plus grande) remplace l'ancienne date ; une
annulation (`METHOD:CANCEL`, `STATUS:CANCELLED`) annule l'événement. Les deux ne valent que si
elles viennent du même expéditeur que l'invitation. Un e-mail en quarantaine n'ajoute et n'annule
aucun événement. Les événements d'un e-mail SUSPECT (ou d'une copie au contenu différent, voir
« Doublons ») sont **retenus** : gardés sur sa fiche, inactifs (`afficher` : « retenu : à
vérifier »), hors de « À faire », sans rien remplacer, et ses annulations sont ignorées. Une
fausse convocation n'arrive donc pas dans « À faire » et n'efface ni ne déplace un vrai examen.
Quand l'étudiant sort l'e-mail de SUSPECT (ou confirme la copie), ses événements retenus
deviennent actifs, comme s'ils arrivaient à ce moment ; quand il classe un e-mail SUSPECT, ses
événements actifs sont retenus. La priorité est recalculée à chaque affichage :

| Type | Haute | Normale | Basse |
|---|---|---|---|
| examen | dans 3 jours au plus | dans 14 jours au plus | plus tard, ou terminé |
| devoir | dans 3 jours au plus | dans 7 jours au plus | plus tard, ou terminé |
| atelier, autre | — | dans 2 jours au plus | plus tard, ou terminé |

**Règles apprises (F16).** Quand l'étudiant fait passer trois e-mails du même expéditeur (adresse,
casse ignorée) à la même catégorie, une règle `expediteur → catégorie` est **proposée** (origine
`apprise`, inactive) dans le tableau de bord : **Activer** la met en service, **Refuser** la
supprime et s'en souvient (elle ne sera plus jamais proposée). Une correction défaite ensuite ne
compte plus. Jamais vers SUSPECT, et les e-mails marqués suspects par le pare-feu ne comptent pas :
leur adresse peut être usurpée. Les règles se gèrent aussi à la main (ajout, modification,
activation, suppression) : une adresse ou un domaine (mis en minuscules), ou un mot-clé de 2 à 64
caractères (12 mots au plus) ; la catégorie SUSPECT n'est jamais permise dans une règle (seule la
sécurité la décide). Une adresse n'a qu'une règle d'expéditeur active : en activer ou en ajouter
une désactive les autres de la même adresse. Le classement lit les règles actives à chaque e-mail :
un changement vaut tout de suite.

**Correction d'un événement.** Le titre, le début, la fin, la journée entière et le lieu d'un
événement se corrigent (dates à un an au plus d'aujourd'hui, fin après le début, textes de 160
caractères au plus, sans caractère de contrôle). L'événement corrigé prend la source
`utilisateur` et sa priorité est recalculée ; une mise à jour ultérieure de l'invitation ne le
remplace plus (elle est gardée annulée). Le journal note « événement N modifié », sans son contenu.

**Doublons.** Un e-mail qui a le même Message-ID et la même empreinte (date, expéditeur, objet,
noms et tailles des pièces) qu'un e-mail enregistré est un doublon si son contenu est aussi le
même : texte, HTML, octets des pièces jointes et, pour l'`invitation.ics` que la macro régénère à
chaque capture, les champs de chaque réunion (UID, occurrence, SEQUENCE, annulation, début, fin,
titre, lieu ; pas les octets du fichier, qui changent quand l'étudiant répond). Si le contenu
diffère, il est gardé à part, analysé entièrement, et reçoit l'alerte `porte/doublon_different`
(moyenne) : il arrive dans « À vérifier », et ses événements sont retenus jusqu'à ce que
l'étudiant le confirme.

**Sécurité du tableau de bord** (`src/web/serveur.h`) : écoute sur 127.0.0.1 seulement ; en-tête
Host vérifié (contre le « DNS rebinding ») ; jeton aléatoire par démarrage, écrit dans la page et
exigé sur toute requête `/api/`, GET compris ; Origin vérifié ; en-têtes Content-Security-Policy,
`nosniff`, `no-referrer`, `no-store` ; tailles limitées. L'API refuse un corps de plus de 4 Kio et
tout JSON mal formé. Les requêtes SQL sont préparées, jamais assemblées avec du texte reçu.

L'API JSON (`src/web/api.h`) est décrite dans
[docs/superpowers/specs/2026-12-03-phase3-conception.md](docs/superpowers/specs/2026-12-03-phase3-conception.md) et, pour la
phase 5, dans [docs/superpowers/specs/2026-12-22-phase5-conception.md](docs/superpowers/specs/2026-12-22-phase5-conception.md).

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
- **basse** : information seule ; le classement décide (`traite`, ou `a_verifier` si la confiance
  est faible, voir [Classement, agenda et doublons](#classement-agenda-et-doublons)).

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
L'onglet **Réglages** du tableau de bord (voir [Réglages](#réglages)) règle le dossier de dépôt,
le modèle d'IA et les seuils de sécurité, pas encore ces deux listes ; `surveiller` relit le tout
avant chaque passe.

**Données personnelles.** Le journal et les détails d'alerte ne reprennent ni l'objet, ni le
corps, ni les adresses, ni le nom des personnes (une alerte de domaine sosie cite le domaine). Le
texte d'un e-mail affiché par `lister`, `afficher` ou `analyser` est d'abord débarrassé des
caractères de contrôle et des séquences d'échappement du terminal ; un champ d'une ligne (objet,
expéditeur, nom de pièce) y reste sur une ligne, même s'il contient un saut de ligne encodé.

Les 23 e-mails piégés du §13 (bombes ZIP, exécutables déguisés, macros, injections cachées,
expéditeurs usurpés, trop de pièces ou trop grosses) sont dans `tests/fixtures/pieges/`, avec le
résultat attendu de chacun (voir [tests/fixtures/pieges/LISEZMOI.md](tests/fixtures/pieges/LISEZMOI.md)) ;
`make pieges` régénère ceux qui sont livrés.

## Réglages

Les réglages sont dans la table `reglages` de la base ; la page Réglages du tableau de bord les
modifie par `POST /api/reglages`, qui valide chaque valeur avant d'écrire quoi que ce soit (une
seule transaction). Chaque changement ajoute une ligne `réglage modifié : <clé>` à
`journal/supmail.log`, jamais la valeur (un chemin peut contenir un nom).

| Clé | Valeur | Défaut | Pris en compte |
|---|---|---|---|
| `dossier_depot` | chemin absolu (260 caractères au plus), sur le disque du dossier de données, hors du dossier de données lui-même, de `traites/`, `quarantaine/` et `journal/` | `<données>/depot` | au prochain démarrage de `surveiller` |
| `modele_gguf` | chemin absolu d'un fichier `.gguf` | aucun | indicatif : SupMail ne lance aucun modèle |
| `ia_active` | `true` ou `false` | `true` | lu par l'orchestrateur (phase 4) |
| `ia_url` | `http://127.0.0.1:<port>` ou `http://localhost:<port>` seulement | `http://127.0.0.1:8081` | lu par l'orchestrateur (phase 4) |
| `taille_email_max_mo` | entier, 1 à 100 (Mio) | 25 | avant la passe suivante |
| `taille_pj_max_mo` | entier, 1 à 80 (Mio) | 20 | avant la passe suivante |
| `nb_pj_max` | entier, 1 à 80 | 20 | avant la passe suivante |
| `ratio_max` | entier, 10 à 400 (taux de compression d'une archive) | 100 | avant la passe suivante |
| `debit_max` | entier, 1 à 200 (e-mails par minute) | 50 | avant la passe suivante |

Le maximum de chaque seuil est quatre fois la valeur du cahier des charges, et le minimum n'est
jamais zéro : la page ne peut pas couper une protection. Une valeur abîmée dans la base (modifiée à
la main) vaut le défaut. Un chemin n'est pas vérifié sur le disque ; `surveiller` crée le dossier de
dépôt réglé s'il manque et refuse de démarrer s'il est sur un autre disque que le dossier de données
(les fichiers en partent par un simple renommage). La macro Outlook, elle, écrit toujours dans
`<DOSSIER_DONNEES>\depot` (constante en tête de `capture/SupMailCapture.bas`) : un autre dossier
de dépôt sert à recevoir des `.eml` d'une autre source, ou demande d'adapter la macro. `importer`
garde `<données>/depot`. La limite de 25 Mio de la macro ne suit pas `taille_email_max_mo`.

**Journal des alertes.** Toutes les alertes de sécurité, la plus récente d'abord, 50 par page
(`GET /api/alertes`), avec l'objet de l'e-mail concerné (aucun pour une alerte de débit).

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

Pour chaque e-mail (`agents_ia.c`, branché sur l'orchestrateur par `surveiller` et `importer`) :
la sécurité et la sentinelle (e), les règles (a), la catégorie de l'IA (b) relue si besoin (f), la
décision ci-dessous, puis les dates du texte (c, relues si besoin par f) et les priorités (d). Les
cinq dernières corrections de l'étudiant (changement de catégorie au tableau de bord) sont
montrées à l'agent b comme exemples. Un texte de l'IA ne peut nommer que les domaines de confiance
de la sécurité (`domaines_confiance`, `supcom.tn` par défaut), jamais celui de l'expéditeur. Les
dates relatives (« demain », « jeudi ») partent de la date d'envoi, sinon de la réception. Une
date du texte déjà donnée ou annulée par l'invitation `.ics` jointe n'est pas ajoutée, ni celle
d'une phrase qui annonce une annulation (« l'examen du 16 décembre est annulé »). Les agents
lisent le texte masqué (l'extrait enregistré, 1 500 caractères) : les titres des dates du texte ne
montrent ni adresse ni téléphone.

Cache : chaque réponse acceptée est gardée dans la table `cache_ia`, sous l'empreinte SHA-256 du
prompt (agent, version du prompt, messages et schéma, délimiteur aléatoire mis à part). Le même
contenu reçu de nouveau (copie, renvoi) ne refait pas d'appel ; la réponse gardée repasse par le
garde-fou. Le nom du modèle n'entre pas encore dans la clé : après un changement de modèle
(`-Modele 1.5b`), vider la table `cache_ia`.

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

Désactiver l'IA :

- pour une commande : `surveiller --sans-ia` ou `importer --sans-ia <dossier>` ;
- durablement : dans l'onglet **Réglages** du tableau de bord, décocher « Classer avec l'IA les
  e-mails que les règles ne savent pas classer », puis **Enregistrer** (réglage `ia_active`).

Le réglage `ia_url` donne l'adresse du serveur (`http://127.0.0.1:8081` par défaut). Seules les
adresses de la machine sont admises, `http://127.x.y.z[:port]` ou `http://localhost[:port]` :
une autre adresse est refusée (une ligne `AVERT` au journal, sans la valeur) et SupMail reste sans
IA. `surveiller` relit `ia_active` et `ia_url` à chaque e-mail : un changement compte sans
redémarrer. `ia_url` n'est pas dans la page de réglages : il s'écrit avec un outil SQLite (table
`reglages`).

## Évaluation et mesures

`supmail evaluer` fait passer un jeu d'e-mails étiquetés par le vrai chemin de traitement (sécurité,
règles, IA), sans rien enregistrer, et donne le tableau du §13 du cahier des charges :

```
build/supmail.exe evaluer --sans-ia tests/evaluation
build/supmail.exe evaluer tests/evaluation --rapport resultats.md
build/supmail.exe mesurer tests/evaluation
```

- Le dossier contient les `.eml` et un `etiquettes.csv` (`fichier;categorie;evenements_attendus`) ;
  format et jeu fourni : [tests/evaluation/LISEZMOI.md](tests/evaluation/LISEZMOI.md). Une ligne
  refusée (séparateur, chemin, catégorie, date) est signalée avec son numéro.
- Trois modes : **règles seules** (objectif ≥ 65 %), **IA seule** (l'agent b sans l'avis des
  règles) et **combiné** (le vrai chemin de décision, objectif ≥ 85 %). La sécurité tourne dans les
  trois : un e-mail suspect ou en quarantaine ne part jamais à l'IA (en IA seule, celui en
  quarantaine compte INCONNU).
- Si llama-server ne répond pas, les modes avec IA affichent « IA indisponible » et les règles sont
  mesurées quand même ; `--sans-ia` ne les lance pas.
- Les règles actives, les seuils de sécurité et l'adresse de l'IA sont ceux de la base (pour des
  chiffres reproductibles, sans les règles apprises : `--donnees` vers un dossier neuf) ; le cache de
  l'IA et les corrections ne sont pas utilisés (base en mémoire, neuve à chaque fois) : chaque mode
  demande au modèle pour chaque e-mail.
- Le temps d'un e-mail va de l'analyse MIME à la fin des agents (sans lecture du disque ni écriture
  en base). `mesurer` donne aussi le pic de mémoire de `supmail` ; celle de llama-server se mesure
  avec `scripts\mesurer-ia.ps1`.

Le jeu fourni (`tests/evaluation/`) est **synthétique** : 30 e-mails fabriqués, sans donnée réelle.
Règles seules : 28 / 30 (93,3 %), 18 dates attendues retrouvées sur 19, moins d'une milliseconde
par e-mail en moyenne. Ce chiffre est optimiste ; il faut refaire l'évaluation sur de vrais e-mails
anonymisés. Détails : [docs/superpowers/specs/2026-12-22-phase6-evaluation.md](docs/superpowers/specs/2026-12-22-phase6-evaluation.md).

## Résultats

Mesures du 22/12/2026 sur la machine de développement (Windows 11, Intel Core i5-14450HX, 16 Go,
GCC 16.2.0), sans modèle d'IA lancé. Le détail, les choix et les limites sont dans le
[rapport technique](docs/rapport/rapport-technique.md) (brouillon) ; le déroulé de la soutenance
dans [docs/rapport/demonstration.md](docs/rapport/demonstration.md).

**Tests.**

| Commande | Résultat |
|---|---|
| `make test` | 727 tests, 0 échec, aucun avertissement (`-Wall -Wextra -Wpedantic -Werror`) |
| `make test-ui` | 94 tests de l'interface, 0 échec (Node.js v24.13.1) |
| `make test-linux` (ASan, UBSan, Valgrind) | 727 tests, 0 échec sous ASan + UBSan, puis 727 tests, 0 échec sous Valgrind (0 erreur, aucune fuite : « All heap blocks were freed ») |

Les 23 e-mails piégés du §13 passent par toute la chaîne dans `make test` : chacun a le statut, les
alertes et la catégorie attendus, aucun n'est envoyé à l'IA, chacun est traité en moins de 1 s.

**Précision** (`supmail evaluer tests/evaluation`, jeu **synthétique** de 30 e-mails ; tableau
complet : [docs/rapport/resultats-jeu-synthetique.md](docs/rapport/resultats-jeu-synthetique.md)).

| Mode | Bonnes catégories | Précision | Objectif | Rappel des événements |
|---|---:|---:|---:|---:|
| Règles seules | 28 / 30 | 93,3 % | ≥ 65 % | 18 / 19 |
| IA seule | à mesurer avec le modèle réel | | | |
| Combiné (règles + IA) | à mesurer avec le modèle réel | | ≥ 85 % | |

**Performance** (`supmail mesurer`, sans modèle, quatre passages par dossier) : 0,1 à 0,4 ms en
moyenne et 1,4 ms au plus par e-mail sur `tests/evaluation`, `tests/fixtures` et les pièges (objectif : moins de
0,5 s) ; pic de mémoire de `supmail` : 8,8 à 9,3 Mio. Le temps et la mémoire avec l'IA restent à
mesurer avec le modèle (`supmail mesurer`, `scripts\mesurer-ia.ps1`).

**Reste à fournir** : les 50 vrais e-mails anonymisés et étiquetés, la mesure avec le vrai modèle,
la validation des bibliothèques par l'encadrant ([docs/bibliotheques.md](docs/bibliotheques.md)) et
la date de soutenance.

## Capture dans Outlook

Voir [capture/GUIDE_ACTIVATION.md](capture/GUIDE_ACTIVATION.md) pour installer la macro dans Outlook classique.

## Organisation du code

```
capture/      macro VBA et guide d'activation
scripts/      installation, lancement et mesure du serveur d'IA local (PowerShell)
src/util/     arène, tampons, SHA-256, UTF-8, dates, couche plateforme, journal
src/mime/     en-têtes, RFC 2047/2231, base64, quoted-printable, jeux de caractères, arbre MIME, HTML → texte
src/intake/   empreinte, traitement d'un fichier, copie en quarantaine, surveillance du dépôt, import,
              réglages (seuils relus avant chaque passe)
src/security/ couches de sécurité : porte, pièces jointes et ZIP, extraction, expéditeur, masquage
src/storage/  interface de stockage et implémentation SQLite
src/agents/   catégories, règles de classement, invitations .ics, export .ics, priorités, orchestrateur,
              prompt et garde-fou de l'IA, agents IA (catégorie, événements, sentinelle, relecteur), décision,
              branchement des agents sur l'orchestrateur (agents_ia.c : client, cache, réglages ia_*)
src/ai_client/ client HTTP du serveur d'IA local (llama-server)
src/web/      serveur web local (mongoose), API JSON et page du tableau de bord (static/)
outils/       embarquer.c : intègre les fichiers de la page au programme
src/cli/      commandes, évaluation sur un jeu étiqueté et mesures (evaluation.c)
tests/        tests unitaires (mini_test.h), e-mails de test (fixtures/), jeu d'évaluation synthétique
              (evaluation/), conteneur Linux
docs/         cahier des charges, conception, plans, décisions de revue R1 à R12 (decisions.md),
              bibliothèques à valider (bibliotheques.md), rapport technique, démonstration et
              résultats (rapport/)
```

Conception détaillée : [docs/superpowers/specs/2026-11-19-supmail-phase1-design.md](docs/superpowers/specs/2026-11-19-supmail-phase1-design.md) ;
phase 3 : [docs/superpowers/specs/2026-12-03-phase3-conception.md](docs/superpowers/specs/2026-12-03-phase3-conception.md) ;
phase 5 (côté serveur) : [docs/superpowers/specs/2026-12-22-phase5-conception.md](docs/superpowers/specs/2026-12-22-phase5-conception.md) ;
phase 6 (évaluation et mesures) : [docs/superpowers/specs/2026-12-22-phase6-evaluation.md](docs/superpowers/specs/2026-12-22-phase6-evaluation.md).
Les décisions prises pendant les revues de code (R1 à R12 : règle, raison, coût si elle est
fausse), que le code et les tests citent, sont dans [docs/decisions.md](docs/decisions.md).

## Licence

SupMail est un logiciel libre. Son code (tout ce qui n'est pas dans `third_party/`) est publié sous la
licence publique générale GNU, version 2 ou (au choix) toute version ultérieure (SPDX :
`GPL-2.0-or-later`). Le texte de la version 2 est dans [LICENSE](LICENSE).

`supmail.exe` intègre mongoose, qui n'est diffusé que sous la GPL version 2 : le programme compilé, pris
dans son ensemble, est donc distribué sous la GPL version 2, avec son code source. Les bibliothèques de
`third_party/` gardent chacune leur licence (voir [Bibliothèques](#bibliothèques)) ; toutes sont
compatibles avec la GPL version 2.
