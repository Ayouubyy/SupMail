# Activer la capture SupMail dans Outlook

La macro `SupMailCapture` enregistre chaque e-mail reçu dans
`%LOCALAPPDATA%\SupMail\depot\`, au format `.eml`. Elle ne fait que **lire** Outlook :
elle ne déplace, ne supprime et ne modifie aucun message.

Il faut environ 10 minutes, une seule fois.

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
4. Collez-y tout le contenu de `capture\ThisOutlookSession.txt`.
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

## 6. Tester

1. Envoyez-vous un e-mail (par exemple avec une pièce jointe PDF et un objet accentué).
2. Dès qu'il arrive, ouvrez **Win+R**, collez `%LOCALAPPDATA%\SupMail\depot` et validez :
   un fichier `AAAAMMJJ-HHMMSS-xxxxxxxx.eml` doit être là.
3. Vérifiez son contenu :
   ```
   supmail analyser "%LOCALAPPDATA%\SupMail\depot\<nom du fichier>.eml"
   ```
   L'expéditeur, l'objet, le début du texte et les pièces jointes doivent être corrects.
4. Lancez `supmail surveiller` : les fichiers du dépôt sont enregistrés puis retirés du dossier.

## Exporter des e-mails déjà reçus

Pour l'historique, ou pour des e-mails arrivés pendant qu'Outlook était fermé :
sélectionnez-les dans Outlook, appuyez sur **Alt+F8**, choisissez **SupMail_ExporterSelection**,
puis **Exécuter**.

## Dépannage

- **Rien n'apparaît dans `depot`** : regardez `%LOCALAPPDATA%\SupMail\journal\capture.log`.
  S'il est vide ou absent, la macro ne tourne pas : vérifiez les étapes 3 à 5 (signature et
  paramètres des macros), puis redémarrez Outlook.
- **Les e-mails classés par une règle du serveur dans un autre dossier ne sont pas capturés** :
  Outlook ne signale que les arrivées dans la boîte de réception. Utilisez *Exporter la sélection*.
- **Un fichier `.tmp` reste dans `depot`** : la macro a été interrompue pendant l'écriture.
  Il peut être supprimé à la main ; SupMail ne le traite jamais.
- **Pièce jointe absente** : les pièces de plus de 25 Mo, les objets OLE et les liens ne sont pas
  exportés ; l'e-mail porte alors un en-tête `X-SupMail-PJ-Ignoree`.

## Désinstaller

1. **Alt+F11**, clic droit sur le module **SupMailCapture** > **Supprimer SupMailCapture…** (sans exporter).
2. Effacez le code collé dans **ThisOutlookSession**, puis **Ctrl+S**.
3. Redémarrez Outlook.
