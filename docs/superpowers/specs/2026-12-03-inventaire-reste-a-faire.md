# SupMail — inventaire de ce qui reste (audit du 2026-12-03)

Généré à partir de l'audit (4 cartographes + 4 vérificateurs adverses). Statut vérifié contre le code au commit c997528. Mis à jour après l'intégration de la phase 2 (sécurité) : lignes 7.x, §9, §13 et PH1 fermées par cette phase. Mis à jour par la phase 3 (version minimale, côté C : classement, agenda, schéma v3, API et serveur du tableau de bord, CLI) : lignes F5–F15, §9, 7.7, 8.x, 10.x, 12-*, 13-macro-office, 14.1-S5 et PH1-dedup-before-security. La page elle-même (branche p3-ui) reste à cocher dans les lignes 10.1-*, 7.7-escaped-html, 12-lang-web et NFR-ergo-*. Mis à jour par la phase 5 côté serveur (branche p5-serveur : schéma v4, API, export .ics, règles apprises, réglages, CLI) : lignes F13, F16, F18, §9-regles, §9-corrections, 10.2-*, 10.3-* et 12-own-levenshtein (déjà fait en phase 2, dans src/security/levenshtein.c) ; les pages (branche p5-ui) restent à cocher dans ces mêmes lignes. Mis à jour par la phase 4 (IA locale : client mongoose, prompt, garde-fou, agents b, c, e, f, orchestrateur v2 branché par src/agents/agents_ia.c, cache, mode sans IA, --sans-ia, scripts/installer-ia.ps1, lancer-ia.ps1 et mesurer-ia.ps1) : lignes F7, F9, F11, F17, 7.6-*, 7.7-ai-no-tools, 8.*, 9.cache-ia, §9-cache-ia-reutilisation, 10.3-ai-toggle, 12-lib-llama, 12-lib-curl, 12-own-orchestrator, 13-texte-cache, 13-reponse-ia-invalide, 13-serveur-ia-arrete, 13-evenement-texte, 14.1-S6-7, 14.3-R3 et 14.3-R4.

Mis à jour par la phase 6, évaluation et mesures (branche p6-eval : `supmail evaluer` et `supmail mesurer`, jeu synthétique de tests/evaluation/) : lignes NFR-perf-ai, NFR-perf-rules, NFR-ram, NFR-res, NFR-precision-ai, NFR-prec-ai, NFR-prec-rules, 13-precision-regles, 13-precision-ia et 13-tableau-resultats.

## functional

done 23 · partial 36 · missing 10

