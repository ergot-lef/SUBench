/* SUBench — export PDF et encodage MP3 (section 4.4 du cahier des charges).
 * Licence MIT ; Shine est sous LGPL 2, stb dans le domaine public. */
#include "subench.h"
#include "references.h"
#include "../third_party/miniz/miniz.h"
#include "../third_party/shine/layer3.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "../third_party/stb/stb_image_write.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

void texte_genere(rng_t *r, uint8_t *buf, size_t n);

/* ================================================================ tampon extensible */
typedef struct { uint8_t *d; size_t n, cap; } tampon_t;

static void t_ajout(tampon_t *t, const void *src, size_t n)
{
    if (t->n + n > t->cap) {
        size_t c = t->cap ? t->cap : 1 << 20;
        while (c < t->n + n) c *= 2;
        t->d = realloc(t->d, c);
        t->cap = c;
    }
    memcpy(t->d + t->n, src, n);
    t->n += n;
}

static void t_printf(tampon_t *t, const char *fmt, ...)
{
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    int k = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    t_ajout(t, b, (size_t)k);
}

static void jpeg_ecrire(void *ctx, void *data, int n) { t_ajout(ctx, data, (size_t)n); }

/* ================================================================ export PDF */
#define PDF_PAGES  50
#define IMG_L      1240
#define IMG_H      877
#define JPEG_Q     85
#define TEXTE_CAR  3000
#define LIGNE_CAR  95

typedef struct {
    uint8_t *img[PDF_PAGES];
    char *texte[PDF_PAGES];
} pdf_t;

void image_photo(rng_t *r, uint8_t *px, int l, int h)
{
    int cx = (int)rng_borne(r, (uint64_t)l), cy = (int)rng_borne(r, (uint64_t)h);
    int rayon = 100 + (int)rng_borne(r, 300);
    uint8_t teinte = (uint8_t)rng_borne(r, 256);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < l; x++) {
            int dx = x - cx, dy = y - cy;
            int dedans = dx * dx + dy * dy < rayon * rayon;
            int bruit = (int)(rng_u64(r) & 15);
            int ciel = 120 + y * 100 / h;
            *px++ = (uint8_t)(dedans ? teinte : (ciel / 2 + bruit));
            *px++ = (uint8_t)(dedans ? 255 - teinte : (ciel * 3 / 4 + bruit));
            *px++ = (uint8_t)(dedans ? 128 : (ciel + bruit > 255 ? 255 : ciel + bruit));
        }
}

static int setup_pdf(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    (void)t; (void)c;
    if (exiger_memoire(d, 192.0 * MIO) != 0) return -1;      /* 50 photos + PDF */
    pdf_t *s = calloc(1, sizeof *s);
    rng_t r;
    rng_init(&r, SUBENCH_GRAINE ^ 0x9DF);
    for (int i = 0; i < PDF_PAGES; i++) {
        s->img[i] = malloc((size_t)IMG_L * IMG_H * 3);
        s->texte[i] = malloc(TEXTE_CAR + 1);
        if (!s->img[i] || !s->texte[i]) {
            passe_echec(d, STATUT_ECHEC, "echec : memoire insuffisante");
            return -1;
        }
        image_photo(&r, s->img[i], IMG_L, IMG_H);
        texte_genere(&r, (uint8_t *)s->texte[i], TEXTE_CAR);
        s->texte[i][TEXTE_CAR] = 0;
        for (int k = 0; k < TEXTE_CAR; k++)
            if (s->texte[i][k] == '\n') s->texte[i][k] = ' ';
    }
    *etat = s;
    return 0;
}

