/* SUBench — famille « Stockage » (section 4.3 du cahier des charges).
 * Accès direct tenté puis vérifié (résidence des pages en cache via mincore),
 * synchronisation mesurée à part. Licence MIT. */
#include "subench.h"
#include "references.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <stdio.h>

#define BLOC       MIO
#define POOL_BLOCS 64
#define SEQ_BLOCS  3814ULL                       /* 3 814 Mio = 3 999 268 864 octets */
#define SEQ_OCTETS (SEQ_BLOCS * BLOC)
#define CACHE_OCTETS (20ULL * GIO)
#define PETITS_NB  10000
#define PETITS_TAILLE 4096

static char chemin_seq[1200], chemin_cache[1200], dossier_petits[1200], chemin_endu[1200];
static uint8_t *pool = NULL;

void stockage_nettoyer(void)
{
    if (chemin_seq[0]) unlink(chemin_seq);
    if (chemin_cache[0]) unlink(chemin_cache);
    if (chemin_endu[0]) unlink(chemin_endu);
    if (dossier_petits[0]) {
        char ch[1300];
        for (int i = 0; i < PETITS_NB; i++) {
            snprintf(ch, sizeof ch, "%s/f%05d.bin", dossier_petits, i);
            unlink(ch);
        }
        rmdir(dossier_petits);
    }
}

static int preparer_pool(void)
{
    if (pool) return 0;
    pool = alloc_alignee(POOL_BLOCS * BLOC, 2 * MIO);
    if (!pool) return -1;
    rng_t r;
    rng_init(&r, SUBENCH_GRAINE ^ 0x5707);
    rng_remplir(&r, pool, POOL_BLOCS * BLOC);
    return 0;
}

/* Bloc b du fichier : bloc (b mod 64) de la réserve, ses 8 premiers octets = b. */
static uint8_t *bloc_pour(uint64_t b)
{
    uint8_t *p = pool + (b % POOL_BLOCS) * BLOC;
    memcpy(p, &b, 8);
    return p;
}

static int bloc_conforme(const uint8_t *lu, uint64_t b)
{
    uint64_t tampon;
    memcpy(&tampon, lu, 8);
    return tampon == b && memcmp(lu + 8, pool + (b % POOL_BLOCS) * BLOC + 8, BLOC - 8) == 0;
}

/* syncfs n'existe dans la libc d'Android qu'à partir de l'API 28 : appel système direct sinon. */
#if defined(__ANDROID__) && __ANDROID_API__ < 28
#include <sys/syscall.h>
static int sb_syncfs(int fd) { return (int)syscall(__NR_syncfs, fd); }
#else
#define sb_syncfs syncfs
#endif

static int pwrite_direct(int fd, const void *b, size_t n, off_t pos)
{
    ssize_t w = pwrite(fd, b, n, pos);
    if (w < 0 && errno == EINVAL && retirer_direct(fd) == 0) w = pwrite(fd, b, n, pos);
    return w == (ssize_t)n ? 0 : -1;
}

static int pread_direct(int fd, void *b, size_t n, off_t pos)
{
    ssize_t r = pread(fd, b, n, pos);
    if (r < 0 && errno == EINVAL && retirer_direct(fd) == 0) r = pread(fd, b, n, pos);
    return r == (ssize_t)n ? 0 : -1;
}

static int ouvrir(const char *chemin, int flags, int *direct)
{
    int fd = open(chemin, flags | O_DIRECT, 0644);
    if (fd >= 0) {
        *direct = 1;
        return fd;
    }
    *direct = 0;
    return open(chemin, flags, 0644);
}

static double espace_libre(const char *dossier)
{
    struct statvfs sv;
    if (statvfs(dossier, &sv) != 0) return -1;
    return (double)sv.f_bavail * (double)sv.f_frsize;
}

/* Part du fichier présente dans le cache du système (0 à 1), -1 si inconnue. */
static double part_en_cache(const char *chemin, uint64_t taille)
{
    int fd = open(chemin, O_RDONLY);
    if (fd < 0) return -1;
    void *m = mmap(NULL, taille, PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) return -1;
    long page = sysconf(_SC_PAGESIZE);
    size_t n = (taille + (uint64_t)page - 1) / (uint64_t)page;
    unsigned char *v = malloc(n);
    double res = -1;
    if (v && mincore(m, taille, v) == 0) {
        size_t k = 0;
        for (size_t i = 0; i < n; i++) k += v[i] & 1;
        res = (double)k / (double)n;
    }
    free(v);
    munmap(m, taille);
    return res;
}