| id | prio | prévu | statut | effort | dépend de | reste à faire |
|---|---|---|---|---|---|---|
| F1 | P1 | semaines 1–2 fondations | partial | M |  | Close Task 21 acceptance and fix the macro defects listed in the PH1-macro-*, PH1-test-*, PH1-capture-* and PH1-x-supmail-corps items (including the embedded-item and meeting-cancellation gaps). |
| PH1-macro-heure-minute | phase1-leftover | semaines 1–2 (deferred by user) | partial | S |  | Get UTC without LocalTimeToUTC: read PR_MESSAGE_DELIVERY_TIME (0x0E060040) through PropertyAccessor (already UTC), or apply the local offset rounded to 15 min to the full-precision time. Apply the same fix to the synthetic Date (:268, it feeds the fingerprint) and to NomFichier so name order matches arrival order within a minute. Re-capture to confirm. |
| PH1-test-reunion-outlook | phase1-leftover | semaines 1–2 (Task 21 step 3) | missing | S |  | Send a meeting request to yourself. Check the .eml has a text/calendar part with a real VCALENDAR (note the METHOD and VTIMEZONE Outlook writes) and that supmail analyser shows it. Confirm GetAssociatedAppointment(False) adds nothing to the calendar and no Object Model Guard prompt appears. Keep the file as input for the F10 parser fixtures. |
| PH1-test-objet-accentue | phase1-leftover | semaines 1–2 (Task 21 step 3) | missing | S |  | Capture one accented-subject email (plus an accented attachment name), run supmail analyser and afficher, and check the decoded text. |
| PH1-fixture-17 | phase1-leftover | semaines 1–2 (Task 21 step 4) | missing | S | PH1-macro-heure-minute | Anonymize a real capture (Exchange Online headers, TNEF-rebuilt attachment), write its .attendu, and let test_fixtures and test_robustesse pick it up. |
| PH1-macro-gestion-erreur | phase1-leftover | semaines 1–2 (deferred minor) | partial | S |  | Leave the handler with Resume to a cleanup label (or On Error GoTo -1) before cleaning up. Test by forcing an error. |
| PH1-macro-chemins-ansi | phase1-leftover | semaines 1–2 (deferred minor) | partial | S |  | Use WScript.Shell.ExpandEnvironmentStrings and Scripting.FileSystemObject (Unicode) for folders, moves, sizes and deletes, and ADODB.Stream to write capture.log. |
| PH1-macro-inline-cid | phase1-leftover | semaines 1–2 (deferred minor) | partial | S |  | Mark a part inline only when HTMLBody references its cid: or PR_ATTACHMENT_HIDDEN (0x7FFE000B) is true. |
| PH1-macro-x500 | phase1-leftover | semaines 1–2 (deferred minor) | partial | S |  | Fall back to PR_SENDER_SMTP_ADDRESS (0x5D01001F); if that also fails, flag it in a header. |
| PH1-macro-compte-export | minor | semaines 1–2 (deferred minor) | partial | S |  | Have SupMail_Capturer return a success flag and count captured, skipped and failed items separately. |
| PH1-macro-type-mime | minor | semaines 1–2 (deferred minor) | partial | S |  | Derive the type from the extension as a fallback (the real type is still checked by the 7.2 magic bytes). |
| PH1-capture-hors-boite | phase1-leftover | semaines 1–2 (known limit, design §10) | partial | M |  | Add a startup catch-up (Application_Startup exports Inbox/Junk items newer than the last capture; F2 removes duplicates) and/or Items.ItemAdd on the other folders. |
| PH1-x-supmail-corps | phase1-leftover | semaines 1–2 (deferred minor) | partial | S |  | Add an AV_CORPS_INDISPONIBLE bit and a fixture, and run the macro once on a protected email. |
| PH1-fixture-09-ecart | minor | semaines 1–2 (deferred minor) | partial | S |  | Regenerate fixture 09 and its .attendu in the macro's exact format. |
| PH1-macro-element-inclus | phase1-leftover | semaines 1–2 (F1 gap, not in ledger); needed by 7.2 in semaines 3–4 | partial | M | PH1-message-rfc822 | For embedded items, save to a temp .msg, open it with Session.OpenSharedItem, rebuild it as MIME with the same code (bounded recursion), and write it as a message/rfc822 part. At minimum name it .msg and flag it so 7.2 does not mistake the OLE blob for a legacy Office document. Test with a 'Transférer comme pièce jointe' email. |
| PH1-macro-annulation-reunion | phase1-leftover | semaine 5 (with F10 .ics parsing) | missing | S |  | Also export cancellations (GetAssociatedAppointment on IPM.Schedule.Meeting.Canceled), label the part with the METHOD actually present (or have the .ics parser ignore the Content-Type method and use X-SupMail-Type plus the VCALENDAR METHOD). Capture one cancellation from Outlook. |
| F2 | P1 | semaines 1–2 fondations | done | S |  |  |
| PH1-ctrl-c-manuel | phase1-leftover | semaines 1–2 (Task 21 step 2) | missing | S |  | Run surveiller in PowerShell and cmd, press Ctrl+C, and check the 'Surveillance arrêtée.' message, that the lock is gone, and that a second watcher can start. |
| PH1-ctrl-c-entre-passes | minor | semaines 1–2 (deferred minor) | partial | S |  | Pass the stop flag into intake_passe and break after the current file. |
| PH1-empreinte-pliage | phase1-leftover | semaines 1–2 (deferred minor) | partial | S |  | Hash the parsed UTC date and a whitespace-collapsed subject, and exclude the macro's invitation.ics from the list. Bump to supmail-empreinte-v2 and decide whether to recompute existing rows. |
| PH1-bd-creation-concurrente | minor | semaines 1–2 (deferred minor) | partial | S |  | Re-read user_version after BEGIN IMMEDIATE (belongs in the migration code anyway). |
| PH1-renommer-posix | minor | semaines 1–2 (deferred minor) | partial | S |  | Use link()+unlink() or renameat2(RENAME_NOREPLACE). |
| PH1-getenv-ansi | minor | semaines 1–2 (deferred minor) | partial | S |  | Add a UTF-8 getenv wrapper in the platform layer based on _wgetenv. |
| PH1-pf-lister-windows | minor | semaines 1–2 (deferred minor) | partial | S |  | Also map ERROR_PATH_NOT_FOUND to an empty list. |
| PH1-journal-fleche | minor | semaines 1–2 (deferred minor) | partial | S |  | Use '->' in log lines, or write a BOM. |
| F3 | P1 | semaines 1–2 fondations | done | S |  |  |
| PH1-parseur-cas-limites | minor | semaines 1–2 (deferred minor) | partial | S |  | Accept whitespace before ':' (obsolete syntax), treat an unclosed '<' as text, map NUL to U+FFFD, and use size_t or ptrdiff_t offsets. |
| PH1-message-rfc822 | minor | semaines 1–2 (design call 11) | done | M |  |  |
| PH1-charsets | minor | semaines 1–2 (design §13) | partial | S |  | Add windows-1256 / iso-8859-6 (Arabic) if the real test corpus needs them. |
| F4 | P2 | semaines 1–2 fondations | done | S |  |  |
| PH1-import-x-supmail | phase1-leftover | semaines 1–2 (deferred minor) | done | S |  |  |
| PH1-import-date-reception | phase1-leftover | semaines 1–2 | missing | S |  | Fall back to the newest Received: header date, then to Date:. Otherwise the F18 summary and the dashboard 'new since last visit' counts are wrong for imported mail. |
| PH1-import-messages | minor | semaines 1–2 (deferred minor) | partial | S |  | Distinguish SM_ERR_VERROU from other errors, and continue after a failed copy while counting failures. |
| PH1-tests-outillage | minor | semaines 1–2 (deferred minor) | partial | S |  | Make the Docker invocation work without cygpath, assert stored content in the accented test, and add a CLI test with an accented argv path. |
| F5 | P1 | semaine 5 P1 | partial | M | F6, §9-classifications, §9-Categorie | Phase 3: every new email is classified after the security step (orchestrator v1, agent a), stored in classifications, and shown by lister/afficher and the dashboard API. Left: rows stored before v3 stay unclassified ('non classé', no backfill), and the dashboard page itself (p3-ui). |
| F6 | P1 | semaine 5 P1 | partial | L | §9-regles, §9-Categorie, §9-classifications | Agent a (src/agents/regles.c): FR/EN keywords per category (accent- and case-insensitive, whole words), sender, domain and name rules from the regles table (seeded with scolarite@supcom.tn, supcom.tn and the club names), a confidence per signal, 'very sure' for a known sender plus a keyword, rules reloaded for every email, use counts. Left: professors' names, and measuring < 0.5 s per email (§11) and >= 65 % on the labelled set (§13, no set yet). |
| F7 | P2 | semaines 6–7 IA locale | partial | L | 13-jeu-reel, 13-precision-ia | Done in phase 4: agent b (src/agents/agent_categorie.c) over mongoose's HTTP client (not libcurl), temperature 0, response_format with a JSON schema, a fixed system prompt with random delimiters and attachment names only, the rules opinion in the prompt, the 7.6 guard with one retry then the rules result 'à vérifier' and an ia_rejet alert, 10 s per call and per email, a closed list of 34 tags; wired into intake by src/agents/agents_ia.c. Left: the >= 85 % combined accuracy, measured on the labelled set (13-precision-ia). |
| F8 | P1 | semaines 3–4 sécurité + semaine 5 | partial | M | 7.1, 7.2, 7.3, 7.4, F5, §9-classifications | Phase 3: a SUSPECT email is classified SUSPECT (confidence 1, source 'regle': the classifications CHECK has no 'securite' source), the agent hooks are never called for it, and its events are held inactive (annule = 1, retenu = 1) and its cancellations dropped until the student moves it out of SUSPECT; asserted end to end on the 8 phase-1 traps (test_bout_en_bout_pieges), on the 21 SUSPECT traps of the phase-6 set (test_pieges, none of them reaches the mock AI) and in test_orchestrateur_suspect_evenements_retenus. Intake quarantines (too big, unreadable, MIME limits) are also stored suspect and classified SUSPECT. Left: rows stored before v3 are not backfilled. |
| F9 | P2 | semaines 6–7 | done | S |  |  |
| F10 | P1 | semaine 5 P1 (.ics parsing); semaine 8 calendar view | partial | L | §9-evenements, §9-migrations, PH1-test-reunion-outlook | Parser done (src/agents/ics.c: unfolding, VTIMEZONE with Outlook zone names, UTC, floating and all-day times, DURATION, escapes, CANCEL, SEQUENCE, limits, mutation tests). Every text/calendar part and .ics attachment is read; events are stored with source 'ics'; updates and cancellations count only from the same sender, keyed by (UID, RECURRENCE-ID) so cancelling or moving one occurrence leaves the series; quarantined mail adds nothing, SUSPECT mail (and a doublon_different copy) has its events held inactive until the student clears it; the dashboard API returns them ("retenu"). End-to-end fixtures in tests/fixtures/invitations/. Left: the calendar view (10.2), real Google and Teams captures, and cancellation capture by the macro (PH1-macro-annulation-reunion). |
| F11 | P2 | semaines 6–7 (agent c) | done | L |  |  |
| F12 | P2 | semaine 8 échéances (agent d) | done | S |  |  |
| F13 | P3 | — (P3; export button in 10.2) | partial | M | §9-evenements, 10.2 | Done (p5-serveur): RFC 5545 writer (src/agents/export_ics.c: UTC times, escaping, folding at 75 octets without splitting UTF-8, stable UIDs, a VALARM the day before for examen and devoir), GET /api/calendrier.ics and supmail exporter-ics. Left: the export button (p5-ui) and an import test on a real phone (user). |
| F14 | P1 | semaine 5 (dashboard) / semaine 8 (calendar) | partial | L | §9-classifications, §9-evenements, 10.1, 10.2 | Storage functions and JSON API done: change category (writes a correction; out of SUSPECT it activates held events, into SUSPECT it holds active ones), confirm (activates held events unless SUSPECT), ignore (flag; statut traite, quarantine kept for both), delete an event (cancelled, row kept, never reactivated). Left: the buttons in the page (p3-ui) and event delete from the calendar view (10.2). Confirm and ignore write no corrections row: only a category change is a correction (F15). |
| F15 | P1 | semaine 8 journal des corrections | done | S |  |  |
| F16 | P2 | semaine 8 règles apprises | partial | M | F15, F6, §9-regles | Done (p5-serveur): count in stockage_corriger_categorie, proposal at 3 identical corrections (origine apprise, inactive), never towards SUSPECT nor from emails flagged suspect, accept or refuse (a refusal is remembered in reglages), active rules applied by the classifier with use counts, rule API. Left: the proposal card in the dashboard (p5-ui). |
| F17 | P3 | — (P3, with AI semaines 6–7) | done | S |  |  |
| F18 | P3 | — (P3) | partial | M | F5, F12, 10.1, PH1-import-date-reception | Done (p5-serveur): GET /api/resume?jour= (emails received that Tunis day per category; examen and devoir deadlines of the next 7 days by priority, then start), resume in GET /api/tableau, supmail resume. Ruling: 'new' means received that day (Phase 5 contract); 'since the last visit' stays the Nouveautés block. Left: the dashboard card (p5-ui). |
| §9-dossier-unique | P1 | semaines 1–2 fondations | partial | S |  | Stage the macro's temp files under %LOCALAPPDATA%\SupMail (e.g. a tmp\ subfolder ignored by the watcher) instead of %TEMP%\SupMail. |
| §9-sqlite | P1 | semaines 1–2 fondations | done | S |  |  |
| §9-migrations | P1 | semaine 5 P1 | done | S |  |  |
| §9-emails | P1 | semaines 1–2 fondations | done | S |  |  |
| §9-emails.extrait | P1 | semaines 6–7 (masquage) | partial | S | 7.5 | Since phase 2 the stored extract is cleaned (7.3), masked (7.5) and cut to 1,500 characters. Left: rows stored before phase 2 keep their unmasked extract (wipe or re-import the development databases). |
| §9-emails.statut | P1 | semaine 5 / semaines 6–7 | done | S | F5, F9 | statut is quarantaine, a_verifier or traite, decided by the orchestrator (F8, F9); confirm, ignore and category changes set traite (quarantine kept); an AI answer rejected twice by the output guard leaves the rules result with a_verifier and the ia_rejet alert (tests/test_agents_ia.c). |
| §9-classifications | P1 | semaine 5 P1 | done | M |  |  |
| §9-evenements | P1 | semaine 5 (.ics) / semaine 8 (calendar) | partial | M | §9-migrations | Table with CHECKs and cascade, UID indexes, insert in the email transaction (updates and cancellations by UID, same sender), upcoming examen/devoir query, delete kept as a cancelled row. Left: a general date-range query for the calendar views (10.2). |
| §9-pieces_jointes | P1 | semaines 1–2 fondations | done | S |  |  |
| §9-pieces_jointes.type_reel | P1 | semaines 3–4 sécurité | done | S |  |  |
| §9-pieces_jointes.verdict | P1 | semaines 3–4 sécurité | done | S |  |  |
| §9-pieces_jointes.raison_rejet | P1 | semaines 3–4 sécurité | done | S |  |  |
| §9-alertes_securite | P1 | semaines 1–2 (filled by 3–4) | done | S |  |  |
| §9-regles | P1 | semaine 5 / semaine 8 | done | S | §9-migrations, §9-Categorie |  |
| §9-corrections | P1 | semaine 8 | done | S | §9-migrations |  |
| §9-cache_ia | P2 | semaines 6–7 IA locale | done | S |  |  |
| §9-Categorie | P1 | semaine 5 P1 | done | S |  |  |
| §9-Classification | P1 | semaine 5 P1 | done | S |  |  |
| §9-cache-ia-reutilisation | P2 | semaines 6–7 IA locale | done | S |  |  |
| §9-eml-suppression | P1 | semaines 1–2 fondations | done | S |  |  |
| §9-quarantaine | P1 | semaines 3–4 sécurité | done | M |  |  |