/* Produit le PDF en mémoire. Retourne le temps passé à le produire. */
double produire_pdf(pdf_t *s, tampon_t *out)
{
    size_t *offsets = calloc(4 + 3 * PDF_PAGES, sizeof(size_t));
    int nb_obj = 3 + 3 * PDF_PAGES;
    tampon_t jpg = {0}, contenu = {0};
    double t0 = maintenant();
    t_ajout(out, "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n", 15);
    offsets[1] = out->n;
    t_printf(out, "1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n");
    offsets[2] = out->n;
    t_printf(out, "2 0 obj\n<< /Type /Pages /Count %d /Kids [", PDF_PAGES);
    for (int i = 0; i < PDF_PAGES; i++) t_printf(out, "%s%d 0 R", i ? " " : "", 4 + 3 * i);
    t_printf(out, "] >>\nendobj\n");
    offsets[3] = out->n;
    t_printf(out, "3 0 obj\n<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>\nendobj\n");
    for (int i = 0; i < PDF_PAGES; i++) {
        int op = 4 + 3 * i, oc = op + 1, oi = op + 2;
        /* image : encodage JPEG */
        jpg.n = 0;
        stbi_write_jpg_to_func(jpeg_ecrire, &jpg, IMG_L, IMG_H, 3, s->img[i], JPEG_Q);
        /* texte : lignes de 95 caractères au plus, coupées aux espaces */
        contenu.n = 0;
        t_printf(&contenu, "q 495 0 0 350 50 440 cm /Im0 Do Q\nBT /F1 16 Tf 50 805 Td (SUBench - page %d) Tj ET\n"
                           "BT /F1 10 Tf 12 TL 50 420 Td\n", i + 1);
        const char *p = s->texte[i];
        while (*p) {
            int l = (int)strlen(p);
            int k = l < LIGNE_CAR ? l : LIGNE_CAR;
            if (k < l)
                while (k > 0 && p[k] != ' ') k--;
            if (k == 0) k = l < LIGNE_CAR ? l : LIGNE_CAR;
            t_ajout(&contenu, "(", 1);
            t_ajout(&contenu, p, (size_t)k);
            t_ajout(&contenu, ") Tj T*\n", 8);
            p += k;
            while (*p == ' ') p++;
        }
        t_printf(&contenu, "ET\n");
        mz_ulong taille_z = mz_compressBound((mz_ulong)contenu.n);
        uint8_t *z = malloc(taille_z);
        mz_compress2(z, &taille_z, contenu.d, (mz_ulong)contenu.n, 6);

        offsets[op] = out->n;
        t_printf(out, "%d 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Contents %d 0 R "
                      "/Resources << /Font << /F1 3 0 R >> /XObject << /Im0 %d 0 R >> >> >>\nendobj\n",
                 op, oc, oi);
        offsets[oc] = out->n;
        t_printf(out, "%d 0 obj\n<< /Length %lu /Filter /FlateDecode >>\nstream\n", oc, (unsigned long)taille_z);
        t_ajout(out, z, taille_z);
        t_printf(out, "\nendstream\nendobj\n");
        free(z);
        offsets[oi] = out->n;
        t_printf(out, "%d 0 obj\n<< /Type /XObject /Subtype /Image /Width %d /Height %d /ColorSpace /DeviceRGB "
                      "/BitsPerComponent 8 /Filter /DCTDecode /Length %zu >>\nstream\n",
                 oi, IMG_L, IMG_H, jpg.n);
        t_ajout(out, jpg.d, jpg.n);
        t_printf(out, "\nendstream\nendobj\n");
    }
    size_t xref = out->n;
    t_printf(out, "xref\n0 %d\n0000000000 65535 f \n", nb_obj + 1);
    for (int i = 1; i <= nb_obj; i++) t_printf(out, "%010zu 00000 n \n", offsets[i]);
    t_printf(out, "trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%zu\n%%%%EOF\n", nb_obj + 1, xref);
    double dt = maintenant() - t0;
    free(jpg.d);
    free(contenu.d);
    free(offsets);
    return dt;
}

typedef struct { pdf_t *s; double dt; size_t taille; uint64_t emp; } arg_pdf_t;

static void corps_pdf(int idx, void *arg)
{
    (void)idx;
    arg_pdf_t *a = arg;
    tampon_t out = {0};
    a->dt = produire_pdf(a->s, &out);
    a->taille = out.n;
    a->emp = xxh64(out.d, out.n, 0);
    free(out.d);
}

static void run_pdf(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    arg_pdf_t a = {.s = etat};
    lancer_threads(1, cpus_test(t, c), corps_pdf, &a, p);
    metrique(p, "temps", "Temps d'export", "s", 0, a.dt);
    metrique(p, "pages_par_s", "Pages par seconde", "pages/s", 1, PDF_PAGES / a.dt);
    metrique(p, "taille", "Taille du PDF", "octets", 0, (double)a.taille);
    p->valide = (a.emp == REF_PDF && a.taille == REF_PDF_TAILLE);
    snprintf(p->validation, sizeof p->validation, "%s : empreinte %016llx (attendue %016llx), %zu octets, %d pages",
             p->valide ? "conforme" : "NON CONFORME", (unsigned long long)a.emp, (unsigned long long)REF_PDF,
             a.taille, PDF_PAGES);
    passe_info(p, "implementation", "generateur PDF de SUBench, JPEG stb_image_write qualite %d, Flate miniz niveau 6",
               JPEG_Q);
}

