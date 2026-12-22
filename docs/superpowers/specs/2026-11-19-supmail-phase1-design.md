# SupMail — Phase 1 (Fondations) design

Date: 2026-11-19
Source: *Cahier des charges — Trieur intelligent d'e-mails Outlook pour étudiants SUP'COM* (Nov 10, 2026), referred to below as "the spec". Section numbers like §7.1 point into it.

Items marked **(call)** are decisions made while designing, not taken from the spec. They can be overridden.

---

## 1. Intent

SupMail sorts a SUP'COM student's Outlook mail locally, in C, with no network and no credentials. Phase 1 is weeks 1–2 of the spec's plan (§14.1): get every incoming email out of Outlook, parse it correctly, and store it reliably. Every later phase (security layers, rules classifier, AI agents, calendar, dashboard) reads what Phase 1 produces, so this phase has to be solid on three things:

- **Never lose an email** (§11 Fiabilité): a file leaves the drop folder only after its data is safely committed.
- **Never crash on hostile input** (§11 Robustesse): the parser treats every byte as untrusted and has hard limits.
- **Never write to Outlook** (§7.7): the macro only reads.

It's also a first-year project the team must defend at the soutenance (§3 objectifs pédagogiques), so the code has to be readable: one module per concern, French identifiers and comments, small functions, tests that show how each piece behaves.

## 2. Scope

### Goals (Phase 1)

| ID | What | Spec |
|----|------|------|
| G1 | VBA macro that captures every new email (and meeting invitation) as a `.eml` in the drop folder | F1 |
| G2 | C watcher that processes each new `.eml` exactly once, with deduplication | F2 |
| G3 | MIME parser: headers, text and HTML bodies, base64 / quoted-printable, charsets, attachment list | F3 |
| G4 | Manual import of a folder of `.eml` files | F4 |
| G5 | Local SQLite storage for emails, attachment metadata and alerts | §9 |
| G6 | Build for Windows (MinGW-w64) and Linux, zero warnings; unit tests; memory checks on Linux | §11, §12 |
| G7 | A small command-line tool to inspect what was captured (the dashboard comes in week 5) | — **(call)** |

### Non-goals (later phases)

- Security layers §7.1–7.6: gate policies (20 attachments, 20 MB per attachment, 50/min rate limit, required headers), ZIP firewall, magic bytes, macro detection, hidden-text removal, injection detection, sender verification, PII masking, output guard. Phase 1 only has the limits a parser needs to stay safe (§7.4 below).
- Rules classifier, AI client and agents, `.ics` parsing, calendar, dashboard, learning from corrections.
- Catching up on emails that arrived while Outlook was closed (§10 lists the workaround).

### Anti-goals (failure even if it "works")

- An email file deleted before its data is committed, or deleted after a failure.
- Any crash, hang or unbounded memory use on a malformed or oversized `.eml`.
- The macro modifying, moving, flagging or saving any Outlook item, or showing a blocking dialog.
- Personal data in log files (subjects, bodies, addresses). Logs hold file names, ids and error codes only. This anticipates §7.5.
- Any outbound network traffic.

## 3. Constraints

- C11, GCC via MinGW-w64 + `make` on Windows 10/11; must also build on Linux (§12).
- `-Wall -Wextra` with no warnings (§11). **(call)** Add `-Wpedantic` and build our own code with `-Werror`.
- Classic Outlook only (Microsoft 365 / Office 2019+). The dev PC has both classic Outlook (`OUTLOOK.EXE`) and the new Outlook (`olk.exe`); only classic runs VBA.
- Libraries need the supervisor's approval (§12). Phase 1 uses only SQLite. Everything else in the spec's "à écrire soi-même" list that Phase 1 touches (MIME, base64, QP) is written by hand.
- Valgrind and AddressSanitizer don't work with MinGW on Windows. Memory checks run in a Linux Docker container (Docker Desktop is installed on the dev PC).

## 4. Approaches considered (capture format)

Classic Outlook can't save an email as `.eml`: `MailItem.SaveAs` only offers `.msg`, `.txt`, `.rtf`, `.html`, `.mht`, `.doc`, templates and vCard/iCal.

1. **The macro rebuilds a `.eml` (chosen).** It reads the email's original internet headers from the item (MAPI property `PR_TRANSPORT_MESSAGE_HEADERS`, the same text Outlook shows under *Message options*), then writes the text body, HTML body and attachments as new MIME parts. The C program reads only standard `.eml`, so manual imports (F4) of files exported from Outlook Web or Thunderbird use the same parser, and test emails are hand-written text files. Cost: ~150 lines of VBA, and the body isn't byte-identical to the original (Outlook has already decoded it; attachments are byte-identical).
2. **Save `.msg` and parse it in C.** One line of VBA, but `.msg` is an OLE compound file with MAPI property streams: a second, harder binary parser on top of MIME, and F4 would still need the `.eml` parser.
3. **One folder per email** (headers.txt, body.html, attachments/). Simplest VBA, but an invented format, and F4 would still need an `.eml` parser.

Picked by the user: **1**, because it matches F1/F3/F4 and keeps a single input format.

## 5. Architecture

```
Classic Outlook
  └─ VBA macro (NewMailEx event, or "Exporter la sélection")
       └─ writes depot/YYYYMMDD-HHMMSS-xxxxxxxx.eml.tmp, then renames it to .eml

supmail surveiller          (supmail importer <dir> copies files into depot/)
  └─ intake: every second, list depot/*.eml in name order; for each file:
       ├─ size > 25 MB?          → quarantine
       ├─ mime: parse            → Email (headers, text, HTML, attachments)
       │    structural failure   → quarantine
       ├─ fingerprint (SHA-256 over normalized fields)
       ├─ storage: already seen? → duplicate, file removed
       ├─ [Phase 2: security layers plug in here]
       └─ storage: one transaction (emails + pieces_jointes)
            committed            → file removed (or moved to traites/ with --conserver)
            failed               → file stays in depot/, retried later
```

### Data folder

