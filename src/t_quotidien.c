/* SUBench — famille « Quotidien » (section 4.4 du cahier des charges) :
 * empreintes en mémoire, compression ZIP. Licence MIT. */
#include "subench.h"
#include "references.h"
#include "../third_party/miniz/miniz.h"

#include <stdlib.h>
#include <string.h>

/* ================================================================ empreintes en mémoire */
#define HASH_OCTETS (3814ULL * MIO)

typedef struct { uint8_t *buf; } hash_t;

void remplir_hash(uint8_t *buf)
{
    rng_t r;
    rng_init(&r, SUBENCH_GRAINE ^ 0x4A54);
    rng_remplir(&r, buf, HASH_OCTETS);
}

static int setup_hash(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    if (exiger_memoire(d, (double)HASH_OCTETS) != 0) return -1;
    (void)t; (void)c;
    hash_t *h = calloc(1, sizeof *h);
    h->buf = alloc_alignee(HASH_OCTETS, 2 * MIO);
    if (!h->buf) {
        passe_echec(d, STATUT_ECHEC, "echec : memoire insuffisante (3 814 Mio)");
        free(h);
        return -1;
    }
    remplir_hash(h->buf);
    *etat = h;
    return 0;
}

typedef struct { hash_t *h; int algo; double dt; char res[80]; } arg_hash_t;

static void corps_hash(int idx, void *arg)
{
    (void)idx;
    arg_hash_t *a = arg;
    double t0 = maintenant();
    if (a->algo == 0) {
        sha256_t s;
        uint8_t d[32];
        sha256_init(&s);
        sha256_maj(&s, a->h->buf, HASH_OCTETS);
        sha256_fin(&s, d);
        a->dt = maintenant() - t0;
        sha256_hex(d, a->res);
    } else if (a->algo == 1) {
        uint32_t c = crc32_maj(0, a->h->buf, HASH_OCTETS);
        a->dt = maintenant() - t0;
        snprintf(a->res, sizeof a->res, "%08x", (unsigned)c);
    } else {
        uint64_t x = xxh64(a->h->buf, HASH_OCTETS, 0);
        a->dt = maintenant() - t0;
        snprintf(a->res, sizeof a->res, "%016llx", (unsigned long long)x);
    }
}

static void run_hash(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    arg_hash_t a = {.h = etat, .algo = t->arg};
    lancer_threads(1, cpus_test(t, c), corps_hash, &a, p);
    static const char *attendus[] = {REF_SHA_RAM, REF_CRC_RAM, REF_XXH_RAM};
    metrique(p, "debit", "Debit", "Go/s", 1, HASH_OCTETS / a.dt / 1e9);
    metrique(p, "temps", "Temps", "s", 0, a.dt);
    p->valide = strcmp(a.res, attendus[t->arg]) == 0;
    snprintf(p->validation, sizeof p->validation, "%s : %s (attendu %s)", p->valide ? "conforme" : "NON CONFORME",
             a.res, attendus[t->arg]);
    passe_info(p, "implementation", "%s", t->arg == 0 ? "SHA-256 de reference, sans instructions SHA"
                                          : t->arg == 1 ? "CRC32 par tables, tranches de 8 octets, sans instructions CRC"
                                                        : "xxHash64 de reference");
}

static void teardown_hash(const test_def *t, contexte_t *c, void *etat)
{
    (void)t; (void)c;
    hash_t *h = etat;
    if (!h) return;
    libere_alignee(h->buf);
    free(h);
}

/* ================================================================ compression ZIP */
#define ZIP_TEXTES   24
#define ZIP_IMAGES   24
#define ZIP_BINAIRES 16
#define ZIP_NB       (ZIP_TEXTES + ZIP_IMAGES + ZIP_BINAIRES)
#define TAILLE_TEXTE (4 * MIO)
#define IMG_COTE     1024
#define TAILLE_BIN   (4 * MIO)
#define ZIP_DATE     315532800      /* 1980-01-01 00:00:00 UTC, première date du format ZIP */

typedef struct {
    char nom[ZIP_NB][32];
    uint8_t *donnees[ZIP_NB];
    size_t taille[ZIP_NB];
    uint64_t empreinte[ZIP_NB];
    size_t total;
} corpus_t;

