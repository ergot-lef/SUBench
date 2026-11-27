/* SUBench — famille « Calcul » (section 4.1 du cahier des charges).
 * Compilé sans vectorisation automatique : c'est l'implémentation de référence.
 * Licence MIT. */
#include "subench.h"
#include "references.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* ================================================================ chaînes d'additions */
#define K_CHAINE 0x9E3779B97F4A7C15ULL
#define N_CHAINE 1000000000ULL

static volatile uint64_t n_volatil = N_CHAINE;   /* empêche le calcul à la compilation */

uint64_t calcul_chaine(uint64_t n, uint64_t x)
{
    for (uint64_t i = 0; i < n; i++)
        x += (x >> 3) ^ K_CHAINE;
    return x;
}

void calcul_independantes(uint64_t n, uint64_t a[4])
{
    uint64_t a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
    for (uint64_t i = 0; i < n; i++) {
        a0 += (a0 >> 3) ^ 0x9E3779B97F4A7C15ULL;
        a1 += (a1 >> 3) ^ 0xBF58476D1CE4E5B9ULL;
        a2 += (a2 >> 3) ^ 0x94D049BB133111EBULL;
        a3 += (a3 >> 3) ^ 0xD6E8FEB86659FD93ULL;
    }
    a[0] = a0; a[1] = a1; a[2] = a2; a[3] = a3;
}

uint64_t empreinte_independantes(const uint64_t a[4])
{
    return xxh64(a, 4 * sizeof(uint64_t), 0);
}

typedef struct {
    int indep;
    uint64_t res[1024];
} arg_chaine_t;

static void corps_chaine(int idx, void *arg)
{
    arg_chaine_t *a = arg;
    uint64_t n = n_volatil;
    if (a->indep) {
        uint64_t v[4] = {1, 2, 3, 4};
        calcul_independantes(n, v);
        a->res[idx] = empreinte_independantes(v);
    } else {
        a->res[idx] = calcul_chaine(n, 1);
    }
}

static void run_chaine(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    (void)etat;
    int n = threads_test(t, c);
    if (n > 1024) n = 1024;
    arg_chaine_t *a = calloc(1, sizeof *a);
    a->indep = t->arg;
    double t0 = maintenant();
    lancer_threads(n, cpus_test(t, c), corps_chaine, a, p);
    double dt = maintenant() - t0;
    uint64_t attendu = t->arg ? REF_INDEPENDANTES : REF_CHAINE;
    int ok = 1;
    for (int i = 0; i < n; i++)
        if (a->res[i] != attendu) ok = 0;
    double ops = (double)N_CHAINE * (t->arg ? 4.0 : 1.0) * n;
    metrique(p, "temps", "Temps", "s", 0, dt);
    metrique(p, "debit", "Operations par seconde (tous threads)", "Gop/s", 1, ops / dt / 1e9);
    p->valide = ok;
    snprintf(p->validation, sizeof p->validation, "%s : resultat %016llx, attendu %016llx (%d thread(s))",
             ok ? "conforme" : "NON CONFORME", (unsigned long long)a->res[0], (unsigned long long)attendu, n);
    free(a);
}

/* Exécute la chaîne (indep = 0) ou les additions indépendantes (indep = 1) sur n
 * threads fixés ; retourne le temps et vérifie chaque résultat. Sert aussi aux tests SMT. */
double chaine_parallele(int indep, int n, const int *cpus, passe_t *p, int *ok)
{
    if (n > 1024) n = 1024;
    arg_chaine_t *a = calloc(1, sizeof *a);
    a->indep = indep;
    double t0 = maintenant();
    lancer_threads(n, cpus, corps_chaine, a, p);
    double dt = maintenant() - t0;
    uint64_t attendu = indep ? REF_INDEPENDANTES : REF_CHAINE;
    *ok = 1;
    for (int i = 0; i < n; i++)
        if (a->res[i] != attendu) *ok = 0;
    free(a);
    return dt;
}

/* ================================================================ crible d'Ératosthène */
#define SEG_OCTETS (256 * 1024)              /* un octet par nombre impair */
#define SEG_PLAGE  (2ULL * SEG_OCTETS)        /* 524 288 entiers par bloc */
#define CRIBLE_LIMITE 1000000000ULL
#define BASE_MAX (1u << 20)                   /* nombres premiers de base jusqu'à 2^20 */

