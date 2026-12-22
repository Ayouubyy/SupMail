# SupMail — phase 5, côté serveur : calendrier, règles apprises, réglages

Branche `p5-serveur`. Couvre §10.2, §10.3, F13, F16 et F18 pour le C : stockage, API, CLI et
surveillance. Les pages (calendrier, réglages, cartes du tableau de bord) sont dans `src/web/static/`
(branche `p5-ui`) ; la lecture de `ia_active` et `ia_url` par l'orchestrateur est dans la branche
`p4-integ`.

## 1. Schéma v4

Migration `{4, SCHEMA_V4, completer_v4}` dans `stockage_sqlite.c`, dans la même transaction que les
autres étapes :

- `regles.proposee INTEGER NOT NULL DEFAULT 0 CHECK (proposee IN (0, 1))` : une règle proposée
  (F16) attend la réponse de l'étudiant ; elle est inactive (`active = 0`) ;
- `idx_emails_reception` sur `emails(date_reception)` : résumé du jour et compteurs par jour.

`tests/test_stockage.c` garde un schéma v3 figé (`SCHEMA_V3_PHASE3`) et vérifie qu'une base v3
passe en v4 sans rien perdre. Une base d'une version future est toujours refusée.

Les réglages restent des paires clé → texte dans la table `reglages` (v2).
`stockage_ecrire_reglages` en écrit plusieurs en une transaction (une valeur NULL supprime la clé).

## 2. Règles apprises (F16)

Dans la transaction de `stockage_corriger_categorie`, après la correction :

1. rien pour une nouvelle catégorie SUSPECT ou INCONNU, ni pour un e-mail marqué suspect par le
   pare-feu (son adresse peut être usurpée), ni pour une adresse illisible (un seul `@`, aucun
   blanc ni contrôle, 254 octets au plus) ;
