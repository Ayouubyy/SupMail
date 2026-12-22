# Activer la capture SupMail dans Outlook

La macro `SupMailCapture` enregistre chaque e-mail reçu dans
`%LOCALAPPDATA%\SupMail\depot\`, au format `.eml`. Elle ne fait que **lire** Outlook :
elle ne déplace, ne supprime et ne modifie aucun message, et ne change pas leur état lu / non lu.

Elle capture :

- chaque e-mail ou réunion qui arrive dans la boîte de réception pendant qu'Outlook est ouvert ;
- au démarrage d'Outlook, puis une seconde fois à la fin du premier envoi/réception, ceux qui sont
  arrivés dans la boîte de réception ou le courrier indésirable pendant qu'il était fermé
  (voir *Rattrapage au démarrage*) ;
- à la demande, les e-mails sélectionnés (voir *Exporter des e-mails déjà reçus*).

Un e-mail transféré « comme pièce jointe » est rouvert et réécrit lui aussi : `supmail` lit son texte
et ses pièces jointes.

Il faut environ 10 minutes, une seule fois.

> **Une version précédente de la macro est déjà installée ?** Suivez plutôt *Mettre à jour la macro*,
> plus bas : il faut réimporter le module, recoller `ThisOutlookSession` et signer de nouveau.

## 1. Vérifier que vous utilisez Outlook classique

Les macros VBA n'existent que dans **Outlook classique** (Microsoft 365 ou Office 2019 et plus).
Le « nouvel Outlook » et Outlook sur le web ne peuvent pas les exécuter.

- Outlook classique a un menu **Fichier** en haut à gauche.
- Si un interrupteur **Nouvel Outlook** est activé en haut à droite, désactivez-le.

Sans Outlook classique, utilisez l'import manuel : enregistrez vos e-mails en `.eml` depuis
Outlook sur le web, puis lancez `supmail importer <dossier>`.

## 2. Importer la macro

1. Dans Outlook, appuyez sur **Alt+F11** : l'éditeur Visual Basic s'ouvre.
2. Menu **Fichier > Importer un fichier…**, choisissez `capture\SupMailCapture.bas`.
   Un module **SupMailCapture** apparaît sous **Projet1 > Modules**.
3. Dans **Projet1 > Microsoft Outlook Objets**, double-cliquez sur **ThisOutlookSession**.
4. Collez-y tout le contenu de `capture\ThisOutlookSession.txt` : deux lignes `Private`, puis trois
   procédures, `Application_Startup` (rattrapage au démarrage), `supMailSynchro_SyncEnd` (rattrapage
   après le premier envoi/réception) et `Application_NewMailEx` (e-mails qui arrivent).
   - Les deux lignes `Private` doivent rester **en haut** de **ThisOutlookSession**, avant toute
     procédure (juste après `Option Explicit` s'il y en a un). Sinon l'éditeur affiche une erreur
     de compilation.
   - Si **ThisOutlookSession** contient déjà une procédure du même nom pour une autre macro, ajoutez
     les lignes SupMail dans celle-ci au lieu d'en créer une deuxième : Outlook refuse deux procédures
     du même nom (« Nom ambigu détecté »).
5. Menu **Débogage > Compiler Project1** : aucun message ne doit apparaître.
6. **Ctrl+S** pour enregistrer le projet.

## 3. Signer la macro

Outlook bloque les macros non signées. On crée un certificat personnel, valable sur ce PC uniquement.

1. Fermez l'éditeur VBA. Lancez
   `C:\Program Files\Microsoft Office\root\Office16\SELFCERT.EXE`
   (sur certaines installations : `C:\Program Files (x86)\Microsoft Office\root\Office16\`).
2. Nom du certificat : `SupMail (local)`, puis **OK**.
3. Rouvrez l'éditeur (**Alt+F11**), menu **Outils > Signature électronique…**,
   **Choisir…**, sélectionnez `SupMail (local)`, **OK**.
4. **Ctrl+S**.

## 4. Autoriser les macros signées

1. Dans Outlook : **Fichier > Options > Centre de gestion de la confidentialité >
   Paramètres du Centre de gestion de la confidentialité… > Paramètres des macros**.
2. Choisissez **Notifications pour les macros signées numériquement, toutes les autres macros sont désactivées**.
3. **OK**, **OK**.

## 5. Redémarrer Outlook

Fermez complètement Outlook puis relancez-le. Un avertissement de sécurité propose de faire confiance
à l'éditeur `SupMail (local)` : choisissez **Faire confiance à tous les documents de cet éditeur**.

Au premier démarrage, `journal\capture.log` reçoit la ligne
`rattrapage : premiere execution, point de depart note` : le rattrapage ne commence qu'au démarrage suivant.
Si la ligne se termine par `point de depart non enregistre`, la macro n'a pas pu écrire dans
`%LOCALAPPDATA%\SupMail\journal` : vérifiez que ce dossier est accessible, puis redémarrez Outlook.

## 6. Tester

1. Envoyez-vous un e-mail (par exemple avec une pièce jointe PDF et un objet accentué).
2. Dès qu'il arrive, ouvrez **Win+R**, collez `%LOCALAPPDATA%\SupMail\depot` et validez :
   un fichier `AAAAMMJJ-HHMMSS-xxxxxxxx.eml` doit être là (heure UTC de la capture, à la seconde).
3. Vérifiez son contenu :
   ```
   supmail analyser "%LOCALAPPDATA%\SupMail\depot\<nom du fichier>.eml"
   ```
   L'expéditeur, l'objet, le début du texte et les pièces jointes doivent être corrects.
   Ouvrez aussi le fichier dans le Bloc-notes : la ligne `X-SupMail-Recu:` donne l'heure d'arrivée
   (UTC) avec ses secondes, par exemple `18:39:17` et pas toujours `18:39:00`.
4. Fermez Outlook. Envoyez-vous un e-mail depuis un autre appareil (téléphone, Outlook sur le web),
   attendez qu'il soit arrivé, puis relancez Outlook : il apparaît dans `depot`, et `capture.log`
   contient une ligne `rattrapage depuis … : 1 capture(s), …` (au démarrage ou, une à deux minutes
   plus tard, après la première synchronisation).
5. Lancez `supmail surveiller` : les fichiers du dépôt sont enregistrés puis retirés du dossier.

## Mettre à jour la macro

À faire à chaque nouvelle version de `SupMailCapture.bas` ou de `ThisOutlookSession.txt`.

1. Dans Outlook, **Alt+F11**.
2. Clic droit sur le module **SupMailCapture** > **Supprimer SupMailCapture…**, puis **Non**
   (inutile de l'exporter).
3. Menu **Fichier > Importer un fichier…**, choisissez la nouvelle version de
   `capture\SupMailCapture.bas`.
4. Double-cliquez sur **ThisOutlookSession** et remplacez tout le code SupMail par le contenu de
   `capture\ThisOutlookSession.txt`. Il contient maintenant deux lignes `Private` à garder en haut du
   module et la procédure `supMailSynchro_SyncEnd` (étape 2.4).
5. Menu **Débogage > Compiler Project1** : aucun message ne doit apparaître.
6. Signez de nouveau : modifier le code retire la signature. Menu **Outils > Signature électronique…**,
   **Choisir…**, `SupMail (local)`, **OK** (le certificat existe déjà : pas besoin de `SELFCERT.EXE`).
7. **Ctrl+S**, fermez complètement Outlook et relancez-le. Si l'avertissement de sécurité revient,
   choisissez de nouveau **Faire confiance à tous les documents de cet éditeur**.
8. Refaites les tests de l'étape 6.

Une version précédente a pu écrire une date impossible (an 4500) dans `journal\derniere-capture.txt`,
ce qui arrêtait le rattrapage. La nouvelle version la refuse : `capture.log` reçoit alors
`rattrapage : point de depart invalide, point de depart note`, et le rattrapage repart de l'heure
actuelle. Les e-mails reçus Outlook fermé avant cette mise à jour s'exportent avec
*Exporter des e-mails déjà reçus*.

### Changements de la version actuelle

Seul `SupMailCapture.bas` change : il faut le **réimporter** et le **signer de nouveau** (étapes 1 à 3
et 5 à 8 ci-dessus). `ThisOutlookSession.txt` n'a pas changé : l'étape 4 n'est utile que si votre
**ThisOutlookSession** n'a pas encore la procédure `supMailSynchro_SyncEnd`. Le format des fichiers
`.eml` ne change pas.

- **Copies de travail dans le dossier de SupMail.** Pendant une capture, les pièces jointes, les
  e-mails transférés comme pièce jointe et les invitations sont copiés dans
  `%LOCALAPPDATA%\SupMail\tmp` au lieu de `%TEMP%\SupMail` : toutes les données restent dans un seul
  dossier. `supmail` ne lit pas `tmp` (il ne lit que `depot`). L'ancien dossier `%TEMP%\SupMail`
  peut garder des copies d'e-mails laissées par l'ancienne version : le rattrapage au démarrage
  d'Outlook y efface encore les copies de plus d'un jour, mais **supprimez ce dossier** vous-même
  une fois Outlook fermé, il ne sert plus.
- **En-têtes d'origine précédés de lignes blanches ou d'une bannière** (« Microsoft Mail Internet
  Headers Version 2.0 », Exchange sur site, fichiers PST) : le fichier commence maintenant toujours
  par un champ d'en-tête ; une ligne blanche ou un morceau de ligne placé avant le premier champ est
  retiré.

Tests après la mise à jour, en plus de ceux de l'étape 6 :

1. Envoyez-vous un e-mail avec une pièce jointe PDF. Une fois capturé, `%LOCALAPPDATA%\SupMail\tmp`
   existe et est vide, et `%TEMP%\SupMail` n'a pas été recréé (s'il avait été supprimé).
2. Ouvrez le fichier capturé dans le Bloc-notes : la première ligne est un champ (`Received:`,
   `From:`…), jamais une ligne vide ou qui commence par un espace. `supmail analyser` donne
   `resultat: SM_OK`. Si vous avez un PST ou un compte Exchange sur site, faites de même avec un
   e-mail de ce compte (*Exporter la sélection*).
3. Refaites le test **Erreur pendant une capture** de *À vérifier dans Outlook* : après l'erreur,
   `%LOCALAPPDATA%\SupMail\tmp` ne garde aucune copie.

## Rattrapage au démarrage

`NewMailEx` ne signale que les e-mails qui arrivent pendant qu'Outlook est ouvert, et pas toujours
ceux qu'une synchronisation copie d'un coup sur le PC. Pour les autres :

- le **point de départ** du rattrapage est noté dans `journal\derniere-capture.txt` (heure UTC) ;
- au démarrage d'Outlook, la macro exporte les éléments de la boîte de réception et du courrier
  indésirable reçus depuis ce point de départ, moins 10 minutes. Ceux qui avaient déjà été capturés
  sont reconnus comme doublons par `supmail` et retirés du dépôt ;
- en mode Exchange mis en cache (le cas d'Exchange Online), les e-mails arrivés Outlook fermé ne sont
  souvent copiés sur le PC qu'après le démarrage : le rattrapage est donc refait une fois, à la fin
  du premier envoi/réception ;
- le point de départ n'avance qu'à la fin d'un rattrapage complet, jusqu'à l'heure de réception la
  plus récente qu'il a vue. Une capture faite par `NewMailEx` ne le déplace pas : un e-mail
  qu'aucun rattrapage n'a encore vu n'est jamais sauté ;
- la première fois (fichier absent), elle note seulement l'heure actuelle et n'exporte rien.

Conséquences :

- Après une longue absence, Outlook peut rester occupé un moment au démarrage, le temps de l'export.
  S'il est fermé avant la fin, le rattrapage reprend au démarrage suivant depuis le même point.
- Si Outlook est resté ouvert plusieurs jours, le rattrapage du démarrage suivant réexporte les
  e-mails de cette période : ce sont des doublons, retirés par `supmail`.
- Après une mise en veille, un e-mail que `NewMailEx` n'a pas signalé est exporté au prochain
  rattrapage (prochain démarrage d'Outlook). Pour ne pas attendre : **Alt+F8**, **SupMail_Rattraper**,
  **Exécuter**.
- Si tous les éléments d'un rattrapage échouent (dépôt inaccessible, disque plein), le point de
  départ ne bouge pas et le rattrapage suivant les retente. Un échec isolé est noté dans
  `capture.log` : exportez l'e-mail avec *Exporter la sélection*.

Pour relancer le rattrapage à la main : **Alt+F8**, **SupMail_Rattraper**, **Exécuter**. Pour repartir
de l'heure actuelle, supprimez `derniere-capture.txt`.

Les dossiers remplis par une règle du serveur (autres que le courrier indésirable) ne sont pas
rattrapés : ils passent par *Exporter la sélection*.

## Exporter des e-mails déjà reçus

Pour l'historique, pour un autre dossier que la boîte de réception, ou pour des e-mails arrivés avant
le premier démarrage avec la macro : sélectionnez-les dans Outlook, appuyez sur **Alt+F8**, choisissez
**SupMail_ExporterSelection**, puis **Exécuter**.

`capture.log` reçoit alors `exporter la selection : N capture(s), N ignore(s), N echec(s)`.
Les éléments ignorés ne sont ni des e-mails ni des réunions (accusés de lecture, rapports de remise…).
Pour un échec, la ligne `erreur …` juste au-dessus donne le numéro d'erreur et l'étape.

Un brouillon ou un élément jamais envoyé n'a pas de date pour Outlook : son fichier n'a ni ligne
`Date:` reconstruite ni `X-SupMail-Recu:`, et `supmail` prend l'heure de traitement.

## À vérifier dans Outlook

Ces points sont écrits dans la macro mais **pas encore vérifiés** dans un vrai Outlook : ils ne se
testent que là. Pour chacun, ouvrez le fichier capturé dans le Bloc-notes, lancez `supmail analyser`
dessus, et notez le résultat (date, version d'Outlook) dans le suivi du projet, sous l'identifiant
indiqué entre parenthèses. Tant que ce n'est pas fait, le point reste ouvert.

- **Heure à la seconde** (PH1-macro-heure-minute). Capturez deux e-mails reçus dans la même minute :
  leurs lignes `X-SupMail-Recu:` ont des secondes différentes, et les noms de fichier suivent l'ordre
  d'arrivée.
- **Réunion, puis annulation** (PH1-macro-annulation-reunion). Demandez à une autre personne de vous
  inviter (un organisateur ne reçoit pas sa propre invitation), puis d'annuler la réunion. Les deux
  fichiers portent `X-SupMail-Type: reunion` et une pièce `invitation.ics`, annoncée en
  `text/calendar; method=REQUEST` pour l'invitation et `method=CANCEL` pour l'annulation. Notez aussi
  la ligne `METHOD:` écrite dans le fichier `.ics` : elle peut différer, c'est l'annonce du
  `Content-Type` qui fait foi. Votre calendrier n'est pas modifié par la macro.
- **E-mail transféré comme pièce jointe** (PH1-macro-element-inclus). Dans Outlook, **Transférer
  comme pièce jointe** un e-mail qui a lui-même une pièce jointe (un PDF), vers vous-même. La pièce
  s'appelle `<objet de l'e-mail>.eml`, de type `message/rfc822` ; `supmail analyser` montre son texte
  (ligne `texte_inclus_debut`) et sa pièce, nommée `<objet de l'e-mail>.eml/<nom du PDF>`. Si
  `capture.log` contient `element joint garde en .msg`, la macro n'a pas pu le rouvrir : la pièce est
  alors un `.msg` en `application/vnd.ms-outlook`, que `supmail` n'ouvre pas. Aucune fenêtre ne doit
  s'ouvrir, et rien ne doit apparaître dans vos dossiers Outlook (brouillons compris).