static void vider_cache(const char *chemin)
{
    int fd = open(chemin, O_RDONLY);
    if (fd < 0) return;
    fdatasync(fd);
    posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
    close(fd);
}

static void info_alignement(passe_t *p, int fd)
{
#if defined(STATX_DIOALIGN) && (!defined(__ANDROID__) || __ANDROID_API__ >= 30)
    struct statx sx;
    if (statx(fd, "", AT_EMPTY_PATH, STATX_DIOALIGN, &sx) == 0 && (sx.stx_mask & STATX_DIOALIGN) &&
        sx.stx_dio_mem_align) {
        passe_info(p, "alignement_direct", "memoire %u o, position %u o (statx)", sx.stx_dio_mem_align,
                   sx.stx_dio_offset_align);
        return;
    }
#endif
    (void)fd;
    passe_info(p, "alignement_direct", "non annonce par le systeme ; tampons alignes sur 2 Mio, blocs de 1 Mio");
}

static void statut_direct(passe_t *p, int direct, double cache)
{
    if (direct && sb_repli_direct) {
        passe_info(p, "acces_direct", "acces direct accepte puis refuse par le systeme de fichiers (EINVAL) : "
                                      "mesure a travers le cache du systeme");
        return;
    }
    if (!direct)
        passe_info(p, "acces_direct", "acces direct indisponible : mesure a travers le cache du systeme");
    else if (cache >= 0 && cache < 0.01)
        passe_info(p, "acces_direct", "acces direct confirme (%.2f %% du fichier en cache apres mesure)", cache * 100);
    else if (cache >= 0)
        passe_info(p, "acces_direct", "acces direct demande mais %.1f %% du fichier en cache : non confirme",
                   cache * 100);
    else
        passe_info(p, "acces_direct", "acces direct demande, verification impossible (mincore)");
}

/* Écrit le fichier séquentiel ; temps de la boucle d'écriture et du vidage. */
static int ecrire_seq(const char *chemin, double *t_ecr, double *t_sync, int *direct, passe_t *p)
{
    unlink(chemin);
    int fd = ouvrir(chemin, O_WRONLY | O_CREAT | O_TRUNC, direct);
    if (fd < 0) return errno;
    if (p) info_alignement(p, fd);
    double t0 = maintenant();
    for (uint64_t b = 0; b < SEQ_BLOCS; b++) {
        if (ecrire_tout(fd, bloc_pour(b), BLOC) != 0) {
            int e = errno;
            close(fd);
            unlink(chemin);
            return e;
        }
    }
    double t1 = maintenant();
    if (fsync(fd) != 0) {
        int e = errno;
        close(fd);
        return e;
    }
    double t2 = maintenant();
    close(fd);
    *t_ecr = t1 - t0;
    *t_sync = t2 - t1;
    return 0;
}

static int verifier_espace(const char *dossier, double besoin, passe_t *d)
{
    double libre = espace_libre(dossier);
    if (libre >= 0 && libre < besoin) {
        passe_echec(d, STATUT_ECHEC, "echec : espace insuffisant dans %s (%.1f Gio libres, %.1f Gio requis)",
                    dossier, libre / GIO, besoin / GIO);
        return -1;
    }
    return 0;
}

static int fichier_seq_pret(void)
{
    struct stat st;
    return chemin_seq[0] && stat(chemin_seq, &st) == 0 && (uint64_t)st.st_size == SEQ_OCTETS;
}

static int setup_seq(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    (void)t; (void)etat;
    if (preparer_pool() != 0) {
        passe_echec(d, STATUT_ECHEC, "echec : memoire insuffisante (64 Mio)");
        return -1;
    }
    snprintf(chemin_seq, sizeof chemin_seq, "%s/subench-sequentiel.bin", c->dossier);
    if (fichier_seq_pret()) return 0;
    if (verifier_espace(c->dossier, (double)SEQ_OCTETS + GIO, d) != 0) return -1;
    return 0;
}

