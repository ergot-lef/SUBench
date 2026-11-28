/* SUBench — famille « Mémoire » (section 4.2 du cahier des charges).
 * Licence MIT. */
#include "subench.h"
#include "references.h"

#include <stdlib.h>
#include <string.h>

/* ================================================================ escalier des caches */
#define ESC_MIN    (4 * KIO)
#define ESC_MAX    (256 * MIO)
#define ESC_NOEUD  64                         /* une ligne de cache par nœud */
#define ESC_ACCES  (1ULL << 24)               /* 16 777 216 accès chronométrés par taille */

typedef struct noeud { struct noeud *suivant; char bourrage[ESC_NOEUD - sizeof(void *)]; } noeud_t;

typedef struct {
    noeud_t *zone;
    uint32_t *ordre;
    size_t max_octets;
    /* résultats d'une passe */
    double ns[32];
    int ok[32];
    int nb;
} esc_t;

static int setup_escalier(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    (void)t; (void)c;
    esc_t *e = calloc(1, sizeof *e);
    /* Courbe : on monte aussi haut que la mémoire libre le permet (chaque taille garde la même
     * charge) ; les tailles trop grandes sont signalées, jamais réduites. */
    double dispo = sys_memoire_disponible();
#ifdef __vita__
    const double marge = 16.0 * MIO;
#else
    const double marge = 512.0 * MIO;
#endif
    for (size_t taille = ESC_MAX; taille >= ESC_MIN; taille /= 2) {
        if (dispo >= 0 && (double)taille * 1.07 + marge > dispo) continue;
        e->zone = alloc_alignee(taille, 2 * MIO);
        e->ordre = malloc(sizeof(uint32_t) * (taille / ESC_NOEUD));
        if (e->zone && e->ordre) {
            e->max_octets = taille;
            memset(e->zone, 0, taille);      /* pages réellement allouées avant mesure */
            break;
        }
        libere_alignee(e->zone);
        free(e->ordre);
        e->zone = NULL;
        e->ordre = NULL;
    }
    if (!e->zone) {
        passe_echec(d, STATUT_ECHEC, "echec : memoire insuffisante");
        free(e);
        return -1;
    }
    *etat = e;
    return 0;
}

static noeud_t *construire_cycle(esc_t *e, size_t n, uint64_t graine)
{
    /* algorithme de Sattolo : une permutation qui forme un cycle unique */
    rng_t r;
    rng_init(&r, graine);
    for (size_t i = 0; i < n; i++) e->ordre[i] = (uint32_t)i;
    for (size_t i = n - 1; i > 0; i--) {
        size_t j = (size_t)rng_borne(&r, i);
        uint32_t tmp = e->ordre[i];
        e->ordre[i] = e->ordre[j];
        e->ordre[j] = tmp;
    }
    for (size_t i = 0; i < n; i++)
        e->zone[e->ordre[i]].suivant = &e->zone[e->ordre[(i + 1) % n]];
    return &e->zone[e->ordre[0]];
}

static void corps_escalier(int idx, void *arg)
{
    (void)idx;
    esc_t *e = arg;
    int k = 0;
    for (size_t taille = ESC_MIN; taille <= ESC_MAX; taille *= 2, k++) {
        if (taille > e->max_octets) {
            e->ns[k] = -1;
            e->ok[k] = 0;
            continue;
        }
        size_t n = taille / ESC_NOEUD;
        noeud_t *p = construire_cycle(e, n, SUBENCH_GRAINE ^ taille);
        for (size_t i = 0; i < n; i++) p = p->suivant;        /* préchauffage : un tour complet */
        double t0 = maintenant();
        for (uint64_t i = 0; i < ESC_ACCES; i++) p = p->suivant;
        double dt = maintenant() - t0;
        e->ns[k] = dt / (double)ESC_ACCES * 1e9;
        e->ok[k] = (p == &e->zone[e->ordre[ESC_ACCES % n]]);
    }
    e->nb = k;
}