static uint32_t *premiers_base = NULL;
static int nb_base = 0;

static void preparer_base(void)
{
    if (premiers_base) return;
    uint8_t *c = calloc(BASE_MAX + 1, 1);
    premiers_base = malloc(sizeof(uint32_t) * 90000);
    for (uint32_t i = 3; (uint64_t)i * i <= BASE_MAX; i += 2)
        if (!c[i])
            for (uint32_t j = i * i; j <= BASE_MAX; j += 2 * i) c[j] = 1;
    for (uint32_t i = 3; i <= BASE_MAX; i += 2)
        if (!c[i]) premiers_base[nb_base++] = i;
    free(c);
}

/* Compte les premiers dans [lo, hi) ; lo multiple de SEG_PLAGE. */
static uint64_t crible_bloc(uint64_t lo, uint64_t hi, uint8_t *buf)
{
    uint64_t nimp = (hi - lo) / 2;          /* impairs lo+1, lo+3, … < hi */
    memset(buf, 1, nimp);
    for (int k = 0; k < nb_base; k++) {
        uint64_t pr = premiers_base[k];
        if (pr * pr >= hi) break;
        uint64_t debut = pr * pr;
        if (debut < lo) {
            debut = ((lo + pr - 1) / pr) * pr;
            if ((debut & 1) == 0) debut += pr;
        }
        for (uint64_t m = debut; m < hi; m += 2 * pr)
            buf[(m - lo - 1) / 2] = 0;
    }
    uint64_t n = 0;
    for (uint64_t i = 0; i < nimp; i++) n += buf[i];
    if (lo == 0) n = n - 1 + 1;              /* retire 1 (pas premier), ajoute 2 */
    return n;
}

/* Miller-Rabin déterministe pour n < 3,3·10^24 avec ces bases : sert à contre-vérifier. */
static uint64_t mulmod(uint64_t a, uint64_t b, uint64_t m)
{
#if defined(__SIZEOF_INT128__)
    return (uint64_t)((unsigned __int128)a * b % m);
#else
    uint64_t r = 0;
    a %= m;
    while (b) {
        if (b & 1) r = (r + a >= m || r + a < r) ? r + a - m : r + a;
        a = (a >= m - a) ? a - (m - a) : a + a;
        b >>= 1;
    }
    return r;
#endif
}

static uint64_t powmod(uint64_t a, uint64_t e, uint64_t m)
{
    uint64_t r = 1;
    a %= m;
    while (e) {
        if (e & 1) r = mulmod(r, a, m);
        a = mulmod(a, a, m);
        e >>= 1;
    }
    return r;
}

static int est_premier(uint64_t n)
{
    if (n < 2) return 0;
    static const uint64_t petits[] = {2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37};
    for (int i = 0; i < 12; i++) {
        if (n == petits[i]) return 1;
        if (n % petits[i] == 0) return 0;
    }
    uint64_t d = n - 1;
    int s = 0;
    while ((d & 1) == 0) { d >>= 1; s++; }
    for (int i = 0; i < 12; i++) {
        uint64_t x = powmod(petits[i], d, n);
        if (x == 1 || x == n - 1) continue;
        int temoin = 1;
        for (int r = 1; r < s; r++) {
            x = mulmod(x, x, n);
            if (x == n - 1) { temoin = 0; break; }
        }
        if (temoin) return 0;
    }
    return 1;
}

static uint64_t compter_miller_rabin(uint64_t lo, uint64_t hi)
{
    uint64_t n = 0;
    for (uint64_t x = lo; x < hi; x++)
        if ((x & 1 || x == 2) && est_premier(x)) n++;
    return n;
}

typedef struct {
    atomic_ullong suivant;
    atomic_ullong total;
    uint64_t nb_blocs, limite;
} arg_crible_t;

static void corps_crible(int idx, void *arg)
{
    (void)idx;
    arg_crible_t *a = arg;
    uint8_t *buf = alloc_alignee(SEG_OCTETS, 64);
    uint64_t local = 0;
    for (;;) {
        uint64_t s = atomic_fetch_add(&a->suivant, 1);
        if (s >= a->nb_blocs) break;
        uint64_t lo = s * SEG_PLAGE, hi = lo + SEG_PLAGE;
        if (hi > a->limite + 1) hi = a->limite + 1;
        local += crible_bloc(lo, hi, buf);
    }
    atomic_fetch_add(&a->total, local);
    libere_alignee(buf);
}

