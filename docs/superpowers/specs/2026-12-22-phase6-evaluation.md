# SupMail — phase 6 : évaluation et mesures

Branche `p6-eval`. Couvre le §13 (tableau des trois modes) et les mesures du §11 : précision des
règles (≥ 65 %) et du mode combiné (≥ 85 %), temps par e-mail (< 0,5 s sans IA, < 10 s avec) et
mémoire (< 4 Go au total avec le modèle). Code : `src/cli/evaluation.{h,c}` et les commandes
`evaluer` et `mesurer` de `src/cli/cli.c`.

## 1. Jeu étiqueté

Un dossier de fichiers `.eml` et son `etiquettes.csv` (`fichier;categorie;evenements_attendus`,
UTF-8, en-tête facultatif, BOM d'un tableur accepté, fins de ligne LF ou CRLF). Format détaillé
dans [tests/evaluation/LISEZMOI.md](../../../tests/evaluation/LISEZMOI.md).

Le fichier vient de l'utilisateur, mais il peut être copié d'ailleurs : `evaluation_lire_etiquettes`
le traite comme une entrée hostile.

- 1 Mio au plus, lu en entier ; 10 000 lignes et 4 096 octets par ligne au plus ; 20 dates
  attendues par e-mail au plus ;
- exactement trois champs séparés par `;` ;
- nom de fichier seul, qui finit par `.eml` : pas de `/`, `\`, `:`, `..`, nom caché, caractère
  interdit sous Windows (`|`, `*`, `?`, `"`, `<`, `>`, `` ` ``) ni nom de périphérique (`CON`,
  `NUL`, `COM1`…) ; un nom en double (casse ignorée) est refusé ;
- pas de caractère de contrôle (sauf la tabulation), UTF-8 valide ;
- catégorie par `categorie_depuis_nom` ; dates `AAAA-MM-JJ` ou `AAAA-MM-JJ HH:MM` à l'heure de
  Tunis (`temps_jour_tunis`), heures et minutes bornées.

Un refus donne `SM_ERR_FORMAT` (ou `SM_ERR_TAILLE`), le numéro de ligne et un motif en français ;
la CLI l'affiche (« etiquettes.csv, ligne 2 : nom de fichier refusé… ») et sort avec le code 1. Un
fichier nommé mais absent arrête l'évaluation avec son numéro de ligne.

Le jeu synthétique de `tests/evaluation/` (30 e-mails fabriqués, sans donnée réelle, en-tête
`X-SupMail-Synthetique`) sert aux tests et à la démonstration, en attendant les 50 vrais e-mails
anonymisés du §13.

## 2. Les trois modes

Chaque fichier est lu (limite `taille_email_max` des réglages), préfixé par `MIME_MARQUE_IMPORT`
comme une copie importée (ses en-têtes `X-SupMail-*` ne sont pas crus), analysé par
`mime_analyser`, puis passé à `orchestrateur_analyser` avec les règles actives et la configuration
de sécurité de la base, et la date de réception de l'intake (`intake_date_reception`, exposée
pour cela). Rien n'est enregistré. Un fichier trop gros ou que l'analyse MIME refuse est compté
SUSPECT, comme l'intake le met en quarantaine.

Un fichier de la macro d'Outlook est donc évalué comme un import, pas comme `surveiller` le
lirait dans `depot/` : `X-SupMail-Entetes` et `X-SupMail-Recu` sont ignorés, les dates partent
de `Date`, et un e-mail aux en-têtes reconstruits sans adresse SMTP d'expéditeur
(`X-SupMail-Expediteur: sans-adresse-smtp`) ou sans `Date` reçoit l'alerte haute
`entetes_manquants` : quarantaine, avis des règles, pas d'IA. Choix gardé : un dossier de jeu
vient de n'importe où, ses en-têtes `X-SupMail-*` ne sont pas crus. `tests/evaluation/LISEZMOI.md`
conseille d'écarter ces e-mails du jeu ou de les compter à part.

| Mode | Crochets | Ce qui est mesuré |
|---|---|---|
| Règles seules | `agents_ia_creer(..., sans_ia = 1)` : agents a, d, e, `.ics` et dates à règles | catégorie, dates, temps |
| IA seule | `agents_ia_ia_seule()` : l'agent b reçoit « Avis des règles : aucun indice » et sa réponse est gardée telle quelle (sans réponse valable, ou en quarantaine : INCONNU) ; crochet `evenements` retiré | catégorie, temps |
| Combiné | `agents_ia_creer(..., sans_ia = 0)` : le vrai chemin (agents b, c, f, décision du §8) | catégorie, dates, temps |