- **Image dans le texte** (PH1-macro-inline-cid). Un e-mail HTML avec une image collée dans le texte :
  l'image est une pièce `en ligne` (dernier champ à `1` dans `analyser`) ; une pièce jointe ordinaire
  reste à `0`.
- **E-mail protégé** (PH1-macro-irm-guard ; IRM : « Ne pas transférer », « Confidentiel » ; ou chiffré
  S/MIME), reçu directement puis transféré comme pièce jointe. La macro tourne depuis
  `ThisOutlookSession`, à qui Outlook fait confiance : **aucune fenêtre** ne doit s'ouvrir pendant la
  capture. Le fichier contient soit le texte (Outlook a pu le lire), soit seulement les en-têtes avec
  la ligne `X-SupMail-Corps: indisponible`. Si une fenêtre « Un programme tente d'accéder à des
  informations… » ou une demande de mot de passe apparaît, choisissez **Refuser** / **Annuler** et
  notez-le : cet e-mail est capturé sans son texte ou pas du tout, les autres ne sont pas touchés.
- **Rattrapage après la synchronisation** (PH1-capture-hors-boite). Test 4 de l'étape 6 avec un
  compte Exchange Online : `capture.log` doit montrer un deuxième `rattrapage depuis …` après le
  démarrage, et l'e-mail envoyé Outlook fermé doit être dans `depot`. Recommencez avec un e-mail
  classé en **Courrier indésirable** (marquez l'expéditeur comme indésirable depuis un autre appareil).
- **Erreur pendant une capture** (PH1-macro-gestion-erreur). Outlook ouvert et `supmail surveiller`
  arrêté, renommez `%LOCALAPPDATA%\SupMail\depot` en `depot-essai` et créez à sa place un fichier vide
  nommé `depot` (sans extension). Envoyez-vous un e-mail : `capture.log` reçoit `erreur … (etape
  enregistrement, type MailItem)`, aucune fenêtre ne s'ouvre et `%LOCALAPPDATA%\SupMail\tmp` ne garde
  aucune copie. Supprimez le fichier `depot`, renommez `depot-essai` en `depot`, puis lancez
  **SupMail_Rattraper** (Alt+F8) : l'e-mail est exporté, car une capture ratée ne déplace pas le
  point de départ.
- **Pièces jointes de plus de 25 Mo au total** (PH1-macro-budget-pj). Le fichier reste sous 25 Mo,
  porte `X-SupMail-PJ-Ignoree: …; raison=taille` pour les pièces non exportées, et `supmail` l'enregistre.

## Dépannage

- **Rien n'apparaît dans `depot`** : regardez `%LOCALAPPDATA%\SupMail\journal\capture.log`
  (UTF-8). S'il est vide ou absent, la macro ne tourne pas : vérifiez les étapes 3 à 5 (signature et
  paramètres des macros), puis redémarrez Outlook.