2. on compte les e-mails du même expéditeur (adresse, casse ignorée) que l'étudiant a fait passer à
   cette catégorie : une correction qui change vraiment la catégorie et qu'il n'a pas défaite
   depuis (la dernière correction de l'e-mail compte) ;
3. au `STOCKAGE_SEUIL_APPRENTISSAGE`-ième (3), une règle `expediteur → catégorie` est insérée
   (origine `apprise`, `active = 0`, `proposee = 1`, adresse en minuscules), sauf si une règle
   identique existe (casse ignorée) ou si l'étudiant l'a refusée.

**Refus.** `stockage_refuser_regle` supprime la proposition et ajoute `CATEGORIE adresse` au
réglage `regles_refusees`, une ligne par refus, en une transaction. La recherche se fait sur la
ligne entière (`instr(char(10) || valeur || char(10), …)`) : `CLUB a@b.tn` ne bloque pas
`CLUB xa@b.tn`.

**Acceptation.** `stockage_activer_regle` : `active = 1`, `proposee = 0`. Toute modification
d'une proposition vaut réponse (`proposee = 0`) ; une valeur ou une catégorie changée la rend
`manuelle`.

**Une règle expediteur active par adresse** (revue p5-serveur). Ajouter, activer ou modifier une
règle `expediteur` qui reste active désactive, dans la même transaction, les autres règles
`expediteur` actives de la même adresse (casse ignorée). Sinon une règle apprise X → C2 acceptée à
côté de X → C1 (souvent la cause des corrections) ne servait jamais : même score, et la catégorie
la première dans l'énumération l'emportait. L'interface relit `GET /api/regles` après ces actions.

**Application.** L'orchestrateur relit les règles actives à chaque e-mail (`stockage_lister_regles`) ;
une règle activée sert dès l'e-mail suivant, et `regles.utilisations` augmente pour chaque règle
qui a donné des points à la catégorie retenue. Décision R9 : une règle ne décide jamais SUSPECT ;
l'API refuse SUSPECT comme catégorie de règle.

## 3. Événements

- `stockage_evenements_plage(debut, fin)` : ceux qui chevauchent `[debut, fin)` (fin exclue ; un
  événement sans fin compte si son début est dans la plage), annulés et retenus compris, au plus
  `STOCKAGE_PLAGE_MAX` (5 000).
- `stockage_modifier_evenement` : titre, lieu, début, fin, journée et priorité remplacés, source
  `utilisateur`. `version_plus_recente` traite un événement actif de source `utilisateur` (même clé,
  même expéditeur) comme plus récent que toute mise à jour de l'invitation : celle-ci est
  enregistrée annulée. Une annulation (METHOD:CANCEL) du même expéditeur l'annule en revanche
  (revue p5-serveur : un examen annulé ne doit pas rester au calendrier ni dans l'export).
- `stockage_evenements_actifs` alimente l'export.

## 4. Export .ics (F13, `src/agents/export_ics.c`)

Écrit à la main (RFC 5545) : `VCALENDAR` (`VERSION:2.0`, `PRODID:-//SupMail//SupMail//FR`,
`CALSCALE:GREGORIAN`, `METHOD:PUBLISH`), un `VEVENT` par événement actif : `UID:<id>@supmail.local`
(stable), `DTSTAMP`, `DTSTART`/`DTEND` en UTC (`…Z`), ou `VALUE=DATE` pour une journée entière (jour
de Tunis ; `DTEND` = lendemain du dernier jour), `SUMMARY`, `LOCATION`, et pour un examen ou un
devoir un `VALARM` d'affichage la veille (`TRIGGER:-P1D`). Textes échappés (`\\`, `\;`, `\,`,
`\n`), lignes en CRLF pliées à 75 octets sans couper un caractère UTF-8. Un événement hors de 1970–9999
est ignoré. Le test relit la sortie avec le lecteur `.ics` de SupMail (`ics_analyser`).

## 5. Réglages (`src/intake/reglages.c`)

Un seul chargeur, `reglages_charger_securite`, remplit `ConfigSecurite` (défauts du cahier des
charges, listes de l'expéditeur, seuils réglés). `reglages_brancher` le branche sur
`ContexteIntake.avant_passe` : la surveillance relit les seuils avant chaque passe et garde les
précédents si la lecture échoue (journal : « réglages illisibles, seuils précédents gardés »).

| Clé | Bornes | Défaut |
|---|---|---|
| `taille_email_max_mo` | 1 à 100 Mio | 25 |
| `taille_pj_max_mo` | 1 à 80 Mio | 20 |
| `nb_pj_max` | 1 à 80 | 20 |
| `ratio_max` | 10 à 400 | 100 |
| `debit_max` | 1 à 200 par minute | 50 |

Maximum : 4 fois la valeur du cahier des charges ; aucun minimum à zéro. Une valeur abîmée en base
vaut le défaut. `ia_active` est écrit `1` ou `0` (absent : 1) ; `ia_url` n'accepte que
`http://127.0.0.1:<port>` ou `http://localhost:<port>` (port 1 à 65535) : les e-mails ne quittent
pas la machine. Chemins : absolus (`X:\`, `X:/` ou `/`, pas de chemin réseau `\\` ou `//`), UTF-8
valide, 260 points de code au plus, sans contrôle ni caractère invisible ; `modele_gguf` finit par
`.gguf`. L'existence n'est pas vérifiée.

**Dossier de dépôt.** `ContexteIntake.dossier_depot` (NULL : `<données>/depot`) sert à la passe et
au traitement. `surveiller` le lit au démarrage seulement (`redemarrage_requis`), le crée s'il
manque, et `intake_verifier_depot` vérifie par une sonde (`.sonde-xxxxxxxx.tmp`, qu'une passe
ignore) qu'un fichier peut en partir vers `quarantaine/` par un simple renommage. Un dossier d'un
autre disque est refusé avec un message en français : sinon chaque mise en quarantaine échouerait
et serait réessayée sans fin. Le dossier de données lui-même, `traites/`, `quarantaine/`,
`journal/` et leurs sous-dossiers sont refusés aussi (`intake_depot_hors_supmail`, revue
p5-serveur) : chaque copie gardée y serait relue, prise pour un doublon et supprimée. La
comparaison passe par le système de fichiers (un témoin `.temoin-xxxxxxxx-N.tmp` posé un instant
dans chacun de ces dossiers est cherché dans le dépôt et ses parents) : casse de Windows, liens et
`..` compris. `POST /api/reglages` refuse aussi ce cas (400) quand l'API connaît le dossier de
données (`ContexteApi.dossier_donnees`, posé par la CLI). `importer` garde `<données>/depot` ; une
surveillance qui lit un dossier réglé l'écrit dans le verrou (`surveiller:depot-regle`), et
`importer` retire alors ses copies (elle ne les verrait jamais) avec un message d'erreur.

## 6. API (`src/web/api.c`)

Le contrat complet est en tête de `src/web/api.h`. Choix :

- **Erreurs de champ** : 400 `{"erreur","champ"}`. Le nom renvoyé est la clé reçue si c'est un
  identifiant ASCII court, sinon `corps` (jamais d'octets arbitraires dans la réponse). Une clé
  inconnue est une erreur (pas ignorée) ; une clé répétée dans `POST /api/reglages` aussi.
- **Doublon** : 409 (`POST /api/regles`, `POST /api/regle/<id>`) ; refuser une règle qui n'est pas
  une proposition : 409.
- **Textes** (titre, lieu) : 160 points de code au plus, UTF-8 valide, aucun contrôle, caractère
  invisible (`garde_fou_caractere_interdit`) ni séparateur de ligne U+2028/U+2029 ; un titre a au
  moins un caractère visible ; un lieu vide efface le lieu.
- **Dates** : formes de `garde_fou_date_iso` (date seule, heure avec ou sans fuseau, Tunis par
  défaut), à `GARDE_ECART_MAX` (366 jours) au plus de maintenant. Une date seule en `debut` donne
  une journée entière (sauf `journee` donné) ; en `fin`, le jour est compris (fin exclue au
  lendemain, comme un `DTEND`). `fin` doit suivre `debut` ; l'erreur désigne `fin` si elle a été
  envoyée, sinon `debut`.
- **Mot-clé** de règle : sans espace au bord, 2 à 64 points de code, et au plus 128 octets et 12
  mots, sinon le classificateur l'ignorerait sans le dire (`REGLES_MOT_CLE_OCTETS`,
  `REGLES_MOT_CLE_MOTS_MAX`). Adresse et domaine sont mis en minuscules ; un domaine a au moins
  deux étiquettes `[a-z0-9-]`.
- **Résumé du jour** : les nouveautés sont les e-mails reçus ce jour de Tunis (décision : le
  contrat de la phase 5 remplace « depuis le dernier résumé » de l'inventaire ; « depuis la
  dernière visite » reste le bloc Nouveautés). Les échéances sont les examens et devoirs actifs
  pas encore terminés qui commencent dans les 7 jours, triés par priorité puis début ; la priorité
  est vue à maintenant si c'est ce jour-là, sinon à minuit.
- **`GET /api/regles`** ne rend pas les propositions : elles sont dans `regles_proposees` du
  tableau, avec leur nombre de corrections.
- **Calendrier** : `GET /api/calendrier.ics` répond `text/calendar; charset=utf-8` en pièce jointe
  `supmail.ics`. Pour cela, `GestionnaireApi` reçoit `EntetesReponse *entetes` (type et nom de
  fichier, NULL pour le JSON) ; le serveur valide les deux (type ASCII imprimable de 128 octets au
  plus, nom `[A-Za-z0-9._-]` de 64 octets au plus) et répond 500 sinon.
- **Journal** : « événement N modifié par l'étudiant », « règle N ajoutée/modifiée/activée/
  supprimée/refusée », « réglage modifié : <clé> » ; jamais de valeur, d'adresse ni de chemin.

## 7. CLI

- `exporter-ics <fichier>` : même export que l'API, écrit par `pf_ecrire_fichier`.
- `resume [--jour AAAA-MM-JJ]` : appelle `api_gerer` (`GET /api/resume`) sur la même base et
  affiche la réponse ; tout texte venu d'un e-mail passe par `util/terminal.h`.
- `reclasser` : lit par lots de 200 les e-mails sans classement (`stockage_non_classes`), les classe
  avec les règles actives (`regles_classer_detail`) depuis l'objet, l'expéditeur et l'extrait
  enregistrés, et écrit le classement en une transaction (`stockage_classer` : source `regle`,
  utilisations des règles qui ont servi). Statut : `a_verifier` si l'e-mail est suspect, classé
  SUSPECT ou sous `DECISION_SEUIL` (0,6), sinon `traite` ; `quarantaine` et `a_verifier` restent. Un
  e-mail classé entre-temps par une surveillance (`SM_ERR_DOUBLON`) est passé.

## 8. Limites connues

- Le décompte des mots d'un mot-clé suit les suites de lettres ASCII, de chiffres et d'octets non
  ASCII ; le classificateur coupe aussi sur la ponctuation non ASCII. Un mot-clé accepté peut donc,
  rarement, être ignoré par le classificateur (plus de 12 jetons).
- `modele_gguf` est seulement gardé : SupMail ne lance pas `llama-server` (voir `scripts/`).
- La macro Outlook écrit toujours dans `<DOSSIER_DONNEES>\depot`.
- Les seuils de taille totale décompressée, de nombre de fichiers et d'imbrication des archives
  restent ceux du programme (hors du contrat de la phase 5).