static void run_escalier(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    esc_t *e = etat;
    lancer_threads(1, cpus_test(t, c), corps_escalier, e, p);
    serie_t *s = serie_nouvelle(p, "escalier", "Latence par acces selon la taille de la zone", "Kio", "ns");
    int ok = 1, k = 0;
    double v4 = -1, v64 = -1, v1m = -1, v16m = -1, v256m = -1;
    for (size_t taille = ESC_MIN; taille <= ESC_MAX; taille *= 2, k++) {
        if (e->ns[k] < 0) continue;
        serie_point(s, (double)taille / KIO, e->ns[k]);
        if (!e->ok[k]) ok = 0;
        if (taille == 4 * KIO) v4 = e->ns[k];
        if (taille == 64 * KIO) v64 = e->ns[k];
        if (taille == MIO) v1m = e->ns[k];
        if (taille == 16 * MIO) v16m = e->ns[k];
        if (taille == 256 * MIO) v256m = e->ns[k];
    }
    metrique(p, "ns_256m", "Latence sur 256 Mio (RAM)", "ns", 0, v256m);
    metrique(p, "ns_4k", "Latence sur 4 Kio", "ns", 0, v4);
    metrique(p, "ns_64k", "Latence sur 64 Kio", "ns", 0, v64);
    metrique(p, "ns_1m", "Latence sur 1 Mio", "ns", 0, v1m);
    metrique(p, "ns_16m", "Latence sur 16 Mio", "ns", 0, v16m);
    metrique(p, "temps_100m_256m", "Temps pour 100 millions d'acces sur 256 Mio (calcule)", "s", 0,
             v256m > 0 ? v256m * 1e8 / 1e9 : -1);
    p->valide = ok;
    snprintf(p->validation, sizeof p->validation, "%s : position finale du parcours conforme pour chaque taille",
             ok ? "conforme" : "NON CONFORME");
    passe_info(p, "pages_geantes", "%s", sys_pages_geantes());
    passe_info(p, "acces_par_taille", "%llu", (unsigned long long)ESC_ACCES);
    if (e->max_octets < ESC_MAX)
        passe_info(p, "tailles_en_echec", "au-dela de %zu Mio : echec, memoire insuffisante", e->max_octets / MIO);
}

static void teardown_escalier(const test_def *t, contexte_t *c, void *etat)
{
    (void)t; (void)c;
    esc_t *e = etat;
    if (!e) return;
    libere_alignee(e->zone);
    free(e->ordre);
    free(e);
}

/* ================================================================ structure de 80 Mio */
#define S80_MOTS   (80 * MIO / 8)
#define S80_ACCES  (1ULL << 26)

uint64_t calcul_structure80(uint64_t *a, uint64_t n_mots, uint64_t n_acces)
{
    uint64_t etat = 0x853C49E6748FEA9BULL, acc = 0;
    for (uint64_t i = 0; i < n_acces; i++) {
        etat = etat * 6364136223846793005ULL + 1442695040888963407ULL;
        uint64_t idx = ((etat >> 32) * n_mots) >> 32;
        uint64_t v = a[idx];
        a[idx] = v + i;
        acc ^= v;
    }
    return acc;
}

void remplir_structure80(uint64_t *a)
{
    rng_t r;
    rng_init(&r, SUBENCH_GRAINE ^ 0x80);
    for (uint64_t i = 0; i < S80_MOTS; i++) a[i] = rng_u64(&r);
}

typedef struct { uint64_t *a; uint64_t res; double dt; } s80_t;

static int setup_s80(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    if (exiger_memoire(d, S80_MOTS * 8.0) != 0) return -1;
    (void)t; (void)c;
    s80_t *s = calloc(1, sizeof *s);
    s->a = alloc_alignee(S80_MOTS * 8, 2 * MIO);
    if (!s->a) {
        passe_echec(d, STATUT_ECHEC, "echec : memoire insuffisante (80 Mio)");
        free(s);
        return -1;
    }
    *etat = s;
    return 0;
}