- **`capture.log` contient `erreur N (etape …, type …)`** : la capture de cet élément a échoué.
  La macro a retiré son fichier `.tmp` et ses copies de travail dans `tmp` ; le journal
  ne cite jamais l'objet ni l'expéditeur. Exportez l'e-mail de nouveau avec *Exporter la sélection*.
- **`capture.log` contient `element joint garde en .msg (…)`** : un élément Outlook joint n'a pas pu
  être rouvert et réécrit ; il est joint tel quel au format Outlook (`.msg`), sans que `supmail` lise
  son contenu. L'e-mail lui-même est capturé.
- **`capture.log` contient `rattrapage : courrier indesirable illisible (erreur N)`** : ce compte n'a
  pas de dossier Courrier indésirable accessible ; la boîte de réception est quand même rattrapée.
- **Les e-mails classés par une règle du serveur dans un autre dossier ne sont pas capturés** :
  Outlook ne signale que les arrivées dans la boîte de réception, et le rattrapage ne parcourt
  qu'elle et le courrier indésirable. Utilisez *Exporter la sélection*.
- **Un fichier `.tmp` reste dans `depot`** : Outlook a été fermé ou bloqué pendant l'écriture.
  Il peut être supprimé à la main ; SupMail ne le traite jamais.
- **Pièce jointe absente** : les pièces de plus de 25 Mo, celles qui feraient dépasser 24 Mo environ
  au fichier complet, les objets OLE et les liens ne sont pas exportés ; l'e-mail porte alors un
  en-tête `X-SupMail-PJ-Ignoree`.