One folder holds everything (§9). **(call)** Default `%LOCALAPPDATA%\SupMail\` on Windows, `$XDG_DATA_HOME/supmail` (or `~/.local/share/supmail`) on Linux. Override with `--donnees <dir>` or the `SUPMAIL_DONNEES` environment variable. The macro has the same default as a constant at the top of the module.

```
SupMail/
  depot/          drop folder, written by the macro and by `importer`
  quarantaine/    files rejected by intake, kept whole, never deleted
  traites/        processed files, only when run with --conserver (development)
  journal/        supmail.log (C program), capture.log (macro)
  supmail.db      SQLite database
  supmail.lock    held by the process that is processing depot/
```

### Repository layout

Follows §12, plus `src/util` and `third_party` **(call)**:

```
capture/            SupMailCapture.bas, ThisOutlookSession.txt, GUIDE_ACTIVATION.md
src/main.c          command-line entry point
src/util/           arena, sha256, plateforme (files, paths, time), journal (logging), chaine (byte buffers)
src/intake/         surveillance du dépôt, traitement d'un fichier, import
src/mime/           en-têtes, adresses, dates, RFC 2047/2231, base64, QP, jeux de caractères, arbre MIME, HTML→texte
src/storage/        stockage.h (interface) + stockage_sqlite.c
src/security/ src/agents/ src/ai_client/ src/web/   (empty until later phases)
third_party/sqlite/ sqlite3.c, sqlite3.h (amalgamation, vendored)
tests/              mini_test.h, test_*.c, fixtures/*.eml, docker/Dockerfile
docs/               cahier des charges, this design, later the technical report
Makefile
```

## 6. The capture macro (`capture/`)

**Hook.** `Application_NewMailEx(EntryIDCollection)` in `ThisOutlookSession` (the only place Outlook events can live). It splits the comma-separated EntryIDs and calls `SupMail_Capturer(item)` from the `SupMailCapture` module. A second public macro, `SupMail_ExporterSelection`, exports the currently selected emails. It's used for history, for folders the catch-up doesn't scan, and for testing without waiting for new mail **(call)**. *(After the Phase 1b review)* A third one, `SupMail_Rattraper`, is the catch-up described below. `ThisOutlookSession` runs it from `Application_Startup`, and again once the first send/receive has finished: a `WithEvents` handler on `Session.SyncObjects(1).SyncEnd` runs it the first time the event fires.

**Catch-up** *(after the Phase 1b review)*. `NewMailEx` doesn't report mail that arrived while Outlook was closed. In Cached Exchange Mode it also misses mail that a sync copies into the OST in bulk, and the startup run often comes before that sync. The catch-up works like this:
- It exports the Inbox and Junk (`olFolderJunk`, 23) items whose delivery time is at or after the **start point** minus 10 minutes, oldest first. The start point is one UTC line in `journal\derniere-capture.txt`. Re-exported items are removed as duplicates by F2. A Junk folder that can't be read is logged and doesn't stop the Inbox pass.
- Only the catch-up moves the start point, after a complete pass, to the newest delivery time it saw. A capture made by `NewMailEx` never moves it, so an item that no pass has seen can't be skipped. The start point doesn't move if every capture in the pass failed (depot unreachable, disk full).
- A time with no plausible year (outside 1980–4000; Outlook uses 4501 for "none") or more than one day in the future is never written. A file that holds such a time, or isn't in the expected format, is treated like a missing one: the current time is noted and nothing is exported.
- A catch-up requested while another is running is run again right after it.

**Item types.** `MailItem` and `MeetingItem` are captured. Everything else (read receipts, delivery reports, tasks) is skipped with a log line. For a `MeetingItem`, Outlook has already turned the invitation into an item, so there's no `.ics` attachment. The macro calls `GetAssociatedAppointment(False)` and saves it as iCalendar (`olICal`) to a temp file, then attaches it as `invitation.ics`. This gives the week-5 `.ics` parser (F10) real input **(call)**. The `False` argument means nothing is added to the calendar. *(After the Phase 1b review)* The announced method comes from the message class: `text/calendar; method=REQUEST; charset=utf-8` for `IPM.Schedule.Meeting.Request*`, `method=CANCEL` for `IPM.Schedule.Meeting.Canceled*`. Responses (accepted, declined…) get no `.ics`. When it saves the appointment, Outlook may write another `METHOD` line in the file (usually `PUBLISH`). **For F10: in a file that has `X-SupMail-Capture`, take the method from the `Content-Type` `method` parameter, not from the `METHOD` line inside the file.** Otherwise a cancellation would be read as a still-valid event.

**Headers.**
- If `PR_TRANSPORT_MESSAGE_HEADERS` (`http://schemas.microsoft.com/mapi/proptag/0x007D001F`) is present: copy it, minus `MIME-Version`, `Content-Type` and `Content-Transfer-Encoding` (and their continuation lines). The macro re-encodes the body, so those no longer apply. The original `Content-Type` value is kept as `X-SupMail-Type-Origine`. *(After the final review)* Also dropped:
  - any incoming `X-SupMail-*` header, so an outside sender can't forge one;
  - lines that are not `Name: value` fields (such as a banner line), together with their continuation lines;
  - blank lines at the very start.

  If no `From:` field is left after this, the macro falls back to synthetic headers.
- If absent (common for messages sent inside the same Exchange organization): synthesize `From`, `To`, `Cc`, `Subject`, `Date`, `Message-ID` from item properties. Exchange senders are resolved to SMTP via `Sender.GetExchangeUser().PrimarySmtpAddress`, and `Message-ID` comes from `PR_INTERNET_MESSAGE_ID` (`0x1035001F`). Add `X-SupMail-Entetes: synthetiques`. Phase 2 sender checks must read this as "no SPF/DKIM information", not as a failure. *(After the Phase 1b review)* In detail:
  - **Addresses.** Written as `"Name" <address>`: the name is quoted if it's ASCII and an encoded-word otherwise, and the address stands alone if the name is missing or repeats it. The sender falls back to `PR_SENDER_SMTP_ADDRESS`. If no SMTP address is found, `From` has an empty address and `X-SupMail-Expediteur: sans-adresse-smtp` is added.
  - **`To` and `Cc`.** Built from `Recipients` with SMTP addresses (`PR_SMTP_ADDRESS`, then `Address`, then the directory), not from `item.To`, which holds display names only. Each list stops before the recipient that would take it past 200 addresses or 16 KB (UTF-8 bytes, counted high). The value is folded (CRLF + space) after each comma. A cut list adds `X-SupMail-Destinataires: tronques`. Without the cap, an internal mail to more than about 1,200 students would exceed the 64 KB header line (§7.3) and be quarantined.
  - **`Date`.** Taken from `PR_CLIENT_SUBMIT_TIME` (UTC, to the second, part of the fingerprint), else `SentOn`. It is left out when no plausible date exists (a draft).
- Always add `MIME-Version: 1.0`, `X-SupMail-Capture: 1` (format version) and `X-SupMail-Type: mail|reunion`. Also add `X-SupMail-Recu: <delivery time in UTC, RFC 5322>`, with English day and month names hard-coded, because `Format()` is locale-dependent and would give "jeu., 19 nov.". *(After the Phase 1b review)* The time is `PR_MESSAGE_DELIVERY_TIME` (`0x0E060040`), read through `PropertyAccessor`: it is already UTC and keeps the seconds. The fallback is `ReceivedTime`, converted with the local offset measured by `LocalTimeToUTC` on the whole minute and rounded to 15 minutes. That offset is added to the full time, because `LocalTimeToUTC` itself rounds to the minute. `X-SupMail-Recu` is left out when the year isn't plausible (Outlook uses 4501 for "no date": drafts, items never delivered) or the time is more than one day in the future. supmail then falls back to `Received:`, `Date`, then the processing time.
- These `X-SupMail-*` headers (`Capture`, `Type`, `Recu`) are written only on the captured email, never inside an embedded message (below).

**Body.** `multipart/mixed` with a random boundary `=_SupMail_<16 hex>`:
1. `multipart/alternative` containing `text/plain; charset=utf-8` (`item.Body`) and, unless the item is plain text, `text/html; charset=utf-8` (`item.HTMLBody`). Both are base64.
2. One part per attachment, base64, with:
   - **Type:** `Content-Type` from `PR_ATTACH_MIME_TAG` (`0x370E001F`). *(After the Phase 1b review)* When that tag is empty, the type comes from the extension (`.pdf`, `.docx`, `.zip`, `.exe`…), and `application/octet-stream` is used for unknown ones. This is only the *declared* type; the real type is checked by magic bytes in Phase 2.
   - **Name:** `Content-Disposition: attachment`, with `filename="…"`. Non-ASCII names use an RFC 2047 `=?UTF-8?B?…?=` encoded-word. *(After the Phase 1b review)* The part is `inline` only when the HTML body cites `cid:<id>` or Outlook hides it (`PR_ATTACHMENT_HIDDEN`, `0x7FFE000B`). A real attachment that happens to carry a Content-ID stays `attachment`.
   - **Content-ID:** from `PR_ATTACH_CONTENT_ID` (`0x3712001F`) when present.
   - **How it's read:** `Attachment.SaveAsFile` to `tmp\` in the data folder, read back with `ADODB.Stream` (binary), base64 via `MSXML2.DOMDocument.6.0` (`dataType = "bin.base64"`), then the temp file is deleted.
   - **Not exported:** OLE objects, by-reference attachments, and attachments over 25 MB get no part. Instead a header `X-SupMail-PJ-Ignoree: <name>; raison=<type|taille|erreur>` is added, so Phase 2 can flag them **(call)**. Without the size limit, a huge attachment would freeze Outlook while VBA encodes it. *(After the final review)* The macro also keeps a size budget for the whole `.eml`, about 24 MB once base64 is counted. An attachment that would push the file past the C side's 25 MB limit is skipped the same way, so the email is still parsed and identifiable.
   - **Embedded Outlook item** ("Transférer comme pièce jointe", `olEmbeddeditem`) *(after the Phase 1b review)*. `SaveAsFile` writes a `.msg` (OLE, not RFC 822). The macro handles it in these steps:
     1. It reopens the copy with `Session.OpenSharedItem`.
     2. It rewrites it with the same header, body and attachment code as the captured email, without `X-SupMail-Capture`, `-Type` or `-Recu`.
     3. It writes the result as a `message/rfc822` part named `<title>.eml`, with `Content-Transfer-Encoding: 8bit` (a `message/rfc822` part can't be base64). The title is cut to 120 characters.

     This is one level only: items embedded in the embedded message stay `.msg`. The reopened item is never saved; it is closed with `olDiscard`. An attachment that the embedded message couldn't export is listed at both levels as `<title>.eml/<name>`, which is how supmail names the inner parts (fixture 19). If the item can't be reopened, isn't a mail or meeting, or doesn't fit the budget, the `.msg` is attached as before, as `<title>.msg` in `application/vnd.ms-outlook`, so Phase 2 doesn't take the OLE file for a legacy Office document. `capture.log` then gets `element joint garde en .msg`.
3. `invitation.ics` for meeting items (above).

**Writing.** Use `ADODB.Stream` in text mode with `Charset = "utf-8"`, written chunk by chunk (never build the whole file as one VBA string: concatenation is quadratic). Then strip the 3-byte BOM by copying from position 3 into a binary stream, and save as `<name>.eml.tmp`. Rename it to `<name>.eml`. *(After the Phase 1b review)* The rename goes through `Scripting.FileSystemObject`, like every other path, because `Name`, `Kill`, `MkDir` and `Environ$` use the ANSI code page and fail on a Windows user name outside it. Line endings are CRLF. File name: `YYYYMMDD-HHMMSS-<8 random hex>.eml`, in UTC to the second, so the name order follows the order of arrival. The catch-up deletes working copies older than one day left in the data folder's `tmp\`, such as a `.msg` that Outlook still held open. It only deletes the names the macro gives: 16 hex digits plus `.bin`, `.msg`, `.eml` or `.ics`.

**Errors.** Each item is wrapped in `On Error GoTo`, and the handler leaves through `Resume` to a clean-up label. Failures go to `journal\capture.log` as the date, the error number, the step and the item type. The error description isn't logged, because it can quote a file name, and the subject and sender are never logged. There are no `MsgBox` calls and no `item.Save`. If a `.tmp` file was started, it's deleted, along with the working copies in `tmp\`. **Static check** *(after the Phase 1b review)*: `grep -n -i -E 'MsgBox|CallByName|\.Save\b|\.(Delete|Move)\b|UnRead *=' capture/SupMailCapture.bas` must print nothing. `FileSystemObject.DeleteFile` passes the check. `CallByName` is refused because it would call `Delete` or `Move` without writing them out. The activation guide documents this check.

**Activation guide** (`GUIDE_ACTIVATION.md`, in French): import the `.bas` file, paste the `ThisOutlookSession` snippet, sign the project with a SelfCert certificate, set Trust Center to *Notifications for digitally signed macros*, restart Outlook, send yourself a test email, check `depot\`. *(After the Phase 1b review)* It also lists the Outlook-only checks still to run (seconds, cancellation, forward as attachment, IRM, catch-up after sync, forced error, attachment budget) under *À vérifier dans Outlook*.

## 7. The C program

### 7.1 Command line (`src/main.c`) **(call)**

All messages are in French.

| Command | Does |
|---|---|
| `supmail surveiller [--conserver]` | Takes the lock, processes `depot/` every second until Ctrl+C (finishes the current file, then exits cleanly). |
| `supmail importer <dossier>` | Copies every `*.eml` in that folder (not recursive) into `depot/` (`.tmp` then rename), under a fresh name in the macro's format so names never collide. If no watcher holds the lock, it runs one processing pass itself. Source files are never modified. |
| `supmail lister [-n N]` | Last N stored emails: id, date, sender, subject, status, number of attachments. |
| `supmail afficher <id>` | One stored email with its attachments and alerts. |
| `supmail analyser <fichier.eml>` | Parses one file and prints its structure (headers, MIME tree, bodies, attachments, warnings) without storing anything. A learning and debugging tool. |

Global option: `--donnees <dir>`. Exit code 0 on success, non-zero on error.

### 7.2 Intake (`src/intake/`)

- **Single processor.** Only the process holding `supmail.lock` reads `depot/`: a `CreateFileW` share mode that allows reading only on Windows, `flock` on Linux. The holder writes what it is doing (`surveiller` or `importer`) into the file, so a process that can't take the lock can tell which one is running and say so. `importer` with a running watcher only copies the files in; with another `importer` running, its copies wait in `depot/` for the next watcher, and it exits with an error that says so.
- **Listing.** `*.eml` only. `.tmp` files are skipped; a `.tmp` older than one hour gets a warning in the log and is left alone. Files are processed in name order, which is arrival order for macro files.
- **Stability (added after the final review).** A file is processed only once its size and modification time have stayed the same for at least 2 seconds, as seen by successive passes. Its timestamp alone isn't trusted, because copies that keep the original date would look old while still being written. `importer` marks the files it has just copied as ready, so they are processed at once. Files dropped by hand into `depot/` still wait.
- **Per file**, in this order (the table in §8 says what happens on each failure):
  1. Size check: more than 25 MB → quarantine (`intake / taille_email`). The file is not read into memory.
  2. Read the whole file into memory.
  3. Parse (`mime_analyser`). A structural failure → quarantine (`intake / eml_mal_forme` or `intake / mime_trop_profond`).
  4. Compute the fingerprint (§7.5).
  5. `stockage_existe(message_id, empreinte)` → duplicate: remove the file, log `doublon`.
  6. Phase 2 stage hook (currently does nothing).
  7. `stockage_enregistrer` in one transaction with `statut = 'recu'`.
  8. After the commit succeeds: remove the file, or move it to `traites/` with `--conserver`.
- **Retry with backoff.** A file that fails for a non-parsing reason (database locked, disk full, I/O error) stays in `depot/`. It's skipped for an increasing number of cycles (1, 2, 4… up to 5 minutes), tracked in memory, so the log doesn't fill up. A restart retries it immediately.
- **Quarantine.** The file is renamed into `quarantaine/` (same volume, so the move is atomic). The database gets an `emails` row with `statut = 'quarantaine'` (whatever fields were parsed; `empreinte` = SHA-256 of the raw file), plus one `alertes_securite` row. If the rename fails, the file stays in `depot/` and is never deleted.
- **Statuses** (ASCII values in the database): `recu` (Phase 1: parsed and stored, not yet classified), `traite`, `a_verifier`, `quarantaine`. The last three are set by later phases, except intake's own quarantine.

### 7.3 MIME parser (`src/mime/`)

**Input.** A byte buffer and its length. It may contain NULs, use CRLF or bare LF line endings (both accepted), and is not assumed to be valid in any way.

**Output.** An `Email` that owns an arena. Everything it points to lives in that arena, and one `email_liberer()` frees it all **(call)**: this makes the zero-leak requirement easy to meet and to prove.

```c
typedef struct {
    char   *nom;            /* décodé (RFC 2231 / 2047), UTF-8, ou "sans_nom_N" */
    char   *type_declare;   /* ex. "application/pdf", en minuscules */
    char   *content_id;     /* NULL si absent */
    int     en_ligne;       /* Content-Disposition: inline */
    const unsigned char *donnees;  /* octets décodés (dans l'arène) */
    size_t  taille;
} PieceJointe;

