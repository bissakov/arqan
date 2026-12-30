CC      ?= cc
SIZE_CFLAGS := -ffunction-sections -fdata-sections \
               -fno-asynchronous-unwind-tables -fno-unwind-tables
SIZE_LDFLAGS := -Wl,-O1,--gc-sections -s
CFLAGS  ?= -std=c17 -O2 -Wall -Wextra -Wpedantic -Wconversion \
           -fno-strict-aliasing -pipe -flto=auto $(SIZE_CFLAGS) \
           -fstack-protector-strong -D_FORTIFY_SOURCE=2
LDFLAGS ?= -flto=auto $(SIZE_LDFLAGS)
LIBS    ?= -lcurl
MATH_LIBS ?= -Wl,--as-needed -lm

CFLAGS += $(EXTRA_CFLAGS)

ifeq ($(origin BUILD_REV),undefined)
BUILD_REV := $(shell \
    top=$$(git -C '$(CURDIR)' rev-parse --show-toplevel 2>/dev/null) && \
    [ "$$top" = '$(CURDIR)' ] && \
    hash=$$(git -C '$(CURDIR)' rev-parse --short=7 HEAD 2>/dev/null) && \
    { git -C '$(CURDIR)' update-index -q --refresh >/dev/null 2>&1; \
      if git -C '$(CURDIR)' diff-index --quiet HEAD -- 2>/dev/null; \
      then echo "g$$hash"; else echo "g$$hash-dirty"; fi; })
endif
export BUILD_REV

ifneq ($(BUILD_REV),)
ifneq ($(shell printf '%s\n' '$(BUILD_REV)' | grep -Ex 'g[0-9a-f]{7,40}(-dirty)?'),$(BUILD_REV))
$(error BUILD_REV must look like g1a2b3c4 or g1a2b3c4-dirty, or be empty)
endif
REV_CFLAGS := -DAGENT_BUILD_REV='"+$(BUILD_REV)"'
else
REV_CFLAGS :=
endif

CURL_MODE ?= dlopen
CURL_CFLAGS :=
ifeq ($(CURL_MODE),dlopen)
CURL_CFLAGS := -DAGENT_CURL_DLOPEN=1
LIBS := -ldl
endif

SANFLAGS := -fsanitize=address,undefined -fno-sanitize-recover=all \
            -fno-omit-frame-pointer -g
ASAN_BUILD := build/asan
ASAN_BIN := bin/asan

FILCC ?= /opt/fil/bin/filcc
FIL_BUILD := build/fil
FIL_BIN := bin/fil
FIL_DROP := -flto=auto -fstack-protector-strong -D_FORTIFY_SOURCE=2 \
            $(SIZE_CFLAGS) $(SIZE_LDFLAGS)

STATIC_BUILD := build/musl
STATIC_BIN := bin/musl
STATIC_LIBS ?= $(shell pkg-config --static --libs libcurl)

EL9_BUILD := build/el9
EL9_BIN := bin/el9

BUILDDIR ?= build
BINDIR  ?= bin

SRC     := src/main.c
OBJ     := $(BUILDDIR)/arqan.o
REV_STAMP := $(BUILDDIR)/build-rev
LEXBOR_OBJ := $(BUILDDIR)/vendor/lexbor.o
WUFFS_OBJ := $(BUILDDIR)/vendor/wuffs.o
MINIZ_OBJ := $(BUILDDIR)/vendor/miniz.o
IMAGE_OBJ := $(WUFFS_OBJ) $(MINIZ_OBJ)
VENDOR_OBJ := $(LEXBOR_OBJ) $(IMAGE_OBJ)
BIN     := $(BINDIR)/arqan
TEST_OBJ := $(BUILDDIR)/arqan-test.o
TEST_BIN := $(BINDIR)/arqan-test
UNIT_SRC := tests/unit/main.c
UNIT_BIN := $(BINDIR)/arqan-unit
HL_BIN  := $(BINDIR)/arqan-highlight
HL_OWN  := $(BUILDDIR)/highlight/arqan-highlight.o $(BUILDDIR)/highlight/queries.o
HL_LANG := c cpp rust go python javascript typescript tsx bash json toml yaml \
           csharp ini properties gitattributes requirements xml dockerfile \
           cmake nix hcl make kotlin swift