static void corps_s80(int idx, void *arg)
{
    (void)idx;
    s80_t *s = arg;
    remplir_structure80(s->a);                 /* non chronométré */
    double t0 = maintenant();
    s->res = calcul_structure80(s->a, S80_MOTS, S80_ACCES);
    s->dt = maintenant() - t0;
}

static void run_s80(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    s80_t *s = etat;
    lancer_threads(1, cpus_test(t, c), corps_s80, s, p);
    metrique(p, "temps", "Temps", "s", 0, s->dt);
    metrique(p, "acces_par_s", "Acces par seconde", "M/s", 1, (double)S80_ACCES / s->dt / 1e6);
    p->valide = (s->res == REF_STRUCTURE80);
    snprintf(p->validation, sizeof p->validation, "%s : empreinte %016llx, attendue %016llx",
             p->valide ? "conforme" : "NON CONFORME", (unsigned long long)s->res,
             (unsigned long long)REF_STRUCTURE80);
}

static void teardown_s80(const test_def *t, contexte_t *c, void *etat)
{
    (void)t; (void)c;
    s80_t *s = etat;
    if (!s) return;
    libere_alignee(s->a);
    free(s);
}

/* ================================================================ débit RAM */
#define RAM_OCTETS  GIO
#define RAM_MOTS    (RAM_OCTETS / 8)
#define RAM_REPET   4
#define K_RAM       0x9E3779B97F4A7C15ULL

typedef struct {
    uint64_t *a;
    int nb_threads, op;           /* op : 0 lecture, 1 écriture, 2 copie */
    uint64_t sommes[1024];
} ram_t;

static void tranche(int idx, int n, uint64_t total, uint64_t *debut, uint64_t *fin)
{
    uint64_t part = (total / (uint64_t)n) & ~7ULL;     /* multiples de 64 octets */
    *debut = part * (uint64_t)idx;
    *fin = (idx == n - 1) ? total : *debut + part;
}

static void corps_init_ram(int idx, void *arg)
{
    ram_t *r = arg;
    uint64_t d, f;
    tranche(idx, r->nb_threads, RAM_MOTS, &d, &f);
    for (uint64_t i = d; i < f; i++) r->a[i] = i * K_RAM;   /* premier accès par le thread qui mesurera */
}

static void corps_ram(int idx, void *arg)
{
    ram_t *r = arg;
    uint64_t *a = r->a;
    if (r->op == 0) {
        uint64_t d, f;
        tranche(idx, r->nb_threads, RAM_MOTS, &d, &f);
        uint64_t s0 = 0, s1 = 0, s2 = 0, s3 = 0;
        for (int rep = 0; rep < RAM_REPET; rep++)
            for (uint64_t i = d; i < f; i += 4) {
                s0 += a[i];
                s1 += a[i + 1];
                s2 += a[i + 2];
                s3 += a[i + 3];
            }
        r->sommes[idx] = s0 + s1 + s2 + s3;
    } else if (r->op == 1) {
        uint64_t d, f;
        tranche(idx, r->nb_threads, RAM_MOTS, &d, &f);
        for (int rep = 0; rep < RAM_REPET; rep++)
            for (uint64_t i = d; i < f; i++) a[i] = i * K_RAM + (uint64_t)rep;
    } else {
        uint64_t moitie = RAM_MOTS / 2, d, f;
        tranche(idx, r->nb_threads, moitie, &d, &f);
        for (int rep = 0; rep < RAM_REPET; rep++)
            memcpy(a + moitie + d, a + d, (f - d) * 8);
    }
}

