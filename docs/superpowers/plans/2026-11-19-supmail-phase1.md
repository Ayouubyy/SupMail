# SupMail Phase 1 (Fondations) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Capture every incoming Outlook email as a `.eml`, parse it safely in C, and store it in SQLite exactly once, without ever losing a file.

**Architecture:** A VBA macro rebuilds each new email as MIME and drops it into `depot/`. A C11 program polls `depot/` every second. Each file is parsed into an arena-owned `Email`, fingerprinted, stored in one SQLite transaction, and only then removed. Files that can't be parsed are moved to `quarantaine/` with an alert row. Modules: `util` (arena, buffers, SHA-256, UTF-8, time, platform, logging), `mime`, `storage`, `intake`, `cli`.

**Tech Stack:**
- C11 with GCC: MSYS2 UCRT64 on Windows, Debian in Docker for the Linux checks
- GNU make
- SQLite amalgamation, vendored in the repo
- VBA in classic Outlook
- an in-house test framework (`tests/mini_test.h`)

**Spec:** `docs/superpowers/specs/2026-11-19-supmail-phase1-design.md`. Section references like "design §7.3" point there. The original requirements are in `docs/cahier-des-charges.pdf`.

## Global Constraints

- **Language standard:** `-std=c11`. Our code builds with `-Wall -Wextra -Wpedantic -Werror` and produces zero warnings. `sqlite3.c` is built separately without `-Werror`.
- **French throughout the code:** identifiers, comments, CLI messages and the activation guide are in French. Database status values are ASCII: `recu`, `traite`, `a_verifier`, `quarantaine`.
- **Limits** (constants, defined once):
  - `SM_TAILLE_MAX_EMAIL = 25 * 1024 * 1024` bytes
  - `MIME_PROFONDEUR_MAX = 10` nested multiparts
  - `MIME_PARTIES_MAX = 500` leaf parts
  - `ENTETES_CHAMPS_MAX = 1000` fields per header block
  - `ENTETES_LIGNE_MAX = 65536` bytes per unfolded field
  - `EXTRAIT_POINTS_MAX = 1500` code points
- **File safety:** a file in `depot/` is removed only after its row is committed, or when it's a confirmed duplicate. Anything else leaves it in `depot/` or moves it to `quarantaine/`. Never delete in any other case.
- **Logs and network:** logs never contain subjects, bodies, addresses or display names, only file names, ids and error codes. No network code anywhere.
- **Third-party code:** SQLite only. The rest of the code never includes `sqlite3.h`; only `src/storage/stockage_sqlite.c` and tests do.
- **Strings:** all paths and strings inside the program are UTF-8. On Windows, the platform layer converts to UTF-16 and calls the `W` APIs.
- **Running commands on Windows:** from the project root in Git Bash, every `make` command goes through MSYS2 UCRT64, written in this plan as `msys '<cmd>'`:
  `MSYSTEM=UCRT64 MSYS2_PATH_TYPE=inherit CHERE_INVOKING=1 /c/msys64/usr/bin/bash -lc '<cmd>'`
- **Commits:** each task ends with a commit. Messages use the form `type(module): résumé en français`, under the user's own git identity, with no co-author or other attribution trailer.
- **Ask the user before:** installing MSYS2, pulling the Docker image, downloading SQLite, and touching their Outlook (Task 19, Task 21).

## Review Focus

1. **Prefix and trailing-space boundaries.** In a nested multipart, the outer boundary can be a prefix of the inner one (`=_a` and `=_a_1`), and delimiter lines can carry trailing spaces. Both must still split correctly. → test `test_mime_frontieres_prefixes` (Task 12).
2. **A `.eml` dropped straight into `depot/` by hand**, without the `.tmp` step, may still be mid-copy. It must not be processed until it has been unchanged for 2 seconds. → test `test_passe_fichier_recent_ignore` (Task 17).
3. **Accented and space-containing paths on Windows**, for example importing from `C:\Users\…\Téléchargements\été 2026`, must list, read and copy correctly. → tests `test_pf_noms_accentues` (Task 5) and `test_import_dossier_accentue` (Task 17).
4. **Outlook-generated HTML-only bodies**: `<o:p>` tags, `<!--[if mso]>` conditional comments and runs of `&nbsp;` must give a readable extract. → test `test_html_outlook_mso` (Task 13).
5. **The same email captured by the macro and imported from an Outlook Web export** must give the same fingerprint, so it's stored once. → test `test_empreinte_macro_et_owa_identiques` (Task 14), using fixtures 07 and 16.

---

## File Structure

```
.gitignore  .gitattributes  Makefile  README.md
capture/SupMailCapture.bas  capture/ThisOutlookSession.txt  capture/GUIDE_ACTIVATION.md
docs/cahier-des-charges.pdf
src/main.c
src/cli/cli.{h,c}
src/util/erreurs.{h,c}  arene.{h,c}  chaine.{h,c}  sha256.{h,c}  utf8.{h,c}  temps.{h,c}
src/util/plateforme.h  plateforme_win.c  plateforme_posix.c  journal.{h,c}
src/mime/avertissements.{h,c}  decodage.{h,c}  charset.{h,c}  entetes.{h,c}  mots_encodes.{h,c}
src/mime/parametres.{h,c}  adresses.{h,c}  dates.{h,c}  email.h  mime.c  resume.c  html_texte.{h,c}
src/intake/empreinte.{h,c}  traitement.{h,c}  surveillance.{h,c}
src/storage/stockage.h  stockage_sqlite.c
third_party/sqlite/sqlite3.c  sqlite3.h  VERSION
tests/mini_test.{h,c}  tests/test_main.c  tests/outils_test.{h,c}  tests/test_<module>.c
tests/fixtures/NN-nom.eml + NN-nom.attendu
tests/docker/Dockerfile
```

**Test binary.** All `tests/*.c` files plus every `src/**` file except `src/main.c` link into one binary, `build/tests(.exe)`. It runs from the project root. `build/tests <prefix>` runs only the tests whose name starts with `<prefix>`.

**Test registration.** Each `tests/test_<module>.c` exposes `void suite_<module>(void)`, which calls `LANCER(test_x)` for each of its tests. `tests/test_main.c` calls every suite in order.

---

### Task 1: Toolchain, skeleton, Makefile, test framework