static const char *VOCABULAIRE[] = {
    "le", "la", "les", "un", "une", "des", "et", "ou", "mais", "donc", "car", "ni", "que", "qui", "dans", "sur",
    "avec", "pour", "par", "sans", "sous", "entre", "vers", "chez", "maison", "atelier", "machine", "moteur",
    "bois", "fenetre", "porte", "escalier", "garde-corps", "toupie", "scie", "rabot", "mesure", "temps",
    "seconde", "minute", "heure", "jour", "nuit", "matin", "soir", "travail", "bus", "ligne", "depot", "route",
    "ville", "campagne", "riviere", "pierre", "mur", "joint", "chaux", "sable", "ciment", "tuile", "ardoise",
    "processeur", "memoire", "disque", "fichier", "dossier", "programme", "calcul", "resultat", "valeur",
    "nombre", "premier", "chaine", "bloc", "octet", "debit", "cache", "coeur", "thread", "frequence",
    "temperature", "energie", "puissance", "courant", "tension", "batterie", "secteur", "ecran", "clavier",
    "souris", "imprimante", "scanner", "page", "document", "lettre", "facture", "courrier", "livre",
    "histoire", "souvenir", "famille", "grand-pere", "voiture", "camion", "benne", "garage", "piece", "outil",
    "rapide", "lent", "grand", "petit", "vieux", "neuf", "solide", "fragile", "propre", "simple", "clair",
    "precis", "juste", "faux", "bon", "mauvais", "chaud", "froid", "fort", "faible", "plein", "vide",
    "mesurer", "comparer", "calculer", "ecrire", "lire", "copier", "compresser", "verifier", "tester",
    "reparer", "monter", "demonter", "regler", "nettoyer", "changer", "garder", "jeter", "trouver",
    "chercher", "voir", "savoir", "pouvoir", "vouloir", "faire", "aller", "venir", "prendre", "mettre",
    NULL};

void texte_genere(rng_t *r, uint8_t *buf, size_t n)
{
    int nb = 0;
    while (VOCABULAIRE[nb]) nb++;
    size_t pos = 0;
    int mots = 0;
    while (pos < n) {
        const char *m = VOCABULAIRE[rng_borne(r, (uint64_t)nb)];
        size_t l = strlen(m);
        for (size_t i = 0; i < l && pos < n; i++) buf[pos++] = (uint8_t)m[i];
        if (pos >= n) break;
        mots++;
        if (mots % 12 == 0) {
            buf[pos++] = '.';
            if (pos < n) buf[pos++] = '\n';
        } else {
            buf[pos++] = ' ';
        }
    }
}

static void image_generee(rng_t *r, uint8_t *buf, size_t *taille)
{
    int entete = snprintf((char *)buf, 32, "P6\n%d %d\n255\n", IMG_COTE, IMG_COTE);
    uint8_t *px = buf + entete;
    int cx = (int)rng_borne(r, IMG_COTE), cy = (int)rng_borne(r, IMG_COTE);
    for (int y = 0; y < IMG_COTE; y++)
        for (int x = 0; x < IMG_COTE; x++) {
            int dx = x - cx, dy = y - cy;
            int d = (dx * dx + dy * dy) >> 10;
            uint8_t bruit = (uint8_t)(rng_u64(r) & 7);
            *px++ = (uint8_t)(x / 4 + bruit);
            *px++ = (uint8_t)(y / 4 + bruit);
            *px++ = (uint8_t)(d + bruit);
        }
    *taille = (size_t)entete + (size_t)IMG_COTE * IMG_COTE * 3;
}