static int setup_ram(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    if (exiger_memoire(d, (double)RAM_OCTETS) != 0) return -1;
    ram_t *r = calloc(1, sizeof *r);
    r->a = alloc_alignee(RAM_OCTETS, 2 * MIO);
    if (!r->a) {
        passe_echec(d, STATUT_ECHEC, "echec : memoire insuffisante (tampon de 1 Gio)");
        free(r);
        return -1;
    }
    r->nb_threads = threads_test(t, c);
    if (r->nb_threads > 1024) r->nb_threads = 1024;
    r->op = t->arg;
    lancer_threads(r->nb_threads, cpus_test(t, c), corps_init_ram, r, NULL);
    *etat = r;
    return 0;
}

static void run_ram(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    ram_t *r = etat;
    if (r->op != 0)          /* écriture et copie partent toujours du même contenu */
        lancer_threads(r->nb_threads, cpus_test(t, c), corps_init_ram, r, NULL);
    double t0 = maintenant();
    lancer_threads(r->nb_threads, cpus_test(t, c), corps_ram, r, p);
    double dt = maintenant() - t0;
    double octets = (r->op == 2 ? RAM_OCTETS / 2.0 : (double)RAM_OCTETS) * RAM_REPET;
    double debit = octets / dt / 1e9;
    static const char *noms[] = {"Debit de lecture", "Debit d'ecriture", "Debit de copie (octets copies par seconde)"};
    metrique(p, "debit", noms[r->op], "Go/s", 1, debit);
    metrique(p, "temps", "Temps", "s", 0, dt);
    if (r->op == 2)
        metrique(p, "temps_10gio", "Temps pour copier 10 Gio (calcule)", "s", 0, 10.0 * GIO / (debit * 1e9));
    int ok = 1;
    if (r->op == 0) {
        uint64_t total = 0, n = RAM_MOTS;
        for (int i = 0; i < r->nb_threads; i++) total += r->sommes[i];
        uint64_t attendu = (uint64_t)RAM_REPET * (K_RAM * ((n / 2) * (n - 1)));
        ok = (total == attendu);
        snprintf(p->validation, sizeof p->validation, "%s : somme %016llx, attendue %016llx",
                 ok ? "conforme" : "NON CONFORME", (unsigned long long)total, (unsigned long long)attendu);
    } else if (r->op == 1) {
        for (uint64_t i = 0; i < RAM_MOTS && ok; i++)
            if (r->a[i] != i * K_RAM + (RAM_REPET - 1)) ok = 0;
        snprintf(p->validation, sizeof p->validation, "%s : contenu ecrit verifie sur 1 Gio",
                 ok ? "conforme" : "NON CONFORME");
    } else {
        ok = memcmp(r->a, r->a + RAM_MOTS / 2, RAM_OCTETS / 2) == 0;
        snprintf(p->validation, sizeof p->validation, "%s : copie identique a la source (512 Mio)",
                 ok ? "conforme" : "NON CONFORME");
    }
    p->valide = ok;
    passe_info(p, "pages_geantes", "%s", sys_pages_geantes());
    passe_info(p, "implementation", "%s", r->op == 2 ? "memcpy de la bibliotheque C" : "boucle C");
}

static void teardown_ram(const test_def *t, contexte_t *c, void *etat)
{
    (void)t; (void)c;
    ram_t *r = etat;
    if (!r) return;
    libere_alignee(r->a);
    free(r);
}

/* ================================================================ catalogue */
#define CH_ESC "Parcours de pointeurs sur une permutation a cycle unique (algorithme de Sattolo, graine fixe), " \
               "noeuds de 64 octets, zones de 4 Kio a 256 Mio (puissances de 2). Pour chaque taille : un tour " \
               "complet de prechauffage, puis 16 777 216 acces chronometres. Un coeur."
#define CH_S80 "Structure de 80 Mio (10 485 760 mots de 64 bits remplis par graine). 67 108 864 lectures-" \
               "modifications a des positions pseudo-aleatoires (generateur congruentiel fixe), accumulees par " \
               "ou exclusif. Un coeur."