/* ---------------------------------------------------------------- écriture séquentielle */
static void run_seq_ecriture(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    (void)t; (void)c; (void)etat;
    double t_ecr, t_sync;
    int direct;
    int e = ecrire_seq(chemin_seq, &t_ecr, &t_sync, &direct, p);
    if (e) {
        passe_echec(p, STATUT_ECHEC, "echec : ecriture impossible (%s)", strerror(e));
        return;
    }
    double cache = part_en_cache(chemin_seq, SEQ_OCTETS);
    statut_direct(p, direct, cache);
    metrique(p, "debit_sync", "Debit d'ecriture synchronise", "Mo/s", 1, SEQ_OCTETS / (t_ecr + t_sync) / 1e6);
    metrique(p, "debit_soumis", "Debit d'ecriture soumis au systeme", "Mo/s", 1, SEQ_OCTETS / t_ecr / 1e6);
    metrique(p, "temps_vidage", "Temps de vidage final (fsync)", "s", 0, t_sync);
    metrique(p, "temps", "Temps total", "s", 0, t_ecr + t_sync);
    struct stat st;
    p->valide = stat(chemin_seq, &st) == 0 && (uint64_t)st.st_size == SEQ_OCTETS;
    snprintf(p->validation, sizeof p->validation,
             "%s : %llu octets ecrits et synchronises ; contenu verifie par le test de lecture",
             p->valide ? "conforme" : "NON CONFORME", (unsigned long long)SEQ_OCTETS);
    passe_info(p, "rappel", "le SSD peut encore garder des donnees dans sa memoire interne apres fsync");
}

/* ---------------------------------------------------------------- lecture séquentielle */
static int lire_seq(int verifier_sha, uint8_t sha[32], double *t_lecture, int *direct, double *cache_avant,
                    int *conforme, passe_t *p)
{
    vider_cache(chemin_seq);
    *cache_avant = part_en_cache(chemin_seq, SEQ_OCTETS);
    int fd = ouvrir(chemin_seq, O_RDONLY, direct);
    if (fd < 0) return errno;
    uint8_t *buf = alloc_alignee(BLOC, 2 * MIO);
    sha256_t s;
    sha256_init(&s);
    *conforme = 1;
    double cumul = 0;
    double t0 = maintenant();
    for (uint64_t b = 0; b < SEQ_BLOCS; b++) {
        double a = maintenant();
        if (lire_tout(fd, buf, BLOC) != 0) {
            int e = errno ? errno : EIO;
            close(fd);
            libere_alignee(buf);
            return e;
        }
        if (verifier_sha) {
            sha256_maj(&s, buf, BLOC);      /* fait partie de la mesure */
        } else {
            cumul += maintenant() - a;     /* seule la lecture est chronométrée */
            if (!bloc_conforme(buf, b)) *conforme = 0;
        }
    }
    double t1 = maintenant();
    close(fd);
    libere_alignee(buf);
    if (verifier_sha) {
        sha256_fin(&s, sha);
        *t_lecture = t1 - t0;
    } else {
        *t_lecture = cumul;
    }
    (void)p;
    return 0;
}

static int assurer_fichier_seq(passe_t *p)
{
    if (fichier_seq_pret()) return 0;
    double a, b;
    int direct;
    int e = ecrire_seq(chemin_seq, &a, &b, &direct, NULL);
    if (e) passe_echec(p, STATUT_ECHEC, "echec : creation du fichier impossible (%s)", strerror(e));
    return e;
}

static void run_seq_lecture(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    (void)t; (void)c; (void)etat;
    if (assurer_fichier_seq(p)) return;
    double t_lec, cache_avant;
    int direct, conforme;
    int e = lire_seq(0, NULL, &t_lec, &direct, &cache_avant, &conforme, p);
    if (e) {
        passe_echec(p, STATUT_ECHEC, "echec : lecture impossible (%s)", strerror(e));
        return;
    }
    if (!direct)
        passe_info(p, "acces_direct", "acces direct indisponible : cache vide avant mesure (%.1f %% restant), "
                   "lecture a travers le cache du systeme", cache_avant * 100);
    else
        passe_info(p, "acces_direct", "acces direct, %.2f %% du fichier en cache avant mesure", cache_avant * 100);
    metrique(p, "debit", "Debit de lecture", "Mo/s", 1, SEQ_OCTETS / t_lec / 1e6);
    metrique(p, "temps", "Temps de lecture", "s", 0, t_lec);
    p->valide = conforme;
    snprintf(p->validation, sizeof p->validation, "%s : les %llu blocs relus sont identiques a ceux ecrits",
             conforme ? "conforme" : "NON CONFORME", (unsigned long long)SEQ_BLOCS);
}