static void teardown_pdf(const test_def *t, contexte_t *c, void *etat)
{
    (void)t; (void)c;
    pdf_t *s = etat;
    if (!s) return;
    for (int i = 0; i < PDF_PAGES; i++) {
        free(s->img[i]);
        free(s->texte[i]);
    }
    free(s);
}

/* ================================================================ encodage MP3 */
#define AUDIO_HZ   44100
#define AUDIO_S    600
#define AUDIO_TRAMES ((size_t)AUDIO_HZ * AUDIO_S)

/* Signal musical généré en entiers : accords d'oscillateurs (dent de scie, carré,
 * triangle) qui changent toutes les demi-secondes, plus un léger bruit. */
void audio_generer(int16_t *s)
{
    rng_t r;
    rng_init(&r, SUBENCH_GRAINE ^ 0xA0D10);
    static const uint32_t notes[12] = {262, 277, 294, 311, 330, 349, 370, 392, 415, 440, 466, 494};
    uint32_t phase[3] = {0, 0, 0}, pas[3] = {0, 0, 0};
    for (size_t i = 0; i < AUDIO_TRAMES; i++) {
        if (i % (AUDIO_HZ / 2) == 0)
            for (int k = 0; k < 3; k++)
                pas[k] = (uint32_t)(((uint64_t)notes[rng_borne(&r, 12)] << (k + 1)) * 97391ULL); /* ≈ 2^32/44100 */
        int32_t g = 0, d = 0;
        for (int k = 0; k < 3; k++) phase[k] += pas[k];
        int32_t scie = (int32_t)(phase[0] >> 20) - 2048;                         /* ±2048 */
        int32_t carre = (phase[1] & 0x80000000u) ? 1500 : -1500;
        int32_t tri = (int32_t)((phase[2] >> 19) & 0xFFF);
        tri = (tri < 2048 ? tri : 4095 - tri) * 2 - 2048;
        int32_t bruit = (int32_t)(rng_u64(&r) & 511) - 256;
        g = scie * 3 + carre * 2 + tri + bruit;
        d = scie * 2 + carre + tri * 3 - bruit;
        s[2 * i] = (int16_t)(g > 32767 ? 32767 : g < -32768 ? -32768 : g);
        s[2 * i + 1] = (int16_t)(d > 32767 ? 32767 : d < -32768 ? -32768 : d);
    }
}

typedef struct { int16_t *pcm; } audio_t;

static int setup_audio(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    (void)t; (void)c;
    if (exiger_memoire(d, 120.0 * MIO) != 0) return -1;      /* signal de 10 min + MP3 */
    audio_t *a = calloc(1, sizeof *a);
    a->pcm = malloc(AUDIO_TRAMES * 2 * sizeof(int16_t));
    if (!a->pcm) {
        passe_echec(d, STATUT_ECHEC, "echec : memoire insuffisante (101 Mio)");
        free(a);
        return -1;
    }
    audio_generer(a->pcm);
    *etat = a;
    return 0;
}

/* Encode le PCM en MP3 128 kbit/s stéréo ; retourne l'empreinte et la taille. */
double encoder_mp3(const int16_t *pcm, uint64_t *emp, size_t *taille)
{
    shine_config_t cfg;
    memset(&cfg, 0, sizeof cfg);
    shine_set_config_mpeg_defaults(&cfg.mpeg);
    cfg.wave.channels = 2;
    cfg.wave.samplerate = AUDIO_HZ;
    cfg.mpeg.mode = SHINE_STEREO;
    cfg.mpeg.bitrate = 128;
    xxh64_t h;
    xxh64_init(&h, 0);
    *taille = 0;
    double t0 = maintenant();
    shine_t s = shine_initialise(&cfg);
    if (!s) return -1;
    int par = shine_samples_per_pass(s);
    int16_t *dernier = calloc((size_t)par * 2, sizeof(int16_t));
    for (size_t i = 0; i < AUDIO_TRAMES; i += (size_t)par) {
        const int16_t *src = pcm + 2 * i;
        if (i + (size_t)par > AUDIO_TRAMES) {          /* dernière trame complétée par du silence */
            memcpy(dernier, src, (AUDIO_TRAMES - i) * 2 * sizeof(int16_t));
            src = dernier;
        }
        int n;
        unsigned char *o = shine_encode_buffer_interleaved(s, (int16_t *)src, &n);
        xxh64_maj(&h, o, (size_t)n);
        *taille += (size_t)n;
    }
    int n;
    unsigned char *o = shine_flush(s, &n);
    xxh64_maj(&h, o, (size_t)n);
    *taille += (size_t)n;
    shine_close(s);
    double dt = maintenant() - t0;
    free(dernier);
    *emp = xxh64_fin(&h);
    return dt;
}