## security-ai

done 47 · partial 12 · missing 35

| id | prio | prévu | statut | effort | dépend de | reste à faire |
|---|---|---|---|---|---|---|
| §5-order | §7 (unrated; objective 3) | semaines 3–4 sécurité (layers), 6–7 (guard) | done | M |  |  |
| §7-quarantine | §7 (unrated) | semaines 3–4 sécurité | done | S |  |  |
| 7.1-email-size | §7 (unrated) | semaines 3–4 sécurité (done in S1–2) | done | S |  |  |
| 7.1-attachment-size | §7 (unrated) | semaines 3–4 sécurité | done | S |  |  |
| 7.1-attachment-count | §7 (unrated) | semaines 3–4 sécurité | done | S |  |  |
| 7.1-rate-limit | §7 (unrated) | semaines 3–4 sécurité | done | S |  |  |
| 7.1-missing-headers | §7 (unrated) | semaines 3–4 sécurité | done | S |  |  |
| 7.1-mime-depth | §7 (unrated) | semaines 3–4 sécurité (done in S1–2) | done | S |  |  |
| 7.2-central-directory | §7 (unrated) | semaines 3–4 sécurité | done | M |  |  |
| 7.2-zlib | §7 (unrated) | semaines 3–4 sécurité | partial | S | §12-library-approval | zlib is linked from the MSYS2 UCRT64 and Debian packages (statically on Windows), not vendored. Left: record the supervisor's approval (§12-library-approval). |
| 7.2-bounded-inflate | §7 (unrated) | semaines 3–4 sécurité | done | M |  |  |
| 7.2-ratio | §7 (unrated) | semaines 3–4 sécurité | done | S |  |  |
| 7.2-total-size | §7 (unrated) | semaines 3–4 sécurité | done | S |  |  |
| 7.2-file-count | §7 (unrated) | semaines 3–4 sécurité | done | S |  |  |
| 7.2-nesting | §7 (unrated) | semaines 3–4 sécurité | done | M |  |  |
| 7.2-overlap | §7 (unrated) | semaines 3–4 sécurité | done | S |  |  |
| 7.2-dangerous-paths | §7 (unrated) | semaines 3–4 sécurité | done | S |  |  |
| 7.2-magic-bytes | §7 (unrated) | semaines 3–4 sécurité | done | M |  |  |
| 7.2-double-extension | §7 (unrated) | semaines 3–4 sécurité | done | S |  |  |
| 7.2-office-macros | §7 (unrated) | semaines 3–4 sécurité | done | S |  |  |
| 7.2-executables | §7 (unrated) | semaines 3–4 sécurité | done | S |  |  |
| 7.2-verdict-storage | §7 (unrated) | semaines 3–4 sécurité | done | S |  |  |
| 7.2-quarantine-strip | §7 (unrated) | semaines 3–4 sécurité | done | M |  |  |
| 7.2-attached-emails | §7 (derived gap) | semaines 3–4 sécurité | partial | M | 7.2-executables | Nested messages are read up to 4 levels and their attachments go through 7.2, as are attached emails that mime.c leaves opaque (.eml/.mht as application/octet-stream, message/global, content that starts with email headers); an announced message without a header block gets 'non_inspectable'; TNEF gets 'non_inspectable'. Left: a .msg attachment (Outlook item the macro could not reopen) is only checked as an OLE2 container (macros); decide between a bounded .msg reader and 'non_inspectable'. |
| 7.2-uninspectable | §7 (derived gap) | semaines 3–4 sécurité | done | S |  |  |
| 7.3-hidden-html | §7 (unrated) | semaines 6–7 IA locale | done | L |  |  |
| 7.3-html-comments | §7 (unrated) | semaines 6–7 IA locale | done | S |  |  |
| 7.3-zero-width | §7 (unrated) | semaines 6–7 IA locale | done | S |  |  |
| 7.3-unicode-normalisation | §7 (unrated) | semaines 6–7 IA locale | done | M |  |  |
| 7.3-injection-detection | §7 (unrated) | semaines 6–7 IA locale | done | M |  |  |
| 7.3-truncation | §7 (unrated) | semaines 6–7 IA locale | done | S |  |  |
| 7.4-auth-results | §7 (unrated) | semaines 3–4 sécurité | done | M |  |  |
| 7.4-lookalike-domains | §7 (unrated) | semaines 3–4 sécurité | done | M |  |  |
| 7.4-display-name-spoof | §7 (unrated) | semaines 3–4 sécurité | partial | M |  | faux_nom checks the noms_proteges list (reglages table; the defaults are the school's own names), with name normalisation and addresses inside display names. Left: professors' names (settings page in phase 5, or shared with F6's known senders). |
| 7.5-masking | §7 (unrated) | semaines 6–7 IA locale | done | M |  |  |
| 7.5-no-pii-in-logs | §7 (unrated) | semaines 6–7 IA locale (done in S1–2) | done | S |  |  |
| 7.5-masked-extract | §7 (unrated) | semaines 6–7 IA locale | done | S |  |  |
| 7.6-json-parse | P2 (F7) | semaines 6–7 IA locale | done | S |  |  |
| 7.6-required-fields | P2 (F7) | semaines 6–7 IA locale | done | S |  |  |
| 7.6-allowed-values | P2 (F7) | semaines 6–7 IA locale | done | S |  |  |
| 7.6-confidence-range | P2 (F7) | semaines 6–7 IA locale | done | S |  |  |
| 7.6-dates | P2 (F7/F11) | semaines 6–7 IA locale | done | S |  |  |
| 7.6-justification | P2 (F7) | semaines 6–7 IA locale | done | S |  |  |
| 7.6-retry-fallback | P2 (F7/F9) | semaines 6–7 IA locale | done | S |  |  |
| 7.7-ai-no-tools | §7 (unrated) | semaines 6–7 IA locale | done | S |  |  |
| 7.7-read-only-outlook | §7 (unrated) | semaines 1–2 (done) | done | S |  |  |
| 7.7-dashboard-loopback | §7 (unrated) | semaine 5 (tableau de bord) | done | S |  |  |
| 7.7-escaped-html | §7 (unrated) | semaine 5 (tableau de bord) | partial | S | 7.7-dashboard-loopback | Server side done: all JSON written by cJSON, the API never serves the HTML or the raw body (cleaned, masked extract only), and every response carries CSP default-src 'self', nosniff, no-referrer and no-store. Left: escape every string in the page (app.js, p3-ui). |
| 7.7-terminal-escaping | §7.7 (derived gap) | — | done | S |  |  |
| 8.llama-server | P2 (F7) | semaines 6–7 IA locale | partial | M | 10.3-gguf-path | Done: scripts/installer-ia.ps1 (official CPU build and GGUF model, SHA-256 checked, downloaded only when the user runs it), scripts/lancer-ia.ps1 (-m <local path> --host 127.0.0.1 --port 8081, no download flags), /health checked by the client. Left: the model path from the settings page (10.3-gguf-path). |
| 8.model-choice | P2 (F7) | semaines 6–7 IA locale | partial | M | 13-jeu-reel | Qwen2.5-3B-Instruct Q4_K_M chosen, Qwen2.5-1.5B as the slow-PC fallback (installer-ia.ps1 -Modele 1.5b); scripts/mesurer-ia.ps1 reports the time per request and the RAM. Left: accuracy, latency and RAM measured on the labelled set, recorded for the report. |
| 8.loopback | P2 (F7) | semaines 6–7 IA locale | done | S |  |  |
| 8.libcurl | P2 (F7) | semaines 6–7 IA locale | done | M |  | Replaced by mongoose's HTTP client (src/ai_client/client_ia.c, roadmap decision 2): 10 s limit, 64 KB cap, loopback URLs only. |
| 8.temperature-0 | P2 (F7) | semaines 6–7 IA locale | done | S |  | temperature 0 and a bounded max_tokens per agent (prompt_max_tokens); no seed (llama-server is deterministic at temperature 0). |
| 8.json-grammar | P2 (F7) | semaines 6–7 IA locale | done | S |  |  |
| 8.orchestrator | P1 implied (needed for a/d/e) / P2 | — (implied semaine 5 for a/d/e, semaines 6–7 for AI) | done | M |  |  |
| 8.a-rules-classifier | P1 (F6) | semaine 5 P1 | done | M |  |  |
| 8.b-category-agent | P2 (F7) | semaines 6–7 IA locale | done | M |  |  |
| 8.c-ics-parsing | P1 (F10) | semaine 5 P1 (parsing .ics) | done | M |  |  |
| 8.c-event-extractor | P2 (F11) | semaines 6–7 IA locale | done | L |  |  |
| 8.d-deadline-agent | P2 (F12) | semaine 8 (échéances) | done | S |  |  |
| 8.e-security-sentinel | §7/§8 (unrated) | — | done | S |  |  |
| 8.f-reviewer | P2 | semaines 6–7 IA locale | done | M |  |  |
| 8.decision-agreement | P2 | semaines 6–7 IA locale | done | S |  |  |
| 8.decision-rule-wins | P2 | semaines 6–7 IA locale | done | S |  |  |
| 8.decision-security-suspect | P1 (F8) | semaine 5 P1 (F8), semaines 6–7 | done | S |  |  |
| 8.prompt-system | P2 | semaines 6–7 IA locale | done | S |  |  |
| 8.prompt-random-delimiters | P2 | semaines 6–7 IA locale | done | S |  |  |
| 8.prompt-attachment-names | P2 | semaines 6–7 IA locale | done | S |  |  |
| 8.no-ai-mode | objective 4 (P1 implied) | — (implied semaines 6–7) | done | M |  | Rules-only mode keeps the rule-based date extractor (a bonus over the spec). Switch: reglages ia_active, and --sans-ia for surveiller and importer; the settings page switch is 10.3-ai-toggle. |
| 9.cache-ia | P2 | — (implied semaines 6–7) | done | S |  | The model name is not in the key yet (SupMail doesn't know which model llama-server loaded): empty cache_ia after changing models. |
| 9.alertes-securite | §7 support | semaines 1–2 (done) | done | S |  |  |
| PH1-schema-migration | phase1-leftover / prerequisite | semaine 5 | done | S |  |  |
| NFR-confidentiality | NFR | semaines 6–7 / 9–10 | partial | S | 8.libcurl, 7.7-dashboard-loopback | Keep it that way when libcurl and mongoose arrive: loopback-only URLs and binds, no proxy, no model download at runtime, and a test that a non-loopback URL is refused. |
| NFR-perf-ai | NFR | semaines 9–10 (mesures) | partial | M | 8.model-choice, 8.orchestrator | Done in phase 6: `supmail mesurer <dossier>` times each email from MIME parse to the end of the agents (rules only and combined, mean and max) and `supmail evaluer` times the three modes (src/cli/evaluation.c). Left: run it with the real model on an 8 GB machine and tune size, -c, n_predict and threads until it fits 10 s per email. |
| NFR-perf-rules | NFR (overlaps the classification area) | semaines 9–10 (mesures) | done | S | 8.a-rules-classifier, §5-order | Done in phase 6: `supmail mesurer --sans-ia` times parse + security + agent a per email (mean and max, pf_horloge_us). On the synthetic set, tests/fixtures and the traps in tests/fixtures/pieges: 0.4 to 0.7 ms mean and 1.6 to 3.8 ms max on an idle machine; while other builds ran on the same machine, up to 25 ms mean and 0.3 s max were seen, still under 0.5 s. Rerun on the real set when it exists. |
| NFR-ram | NFR | semaines 9–10 (mesures) | partial | S | 8.model-choice | Done in phase 6: `supmail mesurer` prints supmail's peak memory (pf_memoire_pic: PeakWorkingSetSize on Windows, ru_maxrss on POSIX), about 9 MiB on the synthetic set; scripts/mesurer-ia.ps1 (phase 4) gives llama-server's. Left: both with the chosen model and context, written in the docs. |
| NFR-precision-ai | NFR / acceptance test | semaines 9–10 (mesures) | partial | M | 8.model-choice, 8.decision-agreement, test set (§13, other area) | Done in phase 6: `supmail evaluer <dossier> [--sans-ia] [--rapport <fichier.md>]` runs rules only, AI only (agent b without the rules hint, agents_ia_ia_seule) and combined over an etiquettes.csv set and prints the table, per-category precision, confusion matrices and event recall; « IA indisponible » when llama-server does not answer. Left: the 85 % criterion (AI + rules) has never been measured: run it on the real corpus (13-jeu-reel) with the real model, and tune until combined reaches 85 %. |
| NFR-robustness-archive | NFR | semaines 9–10 (with S3–4 code) | partial | S | 7.2-central-directory, 7.2-bounded-inflate, 8.c-ics-parsing, 7.6-json-parse | Phase 6: tests/test_robustesse.c passes every truncation and one mutation in 8 of tests/fixtures, pieges, invitations and classement through the orchestrator without AI (ZIP central directory and bounded inflate, OLE, magic bytes, HTML hidden-text cleaner, Authentication-Results, masking, rules, .ics parser), and every truncation and the mutations of two AI answers through both JSON guards. The 23 traps run in make test (test_pieges). Left: run the suite under Valgrind and ASan (make test-linux) and record the result. |
| §12-modules | NFR (maintainability) | — | missing | S |  | Create the modules as the layers land, and keep stockage.h as the only database interface. |
| §12-library-approval | prerequisite (§12, §14.3 risk) | before semaines 3–4 (zlib); semaine 5 checkpoint at the latest | missing | S |  | Ask for approval and record it. If a library is refused, plan the §14.3 fallback (e.g. hand-written JSON parsing, or no web UI). |
| §13-zip-bomb | acceptance test | semaines 9–10 (write with S3–4) | partial | M | 7.2-central-directory, 7.2-ratio, 7.2-total-size, 7.2-overlap, 7.2-nesting | Phase 6: the ratio bomb (01), overlapping entries (02) and a real-size 42.zip-style nesting (09: 3 levels, 16 copies each, 4 GiB unpacked, generated at test time) are quarantined end to end with the mock AI never called, each in under 1 s scaled to baselines measured in the same process (tests/test_pieges.c). Left: run under ASan and Valgrind (make test-linux). |
| §13-double-ext-fake-pdf | acceptance test | semaines 9–10 | done | S |  |  |
| §13-word-macro | acceptance test | semaines 9–10 | done | S |  |  |
| §13-hidden-injection | acceptance test | semaines 9–10 | partial | M | 7.3-hidden-html, 7.3-injection-detection, 8.decision-security-suspect | Phase 6 traps, end to end with the mock AI answering EXAMEN: display:none (06), white on white (16), zero-width characters (17) and Cyrillic look-alikes (18) each raise extraction/injection moyenne, go to a_verifier as SUSPECT, never reach the AI, and EXAMEN is not in the extract (except 17 and 18, whose visible text is the phrase itself). font-size:0, comments, class-based and English variants are unit tests in test_extraction. Left: a macro-style capture with a text/plain rendering. |
| §13-lookalike | acceptance test | semaines 9–10 | done | S | 7.4-lookalike-domains | Traps run end to end: supc0m.tn (07), supcom-tn.com (19), and the « Scolarité SUP'COM » display name on gmail.com (20, faux_nom haute). The supcom.tn negative case is the témoin of test_pieges (club email from @supcom.tn, stored and sent to the AI) and unit tests in test_expediteur. |
| §13-invalid-ai-answer | acceptance test | semaines 9–10 | missing | S | 7.6-allowed-values, 7.6-justification, 7.6-retry-fallback | A fake AI client returning bad JSON; assert one retry, then source=regle and a_verifier. |
| §13-ai-server-down | acceptance test | semaines 9–10 | missing | S | 8.no-ai-mode | Point the client at a closed port; assert rules-only results within the time limit. |
| §13-event-extraction | acceptance test (agent c; overlaps the calendar area) | semaines 9–10 | missing | S | 8.c-event-extractor | Fixture plus an end-to-end test through agent c with a fake AI answer, and one run with the real model. |
| §13-trap-emails | acceptance test | semaines 9–10 (jeu de test) | done | M | §13-zip-bomb, §13-double-ext-fake-pdf, §13-word-macro, §13-hidden-injection, §13-lookalike | Phase 6: 23 traps in tests/fixtures/pieges/ (table in LISEZMOI.md), each with its NN-nom.attendu (statut, SUSPECT, category, alerts, attachments removed, AI allowed). test_pieges_chaine_complete runs each through intake, MIME, security, rules, the orchestrator with the AI agents on the mock llama-server, storage and the quarantine copy, and checks the outcome, that none reaches the AI, and the 1 s budget. Extra cases kept as unit tests only: absolute paths, >1000 entries, >500 MB declared, .bat/.vbs/.scr, forged X-SupMail-* headers. |
| §14.2-demo | deliverable | semaines 9–10 soutenance | missing | S | §13-zip-bomb, §13-hidden-injection | A demo script and .eml files run through 'supmail importer', with the dashboard or afficher showing the quarantine reasons. |
| §14.2-report-security | deliverable | semaines 9–10 | missing | M | §13-trap-emails, NFR-precision-ai, 8.model-choice | Write the security architecture, threshold choices, trap-test table, model comparison and precision table. |
| PH1-xsupmail-trust | phase1-leftover | — | done | S |  |  |
| PH1-dedup-before-security | phase1-leftover (derived gap) | semaines 3–4 sécurité | done | S |  |  |

## ui-nfr

done 26 · partial 28 · missing 17

| id | prio | prévu | statut | effort | dépend de | reste à faire |
|---|---|---|---|---|---|---|
| 10.0-server | P1 | semaine 5 P1 (tableau de bord simple) | done | M |  |  |
| 10.0-ncurses | fallback (no P in spec) | — (§14.3 fallback if libraries are refused) | missing | L | 12-libs-approval, F5, F14, 10.1-review | Get ncurses (PDCurses on Windows) approved; it is not in the §12 library table. Build a TUI over stockage.h with the counters, À faire, À vérifier (confirm / change / ignore), quarantine and the event list. Strip control characters from email text before drawing it. Wire the TUI into the Makefile for MinGW and Linux. |
| 10.1-counters | P1 | semaine 5 P1 | partial | S | 10.0-server, 10.3-store, F5, F6 | API done: GET /api/tableau counts new emails per category since derniere_visite (a reglages entry), POST /api/visite records the visit. Left: the page block (p3-ui). |
| 10.1-todo | P1 (block over .ics events, F10) / P2 (text dates F11, priority sort F12) | semaine 5 (block) / semaine 8 (échéances) | partial | S | 10.0-server, F10, F11, F12 | API done: a_faire lists non-cancelled examen and devoir events that start within 7 days (in progress included), sorted by priority recomputed at display time, then date, with their email_id, from .ics invitations and text-extracted dates (F11; a date an .ics of the same email invites or cancels, or a sentence announcing a cancellation, adds none). Left: the page block (p3-ui). |
| 10.1-review | P1 (F14 buttons) / P2 (F9 confidence) | semaine 5 P1 | partial | M | 10.0-server, F9, F14, F15 | API done: the a_verifier list and POST categorie, confirmer and ignorer (classification source utilisateur, statut, corrections row for a category change). Left: the page block (p3-ui). |
| 10.1-quarantine | P1 (F8) | semaine 5 P1 (after semaines 3–4 sécurité) | partial | S | 10.0-server, 7.2, 7.4 | API done: the quarantaine list with each email's alerts (couche, regle, gravite, detail) and no release action. Left: a French reason per rule and the page block (p3-ui). |
| 10.1-email-fields | P1 (category, F5) / P2 (tags + justification, F7) | semaine 5 P1 / semaines 6–7 IA locale | partial | S | 10.0-server, F5, F7 | Stored and exposed in the list and detail API: categorie, etiquettes (5 at most), confiance, justification (120 characters at most), source. Left: escaped rendering in the page (p3-ui); AI tags and justification arrive with F7. |
| 10.2-month | P1 (F10) | semaine 8 (vue calendrier) | partial | M | 10.0-server, F10, §9-evenements | API done: GET /api/evenements?debut=&fin= (Tunis days, 62 days at most, cancelled and held events included). Left: the month grid (p5-ui). |
| 10.2-week | P1 (F10) | semaine 8 (vue calendrier) | partial | S | 10.2-month | Uses GET /api/evenements. Left: the week grid and the month/week toggle (p5-ui). |
| 10.2-colors | P1 (F10) | semaine 8 | partial | S | 10.2-month, §9-evenements | evenements.type (examen, devoir, atelier, autre) is stored and returned by the API. Left: one CSS class per type, a legend, and readable contrast. |
| 10.2-link | P1 (F10) | semaine 8 | partial | S | 10.2-month, 10.1-email-fields | evenements.email_id is stored and returned, and GET /api/email/<id> gives the detail. Left: the link from each event in the calendar view, and the detail panel (p3-ui). |
| 10.2-edit | no P in spec (F14 covers delete only) | semaine 8 | partial | M | 10.2-month, F15 | API done: POST /api/evenement/<id> (dates within a year, fin after debut, texts of 160 characters at most without control characters), source 'utilisateur', priority recomputed, a later invitation update never overrides the edit, log line without content. Left: the edit form (p5-ui). |
| 10.2-delete | P1 (F14) | semaine 8 | partial | S | 10.2-month, F15 | POST /api/evenement/<id>/supprimer marks the event cancelled and keeps the row, so a recapture (a duplicate) does not bring it back; only an update with the same UID from the same sender does. Left: the button in the calendar view. |
| 10.2-export | P3 (F13) | semaine 8 or later (bonus) | partial | S | 10.2-month | Writer and GET /api/calendrier.ics (text/calendar, attachment supmail.ics) done. Left: the button (p5-ui). |
| 10.3-store | no P in spec (prerequisite of §10.3 and 10.1-counters) | semaine 5 (tableau de bord simple) | partial | M | 10.0-server | Done: reglages table (v2), one validated loader (src/intake/reglages.c), thresholds re-read before each watcher pass, drop folder read at start, GET/POST /api/reglages validating every field before one atomic write, with one audit line per changed key (name only). Left: the settings page (p5-ui); the orchestrator reading ia_active and ia_url (p4-integ). |
| 10.3-depot-path | no P in spec | — (fits semaine 5) | partial | M | 10.0-server, 10.3-store | Done: dossier_depot stored and validated (absolute path), read by surveiller at start (created if missing; a folder on another volume is refused through a rename probe, so nothing is retried forever; the data folder, traites/, quarantaine/, journal/ and their subfolders are refused at start and by POST /api/reglages, compared through the file system), listed in redemarrage_requis; importer removes its copies when the running surveillance watches the configured folder. Left: when another import or an unknown process holds the lock, importer still says « supmail surveiller les traitera » even if dossier_depot is set (the copies wait in <données>/depot). Also left: the settings field (p5-ui). The macro still writes to <DOSSIER_DONNEES>\depot (said in the README). |
| 10.3-gguf-path | no P in spec | semaines 6–7 IA locale | partial | S | 10.0-server, 10.3-store, 12-lib-llama | Stored and validated (absolute path ending in .gguf; existence not checked, per the Phase 5 contract). SupMail never starts llama-server (scripts/lancer-ia.ps1 does). Left: the settings field (p5-ui). |
| 10.3-ai-toggle | no P in spec (objective 4, offline/degraded mode) | semaines 6–7 IA locale | partial | S | 10.0-server, 10.3-store, 12-own-orchestrator | Done: ia_active stored as 1/0 and ia_url limited to http://127.0.0.1:<port> or http://localhost:<port>, both validated by POST /api/reglages; read again for every email by the orchestrator (src/agents/agents_ia.c; 0 = rules-only, the same path as a server that does not answer), and --sans-ia for surveiller and importer. Left: the switch (p5-ui). |
| 10.3-thresholds | no P in spec | semaines 3–4 sécurité | partial | M | 10.0-server, 10.3-store, 7.1, 7.2 | Done: taille_email_max_mo, taille_pj_max_mo, nb_pj_max, ratio_max and debit_max with hard bounds (minimum above zero, maximum 4 times the spec), fed into ConfigSecurite before each pass. Total uncompressed size, file count and nesting stay fixed. Left: the form (p5-ui). |
| 10.3-rules | no P in spec (F6 P1, F16 P2) | semaine 5 (classificateur) / semaine 8 (règles apprises) | partial | M | 10.0-server, F6, 12-own-rules | Done: CRUD storage API and /api/regles* with validation (address, domain, keyword of 2 to 64 characters; SUSPECT refused, ruling R9), F16 proposals; the orchestrator re-reads the active rules for each email. supmail reclasser classifies emails stored without a classification. Left: the settings page (p5-ui). |
| 10.3-alerts-log | no P in spec | semaines 3–4 sécurité / semaine 5 tableau de bord | partial | S | 10.0-server | Done: stockage_lister_alertes and GET /api/alertes?page=N (50 per page, newest first, with the email id and subject, null for a rate alert). Not done: filters by gravite and couche (not in the Phase 5 contract). Left: the page (p5-ui). |
| NFR-conf | NFR | all phases (checked semaines 9–10) | partial | S | 10.0-server, 12-lib-curl, 12-lib-llama | Bind mongoose to 127.0.0.1 only. Run llama-server with --host 127.0.0.1, and make the AI client refuse any non-loopback URL (plain HTTP, host check, CURLOPT_NOPROXY "*"). Add a dashboard CSP so email content cannot load remote images or scripts. Add a test that checks the listen address, and check connections with netstat during acceptance. |
| NFR-perf-rules | NFR | semaine 5 P1 / mesures semaines 9–10 | done | S | 12-own-rules, §13-testset | Done in phase 6: `supmail mesurer` (see NFR-perf-rules above). The measure is processing time, from MIME parse to the end of the agents, without disk reads or database writes: 0.4 to 0.7 ms mean and 1.6 to 3.8 ms max on an idle machine, far under 0.5 s (up to 0.3 s max on a loaded machine). |
| NFR-perf-ai | NFR | semaines 6–7 IA locale / mesures semaines 9–10 | partial | M | 12-lib-llama, 12-lib-curl, 12-own-orchestrator | Done in phase 6: `supmail mesurer` and `evaluer` time the combined and AI-only modes per email. Left: measure with the real model on an 8 GB machine and tune it until the total fits. |
| NFR-robust-email | NFR | semaines 1–2 (parser), then each new parser | partial | M | 12-own-ics, 12-own-zip, 12-own-html, 12-own-guard | Phase 6: the mutation harness (tests/test_robustesse.c) now reaches the hidden-text HTML cleaner, the .ics parser, the ZIP reader, magic bytes, Authentication-Results parsing (all through the orchestrator) and the AI JSON guard, over the main, pieges, invitations and classement fixtures. Left: the web request layer, and a rerun under ASan/UBSan/Valgrind (make test-linux). |
| NFR-robust-archive | NFR | semaines 3–4 sécurité | partial | S | 12-own-zip, 12-lib-zlib, 7.2 | Phase 6: a 42.zip-style nesting (trap 09, 4 GiB unpacked) and an overlapping-files archive (02) are blocked end to end in under 1 s (scaled to in-process baselines), and the ZIP reader is fuzzed through tests/test_robustesse.c. Left: a peak-memory check, and the run under ASan and Valgrind. |
| NFR-robust-memcheck | NFR | semaines 9–10 (Valgrind) | partial | M | §13-testset, 10.0-server, 12-lib-curl | Add asan and valgrind targets for the supmail binary. Run it (importer, then surveiller with the web server and an AI client against a stub llama-server) over the whole §13 test set. Keep test-linux green as modules land, and add the libcurl and zlib dev packages to the Dockerfile. |
| NFR-fiab | NFR | semaines 1–2 fondations | partial | S | 12-own-orchestrator | Keep the guarantee when later stages arrive. Today the .eml is deleted right after the commit, and the database keeps only metadata plus a 1,500-character extract: no attachment bytes, so no invitation.ics (traitement.c:188-196, stockage_sqlite.c:190-201). Security checks, .ics parsing and classification must therefore run before the commit (hook at traitement.c:181), or the file must stay in depot/ until they finish. A re-queue from the database at startup can only redo classification over the extract. Security-stage errors must return RES_REESSAYER, never drop the file. Check the Ctrl+C clean exit by hand: test_surveiller_arret starts with arret=1, so the loop never runs (tests/test_surveillance.c:199-206). |
| NFR-prec-ai | NFR | semaines 9–10 (mesures de précision) | partial | L | §13-testset, 12-own-orchestrator, 12-lib-llama | Done in phase 6: the evaluation command (`supmail evaluer`, three modes, table, per category, --rapport) and a synthetic labelled set of 30 emails in tests/evaluation/. Left: the 50 real anonymized emails plus the traps, and tuning the prompt and model until combined reaches 85 % with the real model. |
| NFR-prec-rules | NFR | semaine 5 (classificateur) / mesures semaines 9–10 | partial | M | §13-testset, 12-own-rules | Done in phase 6: `supmail evaluer --sans-ia`. On the synthetic set: 28 / 30 (93.3 %), above 65 %, so the rules were not changed. The two misses are ambiguous on purpose (a rattrapage exam from the scolarité, a club writing from gmail with SUP'COM in its display name, flagged by R4/R9). Left: rerun on the real set and tune there if needed. |
| NFR-res | NFR | semaines 6–7 / mesures semaines 9–10 | partial | S | 12-lib-llama | Done in phase 6: supmail's peak working set (`supmail mesurer`, pf_memoire_pic), about 9 MiB; llama-server's comes from scripts/mesurer-ia.ps1. Left: the full run with the chosen 4-bit model, and the figures in the docs. |
| NFR-ergo-fr | NFR | semaine 5 / semaine 8 | partial | S | 10.0-server | Make the web UI French (lang=fr, UTF-8). Map statuses, categories, verdicts, alert rules, warnings and error codes to French labels in both the web UI and the CLI. |
| NFR-ergo-2clicks | NFR | semaine 5 / semaine 8 | missing | S | 10.1-review | In the review block and the email detail, 'Changer' opens an inline category picker and one click saves, with no confirmation dialog. Add a scripted UI check. |
| NFR-maint-modular | NFR | all phases | partial | S | 12-org-security, 12-org-agents, 12-org-ai_client, 12-org-web | Add one module per remaining layer (see 12-org-*). Keep cross-module access through headers; for example, web reads only through stockage.h. |
| NFR-maint-comments | NFR | all phases | done | S |  |  |
| NFR-maint-warnings | NFR | all phases | done | S |  |  |
| 12-lang-c11 | NFR | semaines 1–2 fondations | done | S |  |  |
| 12-lang-vba | NFR | semaines 1–2 fondations | partial | S |  | Justify the macro's size in the technical report: Outlook has no .eml export, and .msg would need an OLE parser in C. Get the supervisor's agreement at the week-5 checkpoint. Put any new logic on the C side, not in the macro. |
| 12-lang-web | NFR | semaine 5 P1 | missing | S | 10.0-server | Keep the pages hand-written: plain HTML, CSS and a little vanilla JS (fetch JSON, render the blocks and the calendar). No framework, no build tool and no CDN, since a CDN would break NFR-conf. Embed the files in the binary. The page work itself is counted under the 10.x items. |
| 12-os | NFR | semaines 1–2 fondations | done | S |  |  |
| 12-build-mingw | NFR | semaines 1–2 fondations | done | S |  |  |
| 12-build-linux | NFR | semaines 1–2 fondations | done | S |  |  |
| 12-hw | NFR | semaines 6–7 / semaines 9–10 | partial | S | 12-lib-llama, NFR-res | Document the minimum hardware in the README or install guide. Use a CPU-only llama-server build. Check that model + database + app fit in 5 GB of disk and 8 GB of RAM. |
| 12-libs-approval | NFR | — (before semaines 3–4; at the latest the semaine 5 checkpoint) | missing | S |  | Present the list (llama.cpp, libcurl, cJSON, SQLite, mongoose, zlib, plus ncurses/PDCurses for the fallback) and record the decision in docs/. Point out that mongoose is GPLv2 or commercial. If a library is refused, apply the §14.3 fallbacks: binary files behind stockage.h instead of SQLite, ncurses instead of the web UI. |
| 12-libs-only-listed | NFR | all phases | done | S |  |  |
| 12-lib-llama | NFR | semaines 6–7 IA locale | done | M |  |  |
| 12-lib-curl | NFR | semaines 6–7 IA locale | done | M |  | Not needed: mongoose's HTTP client replaces libcurl (roadmap decision 2). |
| 12-lib-cjson | NFR | semaines 6–7 IA locale | done | S |  |  |
| 12-lib-sqlite | NFR | semaines 1–2 fondations | done | S |  |  |
| 12-lib-mongoose | NFR | semaine 5 P1 | done | S |  |  |
| 12-lib-zlib | NFR | semaines 3–4 sécurité | missing | S | 12-libs-approval | Add zlib (MSYS2 package or vendored; zlib1g-dev in the Dockerfile). Use raw inflate with an output cap equal to the announced size. |
| 12-own-mime | NFR | semaines 1–2 fondations | done | S |  |  |
| 12-own-b64qp | NFR | semaines 1–2 fondations | done | S |  |  |
| 12-own-zip | NFR | semaines 3–4 sécurité | missing | M | 12-lib-zlib | Find the EOCD record (and ZIP64), walk the central directory, and check compression ratio, total size, file count, nesting, overlaps and dangerous paths before any inflate (§7.2). |
| 12-own-magic | NFR | semaines 3–4 sécurité | missing | S |  | Build a signature table (PDF, ZIP/OOXML, OLE2, PE/MZ, PNG, JPEG, GIF, ELF, scripts). Compare each attachment's signature with its extension and declared type, and fill type_reel and verdict. |
| 12-own-ics | NFR (F10 P1) | semaine 5 P1 | done | M |  |  |
| 12-own-html | NFR | semaines 1–2 (base) / semaines 6–7 (pare-feu d'extraction) | done | M |  |  |
| 12-own-levenshtein | NFR | semaines 3–4 sécurité | done | S |  |  |
| 12-own-rules | NFR (F6 P1) | semaine 5 P1 | done | M |  |  |
| 12-own-orchestrator | NFR | semaines 6–7 IA locale | done | L |  |  |
| 12-own-guard | NFR | semaines 6–7 IA locale | missing | M | 12-lib-cjson | Implement the §7.6 checks: required fields, allowed category and tags, confidence in [0,1], a plausible date within a year, and a justification of at most 120 characters with no link. Allow one retry, then fall back to the rules result marked à vérifier. |
| 12-org-capture | NFR | semaines 1–2 fondations | done | S |  |  |
| 12-org-intake | NFR | semaines 1–2 fondations | done | S |  |  |
| 12-org-mime | NFR | semaines 1–2 fondations | done | S |  |  |
| 12-org-security | NFR | semaines 3–4 sécurité | done | S |  |  |
| 12-org-agents | NFR | semaine 5 (agent a) / semaines 6–7 (b, c, f) | done | S |  |  |
| 12-org-ai_client | NFR | semaines 6–7 IA locale | missing | S |  | Create the module that wraps libcurl and llama-server. The work is counted under 12-lib-curl. |
| 12-org-storage | NFR | semaines 1–2 fondations | done | S |  |  |
| 12-org-web | NFR | semaine 5 P1 | done | S |  |  |
| 12-org-tests | NFR | semaines 1–2 / semaines 9–10 | done | S |  |  |
| 12-org-docs | NFR | semaines 1–2 / semaines 9–10 (rapport) | done | S |  |  |

## tests-deliverables

done 8 · partial 16 · missing 44

| id | prio | prévu | statut | effort | dépend de | reste à faire |
|---|---|---|---|---|---|---|
| 13-jeu-reel | deliverable | semaines 9–10 tests et soutenance (needed earlier: rules tuning S5, model choice §8 in S6–7) | missing | L | PH1-macro-heure-minute, PH1-t21-fixture-17 | Collect ~50 real emails (macro, 'Exporter la sélection' or OWA/new Outlook export). Keep the raw files outside git, because the repo is public. Anonymize names, addresses, IPs, tenant ids, DKIM/ARC/X-MS-Exchange headers, Message-ID domains, phone/CIN numbers and attachment contents. Define a label file per email (F5 category + expected events: title, start, end, place, type) and label by hand. Commit the result with a loader test. While doing this, check whether windows-1256 or other charset tables are needed (design §13) and whether any Date header has no zone (PH1-date-sans-fuseau). Note (phase 6): `supmail evaluer` reads every file as an imported copy, so a macro export loses X-SupMail-Entetes and X-SupMail-Recu; an internal Exchange sender without an SMTP address (X-SupMail-Expediteur: sans-adresse-smtp) or a file without Date is quarantined there and never reaches the AI (tests/evaluation/LISEZMOI.md). Leave such emails out of the set or count them apart. |
| 13-jeu-pieges | deliverable | semaines 3–4 sécurité (consumed again in S9–10) | done | M |  | Phase 6: 23 traps in tests/fixtures/pieges/ (table in LISEZMOI.md), each with an expected-outcome file NN-nom.attendu: ratio bomb, 42.zip-style nesting, overlapping entries, ../ path, devoir.pdf.exe, RLO, fake PDF, .docx/.docm/.doc macros, .eml joint, .js, encrypted ZIP, display:none, white on white, zero-width, Cyrillic look-alikes, supc0m.tn, supcom-tn.com, fake « Scolarité SUP'COM » name, DMARC fail, 25 attachments, 21 MB attachment. The nested bomb and the 21 MB attachment are generated at test time into SUPMAIL_TMP; make pieges regenerates the others. Unit tests only: absolute paths, >1000 entries, >500 MB declared, .bat/.vbs/.scr, font-size 0 and comments, EN phrases, fake professor name, SPF/DKIM-only fail, forged X-SupMail-* headers. |
| 13-zip-bombe | P1 | semaines 3–4 sécurité | partial | L | 13-jeu-pieges, 14.3-R5-bibliotheques | Reader, thresholds, bounded inflate, verdict and quarantine are done. Phase 6: traps 01, 02 and 09 (real-size nesting) are blocked end to end in under 1 s, timed against baselines measured in the same process (tests/test_pieges.c). Left: check peak memory. |
| 13-double-extension | P1 | semaines 3–4 sécurité | done | M |  |  |
| 13-macro-office | P1 | semaines 3–4 sécurité (SUSPECT class lands with the S5 classifier) | done | M |  |  |
| 13-texte-cache | P2 | semaines 6–7 IA locale (pare-feu d'extraction) | done | M |  | tests/test_agents_ia.c: trap 06 with an attacking AI answer programmed in the mock server; the email stays SUSPECT and nothing is sent to the AI. |
| 13-domaine-sosie | P1 | semaines 3–4 sécurité | done | S |  |  |
| 13-reponse-ia-invalide | P2 | semaines 6–7 IA locale | done | M |  |  |
| 13-serveur-ia-arrete | P2 | semaines 6–7 IA locale | done | S |  |  |
| 13-evenement-texte | P2 | semaines 6–7 IA locale / 8 calendrier | done | L |  |  |
| 13-precision-regles | NFR | semaine 5 (rules tuning), measured semaines 9–10 | partial | M | 13-jeu-reel, 14.1-S5 | Done in phase 6: `supmail evaluer --sans-ia` reports rules-only accuracy overall and per category, with a confusion matrix (src/cli/evaluation.c, tests/test_evaluation.c). Synthetic set: 93.3 %, no tuning needed. Left: the real labelled corpus (13-jeu-reel). |
| 13-precision-ia | NFR | semaines 6–7 (model choice §8), measured semaines 9–10 | partial | L | 13-jeu-reel, 14.1-S6-7, 13-precision-regles | Done in phase 6: AI-only (agent b without the rules hint; security still runs, SUSPECT never goes to the AI) and combined modes in `supmail evaluer`, with time per email per mode; tested with tests/faux_llama.c. Left: choose the model and prompt on the real corpus until combined reaches 85 %. |
| 13-memoire | NFR | semaines 9–10 tests et soutenance | partial | S | 13-jeu-reel, 13-jeu-pieges | The 23 traps (full pipeline with the mock AI) and the extended mutation harness run in make test, so make asan, make valgrind and make test-linux cover them. Left: run them, run the ~50 real emails once they exist, and record the result for the report. |
| 13-tableau-resultats | deliverable | semaines 9–10 tests et soutenance | partial | S | 13-precision-regles, 13-precision-ia | Done in phase 6: `supmail evaluer --rapport <fichier.md>` writes the three-mode table (accuracy, goal, event recall, mean and max time per email), per-category precision, confusion matrices and the misclassified files. Left: fill it from the real corpus and the real model, and put it in the report and slides. |
| 14-question-date | deliverable | — | missing | S |  | Ask the supervisor, record the dates (README or docs), and re-plan weeks 3–10 against them. |
| 14.1-S1-2 | P1 | semaines 1–2 fondations | partial | S | PH1-t21-ctrl-c, PH1-t21-capture-objet-accentue, PH1-t21-capture-reunion, PH1-t21-surveiller-stocke, PH1-t21-fixture-17, PH1-t21-readme-resultats | Close the PH1-t21-* items. |
| 14.1-S3-4 | P1 | semaines 3–4 sécurité | done | L |  |  |
| 14.1-S5 | P1 | semaine 5 P1 | partial | L | 14.1-S3-4 | C side done: rules classifier (F5/F6/F8), schema v3 (classifications, evenements, regles, corrections, cache_ia), .ics parser for every calendar part (F10), F14/F15 storage and API, mongoose dashboard server on 127.0.0.1 with the JSON API, surveiller/tableau commands, end-to-end tests. Left: the dashboard page (p3-ui). |
| 14.1-S5-point | deliverable | semaine 5 P1 | missing | S | 14.1-S5 | Hold the checkpoint with a P1 demo; record the decisions (libraries, scope, dates). |
| 14.1-S6-7 | P2 | semaines 6–7 IA locale | partial | L | 8.model-choice, 13-precision-ia | Done in phase 4: AI client, orchestrator v2, agents b, c, e and f, the §7.6 output guard (§7.3 and §7.5 came with phase 2). Left: the model choice on the test set. |
| 14.1-S8 | P2 | semaine 8 calendrier et apprentissage | missing | L | 14.1-S6-7 | Calendar view (month/week), priority agent d, corrections log, a rule proposal after 3 identical corrections. |
| 14.1-S9-10 | deliverable | semaines 9–10 tests et soutenance | missing | L | 13-tableau-resultats, 13-memoire, 14.2-rapport, 14.2-demo | Run the measurements and Valgrind on the full set, write the report, prepare the demo. |
| 14.2-code-source | deliverable | semaines 9–10 | partial | M | 14.1-S6-7, 14.1-S8 | Install instructions for each later dependency: llama.cpp/llama-server, GGUF model download and path, libcurl/cJSON/mongoose/zlib (vendored or pacman). Explain how to launch the dashboard. Add a Linux build of the full app without Outlook and a clean-machine install check. The modules themselves are tracked under 14.1-*. |
| 14.2-macro-guide | deliverable | semaines 1–2 fondations | partial | S | PH1-macro-heure-minute, PH1-t21-capture-reunion, PH1-t21-capture-objet-accentue | Fix the minute rounding; verify accented-subject and meeting captures; handle the deferred macro minors. |
| 14.2-jeu-test-resultats | deliverable | semaines 9–10 | missing | S | 13-jeu-reel, 13-jeu-pieges, 13-tableau-resultats | Package the anonymized 50 real and 20 trap emails with their label and verdict files and the results tables. Do a final anonymization review before pushing, since the GitHub repo is public. |
| 14.2-rapport | deliverable | semaines 9–10 | missing | L | 13-tableau-resultats, PH1-limites-connues | French report: architecture, design calls (design §14), security layers and their tests, results tables, known limits (design §10 + PH1-limites-connues). |
| 14.2-demo | deliverable | semaines 9–10 | missing | M | 13-zip-bombe, 13-texte-cache, 14.1-S5 | Slides, a demo script and data folder, and a rehearsal with the trap emails through the dashboard. |
| 14.3-R1-nouvel-outlook | deliverable | semaine 1 | partial | S |  | Ask the team and target students which Outlook they run (classic, new or OWA) and record it. Export a real .eml from new Outlook (olk.exe is on the dev PC) or OWA and run supmail importer on it. Add step-by-step export instructions to the guide. |
| 14.3-R2-macros-bloquees | deliverable | semaine 1 | done | S |  |  |
| 14.3-R3-ia-lente | deliverable | semaines 6–7 IA locale | partial | M | 10.3-gguf-path, 13-jeu-reel | Done: AI on/off (ia_active, --sans-ia), fallback to rules-only on timeout or server down, installer-ia.ps1 -Modele 1.5b, mesurer-ia.ps1 for time and RAM. Left: the GGUF path in the settings and the benchmark on the 8 GB target. |
| 14.3-R4-dates-fr | deliverable | semaines 6–7 IA locale | partial | M | 13-jeu-reel | Done: src/agents/dates_texte.c (French dates, relative dates from the send date, else the reception date), the 7.6 date checks in garde_fou.c, and the agent c prompt. Left: cases from the real corpus, and two known limits of the wiring: agent c reads the stored masked extract, so a date after the 1,500th character is not read; a sentence that only says « reporté » (« L'examen du 16 décembre est reporté au 18 ») keeps both dates, the old one included. |
| 14.3-R5-bibliotheques | deliverable | semaine 5 point d'étape | partial | S |  | Get written approval of the library list before adding zlib, cJSON, libcurl and mongoose. Keep the UI behind an interface so an ncurses fallback stays possible. |
| 14.3-R6-perimetre | deliverable | semaine 5 P1 | missing | S | 14-question-date | Write the P1 cut (F1–F3, F5, F6, F8, F10, F14, F15, S3–4 security, simple dashboard) and the list of deferred P2/P3 items. Re-plan against the confirmed deadline. The delivery itself is tracked by 14.1-S3-4 and 14.1-S5. |
| PH1-t21-ctrl-c | phase1-leftover | semaines 1–2 fondations | partial | S |  | Run supmail surveiller in a console and press Ctrl+C during a pass. Check exit code 0, 'Surveillance arrêtée.', the lock released and the log closed. Note the result in the ledger. |
| PH1-t21-capture-texte-pdf | phase1-leftover | semaines 1–2 fondations | done | S |  |  |
| PH1-t21-capture-objet-accentue | phase1-leftover | semaines 1–2 fondations | missing | S |  | Send yourself an email with an accented subject, run analyser on the capture, and confirm the subject decodes correctly. |
| PH1-t21-capture-reunion | phase1-leftover | semaines 1–2 fondations | missing | S |  | Have another account send a meeting request (an organizer may not receive their own). Check X-SupMail-Type: reunion and an invitation.ics part via analyser, and that the macro did not save or move the item (GetAssociatedAppointment(False), :360). |
| PH1-t21-surveiller-stocke | phase1-leftover | semaines 1–2 fondations | missing | S | PH1-t21-capture-objet-accentue, PH1-t21-capture-reunion | Run supmail surveiller --conserver (or copy the captures first) and record the rows with lister/afficher. Without --conserver, the two real captures are deleted from depot/ after storing; they are the only copies, and fixture 17 needs one as its source. |
| PH1-t21-fixture-17 | phase1-leftover | semaines 1–2 fondations | missing | M | PH1-macro-heure-minute | Copy one capture out of depot/ first. Anonymize names, addresses, IPs, the tenant id (X-MS-Exchange-*), DKIM/ARC/Authentication-Results values and the Message-ID domain, and replace the real PDF with a dummy one: the repo is public. Write the .attendu, update test_cli_importer_puis_lister to 17/16/15, run make test, and commit 'test: acceptation de la phase 1 et capture réelle anonymisée'. |
| PH1-t21-readme-resultats | phase1-leftover | semaines 1–2 fondations | missing | S | PH1-t21-fixture-17 | Add the Phase 1 acceptance results: tests, ASan/Valgrind, real Outlook captures. |
| PH1-workspace-sdd | phase1-leftover | semaines 1–2 fondations | missing | S | PH1-t21-fixture-17 | When Task 21 closes, move the deferred minors and standing rulings into a tracked file (docs/ or GitHub issues), then delete or archive the workspace. |
| PH1-docker-path | phase1-leftover | semaines 1–2 fondations | done | S |  |  |
| PH1-date-sans-fuseau | phase1-leftover | semaines 9–10 (corpus check) | partial | S | 13-jeu-reel | Check the real corpus for Date headers without a zone. If SUP'COM systems send them, assume Africa/Tunis (+0100) instead. |
| PH1-corps-indisponible-non-teste | phase1-leftover | semaines 1–2 fondations | missing | S |  | Capture an S/MIME or IRM email, or hand-write a headers-only fixture of that shape, and add it with its .attendu. |
| PH1-macro-budget-pj | phase1-leftover | semaines 1–2 fondations | partial | S |  | Capture an email whose attachments total more than 25 MB. Check X-SupMail-PJ-Ignoree raison=taille and that the .eml stays under 25 MB and is stored. |
| PH1-macro-entetes-banniere | phase1-leftover | semaines 1–2 fondations | partial | S |  | Feed NettoyerEntetes a header block with a banner line ('Microsoft Mail Internet Headers Version 2.0') and leading blank lines, through a temporary test sub or an on-prem/PST message, and confirm the .eml parses SM_OK. Otherwise record it as an untested known limit. |
| PH1-macro-irm-guard | phase1-leftover | semaines 1–2 fondations | partial | S |  | Capture an IRM-protected email and confirm there is no prompt and the file has headers only plus X-SupMail-Corps: indisponible. |
| PH1-limites-connues | phase1-leftover | semaines 9–10 (rapport) | partial | S |  | Add a French 'Limites connues' section (README or docs/) covering these and design §10, and reuse it in the report. |
| PH1-getenv-ansi | minor | — (deferred) | missing | S |  | Add a pf_getenv to the platform layer that uses _wgetenv on Windows; test with an accented value. |
| PH1-pf-lister-dossier-absent | minor | — (deferred) | missing | S |  | Treat ERROR_PATH_NOT_FOUND as an empty list, document the contract in plateforme.h:22-24, add a test. |
| PH1-bd-creation-concurrente | minor | — (deferred) | missing | S |  | Re-read user_version after BEGIN IMMEDIATE (or use CREATE TABLE IF NOT EXISTS) and add a two-connection test. Fold this into the schema v2 migration code. |
| PH1-renommer-posix-course | minor | — (deferred) | missing | S |  | Use link()+unlink(), or renameat2(RENAME_NOREPLACE) where available. |
| PH1-ctrl-c-entre-passes | minor | — (deferred) | missing | S |  | Pass the stop flag into intake_passe and break between files; add a test. |
| PH1-macro-echec-sans-resume | minor | — (deferred) | missing | S |  | Move the cleanup to a label reached through Resume (e.g. Resume Nettoyage) so the handler is cleared first. |
| PH1-macro-chemins-ansi | minor | — (deferred) | missing | M |  | Switch to Scripting.FileSystemObject / ADODB for paths and read the environment through WScript.Shell; test with a Unicode profile path. |
| PH1-macro-content-id-inline | minor | — (deferred) | missing | S |  | Mark an attachment inline only when the HTML body references cid:<id> (or PR_ATTACH_FLAGS says hidden); otherwise write it as an attachment. |
| PH1-macro-adresse-x500 | minor | — (deferred) | missing | S |  | Try PR_SMTP_ADDRESS / PR_SENDER_SMTP_ADDRESS through PropertyAccessor before falling back, and log when no SMTP address is found. |
| PH1-macro-compte-export | minor | — (deferred) | missing | S |  | Make SupMail_Capturer return success and count only the files written. |
| PH1-empreinte-champs-bruts | minor | — (deferred) | missing | M |  | Hash the parsed UTC date and a whitespace-normalized subject, exclude the macro-generated invitation.ics, and bump to supmail-empreinte-v2 with a migration note. |
| PH1-entetes-supmail-import | minor | semaines 3–4 sécurité (sender verification relies on it) | done | S |  |  |
| PH1-corps-indisponible-avertissement | minor | semaines 3–4 sécurité | missing | S | PH1-corps-indisponible-non-teste | Add AV_CORPS_INDISPONIBLE, set from the header; update the names table and a fixture. |
| PH1-fixture-09-ecart | minor | — (deferred) | missing | S |  | Regenerate the fixture 09 headers in the exact macro shape and update its .attendu. |
| PH1-analyseur-cas-limites | minor | — (deferred) | missing | S |  | Accept whitespace before ':' in field names; emit the rest as text on an unclosed tag; keep text past a NUL or flag it; use ptrdiff_t/size_t with a sentinel; add tests. |
| PH1-importer-messages | minor | — (deferred) | missing | S |  | Tell 'lock held' apart from other errors; continue past a failed copy and report the failures. |
| PH1-tests-linux-accents | minor | — (deferred) | missing | S |  | Fall back to $(CURDIR) when cygpath is missing; assert the imported file is stored; add an accented-argv CLI test (wmain/GetCommandLineW path). |
| PH1-journal-fleche | minor | — (deferred) | missing | S |  | Use ASCII '->', or write a UTF-8 BOM to supmail.log. |
| PH1-macro-heure-minute | minor | semaines 1–2 fondations (blocks fixture 17) | missing | S |  | Compute the offset once (LocalTimeToUTC(d) - d, rounded to 15 min) and add it to the full-precision local time. Re-run a capture to confirm the seconds. |
| PH1-macro-type-mime-absent | minor | — (deferred) | missing | S |  | Map common extensions (.pdf, .docx, .png…) to MIME types when the tag is empty; the magic-byte layer will still compute type_reel. |

