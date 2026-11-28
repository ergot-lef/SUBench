/* SUBench — outils communs : temps, mémoire alignée, générateur pseudo-aléatoire,
 * statistiques, remplissage des résultats. Licence MIT. */
#include "subench.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#ifdef __vita__
#include <malloc.h>
#endif
#include <string.h>
#include <time.h>
#include <unistd.h>

const char *statut_nom(statut_t s)
{
    switch (s) {
    case STATUT_VALIDE:         return "valide";
    case STATUT_DEGRADE:        return "degrade";
    case STATUT_INVALIDE:       return "invalide";
    case STATUT_NON_DISPONIBLE: return "non_disponible";
    case STATUT_ECHEC:          return "echec";
    }
    return "?";
}

double maintenant(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

void *alloc_alignee(size_t taille, size_t alignement)
{
    void *p = NULL;
    if (alignement < sizeof(void *))
        alignement = sizeof(void *);
#ifdef __vita__
    p = memalign(alignement, taille);               /* la newlib de la Vita n'a pas posix_memalign */
    if (!p)
#else
    if (posix_memalign(&p, alignement, taille) != 0)
#endif
        return NULL;
    return p;
}

void libere_alignee(void *p) { free(p); }

/* Certains systèmes de fichiers acceptent O_DIRECT à l'ouverture puis refusent les
 * lectures/écritures (EINVAL : f2fs chiffré d'Android, FUSE...). On retire alors
 * O_DIRECT du descripteur et on continue à travers le cache ; le test le signale. */
int sb_repli_direct = 0;

int retirer_direct(int fd)
{
#ifndef O_DIRECT
    (void)fd;
    return -1;
#else
    int fl = fcntl(fd, F_GETFL);
    if (fl < 0 || !(fl & O_DIRECT)) return -1;
    if (fcntl(fd, F_SETFL, fl & ~O_DIRECT) != 0) return -1;
    sb_repli_direct = 1;
    return 0;
#endif
}

int ecrire_tout(int fd, const void *buf, size_t n)
{
    const char *c = buf;
    while (n > 0) {
        ssize_t w = write(fd, c, n);
        if (w < 0) {
            if (errno == EINTR) continue;
            if (errno == EINVAL && retirer_direct(fd) == 0) continue;
            return -1;
        }
        c += w;
        n -= (size_t)w;
    }
    return 0;
}

int lire_tout(int fd, void *buf, size_t n)
{
    char *c = buf;
    while (n > 0) {
        ssize_t r = read(fd, c, n);
        if (r < 0) {
            if (errno == EINTR) continue;
            if (errno == EINVAL && retirer_direct(fd) == 0) continue;
            return -1;
        }
        if (r == 0) return -1;
        c += r;
        n -= (size_t)r;
    }
    return 0;
}

/* ------------------------------------------------------------ xoshiro256** */
static uint64_t splitmix64(uint64_t *x)
{
    uint64_t z = (*x += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

static inline uint64_t rotl(uint64_t x, int k) { return (x << k) | (x >> (64 - k)); }

void rng_init(rng_t *r, uint64_t graine)
{
    uint64_t x = graine;
    for (int i = 0; i < 4; i++)
        r->s[i] = splitmix64(&x);
}

uint64_t rng_u64(rng_t *r)
{
    uint64_t *s = r->s;
    uint64_t res = rotl(s[1] * 5, 7) * 9;
    uint64_t t = s[1] << 17;
    s[2] ^= s[0];
    s[3] ^= s[1];
    s[1] ^= s[2];
    s[0] ^= s[3];
    s[2] ^= t;
    s[3] = rotl(s[3], 45);
    return res;
}

double rng_double(rng_t *r) { return (double)(rng_u64(r) >> 11) * 0x1.0p-53; }

uint64_t rng_borne(rng_t *r, uint64_t n)
{
    /* rejet : pas de biais, résultat identique sur toutes les machines */
    uint64_t seuil = (0 - n) % n;
    for (;;) {
        uint64_t x = rng_u64(r);
        if (x >= seuil)
            return x % n;
    }
}

void rng_remplir(rng_t *r, void *buf, size_t n)
{
    uint8_t *b = buf;
    while (n >= 8) {
        uint64_t x = rng_u64(r);
        memcpy(b, &x, 8);       /* ordre des octets fixé : petit-boutiste attendu */
        b += 8;
        n -= 8;
    }
    if (n) {
        uint64_t x = rng_u64(r);
        memcpy(b, &x, n);
    }
}

/* ------------------------------------------------------------ statistiques */
static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

double mediane(const double *v, int n)
{
    double t[MAX_PASSES * 4];
    if (n <= 0) return NAN;
    memcpy(t, v, sizeof(double) * (size_t)n);
    qsort(t, (size_t)n, sizeof(double), cmp_double);
    return (n % 2) ? t[n / 2] : (t[n / 2 - 1] + t[n / 2]) / 2.0;
}

double ecart_pct(const double *v, int n)
{
    if (n < 2) return 0.0;
    double mn = v[0], mx = v[0];
    for (int i = 1; i < n; i++) {
        if (v[i] < mn) mn = v[i];
        if (v[i] > mx) mx = v[i];
    }
    if (mn <= 0) return 0.0;
    return (mx - mn) / mn * 100.0;
}

/* ------------------------------------------------------------ résultats */
static void copier(char *dst, size_t n, const char *src)
{
    snprintf(dst, n, "%s", src ? src : "");
}

void metrique(passe_t *p, const char *nom, const char *libelle, const char *unite,
              int mieux_haut, double valeur)
{
    if (p->nb_metriques >= MAX_METRIQUES) return;
    metrique_t *m = &p->m[p->nb_metriques++];
    copier(m->nom, sizeof m->nom, nom);
    copier(m->libelle, sizeof m->libelle, libelle);
    copier(m->unite, sizeof m->unite, unite);
    m->mieux_haut = mieux_haut;
    m->valeur = valeur;
}

serie_t *serie_nouvelle(passe_t *p, const char *nom, const char *libelle,
                        const char *x_unite, const char *y_unite)
{
    if (p->nb_series >= MAX_SERIES) return NULL;
    serie_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    copier(s->nom, sizeof s->nom, nom);
    copier(s->libelle, sizeof s->libelle, libelle);
    copier(s->x_unite, sizeof s->x_unite, x_unite);
    copier(s->y_unite, sizeof s->y_unite, y_unite);
    p->series[p->nb_series++] = s;
    return s;
}

void serie_point(serie_t *s, double x, double y)
{
    if (!s || s->n >= MAX_POINTS) return;
    s->x[s->n] = x;
    s->y[s->n] = y;
    s->n++;
}

void passe_info(passe_t *p, const char *cle, const char *fmt, ...)
{
    for (int i = 0; i < p->nb_infos; i++) {
        if (strcmp(p->info_cle[i], cle) == 0) {   /* mise à jour */
            va_list ap;
            va_start(ap, fmt);
            vsnprintf(p->info_val[i], sizeof p->info_val[i], fmt, ap);
            va_end(ap);
            return;
        }
    }
    if (p->nb_infos >= MAX_INFOS) return;
    copier(p->info_cle[p->nb_infos], sizeof p->info_cle[0], cle);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p->info_val[p->nb_infos], sizeof p->info_val[0], fmt, ap);
    va_end(ap);
    p->nb_infos++;
}

void passe_echec(passe_t *p, statut_t s, const char *fmt, ...)
{
    p->statut = s;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p->raison, sizeof p->raison, fmt, ap);
    va_end(ap);
}

/* Refuse un test plutôt que de se faire tuer par le système (Android tue le programme
 * entier quand la mémoire manque, sans laisser d'erreur). Marge : 512 Mio. */
int exiger_memoire(passe_t *d, double octets)
{
    if (sizeof(void *) == 4 && octets > 2.5 * 1073741824.0) {      /* processeur 32 bits */
        passe_echec(d, STATUT_NON_DISPONIBLE,
                    "non disponible : %.0f Mio ne tiennent pas dans l'espace d'adressage d'un programme 32 bits",
                    octets / 1048576.0);
        return -1;
    }
    double dispo = sys_memoire_disponible();
#ifdef __vita__
    const double marge = 16.0 * 1024 * 1024;     /* mémoire libre du tas de SUBench, mesurée exactement */
#else
    const double marge = 512.0 * 1024 * 1024;    /* le système et les autres programmes en veulent aussi */
#endif
    if (dispo < 0 || octets + marge <= dispo) return 0;
    passe_echec(d, STATUT_NON_DISPONIBLE,
                "non disponible : memoire insuffisante (%.0f Mio necessaires + %.0f Mio de marge, %.0f Mio disponibles)",
                octets / 1048576.0, marge / 1048576.0, dispo / 1048576.0);
    return -1;
}
