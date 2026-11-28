/* SUBench — module OCR (section 4.4 du cahier des charges), aligné sur l'outil
 * Numeriser : pages A4 à 600 DPI, redressement, reconnaissance du texte en français.
 * Les pages sont générées par SUBench (police DejaVu Serif embarquée, graine fixe) :
 * identiques sur toutes les machines, texte de référence connu. Licence MIT. */
#include "subench.h"
#include "references.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>

#define OCR_PAGES 6
#define PAGE_L    4961                 /* A4 à 600 DPI */
#define PAGE_H    7016
#define PAPIER    238
#define ENCRE     28

#ifdef AVEC_TESSERACT

static const char *TYPES[OCR_PAGES] = {"texte", "texte", "mixte", "mixte", "photo", "photo"};
/* Inclinaisons appliquées (degrés, effet scanner) : 0,6 ; -0,8 ; 0,4 ; -0,5 ; 0,7 ; -0,3 */
/* cos et sin de ces angles, arrondis au plus près : pas de dépendance à la bibliothèque mathématique */
static const double COS_A[OCR_PAGES] = {0.9999451693655121, 0.9999025240093042, 0.9999756307053947, 0.9999619230641713, 0.999925369660452, 0.9999862922474267};
static const double SIN_A[OCR_PAGES] = {0.010471784116245792, -0.013962180339145272, 0.0069812602979615525, -0.008726535498373935, 0.012217000835247169, -0.00523596383141958};


#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../third_party/stb/stb_truetype.h"
#include "police_ttf.h"
#include <allheaders.h>
#include <tesseract/capi.h>

void image_photo(rng_t *r, uint8_t *px, int l, int h);

/* ---------------------------------------------------------------- vocabulaire accentué */
static const char *MOTS[] = {
    "le", "la", "les", "un", "une", "des", "et", "ou", "mais", "donc", "car", "que", "qui", "dans", "sur", "avec",
    "pour", "par", "sans", "sous", "entre", "vers", "chez", "été", "à", "où", "déjà", "très", "après", "même",
    "maison", "atelier", "machine", "moteur", "bois", "fenêtre", "porte", "escalier", "toupie", "scie", "rabot",
    "mesure", "temps", "seconde", "minute", "heure", "journée", "matinée", "soirée", "travail", "dépôt", "route",
    "rivière", "pierre", "mur", "chaux", "sable", "tuile", "ardoise", "processeur", "mémoire", "disque",
    "fichier", "dossier", "programme", "calcul", "résultat", "valeur", "nombre", "chaîne", "débit", "cœur",
    "fréquence", "température", "énergie", "puissance", "batterie", "écran", "clavier", "imprimante", "page",
    "document", "lettre", "facture", "courrier", "livre", "histoire", "souvenir", "famille", "grand-père",
    "voiture", "camion", "garage", "pièce", "outil", "rapide", "lent", "grand", "petit", "vieux", "neuf",
    "solide", "fragile", "propre", "simple", "clair", "précis", "réglé", "vérifié", "mesurer", "comparer",
    "calculer", "écrire", "lire", "copier", "vérifier", "réparer", "régler", "nettoyer", "changer", "garder",
    "trouver", "chercher", "pouvoir", "faire", "prendre", "mettre", "numéro", "adresse", "échéance", "montant",
    "règlement", "élève", "forêt", "théâtre", "café", "hôpital", "août", "décembre", "février", "Saint-Pierre",
    "Calvados", "Caen", "Normandie", "garçon", "leçon", "reçu", "façade", NULL};

/* ---------------------------------------------------------------- rendu du texte */
typedef struct { int w, h, xoff, yoff, avance; unsigned char *bm; } glyphe_t;

typedef struct {
    stbtt_fontinfo f;
    float echelle;
    int ascent, ligne;
    glyphe_t g[0x180];               /* ASCII + Latin-1 + Latin étendu A (œ) */
} police_t;