typedef struct {
    Arene        *arene;
    Entete       *entetes;  size_t nb_entetes;   /* en-têtes de premier niveau, dépliés, dans l'ordre */
    char         *message_id;                    /* sans < >, "" si absent */
    char         *de_nom, *de_adresse, *domaine; /* domaine en minuscules */
    char         *objet;                         /* décodé, UTF-8 */
    int64_t       date_envoi;                    /* UTC, 0 si inconnue */
    int64_t       date_reception;                /* X-SupMail-Recu, sinon 0 (intake met l'heure courante) */
    char         *texte;                         /* corps texte, UTF-8 */
    char         *html;                          /* corps HTML, UTF-8, brut (nettoyage en phase 2) */
    PieceJointe  *pieces;   size_t nb_pieces;
    int           profondeur_max;
    unsigned      avertissements;                /* champ de bits, voir ci-dessous */
} Email;
```

**Warnings (bits).** `AV_SANS_MESSAGE_ID`, `AV_SANS_DATE`, `AV_DATE_INVALIDE`, `AV_CHARSET_INCONNU`, `AV_UTF8_INVALIDE`, `AV_FRONTIERE_NON_FERMEE`, `AV_BASE64_INVALIDE`, `AV_PLUSIEURS_FROM`, `AV_ENTETES_SYNTHETIQUES`, `AV_PJ_IGNOREE`. Warnings never reject an email; Phase 2 decides what they mean.

**Rejections in Phase 1** (structural only) **(call)**:
- no parsable header block (the first line isn't `Name: value`);
- MIME nesting deeper than 10 levels (§7.1's threshold, needed anyway to bound recursion);
- more than 500 parts, more than 1,000 header fields in one part, or an unfolded header line over 64 KB (limits that bound memory and time).

Policy checks (required headers, 20 attachments, 20 MB per attachment) belong to the Phase 2 gate.

**Pieces, one file each:**
- **Headers.** Unfold continuation lines; split on the first `:`; names are case-insensitive; repeated fields are kept in order (`Received`, `Authentication-Results`). Raw UTF-8 in headers is accepted.
- **RFC 2047 encoded-words** in `Subject`, display names and filenames: `=?charset?B|Q?…?=`, with `_` meaning space in Q, and whitespace between adjacent encoded-words dropped. A malformed encoded-word is left as literal text.
- **Content-Type / Content-Disposition parameters.** Quoted strings and backslash escapes; RFC 2231 `param*=utf-8''%C3%A9…` and continuations `param*0*=`, `param*1=`. For an attachment name, prefer `filename` over `name`.
- **Addresses.** `From` gives display name + address. Handle `"Nom, Prénom" <a@b>`, bare `a@b`, `a@b (comment)`, and escaped quotes. Lowercase the domain. More than one address → take the first, set `AV_PLUSIEURS_FROM`.
- **Dates.** RFC 5322 plus the obsolete forms: optional weekday, 2-digit years, named zones (`GMT`, `UT`, `EST`…), missing seconds, trailing comments `(CET)`. Convert to UTC with our own days-from-civil function, since Windows has no `timegm`.
- **Transfer decoding.**
  - base64: skip whitespace and invalid characters (set `AV_BASE64_INVALIDE`) and tolerate missing padding.
  - quoted-printable: soft line breaks `=\r\n` / `=\n`, `=XX` in either case, and invalid sequences passed through literally.
  - `7bit`, `8bit`, `binary` and unknown encodings: passed through as-is.
  - Decoded size is never larger than the input.
- **Charsets → UTF-8.** Built-in tables for `utf-8` (validated, invalid sequences → U+FFFD), `us-ascii`, `iso-8859-1`, `windows-1252`, `iso-8859-15`. Labels are matched case-insensitively with common aliases (`latin1`, `cp1252`, `utf8`). Anything else: bytes go through UTF-8 validation with U+FFFD, and `AV_CHARSET_INCONNU` is set. Macro output is always UTF-8, so this mainly affects F4 imports.
- **MIME tree.** Iterative or recursive with an explicit depth counter. Find the boundaries for each multipart, ignore the preamble and epilogue, and tolerate a missing closing boundary (`AV_FRONTIERE_NON_FERMEE`). `message/rfc822` parts are treated as an attachment named `message.eml` and not parsed further in Phase 1 **(call)**. Body selection: the first `text/plain` and the first `text/html` that aren't `Content-Disposition: attachment`. Every other leaf part is a `PieceJointe`.
- **HTML → text** (`html_vers_texte`), used for the stored extract when there's no text body **(call)**:
  - drop tags and comments, plus the contents of `<script>`, `<style>` and `<head>`;
  - turn `<br>`, `</p>`, `</div>`, `</tr>`, `<li>` into line breaks;
  - decode numeric entities and the common named ones, including French letters, `«»` and `€`;
  - collapse whitespace.

  Hidden-text detection (`display:none`, zero font size, background-colored text) stays in Phase 2 (§7.3 of the spec) and builds on this function.

### 7.4 Storage (`src/storage/`)

`stockage.h` is the only interface the rest of the program sees. The rest of the code never includes `sqlite3.h`, so switching to binary files (the spec's fallback if the supervisor refuses libraries) means rewriting one `.c` file.

```c
int  stockage_ouvrir(Stockage **s, const char *chemin_bd);
void stockage_fermer(Stockage *s);
int  stockage_existe(Stockage *s, const char *message_id, const char *empreinte, int *existe);
int  stockage_enregistrer(Stockage *s, const Email *e, const char *empreinte,
                          const char *statut, const Alerte *alertes, size_t nb_alertes,
                          int64_t *id_email);