static int setup_crible(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    (void)t; (void)c; (void)etat; (void)d;
    preparer_base();
    return 0;
}

static void run_crible_chrono(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    (void)etat;
    arg_crible_t a;
    atomic_init(&a.suivant, 0);
    atomic_init(&a.total, 0);
    a.limite = CRIBLE_LIMITE;
    a.nb_blocs = (CRIBLE_LIMITE + 1 + SEG_PLAGE - 1) / SEG_PLAGE;
    int n = threads_test(t, c);
    double t0 = maintenant();
    lancer_threads(n, cpus_test(t, c), corps_crible, &a, p);
    double dt = maintenant() - t0;
    uint64_t tot = atomic_load(&a.total);
    metrique(p, "temps", "Temps", "s", 0, dt);
    metrique(p, "entiers_par_s", "Entiers couverts par seconde", "M/s", 1, (double)CRIBLE_LIMITE / dt / 1e6);
    metrique(p, "premiers", "Nombres premiers trouves", "", 1, (double)tot);
    p->valide = (tot == 50847534ULL);
    snprintf(p->validation, sizeof p->validation, "%s : %llu premiers jusqu'a 10^9, attendu 50 847 534",
             p->valide ? "conforme" : "NON CONFORME", (unsigned long long)tot);
}

/* Crible jusqu'à 10^9 sur n threads (blocs répartis dynamiquement). Sert à la montée en charge. */
double crible_parallele(int n, const int *cpus, passe_t *p, uint64_t *total)
{
    preparer_base();
    arg_crible_t a;
    atomic_init(&a.suivant, 0);
    atomic_init(&a.total, 0);
    a.limite = CRIBLE_LIMITE;
    a.nb_blocs = (CRIBLE_LIMITE + 1 + SEG_PLAGE - 1) / SEG_PLAGE;
    double t0 = maintenant();
    lancer_threads(n, cpus, corps_crible, &a, p);
    double dt = maintenant() - t0;
    *total = atomic_load(&a.total);
    return dt;
}

#define COMPTEUR_S 30.0

static void run_crible_compteur(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    (void)t; (void)etat;
    if (sys_fixer_cpu(c->cpu_un) == 0)
        snprintf(p->placement, sizeof p->placement, "place et respecte");
    else
        snprintf(p->placement, sizeof p->placement, "placement refuse par le systeme");
    snprintf(p->cpus_demandes, sizeof p->cpus_demandes, "%d", c->cpu_un);
    int cpu_debut = sys_cpu_courant();
    uint8_t *buf = alloc_alignee(SEG_OCTETS, 64);
    uint64_t *comptes = malloc(sizeof(uint64_t) * 1000000);
    uint64_t blocs = 0, total = 0;
    double t0 = maintenant(), t_dernier = 0;
    for (;;) {
        uint64_t lo = blocs * SEG_PLAGE;
        if ((double)lo + SEG_PLAGE > (double)BASE_MAX * BASE_MAX || blocs >= 1000000) break;
        uint64_t k = crible_bloc(lo, lo + SEG_PLAGE, buf);
        double t1 = maintenant() - t0;
        if (t1 > COMPTEUR_S) break;          /* bloc fini après l'échéance : ignoré */
        comptes[blocs++] = k;
        total += k;
        t_dernier = t1;
    }
    int cpu_fin = sys_cpu_courant();
    snprintf(p->cpus_utilises, sizeof p->cpus_utilises, "%d", cpu_fin);
    if (cpu_debut != cpu_fin) snprintf(p->placement, sizeof p->placement, "migre pendant le test");
    {   /* on rend la main à tous les CPU */
        cpu_set_t tous;
        CPU_ZERO(&tous);
        for (int i = 0; i < c->nb_cpus; i++) CPU_SET(c->cpus[i], &tous);
        sched_setaffinity(0, sizeof tous, &tous);
    }
    double couverts = (double)blocs * SEG_PLAGE;
    metrique(p, "entiers_par_s", "Entiers couverts par seconde", "M/s", 1,
             t_dernier > 0 ? couverts / t_dernier / 1e6 : 0);
    metrique(p, "blocs", "Blocs de 256 Kio termines", "", 1, (double)blocs);
    metrique(p, "plage", "Plage entierement terminee", "entiers", 1, couverts);
    metrique(p, "premiers", "Nombres premiers trouves", "", 1, (double)total);
    metrique(p, "temps_compte", "Temps des blocs comptes", "s", 0, t_dernier);

    /* contre-vérification : 3 blocs tirés au sort recomptés par Miller-Rabin */
    rng_t r;
    rng_init(&r, SUBENCH_GRAINE ^ 0xC1B1E);
    int ok = blocs > 0;
    char det[160] = "";
    size_t pos = 0;
    for (int i = 0; i < 3 && blocs > 0; i++) {
        uint64_t b = rng_borne(&r, blocs);
        uint64_t mr = compter_miller_rabin(b * SEG_PLAGE, (b + 1) * SEG_PLAGE);
        if (mr != comptes[b]) ok = 0;
        pos += (size_t)snprintf(det + pos, sizeof det - pos, "%sbloc %llu %s", i ? ", " : "",
                                (unsigned long long)b, mr == comptes[b] ? "ok" : "FAUX");
    }
    p->valide = ok;
    snprintf(p->validation, sizeof p->validation, "%s : 3 blocs recomptes par Miller-Rabin (%s)",
             ok ? "conforme" : "NON CONFORME", det);
    free(comptes);
    libere_alignee(buf);
}