static int utf8_suivant(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    int c;
    if (p[0] < 0x80) { c = p[0]; *s += 1; }
    else if ((p[0] & 0xE0) == 0xC0) { c = ((p[0] & 0x1F) << 6) | (p[1] & 0x3F); *s += 2; }
    else { c = ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); *s += 3; }
    return c;
}

static glyphe_t *glyphe(police_t *p, int cp)
{
    if (cp < 0 || cp >= 0x180) cp = '?';
    glyphe_t *g = &p->g[cp];
    if (!g->bm && cp != ' ') {
        g->bm = stbtt_GetCodepointBitmap(&p->f, 0, p->echelle, cp, &g->w, &g->h, &g->xoff, &g->yoff);
        int av, lsb;
        stbtt_GetCodepointHMetrics(&p->f, cp, &av, &lsb);
        g->avance = (int)lroundf(av * p->echelle);
    } else if (cp == ' ' && !g->avance) {
        int av, lsb;
        stbtt_GetCodepointHMetrics(&p->f, cp, &av, &lsb);
        g->avance = (int)lroundf(av * p->echelle);
    }
    return g;
}

static int largeur_mot(police_t *p, const char *m)
{
    int l = 0;
    while (*m) l += glyphe(p, utf8_suivant(&m))->avance;
    return l;
}

static void dessiner_mot(police_t *p, uint8_t *page, int x, int base, const char *m)
{
    while (*m) {
        glyphe_t *g = glyphe(p, utf8_suivant(&m));
        for (int yy = 0; yy < g->h; yy++) {
            int py = base + g->yoff + yy;
            if (py < 0 || py >= PAGE_H) continue;
            for (int xx = 0; xx < g->w; xx++) {
                int px = x + g->xoff + xx;
                if (px < 0 || px >= PAGE_L) continue;
                int a = g->bm[yy * g->w + xx];
                uint8_t *d = &page[(size_t)py * PAGE_L + px];
                int v = (*d * (255 - a) + ENCRE * a) / 255;
                if (v < *d) *d = (uint8_t)v;
            }
        }
        x += g->avance;
    }
}

/* Écrit un bloc de texte justifié à gauche ; ajoute le texte exact à « verite ». */
static int bloc_texte(police_t *p, rng_t *r, uint8_t *page, int x0, int y0, int largeur, int lignes, char *verite,
                      size_t *pos, size_t max)
{
    int nb = 0;
    while (MOTS[nb]) nb++;
    int y = y0 + p->ascent;
    int espace = glyphe(p, ' ')->avance;
    for (int l = 0; l < lignes && y < PAGE_H - 300; l++) {
        int x = x0;
        int premier = 1;
        for (;;) {
            const char *m = MOTS[rng_borne(r, (uint64_t)nb)];
            int lm = largeur_mot(p, m);
            if (x + lm > x0 + largeur) break;
            if (!premier && *pos + 1 < max) verite[(*pos)++] = ' ';
            dessiner_mot(p, page, x, y, m);
            size_t k = strlen(m);
            if (*pos + k < max) {
                memcpy(verite + *pos, m, k);
                *pos += k;
            }
            x += lm + espace;
            premier = 0;
        }
        if (*pos + 1 < max) verite[(*pos)++] = '\n';
        y += p->ligne;
    }
    verite[*pos] = 0;
    return y;
}

