# Activer la capture SupMail dans Outlook

La macro `SupMailCapture` enregistre chaque e-mail reçu dans
`%LOCALAPPDATA%\SupMail\depot\`, au format `.eml`. Elle ne fait que **lire** Outlook :
elle ne déplace, ne supprime et ne modifie aucun message, et ne change pas leur état lu / non lu.

Elle capture :

- chaque e-mail ou réunion qui arrive dans la boîte de réception pendant qu'Outlook est ouvert ;
- au démarrage d'Outlook, ceux qui sont arrivés dans la boîte de réception pendant qu'il était fermé
  (voir *Rattrapage au démarrage*) ;
- à la demande, les e-mails sélectionnés (voir *Exporter des e-mails déjà reçus*).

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
4. Collez-y tout le contenu de `capture\ThisOutlookSession.txt` : deux procédures,
   `Application_Startup` (rattrapage au démarrage) et `Application_NewMailEx` (e-mails qui arrivent).
   Si **ThisOutlookSession** contient déjà une procédure du même nom pour une autre macro, ajoutez
   les lignes SupMail dans celle-ci au lieu d'en créer une deuxième : Outlook refuse deux procédures
   du même nom (« Nom ambigu détecté »).
5. **Ctrl+S** pour enregistrer le projet.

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
   contient une ligne `rattrapage depuis … : 1 capture(s), …`.
5. Lancez `supmail surveiller` : les fichiers du dépôt sont enregistrés puis retirés du dossier.

## Mettre à jour la macro

À faire à chaque nouvelle version de `SupMailCapture.bas` ou de `ThisOutlookSession.txt`.

1. Dans Outlook, **Alt+F11**.
2. Clic droit sur le module **SupMailCapture** > **Supprimer SupMailCapture…**, puis **Non**
   (inutile de l'exporter).
3. Menu **Fichier > Importer un fichier…**, choisissez la nouvelle version de
   `capture\SupMailCapture.bas`.
4. Double-cliquez sur **ThisOutlookSession** et remplacez tout le code SupMail par le contenu de
   `capture\ThisOutlookSession.txt` : il contient maintenant aussi `Application_Startup`.
5. Signez de nouveau : modifier le code retire la signature. Menu **Outils > Signature électronique…**,
   **Choisir…**, `SupMail (local)`, **OK** (le certificat existe déjà : pas besoin de `SELFCERT.EXE`).
6. **Ctrl+S**, fermez complètement Outlook et relancez-le. Si l'avertissement de sécurité revient,
   choisissez de nouveau **Faire confiance à tous les documents de cet éditeur**.
7. Refaites les tests de l'étape 6.

## Rattrapage au démarrage

`NewMailEx` ne signale que les e-mails qui arrivent pendant qu'Outlook est ouvert. Pour les autres :

- après chaque capture réussie, la macro note dans `journal\derniere-capture.txt` l'heure de réception
  (UTC) de l'e-mail capturé le plus récent ;
- au démarrage d'Outlook, elle exporte les éléments de la boîte de réception reçus depuis cette heure,
  moins 10 minutes, du plus ancien au plus récent. Ceux qui avaient déjà été capturés sont reconnus
  comme doublons par `supmail` et retirés du dépôt ;
- la première fois (fichier absent), elle note seulement l'heure actuelle et n'exporte rien.

Après une longue absence, Outlook peut rester occupé un moment au démarrage, le temps de l'export.
S'il est fermé avant la fin, le rattrapage reprend au démarrage suivant. Pour le relancer à la main :
**Alt+F8**, **SupMail_Rattraper**, **Exécuter**. Pour repartir de l'heure actuelle, supprimez
`derniere-capture.txt`.

Seule la boîte de réception est rattrapée. Le courrier indésirable et les dossiers remplis par une
règle du serveur passent par *Exporter la sélection*.

## Exporter des e-mails déjà reçus

Pour l'historique, pour un autre dossier que la boîte de réception, ou pour des e-mails arrivés avant
le premier démarrage avec la macro : sélectionnez-les dans Outlook, appuyez sur **Alt+F8**, choisissez
**SupMail_ExporterSelection**, puis **Exécuter**.

`capture.log` reçoit alors `exporter la selection : N capture(s), N ignore(s), N echec(s)`.
Les éléments ignorés ne sont ni des e-mails ni des réunions (accusés de lecture, rapports de remise…).
Pour un échec, la ligne `erreur …` juste au-dessus donne le numéro d'erreur et l'étape.

## Vérifications à faire une fois

Ces cas ne se testent que dans Outlook. Ouvrez chaque fichier capturé dans le Bloc-notes et lancez
`supmail analyser` dessus.

- **Réunion.** Demandez à une autre personne de vous inviter (un organisateur ne reçoit pas sa propre
  invitation), puis d'annuler la réunion. Les deux fichiers portent `X-SupMail-Type: reunion` et une
  pièce `invitation.ics`, annoncée en `text/calendar; method=REQUEST` pour l'invitation et
  `method=CANCEL` pour l'annulation. Votre calendrier n'est pas modifié par la macro.
- **E-mail transféré comme pièce jointe.** Dans Outlook, **Transférer comme pièce jointe** un e-mail
  vers vous-même : la pièce s'appelle `<objet de l'e-mail>.msg`, de type `application/vnd.ms-outlook`.
  C'est le format Outlook : `supmail` ne l'ouvre pas encore.