int construire_corpus(corpus_t *c)
{
    rng_t r;
    rng_init(&r, SUBENCH_GRAINE ^ 0x21F);
    int k = 0;
    for (int i = 0; i < ZIP_BINAIRES; i++, k++) {          /* ordre alphabétique des noms */
        snprintf(c->nom[k], 32, "binaires/b%02d.bin", i);
        c->taille[k] = TAILLE_BIN;
        c->donnees[k] = malloc(TAILLE_BIN);
        if (!c->donnees[k]) return -1;
        rng_remplir(&r, c->donnees[k], TAILLE_BIN);
    }
    for (int i = 0; i < ZIP_IMAGES; i++, k++) {
        snprintf(c->nom[k], 32, "images/i%02d.ppm", i);
        c->donnees[k] = malloc((size_t)IMG_COTE * IMG_COTE * 3 + 32);
        if (!c->donnees[k]) return -1;
        image_generee(&r, c->donnees[k], &c->taille[k]);
    }
    for (int i = 0; i < ZIP_TEXTES; i++, k++) {
        snprintf(c->nom[k], 32, "texte/t%02d.txt", i);
        c->taille[k] = TAILLE_TEXTE;
        c->donnees[k] = malloc(TAILLE_TEXTE);
        if (!c->donnees[k]) return -1;
        texte_genere(&r, c->donnees[k], TAILLE_TEXTE);
    }
    c->total = 0;
    for (int i = 0; i < ZIP_NB; i++) {
        c->empreinte[i] = xxh64(c->donnees[i], c->taille[i], 0);
        c->total += c->taille[i];
    }
    return 0;
}

/* Compresse le corpus ; retourne l'archive (à libérer par mz_free). */
void *compresser_corpus(const corpus_t *c, size_t *taille)
{
    mz_zip_archive z;
    memset(&z, 0, sizeof z);
    if (!mz_zip_writer_init_heap(&z, 0, c->total / 2)) return NULL;
    MZ_TIME_T date = ZIP_DATE;
    for (int i = 0; i < ZIP_NB; i++)
        if (!mz_zip_writer_add_mem_ex_v2(&z, c->nom[i], c->donnees[i], c->taille[i], NULL, 0, 6, 0, 0, &date,
                                         NULL, 0, NULL, 0)) {
            mz_zip_writer_end(&z);
            return NULL;
        }
    void *buf = NULL;
    if (!mz_zip_writer_finalize_heap_archive(&z, &buf, taille)) buf = NULL;
    mz_zip_writer_end(&z);
    return buf;
}

typedef struct { corpus_t corpus; uint8_t *sortie[ZIP_NB]; } zip_t;

static int setup_zip(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    if (exiger_memoire(d, 768.0 * MIO) != 0) return -1;      /* corpus, archive, fichiers relus */
    (void)t; (void)c;
    zip_t *z = calloc(1, sizeof *z);
    if (construire_corpus(&z->corpus) != 0) {
        passe_echec(d, STATUT_ECHEC, "echec : memoire insuffisante (corpus de 256 Mio)");
        free(z);
        return -1;
    }
    for (int i = 0; i < ZIP_NB; i++) z->sortie[i] = malloc(z->corpus.taille[i]);
    *etat = z;
    return 0;
}

typedef struct { zip_t *z; double t_comp, t_decomp; size_t taille; uint64_t emp; int ok_decomp; int erreur; } arg_zip_t;

static void corps_zip(int idx, void *arg)
{
    (void)idx;
    arg_zip_t *a = arg;
    zip_t *z = a->z;
    double t0 = maintenant();
    void *archive = compresser_corpus(&z->corpus, &a->taille);
    a->t_comp = maintenant() - t0;
    if (!archive) {
        a->erreur = 1;
        return;
    }
    a->emp = xxh64(archive, a->taille, 0);              /* hors mesure */
    mz_zip_archive r;
    memset(&r, 0, sizeof r);
    t0 = maintenant();
    int ok = mz_zip_reader_init_mem(&r, archive, a->taille, 0);
    for (int i = 0; ok && i < ZIP_NB; i++)
        ok = mz_zip_reader_extract_to_mem(&r, (mz_uint)i, z->sortie[i], z->corpus.taille[i], 0);
    mz_zip_reader_end(&r);
    a->t_decomp = maintenant() - t0;
    a->ok_decomp = ok;
    for (int i = 0; ok && i < ZIP_NB; i++)
        if (xxh64(z->sortie[i], z->corpus.taille[i], 0) != z->corpus.empreinte[i]) a->ok_decomp = 0;
    mz_free(archive);
}

