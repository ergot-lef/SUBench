# SUBench — compilation (Linux, Android/Termux).
#   make              → ./subench
#   make references   → recalcule src/references.h (seulement si une charge change)
#   make clean

CC ?= cc
ifeq ($(origin CC),default)
  CC := $(shell command -v clang >/dev/null 2>&1 && echo clang || echo gcc)
endif

EST_CLANG := $(shell $(CC) --version 2>/dev/null | grep -qi clang && echo 1)
ifeq ($(EST_CLANG),1)
  SANS_VECTO := -fno-vectorize -fno-slp-vectorize
else
  SANS_VECTO := -fno-tree-vectorize
endif

# Implémentation de référence : -O2, cible de base de l'architecture (pas de -march=native),
# contraction FMA interdite pour des calculs à virgule reproductibles.
OPTIONS  := -O2 -std=c11 -ffp-contract=off
CFLAGS   ?=
CFLAGS   += $(OPTIONS) -D_GNU_SOURCE -pthread -Wall -Wextra -Ibuild -Isrc
LDFLAGS  += -pthread -lm

SRC := src/main.c src/runner.c src/util.c src/hash.c src/json.c src/sys_linux.c src/report.c \
       src/t_mem.c src/t_stockage.c src/t_quotidien.c src/t_endurance.c
MINIZ := third_party/miniz/miniz.c third_party/miniz/miniz_tdef.c third_party/miniz/miniz_tinfl.c \
         third_party/miniz/miniz_zip.c
OBJ := $(SRC:src/%.c=build/%.o) build/t_cpu.o $(MINIZ:third_party/miniz/%.c=build/miniz_%.o)

DEF_OPTIONS := -DSUBENCH_CFLAGS='"$(OPTIONS) ; calcul : $(SANS_VECTO)"'

subench: $(OBJ)
	$(CC) -o $@ $(OBJ) $(LDFLAGS)

build:
	mkdir -p build

build/bin2c: tools/bin2c.c | build
	$(CC) -O2 -o $@ $<

build/viewer_html.h: web/rapport.html build/bin2c
	build/bin2c $< subench_viewer_html > $@

build/report.o: src/report.c build/viewer_html.h src/subench.h
	$(CC) $(CFLAGS) -c -o $@ $<

build/main.o: src/main.c src/subench.h src/runner.h | build
	$(CC) $(CFLAGS) $(DEF_OPTIONS) -c -o $@ $<

# Calcul pur : vectorisation automatique interdite (implémentation de référence).
build/t_cpu.o: src/t_cpu.c src/subench.h src/references.h | build
	$(CC) $(CFLAGS) $(SANS_VECTO) -c -o $@ $<

build/%.o: src/%.c src/subench.h src/references.h | build
	$(CC) $(CFLAGS) -c -o $@ $<

build/miniz_%.o: third_party/miniz/%.c | build
	$(CC) -O2 -std=c11 -D_GNU_SOURCE -w -c -o $@ $<

references: build/references
	build/references

build/references: tools/references.c $(filter-out build/main.o,$(OBJ))
	$(CC) $(CFLAGS) -o $@ tools/references.c $(filter-out build/main.o,$(OBJ)) $(LDFLAGS)

clean:
	rm -rf build subench

.PHONY: clean references