/* ---------------------------------------------------------------- checksum depuis le disque */
static void run_checksum_disque(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    (void)t; (void)etat;
    if (assurer_fichier_seq(p)) return;
    uint8_t sha[32];
    double t_tot, cache_avant;
    int direct, conforme;
    int e = lire_seq(1, sha, &t_tot, &direct, &cache_avant, &conforme, p);
    if (e) {
        passe_echec(p, STATUT_ECHEC, "echec : lecture impossible (%s)", strerror(e));
        return;
    }
    char hex[65];
    sha256_hex(sha, hex);
    metrique(p, "temps", "Temps de verification", "s", 0, t_tot);
    metrique(p, "debit", "Debit de verification", "Mo/s", 1, SEQ_OCTETS / t_tot / 1e6);
    int t1, t2;
    double lec = c->resultat_precedent("sto.lecture", "debit", &t1);        /* Mo/s */
    double cpu = c->resultat_precedent("hash.sha256", "debit", &t2);        /* Go/s */
    if (t1 && t2 && lec > 0 && cpu > 0) {
        double t_disque = SEQ_OCTETS / (lec * 1e6), t_cpu = SEQ_OCTETS / (cpu * 1e9);
        passe_info(p, "goulot", "%s (lecture seule %.1f s, SHA-256 seul %.1f s, ensemble %.1f s)",
                   t_disque > t_cpu ? "le disque" : "le CPU", t_disque, t_cpu, t_tot);
    } else {
        passe_info(p, "goulot", "indetermine : lancer aussi sto.lecture et hash.sha256");
    }
    p->valide = strcmp(hex, REF_SHA_FICHIER) == 0;
    snprintf(p->validation, sizeof p->validation, "%s : SHA-256 %.16s..., attendu %.16s...",
             p->valide ? "conforme" : "NON CONFORME", hex, REF_SHA_FICHIER);
}

/* ---------------------------------------------------------------- petits fichiers */
typedef struct { uint64_t empreintes[PETITS_NB]; uint8_t *lus; } petits_t;

static int setup_petits(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    (void)t;
    if (verifier_espace(c->dossier, (double)PETITS_NB * 8192 + GIO, d) != 0) return -1;
    snprintf(dossier_petits, sizeof dossier_petits, "%s/subench-petits", c->dossier);
    petits_t *s = calloc(1, sizeof *s);
    s->lus = malloc((size_t)PETITS_NB * PETITS_TAILLE);
    *etat = s;
    return 0;
}

static void contenu_petit(int i, uint8_t *buf)
{
    rng_t r;
    rng_init(&r, SUBENCH_GRAINE ^ (0x50E717ULL + (uint64_t)i));
    rng_remplir(&r, buf, PETITS_TAILLE);
}

static void run_petits(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    (void)t; (void)c;
    petits_t *s = etat;
    char ch[1300];
    rmdir(dossier_petits);
    if (mkdir(dossier_petits, 0755) != 0 && errno != EEXIST) {
        passe_echec(p, STATUT_ECHEC, "echec : creation du dossier impossible (%s)", strerror(errno));
        return;
    }
    /* contenus et empreintes préparés hors mesure */
    uint8_t *contenus = malloc((size_t)PETITS_NB * PETITS_TAILLE);
    for (int i = 0; i < PETITS_NB; i++) {
        contenu_petit(i, contenus + (size_t)i * PETITS_TAILLE);
        s->empreintes[i] = xxh64(contenus + (size_t)i * PETITS_TAILLE, PETITS_TAILLE, 0);
    }
    int dfd = open(dossier_petits, O_RDONLY | O_DIRECTORY);

    double t0 = maintenant();
    for (int i = 0; i < PETITS_NB; i++) {
        snprintf(ch, sizeof ch, "%s/f%05d.bin", dossier_petits, i);
        int fd = open(ch, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd < 0 || ecrire_tout(fd, contenus + (size_t)i * PETITS_TAILLE, PETITS_TAILLE) != 0) {
            passe_echec(p, STATUT_ECHEC, "echec : ecriture du fichier %d impossible (%s)", i, strerror(errno));
            if (fd >= 0) close(fd);
            free(contenus);
            close(dfd);
            return;
        }
        close(fd);
    }
    sb_syncfs(dfd);
    double t_creation = maintenant() - t0;

    for (int i = 0; i < PETITS_NB; i++) {        /* cache vidé hors mesure */
        snprintf(ch, sizeof ch, "%s/f%05d.bin", dossier_petits, i);
        vider_cache(ch);
    }
    t0 = maintenant();
    for (int i = 0; i < PETITS_NB; i++) {
        snprintf(ch, sizeof ch, "%s/f%05d.bin", dossier_petits, i);
        int fd = open(ch, O_RDONLY);
        if (fd < 0 || lire_tout(fd, s->lus + (size_t)i * PETITS_TAILLE, PETITS_TAILLE) != 0) {
            passe_echec(p, STATUT_ECHEC, "echec : lecture du fichier %d impossible", i);
            if (fd >= 0) close(fd);
            free(contenus);
            close(dfd);
            return;
        }
        close(fd);
    }
    double t_lecture = maintenant() - t0;

    t0 = maintenant();
    for (int i = 0; i < PETITS_NB; i++) {
        snprintf(ch, sizeof ch, "%s/f%05d.bin", dossier_petits, i);
        unlink(ch);
    }
    sb_syncfs(dfd);
    double t_suppr = maintenant() - t0;
    close(dfd);
    rmdir(dossier_petits);

    int ok = 1;
    for (int i = 0; i < PETITS_NB && ok; i++)
        if (xxh64(s->lus + (size_t)i * PETITS_TAILLE, PETITS_TAILLE, 0) != s->empreintes[i]) ok = 0;
    free(contenus);
    metrique(p, "temps_total", "Temps total (creation + lecture + suppression)", "s", 0,
             t_creation + t_lecture + t_suppr);
    metrique(p, "temps_creation", "Creation de 10 000 fichiers + synchronisation", "s", 0, t_creation);
    metrique(p, "temps_lecture", "Lecture des 10 000 fichiers (cache vide)", "s", 0, t_lecture);
    metrique(p, "temps_suppression", "Suppression + synchronisation", "s", 0, t_suppr);
    p->valide = ok;
    snprintf(p->validation, sizeof p->validation, "%s : empreinte xxHash64 de chaque fichier relu",
             ok ? "conforme" : "NON CONFORME");
    passe_info(p, "cache", "cache de chaque fichier vide par posix_fadvise(DONTNEED) avant la lecture");
}

