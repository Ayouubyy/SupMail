# Décisions de revue (R1 à R12)

Ces décisions ont été prises pendant les revues de code des phases 2 à 6, quand une remarque
laissait le choix entre deux comportements. Elles valent pour tout le projet : le code et les tests
les citent (« décision R7 »), et une modification qui les contredit doit d'abord changer ce
fichier. Chacune donne la règle, sa raison et ce qu'elle coûte si elle se révèle fausse.

Le rapport technique les résume dans son tableau du §4.2
([rapport-technique.md](rapport/rapport-technique.md#42-décisions-de-revue-r1-à-r12)). Les
remarques mineures laissées de côté sont les lignes `PH1-*` et « skipped » de
l'[inventaire](superpowers/specs/2026-12-03-inventaire-reste-a-faire.md).

## R1 — Exécutables dans une archive (pièces jointes, §7.2)

**Décision.** La gravité haute reste pour : un exécutable ou un script à la racine d'une archive ;
tout exécutable ou script dans une archive de 3 entrées ou moins ; une double extension ; un
caractère de direction (RLO, bidi) ; un nom Unicode différent du nom principal ; du contenu MZ
n'importe où, **sauf** sous un dossier de compilation ou de dépendances (`bin/`, `obj/`, `build/`,
`Debug/`, `Release/`, `target/`, `dist/`, `out/`, `venv/`, `.venv/`, `node_modules/`,
`__pycache__/`, `.git/`) dans une archive de plus de 3 entrées. Un nom d'exécutable ou de script
(sans contenu MZ, ou MZ sous un dossier de compilation) à un dossier de profondeur ou plus, dans
une archive de plus de 3 entrées, reçoit la gravité moyenne (« à vérifier »).

**Raison.** L'archive d'un projet d'étudiant contient souvent des binaires compilés ; elle ne doit
pas partir en quarantaine, alors que le piège classique (un programme seul dans un petit ZIP, ou
déguisé en document) reste bloqué.

**Coût si elle est fausse.** Un exécutable enfoui dans une grande archive est seulement retenu
« à vérifier » au lieu d'aller en quarantaine.

Où : `src/security/zip.c`, `src/security/pieces.c` ; `tests/test_pieces.c`.

## R2 — Limites propres de SupMail (pièces jointes)

**Décision.** Un membre ZIP ou OLE imbriqué, ou une archive, que SupMail ne peut pas inspecter à
cause de ses propres limites (taille d'un membre, budget d'octets, budget d'entrées) est en gravité
haute (règle `zip_trop_gros`), et non moyenne. Les archives chiffrées, RAR et 7z restent en gravité
moyenne (`non_inspectable`).

**Raison.** Échouer fermé : épuiser les limites de l'analyseur ne doit pas ouvrir une porte.

**Coût si elle est fausse.** Une très grosse archive imbriquée légitime va en quarantaine, ce qui
reste rare : la porte d'entrée refuse déjà une pièce jointe de plus de 20 Mio (`taille_pj_max_mo`).

Où : `src/security/zip.c` ; `tests/test_pieces.c`.

## R3 — Sévérité d'un écart entre extension et contenu

**Décision.** Un écart entre l'extension et le contenu réel est en gravité moyenne quand le contenu
n'est que du texte ou un type inconnu (rien de dangereux) ; un contenu dangereux (exécutable,
script, archive sous un nom de document) reste en gravité haute. Les signatures WebP, HEIC, AVIF et
TIFF sont reconnues, et `%PDF-` est cherché dans les 1 024 premiers octets.

**Raison.** Moins de fausses quarantaines (un simple fichier texte sous un nom de document, un PDF
précédé de quelques octets) sans laisser passer un programme.

**Coût si elle est fausse.** Aucun.

Où : `src/security/magic.c`, `src/security/pieces.c` ; `tests/test_pieces.c`.

## R4 — Noms affichés imités (expéditeur, §7.4)

**Décision.** L'alerte `faux_nom` est en gravité haute seulement quand le nom affiché, une fois
retirés les titres et mots outils (Service, de, la, le, des, du, l', Pr, Dr, M., Mme, Mr, Prof), est
égal à un nom protégé, mots dans l'ordre ou en rotation (« BEN ALI, Mohamed »). Une simple inclusion
donne la gravité moyenne. Noms protégés par défaut : « SUP'COM », « Scolarité », « Scolarité
SUP'COM », « Direction SUP'COM », « Administration SUP'COM » (« Direction » et « Administration »
seuls ne le sont plus). « 'X' via <liste> » envoyé par un hôte de liste connu (`googlegroups.com`,
`groups.io`, `lists.*`) donne la gravité moyenne.

**Raison.** Un club « IEEE SUP'COM » qui écrit depuis Gmail n'imite pas la « Scolarité SUP'COM » ;
seule une imitation exacte mérite la quarantaine.

**Coût si elle est fausse.** Un faux nom entouré de mots en plus est seulement retenu « à
vérifier » au lieu d'aller en quarantaine.

Où : `src/security/expediteur.c` ; `tests/test_expediteur.c`.

## R5 — Usurpation d'un domaine de confiance

**Décision.** Expéditeur sous un domaine de confiance et DMARC sans `pass` : alerte `usurpation` en
gravité haute quand `compauth=fail`, ou quand il n'y a ni `spf=pass` avec `smtp.mailfrom` sous un
domaine de confiance, ni `dkim=pass` avec `header.d` sous un domaine de confiance. Sans aucun
en-tête `Authentication-Results` : pas d'alerte (fichiers importés, e-mails de test).

**Raison.** Détecter un faux `supcom.tn` sans pénaliser les fichiers importés, qui n'ont pas ces
en-têtes.

**Coût si elle est fausse.** Aucun pour le courrier Exchange réel.

Où : `src/security/expediteur.c` ; `tests/test_expediteur.c`, piège 21 de `tests/fixtures/pieges/`.

## R6 — Mots-clés de classement (règles, agent a)

**Décision.** « promotion » et « promo » sont retirés des mots de PUBLICITE. Les mots-clés ne sont
jamais mis au singulier ; un mot du texte est cherché tel quel, puis sans son s ou x final, et
seulement s'il a 4 lettres ou plus.

**Raison.** À SUP'COM, « promotion » désigne une année d'études, pas une publicité ; et un sigle
comme « TPS » ou « MLS » ne doit pas perdre son s.

**Coût si elle est fausse.** Un vrai e-mail promotionnel marque un point de moins.

Où : `src/agents/regles.c` ; `tests/test_regles.c`.

## R7 — Types d'échéance et événement passé (agent d)

**Décision.** « Séance de rattrapage » et « cours de rattrapage » donnent le type autre ;
« session de rattrapage » et « examen de rattrapage » donnent examen ; « remise des diplômes »,
« remise des prix » et « cérémonie » donnent autre. Un événement n'est passé qu'une fois terminé
(journée entière : à la fin du jour).

**Raison.** Des types et des priorités justes : un cours de rattrapage n'est pas un examen, et un
examen en cours garde sa priorité jusqu'à sa fin.

**Coût si elle est fausse.** Aucun.

Où : `src/agents/echeances.c` ; `tests/test_echeances.c`.

## R8 — Traitement des remarques de revue

**Décision.** Toute remarque critique ou importante est corrigée, test d'abord. Une remarque
mineure est corrigée seulement si c'est simple et sûr ; sinon elle est notée comme laissée, avec sa
raison, et rejoint l'inventaire.

**Raison.** Garder la qualité sans élargir le périmètre de chaque phase.

**Coût si elle est fausse.** Des remarques mineures restent ouvertes ; elles sont toutes listées
dans l'inventaire.

## R9 — D'où vient le drapeau SUSPECT

**Décision.** `securite_analyser` ne marque un e-mail SUSPECT à partir de la couche d'extraction
(§7.3) que par `TexteNettoye.suspect` : une injection trouvée, ou des caractères « tag » ou des
forçages du sens d'écriture dans le texte affiché. Les alertes basses `texte_cache`, sosies et
invisibles ne suffisent pas. Pour les pièces jointes (§7.2) et l'expéditeur (§7.4), toute alerte
moyenne ou haute marque SUSPECT ; une alerte basse seule, non.

**Raison.** Une lettre d'information avec un texte d'aperçu caché n'est pas une attaque.

**Coût si elle est fausse.** Ce cas n'est pas marqué SUSPECT (seul le texte affiché est montré à
l'IA).

Où : `src/security/securite.c`, `src/security/extraction.c` ; `tests/test_securite.c`,
`tests/test_decision.c`.

## R10 — Licence

**Décision.** Le dépôt est sous GPL-2.0-or-later, avec le texte de la GPLv2 dans `LICENSE`, selon
le choix 3 de la feuille de route.

**Raison.** mongoose, intégré au programme, n'est diffusé que sous GPLv2 (ou sous licence
commerciale).