La sécurité tourne dans les trois modes : un e-mail signalé est SUSPECT et ne part pas à l'IA,
même en « IA seule » (le §7 l'interdit). Un e-mail en quarantaine sans être SUSPECT (alerte haute
de la porte : en-têtes manquants, trop de pièces, pièce trop grosse) ne part pas non plus à l'IA :
en IA seule il compte INCONNU, puisque l'IA n'a rien dit ; en combiné il garde l'avis des règles,
comme dans `surveiller`. L'agent c n'est pas mesuré seul : sans l'avis des règles,
il ne change que les heures et les lieux, et son rappel se lit dans le mode combiné.

Les trois `AgentsIa` partagent une base SQLite `:memory:` neuve à chaque appel, où seul `ia_url`
est écrit : pas de corrections de l'étudiant en exemples (F17). Aucun ne lit ni n'écrit le cache
de l'IA (`agents_ia_sans_cache`) : chaque mode demande au modèle pour chaque e-mail, même quand le
prompt est le même (un e-mail que les règles laissent INCONNU donne à l'agent b « aucun indice »
en IA seule comme en combiné ; deux copies d'un e-mail dans le jeu), donc le temps mesuré compte
tous les appels. Le résultat ne dépend que du jeu, des règles et des seuils.

llama-server est interrogé une fois au début (`client_ia_verifier`, GET /health). S'il ne répond
pas (ou si l'adresse n'est pas une adresse de bouclage), les deux modes avec IA ne sont pas lancés
et le rapport dit « IA indisponible » ; les règles seules sont mesurées quand même. Avec
`--sans-ia`, il dit « non mesuré (--sans-ia) ». Le réglage `ia_active` n'est pas lu : seule
l'option écarte l'IA. Si le serveur tombe en cours de route, les e-mails suivants retombent sur
les règles ; la ligne « Catégorie donnée par l'IA : IA seule n / N, combiné m / N » du rapport le
montre.

`OptionsEvaluation.boucle` passe la boucle mongoose du client : les tests y branchent le faux
serveur (`tests/faux_llama.c`, nouveau `faux_llama_repondeur` qui répond selon la requête). La CLI
passe NULL (chaque client a sa boucle).

## 3. Mesures

- **Temps d'un e-mail** : de `mime_analyser` à la fin d'`orchestrateur_analyser`
  (`pf_horloge_us`, horloge monotone : `QueryPerformanceCounter`, `clock_gettime(CLOCK_MONOTONIC)`).
  Ni la lecture du disque ni l'écriture en base n'y sont : c'est le temps de traitement, pas la
  latence de `surveiller` (attente de 2 s que le fichier soit stable, scrutation chaque seconde).
  Moyenne et maximum par mode.
- **Mémoire** : `pf_memoire_pic` (`plateforme.h`) donne le pic du processus `supmail` :
  `PeakWorkingSetSize` (`K32GetProcessMemoryInfo`) sous Windows, `ru_maxrss` (`getrusage`) sous
  POSIX. La mémoire de llama-server se mesure à part avec `scripts/mesurer-ia.ps1`.
- **Rappel des événements** : une date attendue est retrouvée si un événement commence à cette
  minute (ou ce jour-là, pour une date seule, heure de Tunis) ; un événement ne sert qu'une fois.

`supmail mesurer <dossier>` prend tous les `.eml` du dossier (sans `etiquettes.csv`) et lance les
règles seules et le mode combiné.

## 4. Rapport

`evaluation_rapport` écrit du Markdown, le même pour l'écran (passé par `terminal_nettoyer`) et
pour `--rapport <fichier.md>` :

1. tableau des trois modes : bonnes catégories, précision (virgule décimale), objectif du §11,
   rappel des événements, temps moyen et maximal par e-mail ;
2. précision par catégorie attendue, pour chaque mode ;
3. matrice de confusion (11 × 11, lignes : attendue) de chaque mode lancé ;
4. e-mails mal classés de chaque mode, par nom de fichier.

Le rapport ne contient que des noms de fichiers du jeu et des nombres : ni objet, ni adresse, ni
chemin de la machine. Rien n'est journalisé (les lignes d'état des agents sont coupées pendant ces
deux commandes).

