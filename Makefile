# SupMail — Makefile (Windows avec MSYS2 UCRT64, et Linux)
#
#   make              construit build/supmail(.exe)
#   make test         construit et lance les tests (make test F=prefixe pour en filtrer)
#   make pieges       réécrit les e-mails piégés de tests/fixtures/pieges/ et les vérifie
#   make test-linux   lance les tests sous ASan/UBSan puis Valgrind dans un conteneur Docker
#   make asan         (Linux) tests compilés avec AddressSanitizer et UBSan
#   make valgrind     (Linux) tests sous Valgrind
#   make test-ui      tests de l'interface web (app.js) sous Node.js, sautés sans node
#   make clean        supprime le dossier de construction

BUILD ?= build
CC = gcc

# -isystem : les en-têtes de mongoose et cJSON ne sont pas soumis à nos avertissements.
CFLAGS_BASE = -std=c11 -Wall -Wextra -Wpedantic -O2 -g -Isrc -Ithird_party/sqlite \
              -isystem third_party/mongoose -isystem third_party/cjson -MMD -MP
CFLAGS ?= $(CFLAGS_BASE) -Werror
SQLITE_FLAGS ?= -std=c11 -O2 -g -w -MMD -MP -DSQLITE_THREADSAFE=0 -DSQLITE_OMIT_LOAD_EXTENSION \
                -DSQLITE_DQS=0 -DSQLITE_DEFAULT_FOREIGN_KEYS=1
# mongoose et cJSON : compilés tels quels, sans avertissements ; options MG_ENABLE_* par défaut,
# sans TLS (le serveur n'écoute que sur 127.0.0.1).
TIERS_FLAGS ?= -std=gnu11 -O2 -g -w -MMD -MP
LDFLAGS ?=

# Windows : variable OS=Windows_NT, ou uname qui renvoie MINGW64_NT… / MSYS_NT… (shell MSYS2).
# zlib (décompression contrôlée des archives, §7.2) : paquet MSYS2 mingw-w64-ucrt-x86_64-zlib, lié
# statiquement pour que supmail.exe reste sans DLL ; paquet Debian zlib1g-dev sous Linux.
UNAME := $(shell uname -s 2>/dev/null)
ifneq (,$(findstring Windows_NT,$(OS))$(findstring MINGW,$(UNAME))$(findstring MSYS,$(UNAME)))
  EXE = .exe
  PF_AUTRE = src/util/plateforme_posix.c
  LDLIBS = -Wl,-Bstatic -lz -Wl,-Bdynamic -lbcrypt -lws2_32 -liphlpapi
else
  EXE =
  PF_AUTRE = src/util/plateforme_win.c
  LDLIBS = -lz -lm
endif

