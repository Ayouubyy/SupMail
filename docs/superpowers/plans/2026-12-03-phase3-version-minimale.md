# SupMail Phase 3 — minimum version P1 (spec week 5) — design and plan

> **For agentic workers:** test-first for every function (tests/mini_test.h; one `tests/test_<module>.c` per module; suite registered in tests/test_main.c). The full `make test` passes with zero warnings. Commit messages are in French, with no attribution trailer. The audit details for these requirements are in `p3-items.md`; its path is given to each agent.

**Goal.** Every stored email gets a category (rules only for now) and its `.ics` invitations become calendar events with a priority. The student sees and corrects everything on a local web dashboard at `http://127.0.0.1:8080`.

**Covers:**
- F5, F6, F8, F9 (for rules), F10, F12, F14, F15;
- §9 (classifications, evenements, regles, corrections, cache_ia);
- §10.1, 7.7 (loopback, escaping), NFR-ergo (French, a correction in 2 clicks), NFR-perf-rules.

## Decisions (recommended)

- **Categories**: `COURS, DEVOIR, EXAMEN, ADMINISTRATION, CLUB, EVENEMENT, OPPORTUNITE, PERSONNEL, PUBLICITE, SUSPECT`, plus `INCONNU` (no rule fired). They are stored as these ASCII names and shown with accents in the UI (ÉVÉNEMENT, OPPORTUNITÉ, PUBLICITÉ).
- **Rules classifier (agent a, `src/agents/regles.{h,c}`).** It scores the 10 categories from three kinds of signal:
  1. **Rules from the database** (`regles` table: `champ` is `expediteur`, `domaine` or `mot_cle`, with `valeur`, `categorie`, `origine` and `utilisations`): an exact sender match is +6, a domain match +3.
  2. **Built-in French/English keyword lists per category**, matched on the subject (×2) and the cleaned text (×1). Matching is accent- and case-insensitive, on whole words. The lists are in the plan's appendix.
  3. **Structure:**
     - `@supcom.tn` or a subdomain: +1 to COURS, DEVOIR, EXAMEN and ADMINISTRATION;
     - an attached `.ics`: +2 EVENEMENT;
     - `List-Unsubscribe`, or "désabonner" / "unsubscribe" in the text: +3 PUBLICITE;
     - a personal domain (gmail.com, yahoo.*, hotmail.*, outlook.*) with no other signal: PERSONNEL.

  The highest score wins.
  - **confiance** = 0.5 + 0.5·(best − second)/(best + 1), capped at 0.95. It is 0.9 when a sender rule and a keyword agree, which is the spec §8 "very sure rule".
  - **Tags**: up to 5, from the keywords that matched.
  - **Justification**: at most 120 code points, in French (e.g. « expéditeur connu scolarite@… + mot-clé « examen » »), with no link.
  - If no signal fires: INCONNU with confiance 0.3.
- **F8.** If the security layer set `suspect`, the category is SUSPECT with confiance 1.0 and source `regle`, and nothing can change it except the user.
- **F9.** confiance < 0.6 → statut `a_verifier`. Otherwise `traite`, unless security already set `quarantaine`.
- **`.ics` parser (`src/agents/ics.{h,c}`, hand-written per §12):**
  - Parsing:
    - unfold continuation lines;
    - property parameters;
    - TEXT unescaping (`\\` `\,` `\;` `\n`);
    - VCALENDAR `METHOD`;
    - for each VEVENT: `UID`, `SUMMARY`, `LOCATION`, `DESCRIPTION`, `DTSTART`, `DTEND` or `DURATION`, `STATUS`, `SEQUENCE`.
  - Time zones:
    - `...Z` is UTC;
    - `TZID=X` uses that VTIMEZONE's `STANDARD`/`DAYLIGHT` `TZOFFSETTO` (the observance in effect at that date when both are present), else Africa/Tunis +01:00;
    - a floating time is Africa/Tunis;
    - a date-only value is an all-day event.
  - `METHOD:CANCEL` or `STATUS:CANCELLED` → the event is marked cancelled (deleted) when its UID is already known.
  - Limits: 1,000 lines of 8 KB, 50 events per file.
- **Event type**, from keywords in SUMMARY/DESCRIPTION: examen / DS / contrôle / partiel / rattrapage → `examen`; TP / devoir / rendu / remise / compte rendu → `devoir`; atelier / workshop / formation / séance → `atelier`; anything else → `autre`.
- **Deadline priority (agent d, `src/agents/echeances.{h,c}`):**
  - `examen` or `devoir` within 3 days → `haute`;
  - `examen` within 14 days, or `devoir` within 7 days → `normale`;
  - `atelier` or `autre` within 2 days → `normale`;
  - everything else → `basse`;
  - past events → `basse`; an event is past only once it has ended (DTEND excluded; all-day: the next midnight), and the time left is 0 while it runs (ruling R7).
  - It's a pure function of (type, start, end, now).
