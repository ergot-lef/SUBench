/* SUBench — encodage vidéo, logiciel et matériel (section 4.5 du cahier des charges).
 * Bibliothèques FFmpeg (libavcodec) : x264, x265, SVT-AV1 en logiciel, VA-API en matériel.
 * Module optionnel : sans FFmpeg à la compilation, les tests sont « non disponible ».
 * Licence MIT. */
#include "subench.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define VID_L      1920
#define VID_H      1080
#define VID_IMAGES 150             /* 5 s à 30 images/s */
#define VID_IPS    30
#define VID_DEBIT  8000000         /* 8 Mbit/s visés */
#define VID_GOP    60

#ifdef AVEC_FFMPEG

#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/log.h>
#include <libavutil/opt.h>
#include <libavutil/version.h>

/* ---------------------------------------------------------------- clip généré */
static uint8_t *clip = NULL;          /* VID_IMAGES images YUV 4:2:0 planaires */
#define TAILLE_Y   ((size_t)VID_L * VID_H)
#define TAILLE_IMG (TAILLE_Y * 3 / 2)

void video_liberer(void)
{
    free(clip);
    clip = NULL;
}

/* Dégradés mobiles, rectangles qui se déplacent, texte de bruit fin : de quoi donner du
 * travail à l'estimation de mouvement. Uniquement du calcul entier. */
static int clip_generer(void)
{
    if (clip) return 0;
    clip = malloc(TAILLE_IMG * VID_IMAGES);
    if (!clip) return -1;
    rng_t r;
    rng_init(&r, SUBENCH_GRAINE ^ 0x51DE0);
    for (int n = 0; n < VID_IMAGES; n++) {
        uint8_t *y = clip + TAILLE_IMG * (size_t)n, *u = y + TAILLE_Y, *v = u + TAILLE_Y / 4;
        for (int j = 0; j < VID_H; j++)
            for (int i = 0; i < VID_L; i++) {
                int val = ((i + 4 * n) * 3 / 8 + (j + 2 * n) / 4) & 255;
                int bx = (i - 12 * n) & 511, by = (j - 5 * n) & 255;
                if (bx < 160 && by < 120) val = 235;
                if (((i * 7 + j * 13 + n * 3) & 63) < 3) val = 16;
                val += (int)(rng_u64(&r) & 7) - 3;
                y[(size_t)j * VID_L + i] = (uint8_t)(val < 0 ? 0 : val > 255 ? 255 : val);
            }
        for (int j = 0; j < VID_H / 2; j++)
            for (int i = 0; i < VID_L / 2; i++) {
                u[(size_t)j * (VID_L / 2) + i] = (uint8_t)(128 + ((i + n) % 64) - 32);
                v[(size_t)j * (VID_L / 2) + i] = (uint8_t)(128 + ((j + 2 * n) % 48) - 24);
            }
    }
    return 0;
}

/* ---------------------------------------------------------------- encodeurs */
typedef struct {
    const char *encodeur;     /* nom FFmpeg */
    const char *codec;        /* libellé */
    int materiel;
    const char *preset;       /* logiciel : préréglage fixé */
} vid_cfg_t;

/* materiel : 0 logiciel, 1 VA-API (Linux), 2 MediaCodec (Android : même test, autre interface) */
static const vid_cfg_t CFG[] = {
#ifdef __ANDROID__
    {"libx264", "H.264", 0, "medium"},  {"h264_mediacodec", "H.264", 2, NULL},
    {"libx265", "H.265", 0, "medium"},  {"hevc_mediacodec", "H.265", 2, NULL},
    {"libsvtav1", "AV1", 0, "8"},       {"av1_mediacodec", "AV1", 2, NULL}
#else
    {"libx264", "H.264", 0, "medium"},  {"h264_vaapi", "H.264", 1, NULL},
    {"libx265", "H.265", 0, "medium"},  {"hevc_vaapi", "H.265", 1, NULL},
    {"libsvtav1", "AV1", 0, "8"},       {"av1_vaapi", "AV1", 1, NULL}
#endif
};

typedef struct { uint8_t *d; size_t n, cap; size_t *bornes; int nb, capb; } flux_t;