SRC        = $(filter-out $(PF_AUTRE),$(wildcard src/*/*.c))
TESTS_SRC  = $(wildcard tests/*.c)
SQLITE_SRC = $(wildcard third_party/sqlite/sqlite3.c)
TIERS_SRC  = $(wildcard third_party/mongoose/mongoose.c third_party/cjson/cJSON.c)

OBJ        = $(SRC:%.c=$(BUILD)/obj/%.o)
TESTS_OBJ  = $(TESTS_SRC:%.c=$(BUILD)/obj/%.o)
SQLITE_OBJ = $(SQLITE_SRC:%.c=$(BUILD)/obj/%.o)
TIERS_OBJ  = $(TIERS_SRC:%.c=$(BUILD)/obj/%.o)
MAIN_OBJ   = $(BUILD)/obj/src/main.o

# Tableau de bord : les fichiers de src/web/static/ deviennent des chaînes C (fichier produit
# $(STATIQUES_C), tableau déclaré dans src/web/ressources_integrees.h) grâce à
# outils/embarquer.c, compilé avec le même compilateur : aucune autre dépendance.
STATIQUES       = src/web/static/index.html src/web/static/app.js src/web/static/style.css
EMBARQUER       = $(BUILD)/outils/embarquer$(EXE)
EMBARQUER_FLAGS ?= -std=c11 -Wall -Wextra -Wpedantic -Werror -O2
STATIQUES_C     = $(BUILD)/gen/ressources_integrees.c
STATIQUES_OBJ   = $(BUILD)/obj/gen/ressources_integrees.o

PROGRAMME  = $(BUILD)/supmail$(EXE)
BIN_TESTS  = $(BUILD)/tests$(EXE)

ASAN_FLAGS = -fsanitize=address,undefined -fno-omit-frame-pointer
# Code tiers sous ASan seulement : UBSan y relèverait des écarts qui ne sont pas les nôtres.
ASAN_TIERS = -fsanitize=address -fno-omit-frame-pointer
# Édition de liens sans PIE : avec vm.mmap_rnd_bits=32 (noyaux récents, WSL2), un exécutable PIE
# sous ASan de GCC 12 boucle ou plante au démarrage environ une fois sur quatre.
ASAN_LIEN  = $(ASAN_FLAGS) -no-pie

.PHONY: all test tests-bin pieges asan valgrind test-linux test-ui clean

all: $(PROGRAMME)

$(PROGRAMME): $(MAIN_OBJ) $(OBJ) $(STATIQUES_OBJ) $(SQLITE_OBJ) $(TIERS_OBJ)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(BIN_TESTS): $(TESTS_OBJ) $(OBJ) $(STATIQUES_OBJ) $(SQLITE_OBJ) $(TIERS_OBJ)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(EMBARQUER): outils/embarquer.c
	@mkdir -p $(dir $@)
	$(CC) $(EMBARQUER_FLAGS) -o $@ $<

# Noms servis sans « / » au début (MSYS2 en ferait un chemin Windows). Écrit d'abord un fichier
# temporaire : une sortie incomplète ne passe jamais pour à jour.
$(STATIQUES_C): $(EMBARQUER) $(STATIQUES)
	@mkdir -p $(dir $@)
	$(EMBARQUER) $@.tmp \
	        index.html "text/html; charset=utf-8" src/web/static/index.html \
	        app.js "text/javascript; charset=utf-8" src/web/static/app.js \
	        style.css "text/css; charset=utf-8" src/web/static/style.css
	mv $@.tmp $@

$(STATIQUES_OBJ): $(STATIQUES_C)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

tests-bin: $(BIN_TESTS)

$(BUILD)/obj/third_party/sqlite/%.o: third_party/sqlite/%.c
	@mkdir -p $(dir $@)
	$(CC) $(SQLITE_FLAGS) -c -o $@ $<

$(BUILD)/obj/third_party/%.o: third_party/%.c
	@mkdir -p $(dir $@)
	$(CC) $(TIERS_FLAGS) -c -o $@ $<

$(BUILD)/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

# Le programme aussi : sous Windows, un test lance supmail.exe avec des arguments accentués.
test: $(BIN_TESTS) $(PROGRAMME)
	rm -rf $(BUILD)/tmp
	SUPMAIL_TMP=$(BUILD)/tmp ./$(BIN_TESTS) $(F)

# Réécrit les e-mails piégés de tests/fixtures/pieges/ avec leurs fabriques (tests/test_pieges.c),
# puis les vérifie.
pieges: $(BIN_TESTS)
	rm -rf $(BUILD)/tmp
	SUPMAIL_TMP=$(BUILD)/tmp SUPMAIL_ECRIRE_PIEGES=1 ./$(BIN_TESTS) test_pieges

# Dossier des fichiers temporaires des tests asan et valgrind (test-linux le met sur le disque du
# conteneur : sur le dossier partagé par Windows, l'hôte réécrit la date de modification après coup).
TMP_TESTS ?= $(BUILD)

asan:
	$(MAKE) BUILD=$(BUILD)/asan CFLAGS="$(CFLAGS_BASE) -Werror $(ASAN_FLAGS)" \
	        SQLITE_FLAGS="$(SQLITE_FLAGS) $(ASAN_FLAGS)" \
	        TIERS_FLAGS="$(TIERS_FLAGS) $(ASAN_TIERS)" LDFLAGS="$(ASAN_LIEN)" tests-bin
	rm -rf $(TMP_TESTS)/asan/tmp
	SUPMAIL_TMP=$(TMP_TESTS)/asan/tmp \
	ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 \
	UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
	./$(BUILD)/asan/tests$(EXE) $(F)

valgrind: $(BIN_TESTS)
	rm -rf $(TMP_TESTS)/tmp
	SUPMAIL_TMP=$(TMP_TESTS)/tmp SUPMAIL_STRESS=200 \
	valgrind --leak-check=full --error-exitcode=1 ./$(BIN_TESTS) $(F)

# Dossier du projet vu par Docker : sous MSYS2, cygpath -m donne « C:/… » ; sans cygpath, CURDIR
# est déjà utilisable tel quel (« C:/… » avec un make Windows, chemin POSIX sous Linux).
DOSSIER_DOCKER = $(shell command -v cygpath >/dev/null 2>&1 && cygpath -m '$(CURDIR)' || echo '$(CURDIR)')

# Lancé depuis MSYS2 : MSYS2_ARG_CONV_EXCL empêche MSYS de réécrire /src en chemin Windows.
test-linux:
	docker build -t supmail-test tests/docker
	MSYS2_ARG_CONV_EXCL='*' docker run --rm -v "$(DOSSIER_DOCKER):/src" -w /src \
	        supmail-test make BUILD=build-linux TMP_TESTS=/tmp/supmail asan valgrind

# Tests de l'interface : app.js chargé dans Node.js avec un faux DOM et une fausse API
# (tests/ui/). Facultatifs et hors de make test : sautés si node est introuvable (NODE=chemin
# pour l'indiquer ; sous Windows, l'emplacement d'installation habituel est essayé).
NODE ?=
test-ui:
	@node="$(NODE)"; \
	if [ -z "$$node" ]; then node=$$(command -v node 2>/dev/null || true); fi; \
	if [ -z "$$node" ] && [ -x "/c/Program Files/nodejs/node.exe" ]; then \
	    node="/c/Program Files/nodejs/node.exe"; fi; \
	if [ -z "$$node" ]; then \
	    echo "test-ui : node introuvable, tests de l'interface sautés (NODE=chemin pour l'indiquer)."; \
	    exit 0; fi; \
	"$$node" tests/ui/test_app.js

clean:
	rm -rf $(BUILD)

-include $(OBJ:.o=.d) $(TESTS_OBJ:.o=.d) $(SQLITE_OBJ:.o=.d) $(TIERS_OBJ:.o=.d) $(MAIN_OBJ:.o=.d) \
         $(STATIQUES_OBJ:.o=.d)
