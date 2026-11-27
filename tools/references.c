/* SUBench — calcule les résultats attendus des charges canoniques (src/references.h).
 * À relancer seulement si une charge canonique change ; les valeurs doivent alors
 * être publiées avec une nouvelle version du format. */
#include "../src/subench.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

uint64_t calcul_chaine(uint64_t n, uint64_t x);
void calcul_independantes(uint64_t n, uint64_t a[4]);
uint64_t empreinte_independantes(const uint64_t a[4]);
uint64_t generer_texte(int fd, uint64_t *taille, int *erreur);
uint64_t calcul_structure80(uint64_t *a, uint64_t n_mots, uint64_t n_acces);
void remplir_structure80(uint64_t *a);
void remplir_hash(uint8_t *buf);
void stockage_reference_sha(char out[65]);
int references_zip(uint64_t *emp, size_t *taille);
int references_documents(uint64_t *pdf, size_t *pdf_taille, uint64_t *mp3, size_t *mp3_taille);
uint64_t references_pages_ocr(void);
void references_accel(uint64_t out[6]);

int main(void)
{
    setenv("TZ", "UTC0", 1);   /* comme le programme : dates ZIP indépendantes du fuseau */
    tzset();
    printf("#define REF_CHAINE            0x%016llxULL\n", (unsigned long long)calcul_chaine(1000000000ULL, 1));
    uint64_t v[4] = {1, 2, 3, 4};
    calcul_independantes(1000000000ULL, v);
    printf("#define REF_INDEPENDANTES     0x%016llxULL\n", (unsigned long long)empreinte_independantes(v));
    uint64_t w[4] = {1, 2, 3, 4};
    calcul_independantes(1ULL << 22, w);
    printf("#define REF_ENDURANCE_BLOC    0x%016llxULL\n", (unsigned long long)empreinte_independantes(w));
    uint64_t taille;
    int err;
    uint64_t h = generer_texte(-1, &taille, &err);
    printf("#define REF_TEXTE             0x%016llxULL\n", (unsigned long long)h);
    printf("#define REF_TEXTE_TAILLE      %lluULL\n", (unsigned long long)taille);
    uint64_t *a = malloc(80 * MIO);
    remplir_structure80(a);
    printf("#define REF_STRUCTURE80       0x%016llxULL\n",
           (unsigned long long)calcul_structure80(a, 80 * MIO / 8, 1ULL << 26));
    free(a);
    uint8_t *buf = malloc(3814ULL * MIO);
    remplir_hash(buf);
    sha256_t s;
    uint8_t d[32];
    char hex[65];
    sha256_init(&s);
    sha256_maj(&s, buf, 3814ULL * MIO);
    sha256_fin(&s, d);
    sha256_hex(d, hex);
    printf("#define REF_SHA_RAM           \"%s\"\n", hex);
    printf("#define REF_CRC_RAM           \"%08x\"\n", crc32_maj(0, buf, 3814ULL * MIO));
    printf("#define REF_XXH_RAM           \"%016llx\"\n", (unsigned long long)xxh64(buf, 3814ULL * MIO, 0));
    free(buf);
    stockage_reference_sha(hex);
    printf("#define REF_SHA_FICHIER       \"%s\"\n", hex);
    uint64_t emp;
    size_t tz;
    if (references_zip(&emp, &tz) == 0) {
        printf("#define REF_ZIP               0x%016llxULL\n", (unsigned long long)emp);
        printf("#define REF_ZIP_TAILLE        %zuULL\n", tz);
    }
    uint64_t pdf, mp3;
    size_t tp, tm;
    if (references_documents(&pdf, &tp, &mp3, &tm) == 0) {
        printf("#define REF_PDF               0x%016llxULL\n", (unsigned long long)pdf);
        printf("#define REF_PDF_TAILLE        %zuULL\n", tp);
        printf("#define REF_MP3               0x%016llxULL\n", (unsigned long long)mp3);
        printf("#define REF_MP3_TAILLE        %zuULL\n", tm);
    }
    printf("#define REF_PAGES_OCR         0x%016llxULL\n", (unsigned long long)references_pages_ocr());
    uint64_t acc[6];
    references_accel(acc);
    printf("#define REF_ACC_AES           0x%016llxULL\n", (unsigned long long)acc[0]);
    printf("#define REF_ACC_SHA           0x%016llxULL\n", (unsigned long long)acc[1]);
    printf("#define REF_ACC_CRC           0x%016llxULL\n", (unsigned long long)acc[2]);
    printf("#define REF_ACC_VEC           0x%016llxULL\n", (unsigned long long)acc[3]);
    printf("#define REF_ACC_I8            0x%016llxULL\n", (unsigned long long)acc[5]);
    FILE *mf = fopen("data/fra.traineddata", "rb");
    if (mf) {
        sha256_t ms;
        uint8_t md[32], b[65536];
        size_t r;
        sha256_init(&ms);
        while ((r = fread(b, 1, sizeof b, mf)) > 0) sha256_maj(&ms, b, r);
        fclose(mf);
        sha256_fin(&ms, md);
        sha256_hex(md, hex);
        printf("#define REF_MODELE_FRA        \"%s\"\n", hex);
    }
    return 0;
}