typedef struct { audio_t *a; double dt; uint64_t emp; size_t taille; } arg_audio_t;

static void corps_audio(int idx, void *arg)
{
    (void)idx;
    arg_audio_t *x = arg;
    x->dt = encoder_mp3(x->a->pcm, &x->emp, &x->taille);
}

static void run_audio(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    arg_audio_t x = {.a = etat};
    lancer_threads(1, cpus_test(t, c), corps_audio, &x, p);
    if (x.dt < 0) {
        passe_echec(p, STATUT_ECHEC, "echec : initialisation de l'encodeur impossible");
        return;
    }
    metrique(p, "temps", "Temps d'encodage", "s", 0, x.dt);
    metrique(p, "vitesse", "Vitesse (duree audio / temps d'encodage)", "x temps reel", 1, AUDIO_S / x.dt);
    metrique(p, "taille", "Taille du MP3", "octets", 0, (double)x.taille);
    p->valide = (x.emp == REF_MP3 && x.taille == REF_MP3_TAILLE);
    snprintf(p->validation, sizeof p->validation, "%s : empreinte %016llx (attendue %016llx), %zu octets",
             p->valide ? "conforme" : "NON CONFORME", (unsigned long long)x.emp, (unsigned long long)REF_MP3,
             x.taille);
    passe_info(p, "implementation", "Shine (MP3 en virgule fixe), 128 kbit/s stereo, 44,1 kHz");
}

static void teardown_audio(const test_def *t, contexte_t *c, void *etat)
{
    (void)t; (void)c;
    audio_t *a = etat;
    if (!a) return;
    free(a->pcm);
    free(a);
}

/* ================================================================ catalogue */
#define CH_PDF "50 pages A4 generees par le propre generateur de SUBench (PDF 1.4) : sur chaque page une photo " \
               "1240 x 877 generee par graine, encodee en JPEG qualite 85 (stb_image_write), et environ 3 000 " \
               "caracteres de texte compresses en Flate (miniz, niveau 6). Police standard Helvetica (non " \
               "embarquee), aucune date ni identifiant variable. PDF produit en memoire."
#define CH_MP3 "10 minutes exactement de signal musical stereo 44,1 kHz 16 bits genere en entiers (accords " \
               "d'oscillateurs changeant toutes les demi-secondes + bruit), encode en MP3 128 kbit/s stereo avec " \
               "Shine. Encodeur choisi parce qu'il est portable et reproductible au bit pres, meme sans unite de " \
               "calcul a virgule : ce n'est pas le meilleur encodeur MP3 disponible."

const test_def TESTS_DOCUMENTS[] = {
    {"pdf", "Export PDF de 50 pages", "Quotidien", "Chrono", CH_PDF, "Secondes ; pages par seconde ; taille",
     "Exacte : empreinte xxHash64 et taille du PDF", "Encodage JPEG (calcul a virgule), compression, un coeur",
     PROFIL_STANDARD, 3, 1, 0, setup_pdf, run_pdf, teardown_pdf},
    {"audio.mp3", "Encodage audio en MP3", "Quotidien", "Chrono", CH_MP3,
     "Secondes ; vitesse en multiple du temps reel", "Exacte : empreinte xxHash64 et taille du MP3",
     "Calcul entier et multiplications en virgule fixe, un coeur", PROFIL_STANDARD, 3, 1, 0, setup_audio, run_audio,
     teardown_audio},
    {0}};

/* Pour tools/references.c */
int references_documents(uint64_t *pdf, size_t *pdf_taille, uint64_t *mp3, size_t *mp3_taille);
int references_documents(uint64_t *pdf, size_t *pdf_taille, uint64_t *mp3, size_t *mp3_taille)
{
    void *e = NULL;
    passe_t d;
    memset(&d, 0, sizeof d);
    if (setup_pdf(NULL, NULL, &e, &d) != 0) return -1;
    tampon_t out = {0};
    produire_pdf(e, &out);
    *pdf = xxh64(out.d, out.n, 0);
    *pdf_taille = out.n;
    free(out.d);
    teardown_pdf(NULL, NULL, e);
    if (setup_audio(NULL, NULL, &e, &d) != 0) return -1;
    encoder_mp3(((audio_t *)e)->pcm, mp3, mp3_taille);
    teardown_audio(NULL, NULL, e);
    return 0;
}