/* Rotation bilinéaire autour du centre (effet d'une feuille posée de travers). */
static void tourner(const uint8_t *src, uint8_t *dst, int n)
{
    double ca = COS_A[n], sa = SIN_A[n];
    double cx = PAGE_L / 2.0, cy = PAGE_H / 2.0;
    for (int y = 0; y < PAGE_H; y++)
        for (int x = 0; x < PAGE_L; x++) {
            double dx = x - cx, dy = y - cy;
            double sx = ca * dx + sa * dy + cx, sy = -sa * dx + ca * dy + cy;
            int ix = (int)floor(sx), iy = (int)floor(sy);
            double fx = sx - ix, fy = sy - iy;
            int v;
            if (ix < 0 || iy < 0 || ix + 1 >= PAGE_L || iy + 1 >= PAGE_H) {
                v = PAPIER;
            } else {
                const uint8_t *p = src + (size_t)iy * PAGE_L + ix;
                double h = p[0] * (1 - fx) + p[1] * fx;
                double b = p[PAGE_L] * (1 - fx) + p[PAGE_L + 1] * fx;
                v = (int)(h * (1 - fy) + b * fy + 0.5);
            }
            dst[(size_t)y * PAGE_L + x] = (uint8_t)v;
        }
}

/* Génère une page ; retourne 0 si ok. L'empreinte des pages est contrôlée contre la référence. */
int ocr_generer_page(int n, uint8_t *page, uint8_t *tmp, char *verite, size_t max)
{
    static police_t pol;
    static int pret = 0;
    if (!pret) {
        if (!stbtt_InitFont(&pol.f, subench_police_ttf, stbtt_GetFontOffsetForIndex(subench_police_ttf, 0)))
            return -1;
        pol.echelle = stbtt_ScaleForPixelHeight(&pol.f, 92.0f);          /* 11 points à 600 DPI */
        int asc, desc, gap;
        stbtt_GetFontVMetrics(&pol.f, &asc, &desc, &gap);
        pol.ascent = (int)lroundf(asc * pol.echelle);
        pol.ligne = (int)lroundf((asc - desc + gap) * pol.echelle * 1.25f);
        pret = 1;
    }
    rng_t r;
    rng_init(&r, SUBENCH_GRAINE ^ (0x0C40ULL + (uint64_t)n));
    memset(tmp, PAPIER, (size_t)PAGE_L * PAGE_H);
    size_t pos = 0;
    int marge = 590, largeur = PAGE_L - 2 * marge;     /* 25 mm */
    const char *type = TYPES[n];
    if (!strcmp(type, "texte")) {
        bloc_texte(&pol, &r, tmp, marge, 590, largeur, 44, verite, &pos, max);
    } else {
        int hp = !strcmp(type, "mixte") ? 2600 : 4600;
        int lp = largeur, yp = 590;
        uint8_t *rgb = malloc((size_t)lp * hp * 3);
        image_photo(&r, rgb, lp, hp);
        for (int y = 0; y < hp; y++)
            for (int x = 0; x < lp; x++) {
                const uint8_t *c = rgb + ((size_t)y * lp + x) * 3;
                tmp[(size_t)(yp + y) * PAGE_L + marge + x] = (uint8_t)((c[0] * 77 + c[1] * 150 + c[2] * 29) >> 8);
            }
        free(rgb);
        bloc_texte(&pol, &r, tmp, marge, yp + hp + 150, largeur, !strcmp(type, "mixte") ? 22 : 8, verite, &pos, max);
    }
    tourner(tmp, page, n);
    for (size_t i = 0; i < (size_t)PAGE_L * PAGE_H; i++) {   /* grain du scanner */
        int v = page[i] + (int)(rng_u64(&r) & 7) - 3;
        page[i] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
    return 0;
}

/* ---------------------------------------------------------------- comparaison au texte de référence */
static int normaliser(const char *s, int *out, int max)
{
    int n = 0, blanc = 1;
    while (*s && n < max) {
        int c = utf8_suivant(&s);
        if (c == ' ' || c == '\n' || c == '\t' || c == '\r') {
            if (!blanc) out[n++] = ' ';
            blanc = 1;
        } else {
            out[n++] = c;
            blanc = 0;
        }
    }
    if (n && out[n - 1] == ' ') n--;
    return n;
}

static int levenshtein(const int *a, int na, const int *b, int nb)
{
    int *prec = malloc(sizeof(int) * (size_t)(nb + 1)), *cour = malloc(sizeof(int) * (size_t)(nb + 1));
    for (int j = 0; j <= nb; j++) prec[j] = j;
    for (int i = 1; i <= na; i++) {
        cour[0] = i;
        for (int j = 1; j <= nb; j++) {
            int c = prec[j - 1] + (a[i - 1] != b[j - 1]);
            if (prec[j] + 1 < c) c = prec[j] + 1;
            if (cour[j - 1] + 1 < c) c = cour[j - 1] + 1;
            cour[j] = c;
        }
        int *t = prec;
        prec = cour;
        cour = t;
    }
    int d = prec[nb];
    free(prec);
    free(cour);
    return d;
}

/* mots → identifiants pour une distance d'édition sur les mots */
static int mots_ids(const int *c, int n, int *ids, int max, uint64_t *dict, int *nd)
{
    int k = 0, i = 0;
    while (i < n && k < max) {
        uint64_t h = 1469598103934665603ULL;
        while (i < n && c[i] != ' ') { h = (h ^ (uint64_t)c[i]) * 1099511628211ULL; i++; }
        i++;
        int id = -1;
        for (int j = 0; j < *nd; j++)
            if (dict[j] == h) { id = j; break; }
        if (id < 0 && *nd < 65536) { dict[*nd] = h; id = (*nd)++; }
        ids[k++] = id;
    }
    return k;
}

typedef struct { double car, mots; int long_ref; } qualite_t;

static qualite_t comparer(const char *ref, const char *lu)
{
    qualite_t q = {0, 0, 0};
    int *a = malloc(sizeof(int) * 20000), *b = malloc(sizeof(int) * 20000);
    int na = normaliser(ref, a, 20000), nb = normaliser(lu ? lu : "", b, 20000);
    int d = levenshtein(a, na, b, nb);
    q.car = na ? 100.0 * (1.0 - (double)d / na) : 0;
    q.long_ref = na;
    uint64_t *dict = malloc(sizeof(uint64_t) * 65536);
    int nd = 0;
    int *wa = malloc(sizeof(int) * 5000), *wb = malloc(sizeof(int) * 5000);
    int ka = mots_ids(a, na, wa, 5000, dict, &nd), kb = mots_ids(b, nb, wb, 5000, dict, &nd);
    int dw = levenshtein(wa, ka, wb, kb);
    q.mots = ka ? 100.0 * (1.0 - (double)dw / ka) : 0;
    free(a); free(b); free(dict); free(wa); free(wb);
    if (q.car < 0) q.car = 0;
    if (q.mots < 0) q.mots = 0;
    return q;
}

/* ---------------------------------------------------------------- dossier des données */
static void dossier_donnees(char *out, size_t n)
{
    const char *env = getenv("SUBENCH_DONNEES");
    if (env) { snprintf(out, n, "%s", env); return; }
    char exe[PATH_MAX];
    ssize_t l = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (l > 0) {
        exe[l] = 0;
        char *s = strrchr(exe, '/');
        if (s) *s = 0;
        snprintf(out, n, "%.4000s/data", exe);
        char t[PATH_MAX + 32];
        snprintf(t, sizeof t, "%s/fra.traineddata", out);
        if (access(t, R_OK) == 0) return;
    }
    snprintf(out, n, "data");
}

static int sha_fichier(const char *chemin, char hex[65])
{
    FILE *f = fopen(chemin, "rb");
    if (!f) return -1;
    sha256_t s;
    sha256_init(&s);
    uint8_t buf[65536], d[32];
    size_t r;
    while ((r = fread(buf, 1, sizeof buf, f)) > 0) sha256_maj(&s, buf, r);
    fclose(f);
    sha256_fin(&s, d);
    sha256_hex(d, hex);
    return 0;
}

/* ---------------------------------------------------------------- test */
typedef struct {
    PIX *pix[OCR_PAGES];
    char *verite[OCR_PAGES];
    char donnees[PATH_MAX];
    char modele_sha[65];
    int pages_ok;
    /* résultats d'une passe */
    double temps[OCR_PAGES];
    qualite_t q[OCR_PAGES];
    double angle[OCR_PAGES];
    double init_s;
    int erreur;
    int suivante;
    pthread_mutex_t verrou;
} ocr_t;

static int setup_ocr(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    (void)c;
    if (exiger_memoire(d, (t->threads > 1 ? 1536.0 : 768.0) * MIO) != 0) return -1;   /* pages 600 DPI + Tesseract par thread */
    ocr_t *o = calloc(1, sizeof *o);
    dossier_donnees(o->donnees, sizeof o->donnees);
    char modele[PATH_MAX + 32];
    snprintf(modele, sizeof modele, "%s/fra.traineddata", o->donnees);
    if (sha_fichier(modele, o->modele_sha) != 0) {
        passe_echec(d, STATUT_ECHEC, "echec : modele %s introuvable (dossier data a cote du programme)", modele);
        free(o);
        return -1;
    }
    uint8_t *page = malloc((size_t)PAGE_L * PAGE_H), *tmp = malloc((size_t)PAGE_L * PAGE_H);
    if (!page || !tmp) {
        passe_echec(d, STATUT_ECHEC, "echec : memoire insuffisante");
        free(page); free(tmp); free(o);
        return -1;
    }
    xxh64_t h;
    xxh64_init(&h, 0);
    for (int i = 0; i < OCR_PAGES; i++) {
        o->verite[i] = malloc(65536);
        ocr_generer_page(i, page, tmp, o->verite[i], 65536);
        xxh64_maj(&h, page, (size_t)PAGE_L * PAGE_H);
        PIX *p = pixCreate(PAGE_L, PAGE_H, 8);
        pixSetResolution(p, 600, 600);
        l_uint32 *data = pixGetData(p);
        int wpl = pixGetWpl(p);
        for (int y = 0; y < PAGE_H; y++) {
            l_uint32 *ligne = data + (size_t)y * wpl;
            for (int x = 0; x < PAGE_L; x++) SET_DATA_BYTE(ligne, x, page[(size_t)y * PAGE_L + x]);
        }
        o->pix[i] = p;
    }
    o->pages_ok = (xxh64_fin(&h) == REF_PAGES_OCR);
    free(page);
    free(tmp);
    pthread_mutex_init(&o->verrou, NULL);
    *etat = o;
    return 0;
}

static void corps_ocr(int idx, void *arg)
{
    (void)idx;
    ocr_t *o = arg;
    double t0 = maintenant();
    TessBaseAPI *api = TessBaseAPICreate();
    if (TessBaseAPIInit2(api, o->donnees, "fra", OEM_LSTM_ONLY) != 0) {
        o->erreur = 1;
        TessBaseAPIDelete(api);
        return;
    }
    TessBaseAPISetPageSegMode(api, PSM_AUTO);
    double ti = maintenant() - t0;
    pthread_mutex_lock(&o->verrou);
    if (ti > o->init_s) o->init_s = ti;
    pthread_mutex_unlock(&o->verrou);
    for (;;) {
        pthread_mutex_lock(&o->verrou);
        int i = o->suivante++;
        pthread_mutex_unlock(&o->verrou);
        if (i >= OCR_PAGES) break;
        double a = maintenant();
        l_float32 angle = 0, conf = 0;
        PIX *droit = pixDeskew(o->pix[i], 0);                 /* redressement (Leptonica) */
        TessBaseAPISetImage2(api, droit);
        TessBaseAPISetSourceResolution(api, 600);
        char *texte = TessBaseAPIGetUTF8Text(api);
        o->temps[i] = maintenant() - a;
        PIX *nb = pixConvertTo1(o->pix[i], 160);               /* hors mesure : angle trouvé */
        if (nb) {
            pixFindSkew(nb, &angle, &conf);
            pixDestroy(&nb);
        }
        o->angle[i] = angle;
        o->q[i] = comparer(o->verite[i], texte);
        TessDeleteText(texte);
        pixDestroy(&droit);
    }
    TessBaseAPIEnd(api);
    TessBaseAPIDelete(api);
}

static void run_ocr(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    ocr_t *o = etat;
    o->suivante = 0;
    o->erreur = 0;
    o->init_s = 0;
    int n = threads_test(t, c);
    if (n > OCR_PAGES) n = OCR_PAGES;
    double t0 = maintenant();
    lancer_threads(n, cpus_test(t, c), corps_ocr, o, p);
    double total = maintenant() - t0 - o->init_s;
    if (o->erreur) {
        passe_echec(p, STATUT_ECHEC, "echec : Tesseract n'a pas pu charger le modele dans %s", o->donnees);
        return;
    }
    double somme = 0, qcar = 0, qmots = 0, parties[3] = {0, 0, 0};
    int lref = 0;
    for (int i = 0; i < OCR_PAGES; i++) {
        somme += o->temps[i];
        qcar += o->q[i].car * o->q[i].long_ref;
        qmots += o->q[i].mots * o->q[i].long_ref;
        lref += o->q[i].long_ref;
        parties[i / 2] += o->temps[i];
    }
    qcar /= lref;
    qmots /= lref;
    metrique(p, "temps", t->threads == 1 ? "Temps des 6 pages" : "Temps des 6 pages (pages en parallele)", "s", 0,
             t->threads == 1 ? somme : total);
    metrique(p, "temps_page", t->threads == 1 ? "Temps moyen par page" : "Temps moyen par page (pages traitees en parallele)",
             "s", 0, somme / OCR_PAGES);
    metrique(p, "precision_car", "Caracteres correctement reconnus", "%", 1, qcar);
    metrique(p, "precision_mots", "Mots correctement reconnus", "%", 1, qmots);
    if (t->threads == 1) {
        metrique(p, "temps_texte", "Pages de texte seul (2)", "s", 0, parties[0]);
        metrique(p, "temps_mixte", "Pages mixtes texte + photo (2)", "s", 0, parties[1]);
        metrique(p, "temps_photo", "Pages photo avec legende (2)", "s", 0, parties[2]);
        serie_t *s = serie_nouvelle(p, "pages", "Temps de chaque page", "page", "s");
        for (int i = 0; i < OCR_PAGES; i++) serie_point(s, i + 1, o->temps[i]);
    }
    /* verdict qualité : 98 % et plus valide, 90 à 98 % dégradé, en dessous invalide */
    p->valide = qcar >= 90.0 && o->pages_ok;
    if (p->valide && qcar < 98.0) passe_echec(p, STATUT_DEGRADE, "qualite degradee : %.2f %% de caracteres corrects", qcar);
    snprintf(p->validation, sizeof p->validation,
             "%s : %.2f %% de caracteres et %.2f %% de mots corrects (valide >= 98 %%, degrade >= 90 %%) ; pages "
             "generees %s",
             qcar >= 98.0 ? "conforme" : qcar >= 90.0 ? "DEGRADE" : "NON CONFORME", qcar, qmots,
             o->pages_ok ? "identiques a la reference" : "DIFFERENTES de la reference");
    passe_info(p, "tesseract", "%s", TessVersion());
    passe_info(p, "modele", "fra.traineddata (tessdata_fast) %s", strcmp(o->modele_sha, REF_MODELE_FRA) == 0
                                                                      ? "identique a la reference"
                                                                      : "DIFFERENT de la reference : non comparable");
    passe_info(p, "init_s", "chargement du modele %.2f s (hors mesure)", o->init_s);
    char angles[160];
    size_t pos = 0;
    for (int i = 0; i < OCR_PAGES; i++)
        pos += (size_t)snprintf(angles + pos, sizeof angles - pos, "%s%.2f", i ? " ; " : "", o->angle[i]);
    passe_info(p, "inclinaison", "correction trouvee par Leptonica (degres) : %s ; inclinaisons appliquees : 0,6 ; -0,8 ; 0,4 ; -0,5 ; 0,7 ; -0,3",
               angles);
}

static void teardown_ocr(const test_def *t, contexte_t *c, void *etat)
{
    (void)t; (void)c;
    ocr_t *o = etat;
    if (!o) return;
    for (int i = 0; i < OCR_PAGES; i++) {
        pixDestroy(&o->pix[i]);
        free(o->verite[i]);
    }
    pthread_mutex_destroy(&o->verrou);
    free(o);
}

/* Pour tools/references.c */
uint64_t references_pages_ocr(void);
uint64_t references_pages_ocr(void)
{
    uint8_t *page = malloc((size_t)PAGE_L * PAGE_H), *tmp = malloc((size_t)PAGE_L * PAGE_H);
    char *v = malloc(65536);
    xxh64_t h;
    xxh64_init(&h, 0);
    for (int i = 0; i < OCR_PAGES; i++) {
        ocr_generer_page(i, page, tmp, v, 65536);
        xxh64_maj(&h, page, (size_t)PAGE_L * PAGE_H);
    }
    free(page); free(tmp); free(v);
    return xxh64_fin(&h);
}

#else /* sans Tesseract */

static int setup_ocr(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    (void)t; (void)c; (void)etat;
    passe_echec(d, STATUT_NON_DISPONIBLE,
                "non disponible : module OCR non compile (Tesseract et Leptonica introuvables a la compilation)");
    return -1;
}
static void run_ocr(const test_def *t, contexte_t *c, void *etat, passe_t *p) { (void)t; (void)c; (void)etat; (void)p; }
static void teardown_ocr(const test_def *t, contexte_t *c, void *etat) { (void)t; (void)c; (void)etat; }
uint64_t references_pages_ocr(void);
uint64_t references_pages_ocr(void) { return 0; }

#endif

#define CH_OCR "6 pages A4 a 600 DPI en niveaux de gris generees par SUBench (graine fixe, police DejaVu Serif " \
               "11 points) : 2 de texte seul, 2 mixtes (photo + texte), 2 photos avec legende, inclinees de " \
               "-0,8 a 0,7 degre avec grain de scanner, comme l'outil Numeriser. Pour chaque page : redressement " \
               "(Leptonica pixDeskew) puis reconnaissance en francais (Tesseract, moteur LSTM, segmentation " \
               "automatique, modele fra de tessdata_fast fourni avec SUBench). Chargement du modele hors mesure."

const test_def TESTS_OCR[] = {
    {"ocr.1t", "OCR de 6 pages numerisees", "Quotidien", "Chrono", CH_OCR,
     "Temps total et page par page ; caracteres et mots correctement reconnus",
     "Qualite : taux de caracteres corrects contre le texte de reference (valide >= 98 %, degrade >= 90 %)",
     "Calcul a virgule et entier, cache, memoire ; version de Tesseract", PROFIL_STANDARD, 3, 1, 0, setup_ocr, run_ocr,
     teardown_ocr},
    {"ocr.nt", "OCR de 6 pages numerisees", "Quotidien", "Chrono", CH_OCR,
     "Temps total avec une page par thread (6 threads au plus) ; qualite de reconnaissance",
     "Qualite : taux de caracteres corrects (valide >= 98 %, degrade >= 90 %)",
     "Nombre de coeurs (jusqu'a 6), memoire, version de Tesseract", PROFIL_STANDARD, 3, 0, 0, setup_ocr, run_ocr,
     teardown_ocr},
    {0}};