static void teardown_petits(const test_def *t, contexte_t *c, void *etat)
{
    (void)t; (void)c;
    petits_t *s = etat;
    if (!s) return;
    free(s->lus);
    free(s);
}

/* ---------------------------------------------------------------- cache rapide du SSD */
static int setup_cache(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    (void)t; (void)etat;
    if (preparer_pool() != 0) {
        passe_echec(d, STATUT_ECHEC, "echec : memoire insuffisante (64 Mio)");
        return -1;
    }
    snprintf(chemin_cache, sizeof chemin_cache, "%s/subench-cache.bin", c->dossier);
    return verifier_espace(c->dossier, (double)CACHE_OCTETS + GIO, d);
}

static void run_cache(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    (void)t; (void)c; (void)etat;
    int direct;
    unlink(chemin_cache);
    int fd = ouvrir(chemin_cache, O_WRONLY | O_CREAT | O_TRUNC, &direct);
    if (fd < 0) {
        passe_echec(p, STATUT_ECHEC, "echec : creation impossible (%s)", strerror(errno));
        return;
    }
    serie_t *s = serie_nouvelle(p, "debit_ssd", "Debit d'ecriture seconde par seconde", "s", "Mo/s");
    uint64_t nb = CACHE_OCTETS / BLOC, avant = 0;
    double t0 = maintenant(), t_prec = t0;
    double debits[4096];
    double gio_a[4096];
    int k = 0;
    for (uint64_t b = 0; b < nb; b++) {
        if (ecrire_tout(fd, bloc_pour(b), BLOC) != 0) {
            int e = errno;
            close(fd);
            unlink(chemin_cache);
            passe_echec(p, STATUT_ECHEC, "echec : ecriture impossible (%s)", strerror(e));
            return;
        }
        double tn = maintenant();
        if (tn - t_prec >= 1.0 || b == nb - 1) {
            double d = (double)(b + 1 - avant) * BLOC / (tn - t_prec) / 1e6;
            if (k < 4096) {
                debits[k] = d;
                gio_a[k] = (double)(b + 1) * BLOC / GIO;
                k++;
            }
            serie_point(s, tn - t0, d);
            avant = b + 1;
            t_prec = tn;
        }
    }
    double t_ecr = maintenant() - t0;
    fsync(fd);
    double t_tot = maintenant() - t0;
    close(fd);
    unlink(chemin_cache);

    /* chute : 3 secondes consécutives sous 50 % du débit des 3 premières secondes */
    double base = mediane(debits, k < 3 ? k : 3);
    int chute = -1;
    for (int i = 3; i + 2 < k; i++)
        if (debits[i] < base * 0.5 && debits[i + 1] < base * 0.5 && debits[i + 2] < base * 0.5) {
            chute = i;
            break;
        }
    metrique(p, "debit_initial", "Debit des 3 premieres secondes (mediane)", "Mo/s", 1, base);
    if (chute >= 0) {
        metrique(p, "volume_avant_chute", "Volume ecrit avant la chute", "Gio", 1, chute > 0 ? gio_a[chute - 1] : 0);
        metrique(p, "debit_apres_chute", "Debit apres la chute (mediane)", "Mo/s", 1,
                 mediane(debits + chute, (k - chute) > 12 ? 12 : (k - chute)));
        passe_info(p, "conclusion", "le cache rapide sature apres %.1f Gio ecrits", chute > 0 ? gio_a[chute - 1] : 0.0);
    } else {
        passe_info(p, "conclusion", "pas de chute avant 20 Gio : le cache rapide n'a pas sature");
    }
    metrique(p, "debit_moyen", "Debit moyen sur 20 Gio (synchronise)", "Mo/s", 1, CACHE_OCTETS / t_tot / 1e6);
    metrique(p, "temps", "Temps total", "s", 0, t_tot);
    (void)t_ecr;
    statut_direct(p, direct, -1);
    p->valide = 1;
    snprintf(p->validation, sizeof p->validation, "conforme : 20 Gio ecrits sans erreur");
}