/* ================================================================ système d'équations */
#define N_GAUSS 2000

typedef struct {
    double *a0, *b0, *a, *b, *x;
    int n;
    pthread_barrier_t barriere;
    int nb_threads;
} gauss_t;

static int setup_gauss(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    (void)t;
    int n = N_GAUSS;
    gauss_t *g = calloc(1, sizeof *g);
    size_t taille = (size_t)n * n * sizeof(double);
    g->n = n;
    g->a0 = alloc_alignee(taille, 64);
    g->a = alloc_alignee(taille, 64);
    g->b0 = malloc(n * sizeof(double));
    g->b = malloc(n * sizeof(double));
    g->x = malloc(n * sizeof(double));
    if (!g->a0 || !g->a || !g->b0 || !g->b || !g->x) {
        passe_echec(d, STATUT_ECHEC, "echec : memoire insuffisante (%zu Mio)", 2 * taille / MIO);
        return -1;
    }
    rng_t r;
    rng_init(&r, SUBENCH_GRAINE ^ 0x6A055);
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++)
            g->a0[(size_t)i * n + j] = rng_double(&r) * 2.0 - 1.0;
        g->a0[(size_t)i * n + i] += n;              /* diagonale dominante : jamais singulière */
    }
    for (int i = 0; i < n; i++) {
        double s = 0;
        for (int j = 0; j < n; j++)
            s += g->a0[(size_t)i * n + j] * (1.0 + (j % 7) * 0.125);
        g->b0[i] = s;
    }
    g->nb_threads = threads_test(t, c);
    *etat = g;
    return 0;
}

static void corps_gauss(int idx, void *arg)
{
    gauss_t *g = arg;
    int n = g->n, T = g->nb_threads;
    double *a = g->a, *b = g->b;
    for (int k = 0; k < n; k++) {
        if (idx == 0) {                     /* pivot partiel */
            int p = k;
            double mx = fabs(a[(size_t)k * n + k]);
            for (int i = k + 1; i < n; i++) {
                double v = fabs(a[(size_t)i * n + k]);
                if (v > mx) { mx = v; p = i; }
            }
            if (p != k) {
                for (int j = k; j < n; j++) {
                    double tmp = a[(size_t)k * n + j];
                    a[(size_t)k * n + j] = a[(size_t)p * n + j];
                    a[(size_t)p * n + j] = tmp;
                }
                double tb = b[k]; b[k] = b[p]; b[p] = tb;
            }
        }
        pthread_barrier_wait(&g->barriere);
        const double *pk = &a[(size_t)k * n];
        double piv = pk[k];
        for (int i = k + 1 + idx; i < n; i += T) {
            double *pi = &a[(size_t)i * n];
            double f = pi[k] / piv;
            pi[k] = 0.0;
            for (int j = k + 1; j < n; j++)
                pi[j] -= f * pk[j];
            b[i] -= f * b[k];
        }
        pthread_barrier_wait(&g->barriere);
    }
    if (idx == 0) {                         /* remontée */
        for (int i = n - 1; i >= 0; i--) {
            double s = b[i];
            for (int j = i + 1; j < n; j++) s -= a[(size_t)i * n + j] * g->x[j];
            g->x[i] = s / a[(size_t)i * n + i];
        }
    }
}