## 5. Résultats sur le jeu synthétique

`supmail evaluer --sans-ia tests/evaluation` (Windows 11, compilation `-O2`) :

| Mode | Bonnes catégories | Précision | Objectif | Rappel des événements | Temps moyen | Temps max |
|---|---:|---:|---:|---:|---:|---:|
| Règles seules | 28 / 30 | 93,3 % | ≥ 65 % | 18 / 19 (94,7 %) | 0,6 ms | 1,6 à 3,8 ms |

Les deux erreurs sont des cas ambigus voulus :

- `09-examen-session-rattrapage.eml` (EXAMEN) est classé ADMINISTRATION : l'expéditeur est la
  scolarité ;
- `15-club-ieee-assemblee.eml` (CLUB) est classé SUSPECT : un club qui écrit depuis Gmail avec
  « SUP'COM » dans le nom affiché est un faux nom de gravité moyenne (décisions R4 et R9). C'est
  le prix de la protection contre « Scolarité SUP'COM <…@gmail.com> » (fichier 29 du même jeu) :
  la règle n'a pas été affaiblie.

Les règles dépassent l'objectif de 65 % : elles n'ont pas été modifiées. Ce chiffre est optimiste
(les e-mails ont été écrits en connaissant les règles) ; il faudra le refaire sur les vrais
e-mails.

`supmail mesurer --sans-ia` : 0,4 à 0,7 ms en moyenne et 1,6 à 3,8 ms au maximum sur
`tests/evaluation`, `tests/fixtures` et les pièges de `tests/fixtures/pieges`, machine au repos ;
pic de mémoire de `supmail` : environ 9 Mio. Sur la même machine chargée (d'autres compilations
en parallèle), jusqu'à 25 ms en moyenne et 0,3 s au maximum : encore sous 0,5 s, mais les chiffres
du rapport se prennent machine au repos. Les modes avec IA n'ont pas été mesurés ici (pas de
modèle sur la machine de développement).

## 6. Tests

`tests/test_evaluation.c` :

- `etiquettes.csv` valide (BOM, CRLF, blancs, casse, UTF-8, dernière ligne sans fin de ligne) ;
- entrées hostiles : mauvais séparateurs, `../`, `..\`, chemins absolus, `C:`, noms réservés,
  doublons, catégories et dates invalides, contrôles, UTF-8 invalide, ligne de plus de 4 096
  octets, plus de 10 000 lignes, plus de 1 Mio, fichier vide ;
- le jeu synthétique en règles seules (toutes les catégories présentes, objectif de 65 %, SUSPECT
  pour les deux faux, dates retrouvées) ;
- les trois modes avec le faux serveur (IA seule : COURS partout sauf les e-mails signalés ; agent c
  appelé par le mode combiné seulement) ;
- sans cache de l'IA : l'e-mail que les règles laissent INCONNU fait une demande à l'agent b en IA
  seule et une autre en combiné ; deux copies d'un e-mail, deux demandes ;
- un e-mail sans en-tête Date (quarantaine, pas SUSPECT) : rien demandé à l'IA, INCONNU en IA
  seule, l'avis des règles en combiné ;
- serveur qui répond 503 à /health, adresse refusée : « IA indisponible », aucune complétion
  demandée, règles mesurées ;
- fichier absent, `mesurer`, format Markdown exact (tableau, virgule décimale, durées en ms et en
  s, tirets des modes non lancés, matrice, liste des erreurs, mémoire inconnue).

`tests/test_cli.c` : `evaluer --sans-ia --rapport`, `evaluer` avec un `ia_url` qui ne répond pas,
messages d'erreur (etiquettes.csv absent, ligne refusée, fichier absent, rapport impossible à
écrire), mauvaises utilisations (code 2), `mesurer`. `tests/test_plateforme.c` : horloge monotone
et pic de mémoire (8 Mio touchés). Aucun test ne compare un temps à une valeur fixe.

## 7. Reste à faire

- les 50 vrais e-mails anonymisés et leurs étiquettes (13-jeu-reel), puis `evaluer` dessus ;
- les mesures avec le vrai modèle (précision IA seule et combinée, temps avec l'IA, mémoire de
  llama-server avec `scripts/mesurer-ia.ps1`) et le choix du modèle (§8) ;
- reporter le tableau dans le rapport et les diapositives (13-tableau-resultats).