**Coût si elle est fausse.** Passer en GPL-2.0-only revient à changer une phrase du README.

## R11 — Fuseau horaire affiché

**Décision.** La ligne de commande (`lister`, `afficher`) affiche les dates dans le fuseau local de
la machine (`temps_local_court` ; Tunis sur le PC de l'étudiant). L'API du tableau de bord, le
résumé du jour et le calendrier utilisent l'heure de Tunis (UTC+1, sans heure d'été). Les tests
calculent l'heure attendue de la ligne de commande avec `temps_local_court`, jamais une heure écrite
en dur.

**Raison.** Le PC de l'étudiant est à l'heure de Tunis, et les tests passent sur toute machine.

**Coût si elle est fausse.** Sur une machine réglée sur un autre fuseau, les heures de la ligne de
commande diffèrent de celles du tableau de bord.

Où : `src/util/temps.c`, `src/cli/cli.c` ; `tests/test_cli.c`.

## R12 — Tests sous Linux

**Décision.** `make test-linux` lie ASan sans PIE et met les fichiers temporaires d'ASan et de
Valgrind sur le disque du conteneur (`TMP_TESTS=/tmp/supmail`).

**Raison.** Avec GCC 12 et `vm.mmap_rnd_bits=32`, ASan bloquait environ un démarrage sur quatre ;
et le partage Windows réécrit la date de modification d'un fichier qu'un test vient de reculer.

**Coût si elle est fausse.** Aucun pour le produit.

Où : `Makefile`, `tests/docker/`.