- **Schema v3** (after Phase 2's v2):
  - `classifications(email_id PK, categorie, etiquettes TEXT /* "a,b,c" */, confiance REAL, justification, source CHECK in ('regle','ia','utilisateur'), maj_le)`
  - `evenements(id, email_id, uid, titre, debut, fin, journee INTEGER, lieu, type CHECK, priorite CHECK, source CHECK in ('ics','texte','utilisateur'), annule INTEGER DEFAULT 0, maj_le)`, plus a unique index on (email_id, uid) when uid isn't empty
  - `regles(id, champ CHECK, valeur, categorie, origine CHECK in ('defaut','manuelle','apprise'), utilisations INTEGER DEFAULT 0, active INTEGER DEFAULT 1, cree_le)`
  - `corrections(id, email_id, ancienne, nouvelle, date)`
  - `cache_ia(empreinte_prompt PK, reponse, date)`
  - default rules seeded:
    - `scolarite@supcom.tn` → ADMINISTRATION;
    - `supcom.tn` → (no category, structure bonus only);
    - club senders by name keyword (GDG, ENACTUS, IEEE, Junior Entreprise, MLS, SC) → CLUB, as mot_cle rules.
- **Web (`src/web/`), using mongoose 7.24 vendored in `third_party/mongoose` and cJSON 1.7.19 in `third_party/cjson`:**
  - It listens on `http://127.0.0.1:<port>` only (8080 by default). Requests whose `Host` isn't `127.0.0.1:<port>` or `localhost:<port>` get **403**, to stop DNS rebinding.
  - Each start creates a random 128-bit **token**, embedded in the served `index.html` (`<meta name="jeton">`). Every POST must send it in `X-SupMail-Jeton`, and an `Origin`, if present, must match; otherwise **403**.
  - Responses carry `Content-Security-Policy: default-src 'self'; img-src 'self'; style-src 'self'; script-src 'self'; frame-ancestors 'none'`, `X-Content-Type-Options: nosniff` and `Referrer-Policy: no-referrer`.
  - Static files (`index.html`, `app.js`, `style.css`) are **embedded in the executable** as C string literals (`src/web/ressources.c`), so `supmail.exe` stays a single file.
  - The front-end inserts data with **`textContent` only**, never `innerHTML` with email data. The email HTML is **never** served: only the cleaned, masked extract.
  - **API (JSON):**
    - `GET /api/tableau` returns:
      - counts per category since the last visit;
      - `a_faire`: examen and devoir events in the next 7 days, sorted by priority then date;
      - `a_verifier`: up to 50 emails with statut `a_verifier`;
      - `quarantaine`: up to 50 emails with their alert rules and details.
    - `GET /api/emails?statut=&categorie=&page=`
    - `GET /api/email/<id>`: fields, classification, attachments with verdicts, alerts, events.
    - `POST /api/email/<id>/categorie {"categorie":…}` (F14 "Changer"; records a correction, F15; source becomes `utilisateur`; statut becomes `traite`).
    - `POST /api/email/<id>/confirmer` (statut becomes `traite`, source kept, no correction).
    - `POST /api/email/<id>/ignorer` (statut becomes `traite` and an `ignore` flag is stored in classifications.etiquettes; recommended).
    - `POST /api/evenement/<id>/supprimer` (annule = 1; F14).
    - `POST /api/visite` (stores `derniere_visite` in `reglages`).
  - **UI (French):**
    - one page with four blocks:
      - Nouveautés, as counters;
      - À faire (7 jours);
      - À vérifier, with buttons Confirmer, a category select and Ignorer;
      - Quarantaine, with the reason;
    - each email row shows sender, subject, category, tags and justification;
    - a category correction is 2 clicks: open the select, pick.
- **CLI.**
  - `supmail surveiller [--port N] [--sans-web]` runs the watcher passes and the web server in one loop (mongoose poll at 100 ms, a pass every second).
  - `supmail tableau [--port N]` runs the web server only.
  - `lister` and `afficher` show category, confidence and events.
  - Terminal output strips C0/C1 control characters from email-derived strings (7.7-terminal-escaping).
- **Orchestrator v1 (`src/agents/orchestrateur.{h,c}`):**
  1. `securite_analyser` (Phase 2).
  2. Rules classifier on the cleaned text.
  3. F8 / F9.
  4. `.ics` parts → events.
  5. Agent d → priorities.
  6. One `stockage_enregistrer` transaction stores the email, its pieces, alerts, classification and events.

  Phase 4 slots the AI agents b, c and f between steps 2 and 4.

## Work split

**Round 1, in parallel. No storage dependency:**
- **R1-a:** `src/agents/categories.{h,c}` (the enum, names, display names) and `src/agents/regles.{h,c}`.

  ```c
  typedef struct { const char *champ, *valeur; Categorie categorie; } RegleClassement;
  typedef struct { Categorie categorie; char etiquettes[5][32]; int nb_etiquettes; float confiance; char justification[364]; /* 120 code points × up to 3 bytes + NUL */ } Classification;
  int regles_classer(const Email *e, const char *texte_nettoye, int suspect, const RegleClassement *regles, size_t nb, Classification *out);
  ```
  Tests cover every category, with a fixture-like email per category, plus INCONNU, SUSPECT, a known sender + keyword reaching 0.9, the 120-point justification and accent-insensitive matching.
- **R1-b:** `src/agents/ics.{h,c}` and `src/agents/echeances.{h,c}`.

  ```c
  typedef enum { EVT_EXAMEN, EVT_DEVOIR, EVT_ATELIER, EVT_AUTRE } TypeEvenement;
  typedef enum { PRIO_HAUTE, PRIO_NORMALE, PRIO_BASSE } Priorite;
  typedef struct { char uid[256]; char *titre, *lieu, *description; int64_t debut, fin; int journee; int annule; TypeEvenement type; } EvenementIcs; /* strings in the arena */
  int ics_analyser(Arene *a, const unsigned char *d, size_t n, const char *methode_annoncee /* Content-Type method or NULL */, EvenementIcs **evts, size_t *nb);
  TypeEvenement evenement_type(const char *titre, const char *description);
  Priorite echeance_priorite(TypeEvenement t, int64_t debut, int64_t fin, int64_t maintenant);
  ```
  Tests: fixture 08's ICS (empty VCALENDAR → 0 events), a real-shaped Outlook invitation with VTIMEZONE (W. Central Africa / Africa/Tunis), UTC, a date-only value, folded lines, escapes, CANCEL, DURATION, limits, and the priority table.
- **R1-c:** vendor mongoose 7.24 and cJSON 1.7.19 (record the version and SHA-256 in `third_party/*/VERSION`; Makefile: vendored code with `-w -std=gnu11`, plus `-lws2_32 -liphlpapi` on Windows).
  - `src/web/serveur.{h,c}`:

    ```c
    typedef struct ServeurWeb ServeurWeb;
    typedef int (*GestionnaireApi)(void *contexte, const char *methode, const char *chemin, const char *corps, size_t n, Chaine *reponse_json, int *statut_http);
    int serveur_demarrer(ServeurWeb **s, int port, GestionnaireApi g, void *contexte);
    void serveur_poll(ServeurWeb *s, int ms);
    void serveur_arreter(ServeurWeb *s);
    const char *serveur_jeton(const ServeurWeb *s);
    ```
  - It serves the embedded static files, the Host check, the token and Origin checks on POST, the security headers and the 127.0.0.1 bind; anything under `/api/` goes to the handler.
  - Tests use mongoose's own client in the same event loop:
    - a GET of `/` returns the token meta;
    - a wrong Host gets 403;
    - a POST without the token gets 403;
    - a POST with the token reaches the handler;
    - the CSP header is present;
    - binding to 0.0.0.0 is impossible through the API.
  - The static files are a placeholder page; round 2 writes the real UI.

**Round 2 (after Phase 2 integration and round 1), one agent:**
- schema v3, the storage APIs, the seeded rules and the orchestrator;
- the `/api` handlers over storage;
- the real `index.html` / `app.js` / `style.css`;
- the CLI (surveiller with the web server, tableau, the columns in lister/afficher, terminal escaping);
- end-to-end tests that put fixtures through the pipeline and check category and events, then drive the API through the web handler.

## Appendix: built-in keywords (accent- and case-insensitive, whole words)

| Category | Keywords |
|---|---|
| COURS | cours, chapitre, support, polycopié, slides, diapositives, séance de cours, amphi, td, travaux dirigés, lecture, course, lecture notes |
| DEVOIR | devoir, tp, travaux pratiques, compte rendu, rendu, remise, à rendre, date limite, deadline, projet, mini-projet, homework, assignment, submission |
| EXAMEN | examen, ds, devoir surveillé, contrôle, partiel, rattrapage, épreuve, convocation, session principale, session de contrôle, calendrier des examens, exam, midterm, final |
| ADMINISTRATION | scolarité, inscription, réinscription, attestation, certificat, relevé de notes, frais, paiement, bourse, administration, direction des études, emploi du temps, absence, règlement |
| CLUB | club, gdg, enactus, ieee, junior entreprise, mls, sc, assemblée générale, adhésion, membres du club |
| EVENEMENT | événement, conférence, forum, atelier, workshop, hackathon, séminaire, journée, invitation, webinaire, cérémonie, compétition |
| OPPORTUNITE | stage, pfe, offre, emploi, recrutement, candidature, internship, job, bourse d'études, programme d'échange, concours, opportunité |
| PERSONNEL | (no keywords: personal sender domain + no institutional signal) |
| PUBLICITE | promo, promotion, réduction, offre spéciale, soldes, newsletter, désabonner, unsubscribe, publicité, abonnez-vous, gratuit, % |