/* ---------------------------------------------------------------- catalogue */
#define CH_SEQ "Fichier de 3 814 Mio (3 999 268 864 octets, sous la limite de 4 Gio de certains systemes de " \
               "fichiers) dans le dossier de test, ecrit par blocs de 1 Mio contenant des donnees pseudo-" \
               "aleatoires (reserve de 64 Mio generee par graine, chaque bloc marque par son numero). Acces " \
               "direct tente (O_DIRECT) puis verifie ; synchronisation finale (fsync) mesuree a part."
#define CH_LEC "Relecture complete du meme fichier par blocs de 1 Mio, apres vidage du cache du systeme " \
               "(posix_fadvise), en acces direct si possible. Seuls les appels de lecture sont chronometres."
#define CH_SUM "SHA-256 du fichier de 3 814 Mio lu sur le support par blocs de 1 Mio (acces direct si possible, " \
               "cache vide avant), lecture et calcul enchaines dans un seul thread."
#define CH_PETITS "10 000 fichiers de 4 096 octets aux contenus distincts (graine par fichier), dans un dossier " \
                  "vide : creation puis synchronisation (syncfs), lecture apres vidage du cache de chaque " \
                  "fichier, suppression puis synchronisation. Trois temps mesures a part."
#define CH_CACHE "Ecriture continue de 20 Gio par blocs de 1 Mio (acces direct si possible), debit releve " \
                 "chaque seconde. Une seule passe : c'est une courbe."

const test_def TESTS_STOCKAGE[] = {
    {"sto.ecriture", "Ecriture sequentielle d'un gros fichier", "Stockage", "Chrono", CH_SEQ,
     "Debit synchronise et debit soumis (Mo/s, 10^6 octets/s), temps de vidage",
     "Exacte : taille ecrite ; contenu relu et compare par le test de lecture",
     "Stockage, controleur, systeme de fichiers, chiffrement du disque, cache rapide du SSD",
     PROFIL_EXPRESS | PROFIL_STANDARD, 3, 1, 0, setup_seq, run_seq_ecriture, NULL},
    {"sto.lecture", "Lecture sequentielle d'un gros fichier", "Stockage", "Chrono", CH_LEC, "Debit (Mo/s)",
     "Exacte : chaque bloc relu identique a celui ecrit", "Stockage, lien PCIe ou SATA, systeme de fichiers",
     PROFIL_EXPRESS | PROFIL_STANDARD, 3, 1, 0, setup_seq, run_seq_lecture, NULL},
    {"sto.petits", "Petits fichiers", "Stockage", "Chrono", CH_PETITS,
     "Secondes separees : creation, lecture, suppression", "Exacte : empreinte de chaque fichier relu",
     "Surtout le systeme de fichiers (metadonnees) et la latence du stockage", PROFIL_STANDARD, 3, 1, 0,
     setup_petits, run_petits, teardown_petits},
    {"sto.cache_ssd", "Cache rapide du SSD", "Stockage", "Courbe", CH_CACHE,
     "Debit chaque seconde, moment de la chute, debit apres la chute",
     "Exacte : 20 Gio ecrits sans erreur", "Taille du cache rapide (SLC) du SSD, espace libre, temperature",
     PROFIL_STANDARD, 1, 1, 0, setup_cache, run_cache, NULL},
    {0}};

/* Placé avec les tests du quotidien : il a besoin du débit SHA-256 en mémoire. */
const test_def TEST_CHECKSUM_DISQUE = {
    "sto.checksum_disque", "Checksum d'un fichier depuis le disque", "Quotidien", "Chrono", CH_SUM,
    "Temps et debit de verification ; goulot (disque ou CPU) deduit des tests de lecture et de SHA-256",
    "Exacte : SHA-256 du fichier", "Le plus lent du stockage et du calcul SHA-256",
    PROFIL_STANDARD, 3, 1, 0, setup_seq, run_checksum_disque, NULL};