- **Image dans le texte.** Un e-mail HTML avec une image collée dans le texte : l'image est une
  pièce `en ligne` (dernier champ à `1` dans `analyser`) ; une pièce jointe ordinaire reste à `0`.
- **E-mail protégé** (IRM : « Ne pas transférer », « Confidentiel » ; ou chiffré S/MIME).
  La macro tourne depuis `ThisOutlookSession`, à qui Outlook fait confiance : **aucune fenêtre** ne
  doit s'ouvrir pendant la capture. Le fichier contient soit le texte (Outlook a pu le lire), soit
  seulement les en-têtes avec la ligne `X-SupMail-Corps: indisponible`. Si une fenêtre
  « Un programme tente d'accéder à des informations… » apparaît, choisissez **Refuser** et notez-le :
  cet e-mail est capturé sans son texte ou pas du tout, les autres ne sont pas touchés.

## Dépannage

- **Rien n'apparaît dans `depot`** : regardez `%LOCALAPPDATA%\SupMail\journal\capture.log`
  (UTF-8). S'il est vide ou absent, la macro ne tourne pas : vérifiez les étapes 3 à 5 (signature et
  paramètres des macros), puis redémarrez Outlook.
- **`capture.log` contient `erreur N (etape …, type …)`** : la capture de cet élément a échoué.
  La macro a retiré son fichier `.tmp` et ses copies de travail dans `%TEMP%\SupMail` ; le journal
  ne cite jamais l'objet ni l'expéditeur. Exportez l'e-mail de nouveau avec *Exporter la sélection*.
- **Les e-mails classés par une règle du serveur dans un autre dossier ne sont pas capturés** :
  Outlook ne signale que les arrivées dans la boîte de réception, et le rattrapage ne parcourt
  qu'elle. Utilisez *Exporter la sélection*.
- **Un fichier `.tmp` reste dans `depot`** : Outlook a été fermé ou bloqué pendant l'écriture.
  Il peut être supprimé à la main ; SupMail ne le traite jamais.
- **Pièce jointe absente** : les pièces de plus de 25 Mo, celles qui feraient dépasser 24 Mo environ
  au fichier complet, les objets OLE et les liens ne sont pas exportés ; l'e-mail porte alors un
  en-tête `X-SupMail-PJ-Ignoree`.
- **Expéditeur vide dans `supmail`** pour un e-mail interne : Outlook n'a pas donné les en-têtes
  Internet d'origine et aucune adresse SMTP n'a été trouvée pour l'expéditeur. Le fichier porte
  `X-SupMail-Expediteur: sans-adresse-smtp`, et `capture.log` le signale.

## Désinstaller

1. **Alt+F11**, clic droit sur le module **SupMailCapture** > **Supprimer SupMailCapture…** (sans exporter).
2. Effacez le code collé dans **ThisOutlookSession**, puis **Ctrl+S**.
3. Redémarrez Outlook.
4. Facultatif : supprimez `%LOCALAPPDATA%\SupMail\journal\derniere-capture.txt`.