static void run_gauss(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    gauss_t *g = etat;
    int n = g->n;
    memcpy(g->a, g->a0, (size_t)n * n * sizeof(double));
    memcpy(g->b, g->b0, n * sizeof(double));
    pthread_barrier_init(&g->barriere, NULL, (unsigned)g->nb_threads);
    double t0 = maintenant();
    lancer_threads(g->nb_threads, cpus_test(t, c), corps_gauss, g, p);
    double dt = maintenant() - t0;
    pthread_barrier_destroy(&g->barriere);

    /* résidu relatif ||Ax-b|| / (||A|| ||x||), norme infinie */
    double rmax = 0, amax = 0, xmax = 0, emax = 0;
    for (int i = 0; i < n; i++) {
        double s = 0, ligne = 0;
        for (int j = 0; j < n; j++) {
            double v = g->a0[(size_t)i * n + j];
            s += v * g->x[j];
            ligne += fabs(v);
        }
        double r = fabs(s - g->b0[i]);
        if (r > rmax) rmax = r;
        if (ligne > amax) amax = ligne;
        if (fabs(g->x[i]) > xmax) xmax = fabs(g->x[i]);
        double e = fabs(g->x[i] - (1.0 + (i % 7) * 0.125));
        if (e > emax) emax = e;
    }
    double residu = rmax / (amax * xmax);
    metrique(p, "temps", "Temps de resolution", "s", 0, dt);
    metrique(p, "gflops", "Calcul a virgule", "Gflop/s", 1, (2.0 / 3.0 * n * (double)n * n) / dt / 1e9);
    p->valide = (residu < 1e-12) && isfinite(residu);
    snprintf(p->validation, sizeof p->validation,
             "%s : residu relatif %.3g (seuil 1e-12), erreur max sur la solution %.3g",
             p->valide ? "conforme" : "NON CONFORME", residu, emax);
    passe_info(p, "residu_relatif", "%.6g", residu);
}

static void teardown_gauss(const test_def *t, contexte_t *c, void *etat)
{
    (void)t; (void)c;
    gauss_t *g = etat;
    if (!g) return;
    libere_alignee(g->a0);
    libere_alignee(g->a);
    free(g->b0);
    free(g->b);
    free(g->x);
    free(g);
}

/* ================================================================ fichier texte */
#define N_LIGNES 100000000ULL
#define TAMPON_TEXTE (1024 * 1024)

/* Produit les lignes "0\n1\n…" bloc par bloc ; retourne l'empreinte et la taille. */
uint64_t generer_texte(int fd, uint64_t *taille, int *erreur)
{
    char *buf = malloc(TAMPON_TEXTE + 32);
    size_t pos = 0;
    uint64_t total = 0;
    xxh64_t h;
    xxh64_init(&h, 0);
    *erreur = 0;
    for (uint64_t i = 0; i < N_LIGNES; i++) {
        char tmp[24];
        int k = 0;
        uint64_t v = i;
        do { tmp[k++] = (char)('0' + v % 10); v /= 10; } while (v);
        while (k) buf[pos++] = tmp[--k];
        buf[pos++] = '\n';
        if (pos >= TAMPON_TEXTE) {
            xxh64_maj(&h, buf, pos);
            if (fd >= 0 && ecrire_tout(fd, buf, pos) != 0) *erreur = errno;
            total += pos;
            pos = 0;
        }
    }
    if (pos) {
        xxh64_maj(&h, buf, pos);
        if (fd >= 0 && ecrire_tout(fd, buf, pos) != 0) *erreur = errno;
        total += pos;
    }
    free(buf);
    *taille = total;
    return xxh64_fin(&h);
}