static void run_zip(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    arg_zip_t a = {.z = etat};
    lancer_threads(1, cpus_test(t, c), corps_zip, &a, p);
    if (a.erreur) {
        passe_echec(p, STATUT_ECHEC, "echec : compression impossible (memoire ?)");
        return;
    }
    metrique(p, "temps_compression", "Compression", "s", 0, a.t_comp);
    metrique(p, "temps_decompression", "Decompression", "s", 0, a.t_decomp);
    metrique(p, "taille", "Taille de l'archive", "octets", 0, (double)a.taille);
    metrique(p, "taux", "Taille archive / taille d'origine", "%", 0,
             100.0 * (double)a.taille / (double)((zip_t *)etat)->corpus.total);
    p->valide = (a.emp == REF_ZIP && a.taille == REF_ZIP_TAILLE && a.ok_decomp);
    snprintf(p->validation, sizeof p->validation,
             "%s : archive %016llx (attendue %016llx), %zu octets ; fichiers decompresses %s",
             p->valide ? "conforme" : "NON CONFORME", (unsigned long long)a.emp, (unsigned long long)REF_ZIP,
             a.taille, a.ok_decomp ? "identiques" : "DIFFERENTS");
    passe_info(p, "implementation", "miniz 3.0.2, Deflate niveau 6, 1 thread");
}

static void teardown_zip(const test_def *t, contexte_t *c, void *etat)
{
    (void)t; (void)c;
    zip_t *z = etat;
    if (!z) return;
    for (int i = 0; i < ZIP_NB; i++) {
        free(z->corpus.donnees[i]);
        free(z->sortie[i]);
    }
    free(z);
}

/* ================================================================ catalogue */
#define CH_HASH "3 814 Mio deja en memoire (donnees pseudo-aleatoires generees par graine), traites en une " \
                "fois par un coeur."
#define CH_ZIP "Dossier de reference de 64 fichiers genere par graine (256 Mio environ) : 16 binaires " \
               "pseudo-aleatoires de 4 Mio (incompressibles), 24 images PPM 1024 x 1024 (degrades + bruit), " \
               "24 textes de 4 Mio (mots francais tires au sort). Archive canonique : Deflate niveau 6, " \
               "1 thread, noms en ordre alphabetique, date fixee au 1er janvier 1980, attributs nuls, " \
               "bibliotheque miniz. Puis decompression complete."

const test_def TESTS_QUOTIDIEN[] = {
    {"hash.sha256", "Empreinte SHA-256 en memoire", "Quotidien", "Chrono", CH_HASH, "Go/s ; secondes",
     "Exacte : empreinte SHA-256", "Calcul entier 32 bits ; sans instructions SHA (implementation de reference)",
     PROFIL_EXPRESS | PROFIL_STANDARD, 3, 1, 0, setup_hash, run_hash, teardown_hash},
    {"hash.crc32", "Empreinte CRC32 en memoire", "Quotidien", "Chrono", CH_HASH, "Go/s ; secondes",
     "Exacte : CRC32", "Acces aux tables en cache L1, calcul entier",
     PROFIL_EXPRESS | PROFIL_STANDARD, 3, 1, 1, setup_hash, run_hash, teardown_hash},
    {"hash.xxh64", "Empreinte xxHash64 en memoire", "Quotidien", "Chrono", CH_HASH, "Go/s ; secondes",
     "Exacte : xxHash64", "Multiplications 64 bits, bande passante memoire",
     PROFIL_EXPRESS | PROFIL_STANDARD, 3, 1, 2, setup_hash, run_hash, teardown_hash},
    {"zip", "Compression ZIP d'un dossier", "Quotidien", "Chrono", CH_ZIP,
     "Secondes de compression et de decompression ; taille de l'archive",
     "Exacte : empreinte de l'archive et de chaque fichier decompresse",
     "Calcul entier, branchements, cache ; un seul coeur", PROFIL_EXPRESS | PROFIL_STANDARD, 3, 1, 0, setup_zip,
     run_zip, teardown_zip},
    {0}};

/* Pour tools/references.c : empreinte et taille attendues de l'archive. */
int references_zip(uint64_t *emp, size_t *taille);
int references_zip(uint64_t *emp, size_t *taille)
{
    corpus_t *c = calloc(1, sizeof *c);
    if (construire_corpus(c) != 0) return -1;
    void *a = compresser_corpus(c, taille);
    if (!a) return -1;
    *emp = xxh64(a, *taille, 0);
    mz_free(a);
    for (int i = 0; i < ZIP_NB; i++) free(c->donnees[i]);
    free(c);
    return 0;
}
