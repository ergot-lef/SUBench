/* SUBench — partie commune à tous les systèmes : threads fixés sur un CPU.
 * Le placement lui-même (sys_fixer_cpu) dépend du système. Licence MIT. */
#include "subench.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* ------------------------------------------------------------ threads fixés */
typedef struct {
    int idx, cpu, fixe, cpu_debut, cpu_fin;
    void (*fn)(int, void *);
    void *arg;
} fil_t;

static void *fil_corps(void *a)
{
    fil_t *f = a;
    f->fixe = (sys_fixer_cpu(f->cpu) == 0);
    f->cpu_debut = sys_cpu_courant();
    f->fn(f->idx, f->arg);
    f->cpu_fin = sys_cpu_courant();
    return NULL;
}

static void liste_cpus(char *out, size_t n, const int *v, int k)
{
    out[0] = 0;
    size_t pos = 0;
    for (int i = 0; i < k && pos + 8 < n; i++)
        pos += (size_t)snprintf(out + pos, n - pos, i ? ",%d" : "%d", v[i]);
}

void lancer_threads(int n, const int *cpus, void (*fn)(int, void *), void *arg, passe_t *p)
{
    fil_t *fils = calloc((size_t)n, sizeof *fils);
    pthread_t *th = calloc((size_t)n, sizeof *th);
    pthread_attr_t attr;                         /* pile de 1 Mio : identique partout, suffisante sur la Vita */
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 1024 * 1024);
    for (int i = 0; i < n; i++) {
        fils[i] = (fil_t){.idx = i, .cpu = cpus[i], .fn = fn, .arg = arg};
        pthread_create(&th[i], &attr, fil_corps, &fils[i]);
    }
    for (int i = 0; i < n; i++)
        pthread_join(th[i], NULL);
    pthread_attr_destroy(&attr);

    if (p) {
        int dem[1024] = {0}, uti[1024] = {0}, refuse = 0, migre = 0, avant = 0;
        for (int i = 0; i < n && i < 1024; i++) {
            dem[i] = fils[i].cpu;
            uti[i] = fils[i].cpu_fin;
            if (!fils[i].fixe) refuse = 1;
            if (fils[i].cpu_debut != fils[i].cpu) avant = 1;
            if (fils[i].cpu_fin != fils[i].cpu_debut) migre = 1;
        }
        liste_cpus(p->cpus_demandes, sizeof p->cpus_demandes, dem, n < 1024 ? n : 1024);
        liste_cpus(p->cpus_utilises, sizeof p->cpus_utilises, uti, n < 1024 ? n : 1024);
        const char *st = "place et respecte";
        if (refuse) st = "placement refuse par le systeme";
        else if (migre) st = "migre pendant le test";
        else if (avant) st = "migre avant le debut";
        /* on garde le pire statut vu sur les passes */
        if (!p->placement[0] || strcmp(p->placement, "place et respecte") == 0)
            snprintf(p->placement, sizeof p->placement, "%s", st);
    }
    free(fils);
    free(th);
}

int threads_test(const test_def *t, const contexte_t *c)
{
    return t->threads == 1 ? 1 : c->nb_cpus;
}

const int *cpus_test(const test_def *t, const contexte_t *c)
{
    return t->threads == 1 ? &c->cpu_un : c->cpus;
}