#define CH_LEC "Tampon de 1 Gio aligne, pages initialisees avant mesure par le thread qui les lira. Lecture " \
               "complete repetee 4 fois, somme sur 4 accumulateurs. Tampon partage en tranches egales entre threads."
#define CH_ECR "Tampon de 1 Gio aligne, pages initialisees avant mesure. Ecriture complete repetee 4 fois " \
               "(valeur = position x constante + repetition). Tranches egales entre threads."
#define CH_COP "Tampon de 1 Gio : copie de la premiere moitie (512 Mio) vers la seconde, repetee 4 fois, avec " \
               "memcpy. Debit = octets copies par seconde (chaque octet compte une fois)."

const test_def TESTS_MEM[] = {
    {"mem.escalier", "Escalier des caches", "Memoire", "Chrono", CH_ESC,
     "Nanosecondes par acces pour chaque taille ; courbe en escalier",
     "Exacte : position finale du parcours pour chaque taille",
     "Tailles et latences des caches L1, L2, L3, latence de la RAM, TLB et pages geantes",
     PROFIL_EXPRESS | PROFIL_STANDARD, 3, 1, 0, setup_escalier, run_escalier, teardown_escalier},
    {"mem.structure80", "Structure de travail a forte localite, 80 Mio", "Memoire", "Chrono", CH_S80,
     "Temps en secondes ; acces par seconde", "Exacte : empreinte des valeurs lues",
     "Taille du cache L3 : tres favorable aux processeurs a tres gros cache (ex. AMD X3D)", PROFIL_STANDARD, 3, 1,
     0, setup_s80, run_s80, teardown_s80},
    {"mem.lecture.1t", "Debit RAM en lecture", "Memoire", "Chrono", CH_LEC, "Go/s (10^9 octets par seconde)",
     "Exacte : somme des mots lus", "Bande passante qu'un coeur peut tirer de la RAM",
     PROFIL_EXPRESS | PROFIL_STANDARD, 3, 1, 0, setup_ram, run_ram, teardown_ram},
    {"mem.lecture.nt", "Debit RAM en lecture", "Memoire", "Chrono", CH_LEC, "Go/s, tous threads",
     "Exacte : somme des mots lus", "Bande passante totale de la RAM, nombre de canaux (dual channel)",
     PROFIL_EXPRESS | PROFIL_STANDARD, 3, 0, 0, setup_ram, run_ram, teardown_ram},
    {"mem.ecriture.1t", "Debit RAM en ecriture", "Memoire", "Chrono", CH_ECR, "Go/s",
     "Exacte : contenu verifie apres mesure", "Bande passante en ecriture d'un coeur",
     PROFIL_EXPRESS | PROFIL_STANDARD, 3, 1, 1, setup_ram, run_ram, teardown_ram},
    {"mem.ecriture.nt", "Debit RAM en ecriture", "Memoire", "Chrono", CH_ECR, "Go/s, tous threads",
     "Exacte : contenu verifie apres mesure", "Bande passante totale en ecriture, canaux memoire",
     PROFIL_EXPRESS | PROFIL_STANDARD, 3, 0, 1, setup_ram, run_ram, teardown_ram},
    {"mem.copie.1t", "Debit RAM en copie", "Memoire", "Chrono", CH_COP, "Go/s copies ; temps pour copier 10 Gio",
     "Exacte : copie identique a la source", "Bande passante, implementation de memcpy du systeme",
     PROFIL_EXPRESS | PROFIL_STANDARD, 3, 1, 2, setup_ram, run_ram, teardown_ram},
    {"mem.copie.nt", "Debit RAM en copie", "Memoire", "Chrono", CH_COP, "Go/s copies, tous threads",
     "Exacte : copie identique a la source", "Bande passante totale, canaux memoire",
     PROFIL_EXPRESS | PROFIL_STANDARD, 3, 0, 2, setup_ram, run_ram, teardown_ram},
    {0}};
