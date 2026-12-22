# SupMail — conception de la phase 3 (version minimale)

Plan : [../plans/2026-12-03-phase3-version-minimale.md](../plans/2026-12-03-phase3-version-minimale.md).
Ce document décrit ce que la phase 3 a construit (tour 2 : schéma v3, orchestrateur, API, CLI,
tests de bout en bout) et les choix faits en route. Le détail de chaque fonction est dans son
en-tête : on n'en recopie ici que l'essentiel.

## 1. Chaîne de traitement d'un fichier

```
depot/x.eml
  │  intake_traiter_fichier (src/intake/traitement.c)
  ├─ lecture, analyse MIME
  ├─ doublons : empreinte + empreinte du contenu (§3)
  ├─ orchestrateur_analyser (src/agents/orchestrateur.c)
  │    1. sécurité §7.1–§7.5, puis agent e (crochet sentinelle, une relance)
  │       (+ alertes de l'intake : doublon_different)
  │    2. agent a : regles_classer_sure (objet et texte nettoyés, règles de la base),
  │       puis agents b et f et la décision du §8 (crochet classer, jamais pour SUSPECT)
  │    3. F8 / F9 : SUSPECT, statut final
  │    4. agenda : parties text/calendar et pièces .ics → ics_analyser, puis agent c et f
  │       (crochet evenements ; sans IA et retenus pour un e-mail SUSPECT)
  │    5. agent d : priorité de chaque événement
  ├─ quarantaine : copie nettoyée dans quarantaine/ (avant l'écriture en base)
  └─ orchestrateur_enregistrer : une seule transaction stockage_enregistrer
       e-mail, pièces, alertes, classification, événements, annulations, usage des règles
```

Les crochets de la phase 4 (`CrochetsAgents` : sentinelle, classer, evenements) valaient NULL en
v1. En phase 4, `surveiller` et `importer` mettent dans `ContexteIntake.agents` ceux de
`src/agents/agents_ia.c` (un `AgentsIa` par processus : client de llama-server, cache sur la table
`cache_ia`, réglages `ia_url` et `ia_active` relus à chaque e-mail, mode sans IA) ; sans crochets,
l'orchestrateur reste celui de la v1 (règles seules, sans dates du texte). Le crochet sentinelle
reçoit de quoi refaire la sécurité une fois (`sentinelle_controler`) ; le crochet classer reçoit le
drapeau « règle très sûre » de l'agent a ; le crochet evenements est appelé aussi pour un e-mail
SUSPECT (`EntreeAgents.suspect`), qui n'envoie rien à l'IA et dont les dates du texte sont
retenues comme ses `.ics`. Une date du texte au même moment qu'un événement que le `.ics` du même
e-mail invite ou annule, ou d'une phrase qui annonce une annulation, n'est pas ajoutée. Ce que rendent les crochets est borné (revue p3-core) : chacun écrit ses alertes
dans une liste vide à part, ajoutée ensuite à celle de l'e-mail, et les gravités déjà là sont
remises au maximum de l'avant et de l'après (un crochet ne peut ni retirer ni abaisser une
alerte) ; les événements de l'agent c sont forcés en source `texte`, sans UID ni SEQUENCE, dates
entre l'an 1 et l'an 9999 ; le statut est redécidé après le crochet `evenements` (alerte haute :
quarantaine, sans événement).

Les règles de classement sont relues dans la base à chaque fichier
(`orchestrateur_charger_regles`) : une règle ajoutée à la base vaut dès le fichier suivant, sans
redémarrer `surveiller`.

Toutes les règles de sûreté des fichiers de la phase 1 restent : un fichier ne quitte `depot/`
qu'une fois sa ligne enregistrée (ou s'il est un doublon), la copie de quarantaine n'écrase
jamais rien, une erreur de base laisse le fichier en place pour un nouvel essai.

## 2. Statut et classement (F8, F9)

Du plus grave au moins grave :

| Statut | Quand |
|---|---|
| `quarantaine` | une couche de sécurité l'a décidé (alerte haute) |
| `a_verifier` | alerte moyenne, e-mail SUSPECT, ou confiance du classement < 0,6 |
| `traite` | tout le reste |

- Un e-mail SUSPECT est classé SUSPECT, confiance 1, source `regle`, et aucun agent n'est appelé :
  seul l'étudiant peut changer ce classement.