static void run_texte(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    (void)t; (void)etat;
    if (sys_fixer_cpu(c->cpu_un) != 0)
        snprintf(p->placement, sizeof p->placement, "placement refuse par le systeme");
    else
        snprintf(p->placement, sizeof p->placement, "place et respecte");
    snprintf(p->cpus_demandes, sizeof p->cpus_demandes, "%d", c->cpu_un);
    uint64_t taille1, taille2;
    int err;
    double t0 = maintenant();
    uint64_t h1 = generer_texte(-1, &taille1, &err);
    double t_gen = maintenant() - t0;

    char chemin[1200];
    snprintf(chemin, sizeof chemin, "%s/subench-texte.txt", c->dossier);
    int fd = open(chemin, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        passe_echec(p, STATUT_ECHEC, "echec : impossible de creer %s (%s)", chemin, strerror(errno));
        return;
    }
    t0 = maintenant();
    uint64_t h2 = generer_texte(fd, &taille2, &err);
    int ok_sync = fsync(fd) == 0;
    double t_ecr = maintenant() - t0;
    close(fd);
    unlink(chemin);
    snprintf(p->cpus_utilises, sizeof p->cpus_utilises, "%d", sys_cpu_courant());
    {
        cpu_set_t tous;
        CPU_ZERO(&tous);
        for (int i = 0; i < c->nb_cpus; i++) CPU_SET(c->cpus[i], &tous);
        sched_setaffinity(0, sizeof tous, &tous);
    }
    if (err || !ok_sync) {
        passe_echec(p, STATUT_ECHEC, "echec : ecriture impossible (%s)", strerror(err ? err : errno));
        return;
    }
    metrique(p, "temps_ecriture", "Generation + ecriture synchronisee", "s", 0, t_ecr);
    metrique(p, "temps_generation", "Generation seule en memoire", "s", 0, t_gen);
    metrique(p, "taille", "Taille du fichier", "octets", 1, (double)taille2);
    p->valide = (h1 == REF_TEXTE && h2 == REF_TEXTE && taille2 == REF_TEXTE_TAILLE);
    snprintf(p->validation, sizeof p->validation,
             "%s : empreinte xxHash64 %016llx, attendue %016llx, taille %llu octets",
             p->valide ? "conforme" : "NON CONFORME", (unsigned long long)h2,
             (unsigned long long)REF_TEXTE, (unsigned long long)taille2);
}

/* ================================================================ catalogue */
#define CH_CHAINE "1 000 000 000 iterations de x = x + ((x >> 3) XOR 0x9E3779B97F4A7C15) sur un entier " \
                  "64 bits non signe, x partant de 1, debordement volontaire. Chaque iteration depend de la " \
                  "precedente. En mode tous coeurs, chaque thread fait la charge complete."
#define CH_INDEP "4 accumulateurs independants de 1 000 000 000 iterations chacun, meme operation que la " \
                 "chaine avec 4 constantes differentes (4·10^9 operations). Vectorisation automatique " \
                 "interdite a la compilation. En mode tous coeurs, chaque thread fait la charge complete."
#define CH_CRIBLE "Crible d'Eratosthene segmente : blocs de 256 Kio (un octet par nombre impair, 524 288 entiers " \
                  "par bloc), nombres premiers de 2 a 10^9. En mode tous coeurs, les blocs sont repartis " \
                  "dynamiquement entre les threads."
#define CH_COMPTEUR "Meme crible, blocs de 256 Kio a partir de 2, pendant 30 s sur un coeur. Le bloc en " \
                    "cours a l'echeance est ignore."
#define CH_GAUSS "Matrice dense 2 000 x 2 000 en double precision generee par graine (valeurs dans [-1, 1], " \
                 "diagonale + 2 000, donc jamais singuliere), methode de Gauss avec pivot partiel, stockage " \
                 "par lignes, puis remontee. Contraction FMA interdite a la compilation (-ffp-contract=off)."
#define CH_TEXTE "Les entiers de 0 a 99 999 999 convertis en texte decimal, un par ligne (888 888 890 octets), " \
                 "par blocs de 1 Mio, avec calcul de l'empreinte xxHash64 du contenu. 1) en memoire seule, " \
                 "2) avec ecriture dans un fichier du dossier de test et synchronisation (fsync)."