- **Expéditeur vide dans `supmail`** pour un e-mail interne : Outlook n'a pas donné les en-têtes
  Internet d'origine et aucune adresse SMTP n'a été trouvée pour l'expéditeur. Le fichier porte
  `X-SupMail-Expediteur: sans-adresse-smtp`, et `capture.log` le signale.
- **Destinataires incomplets** pour un e-mail interne envoyé à une très longue liste : les lignes
  `To:` et `Cc:` reconstruites s'arrêtent à 200 adresses ou 16 Ko chacune, et le fichier porte
  `X-SupMail-Destinataires: tronques`.

## Contrôle statique (pour qui modifie la macro)

La macro ne doit jamais enregistrer, supprimer ni déplacer un élément Outlook, ouvrir une boîte de
dialogue ou changer l'état lu / non lu. Avant chaque commit qui touche `SupMailCapture.bas`, ces
commandes (Git Bash, à la racine du dépôt) ne doivent rien afficher :

```
grep -n -i -E 'MsgBox|CallByName|\.Save\b|\.(Delete|Move)\b|UnRead *=' capture/SupMailCapture.bas
tr -d '\000-\177' < capture/SupMailCapture.bas | wc -c     # doit afficher 0 (ASCII pur)
[ "$(tr -dc '\r' < capture/SupMailCapture.bas | wc -c)" = "$(wc -l < capture/SupMailCapture.bas)" ] \
  || echo "fins de ligne LF"                                # fins de ligne CRLF
```