/* Pour tools/references.c : SHA-256 attendu du fichier séquentiel. */
void stockage_reference_sha(char out[65]);
void stockage_reference_sha(char out[65])
{
    uint8_t d[32];
    sha256_t s;
    preparer_pool();
    sha256_init(&s);
    for (uint64_t b = 0; b < SEQ_BLOCS; b++) sha256_maj(&s, bloc_pour(b), BLOC);
    sha256_fin(&s, d);
    sha256_hex(d, out);
}

/* ---------------------------------------------------------------- endurance du SSD */
#define ENDU_OCTETS   (20ULL * GIO)
#define ENDU_DUREE    600
#define ENDU_ECRIT_S  60
#define ENDU_LIT_S    30

static double lire_temp(const char *chemin)
{
    if (!chemin[0]) return -1;
    FILE *f = fopen(chemin, "r");
    if (!f) return -1;
    char b[32];
    double v = -1;
    if (fgets(b, sizeof b, f)) v = atof(b) / 1000.0;
    fclose(f);
    return v;
}

static int setup_endu(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    (void)t; (void)etat;
    if (preparer_pool() != 0) {
        passe_echec(d, STATUT_ECHEC, "echec : memoire insuffisante (64 Mio)");
        return -1;
    }
    snprintf(chemin_endu, sizeof chemin_endu, "%s/subench-endurance.bin", c->dossier);
    return verifier_espace(c->dossier, (double)ENDU_OCTETS + GIO, d);
}