**Files:**
- Create: `.gitignore`, `.gitattributes`, `Makefile`, `src/main.c`, `tests/mini_test.h`, `tests/mini_test.c`, `tests/test_main.c`, `tests/test_cadre.c`, `tests/docker/Dockerfile`, `docs/cahier-des-charges.pdf` (a copy of the user's PDF from `Downloads`)

**Interfaces:**
- Produces (`tests/mini_test.h`):
  ```c
  void mt_lancer(const char *nom, void (*f)(void));
  void mt_verifier(int ok, const char *expr, const char *fichier, int ligne);
  void mt_egal_entier(long long a, long long b, const char *ea, const char *eb, const char *f, int l);
  void mt_egal_texte(const char *a, const char *b, const char *ea, const char *eb, const char *f, int l); /* NULL-safe */
  void mt_egal_octets(const void *a, size_t na, const void *b, size_t nb, const char *ea, const char *eb, const char *f, int l);
  int  mt_resume(void);                 /* prints "N tests, M échecs", returns 0 if M == 0, else 1 */
  void mt_definir_filtre(const char *prefixe);
  #define LANCER(f)                       mt_lancer(#f, f)
  #define VERIFIER(c)                     mt_verifier(!!(c), #c, __FILE__, __LINE__)
  #define VERIFIER_EGAL_ENTIER(a, b)      mt_egal_entier((long long)(a), (long long)(b), #a, #b, __FILE__, __LINE__)
  #define VERIFIER_EGAL_TEXTE(a, b)       mt_egal_texte((a), (b), #a, #b, __FILE__, __LINE__)
  #define VERIFIER_EGAL_OCTETS(a, na, b, nb) mt_egal_octets((a), (na), (b), (nb), #a, #b, __FILE__, __LINE__)
  ```
- Produces (Makefile targets):
  - `all` → `$(BUILD)/supmail(.exe)`
  - `test` → removes `$(BUILD)/tmp`, builds and runs `$(BUILD)/tests`
  - `asan`, `valgrind` (Linux only)
  - `test-linux`
  - `clean`

  `BUILD ?= build`. Sources come from `$(wildcard src/*/*.c)`, minus the other OS's `plateforme_*.c`. `third_party/sqlite/sqlite3.c` is included when the file exists.

- [ ] **Step 1: Install the toolchain (ask the user first).**
  Run in PowerShell: `winget install --id MSYS2.MSYS2 -e`
  Then: `msys 'pacman -S --noconfirm --needed mingw-w64-ucrt-x86_64-gcc make git'`
  Verify: `msys 'gcc --version && make --version'` prints GCC 14 or newer and GNU Make 4.x.

- [ ] **Step 2: Create the repository.**
  - Run `git init`.
  - `.gitignore`: `build/`, `build-linux/`.
  - `.gitattributes`: `tests/fixtures/** -text` (fixtures keep their exact bytes), `*.bas text eol=crlf` (the Outlook VBA import expects CRLF), `*.c text eol=lf`, `*.h text eol=lf`.
  - Copy the user's PDF to `docs/cahier-des-charges.pdf`.

- [ ] **Step 3: Write the framework self-test.**
  In `tests/test_cadre.c`:
  ```c
  static void test_cadre_arithmetique(void) {
      VERIFIER(1 + 1 == 2);
      VERIFIER_EGAL_ENTIER(6 * 7, 42);
      VERIFIER_EGAL_TEXTE("é", "\xC3\xA9");
      VERIFIER_EGAL_TEXTE(NULL, NULL);
  }
  void suite_cadre(void) { LANCER(test_cadre_arithmetique); }
  ```
  `tests/test_main.c` reads `argv[1]` as the filter, calls `suite_cadre()`, and returns `mt_resume()`.

- [ ] **Step 4: Implement `tests/mini_test.c` and the Makefile.**
  - On failure, print `ÉCHEC fichier:ligne: expr` (plus both values for the `EGAL` checks) and keep running.
  - `src/main.c` is a stub: it prints `supmail : aucune commande (Phase 1 en cours)` and returns 0.
  - Flags: `CFLAGS = -std=c11 -Wall -Wextra -Wpedantic -Werror -O2 -g -Isrc -Ithird_party/sqlite`.
  - `sqlite3.o` gets `-std=c11 -O2 -w -DSQLITE_THREADSAFE=0 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_DQS=0 -DSQLITE_DEFAULT_FOREIGN_KEYS=1`.
  - Windows link flags: `-municode` is **not** used (arguments are converted in Task 5). On Linux, add `-lm`.

- [ ] **Step 5: Run.**
  `msys 'make && make test'` prints `1 tests, 0 échecs` and exits 0.
  Then temporarily change the first check to `VERIFIER(1 + 1 == 3)`. `make test` must exit with code 1 and print `ÉCHEC tests/test_cadre.c:`. Revert the change.

- [ ] **Step 6: Set up the Linux container (ask the user before pulling the image).**
  - `tests/docker/Dockerfile`: `FROM debian:bookworm-slim`, then `apt-get install -y --no-install-recommends gcc make valgrind libc6-dbg`.
  - `test-linux`:
    ```
    docker build -t supmail-test tests/docker
    docker run --rm -v "$(shell cygpath -m $(CURDIR)):/src" -w /src supmail-test make BUILD=build-linux asan valgrind
    ```
  - `asan`: build the tests with `-fsanitize=address,undefined -fno-omit-frame-pointer` into `$(BUILD)/asan/tests` and run them with `ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1`.
  - `valgrind`: `SUPMAIL_STRESS=200 valgrind --leak-check=full --error-exitcode=1 $(BUILD)/tests`.

  Run `msys 'make test-linux'`. Both runs print `1 tests, 0 échecs`, and Valgrind reports `ERROR SUMMARY: 0 errors`.

- [ ] **Step 7: Commit:** `chore: squelette du projet, Makefile, cadre de tests, conteneur Linux`

---

### Task 2: Error codes, arena, byte buffer

**Files:**
- Create: `src/util/erreurs.{h,c}`, `src/util/arene.{h,c}`, `src/util/chaine.{h,c}`
- Test: `tests/test_arene.c`

**Interfaces:**
- Produces:
  ```c
  /* erreurs.h */
  typedef enum { SM_OK = 0, SM_ERR_MEMOIRE, SM_ERR_FORMAT, SM_ERR_PROFONDEUR, SM_ERR_LIMITE,
                 SM_ERR_TAILLE, SM_ERR_ES, SM_ERR_BD, SM_ERR_DOUBLON, SM_ERR_VERROU,
                 SM_ERR_INTROUVABLE, SM_ERR_ARGUMENT } SmCode;
  const char *sm_code_texte(int code);          /* "SM_OK", "SM_ERR_FORMAT", …; "SM_INCONNU" otherwise */
  /* arene.h */
  typedef struct Arene Arene;
  Arene *arene_creer(size_t taille_bloc);       /* 0 → 65536; NULL if out of memory */
  void  *arene_alloc(Arene *a, size_t taille);  /* aligned to _Alignof(max_align_t), zeroed; NULL on failure */
  void  *arene_alloc_tableau(Arene *a, size_t nb, size_t taille); /* NULL if nb*taille overflows */
  char  *arene_strndup(Arene *a, const char *s, size_t n);         /* always NUL-terminated */
  char  *arene_strdup(Arene *a, const char *s);
  void   arene_liberer(Arene *a);               /* accepts NULL */
  /* chaine.h — always keeps a NUL after donnees[taille] */
  typedef struct { char *donnees; size_t taille, capacite; int echec; } Chaine;
  void  chaine_init(Chaine *c);
  int   chaine_ajouter(Chaine *c, const void *o, size_t n);  /* SM_OK | SM_ERR_MEMOIRE (sets echec, later appends do nothing) */
  int   chaine_ajouter_texte(Chaine *c, const char *s);
  int   chaine_ajouter_octet(Chaine *c, unsigned char o);
  int   chaine_printf(Chaine *c, const char *fmt, ...);
  char *chaine_vers_arene(const Chaine *c, Arene *a);
  void  chaine_vider(Chaine *c);                              /* taille = 0, keeps capacity */
  void  chaine_liberer(Chaine *c);
  ```

- [ ] **Step 1: Write the failing tests.**
  ```c
  static void test_arene_alloc_alignement_et_zero(void) {
      Arene *a = arene_creer(64);
      for (int i = 0; i < 100; i++) {
          unsigned char *p = arene_alloc(a, 13);
          VERIFIER(p && ((uintptr_t)p % _Alignof(max_align_t)) == 0 && p[0] == 0 && p[12] == 0);
      }
      VERIFIER(arene_alloc(a, 100000) != NULL);       /* larger than a block: gets its own block */
      arene_liberer(a);
  }
  static void test_arene_debordement_refuse(void) {
      Arene *a = arene_creer(0);
      VERIFIER(arene_alloc_tableau(a, SIZE_MAX / 2, 4) == NULL);
      VERIFIER(arene_alloc(a, SIZE_MAX - 8) == NULL);
      VERIFIER_EGAL_TEXTE(arene_strndup(a, "abcdef", 3), "abc");
      arene_liberer(a); arene_liberer(NULL);
  }
  static void test_chaine_ajouts(void) {
      Chaine c; chaine_init(&c);
      chaine_ajouter_texte(&c, "Salle ");
      chaine_printf(&c, "B%d", 12);
      chaine_ajouter_octet(&c, '!');
      VERIFIER_EGAL_TEXTE(c.donnees, "Salle B12!");
      VERIFIER_EGAL_ENTIER(c.taille, 10);
      for (int i = 0; i < 10000; i++) chaine_ajouter_texte(&c, "x");
      VERIFIER_EGAL_ENTIER(c.taille, 10010); VERIFIER(c.donnees[c.taille] == '\0');
      chaine_liberer(&c);
  }
  static void test_codes_texte(void) {
      VERIFIER_EGAL_TEXTE(sm_code_texte(SM_ERR_PROFONDEUR), "SM_ERR_PROFONDEUR");
      VERIFIER_EGAL_TEXTE(sm_code_texte(999), "SM_INCONNU");
  }
  ```
  Register them in `suite_arene()`, and call it from `test_main.c`.

- [ ] **Step 2: Run** `msys 'make test'`. It must fail to build: undefined `arene_creer` and the others.

- [ ] **Step 3: Implement** the three modules. The arena is a linked list of blocks. Any request larger than a quarter of the block size gets its own block. Every size addition and multiplication is checked before it's used.

- [ ] **Step 4: Run** `msys 'make test'`. All tests pass.

- [ ] **Step 5: Commit:** `feat(util): arène, tampon d'octets, codes d'erreur`

---

### Task 3: SHA-256

**Files:**
- Create: `src/util/sha256.{h,c}`
- Test: `tests/test_sha256.c`

**Interfaces:**
- Produces:
  ```c
  typedef struct { uint32_t etat[8]; uint64_t nb_octets; unsigned char tampon[64]; size_t utilise; } Sha256;
  void sha256_init(Sha256 *s);
  void sha256_maj(Sha256 *s, const void *d, size_t n);
  void sha256_fin(Sha256 *s, unsigned char condensat[32]);
  void sha256_hex(const void *d, size_t n, char hex[65]);           /* lowercase */
  void octets_vers_hex(const unsigned char *o, size_t n, char *hex); /* hex holds 2n+1 */
  ```

- [ ] **Step 1: Write the failing tests** using the NIST vectors:
  - `test_sha256_vide`: `""` → `e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855`
  - `test_sha256_abc`: `"abc"` → `ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad`
  - `test_sha256_deux_blocs`: `"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"` → `248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1`
  - `test_sha256_million_a_par_morceaux`: 1,000,000 × `'a'`, fed through `sha256_maj` in pieces of 1, 63, 64, 65 and 1000 bytes in rotation → `cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0`

- [ ] **Step 2: Run** `msys 'make test'`. It fails: undefined symbols.
- [ ] **Step 3: Implement** FIPS 180-4 SHA-256.
- [ ] **Step 4: Run** `msys 'make test'`. All tests pass.
- [ ] **Step 5: Commit:** `feat(util): SHA-256`

---

### Task 4: UTF-8 helpers and time helpers

**Files:**
- Create: `src/util/utf8.{h,c}`, `src/util/temps.{h,c}`
- Test: `tests/test_utf8_temps.c`

**Interfaces:**
- Produces:
  ```c
  /* utf8.h */
  int    utf8_encoder(uint32_t cp, char sortie[4]);       /* returns 1..4; cp > 0x10FFFF or surrogate → encodes U+FFFD */
  size_t utf8_sequence_valide(const unsigned char *s, size_t n); /* length (1..4) of a valid sequence at s, 0 if invalid (overlong, surrogate, > U+10FFFF, truncated) */
  size_t utf8_couper(const char *s, size_t nb_points_max); /* byte length of the longest prefix with ≤ nb_points_max code points; never splits a sequence */
  size_t utf8_compter_points(const char *s);
  /* temps.h */
  int64_t temps_jours_depuis_epoque(int annee, int mois, int jour);  /* proleptic Gregorian; 1970-01-01 → 0 */
  int     temps_date_valide(int annee, int mois, int jour);
  void    temps_iso_utc(int64_t utc, char sortie[21]);     /* "2026-11-19T13:05:00Z" */
  void    temps_local_court(int64_t utc, char sortie[17]); /* "2026-11-19 14:05", local time zone */
  ```

- [ ] **Step 1: Write the failing tests.**
  ```c
  static void test_utf8_encoder(void) {
      char b[4];
      VERIFIER_EGAL_ENTIER(utf8_encoder(0xE9, b), 2);    VERIFIER_EGAL_OCTETS(b, 2, "\xC3\xA9", 2);
      VERIFIER_EGAL_ENTIER(utf8_encoder(0x20AC, b), 3);  VERIFIER_EGAL_OCTETS(b, 3, "\xE2\x82\xAC", 3);
      VERIFIER_EGAL_ENTIER(utf8_encoder(0x1F600, b), 4);
      VERIFIER_EGAL_ENTIER(utf8_encoder(0xD800, b), 3);  VERIFIER_EGAL_OCTETS(b, 3, "\xEF\xBF\xBD", 3);
  }
  static void test_utf8_sequences_invalides(void) {
      VERIFIER_EGAL_ENTIER(utf8_sequence_valide((const unsigned char *)"\xC3\xA9", 2), 2);
      VERIFIER_EGAL_ENTIER(utf8_sequence_valide((const unsigned char *)"\xC0\xAF", 2), 0);      /* overlong */
      VERIFIER_EGAL_ENTIER(utf8_sequence_valide((const unsigned char *)"\xED\xA0\x80", 3), 0);  /* surrogate */
      VERIFIER_EGAL_ENTIER(utf8_sequence_valide((const unsigned char *)"\xE2\x82", 2), 0);      /* truncated */
      VERIFIER_EGAL_ENTIER(utf8_sequence_valide((const unsigned char *)"\xF4\x90\x80\x80", 4), 0); /* > U+10FFFF */
  }
  static void test_utf8_couper_sans_casser(void) {
      VERIFIER_EGAL_ENTIER(utf8_couper("été", 2), 3);      /* "ét" = 3 bytes */
      VERIFIER_EGAL_ENTIER(utf8_couper("abc", 10), 3);
      VERIFIER_EGAL_ENTIER(utf8_compter_points("été"), 3);
  }
  static void test_temps_epoque(void) {
      VERIFIER_EGAL_ENTIER(temps_jours_depuis_epoque(1970, 1, 1), 0);
      VERIFIER_EGAL_ENTIER(temps_jours_depuis_epoque(2000, 3, 1), 11017);
      VERIFIER_EGAL_ENTIER(temps_jours_depuis_epoque(2026, 11, 19) * 86400 + 13 * 3600 + 5 * 60, 1795093500);
      VERIFIER(temps_date_valide(2024, 2, 29)); VERIFIER(!temps_date_valide(2026, 2, 29));
      VERIFIER(!temps_date_valide(2026, 11, 31)); VERIFIER(!temps_date_valide(2026, 13, 1));
      char iso[21]; temps_iso_utc(1795093500, iso); VERIFIER_EGAL_TEXTE(iso, "2026-11-19T13:05:00Z");
  }
  ```

- [ ] **Step 2: Run** `msys 'make test'`. It fails: undefined symbols.
- [ ] **Step 3: Implement.**
  - `temps_jours_depuis_epoque` uses the days-from-civil algorithm (Hinnant).
  - `temps_iso_utc` uses the inverse (civil-from-days), not `gmtime`.
  - `temps_local_court` uses `localtime_s` on Windows and `localtime_r` on POSIX.
- [ ] **Step 4: Run** `msys 'make test'`. All tests pass.
- [ ] **Step 5: Commit:** `feat(util): utilitaires UTF-8 et dates`

---

### Task 5: Platform layer, logging, test helpers

**Files:**
- Create: `src/util/plateforme.h`, `src/util/plateforme_win.c`, `src/util/plateforme_posix.c`, `src/util/journal.{h,c}`, `tests/outils_test.{h,c}`
- Test: `tests/test_plateforme.c`

**Interfaces:**
- Consumes: `SmCode` (Task 2)
- Produces:
  ```c
  /* plateforme.h — every path is UTF-8, every function returns SmCode unless stated */
  typedef struct { char **noms; size_t nb; } ListeFichiers;
  int  pf_lister(const char *dossier, const char *suffixe, ListeFichiers *l); /* regular files whose name ends in suffixe (ASCII case-insensitive), names only, sorted by strcmp */
  void pf_liste_liberer(ListeFichiers *l);
  int  pf_lire_fichier(const char *chemin, uint64_t taille_max, unsigned char **donnees, size_t *taille); /* malloc'd, +1 NUL; SM_ERR_TAILLE without reading if larger */
  int  pf_taille_fichier(const char *chemin, uint64_t *taille);
  int  pf_age_fichier(const char *chemin, int64_t *secondes);   /* now − last modification */
  int  pf_ecrire_fichier(const char *chemin, const void *d, size_t n);
  int  pf_copier_fichier(const char *source, const char *dest); /* SM_ERR_ES if dest exists */
  int  pf_renommer(const char *ancien, const char *nouveau);     /* atomic on one volume; SM_ERR_ES if nouveau exists */
  int  pf_supprimer(const char *chemin);                         /* SM_OK if already absent */
  int  pf_creer_dossiers(const char *chemin);                    /* like mkdir -p */
  int  pf_existe(const char *chemin);                            /* 1 / 0 */
  char *pf_joindre(const char *a, const char *b);                /* malloc; native separator; NULL if out of memory */
  int  pf_dossier_donnees_defaut(char **chemin);                 /* %LOCALAPPDATA%\SupMail or $XDG_DATA_HOME/supmail or ~/.local/share/supmail */
  int64_t  pf_maintenant(void);                                  /* UTC seconds */
  void     pf_dormir_ms(unsigned ms);
  uint32_t pf_aleatoire32(void);                                 /* BCryptGenRandom / /dev/urandom; time-and-counter fallback */
  typedef struct Verrou Verrou;
  int  pf_verrou_prendre(const char *chemin, Verrou **v);        /* SM_ERR_VERROU if another process holds it */
  void pf_verrou_rendre(Verrou *v);
  void pf_console_utf8(void);                                    /* Windows: SetConsoleOutputCP(CP_UTF8); POSIX: nothing */
  int  pf_arguments_utf8(int *argc, char ***argv);               /* Windows: rebuilds argv from GetCommandLineW; POSIX: nothing */
  /* journal.h */
  typedef enum { J_INFO, J_AVERT, J_ERREUR } NiveauJournal;
  int  journal_ouvrir(const char *chemin_fichier);  /* NULL → stderr only */
  void journal_fermer(void);
  void journal_silencieux(int oui);                 /* 1 → nothing on stderr (tests) */
  void journal_ecrire(NiveauJournal n, const char *fmt, ...); /* line: "2026-11-19T13:05:00Z AVERT message" */
  /* outils_test.h */
  char *mt_dossier_temp(const char *nom);           /* creates build/tmp/<nom>-<counter>/ fresh each call; malloc */
  ```

- [ ] **Step 1: Write the failing tests.**
  - `test_pf_ecrire_lire_lister`: in a temp dir, write `b.eml`, `a.eml`, `c.tmp`, `d.EML`. `pf_lister(dir, ".eml")` returns exactly `a.eml`, `b.eml`, `d.EML` in that order. Reading `a.eml` back gives the same bytes.
  - `test_pf_lire_taille_max`: a 2000-byte file with `taille_max = 1000` → `SM_ERR_TAILLE`, and the output pointer stays `NULL`.
  - `test_pf_renommer_atomique`: renaming onto an existing file → `SM_ERR_ES`, and both files keep their contents. Renaming to a new name → source gone, destination present.
  - `test_pf_supprimer_absent`: `pf_supprimer` on a missing file → `SM_OK`.
  - `test_pf_noms_accentues` (Review Focus 3): create the folder `été 2026` and the file `Épreuve TP.eml` inside it. Then list, read, copy to `copie é.eml` and rename it; every call returns `SM_OK`, and the listed name equals `"\xC3\x89preuve TP.eml"`.
  - `test_pf_verrou_exclusif`: the first `pf_verrou_prendre` → `SM_OK`, a second on the same path → `SM_ERR_VERROU`. After `pf_verrou_rendre`, taking it again → `SM_OK`.
  - `test_journal_format`: `journal_ouvrir(tmp/log)` then `journal_ecrire(J_AVERT, "fichier %s", "x.eml")`. The file's single line matches `^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ AVERT fichier x\.eml$` (check characters by position, no regex library).

- [ ] **Step 2: Run** `msys 'make test'`. It fails: undefined symbols.
- [ ] **Step 3: Implement.**
  - **Windows:**
    - convert paths with `MultiByteToWideChar(CP_UTF8)` and call `CreateFileW`, `FindFirstFileW`, `MoveFileExW` (without `MOVEFILE_REPLACE_EXISTING`), `CopyFileW(…, TRUE)`, `CreateDirectoryW`;
    - the lock is `CreateFileW` with share mode 0 and `FILE_FLAG_DELETE_ON_CLOSE` not set;
    - `GetFileAttributesExW` gives the modification time.
  - **POSIX:** `opendir`, `stat`, `rename` after an `access` check, and `flock(LOCK_EX | LOCK_NB)`.
  - `mt_dossier_temp` builds a name like `build/tmp/<nom>-<n>`, using a process-wide counter.
- [ ] **Step 4: Run** `msys 'make test'`. All tests pass.
- [ ] **Step 5: Commit:** `feat(util): couche plateforme UTF-8, verrou, journal`

---

### Task 6: Base64 and quoted-printable decoders

**Files:**
- Create: `src/mime/decodage.{h,c}`
- Test: `tests/test_decodage.c`

**Interfaces:**
- Produces:
  ```c
  size_t base64_taille_max(size_t n);   /* n / 4 * 3 + 3 */
  size_t base64_decoder(const char *src, size_t n, unsigned char *dst, int *invalide);
  size_t qp_decoder(const char *src, size_t n, unsigned char *dst, int mode_entete); /* dst holds n bytes; mode_entete=1: '_' → space (RFC 2047 Q), no soft line breaks */
  ```

**base64 rules:**
- CR, LF, space and tab are skipped silently.
- Any other character outside the alphabet is skipped and sets `*invalide = 1`.
- Decoding stops at the first `=`. If anything other than `=` or whitespace follows, `*invalide = 1`.
- A final group of 2 or 3 characters gives 1 or 2 bytes. A single leftover character is dropped and sets `*invalide = 1`.

- [ ] **Step 1: Write the failing tests.** `B64(s)` is a test-local helper that decodes the literal `s` into a stack buffer.
  ```c
  static void test_base64_vecteurs_rfc4648(void) {
      /* "" → "", "Zg==" → "f", "Zm8=" → "fo", "Zm9v" → "foo", "Zm9vYg==" → "foob", "Zm9vYmFy" → "foobar" */
      /* each: decoded size and bytes equal, invalide == 0 */
  }
  static void test_base64_tolerances(void) {
      /* "TW\r\nFu" → "Man", invalide 0
         "TWE"      → "Ma",  invalide 0   (missing padding)
         "TW*Fu"    → "Man", invalide 1
         "TWE=garbage" → "Ma", invalide 1
         "SGVsbG8gV29ybGQ*" → "Hello World" (11 bytes), invalide 1
         "Q2Fmw6k=" → "Caf\xC3\xA9" */
  }
  static void test_qp_corps(void) {
      /* "Caf=C3=A9" → "Café"; "a=\r\nb" → "ab"; "a=\nb" → "ab"; "=c3=a9" → "é";
         "=ZZ" → "=ZZ"; "abc=" → "abc"; "a_b" → "a_b" (body mode) */
  }
  static void test_qp_mode_entete(void) {
      /* "Caf=C3=A9_cr=C3=A8me" with mode_entete=1 → "Café crème" */
  }
  ```
- [ ] **Step 2: Run** `msys 'make test decodage'`. It fails: undefined symbols.
- [ ] **Step 3: Implement** both decoders. Neither one allocates memory, and neither writes more than its size bound.
- [ ] **Step 4: Run** `msys 'make test'`. All tests pass.
- [ ] **Step 5: Commit:** `feat(mime): décodeurs base64 et quoted-printable`

---

### Task 7: Warnings and charsets to UTF-8

**Files:**
- Create: `src/mime/avertissements.{h,c}`, `src/mime/charset.{h,c}`
- Test: `tests/test_charset.c`

**Interfaces:**
- Consumes: `Arene` (Task 2), `utf8_encoder` and `utf8_sequence_valide` (Task 4), `Chaine` (Task 2)
- Produces:
  ```c
  /* avertissements.h */
  enum { AV_SANS_MESSAGE_ID = 1u << 0, AV_SANS_DATE = 1u << 1, AV_DATE_INVALIDE = 1u << 2,
         AV_CHARSET_INCONNU = 1u << 3, AV_UTF8_INVALIDE = 1u << 4, AV_FRONTIERE_NON_FERMEE = 1u << 5,
         AV_BASE64_INVALIDE = 1u << 6, AV_PLUSIEURS_FROM = 1u << 7, AV_ENTETES_SYNTHETIQUES = 1u << 8,
         AV_PJ_IGNOREE = 1u << 9 };
  void avertissements_texte(unsigned av, Chaine *sortie);  /* "AV_SANS_DATE,AV_UTF8_INVALIDE" in bit order, or "aucun" */
  /* charset.h */
  typedef enum { CS_UTF8, CS_ASCII, CS_LATIN1, CS_CP1252, CS_LATIN9, CS_INCONNU } JeuCaracteres;
  JeuCaracteres charset_identifier(const char *nom);  /* NULL or "" → CS_ASCII; case-insensitive; trims spaces and quotes */
  char *charset_vers_utf8(Arene *a, const unsigned char *src, size_t n, JeuCaracteres cs, unsigned *avert);
        /* NUL-terminated UTF-8, allocates 3n+1; CS_UTF8, CS_ASCII and CS_INCONNU are validated as UTF-8 (each invalid byte → U+FFFD, sets AV_UTF8_INVALIDE); CS_INCONNU also sets AV_CHARSET_INCONNU */
  ```
  **Aliases:**
  - `utf-8`, `utf8` → `CS_UTF8`
  - `us-ascii`, `ascii` → `CS_ASCII`
  - `iso-8859-1`, `iso8859-1`, `latin1`, `latin-1`, `l1` → `CS_LATIN1`
  - `windows-1252`, `cp1252`, `x-cp1252` → `CS_CP1252`
  - `iso-8859-15`, `latin9`, `latin-9` → `CS_LATIN9`

  **windows-1252 bytes `0x80–0x9F`:** use the standard WHATWG table. The undefined bytes `0x81`, `0x8D`, `0x8F`, `0x90` and `0x9D` become U+FFFD.

  **Latin-9:** same as Latin-1 except these eight bytes:

  | Byte | 0xA4 | 0xA6 | 0xA8 | 0xB4 | 0xB8 | 0xBC | 0xBD | 0xBE |
  |------|------|------|------|------|------|------|------|------|
  | Character | € | Š | š | Ž | ž | Œ | œ | Ÿ |

- [ ] **Step 1: Write the failing tests.**
  ```c
  /* test_charset_identifier: "ISO-8859-1" → CS_LATIN1, " \"UTF-8\" " → CS_UTF8, "Windows-1252" → CS_CP1252,
     "latin9" → CS_LATIN9, "" → CS_ASCII, "koi8-r" → CS_INCONNU */
  /* test_charset_latin1: "\xE9t\xE9" → "été"; "\xA4" → "¤" */
  /* test_charset_cp1252: "\x80" → "€", "\x92" → "’" (E2 80 99), "\x81" → U+FFFD */
  /* test_charset_latin9: "\xA4" → "€", "\xBD" → "œ" */
  /* test_charset_utf8_validation: "café" unchanged, avert 0; "\xC3\x28" → "\xEF\xBF\xBD(", AV_UTF8_INVALIDE;
     "\xC0\xAF" → two U+FFFD; "\xED\xA0\x80" → three U+FFFD */
  /* test_charset_inconnu: "abc" with CS_INCONNU → "abc", avert == AV_CHARSET_INCONNU */
  /* test_avertissements_texte: 0 → "aucun"; AV_SANS_DATE|AV_UTF8_INVALIDE → "AV_SANS_DATE,AV_UTF8_INVALIDE" */
  ```
- [ ] **Step 2: Run** `msys 'make test charset'`. It fails.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `msys 'make test'`. All tests pass.
- [ ] **Step 5: Commit:** `feat(mime): conversion des jeux de caractères vers UTF-8`

---

### Task 8: Header block parser and RFC 2047 encoded-words

**Files:**
- Create: `src/mime/entetes.{h,c}`, `src/mime/mots_encodes.{h,c}`
- Test: `tests/test_entetes.c`

**Interfaces:**
- Consumes: `Arene`, `Chaine`, `SmCode`, `base64_decoder`, `qp_decoder`, `charset_identifier`, `charset_vers_utf8`
- Produces:
  ```c
  /* entetes.h */
  #define ENTETES_CHAMPS_MAX 1000
  #define ENTETES_LIGNE_MAX  65536
  typedef struct { char *nom; char *valeur; } Entete;  /* valeur: unfolded (CR and LF removed, other whitespace kept), trimmed, not decoded */
  typedef struct { Entete *liste; size_t nb; } BlocEntetes;
  int entetes_analyser(Arene *a, const char *src, size_t n, int exiger_un_champ,
                       BlocEntetes *bloc, size_t *debut_corps);
      /* debut_corps: offset just after the blank line, or n if there is none.
         SM_ERR_FORMAT if exiger_un_champ and the first line (after an optional mbox "From " line) is not "Name: value";
         SM_ERR_LIMITE above ENTETES_CHAMPS_MAX fields or an unfolded field over ENTETES_LIGNE_MAX bytes.
         After the first field, an invalid line is skipped. */
  const char *entetes_trouver(const BlocEntetes *b, const char *nom);   /* first match, case-insensitive; NULL if absent */
  size_t      entetes_compter(const BlocEntetes *b, const char *nom);
  /* mots_encodes.h */
  char *mots_encodes_decoder(Arene *a, const char *valeur, unsigned *avert); /* UTF-8; plain text is validated as UTF-8 */
  ```
  A valid header name is one or more bytes in the range 33–126, excluding `:`.

- [ ] **Step 1: Write the failing tests.**
  ```c
  /* test_entetes_simple: "Subject: Bonjour\r\nFrom: a@b.tn\r\n\r\nCorps" → nb 2,
     trouver("subject") == "Bonjour", src + debut_corps starts with "Corps" */
  /* test_entetes_depliage: "Subject: une\r\n  ligne\r\n\tpliee\r\n\r\n" → "une  ligne\tpliee" */
  /* test_entetes_lf_seul: same as simple with "\n" only → same results */
  /* test_entetes_repetes: two Received lines → compter("received") == 2, kept in order */
  /* test_entetes_pas_d_entete: "Ceci n'est pas un en-tete\r\n\r\n" with exiger=1 → SM_ERR_FORMAT; with exiger=0 → SM_OK, nb 0 */
  /* test_entetes_ligne_mbox: "From a@b Thu Nov 19 13:05:00 2026\nSubject: x\n\n" → SM_OK, nb 1 */
  /* test_entetes_sans_corps: "Subject: x\r\n" → debut_corps == n */
  /* test_entetes_limites: 1001 fields → SM_ERR_LIMITE; a field folded to 70,000 bytes → SM_ERR_LIMITE */
  /* test_mots_encodes:
       "=?UTF-8?B?Q2Fmw6k=?=" → "Café"
       "=?ISO-8859-1?Q?Caf=E9_cr=E8me?=" → "Café crème"
       "=?utf-8?q?a?= =?utf-8?q?b?=" → "ab"
       "x =?utf-8?q?a?= y" → "x a y"
       "Re: =?UTF-8?B?w6l0w6k=?=" → "Re: été"
       "=?UTF-8?B?w6l0w6k=?=\r\n =?UTF-8?Q?_2026?=" after unfolding → "été 2026"
       "=?utf-8?B?abc" → "=?utf-8?B?abc" (unterminated, left literal)
       "=?koi8-r?B?YWJj?=" → "abc", avert & AV_CHARSET_INCONNU */
  ```
- [ ] **Step 2: Run** `msys 'make test entetes'`. It fails.
- [ ] **Step 3: Implement.** Scan line by line with `memchr('\n')`, and treat a CR before the LF as part of the line ending. Encoded-word syntax is `=?charset?B|Q?text?=` with no whitespace inside. Whitespace between two adjacent encoded-words is dropped.
- [ ] **Step 4: Run** `msys 'make test'`. All tests pass.
- [ ] **Step 5: Commit:** `feat(mime): en-têtes et mots encodés RFC 2047`

---

### Task 9: Structured header parameters (RFC 2231)

**Files:**
- Create: `src/mime/parametres.{h,c}`
- Test: `tests/test_parametres.c`

**Interfaces:**
- Consumes: `Arene`, `Chaine`, `mots_encodes_decoder`, `charset_vers_utf8`
- Produces:
  ```c
  typedef struct { char *nom; char *valeur; } Parametre;   /* nom lowercase, without the *N / * suffix; valeur decoded to UTF-8 */
  typedef struct { char *valeur_principale; Parametre *params; size_t nb; } ValeurStructuree; /* principale lowercase, trimmed */
  int parametres_analyser(Arene *a, const char *valeur, ValeurStructuree *res, unsigned *avert);
  const char *parametres_trouver(const ValeurStructuree *v, const char *nom);   /* first match; NULL if absent */
  ```
  **Rules:**
  - Values may be tokens or quoted strings with `\` escapes. An unterminated quote runs to the end of the value.
  - RFC 2231 extended values look like `nom*=charset'langue'%XX…`.
  - Continuations (`nom*0`, `nom*1*`, …) are joined in numeric order before percent-decoding. Only segments marked with `*` are percent-decoded, and the charset comes from segment 0.
  - A plain quoted value that contains `=?` goes through `mots_encodes_decoder`.
  - If a parameter appears twice, the first one wins.

- [ ] **Step 1: Write the failing tests.** Each line below is one call; check `valeur_principale` and the listed parameters.
  ```c
  /* `multipart/mixed; boundary="abc def"` → "multipart/mixed", boundary "abc def"
     `Text/HTML ; Charset = "utf-8"` → "text/html", charset "utf-8"
     `text/plain; charset=UTF-8; format=flowed` → charset "UTF-8", format "flowed"
     `attachment; filename*=UTF-8''%C3%A9t%C3%A9.pdf` → filename "été.pdf"
     `attachment; filename*0="rapport_"; filename*1="final.pdf"` → "rapport_final.pdf"
     `attachment; filename*0*=UTF-8''%C3%A9; filename*1*=t%C3%A9.pdf` → "été.pdf"
     `attachment; filename="=?UTF-8?B?w6l0w6kucGRm?="` → "été.pdf"
     `attachment; filename="a \"b\".txt"` → `a "b".txt`
     `inline; name="abc` → name "abc"
     `` (empty) → principale "", nb 0, SM_OK */
  ```
- [ ] **Step 2: Run** `msys 'make test parametres'`. It fails.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `msys 'make test'`. All tests pass.
- [ ] **Step 5: Commit:** `feat(mime): paramètres d'en-têtes et RFC 2231`

---

### Task 10: Address and date parsing

**Files:**
- Create: `src/mime/adresses.{h,c}`, `src/mime/dates.{h,c}`
- Test: `tests/test_adresses_dates.c`

**Interfaces:**
- Consumes: `Arene`, `mots_encodes_decoder`, `temps_jours_depuis_epoque`, `temps_date_valide`
- Produces:
  ```c
  typedef struct { char *nom; char *adresse; char *domaine; } Adresse;  /* nom decoded or ""; domain part lowercased in adresse and domaine */
  int adresse_analyser_from(Arene *a, const char *valeur, Adresse *res, unsigned *avert); /* SM_ERR_FORMAT if no '@' address is found */
  int date_rfc5322(const char *valeur, int64_t *utc);  /* SM_OK | SM_ERR_FORMAT */
  ```
  **Date rules:**
  - The weekday is optional.
  - Month names are English and matched case-insensitively.
  - Two-digit years: below 50 → 2000+, 50 or above → 1900+.
  - Seconds are optional.
  - The zone is `±HHMM` or one of `UT`, `GMT`, `Z` (+0), `EST`/`EDT` (−5/−4), `CST`/`CDT` (−6/−5), `MST`/`MDT` (−7/−6), `PST`/`PDT` (−8/−7).
  - A trailing `(comment)` is ignored.
  - Invalid calendar dates → `SM_ERR_FORMAT`.

- [ ] **Step 1: Write the failing tests.**
  ```c
  /* addresses (nom | adresse | domaine):
     `"Ben Salah, Amine" <amine.bensalah@SupCom.TN>` → "Ben Salah, Amine" | "amine.bensalah@supcom.tn" | "supcom.tn"
     `scolarite@supcom.tn` → "" | "scolarite@supcom.tn" | "supcom.tn"
     `scolarite@supcom.tn (Scolarité)` → "Scolarité" | "scolarite@supcom.tn"
     `=?UTF-8?B?w4lxdWlwZQ==?= <club@gdg.tn>` → "Équipe" | "club@gdg.tn"
     `"Prof \"X\"" <x@supcom.tn>` → `Prof "X"`
     `"a <b>" <c@d.tn>` → "a <b>" | "c@d.tn"
     `<x@y.tn>` → "" | "x@y.tn"
     `a@b.tn, c@d.tn` → "a@b.tn", avert & AV_PLUSIEURS_FROM
     `Pas d'adresse` → SM_ERR_FORMAT */
  /* dates:
     "Thu, 19 Nov 2026 13:05:00 +0000" → 1795093500
     "3 Dec 2026 09:00 +0100" → 1796284800
     "Thu, 19 Nov 26 13:05:00 GMT" → 1795093500
     "Thu, 19 Nov 2026 14:05:00 +0100 (CET)" → 1795093500
     "Thu, 19 Nov 2026 08:05:00 EST" → 1795093500
     "19 nov 2026 13:05:00 -0000" → 1795093500
     "29 Feb 2024 00:00:00 +0000" → 1709164800
     "29 Feb 2026 00:00:00 +0000", "32 Nov 2026 10:00 +0000", "", "demain" → SM_ERR_FORMAT */
  ```
- [ ] **Step 2: Run** `msys 'make test adresse'`. It fails.
- [ ] **Step 3: Implement.** Take the display name from the text before `<` (quotes removed, escapes resolved, then RFC 2047 decoded). Without `<`, take the first token that contains `@`, and use the comment, if any, as the name.
- [ ] **Step 4: Run** `msys 'make test'`. All tests pass.
- [ ] **Step 5: Commit:** `feat(mime): adresses et dates RFC 5322`

---

### Task 11: MIME tree → `Email`

**Files:**
- Create: `src/mime/email.h`, `src/mime/mime.c`
- Test: `tests/test_mime.c`

**Interfaces:**
- Consumes: everything in `src/mime/` above, `Arene`
- Produces (`email.h`):
  ```c
  #define MIME_PROFONDEUR_MAX 10
  #define MIME_PARTIES_MAX    500
  typedef struct { char *nom; char *type_declare; char *content_id; int en_ligne;
                   const unsigned char *donnees; size_t taille; } PieceJointe;
  typedef struct {
      Arene *arene; BlocEntetes entetes;
      char *message_id;                  /* without < >, "" if absent */
      char *de_nom, *de_adresse, *domaine; /* "" if no usable From */
      char *objet;                       /* decoded, "" if absent */
      int64_t date_envoi;                /* 0 if absent or invalid */
      int64_t date_reception;            /* from X-SupMail-Recu, else 0 */
      char *texte, *html;                /* UTF-8, NULL if absent */
      PieceJointe *pieces; size_t nb_pieces;
      int profondeur_max; unsigned avertissements;
  } Email;
  int  mime_analyser(const unsigned char *src, size_t n, Email **email);
       /* SM_OK. SM_ERR_FORMAT → *email = NULL. SM_ERR_PROFONDEUR / SM_ERR_LIMITE → *email is a
          partial Email (headers and identity fields filled, no parts); the caller frees it. SM_ERR_MEMOIRE. */
  void email_liberer(Email *e);         /* accepts NULL */
  ```
  **Rules (design §7.3):**
  - **Top level:** `entetes_analyser(…, exiger_un_champ = 1)`. Part headers use `exiger_un_champ = 0`.
  - **Defaults:** a missing Content-Type means `text/plain; charset=us-ascii`. A `multipart/*` with no `boundary` is treated as `text/plain`.
  - **Delimiter lines:** a line is a delimiter when it starts with `--boundary` and is followed only by optional spaces or tabs, then CRLF, LF or end of input. The closing delimiter has `--` after the boundary. The line break before a delimiter belongs to the delimiter, not to the part.
  - **Depth:** `profondeur_max` counts nested multiparts. A multipart at nesting level 11 → `SM_ERR_PROFONDEUR`. More than 500 leaf parts → `SM_ERR_LIMITE`.
  - **Body selection:** the first `text/plain` and the first `text/html` without `Content-Disposition: attachment` become `texte` and `html`. Every other leaf part is a `PieceJointe`. `message/rfc822` is a leaf part named `message.eml` when it has no filename.
  - **Attachment names:** `filename` from Content-Disposition, else `name` from Content-Type, else `sans_nom_<k>` (k = 1-based position among the attachments). `en_ligne` = disposition `inline`. `content_id` without `< >`.
  - **Transfer encoding** is case-insensitive. Any `invalide` flag from base64 sets `AV_BASE64_INVALIDE`.
  - **Top-level warnings and fields:**
    - `X-SupMail-Entetes: synthetiques` → `AV_ENTETES_SYNTHETIQUES`
    - any `X-SupMail-PJ-Ignoree` → `AV_PJ_IGNOREE`
    - `X-SupMail-Recu` parsed with `date_rfc5322` → `date_reception`
    - no `Message-ID` → `AV_SANS_MESSAGE_ID`; no `Date` → `AV_SANS_DATE`; unparsable `Date` → `AV_DATE_INVALIDE`
    - `From` that fails `adresse_analyser_from` → all three fields `""`, no error

- [ ] **Step 1: Write the failing tests.** Each test is an inline string message; build the nested ones with a small `Chaine` helper.
  ```c
  /* test_mime_texte_seul: headers + "Bonjour" → texte "Bonjour", html NULL, nb_pieces 0, profondeur_max 0 */
  /* test_mime_alternative: text + html → both set, profondeur_max 1 */
  /* test_mime_mixte_pieces: text + 2 base64 attachments → nb_pieces 2, names, type_declare lowercased, sizes 15 and 8 */
  /* test_mime_frontieres_prefixes (Review Focus 1): outer boundary "=_a", inner "=_a_1", delimiter lines
     "--=_a  \r\n" with trailing spaces → texte/html from the inner part, 1 attachment from the outer, no warnings */
  /* test_mime_profondeur: generated nesting of 10 multiparts → SM_OK, profondeur_max 10;
     11 → SM_ERR_PROFONDEUR with *email non-NULL and objet filled */
  /* test_mime_trop_de_parties: 501 leaf parts → SM_ERR_LIMITE; 500 → SM_OK */
  /* test_mime_pas_d_entetes: "pas un e-mail" → SM_ERR_FORMAT, *email == NULL */
  /* test_mime_frontiere_non_fermee: no closing delimiter → SM_OK, texte found, AV_FRONTIERE_NON_FERMEE */
  /* test_mime_message_rfc822: forwarded message part → one attachment "message.eml", not parsed */
  /* test_mime_identite: From/Subject/Date/Message-ID/X-SupMail-Recu → de_nom, de_adresse, domaine,
     objet, date_envoi 1795093500, date_reception 1795093530, message_id without <> */
  ```
- [ ] **Step 2: Run** `msys 'make test mime'`. It fails.
- [ ] **Step 3: Implement** `mime_analyser`: a recursive descent with an explicit depth argument. Each part is described by an offset and length into `src`. Decoded bytes and text go in the arena.
- [ ] **Step 4: Run** `msys 'make test'`. All tests pass.
- [ ] **Step 5: Commit:** `feat(mime): arbre MIME, corps et pièces jointes`

---

### Task 12: Summary renderer and fixture corpus

**Files:**
- Create: `src/mime/resume.c` (declared in `email.h`), `tests/test_fixtures.c`, and `tests/fixtures/01…16-*.eml` with a matching `.attendu` for each
- Modify: `src/mime/email.h` (add the declaration)

**Interfaces:**
- Produces:
  ```c
  void email_resumer(const Email *e, int code, Chaine *sortie);
  ```
  The output is exactly these lines, each ending with `\n`. When `e == NULL`, only the first line is printed.
  ```
  resultat: <sm_code_texte(code)>
  message_id: <…>
  de_nom: <…>
  de_adresse: <…>
  domaine: <…>
  objet: <…>
  date_envoi: <integer>
  date_reception: <integer>
  texte_debut: <first line of texte (CR removed), cut to 80 bytes with utf8_couper semantics; empty if NULL>
  html_present: <0|1>
  profondeur_max: <n>
  nb_pieces: <n>
  piece: <nom> | <type_declare> | <taille> | <en_ligne>     (one line per attachment, in order)
  avertissements: <avertissements_texte>
  ```

**Fixtures.** CRLF line endings except 10. Senders, names and phone numbers are made up. The defaults below apply unless the row says otherwise.
- **Shared headers:** `Date: Thu, 19 Nov 2026 13:05:00 +0000`, `Message-ID: <fNN@supcom.tn>`.
- **Attachment content:**
  - PDF = the 15 bytes `%PDF-1.4\n%%EOF\n`
  - PNG = the 8-byte signature `89 50 4E 47 0D 0A 1A 0A`
  - ICS = the 32 bytes `BEGIN:VCALENDAR\r\nEND:VCALENDAR\r\n`

| File | Content | Key expected values |
|---|---|---|
| 01-texte-simple | From `Scolarite SUP'COM <scolarite@supcom.tn>`, Subject `Changement de salle`, body `Bonjour,\nLe cours a lieu en salle B12.` | texte_debut `Bonjour,`, nb_pieces 0, avertissements aucun |
| 02-latin1-qp | Subject `=?ISO-8859-1?Q?R=E9union_du_club?=`, `charset=iso-8859-1`, QP body `D=E9but =E0 14h` | objet `Réunion du club`, texte_debut `Début à 14h` |
| 03-alternative | `multipart/alternative`: plain `Version texte` + HTML | html_present 1, profondeur_max 1 |
| 04-pieces-jointes | `multipart/mixed`: text + `emploi.pdf` (`application/pdf`) + `logo.png` (`image/png`) | `piece: emploi.pdf \| application/pdf \| 15 \| 0`, `piece: logo.png \| image/png \| 8 \| 0` |
| 05-nom-rfc2231 | PDF named via `filename*0*=UTF-8''%C3%89preuve%20de%20; filename*1*=traitement%20du%20signal.pdf` | `piece: Épreuve de traitement du signal.pdf \| application/pdf \| 15 \| 0` |
| 06-image-en-ligne | `multipart/related`: HTML with `<img src="cid:logo1">` + inline PNG, `Content-ID: <logo1>` | `piece: logo.png \| image/png \| 8 \| 1`, texte_debut empty |
| 07-capture-macro-mail | Exactly the macro format (design §6). Transport headers include `Received` ×2, `Authentication-Results: spf=pass … dkim=pass … dmarc=pass`, `X-SupMail-Capture: 1`, `X-SupMail-Type: mail`, `X-SupMail-Recu: Thu, 19 Nov 2026 13:05:30 +0000`, `X-SupMail-Type-Origine: multipart/mixed; boundary="orig"`. Subject `Énoncé du TP3`, plain + HTML in base64, attachment `=?UTF-8?B?…?=` for `TP3 énoncé.pdf` | date_reception 1795093530, `piece: TP3 énoncé.pdf \| application/pdf \| 15 \| 0` |
| 08-capture-macro-reunion | Macro format, `X-SupMail-Type: reunion`, attachment `invitation.ics` (`text/calendar; method=REQUEST`) | `piece: invitation.ics \| text/calendar \| 32 \| 0` |
| 09-capture-macro-synthetique | Macro format, `X-SupMail-Entetes: synthetiques`, `X-SupMail-PJ-Ignoree: video.mp4; raison=taille` | avertissements `AV_ENTETES_SYNTHETIQUES,AV_PJ_IGNOREE` |
| 10-fins-de-ligne-lf | Same as 01 with LF only | Same values as 01 except message_id `f10@supcom.tn` |
| 11-sans-message-id | 01 without Message-ID | message_id empty, `AV_SANS_MESSAGE_ID` |
| 12-frontiere-non-fermee | `multipart/mixed` with no closing delimiter | texte found, `AV_FRONTIERE_NON_FERMEE` |
| 13-pas-d-entetes | Starts with `Ceci n'est pas un e-mail` | only `resultat: SM_ERR_FORMAT` |
| 14-base64-tronque | Attachment `note.txt` with body `SGVsbG8gV29ybGQ*` | `piece: note.txt \| text/plain \| 11 \| 0`, `AV_BASE64_INVALIDE` |
| 15-entetes-pliees-utf8 | Subject `=?UTF-8?B?w6l0w6k=?=` folded onto `=?UTF-8?Q?_2026?=`; From raw UTF-8 `Équipe GDG <gdg@supcom.tn>`; Date `Thu, 19 Nov 2026 14:05:00 +0100 (CET)` | objet `été 2026`, de_nom `Équipe GDG`, date_envoi 1795093500 |
| 16-owa-meme-message | The **same message as 07** as Outlook Web would export it: original MIME, QP HTML, a different boundary, no `X-SupMail-*` headers, same Message-ID, Date, From, Subject and attachment | date_reception 0, same piece line as 07 |

- [ ] **Step 1: Write `tests/test_fixtures.c`.** `test_fixtures_corpus` iterates `pf_lister("tests/fixtures", ".eml")`. For each file it reads it, runs `mime_analyser`, renders `email_resumer(e, code, &sortie)`, and compares with the `.attendu` file (CRLF there normalized to LF). On a mismatch it prints both texts. It also asserts that at least 16 fixtures were found.
- [ ] **Step 2: Write the 16 fixtures and their `.attendu`.** Write each `.attendu` from the content and the table, **not** by copying program output. Convert line endings with `unix2dos` (Git Bash) for every file except 10. Verify: `grep -L $'\r' tests/fixtures/*.eml` lists only `10-fins-de-ligne-lf.eml`.
- [ ] **Step 3: Run** `msys 'make test fixtures'`. It fails: `email_resumer` undefined.
- [ ] **Step 4: Implement `email_resumer`.** Run `msys 'make test'`. All tests pass. If a fixture still mismatches, find which side is wrong against the table, and only fix the `.attendu` when the table says it's wrong.
- [ ] **Step 5: Commit:** `test(mime): résumé d'e-mail et corpus de 16 fixtures`

---

### Task 13: HTML to text and the stored extract

**Files:**
- Create: `src/mime/html_texte.{h,c}`
- Test: `tests/test_html.c`

**Interfaces:**
- Consumes: `Arene`, `Chaine`, `utf8_encoder`, `utf8_couper`, `Email`
- Produces:
  ```c
  #define EXTRAIT_POINTS_MAX 1500
  char *html_vers_texte(Arene *a, const char *html, size_t n);
  char *extrait_construire(Arene *a, const Email *e, size_t nb_points_max); /* texte if it has non-whitespace content, else html_vers_texte(html), else ""; cut with utf8_couper */
  ```
  **Rules:**
  - Drop tags and comments. Conditional comments `<!--[if …]>…<![endif]-->` are comments.
  - Drop the contents of `<script>`, `<style>` and `<head>`.
  - These tags become a line break: `<br>`, `</p>`, `</div>`, `</tr>`, `<li>`, `</h1>`–`</h6>`.
  - Runs of spaces, tabs and newlines in the text become one space. Tag-generated line breaks are kept, but three or more in a row collapse to two.
  - Trim the start and end of the result.
  - Entities: numeric `&#N;` and `&#xH;`, plus the named ones `amp lt gt quot apos nbsp` (`nbsp` → plain space) and `eacute egrave ecirc euml agrave acirc ccedil ugrave ucirc ocirc icirc iuml laquo raquo euro rsquo lsquo rdquo ldquo hellip ndash mdash` (lowercase only). Unknown entities stay literal.

- [ ] **Step 1: Write the failing tests.**
  ```c
  /* "<p>Bonjour</p><p>Salle B12</p>" → "Bonjour\nSalle B12"
     "<style>p{color:red}</style><p>A</p>" → "A"
     "<script>alert(1)</script>B" → "B"
     "<!-- cache -->C" → "C"
     "Caf&eacute; &amp; cr&egrave;me &#233;&#xE9;&nbsp;fin" → "Café & crème éé fin"
     "a<br>b<br/>c" → "a\nb\nc"
     "<head><title>T</title></head><body>X</body>" → "X"
     "a   \n\n  b" → "a b"
     "&zzz;" → "&zzz;"
     "<li>un<li>deux" → "un\ndeux"
     "texte<p" → "texte" */
  /* test_html_outlook_mso (Review Focus 4):
     "<html><head><style>.x{}</style></head><body><!--[if mso]><v:shape/><![endif]--><p class=MsoNormal>Salle&nbsp;&nbsp;B12<o:p></o:p></p><p class=MsoNormal><o:p>&nbsp;</o:p></p><p>DS lundi</p></body></html>"
     → "Salle B12\n\nDS lundi" */
  /* test_extrait: texte "x"*2000 → 1500 bytes; texte "é"*2000 → 3000 bytes (1500 points);
     texte NULL + html "<p>H</p>" → "H"; texte "  \r\n" + html "<p>H</p>" → "H"; neither → "" */
  ```
- [ ] **Step 2: Run** `msys 'make test html'`. It fails.
- [ ] **Step 3: Implement** a single-pass state machine with these states: text, tag, comment, skipped element.
- [ ] **Step 4: Run** `msys 'make test'`. All tests pass.
- [ ] **Step 5: Commit:** `feat(mime): HTML vers texte et extrait`

---

### Task 14: Fingerprint

**Files:**
- Create: `src/intake/empreinte.{h,c}`
- Test: `tests/test_empreinte.c`

**Interfaces:**
- Consumes: `Email`, `entetes_trouver`, `Sha256`
- Produces:
  ```c
  int  empreinte_calculer(const Email *e, char hex[65]);           /* SM_OK | SM_ERR_MEMOIRE */
  void empreinte_brute(const unsigned char *d, size_t n, char hex[65]);   /* sha256_hex of the raw bytes */
  void empreinte_trop_gros(const char *nom, uint64_t taille, char hex[65]); /* sha256_hex of "trop-gros\n<nom>\n<taille>" */
  ```
  The canonical text is exactly what design §7.5 specifies: version line, lowercase message_id, trimmed raw `Date` (empty if absent), lowercase sender address, decoded subject, then one line `nom\ttaille` per attachment sorted by `strcmp` on the name (ties broken by size). Every line ends with `\n`.

- [ ] **Step 1: Write the failing tests.**
  ```c
  /* test_empreinte_format_exact: parse a message with Message-ID <ABC@x>, Date "Thu, 19 Nov 2026 13:05:00 +0000",
     From a@B.tn, Subject Salut, one attachment b.txt of 3 bytes →
     hex == sha256_hex("supmail-empreinte-v1\nabc@x\nThu, 19 Nov 2026 13:05:00 +0000\na@b.tn\nSalut\nb.txt\t3\n") */
  /* test_empreinte_frontieres_differentes: same message with two different boundaries → equal */
  /* test_empreinte_ordre_pieces: attachments in swapped order → equal */
  /* test_empreinte_objet_different: subject changed → different */
  /* test_empreinte_macro_et_owa_identiques (Review Focus 5): fixtures 07 and 16 → equal */
  /* test_empreinte_trop_gros: equals sha256_hex("trop-gros\nx.eml\n31457280") */
  ```
- [ ] **Step 2: Run** `msys 'make test empreinte'`. It fails.
- [ ] **Step 3: Implement.** Stream the canonical text into `Sha256` and sort a malloc'd index array, so the text is never built in one buffer.
- [ ] **Step 4: Run** `msys 'make test'`. All tests pass.
- [ ] **Step 5: Commit:** `feat(intake): empreinte canonique`

---

### Task 15: SQLite storage

**Files:**
- Create: `third_party/sqlite/{sqlite3.c,sqlite3.h,VERSION}`, `src/storage/stockage.h`, `src/storage/stockage_sqlite.c`
- Test: `tests/test_stockage.c`

**Interfaces:**
- Consumes: `PieceJointe` (Task 11), `Arene`, `pf_maintenant`
- Produces:
  ```c
  typedef struct Stockage Stockage;
  typedef struct { const char *couche, *regle, *gravite, *detail; } Alerte;  /* gravite: "basse" | "moyenne" | "haute" */
  typedef struct {
      const char *message_id, *empreinte, *expediteur, *expediteur_nom, *domaine, *objet, *extrait, *statut;
      int64_t date_envoi, date_reception; unsigned avertissements;
      const PieceJointe *pieces; size_t nb_pieces;
  } EnregistrementEmail;
  typedef struct { int64_t id, date_reception; char *expediteur, *objet, *statut; int nb_pieces; } ResumeEmail;
  typedef struct { char *nom, *type_declare, *verdict; int64_t taille; } FichePiece;
  typedef struct { char *couche, *regle, *gravite, *detail; int64_t date; } FicheAlerte;
  typedef struct {
      int64_t id, date_envoi, date_reception, cree_le; unsigned avertissements;
      char *message_id, *empreinte, *expediteur, *expediteur_nom, *domaine, *objet, *extrait, *statut;
      FichePiece *pieces; size_t nb_pieces; FicheAlerte *alertes; size_t nb_alertes;
  } FicheEmail;
  int  stockage_ouvrir(Stockage **s, const char *chemin_bd);    /* creates schema v1 if user_version = 0; SM_ERR_BD if > 1 */
  void stockage_fermer(Stockage *s);
  void stockage_definir_delai_attente(Stockage *s, int ms);     /* busy_timeout, default 5000 */
  int  stockage_existe(Stockage *s, const char *message_id, const char *empreinte, int *existe);
  int  stockage_enregistrer(Stockage *s, const EnregistrementEmail *e, const Alerte *alertes, size_t nb_alertes, int64_t *id);
       /* one BEGIN IMMEDIATE … COMMIT; SM_ERR_DOUBLON on a UNIQUE violation; SM_ERR_BD otherwise (rolled back) */
  int  stockage_lister(Stockage *s, int n, Arene *a, ResumeEmail **res, size_t *nb);  /* newest id first */
  int  stockage_obtenir(Stockage *s, int64_t id, Arene *a, FicheEmail **fiche);       /* SM_ERR_INTROUVABLE */
  ```
  The schema is exactly design §7.4, plus:
  - `CREATE INDEX idx_pj_email ON pieces_jointes(email_id)`
  - `CREATE INDEX idx_alertes_email ON alertes_securite(email_id)`

  NULL strings are stored as `''` for `message_id` and as NULL for the other columns. `cree_le` and each alert's `date` are `pf_maintenant()`.

- [ ] **Step 1: Vendor SQLite (ask the user first).** Download the current amalgamation zip from `https://www.sqlite.org/download.html` into the scratchpad, check it against the SHA3-256 shown on that page, then copy `sqlite3.c` and `sqlite3.h` into `third_party/sqlite/`. Write the version to `VERSION`. Run `msys 'make'`: it builds.
- [ ] **Step 2: Write the failing tests** (each uses a fresh `mt_dossier_temp` database).
  ```c
  /* test_stockage_schema: after ouvrir, PRAGMA user_version == 1 and the 3 tables exist (query sqlite3 directly) */
  /* test_stockage_aller_retour: enregistrer (2 pieces, 1 alerte) → obtenir returns every field equal, nb_pieces 2,
     verdict "non_analyse", nb_alertes 1 */
  /* test_stockage_existe_et_doublon: existe → 1 after insert, 0 for another empreinte;
     a second enregistrer with the same (message_id, empreinte) → SM_ERR_DOUBLON, COUNT(*) still 1 */
  /* test_stockage_message_id_vide: two rows with message_id NULL and different empreintes → both stored;
     same empreinte → SM_ERR_DOUBLON */
  /* test_stockage_lister_ordre: 3 inserts, lister(2) → ids 3 then 2, nb_pieces right */
  /* test_stockage_introuvable: obtenir(9999) → SM_ERR_INTROUVABLE */
  /* test_stockage_atomicite: statut "xyz" (CHECK fails) with 2 pieces → SM_ERR_BD, 0 rows in emails and pieces_jointes */
  /* test_stockage_reouverture: close, reopen → data still there */
  /* test_stockage_version_future: set user_version = 2 manually → ouvrir returns SM_ERR_BD */
  ```
- [ ] **Step 3: Run** `msys 'make test stockage'`. It fails.
- [ ] **Step 4: Implement.**
  - On open: `journal_mode=WAL`, `foreign_keys=ON`, `busy_timeout`.
  - Every statement is prepared with `sqlite3_prepare_v2` and bound parameters.
  - Map `SQLITE_CONSTRAINT_UNIQUE` → `SM_ERR_DOUBLON`.
- [ ] **Step 5: Run** `msys 'make test'`. All tests pass.
- [ ] **Step 6: Commit:** `feat(storage): stockage SQLite, schéma v1`

---

### Task 16: Processing one file

**Files:**
- Create: `src/intake/traitement.{h,c}`
- Test: `tests/test_traitement.c`

**Interfaces:**
- Consumes: `pf_*`, `mime_analyser`, `email_liberer`, `extrait_construire`, `empreinte_*`, `stockage_*`, `journal_ecrire`
- Produces:
  ```c
  #define SM_TAILLE_MAX_EMAIL (25u * 1024u * 1024u)
  typedef struct { const char *dossier_donnees; Stockage *stockage; int conserver; uint64_t taille_max; int64_t age_min_s; } ContexteIntake;
  void intake_contexte_defaut(ContexteIntake *c, const char *dossier_donnees, Stockage *s); /* taille_max = SM_TAILLE_MAX_EMAIL, age_min_s = 2, conserver = 0 */
  int  intake_preparer_dossiers(const char *dossier_donnees);   /* depot/ quarantaine/ traites/ journal/ */
  typedef enum { RES_ENREGISTRE, RES_DOUBLON, RES_QUARANTAINE, RES_REESSAYER } ResultatTraitement;
  ResultatTraitement intake_traiter_fichier(ContexteIntake *ctx, const char *nom); /* nom is relative to depot/ */
  ```
  **Behavior** (design §7.2 and §8):
  - **Size:** larger than `taille_max` → quarantine with `empreinte_trop_gros`, alert `intake / taille_email / moyenne / "taille=<n>"`.
  - **Parse failure:**
    - `SM_ERR_FORMAT` → alert `eml_mal_forme / moyenne`
    - `SM_ERR_PROFONDEUR` → `mime_trop_profond / haute`
    - `SM_ERR_LIMITE` → `mime_limite / haute`

    The quarantine row takes its identity fields from the partial Email when there is one, `empreinte_brute` of the file, and `statut = 'quarantaine'`.
  - **Quarantine order:** insert the row (`SM_ERR_DOUBLON` counts as success), then `pf_renommer` into `quarantaine/<nom>`. A failed rename → `RES_REESSAYER`.
  - **Normal path:**
    - an existing `(message_id, empreinte)` → remove the file, `RES_DOUBLON`;
    - otherwise insert with `statut = 'recu'` and `extrait_construire(…, EXTRAIT_POINTS_MAX)`; `date_reception` falls back to `pf_maintenant()` when it's 0;
    - `SM_ERR_DOUBLON` from the insert → treat as a duplicate;
    - after the commit, remove the file, or move it to `traites/<nom>` when `conserver` is set;
    - if the removal fails, log it and still return `RES_ENREGISTRE` (the next pass finds it as a duplicate).
  - **Any other storage or I/O error:** the file stays where it is → `RES_REESSAYER`.
  - **Logging:** one log line per file: `<nom> → enregistre|doublon|quarantaine (<regle>)|reessayer (<code>)`.

- [ ] **Step 1: Write the failing tests.** Each test uses a fresh data folder, `intake_preparer_dossiers`, a fixture copied into `depot/`, and `journal_silencieux(1)`.
  ```c
  /* test_traitement_enregistre: fixture 04 → RES_ENREGISTRE, file gone from depot/, 1 email row with statut "recu" and 2 pieces */
  /* test_traitement_conserver: conserver=1 → file in traites/, not in depot/ */
  /* test_traitement_doublon: process 04, copy 04 again under another name → RES_DOUBLON, file gone, still 1 row */
  /* test_traitement_macro_puis_owa: process 07, then 16 → RES_DOUBLON */
  /* test_traitement_trop_gros: taille_max = 100 → RES_QUARANTAINE, file in quarantaine/, alerte regle "taille_email" */
  /* test_traitement_mal_forme: fixture 13 → RES_QUARANTAINE, alerte "eml_mal_forme", file in quarantaine/ */
  /* test_traitement_trop_profond: generated 11-level nesting → RES_QUARANTAINE, alerte "mime_trop_profond",
     the row's objet filled from the partial Email */
  /* test_traitement_bd_verrouillee: a second sqlite3 connection holds BEGIN EXCLUSIVE; delai_attente = 50 ms →
     RES_REESSAYER, file still in depot/; release the lock → processing again gives RES_ENREGISTRE */
  /* test_traitement_extrait_et_date: fixture 06 (HTML only) → extrait non-empty with no '<';
     fixture 01 → date_reception within 5 s of pf_maintenant() */
  ```
- [ ] **Step 2: Run** `msys 'make test traitement'`. It fails.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `msys 'make test'`. All tests pass.
- [ ] **Step 5: Commit:** `feat(intake): traitement d'un fichier, quarantaine, reprise`

---

### Task 17: Passes, backoff, watch loop, import

**Files:**
- Create: `src/intake/surveillance.{h,c}`
- Test: `tests/test_surveillance.c`

**Interfaces:**
- Consumes: Task 16, `pf_*`
- Produces:
  ```c
  typedef struct EtatPasses EtatPasses;
  EtatPasses *intake_etat_creer(void);
  void        intake_etat_liberer(EtatPasses *e);
  typedef struct { size_t enregistres, doublons, quarantaines, reessais, recents_ignores, en_attente; } StatsPasse;
  int  intake_passe(ContexteIntake *ctx, EtatPasses *etat, StatsPasse *stats);
  int  intake_surveiller(ContexteIntake *ctx, volatile sig_atomic_t *arret);  /* runs passes 1000 ms apart until *arret */
  void intake_nom_neuf(int64_t utc, uint32_t alea, char nom[32]);          /* "YYYYMMDD-HHMMSS-xxxxxxxx.eml", UTC, 8 lowercase hex */
  int  intake_importer(const char *dossier_donnees, const char *source, size_t *nb_copies);
       /* every *.eml directly inside source → depot/<intake_nom_neuf>.tmp, then rename to .eml; source files untouched */
  ```
  **Rules:**
  - **Each pass** lists `depot/*.eml` in name order, skips anything younger than `age_min_s` (counted in `recents_ignores`), and calls `intake_traiter_fichier` on the rest.
  - **Backoff:** when a file returns `RES_REESSAYER` on pass `p`, for the `echecs`-th time in a row, its next attempt is pass `p + min(2^(echecs−1), 300)`. Passes in between count it in `en_attente`. Its entry is removed as soon as it succeeds or the file disappears.
  - **Stale `.tmp` files:** a `depot/*.tmp` older than 3600 s gets one `J_AVERT` per name per run, and is never touched.
  - **Import names:** `intake_importer` draws a new random value whenever the name already exists.

- [ ] **Step 1: Write the failing tests.**
  ```c
  /* test_passe_traite_tout: 3 valid fixtures + fixture 13 in depot/ (age_min_s = 0) → stats 3 enregistres, 1 quarantaine, depot/ empty */
  /* test_passe_fichier_recent_ignore (Review Focus 2): age_min_s = 3600 → recents_ignores 1, file still in depot/,
     0 rows; age_min_s = 0 → processed */
  /* test_passe_tmp_ignore: x.eml.tmp in depot/ → never processed, never removed */
  /* test_passe_reessai_progressif: lock the database (as in Task 16); passes 1..8 → the file is attempted on passes
     1, 2, 4, 8 (reessais) and counted en_attente on the others */
  /* test_nom_neuf: intake_nom_neuf(1795093500, 0xabcd, n) → "20261119-130500-0000abcd.eml" */
  /* test_import_sources_intactes: import tests/fixtures → nb_copies equals the number of .eml that
     pf_lister finds in tests/fixtures, every source file's bytes unchanged, that many .eml in depot/, no .tmp left */
  /* test_import_dossier_accentue (Review Focus 3): source folder "Téléchargements/été 2026" holding "Épreuve.eml" → nb_copies 1 */
  /* test_surveiller_arret: arret set to 1 before the call → returns SM_OK after at most one pass */
  ```
- [ ] **Step 2: Run** `msys 'make test passe'`. It fails.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `msys 'make test'`. All tests pass.
- [ ] **Step 5: Commit:** `feat(intake): surveillance du dépôt, reprise progressive, import`

---

### Task 18: Command-line interface and README

**Files:**
- Create: `src/cli/cli.{h,c}`, `README.md`
- Modify: `src/main.c`
- Test: `tests/test_cli.c`

**Interfaces:**
- Consumes: Tasks 5, 11–17
- Produces:
  ```c
  int cli_executer(int argc, char **argv, FILE *sortie, FILE *erreurs);  /* returns the exit code */
  ```
  `main` calls `pf_arguments_utf8`, `pf_console_utf8`, then `cli_executer(argc, argv, stdout, stderr)`.

  **Syntax:** `supmail [--donnees DOSSIER] <commande> [arguments]`. The data folder is `--donnees`, else `SUPMAIL_DONNEES`, else `pf_dossier_donnees_defaut`.

  Every command except `analyser` calls `intake_preparer_dossiers` and opens `<donnees>/supmail.db`. `surveiller` and `importer` also open `journal/supmail.log`.

  **Exit codes:** 0 on success, 1 on an error (`Erreur : <message>` on `erreurs`), 2 on usage errors (usage text on `erreurs`).

  **Commands:**
  - **`surveiller [--conserver]`:**
    - take `<donnees>/supmail.lock`; if it's held, print `Erreur : une surveillance est déjà en cours.` and exit 1;
    - install a SIGINT handler that sets the stop flag;
    - print `Surveillance de <depot> — Ctrl+C pour arrêter.`, then run `intake_surveiller`.
  - **`importer <dossier>`:**
    - print `<n> fichier(s) copié(s) dans le dépôt.`;
    - if the lock is free, run one `intake_passe` with `age_min_s = 0` and print `Traités : <e> enregistré(s), <d> doublon(s), <q> en quarantaine, <r> à réessayer.`;
    - otherwise print `La surveillance en cours les traitera.`
  - **`lister [-n N]`** (default 20): one line per email,
    `#<id>  <temps_local_court(date_reception)>  <expediteur or "(inconnu)">  <objet cut to 50 code points>  [<statut>]  PJ:<n>`
    Print `Aucun e-mail enregistré.` when empty.
  - **`afficher <id>`:** these labeled lines in order: `Identifiant`, `Expéditeur` (`nom <adresse>`), `Objet`, `Envoyé le`, `Reçu le`, `Statut`, `Avertissements`. Then `Pièces jointes :` with lines `  - nom (type, N octets) [verdict]`, `Alertes :` with lines `  - couche/regle (gravite) detail`, and `Extrait :` followed by the extract. An unknown id → `Erreur : e-mail <id> introuvable.`, exit 1.
  - **`analyser <fichier.eml>`:** read the file (25 MB cap), print `email_resumer`, then `entetes: <nb>`. This command needs no data folder.

- [ ] **Step 1: Write the failing tests.** They capture `sortie` and `erreurs` with `tmpfile()` and use a fresh temp data folder through `--donnees`.
  ```c
  /* test_cli_sans_commande: argv {"supmail"} → exit 2, erreurs contains "surveiller" and "importer" */
  /* test_cli_analyser: analyser tests/fixtures/02-latin1-qp.eml → exit 0, output contains "objet: Réunion du club\n" */
  /* test_cli_importer_puis_lister: importer tests/fixtures → exit 0, output contains "16 fichier(s) copié(s)" and
     "1 en quarantaine" and "1 doublon(s)" (07 and 16 are the same message); lister -n 100 → 15 lines starting with "#"
     (14 "[recu]" + 1 "[quarantaine]") */
  /* test_cli_afficher: afficher on the id of fixture 04 → contains "  - emploi.pdf (application/pdf, 15 octets) [non_analyse]" */
  /* test_cli_afficher_introuvable: afficher 9999 → exit 1, erreurs "Erreur : e-mail 9999 introuvable." */
  /* test_cli_surveiller_deja_en_cours: hold the lock in the test, then surveiller → exit 1 with the message above */
  ```
  Before implementing, check the `lister` count in `test_cli_importer_puis_lister` against Task 12's table:
  - 16 files go in;
  - 13 is quarantined: 1 row, statut `quarantaine`;
  - 07 and 16 collapse into one row;
  - 10 and 11 are distinct from 01 (different or missing Message-ID).

  That leaves 14 `recu` rows + 1 quarantine row = 15. Which of 07 and 16 counts as the duplicate depends on the random import names, and it doesn't change the counts.
- [ ] **Step 2: Run** `msys 'make test cli'`. It fails.
- [ ] **Step 3: Implement** `cli.c` and `main.c`.
- [ ] **Step 4: Run** `msys 'make && make test'`. All tests pass.
  Manual check: `./build/supmail.exe --donnees build/demo importer tests/fixtures` then `./build/supmail.exe --donnees build/demo lister`. In a Windows console, accents display correctly.
- [ ] **Step 5: Write `README.md`** (French): what Phase 1 does, installing MSYS2 and the packages, `make` / `make test` / `make test-linux`, the commands with examples, where data lives, and a link to `capture/GUIDE_ACTIVATION.md`.
- [ ] **Step 6: Commit:** `feat(cli): commandes surveiller, importer, lister, afficher, analyser`

---

### Task 19: Robustness stress test and full memory check

**Files:**
- Create: `tests/test_robustesse.c`

**Interfaces:**
- Consumes: `mime_analyser`, `email_liberer`, `email_resumer`, `extrait_construire`, `empreinte_calculer`

- [ ] **Step 1: Write the test.**
  `test_robustesse_corpus` takes every fixture and:
  - parses every prefix of length 0, 64, 128, … up to the file size;
  - applies `SUPMAIL_STRESS` mutations (default 2000), each with a fixed-seed LCG (seed 12345, `x = x * 1103515245 + 12345`), mutating 1–8 random bytes to random values.

  On each run, call `mime_analyser`. When it returns an `Email`, also run `email_resumer`, `extrait_construire` and `empreinte_calculer`, then `email_liberer`. The only assertion is that every return code is a known `SmCode`. The real check is that nothing crashes under the sanitizers.
- [ ] **Step 2: Run** `msys 'make test robustesse'`. It passes on Windows.
- [ ] **Step 3: Run** `msys 'make test-linux'`.
  - **ASan/UBSan run:** all tests pass, no sanitizer report.
  - **Valgrind run:** `ERROR SUMMARY: 0 errors`, `definitely lost: 0 bytes`, `indirectly lost: 0 bytes`.

  If any of these fail, fix the code and add the failing input as a regression test in the owning module's test file.
- [ ] **Step 4: Commit:** `test: robustesse par mutations, vérification mémoire Linux`

---

### Task 20: Outlook capture macro and activation guide

**Files:**
- Create: `capture/SupMailCapture.bas`, `capture/ThisOutlookSession.txt`, `capture/GUIDE_ACTIVATION.md`

**Interfaces:**
- Produces: `.eml` files matching design §6 and fixtures 07–09. Procedures:
  ```vb
  Public Sub SupMail_Capturer(ByVal item As Object)       ' MailItem / MeetingItem, anything else is logged and skipped
  Public Sub SupMail_ExporterSelection()                   ' every selected item in the active explorer
  Private Function EntetesTransport(ByVal item As Object) As String          ' "" if the property is missing
  Private Function NettoyerEntetes(ByVal brut As String, ByRef typeOrigine As String) As String
  Private Function EntetesSynthetiques(ByVal item As Object) As String
  Private Function DateRfc5322Utc(ByVal pa As Object, ByVal d As Date) As String   ' English names, "+0000"
  Private Function Base64Octets(octets() As Byte) As String                ' MSXML bin.base64, LF → CRLF
  Private Function Base64Utf8(ByVal s As String) As String
  Private Function MotEncode(ByVal nom As String) As String                ' plain if ASCII, else =?UTF-8?B?…?=
  Private Sub EcrireTexte(ByVal flux As Object, ByVal s As String)
  Private Sub Journaliser(ByVal message As String)                         ' journal\capture.log; never subject or sender
  Private Const DOSSIER_DONNEES As String = ""                             ' "" → %LOCALAPPDATA%\SupMail
  Private Const TAILLE_MAX_PJ As Long = 26214400
  ```
  `ThisOutlookSession.txt` holds the `Application_NewMailEx` handler. It splits `EntryIDCollection` on `,`, then calls `SupMail_Capturer Session.GetItemFromID(id)` with `On Error Resume Next` around each call.

- [ ] **Step 1: Write the macro** following design §6 point by point:
  - headers: transport headers or synthetic ones, `X-SupMail-*` headers, removal of `MIME-Version` / `Content-Type` / `Content-Transfer-Encoding` together with their continuation lines;
  - the multipart body, attachments through `%TEMP%\SupMail\`, `invitation.ics` via `GetAssociatedAppointment(False).SaveAs …, olICal`;
  - stream writing, BOM removal, `.tmp` then rename;
  - file name from `intake_nom_neuf`'s format, in UTC;
  - when Outlook can't read the body (encrypted email): headers only, plus `X-SupMail-Corps: indisponible` (design §10).
- [ ] **Step 2: Static checks.** These commands must print nothing:
  - `grep -n -i -E 'MsgBox|CallByName|\.Save\b|\.(Delete|Move)\b|UnRead *=' capture/SupMailCapture.bas`. *(After the Phase 1b review)* This replaces `\.Delete|\.Move`: `FileSystemObject.DeleteFile` now passes, and `CallByName` is refused so those methods can't be called by name. See `capture/GUIDE_ACTIVATION.md`.
  - `grep -L $'\r' capture/SupMailCapture.bas` (CRLF required)
- [ ] **Step 3: Format check without Outlook.** Write `tests/fixtures/README.md` saying which macro procedure produces each header of fixtures 07–09. Check that every header the macro writes appears in at least one of those fixtures, and the reverse.
- [ ] **Step 4: Write `GUIDE_ACTIVATION.md`** (French, numbered steps with the exact Outlook menu names):
  1. check that you're on classic Outlook (*Fichier > Compte Office*);
  2. `Alt+F11`, *Fichier > Importer un fichier* → `SupMailCapture.bas`;
  3. paste the snippet into `ThisOutlookSession`;
  4. create a certificate with `SELFCERT.EXE` (its path under `Program Files\Microsoft Office\root\Office16`), *Outils > Signature électronique*;
  5. *Centre de gestion de la confidentialité > Paramètres des macros > Notifications pour les macros signées numériquement*;
  6. restart Outlook and accept the publisher;
  7. send yourself a test email and check `%LOCALAPPDATA%\SupMail\depot\`;
  8. troubleshooting via `journal\capture.log`;
  9. how to uninstall.
- [ ] **Step 5: Commit:** `feat(capture): macro VBA de capture et guide d'activation`

---

### Task 21: Acceptance walk-through

**Files:**
- Modify: `tests/fixtures/` (add one anonymized real capture with its `.attendu`), `README.md` (results section)

- [ ] **Step 1: Run the automated checks.**
  - `msys 'make clean && make && make test'` → zero warnings, `0 échecs`.
  - `msys 'make test-linux'` → ASan, UBSan and Valgrind clean.
- [ ] **Step 2: Walk the §8 failure table by hand** with `supmail --donnees build/accept surveiller --conserver` running in a second terminal:
  - drop fixture 04 → stored and moved to `traites/` within about 2 s;
  - drop it again → `doublon`;
  - drop 13 → `quarantaine/`;
  - stop the watcher with Ctrl+C mid-run → clean exit;
  - restart → leftover files get processed.
- [ ] **Step 3: Check on the real Outlook (with the user).** The user follows `GUIDE_ACTIVATION.md` on their classic Outlook, or allows Claude to drive it with computer use. They send themselves four emails: plain, accented subject, PDF attachment, and a meeting invitation from their own calendar.
  - Four `.eml` files appear in `depot\`.
  - With the watcher stopped, `supmail analyser` on each shows the right sender, decoded subject, `texte_debut`, attachments and `invitation.ics`.
  - Then `surveiller` stores them.
- [ ] **Step 4: Add one capture as a fixture.** Anonymize one of the real captures: replace names, addresses, IPs, the tenant id and the Message-ID domain with made-up values, and keep the structure. Add it as `tests/fixtures/17-capture-reelle.eml` with its `.attendu`. Update `test_cli_importer_puis_lister` for 17 files (16 lines in `lister`). Run `msys 'make test'`: all tests pass.
- [ ] **Step 5: Commit:** `test: acceptation de la phase 1 et capture réelle anonymisée`