static void flux_ajout(flux_t *f, const uint8_t *d, size_t n)
{
    if (f->n + n > f->cap) {
        f->cap = (f->n + n) * 2;
        f->d = realloc(f->d, f->cap);
    }
    memcpy(f->d + f->n, d, n);
    f->n += n;
    if (f->nb + 1 >= f->capb) {
        int premier = f->capb == 0;
        f->capb = f->capb ? f->capb * 2 : 512;
        f->bornes = realloc(f->bornes, sizeof(size_t) * (size_t)f->capb);
        if (premier) f->bornes[0] = 0;
    }
    f->bornes[++f->nb] = f->n;           /* paquet k = [bornes[k], bornes[k+1]) */
}

static double psnr_image(const uint8_t *a, const uint8_t *b, int pas_b)
{
    double se = 0;
    for (int j = 0; j < VID_H; j++)
        for (int i = 0; i < VID_L; i++) {
            int d = (int)a[(size_t)j * VID_L + i] - (int)b[(size_t)j * pas_b + i];
            se += d * d;
        }
    double mse = se / (double)TAILLE_Y;
    return mse <= 1e-10 ? 100.0 : 10.0 * log10(255.0 * 255.0 / mse);
}

static void erreur_av(char *out, size_t n, int e)
{
    char b[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(e, b, sizeof b);
    snprintf(out, n, "%s", b);
}

static int recevoir(AVCodecContext *c, AVPacket *pk, flux_t *f)
{
    for (;;) {
        int e = avcodec_receive_packet(c, pk);
        if (e == AVERROR(EAGAIN) || e == AVERROR_EOF) return 0;
        if (e < 0) return e;
        flux_ajout(f, pk->data, (size_t)pk->size);
        av_packet_unref(pk);
    }
}

static int setup_video(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    if (exiger_memoire(d, 1024.0 * MIO) != 0) return -1;      /* clip de 150 images 1080p + encodeur */
    (void)c; (void)etat;
    av_log_set_level(AV_LOG_ERROR);
    const vid_cfg_t *cfg = &CFG[t->arg];
    if (!avcodec_find_encoder_by_name(cfg->encodeur)) {
        passe_echec(d, STATUT_NON_DISPONIBLE, "non disponible : encodeur %s absent de FFmpeg", cfg->encodeur);
        return -1;
    }
    if (clip_generer() != 0) {
        passe_echec(d, STATUT_ECHEC, "echec : memoire insuffisante (clip de 445 Mio)");
        return -1;
    }
    return 0;
}

static void run_video(const test_def *t, contexte_t *ctx, void *etat, passe_t *p)
{
    (void)ctx; (void)etat;
    const vid_cfg_t *cfg = &CFG[t->arg];
    const AVCodec *enc = avcodec_find_encoder_by_name(cfg->encodeur);
    AVCodecContext *c = avcodec_alloc_context3(enc);
    AVBufferRef *hwdev = NULL;
    char err[128];
    c->width = VID_L;
    c->height = VID_H;
    c->time_base = (AVRational){1, VID_IPS};
    c->framerate = (AVRational){VID_IPS, 1};
    c->bit_rate = VID_DEBIT;
    c->gop_size = VID_GOP;
    c->max_b_frames = 0;
    if (cfg->materiel == 2) {
        c->pix_fmt = AV_PIX_FMT_NV12;      /* MediaCodec reçoit des images en mémoire, comme le logiciel */
    } else if (cfg->materiel) {
        int e = av_hwdevice_ctx_create(&hwdev, AV_HWDEVICE_TYPE_VAAPI, NULL, NULL, 0);
        if (e < 0) {
            erreur_av(err, sizeof err, e);
            passe_echec(p, STATUT_NON_DISPONIBLE, "non disponible : pas d'acces VA-API au materiel (%s)", err);
            avcodec_free_context(&c);
            return;
        }
        AVBufferRef *fr = av_hwframe_ctx_alloc(hwdev);
        AVHWFramesContext *fc = (AVHWFramesContext *)fr->data;
        fc->format = AV_PIX_FMT_VAAPI;
        fc->sw_format = AV_PIX_FMT_NV12;
        fc->width = VID_L;
        fc->height = VID_H;
        fc->initial_pool_size = 20;
        if ((e = av_hwframe_ctx_init(fr)) < 0) {
            erreur_av(err, sizeof err, e);
            passe_echec(p, STATUT_NON_DISPONIBLE, "non disponible : surfaces VA-API impossibles (%s)", err);
            av_buffer_unref(&fr);
            av_buffer_unref(&hwdev);
            avcodec_free_context(&c);
            return;
        }
        c->pix_fmt = AV_PIX_FMT_VAAPI;
        c->hw_frames_ctx = fr;
    } else {
        c->pix_fmt = AV_PIX_FMT_YUV420P;
        c->thread_count = 0;
        av_opt_set(c->priv_data, "preset", cfg->preset, 0);
        if (!strcmp(cfg->encodeur, "libx265")) av_opt_set(c->priv_data, "x265-params", "log-level=error", 0);
        /* SVT-AV1 : prédiction « faible latence » (pas de références vers l'avant), comme les autres */
        if (!strcmp(cfg->encodeur, "libsvtav1")) av_opt_set(c->priv_data, "svtav1-params", "pred-struct=1", 0);
    }
    int e = avcodec_open2(c, enc, NULL);
    const char *structure = NULL;
    if (e < 0 && !strcmp(cfg->encodeur, "libsvtav1")) {
        /* certaines versions de SVT-AV1 refusent la faible latence avec un débit variable :
         * on garde alors la structure par défaut de l'encodeur, et on le dit */
        AVCodecContext *c2 = avcodec_alloc_context3(enc);
        c2->width = VID_L; c2->height = VID_H; c2->time_base = c->time_base; c2->framerate = c->framerate;
        c2->bit_rate = VID_DEBIT; c2->gop_size = VID_GOP; c2->max_b_frames = 0;
        c2->pix_fmt = AV_PIX_FMT_YUV420P; c2->thread_count = 0;
        av_opt_set(c2->priv_data, "preset", cfg->preset, 0);
        avcodec_free_context(&c);
        c = c2;
        e = avcodec_open2(c, enc, NULL);
        structure = "faible latence refusee par cette version de SVT-AV1 : structure de prediction par defaut "
                    "(references avant et arriere)";
    } else if (!strcmp(cfg->encodeur, "libsvtav1")) {
        structure = "faible latence (pas de references vers l'avant)";
    }
    if (e < 0) {
        erreur_av(err, sizeof err, e);
        passe_echec(p, cfg->materiel ? STATUT_NON_DISPONIBLE : STATUT_ECHEC,
                    "%s : %s refuse ces reglages ou ce materiel ne sait pas encoder en %s (%s)",
                    cfg->materiel ? "non disponible" : "echec", cfg->encodeur, cfg->codec, err);
        av_buffer_unref(&hwdev);
        avcodec_free_context(&c);
        return;
    }

    AVFrame *img = av_frame_alloc(), *hw = NULL;
    AVPacket *pk = av_packet_alloc();
    flux_t f = {0};
    img->width = VID_L;
    img->height = VID_H;
    img->format = cfg->materiel ? AV_PIX_FMT_NV12 : AV_PIX_FMT_YUV420P;
    av_frame_get_buffer(img, 64);
    if (cfg->materiel == 1) hw = av_frame_alloc();

    double cumul = 0;
    int erreur = 0;
    for (int n = 0; n < VID_IMAGES && !erreur; n++) {
        /* préparation de l'image hors mesure */
        const uint8_t *src = clip + TAILLE_IMG * (size_t)n;
        av_frame_make_writable(img);
        for (int j = 0; j < VID_H; j++) memcpy(img->data[0] + (size_t)j * img->linesize[0], src + (size_t)j * VID_L, VID_L);
        const uint8_t *u = src + TAILLE_Y, *v = u + TAILLE_Y / 4;
        for (int j = 0; j < VID_H / 2; j++) {
            if (cfg->materiel) {
                uint8_t *uv = img->data[1] + (size_t)j * img->linesize[1];
                for (int i = 0; i < VID_L / 2; i++) {
                    uv[2 * i] = u[(size_t)j * (VID_L / 2) + i];
                    uv[2 * i + 1] = v[(size_t)j * (VID_L / 2) + i];
                }
            } else {
                memcpy(img->data[1] + (size_t)j * img->linesize[1], u + (size_t)j * (VID_L / 2), VID_L / 2);
                memcpy(img->data[2] + (size_t)j * img->linesize[2], v + (size_t)j * (VID_L / 2), VID_L / 2);
            }
        }
        img->pts = n;
        double t0 = maintenant();
        AVFrame *a_envoyer = img;
        if (cfg->materiel == 1) {                  /* envoi vers le GPU : fait partie du travail */
            av_frame_unref(hw);
            if (av_hwframe_get_buffer(c->hw_frames_ctx, hw, 0) < 0 || av_hwframe_transfer_data(hw, img, 0) < 0) {
                erreur = AVERROR(EIO);
                break;
            }
            hw->pts = n;
            a_envoyer = hw;
        }
        e = avcodec_send_frame(c, a_envoyer);
        if (e >= 0) e = recevoir(c, pk, &f);
        cumul += maintenant() - t0;
        if (e < 0) erreur = e;
    }
    double t0 = maintenant();
    if (!erreur) {
        avcodec_send_frame(c, NULL);
        e = recevoir(c, pk, &f);
        if (e < 0) erreur = e;
    }
    cumul += maintenant() - t0;

    /* réglages réellement appliqués */
    passe_info(p, "encodeur", "%s (%s), %s", cfg->encodeur, cfg->materiel == 1 ? "materiel VA-API" : cfg->materiel == 2 ? "materiel MediaCodec (Android)" : "logiciel",
               LIBAVCODEC_IDENT);
    passe_info(p, "reglages", "%dx%d, %d images/s, debit vise %d kbit/s, GOP %d, B-frames %d%s%s", c->width,
               c->height, VID_IPS, (int)(c->bit_rate / 1000), c->gop_size, c->max_b_frames,
               cfg->preset ? ", preset " : "", cfg->preset ? cfg->preset : "");
    if (structure) passe_info(p, "structure", "%s", structure);
    avcodec_free_context(&c);
    av_frame_free(&hw);
    av_buffer_unref(&hwdev);
    if (erreur) {
        erreur_av(err, sizeof err, erreur);
        passe_echec(p, STATUT_ECHEC, "echec pendant l'encodage (%s)", err);
        av_frame_free(&img);
        av_packet_free(&pk);
        free(f.d);
        free(f.bornes);
        return;
    }

    /* décodage hors mesure et PSNR */
    enum AVCodecID id = enc->id;
    const AVCodec *dec = id == AV_CODEC_ID_AV1 ? avcodec_find_decoder_by_name("libdav1d") : NULL;
    if (!dec) dec = avcodec_find_decoder(id);
    AVCodecContext *dc = dec ? avcodec_alloc_context3(dec) : NULL;
    int nb_dec = 0;
    double psnr_somme = 0, psnr_min = 1e9;
    if (dc && avcodec_open2(dc, dec, NULL) >= 0) {
        AVFrame *sortie = av_frame_alloc();
        for (int k = 0; k <= f.nb; k++) {
            if (k < f.nb) {
                pk->data = f.d + f.bornes[k];
                pk->size = (int)(f.bornes[k + 1] - f.bornes[k]);
                avcodec_send_packet(dc, pk);
            } else {
                avcodec_send_packet(dc, NULL);
            }
            while (avcodec_receive_frame(dc, sortie) >= 0) {
                if (nb_dec < VID_IMAGES) {
                    double ps = psnr_image(clip + TAILLE_IMG * (size_t)nb_dec, sortie->data[0], sortie->linesize[0]);
                    psnr_somme += ps;
                    if (ps < psnr_min) psnr_min = ps;
                }
                nb_dec++;
                av_frame_unref(sortie);
            }
        }
        pk->data = NULL;
        pk->size = 0;
        av_frame_free(&sortie);
    }
    avcodec_free_context(&dc);
    double psnr = nb_dec ? psnr_somme / (nb_dec < VID_IMAGES ? nb_dec : VID_IMAGES) : 0;

    metrique(p, "temps", "Temps d'encodage", "s", 0, cumul);
    metrique(p, "images_par_s", "Images par seconde", "images/s", 1, VID_IMAGES / cumul);
    metrique(p, "taille", "Taille du flux", "octets", 0, (double)f.n);
    metrique(p, "debit_reel", "Debit reel", "kbit/s", 0, (double)f.n * 8.0 / (VID_IMAGES / (double)VID_IPS) / 1000.0);
    metrique(p, "psnr_moyen", "PSNR moyen (luminance)", "dB", 1, psnr);
    metrique(p, "psnr_min", "PSNR minimal (luminance)", "dB", 1, nb_dec ? psnr_min : 0);
    metrique(p, "images", "Images decodees", "images", 1, nb_dec);
    /* La validation contrôle que la vidéo produite est correcte (toutes les images, image
     * reconnaissable) ; la qualité elle-même est un résultat mesuré, pas un critère. */
    p->valide = (nb_dec == VID_IMAGES && psnr >= 20.0);
    snprintf(p->validation, sizeof p->validation,
             "%s : %d/%d images decodees, PSNR moyen %.2f dB (controle : 150 images et PSNR >= 20 dB ; la qualite "
             "est un resultat, a comparer entre encodeurs)",
             p->valide ? "conforme" : "NON CONFORME", nb_dec, VID_IMAGES, psnr);
    av_frame_free(&img);
    av_packet_free(&pk);
    free(f.d);
    free(f.bornes);
}

#else /* sans FFmpeg */

void video_liberer(void) {}
static int setup_video(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    (void)t; (void)c; (void)etat;
    passe_echec(d, STATUT_NON_DISPONIBLE, "non disponible : module video non compile (FFmpeg introuvable a la compilation)");
    return -1;
}
static void run_video(const test_def *t, contexte_t *c, void *etat, passe_t *p) { (void)t; (void)c; (void)etat; (void)p; }

#endif

#define CH_VID "Clip genere de 150 images 1920 x 1080 (5 s a 30 images/s, YUV 4:2:0) : degrades et rectangles " \
               "en mouvement, motif fin, grain. Reglages identiques pour tous les encodeurs : debit vise " \
               "8 Mbit/s, GOP 60, pas de B-frames. Logiciel : tous les coeurs, preset fixe. Materiel : VA-API (MediaCodec sous Android), " \
               "envoi des images au GPU compris dans la mesure. Preparation des images et controle de qualite " \
               "(decodage, PSNR) hors mesure."
#define V(id, nom, arg, th, mes, infl)                                                                            \
    {id, nom, "Video", "Chrono", CH_VID, mes,                                                                    \
     "Controle : 150 images decodees et PSNR moyen >= 20 dB ; la qualite (PSNR) est un resultat mesure", \
     infl, PROFIL_COMPLET, 3, th, arg, setup_video, run_video, NULL}

#ifdef __ANDROID__
#define API_MAT "MediaCodec"
#else
#define API_MAT "VA-API"
#endif

const test_def TESTS_VIDEO[] = {
    V("video.h264.logiciel", "Encodage H.264 logiciel (x264)", 0, 0, "Temps, images/s, taille, PSNR",
      "Nombre de coeurs, instructions vectorielles, version de x264"),
    V("video.h264.materiel", "Encodage H.264 materiel (" API_MAT ")", 1, 1, "Temps, images/s, taille, PSNR",
      "Encodeur materiel du GPU (QuickSync, VCN/VCE...), pilote VA-API"),
    V("video.h265.logiciel", "Encodage H.265 logiciel (x265)", 2, 0, "Temps, images/s, taille, PSNR",
      "Nombre de coeurs, instructions vectorielles, version de x265"),
    V("video.h265.materiel", "Encodage H.265 materiel (" API_MAT ")", 3, 1, "Temps, images/s, taille, PSNR",
      "Encodeur materiel du GPU (absent des puces anciennes), pilote VA-API"),
    V("video.av1.logiciel", "Encodage AV1 logiciel (SVT-AV1)", 4, 0, "Temps, images/s, taille, PSNR",
      "Nombre de coeurs, instructions vectorielles, version de SVT-AV1"),
    V("video.av1.materiel", "Encodage AV1 materiel (" API_MAT ")", 5, 1, "Temps, images/s, taille, PSNR",
      "Encodeur materiel AV1 (puces recentes uniquement), pilote VA-API"),
    {0}};