HL_PARSE := $(addprefix $(BUILDDIR)/highlight/,$(addsuffix -parser.o,$(HL_LANG)))
HL_SCAN_LANG := cpp rust python javascript typescript tsx bash toml yaml csharp \
                properties xml dockerfile cmake nix hcl kotlin swift
HL_SCAN := $(addprefix $(BUILDDIR)/highlight/,$(addsuffix -scanner.o,$(HL_SCAN_LANG)))
HL_OBJ  := $(HL_OWN) $(BUILDDIR)/highlight/tree-sitter.o $(HL_PARSE) $(HL_SCAN)
HL_CPPFLAGS := -Isrc -Ihighlight -Ivendor/tree-sitter/include \
               -Ivendor/tree-sitter/runtime
VENDOR_CFLAGS ?= -std=c17 -Os -fno-strict-aliasing -pipe -flto=auto -w \
                 $(SIZE_CFLAGS) -D_DEFAULT_SOURCE \
                 -D_POSIX_C_SOURCE=200809L

PYTHON  ?= python3

CLANG_FORMAT ?= $(or $(wildcard .tools/clang-format-22.1.8/bin/clang-format),clang-format)
CLANG_FORMAT_VERSION := 22
FMT_SRC := $(wildcard src/*.c src/*.h highlight/*.c highlight/*.h \
                      tests/unit/*.c tests/unit/*.h tests/fuzz/*.c)

.PHONY: all minimal clean clean-asan run test test-update asan test-asan mock \
        test-ci \
        clean-fil fil test-fil clean-static static test-static \
        clean-el9 el9 test-el9 \
        bench bench-fast bench-slow bench-baseline fuzz \
        bench-guard check-curl-types check-cppcheck check-sparse check-flawfinder check-valgrind check-lint lint \
        check-globals test-unit fmt check-format check-clang-format \
        package-linux test-package-linux release-linux publish-repos FORCE

all: $(BIN) $(HL_BIN)

minimal: $(BIN)

$(BIN): $(OBJ) $(VENDOR_OBJ)
	@mkdir -p $(BINDIR)
	$(CC) $(CFLAGS) $(OBJ) $(VENDOR_OBJ) -o $@ $(LDFLAGS) $(LIBS) $(MATH_LIBS)

$(REV_STAMP): FORCE
	@mkdir -p $(BUILDDIR)
	@if [ ! -f '$@' ] || [ "$$(cat '$@')" != '$(BUILD_REV)' ]; then \
	    printf '%s\n' '$(BUILD_REV)' > '$@'; fi

FORCE:

$(OBJ): $(SRC) $(wildcard src/*.c) $(wildcard src/*.h) $(REV_STAMP)
	@mkdir -p $(BUILDDIR)
	$(CC) $(CFLAGS) $(CURL_CFLAGS) $(REV_CFLAGS) -c $(SRC) -o $@

$(LEXBOR_OBJ): vendor/lexbor/bridge.c vendor/lexbor/bridge.h \
               vendor/lexbor/lexbor.c
	@mkdir -p $(BUILDDIR)/vendor
	$(CC) $(VENDOR_CFLAGS) -Ivendor/lexbor -c $< -o $@

$(WUFFS_OBJ): vendor/wuffs/bridge.c vendor/wuffs/bridge.h \
              vendor/wuffs/wuffs-v0.3.c
	@mkdir -p $(BUILDDIR)/vendor
	$(CC) $(VENDOR_CFLAGS) -c $< -o $@

$(MINIZ_OBJ): vendor/miniz/bridge.c vendor/miniz/bridge.h \
              vendor/miniz/miniz.c vendor/miniz/miniz.h
	@mkdir -p $(BUILDDIR)/vendor
	$(CC) $(VENDOR_CFLAGS) -c $< -o $@

$(TEST_OBJ): $(SRC) $(wildcard src/*.c) $(wildcard src/*.h)
	@mkdir -p $(BUILDDIR)
	$(CC) $(CFLAGS) $(CURL_CFLAGS) -DAGENT_TESTING -c $(SRC) -o $@

$(TEST_BIN): $(TEST_OBJ) $(VENDOR_OBJ)
	@mkdir -p $(BINDIR)
	$(CC) $(CFLAGS) $(TEST_OBJ) $(VENDOR_OBJ) -o $@ $(LDFLAGS) $(LIBS) \
	    $(MATH_LIBS)

$(HL_BIN): $(HL_OBJ)
	@mkdir -p $(BINDIR)
	$(CC) $(HL_OBJ) -o $@ $(LDFLAGS)
	./$@ --self-test

$(BUILDDIR)/highlight/arqan-highlight.o: highlight/arqan-highlight.c \
                                  highlight/queries.h src/highlight_protocol.h
	@mkdir -p $(BUILDDIR)/highlight
	$(CC) $(CFLAGS) $(HL_CPPFLAGS) -c $< -o $@

$(BUILDDIR)/highlight/queries.o: highlight/queries.c highlight/queries.h
	@mkdir -p $(BUILDDIR)/highlight
	$(CC) $(CFLAGS) $(HL_CPPFLAGS) -c $< -o $@

$(BUILDDIR)/highlight/tree-sitter.o: vendor/tree-sitter/runtime/lib.c \
                              $(wildcard vendor/tree-sitter/runtime/*.c) \
                              $(wildcard vendor/tree-sitter/runtime/*.h)
	@mkdir -p $(BUILDDIR)/highlight
	$(CC) $(VENDOR_CFLAGS) $(HL_CPPFLAGS) -c $< -o $@

define HL_PARSER_RULE
$$(BUILDDIR)/highlight/$(1)-parser.o: vendor/tree-sitter/grammars/$(1)/parser.c \
                              $$(wildcard vendor/tree-sitter/include/tree_sitter/*.h)
	@mkdir -p $$(BUILDDIR)/highlight
	$$(CC) $$(VENDOR_CFLAGS) $$(HL_CPPFLAGS) -c $$< -o $$@
endef
$(foreach lang,$(HL_LANG),$(eval $(call HL_PARSER_RULE,$(lang))))

define HL_SCANNER_RULE
$$(BUILDDIR)/highlight/$(1)-scanner.o: vendor/tree-sitter/grammars/$(1)/scanner.c \
                               $$(wildcard vendor/tree-sitter/include/tree_sitter/*.h) \
                               $$(wildcard vendor/tree-sitter/common/*.h) \
                               $$(wildcard vendor/tree-sitter/grammars/$(1)/*.h) \
                               $$(wildcard vendor/tree-sitter/grammars/$(1)/schema.*.c)
	@mkdir -p $$(BUILDDIR)/highlight
	$$(CC) $$(VENDOR_CFLAGS) $$(HL_CPPFLAGS) -c $$< -o $$@
endef
$(foreach lang,$(HL_SCAN_LANG),$(eval $(call HL_SCANNER_RULE,$(lang))))

run: $(BIN)
	./$(BIN)

test: all $(TEST_BIN)
	ARQAN_TEST_BIN=$(TEST_BIN) $(PYTHON) tests/run.py $(T)

test-update: all $(TEST_BIN)
	ARQAN_TEST_BIN=$(TEST_BIN) $(PYTHON) tests/run.py --update $(T)

CI_JOBS ?= 4
test-ci: all $(TEST_BIN)
	ARQAN_TEST_BIN=$(TEST_BIN) ARQAN_TEST_JOBS=$(CI_JOBS) \
	    $(PYTHON) tests/run.py $(T)

asan:
	$(MAKE) all $(ASAN_BIN)/arqan-test \
	    BUILDDIR='$(ASAN_BUILD)' BINDIR='$(ASAN_BIN)' \
	    CFLAGS='$(filter-out -flto=auto -D_FORTIFY_SOURCE=2 $(SIZE_CFLAGS),$(CFLAGS)) $(SANFLAGS)' \
	    LDFLAGS='$(filter-out -flto=auto $(SIZE_LDFLAGS),$(LDFLAGS)) $(SANFLAGS)' \
	    VENDOR_CFLAGS='$(filter-out -flto=auto $(SIZE_CFLAGS),$(VENDOR_CFLAGS)) $(SANFLAGS)'

test-asan: asan
	ASAN_OPTIONS=detect_leaks=0 ARQAN_TEST_BIN=$(ASAN_BIN)/arqan-test \
	    $(PYTHON) tests/run.py $(T)

fil:
	@command -v $(FILCC) >/dev/null 2>&1 || { \
	    echo "$(FILCC) not found. Install the Fil-C /opt/fil distribution"; \
	    echo "from https://fil-c.org/install_optfil, or set FILCC=<path>."; \
	    exit 1; }
	$(MAKE) all $(FIL_BIN)/arqan-test \
	    CC='$(FILCC)' BUILDDIR='$(FIL_BUILD)' BINDIR='$(FIL_BIN)' \
	    CFLAGS='$(filter-out $(FIL_DROP),$(CFLAGS)) -g' \
	    LDFLAGS='$(filter-out $(FIL_DROP),$(LDFLAGS))' \
	    VENDOR_CFLAGS='$(filter-out $(FIL_DROP),$(VENDOR_CFLAGS)) -g'

test-fil: fil
	ARQAN_TEST_BIN=$(FIL_BIN)/arqan-test $(PYTHON) tests/run.py $(T)

static:
	@case '$(shell $(CC) -dumpmachine)' in *musl*) ;; *) \
	    echo "$(CC) targets $(shell $(CC) -dumpmachine), not musl. Run"; \
	    echo "scripts/build-musl.sh, which builds and enters the builder"; \
	    echo "image this target expects."; \
	    exit 1 ;; esac
	@pkg-config --exists libcurl 2>/dev/null || { \
	    echo "pkg-config cannot describe libcurl. Install its development"; \
	    echo "package, or pass the full archive list as STATIC_LIBS."; \
	    exit 1; }
	$(MAKE) all $(STATIC_BIN)/arqan-test \
	    BUILDDIR='$(STATIC_BUILD)' BINDIR='$(STATIC_BIN)' \
	    CFLAGS='$(CFLAGS) -static-pie' LDFLAGS='$(LDFLAGS) -static-pie' \
	    CURL_MODE=link LIBS='$(STATIC_LIBS)'

test-static: static
	ARQAN_TEST_BIN=$(STATIC_BIN)/arqan-test $(PYTHON) tests/run.py $(T)

check-curl-types:
	$(MAKE) bin/link/arqan CURL_MODE=link BUILDDIR=build/link BINDIR=bin/link

check-globals:
	$(PYTHON) scripts/check-globals.py

# NOTE: each recipe is one shell, so a missing tool skips the rest of it. Under CI
# a missing tool fails instead.
check-cppcheck:
	@if ! command -v cppcheck >/dev/null 2>&1; then \
	    echo "cppcheck not found"; [ -z "$(CI)" ]; exit; fi; \
	cppcheck --enable=warning,performance,portability --inline-suppr --quiet --error-exitcode=1 -Isrc src/ && \
	$(PYTHON) -m unittest tests.test_unused_functions && \
	$(PYTHON) scripts/check-unused-functions.py

check-sparse:
	@if ! command -v cgcc >/dev/null 2>&1; then \
	    echo "cgcc not found (sparse)"; [ -z "$(CI)" ]; exit; fi; \
	out=$$(cgcc -Isrc -D_DEFAULT_SOURCE -std=c17 -c src/main.c -o /tmp/_sparse.o 2>&1 | grep -v "unknown escape sequence" | grep -v "note: in included" | grep -v "^$$" | grep -v "too many warnings"); \
	if echo "$$out" | grep -q "warning:"; then echo "$$out"; exit 1; fi

check-flawfinder:
	@if ! command -v flawfinder >/dev/null 2>&1; then \
	    echo "flawfinder not found"; [ -z "$(CI)" ]; exit; fi; \
	flawfinder --minlevel=5 --error-level=5 --quiet src/

check-valgrind: all $(UNIT_BIN)
	@if ! command -v valgrind >/dev/null 2>&1; then \
	    echo "valgrind not found"; [ -z "$(CI)" ]; exit; fi; \
	valgrind --tool=memcheck --leak-check=full --error-exitcode=1 --errors-for-leak-kinds=definite,indirect ./$(BIN) --help >/dev/null && \
	valgrind --tool=memcheck --error-exitcode=1 ./$(UNIT_BIN) >/dev/null

check-lint: check-cppcheck check-sparse check-flawfinder
lint: check-lint

check-clang-format:
	@command -v $(CLANG_FORMAT) >/dev/null 2>&1 || { \
	    echo "$(CLANG_FORMAT) not found. Install clang-format"; \
	    echo "$(CLANG_FORMAT_VERSION), for example with"; \
	    echo "'pipx install clang-format==$(CLANG_FORMAT_VERSION).1.8'."; \
	    exit 1; }
	@v=`$(CLANG_FORMAT) --version | sed -n 's/.*version \([0-9][0-9]*\).*/\1/p'`; \
	    [ "$$v" = "$(CLANG_FORMAT_VERSION)" ] || { \
	    echo "clang-format $$v formats differently from the pinned"; \
	    echo "$(CLANG_FORMAT_VERSION). Install that major version and point"; \
	    echo "CLANG_FORMAT at it."; \
	    exit 1; }

fmt: check-clang-format
	$(CLANG_FORMAT) -i $(FMT_SRC)

check-format: check-clang-format
	@$(CLANG_FORMAT) --dry-run -Werror $(FMT_SRC) || { \
	    echo "Formatting differs from .clang-format. Run 'make fmt'."; \
	    exit 1; }

# Standalone: links no libcurl and reads no terminal, so it needs only src/
# and the image decoder and compressor.
$(UNIT_BIN): $(UNIT_SRC) $(wildcard src/*.c) $(wildcard src/*.h) $(IMAGE_OBJ)
	@mkdir -p $(BINDIR)
	$(CC) $(CFLAGS) -Isrc $(UNIT_SRC) $(IMAGE_OBJ) -o $@

test-unit: $(UNIT_BIN)
	$(UNIT_BIN)

FUZZ_CC     ?= clang
FUZZ_SRC    := $(wildcard tests/fuzz/*.c)
FUZZ_BIN    := $(patsubst tests/fuzz/%.c,$(BINDIR)/fuzz/%,$(FUZZ_SRC))
FUZZ_CFLAGS := -std=c17 -g -O1 -fsanitize=fuzzer,address,undefined \
               -fno-sanitize-recover=undefined -Isrc

$(BINDIR)/fuzz/%: tests/fuzz/%.c $(wildcard src/*.c) $(wildcard src/*.h)
	@mkdir -p $(dir $@)
	$(FUZZ_CC) $(FUZZ_CFLAGS) $< -o $@

$(BINDIR)/fuzz/fuzz_thumb: tests/fuzz/fuzz_thumb.c $(wildcard src/*.c) \
                           $(wildcard src/*.h) $(wildcard vendor/wuffs/*) \
                           $(wildcard vendor/miniz/*)
	@mkdir -p $(dir $@)
	$(FUZZ_CC) $(FUZZ_CFLAGS) $< vendor/wuffs/bridge.c vendor/miniz/bridge.c \
	    -o $@

$(BINDIR)/fuzz/fuzz_pdf: tests/fuzz/fuzz_pdf.c $(wildcard src/*.c) \
                         $(wildcard src/*.h) $(wildcard vendor/wuffs/*)
	@mkdir -p $(dir $@)
	$(FUZZ_CC) $(FUZZ_CFLAGS) $< vendor/wuffs/bridge.c -o $@

FUZZ_HL_BUILD := $(BUILDDIR)/fuzz-highlight
FUZZ_HL_OBJ := $(patsubst $(BUILDDIR)/%,$(FUZZ_HL_BUILD)/%,\
               $(filter-out $(BUILDDIR)/highlight/arqan-highlight.o,$(HL_OBJ)))
FUZZ_HL_VENDOR_CFLAGS := -std=c17 -g -O1 -w \
                         -fsanitize=fuzzer-no-link,address,undefined \
                         -D_DEFAULT_SOURCE -D_POSIX_C_SOURCE=200809L

$(BINDIR)/fuzz/fuzz_highlight: tests/fuzz/fuzz_highlight.c \
                               highlight/arqan-highlight.c highlight/queries.c \
                               highlight/queries.h src/highlight_protocol.h \
                               $(wildcard vendor/tree-sitter/runtime/*) \
                               $(wildcard vendor/tree-sitter/grammars/*/*.c)
	$(MAKE) --no-print-directory BUILDDIR='$(FUZZ_HL_BUILD)' CC='$(FUZZ_CC)' \
	    CFLAGS='$(FUZZ_HL_VENDOR_CFLAGS)' \
	    VENDOR_CFLAGS='$(FUZZ_HL_VENDOR_CFLAGS)' $(FUZZ_HL_OBJ)
	@mkdir -p $(dir $@)
	$(FUZZ_CC) $(FUZZ_CFLAGS) $(HL_CPPFLAGS) $< $(FUZZ_HL_OBJ) -o $@

fuzz: $(FUZZ_BIN)

el9:
	$(MAKE) all $(EL9_BIN)/arqan-test \
	    BUILDDIR='$(EL9_BUILD)' BINDIR='$(EL9_BIN)'

test-el9: el9
	ARQAN_TEST_BIN=$(EL9_BIN)/arqan-test $(PYTHON) tests/run.py $(T)

mock:
	$(PYTHON) -m tests.mockprovider.server $(MOCK_ARGS)

bench: all
	$(PYTHON) -m bench.run $(B)

bench-slow: all
	$(PYTHON) -m bench.run --slow $(B)

bench-fast: all $(TEST_BIN)
	ARQAN_TEST_BIN=$(TEST_BIN) $(PYTHON) -m bench.run $(B)

bench-baseline: all
	$(PYTHON) -m bench.run --slow --json bench-baseline.json $(B)

REF ?= HEAD
bench-guard:
	./scripts/bench-guard.sh $(REF) $(B)

package-linux: all
	./scripts/package-linux.sh

test-package-linux: package-linux
	$(PYTHON) tests/package_linux.py

release-linux:
	./scripts/release-linux.sh

publish-repos:
	./scripts/publish-repos.sh

clean:
	rm -rf build bin dist
	rm -rf tests/__pycache__ tests/*/__pycache__

clean-asan:
	rm -rf $(ASAN_BUILD) $(ASAN_BIN)

clean-fil:
	rm -rf $(FIL_BUILD) $(FIL_BIN)

clean-static:
	rm -rf $(STATIC_BUILD) $(STATIC_BIN)

clean-el9:
	rm -rf $(EL9_BUILD) $(EL9_BIN)