static void run_endu(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    (void)t; (void)etat;
    int direct;
    unlink(chemin_endu);
    int fd = ouvrir(chemin_endu, O_RDWR | O_CREAT | O_TRUNC, &direct);
    if (fd < 0) {
        passe_echec(p, STATUT_ECHEC, "echec : creation impossible (%s)", strerror(errno));
        return;
    }
    uint8_t *lu = alloc_alignee(BLOC, 2 * MIO);
    uint64_t nb = ENDU_OCTETS / BLOC, pos_e = 0, pos_l = 0, ecrits = 0, max_ecrit = 0;

    /* prétest : 10 s d'écriture pour estimer le volume */
    double t0 = maintenant();
    while (maintenant() - t0 < 10.0 && pos_e < nb) {
        if (pwrite_direct(fd, bloc_pour(pos_e), BLOC, (off_t)(pos_e * BLOC)) != 0) break;
        pos_e++;
    }
    fsync(fd);
    double debit_pre = (double)pos_e * BLOC / (maintenant() - t0) / 1e6;
    ecrits = pos_e;
    max_ecrit = pos_e;
    double estime = debit_pre * 1e6 * (ENDU_DUREE * (double)ENDU_ECRIT_S / (ENDU_ECRIT_S + ENDU_LIT_S)) / 1e9;
    printf("  Pretest : %.0f Mo/s en ecriture -> volume ecrit estime sur 10 min : environ %.0f Go\n", debit_pre, estime);
    printf("  (volume estime = debit mesure x 400 s d'ecriture ; les phases de lecture n'usent pas le SSD)\n");
    if (!c->oui && isatty(0)) {
        printf("  Continuer ? [o/N] ");
        fflush(stdout);
        char rep[8] = "";
        if (!fgets(rep, sizeof rep, stdin) || (rep[0] != 'o' && rep[0] != 'O')) {
            close(fd);
            unlink(chemin_endu);
            libere_alignee(lu);
            passe_echec(p, STATUT_NON_DISPONIBLE, "annule par l'utilisateur avant l'endurance");
            return;
        }
    }

    serie_t *s_deb = serie_nouvelle(p, "debit_endurance", "Debit chaque seconde (ecriture puis lecture)", "s", "Mo/s");
    serie_t *s_ecr = serie_nouvelle(p, "ecriture_seule", "Debit d'ecriture chaque seconde", "s", "Mo/s");
    serie_t *s_tmp = serie_nouvelle(p, "temperature_ssd", "Temperature du SSD", "s", "C");
    double *debits_e = calloc(ENDU_DUREE + 2, sizeof(double)), lect_somme = 0, tmax = -1;
    int ne = 0, nl = 0, erreur = 0;
    t0 = maintenant();
    double t_prec = t0;
    uint64_t compte = 0;
    for (int sec = 1; sec <= ENDU_DUREE && !erreur; ) {
        int en_ecriture = ((sec - 1) % (ENDU_ECRIT_S + ENDU_LIT_S)) < ENDU_ECRIT_S;
        if (en_ecriture) {
            if (pwrite_direct(fd, bloc_pour(pos_e), BLOC, (off_t)(pos_e * BLOC)) != 0) erreur = errno ? errno : EIO;
            pos_e = (pos_e + 1) % nb;
            ecrits++;
            if (ecrits >= nb) max_ecrit = nb;
            else if (pos_e > max_ecrit) max_ecrit = pos_e;
        } else {
            uint64_t zone = max_ecrit ? max_ecrit : 1;
            if (pread_direct(fd, lu, BLOC, (off_t)((pos_l % zone) * BLOC)) != 0) erreur = errno ? errno : EIO;
            pos_l++;
        }
        compte++;
        double tn = maintenant();
        if (tn - t0 >= sec) {
            if (en_ecriture && ((sec % (ENDU_ECRIT_S + ENDU_LIT_S)) == ENDU_ECRIT_S)) fsync(fd);
            double d = (double)compte * BLOC / (tn - t_prec) / 1e6;
            double te = lire_temp(c->disque_temp);
            serie_point(s_deb, sec, d);
            if (en_ecriture) {
                serie_point(s_ecr, sec, d);
                debits_e[ne++] = d;
            } else {
                lect_somme += d;
                nl++;
            }
            if (te > 0) serie_point(s_tmp, sec, te);
            if (te > tmax) tmax = te;
            if (sec % 30 == 0) {
                printf("    %3d s : %s %.0f Mo/s", sec, en_ecriture ? "ecriture" : "lecture ", d);
                if (te > 0) printf(", %.0f C", te);
                printf("\n");
                fflush(stdout);
            }
            compte = 0;
            t_prec = tn;
            sec++;
        }
    }
    fsync(fd);
    close(fd);
    unlink(chemin_endu);
    libere_alignee(lu);
    if (erreur) {
        free(debits_e);
        passe_echec(p, STATUT_ECHEC, "echec : erreur d'entree-sortie (%s)", strerror(erreur));
        return;
    }
    int k = ne < 10 ? ne : 10;
    double debut = mediane(debits_e, ne < 3 ? ne : 3);
    double v_fin[MAX_PASSES * 4];
    for (int i = 0; i < k && i < MAX_PASSES * 4; i++) v_fin[i] = debits_e[ne - 1 - i];
    double fin = mediane(v_fin, k < MAX_PASSES * 4 ? k : MAX_PASSES * 4);
    metrique(p, "perte", "Perte en ecriture, debut contre fin", "%", 0, debut > 0 ? (debut - fin) / debut * 100 : 0);
    metrique(p, "debit_debut", "Ecriture au debut (mediane des 3 premieres secondes)", "Mo/s", 1, debut);
    metrique(p, "debit_fin", "Ecriture a la fin (mediane des dernieres secondes)", "Mo/s", 1, fin);
    metrique(p, "debit_lecture", "Lecture moyenne", "Mo/s", 1, nl ? lect_somme / nl : 0);
    metrique(p, "temp_max", "Temperature maximale du SSD", "C", 0, tmax);
    metrique(p, "volume_ecrit", "Volume ecrit (pretest compris)", "Go", 0, (double)ecrits * BLOC / 1e9);
    p->valide = 1;
    snprintf(p->validation, sizeof p->validation, "conforme : 10 min sans erreur d'entree-sortie");
    statut_direct(p, direct, -1);
    passe_info(p, "capteur", "%s", c->disque_temp[0] ? c->disque_temp : "pas de capteur de temperature lisible pour ce disque");
    free(debits_e);
}

#define CH_ENDU "Profil separe, jamais lance par defaut. Pretest de 10 s pour estimer le volume ecrit, puis " \
                "confirmation. 10 minutes : cycles de 60 s d'ecriture (fichier de 20 Gio reecrit en boucle, blocs " \
                "de 1 Mio, acces direct si possible) et 30 s de lecture continue (qui chauffe le controleur sans " \
                "user le SSD). Debit et temperature du SSD releves chaque seconde."

const test_def TESTS_SSD[] = {
    {"sto.endurance", "Endurance du SSD", "Stockage", "Courbe", CH_ENDU,
     "Debit chaque seconde, perte en ecriture entre debut et fin, temperature maximale, volume ecrit",
     "Exacte : 10 min sans erreur d'entree-sortie", "Refroidissement du SSD (dissipateur), cache rapide, throttle "
     "thermique du controleur", PROFIL_SSD, 1, 1, 0, setup_endu, run_endu, NULL},
    {0}};