const test_def TESTS_CPU[] = {
    {"cpu.chaine.1t", "Chaine d'additions dependantes", "Calcul", "Chrono", CH_CHAINE,
     "Temps en secondes ; operations par seconde", "Exacte : valeur finale de x",
     "Latence des operations entieres d'un coeur (decalage, ou exclusif, addition enchaines)",
     PROFIL_EXPRESS | PROFIL_STANDARD, 3, 1, 0, NULL, run_chaine, NULL},
    {"cpu.chaine.nt", "Chaine d'additions dependantes", "Calcul", "Chrono", CH_CHAINE,
     "Temps en secondes ; operations par seconde, tous threads", "Exacte : valeur finale de x pour chaque thread",
     "Latence d'un coeur, nombre de coeurs, frequence sous charge, SMT",
     PROFIL_EXPRESS | PROFIL_STANDARD, 3, 0, 0, NULL, run_chaine, NULL},
    {"cpu.indep.1t", "Additions independantes", "Calcul", "Chrono", CH_INDEP,
     "Temps en secondes ; operations par seconde", "Exacte : empreinte xxHash64 des 4 accumulateurs",
     "Nombre d'operations entieres qu'un coeur execute en parallele",
     PROFIL_EXPRESS | PROFIL_STANDARD, 3, 1, 1, NULL, run_chaine, NULL},
    {"cpu.indep.nt", "Additions independantes", "Calcul", "Chrono", CH_INDEP,
     "Temps en secondes ; operations par seconde, tous threads", "Exacte : empreinte des accumulateurs de chaque thread",
     "Debit entier de la machine, nombre de coeurs, SMT, frequence sous charge",
     PROFIL_EXPRESS | PROFIL_STANDARD, 3, 0, 1, NULL, run_chaine, NULL},
    {"cpu.crible.1t", "Crible d'Eratosthene jusqu'a 10^9", "Calcul", "Chrono", CH_CRIBLE,
     "Temps en secondes ; entiers couverts par seconde", "Exacte : 50 847 534 nombres premiers",
     "Calcul entier, cache L2, branchements", PROFIL_EXPRESS | PROFIL_STANDARD, 3, 1, 0,
     setup_crible, run_crible_chrono, NULL},
    {"cpu.crible.nt", "Crible d'Eratosthene jusqu'a 10^9", "Calcul", "Chrono", CH_CRIBLE,
     "Temps en secondes ; entiers couverts par seconde", "Exacte : 50 847 534 nombres premiers",
     "Calcul entier, caches L2 de chaque coeur, nombre de coeurs", PROFIL_EXPRESS | PROFIL_STANDARD, 3, 0, 0,
     setup_crible, run_crible_chrono, NULL},
    {"cpu.crible.compteur", "Crible d'Eratosthene pendant 30 s", "Calcul", "Compteur", CH_COMPTEUR,
     "Entiers couverts par seconde (blocs termines uniquement), blocs, plage terminee, premiers trouves",
     "Exacte : 3 blocs tires au sort recomptes par un test de primalite independant (Miller-Rabin deterministe)",
     "Calcul entier, cache L2 ; le cout par bloc augmente lentement avec la taille des nombres",
     PROFIL_STANDARD, 3, 1, 0, setup_crible, run_crible_compteur, NULL},
    {"cpu.gauss.1t", "Systeme de 2 000 equations", "Calcul", "Chrono", CH_GAUSS,
     "Temps de resolution en secondes ; Gflop/s (2/3 n^3 operations)",
     "Tolerance : residu relatif ||Ax-b|| / (||A|| ||x||) inferieur a 1e-12",
     "Calcul a virgule, bande passante memoire (32 Mio de matrice), cache", PROFIL_EXPRESS | PROFIL_STANDARD, 3, 1,
     0, setup_gauss, run_gauss, teardown_gauss},
    {"cpu.gauss.nt", "Systeme de 2 000 equations", "Calcul", "Chrono", CH_GAUSS,
     "Temps de resolution en secondes ; Gflop/s", "Tolerance : residu relatif inferieur a 1e-12",
     "Calcul a virgule, nombre de coeurs, bande passante memoire, synchronisation entre threads",
     PROFIL_EXPRESS | PROFIL_STANDARD, 3, 0, 0, setup_gauss, run_gauss, teardown_gauss},
    {"cpu.texte", "Generation et ecriture d'un fichier texte", "Calcul", "Chrono", CH_TEXTE,
     "Deux temps : generation seule, generation + ecriture synchronisee",
     "Exacte : empreinte xxHash64 et taille du fichier",
     "Conversion entier vers texte, memoire, systeme de fichiers, stockage", PROFIL_STANDARD, 3, 1, 0, NULL,
     run_texte, NULL},
    {0}};