- Une alerte moyenne n'est jamais effacée par un classement sûr.
- L'intake n'écrit plus le statut `recu` : chaque e-mail enregistré est classé. Les lignes d'avant
  la v3 gardent le leur et restent « non classées » (`FicheClassification.presente = 0`).
- Un fichier que l'intake met en quarantaine sans l'analyser (trop gros, `.eml` illisible, MIME
  trop profond ou hors limites) est enregistré suspect et classé SUSPECT, confiance 1, source
  `regle` (revue p3-core) : il n'est ni « non classé », ni un exemple du prompt (F17).

Effet constaté de bout en bout : la couche expéditeur (phase 2) donne `faux_nom` (moyenne) à un
nom affiché qui contient un nom protégé (« GDG SUP'COM ») avec une adresse extérieure (gmail.com).
Un tel e-mail de club est donc SUSPECT et arrive dans « À vérifier » ; l'étudiant le reclasse en
CLUB (`test_bout_en_bout_classement`). Une liste d'expéditeurs connus (phase 5, avec F6) pourra
l'éviter.

## 3. Doublons au contenu différent (PH1-dedup-before-security)

La clé d'un e-mail est (Message-ID, empreinte des en-têtes : `empreinte.h`). La phase 1 jetait
un second fichier de même clé sans le lire : un message dont le corps avait changé (ou un faux qui
reprend le Message-ID d'un vrai) passait sans analyse.

- `empreinte_contenu` : SHA-256 du texte et du HTML décodés (blancs réduits), des octets des pièces
  jointes et, pour l'`invitation.ics` que la macro régénère, des champs de chaque réunion lus par
  `ics_analyser` (UID, exception et occurrence, SEQUENCE, annulation, début, fin, journée, titre,
  lieu) au lieu de ses octets, qui changent d'une capture à l'autre (PARTSTAT, DTSTAMP). Gardé
  dans `emails.empreinte_contenu`. Une copie forgée qui ne change que l'heure d'une convocation
  n'est donc plus un doublon (revue p3-core).
- Même clé et même contenu : doublon, comme avant.
- Même clé, contenu différent : l'e-mail est gardé sous une clé de variante
  `empreinte_variante(empreinte, contenu)` = SHA-256(`"supmail-variante-v1\n"` + empreinte + `"\n"`
  + contenu), analysé entièrement, avec l'alerte `porte/doublon_different` (moyenne) dont le
  détail ne cite que le numéro de l'e-mail d'origine. Le redéposer est un doublon ; une troisième
  version a sa propre variante.
- Ligne d'avant la v3, sans empreinte de contenu : traitée comme un doublon (on ne sait pas
  comparer, et l'ancien comportement ne perdait rien).

## 4. Agenda

- `ics_analyser` lit chaque partie `text/calendar` et chaque pièce `.ics`, avec la méthode
  annoncée par le Content-Type (la macro la tire du message Outlook).
- Mise à jour : même UID, même expéditeur, SEQUENCE plus grande → l'ancien événement est annulé,
  le nouveau inséré. Une version plus ancienne qui arrive après est insérée déjà annulée.
- Annulation (`METHOD:CANCEL`, `STATUS:CANCELLED`, `method=CANCEL`) : annule les événements du
  même UID venus du même expéditeur (adresse comparée sans casse). L'ORGANIZER du fichier n'est
  pas cru.
- Un e-mail en quarantaine n'ajoute et n'annule rien (ses `.ics` ne sont pas lus).
- Événements retenus (revue p3-core) : ceux d'un e-mail SUSPECT, classé SUSPECT ou portant une
  alerte au moins moyenne de l'intake (`doublon_different`) sont enregistrés inactifs
  (`annule = 1`, `retenu = 1`) : visibles sur la fiche, hors de « À faire », ils ne remplacent
  rien, et les annulations de l'e-mail ne sont ni appliquées ni gardées. Une version retenue ne
  compte jamais comme « plus récente » ; une vraie mise à jour ou annulation du même expéditeur
  qui la vise la rend définitivement inactive. Reclasser l'e-mail hors de SUSPECT (ou confirmer
  une copie qui n'est pas SUSPECT) rend actifs ses événements retenus, avec les règles de mise à
  jour, comme s'ils arrivaient à ce moment ; le classer SUSPECT retient ses événements actifs.
  Les annulations écartées ne sont pas rejouées, et une ancienne version qu'un événement actif
  avait remplacée ne revient pas quand l'étudiant classe ensuite cet e-mail SUSPECT.
  (Jusqu'au tour 2, les invitations d'un e-mail SUSPECT non mis en quarantaine étaient jetées :
  un vrai message d'un club ou d'un enseignant écrivant depuis gmail perdait sa date.)
- La priorité stockée est celle du jour de réception ; l'API la recalcule à chaque affichage
  (`echeance_priorite(type, debut, fin, maintenant)`).
- « Supprimer » un événement au tableau de bord le marque annulé ; la ligne reste.

## 5. Schéma v3

Tables ajoutées (`stockage_sqlite.c`, `SCHEMA_V3`) : `classifications` (une par e-mail),
`evenements`, `regles` (remplie à la création : `scolarite@supcom.tn` → ADMINISTRATION, le domaine
`supcom.tn`, les noms des clubs → CLUB), `corrections`, `cache_ia` (pour la phase 4). Colonnes
ajoutées à `emails` : `empreinte_contenu`, `objet_masque`, `ignore`. La date de dernière visite
du tableau de bord est le réglage `derniere_visite`. Une base v2 est complétée à l'ouverture.
`evenements` a, en plus des colonnes du §9 du cahier des charges, `exception` et `occurrence`
(RECURRENCE-ID ; l'index unique est (email_id, uid, exception, occurrence)) et `retenu` (§4).
Ces colonnes ont été ajoutées au schéma v3 lui-même pendant la revue : la v3 n'a jamais été
publiée (branche non fusionnée), il n'y a donc pas de base v3 plus ancienne à migrer.

## 6. API JSON

Le contrat complet est dans `src/web/api.h`. En bref :

| Requête | Réponse |
|---|---|
| `GET /api/categories` | `{"categories":[{"nom","libelle"}…]}` (10, sans INCONNU) |
| `GET /api/tableau` | `derniere_visite`, `nouveautes` (11 catégories), `a_faire`, `a_verifier` (50), `quarantaine` (50, avec `alertes`) |
| `GET /api/emails?statut=&categorie=&page=` | `{"page","pages","total","emails"}`, 50 par page |
| `GET /api/email/<id>` | `email` (+ `extrait` masqué), `pieces`, `alertes`, `evenements` |
| `POST /api/email/<id>/categorie` | corps `{"categorie":"EXAMEN"}` → `{"ok":true,"email":…}` |
| `POST /api/email/<id>/confirmer`, `/ignorer` | `{"ok":true,"email":…}` |
| `POST /api/evenement/<id>/supprimer` | `{"ok":true}` |
| `POST /api/visite` | `{"ok":true,"derniere_visite":…}` |

- Dates ISO 8601 à l'heure de Tunis (`+01:00`, sans heure d'été).
- « À faire » : examens et devoirs non annulés, pas encore terminés, qui commencent dans les
  7 jours ; triés par priorité, puis début, puis id.
- Erreurs : `{"erreur":"…"}` avec 400 (identifiant, filtre ou corps invalide), 404 (route ou
  objet inconnu), 405 (méthode), 413 (corps de plus de 4 Kio), 500 (base, mémoire). Ordre des
  vérifications : route, méthode, taille, identifiant, corps, existence.
- Identifiants : 1 à 18 chiffres, sans zéro en tête. Paramètre `page` : 1 à 1 000 000. Filtres
  vides = pas de filtre ; paramètres inconnus ignorés ; `categorie=INCONNU` liste les e-mails
  inconnus et jamais classés.
- JSON du corps lu par cJSON avec sa longueur, sans rien après l'objet ; profondeur bornée par
  cJSON (1000) et par la taille.
- Libellés en casse de phrase (« Cours », « Événement »…), pour l'interface.
- Un e-mail ignoré garde ses événements (retenus compris, qui le restent).
- `Evenement.retenu` : événement retenu (§4), `annule` vaut alors `true`. `confirmer` et `ignorer`
  laissent un e-mail en quarantaine en quarantaine (comme le changement de catégorie).

Le serveur (`src/web/serveur.h`, tour 1) applique avant l'API : 127.0.0.1 seulement, Host, jeton
par démarrage (GET compris), Origin, en-têtes de sécurité, limites HTTP.

## 7. Ligne de commande

- `surveiller [--conserver] [--port N] [--sans-web] [--sans-ia]` : une seule boucle. Chaque passe dure une
  seconde, découpée en dix tranches de 100 ms ; dans chaque tranche, `serveur_attendre` sert les
  requêtes jusqu'à l'échéance. (`serveur_poll` rend la main dès qu'un événement arrive : sous trafic
  web, des tranches de `serveur_poll(100)` raccourcissaient la passe. `serveur_attendre`, ajouté à
  `serveur.c`, attend jusqu'à l'heure fixée.) `intake_surveiller_avec` reçoit cette attente.
  Le client de l'IA partage cette boucle (`serveur_boucle`) : pendant un appel à llama-server, le
  tableau de bord répond toujours. Les passes tournent entre deux tranches, jamais dans un
  gestionnaire mongoose (le client n'est pas réentrant).
- `importer [--sans-ia] <dossier>` : le client de l'IA a sa propre boucle. `--sans-ia` (aussi pour
  `surveiller`) : règles seules, réglages `ia_*` non lus.
- `tableau [--port N]` : le serveur seul, sans le verrou de `surveiller` (il ne fait que lire et
  corriger ; SQLite en WAL laisse lire pendant une écriture).
- Port : 1024–65535, ou 0 (port libre, adresse affichée). Ports privilégiés (dont 80) refusés avant
  tout, code 2. `--port` avec `--sans-web` : code 2. Port pris : message en français, code 1 ;
  chaque code d'erreur de `serveur_demarrer` a son message.
- `lister` : catégorie et confiance (ou « non classé »), nombre d'événements, `ignoré`, puis la
  justification (100 caractères au plus) sur une ligne en retrait. `afficher` : catégorie
  (confiance, source), étiquettes, justification, `Ignoré`, événements.
- Tout texte venu d'un e-mail passe par `util/terminal.h` avant d'être écrit.
- `cli_definir_crochet` : crochet de test appelé à chaque tranche, avec le serveur (NULL avec
  `--sans-web`) ; un retour non nul arrête comme Ctrl+C.

## 8. Tests

| Fichier | Ce qu'il couvre |
|---|---|
| `tests/test_orchestrateur.c` | classement sûr ou faible, texte nettoyé, SUSPECT, alerte moyenne gardée, alertes de l'intake, invitations et annulations, `.ics` illisible, crochets, enregistrement, séries et exceptions, événements retenus (SUSPECT, alerte de l'intake) |
| `tests/test_traitement.c` | doublon au contenu différent (réunion déplacée comprise, événement retenu puis confirmé), ligne sans empreinte de contenu, règles de la base |
| `tests/test_stockage.c` | (v3) exceptions d'une série, événements retenus : ni mise à jour ni annulation, corrections, confirmer, ignorer, supprimer |
| `tests/test_api.c` | chaque route, chaque code d'erreur, tri, pagination, filtres, base verrouillée, 400 requêtes au hasard |
| `tests/test_cli.c` | colonnes de `lister` et `afficher`, ports refusés, port pris, `surveiller` avec et sans tableau de bord, `tableau` à côté d'une surveillance |
| `tests/test_serveur.c` | `serveur_attendre` (durée, requêtes servies pendant l'attente) |
| `tests/test_bout_en_bout.c` | fixtures → intake → orchestrateur → base → API, puis le vrai serveur avec le client mongoose |
| `tests/test_agents_ia.c` | (phase 4) intake → orchestrateur avec les agents → base → API, contre le faux llama-server : réponse invalide, serveur arrêté, injection cachée, « DS … le 3 décembre à 9h, amphi A », cache, accord, règle très sûre, réglages `ia_*`, `--sans-ia`, SUSPECT retenu, `.ics` et texte, annulations (`.ics` et texte), titres masqués, réception après l'an 9999, sentinelle, coût du branchement sans IA |

Les invitations de `tests/fixtures/invitations/` (voir son README) suivent un examen : convocation
Outlook, report, annulation d'un autre expéditeur (ignorée), annulation usurpée avec une pièce
exécutable (quarantaine, ignorée), vraie annulation, puis une échéance d'une journée. Deux témoins
montrent que les annulations ignorées le sont bien à cause de l'expéditeur et du statut SUSPECT.

## 9. Ce qui reste

- L'interface (`index.html`, `app.js`, `style.css`) est écrite à part (branche `p3-ui`) sur ce
  contrat.
- Phase 4 : agents b, c, e, f branchés sur `CrochetsAgents` (`agents_ia.c`). Reste : le nom du
  modèle dans la clé du cache (aujourd'hui vide), une mesure sur un vrai llama-server.
- Phase 5 : page de réglages (règles, noms protégés, expéditeurs connus), calendrier complet.
