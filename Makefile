# SUBench — compilation (Linux, Android/Termux).
#   make              → ./subench (module OCR inclus si Tesseract et Leptonica sont installés)
#   make references   → recalcule les valeurs de src/references.h (seulement si une charge change)
#   make clean

CC ?= cc
PKG_CONFIG ?= pkg-config
HOSTCC ?= cc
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
CFLAGS   += $(OPTIONS) -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -pthread -Wall -Wextra -Ibuild -Isrc
LDFLAGS  += -pthread -lm

# Module OCR : Tesseract + Leptonica, détectés par pkg-config
OCR := $(shell $(PKG_CONFIG) --exists tesseract lept 2>/dev/null && echo 1)
ifeq ($(OCR),1)
  OCR_CFLAGS := -DAVEC_TESSERACT $(shell $(PKG_CONFIG) --cflags tesseract lept)
  OCR_LIBS   := $(shell $(PKG_CONFIG) --libs tesseract lept)
  OCR_ETAT   := module OCR : Tesseract $(shell $(PKG_CONFIG) --modversion tesseract)
else
  OCR_ETAT   := module OCR : absent (installer tesseract et leptonica pour activer ce module)
endif

# Module vidéo : bibliothèques FFmpeg, détectées par pkg-config
VIDEO := $(shell $(PKG_CONFIG) --exists libavcodec libavutil 2>/dev/null && echo 1)
ifeq ($(VIDEO),1)
  VIDEO_CFLAGS := -DAVEC_FFMPEG $(shell $(PKG_CONFIG) --cflags libavcodec libavutil)
  VIDEO_LIBS   := $(shell $(PKG_CONFIG) --libs libavcodec libavutil)
  VIDEO_ETAT   := module video : libavcodec $(shell $(PKG_CONFIG) --modversion libavcodec)
else
  VIDEO_ETAT   := module video : absent (installer les bibliotheques FFmpeg pour activer ce module)
endif

SRC := src/main.c src/runner.c src/util.c src/hash.c src/json.c src/sys_linux.c src/sys_commun.c src/report.c src/topologie.c \
       src/t_mem.c src/t_stockage.c src/t_quotidien.c src/t_endurance.c src/t_smt.c src/t_documents.c src/t_gpu.c src/t_accel.c
MINIZ := third_party/miniz/miniz.c third_party/miniz/miniz_tdef.c third_party/miniz/miniz_tinfl.c \
         third_party/miniz/miniz_zip.c
SHINE := $(wildcard third_party/shine/*.c)
OBJ := $(SRC:src/%.c=build/%.o) build/t_cpu.o build/t_ocr.o build/t_video.o \
       $(MINIZ:third_party/miniz/%.c=build/miniz_%.o) $(SHINE:third_party/shine/%.c=build/shine_%.o)

DEF_OPTIONS := -DSUBENCH_CFLAGS='"$(OPTIONS) ; calcul : $(SANS_VECTO) ; $(OCR_ETAT) ; $(VIDEO_ETAT)"'

subench: $(OBJ)
	$(CC) -o $@ $(OBJ) $(OCR_LIBS) $(VIDEO_LIBS) $(LDFLAGS) -ldl
	@echo "SUBench compile ($(OCR_ETAT) ; $(VIDEO_ETAT) ; GPU : Vulkan charge a l'execution)"

build:
	mkdir -p build

build/bin2c: tools/bin2c.c | build
	$(HOSTCC) -O2 -o $@ $<

build/viewer_html.h: web/rapport.html build/bin2c
	build/bin2c $< subench_viewer_html > $@

build/police_ttf.h: data/DejaVuSerif.ttf build/bin2c
	build/bin2c $< subench_police_ttf > $@

build/calcul_spv.h: shaders/calcul.spv build/bin2c
	build/bin2c $< subench_calcul_spv > $@

# Accélérations : références sans vectorisation automatique ; les variantes accélérées
# sont écrites explicitement (intrinsèques) et choisies à l'exécution.
build/t_accel.o: src/t_accel.c src/subench.h src/references.h | build
	$(CC) $(CFLAGS) $(SANS_VECTO) -c -o $@ $<

build/t_gpu.o: src/t_gpu.c src/subench.h build/calcul_spv.h | build
	$(CC) $(CFLAGS) -Ithird_party/vulkan -Wno-missing-field-initializers -c -o $@ $<

build/t_video.o: src/t_video.c src/subench.h | build
	$(CC) $(CFLAGS) $(VIDEO_CFLAGS) -Wno-unused-function -c -o $@ $<

build/report.o: src/report.c build/viewer_html.h src/subench.h
	$(CC) $(CFLAGS) -c -o $@ $<

build/main.o: src/main.c src/subench.h src/runner.h | build
	$(CC) $(CFLAGS) $(DEF_OPTIONS) -c -o $@ $<

# Calcul pur : vectorisation automatique interdite (implémentation de référence).
build/t_cpu.o: src/t_cpu.c src/subench.h src/references.h | build
	$(CC) $(CFLAGS) $(SANS_VECTO) -c -o $@ $<

build/t_ocr.o: src/t_ocr.c src/subench.h src/references.h build/police_ttf.h | build
	$(CC) $(CFLAGS) $(OCR_CFLAGS) -Wno-unused-function -c -o $@ $<

build/t_documents.o: src/t_documents.c src/subench.h src/references.h | build
	$(CC) $(CFLAGS) -Wno-missing-field-initializers -Wno-sign-compare -c -o $@ $<

build/%.o: src/%.c src/subench.h src/references.h | build
	$(CC) $(CFLAGS) -c -o $@ $<

build/miniz_%.o: third_party/miniz/%.c | build
	$(CC) -O2 -std=c11 -D_GNU_SOURCE -w -c -o $@ $<

build/shine_%.o: third_party/shine/%.c | build
	$(CC) -O2 -std=c11 -ffp-contract=off -w -c -o $@ $<

references: build/references
	build/references

build/references: tools/references.c $(filter-out build/main.o,$(OBJ))
	$(CC) $(CFLAGS) -o $@ tools/references.c $(filter-out build/main.o,$(OBJ)) $(OCR_LIBS) $(VIDEO_LIBS) $(LDFLAGS) -ldl

clean:
	rm -rf build subench

.PHONY: clean references