int  stockage_lister(Stockage *s, int n, ResumeEmail **res, size_t *nb);  /* + liberation */
int  stockage_obtenir(Stockage *s, int64_t id, FicheEmail **fiche);       /* + liberation */
```

**Connection settings.** WAL journal mode, `busy_timeout` of 5 s, `foreign_keys = ON`, all statements prepared with bound parameters (never building SQL with string formatting). `PRAGMA user_version = 1` marks the schema version so later phases can migrate.

**Schema v1.** Only Phase 1's tables. Later phases add `classifications`, `evenements`, `regles`, `corrections` and `cache_ia` as migrations **(call)**.

```sql
CREATE TABLE emails (
  id             INTEGER PRIMARY KEY,
  message_id     TEXT    NOT NULL DEFAULT '',   -- '' when absent (NULLs would defeat UNIQUE)
  empreinte      TEXT    NOT NULL,              -- 64 hex chars
  expediteur     TEXT,                          -- address
  expediteur_nom TEXT,                          -- display name (needed by Phase 2 sender checks)
  domaine        TEXT,
  objet          TEXT,
  date_envoi     INTEGER,                       -- UTC seconds
  date_reception INTEGER NOT NULL,              -- UTC seconds
  extrait        TEXT,                          -- first 1,500 characters (code points)
  avertissements INTEGER NOT NULL DEFAULT 0,
  statut         TEXT    NOT NULL CHECK (statut IN ('recu','traite','a_verifier','quarantaine')),
  cree_le        INTEGER NOT NULL,
  UNIQUE (message_id, empreinte)
);
CREATE TABLE pieces_jointes (
  id           INTEGER PRIMARY KEY,
  email_id     INTEGER NOT NULL REFERENCES emails(id) ON DELETE CASCADE,
  nom          TEXT NOT NULL,
  type_declare TEXT,
  type_reel    TEXT,                            -- Phase 2 (magic bytes)
  taille       INTEGER NOT NULL,
  verdict      TEXT NOT NULL DEFAULT 'non_analyse',
  raison_rejet TEXT
);
CREATE TABLE alertes_securite (
  id       INTEGER PRIMARY KEY,
  email_id INTEGER REFERENCES emails(id) ON DELETE CASCADE,
  couche   TEXT NOT NULL,                       -- 'intake' in Phase 1
  regle    TEXT NOT NULL,                       -- e.g. 'eml_mal_forme'
  gravite  TEXT NOT NULL CHECK (gravite IN ('basse','moyenne','haute')),
  detail   TEXT,
  date     INTEGER NOT NULL
);
```

**The extract.** The text body, or `html_vers_texte(html)` when there's no text body, cut to 1,500 code points without splitting a UTF-8 sequence. It's stored **unmasked** in Phase 1. When the masking layer (§7.5 of the spec) lands, it runs before storage, and development databases are wiped or re-masked. Attachment bytes are not stored, only their metadata. The decoded bytes stay in memory during the pass, ready for the Phase 2 attachment firewall.

### 7.5 Fingerprint (`empreinte`)

**(call)** SHA-256 (written in `src/util/sha256.c`, checked against the NIST test vectors) over a normalized text:

```
"supmail-empreinte-v1\n"
lowercase(message_id) "\n"
trimmed raw Date header "\n"
lowercase(sender address) "\n"
decoded subject "\n"
for each attachment, sorted by name: name "\t" decoded size "\n"
```

**Why not hash the raw file?** The macro's boundary is random, so exporting the same email twice gives different bytes. And an `.eml` from Outlook Web and the macro's copy of the same email differ everywhere except these fields.

**Trade-off.** Two emails that share all of these fields but have different bodies count as one. In normal mail that only happens with a forged Message-ID, and Phase 2's sender checks are where forgery is caught.

The unique key is `(message_id, empreinte)`, as in F2.

**Emails without a Message-ID (added after the final review).** These key fields don't identify them well enough. Two notices from the scolarité can share the date, sender and subject. So when `message_id` is empty, the text body, the HTML body and the attachment bytes are also hashed. A duplicate row is better than an email deleted by mistake.

### 7.6 Utilities (`src/util/`)

- **`arena`.** Chained blocks. Exposes `arene_alloc`, `arene_strdup`, `arene_strndup` and `arene_liberer`. Every size calculation is checked for overflow.
- **`chaine`.** A growable byte buffer with checked appends.
- **`plateforme`.** `plateforme_win.c` / `plateforme_posix.c`: list a directory, read a whole file with a size cap, atomic rename, `mkdir -p`, delete, file lock, sleep, current UTC time, data-folder default. Every path in the program is UTF-8. On Windows the wrapper converts to UTF-16 and calls the `W` APIs (`_wfopen`, `FindFirstFileW`, `MoveFileExW`), so file names with accents work in F4 imports **(call)**.
- **`journal`.** Levels `INFO`, `AVERT`, `ERREUR`, written to stderr and `journal/supmail.log`. The API takes a format string, and by convention callers never pass subjects, bodies or addresses (only ids, file names and error codes).

## 8. Failure handling

| Situation | File | Database |
|---|---|---|
| Parsed and committed | removed (`traites/` with `--conserver`) | `emails` (`recu`) + `pieces_jointes` |
| Same `(message_id, empreinte)` already stored | removed | unchanged; log `doublon` |
| Larger than 25 MB | → `quarantaine/` | `emails` (`quarantaine`) + alert `taille_email` |
| Structural parse failure | → `quarantaine/` | `emails` (`quarantaine`) + alert `eml_mal_forme` / `mime_trop_profond` |
| Database error, disk full, I/O error | stays in `depot/`, retried with backoff | transaction rolled back |
| Crash between commit and removal | stays in `depot/` | next pass sees it as a duplicate and removes it |
| Rename to `quarantaine/` fails | stays in `depot/` | not written; retried |
| `.tmp` file (macro still writing, or macro crashed) | untouched; warning after 1 h | — |

The program never deletes a file in any other situation.

## 9. Build and toolchain

- **Windows.** MSYS2, UCRT64 environment: `mingw-w64-ucrt-x86_64-gcc` and `make`. Build from the UCRT64 shell. The output is `build/supmail.exe`. No DLLs are needed, since SQLite is compiled in.
- **Linux.** `tests/docker/Dockerfile` builds a `debian:bookworm-slim` image with gcc, make, valgrind and libc6-dbg. `make test-linux` builds the image and runs, inside it:
  - the tests compiled with `-fsanitize=address,undefined`;
  - the plain test binary under `valgrind --leak-check=full --error-exitcode=1`.
- **Makefile targets.**
  - `all`: the program.
  - `test`: build and run the unit tests.
  - `test-linux`: the Docker run above.
  - `asan`, `valgrind`: the same checks when you're already on Linux.
  - `clean`.
- **Flags.**
  - Our code: `-std=c11 -Wall -Wextra -Wpedantic -Werror -O2 -g`.
  - `sqlite3.c`: compiled separately without `-Werror`, with `-DSQLITE_THREADSAFE=0 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_DQS=0 -DSQLITE_DEFAULT_FOREIGN_KEYS=1`.
- **SQLite.** The current amalgamation from sqlite.org, vendored in `third_party/sqlite/`, with its version recorded in `third_party/sqlite/VERSION`.

Installing MSYS2, pulling the Debian image and downloading SQLite all need the user's go-ahead at implementation time.

## 10. Known limits of Phase 1

- **Emails that arrive while Outlook is closed may not trigger `NewMailEx`.** *(After the Phase 1b review)* The catch-up (§6) exports them from the Inbox and Junk at startup and again after the first send/receive. These limits remain:
  - Folders filled by server rules, other than Junk, are only exported with *Exporter la sélection* or F4.
  - After sleep or hibernation, an email that `NewMailEx` missed waits for the next catch-up (next Outlook start, or `SupMail_Rattraper` from Alt+F8). It is never lost, because only the catch-up moves the start point.
  - After a session of several days, the next startup re-exports that session's emails, and F2 removes them as duplicates.
  - In Cached Exchange Mode, the startup run can land in the middle of a sync. If that sync has already copied newer items but not older ones (more than 10 minutes older), the start point can move past the older ones. The second run, after the first send/receive, is meant to come once the sync is done. Neither point has been checked in Outlook yet.
- **Embedded Outlook items are rebuilt one level deep only.** An item embedded inside an embedded item stays an opaque `.msg` (`application/vnd.ms-outlook`), as does any item the macro can't reopen. Phase 2 must treat that type as an unscanned container.
- **Rebuilt `To` and `Cc` stop at 200 addresses or 16 KB each** (`X-SupMail-Destinataires: tronques`). This only concerns internal emails without internet headers.
- **Outlook-only behaviour is checked by hand.** The guide's *À vérifier dans Outlook* list (seconds, cancellation, forward as attachment, IRM prompts, catch-up after sync, forced error, attachment budget) stays open until a real run is recorded.
- **The rebuilt `.eml` isn't the original MIME.** Original transfer encodings, the original body structure and S/MIME signatures are lost; attachments are byte-identical. Encrypted emails whose body Outlook can't read get headers only, plus `X-SupMail-Corps: indisponible`.
- **Messages sent inside the same Exchange organization may have no internet headers.** They get synthetic headers (flagged).
- **Charsets outside the five built-in tables decode with replacement characters.**
- **Extracts are stored unmasked until the §7.5 masking layer lands.**

## 11. Testing and acceptance

**Test framework.** `tests/mini_test.h`, written in-house. It provides macros like `TEST(nom)`, `VERIFIER(cond)` and `VERIFIER_EGAL_TEXTE(a, b)`, a registry of tests, and a pass/fail summary. No third-party test library is needed.

**Unit tests** (one `test_*.c` per module):
- base64 and QP: RFC test vectors and malformed input;
- RFC 2047 and RFC 2231: single, adjacent, continuation and malformed cases;
- charsets: each table, invalid UTF-8;
- header unfolding, address parsing and date parsing, including obsolete forms and invalid dates;
- SHA-256 against the NIST vectors;
- arena overflow checks;
- storage, on a temporary database file: insert, duplicate, list, fetch, rollback on error;
- intake end to end, on a temporary data folder: drop → stored → file removed; duplicate; quarantine for size and for malformed input; database made unwritable → file stays, then is processed once it's writable again; `.tmp` ignored; `importer` leaves its sources untouched.

**Fixtures** (`tests/fixtures/`, hand-written, no real personal data), at least these 15:
1. plain ASCII;
2. French subject in Q-encoding, Latin-1 QP body;
3. `multipart/alternative`;
4. `multipart/mixed` with a small PDF and a PNG;
5. RFC 2231 long accented filename;
6. inline image with Content-ID;
7. the exact macro output format (mail);
8. the exact macro output format (meeting, with `invitation.ics`);
9. synthetic-headers variant;
10. LF-only line endings;
11. no Message-ID;
12. missing closing boundary;
13. nesting of 11 levels (rejected);
14. no header block (rejected);
15. truncated base64.

Each file has an `.attendu` file next to it with the expected key fields, and the test compares them.

**Robustness stress.** For every fixture, parse:
- every truncation at 64-byte steps;
- 2,000 random byte mutations (fixed seed).

Every run must return without crashing, and the arena must free cleanly. Run under ASan, UBSan and Valgrind in `test-linux`.

**Phase 1 is done when:**
1. `make` builds with zero warnings on Windows (MSYS2 UCRT64) and in the Linux container.
2. `make test` passes on Windows. `make test-linux` passes, with ASan/UBSan clean and Valgrind reporting no errors and no leaks.
3. All fixtures match their `.attendu`, and the stress test reports no crash.
4. With `supmail surveiller` running, a file dropped into `depot/` is stored with `statut = 'recu'` and removed within about 2 seconds, and every row of the §8 table behaves as described.
5. `supmail importer tests/fixtures` imports the valid fixtures, quarantines the invalid ones, and leaves the source folder unchanged.
6. **On the user's classic Outlook:** with the macro activated per the guide, four emails sent to yourself each produce a `.eml` in `depot/`, and `supmail analyser` shows the right sender, decoded subject, body and attachments. The four are: plain text, accented subject, PDF attachment, meeting invitation. This step is manual, done by the user. Claude can drive it with permission. One anonymized capture is then added to the fixtures.

## 12. Where later phases plug in

- **Phase 2 (security, weeks 3–4)** — built; §15 below describes what was done:
  - a `securite_analyser(const Email *, Rapport *)` stage at intake step 6. It can set `statut = 'quarantaine'` and add `Alerte`s, which `stockage_enregistrer` already accepts.
  - the attachment firewall reads `PieceJointe.donnees` in memory;
  - sender checks read the repeated `Authentication-Results` headers, `de_nom` and `X-SupMail-Entetes`;
  - the gate turns `X-SupMail-PJ-Ignoree` into a policy decision.
- **Week 5:**
  - the rules classifier adds `classifications` (a migration to schema v2);
  - the `.ics` parser reads `invitation.ics` parts;
  - the mongoose dashboard reads through `stockage.h`.
- **Weeks 6–7:** masking runs before storage; `html_vers_texte` gains hidden-text removal.

## 13. Left to the builder

- Exact function and error-code names inside modules, beyond the public headers above.
- Internal struct layouts not shown here.
- Named-entity table coverage.
- Backoff constants.
- CLI output formatting.
- Test framework internals.
- Adding charset tables (likely `windows-1256` for Arabic) if the real test corpus needs them.
- VBA helper structure.

## 14. Calls made in this design (for review)

1. A command-line tool (`surveiller`, `importer`, `lister`, `afficher`, `analyser`) as the Phase 1 interface.
2. The macro also captures meeting invitations and attaches `invitation.ics`, and offers *Exporter la sélection*.
3. The macro skips attachments over 25 MB (recorded in a header) so Outlook doesn't freeze.
4. Synthetic headers, flagged, when Outlook has no internet headers.
5. Data folder `%LOCALAPPDATA%\SupMail\` (`--donnees` to override); `--conserver` to keep processed files during development.
6. Fingerprint = SHA-256 over normalized key fields, not the raw file.
7. Phase 1 rejects only what the parser can't handle (no header block, depth > 10, size > 25 MB, part and header limits). Policy rejections wait for Phase 2.
8. One arena per email.
9. UTF-8 paths with Windows `W` APIs through a small platform layer.
10. Schema v1 holds only Phase 1's tables, with `user_version` for later migrations. Added `expediteur_nom`, `date_envoi`, `avertissements` and `cree_le` to the spec's `emails` table.
11. `message/rfc822` parts treated as attachments, not parsed.
12. A basic HTML→text function now, which Phase 2 extends.
13. `-Wpedantic -Werror` on our own code; memory checks in a Linux Docker container.
14. Five built-in charset tables.
15. Design doc in English; code identifiers, comments, CLI messages and the activation guide in French.

## 15. Phase 2 : sécurité (réalisée)

Cette section est en français, comme le code ; elle décrit ce qui a été construit pour le §7 du
cahier des charges. Le plan est `docs/superpowers/plans/2026-12-03-phase2-securite.md`.

### 15.1 Où elle s'insère

`intake_traiter_fichier` (étape 4) appelle `securite_analyser(Arene*, const Email*, const
ConfigSecurite*, RapportSecurite*)` (`src/security/securite.{h,c}`) sur l'e-mail déjà analysé. Les
couches s'enchaînent dans cet ordre :

1. **Porte (§7.1, `porte.c`)** : 20 pièces jointes, 20 Mio par pièce, `From` avec une adresse
   lisible plus `Date` ou `X-SupMail-Recu`. Les pièces que la macro n'a pas exportées
   (`X-SupMail-PJ-Ignoree`, jamais crues dans une copie importée) deviennent une alerte
   `porte/pj_non_analysee` (moyenne) et une ligne `pieces_jointes` au verdict `non_analyse`.
   La taille de 25 Mio par e-mail est vérifiée avant l'analyse MIME.
2. **Pièces jointes (§7.2, `pieces.c`, `zip.c`, `magic.c`)** : type réel par magic bytes, extensions
   (doubles, exécutables, caractères de direction), macros OOXML (`vbaProject.bin`) et OLE2,
   archives ZIP lues à la main (répertoire central, chevauchements, chemins, taux, totaux,
   imbrication) avec zlib en inflate brut borné et un budget de décompression par e-mail. Un
   message transféré dans un message transféré est relu jusqu'à 4 niveaux ; le verdict le plus
   grave d'une pièce contenue remonte au message qui la contient.
3. **Expéditeur (§7.4, `expediteur.c`, `levenshtein.c`)** : `Authentication-Results` (SPF, DKIM,
   DMARC, compauth), domaines sosies (distance, séparateurs, chiffres sosies), noms protégés.
4. **Extraction (§7.3, `extraction.c`)** puis **masquage (§7.5, `masquage.c`)** : texte caché,
   commentaires, invisibles, sosies ; recherche des formules d'injection ; masquage ; coupe à
   1 500 caractères. C'est cet extrait qui est enregistré.

### 15.2 Décisions

- **Gravité → statut** : une alerte haute donne `quarantaine`, sinon une moyenne donne
  `a_verifier`, sinon `recu`.
- **SUSPECT (`emails.suspect`)** : alerte moyenne ou haute des couches `pj` ou `expediteur`, ou
  `TexteNettoye.suspect` (formule d'injection, caractères « tag », forçages du sens d'écriture).
  Les alertes de la porte et les alertes basses ne le posent pas.
- **Copie en quarantaine** (`src/intake/quarantaine.c`) : fichier neuf (création exclusive, au
  premier nom libre : `facture.eml`, `facture-2.eml`…), écrit **avant** la transaction et
  supprimée si celle-ci échoue ; l'original quitte `depot/` **après** la validation, jamais vers
  `traites/`. La copie garde les en-têtes de premier niveau (repliés), le texte et le HTML en
  base64, les pièces dont le verdict n'est pas `bloque` ; une pièce bloquée devient
  `<nom>.supmail-retiree.txt` (nom, taille, SHA-256, raison). Un fichier illisible part toujours
  tel quel dans `quarantaine/`, au premier nom libre lui aussi. Rien n'est jamais remplacé ni
  supprimé dans `quarantaine/`, sauf la copie que l'essai en cours vient de créer.
- **Schéma v2** (`stockage_sqlite.c`, migration par étapes avec `completer` qui ajoute les colonnes
  manquantes) : `emails.suspect`, `pieces_jointes.type_reel`, `verdict`, `raison_rejet`, table
  `reglages` (`domaines_confiance`, `noms_proteges`). `stockage_ajouter_alerte` enregistre une
  alerte sans e-mail (`email_id` NULL). Depuis une base de la phase 1 (sans `emails.suspect`), les
  extraits, ni nettoyés ni masqués, sont vidés dans la transaction de la migration.
- **Limite de débit** (`surveillance.c`) : fenêtre glissante de 60 s dans `EtatPasses` (horloge
  injectable pour les tests). À 50 traitements, la passe s'arrête, les fichiers restants attendent
  dans `depot/` et une alerte `porte/debit` (moyenne) est enregistrée au plus une fois par minute.
  Un recul de l'horloge vide la fenêtre. `importer` n'a pas de limite (`debit_max = 0`).
- **Réglages** : `surveiller` et `importer` lisent `domaines_confiance` et `noms_proteges` au
  démarrage (`securite_config_listes`) ; les seuils numériques restent ceux du cahier des charges
  jusqu'à la page de réglages (phase 5).
- **Terminal** (`src/util/terminal.c`) : tout texte venu d'un e-mail est affiché après
  remplacement des contrôles C0, DEL et C1, des contrôles bidirectionnels et des octets UTF-8
  invalides par `?`.

### 15.3 Tests

- une suite par couche (`test_porte`, `test_pieces`, `test_extraction`, `test_masquage`,
  `test_expediteur`), puis `test_securite` (enchaînement), `test_quarantaine` (copie),
  `test_traitement` et `test_surveillance` (intégration, débit), `test_cli`, `test_terminal` ;
- les sept e-mails piégés du §13 (`tests/fixtures/pieges/`, `tests/test_pieges.c`) passent par tout
  le traitement ; `make pieges` les régénère.

### 15.4 Limites connues

- Les seuils numériques (taille, nombre de pièces, ZIP, débit) ne sont pas encore réglables par
  l'utilisateur.
- Les e-mails déjà enregistrés avant le schéma v2 gardent `suspect = 0` et des pièces
  `non_analyse` : ils ne sont pas réanalysés.
- Un conteneur TNEF (`winmail.dat`) n'est pas ouvert : verdict `non_inspectable`.