(Le `grep` de Git pour Windows ignore les retours chariot : `grep -L $'\r'` affichait le nom du
fichier même en CRLF. Le comptage par `tr` ci-dessus ne dépend pas de `grep`.)

Les fonctions qui n'ont pas besoin d'Outlook (nettoyage des en-têtes, heure UTC à la seconde, dates,
type selon l'extension, noms des éléments joints, adresses, dossier des copies de travail et
effacement des vieilles copies, y compris dans l'ancien `%TEMP%\SupMail`, fichiers et journal sous un chemin dont le nom sort de la page de code ANSI) se vérifient sans Outlook. Dans
PowerShell, à la racine du dépôt :

```
powershell -ExecutionPolicy Bypass -File tests\macro\verifier-macro.ps1
```

Le script copie ces fonctions depuis `SupMailCapture.bas`, les adapte à VBScript et les exécute avec
`cscript` : la dernière ligne doit être `verifier-macro : OK (… verifications)`. Il ne touche ni à
Outlook ni à vos données (le dossier de données est simulé dans un dossier temporaire). Si `cscript`
est absent (VBScript désactivé sur ce Windows), il le dit et ne vérifie rien. Pour une nouvelle
fonction pure, ajoutez son nom à `$noms` et ses cas dans le script.

`\.(Delete|Move)\b` laisse passer `DeleteFile` de FileSystemObject (copies de travail sur le disque)
et refuse `.Delete` ou `.Move` sur un élément. `CallByName` est refusé, car il permettrait d'appeler
ces méthodes sans les écrire en clair. Un élément joint rouvert par `OpenSharedItem` est fermé par
`.Close` avec `olDiscard`, jamais enregistré.

## Désinstaller

1. **Alt+F11**, clic droit sur le module **SupMailCapture** > **Supprimer SupMailCapture…** (sans exporter).
2. Effacez le code collé dans **ThisOutlookSession** (les deux lignes `Private` comprises), puis **Ctrl+S**.
3. Redémarrez Outlook.
4. Facultatif : supprimez `%LOCALAPPDATA%\SupMail\journal\derniere-capture.txt`.
5. Supprimez `%LOCALAPPDATA%\SupMail\tmp` et, s'il existe encore, `%TEMP%\SupMail` (copies de travail
   de la macro : elles peuvent contenir des e-mails entiers).
