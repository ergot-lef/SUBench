/* SUBench — endurance et throttle du CPU (section 4.7 du cahier des charges).
 * Licence MIT. */
#include "subench.h"
#include "references.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void calcul_independantes(uint64_t n, uint64_t a[4]);
uint64_t empreinte_independantes(const uint64_t a[4]);

#define BLOC_ENDURANCE (1ULL << 22)        /* 4 194 304 itérations par bloc */

typedef struct {
    atomic_ullong blocs;
    atomic_ullong erreurs;
    atomic_int stop;
    int nb_threads;
    const int *cpus;
    passe_t *p;
} endu_t;

static void corps_endurance(int idx, void *arg)
{
    (void)idx;
    endu_t *e = arg;
    while (!atomic_load(&e->stop)) {
        uint64_t v[4] = {1, 2, 3, 4};
        calcul_independantes(BLOC_ENDURANCE, v);
        if (empreinte_independantes(v) != REF_ENDURANCE_BLOC) atomic_fetch_add(&e->erreurs, 1);
        atomic_fetch_add(&e->blocs, 1);
    }
}

static void *controleur(void *a)
{
    endu_t *e = a;
    lancer_threads(e->nb_threads, e->cpus, corps_endurance, e, e->p);
    return NULL;
}

static double moyenne(const double *v, int a, int b)
{
    double s = 0;
    int n = 0;
    for (int i = a; i < b; i++) {
        s += v[i];
        n++;
    }
    return n ? s / n : 0;
}

static void run_endurance(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    (void)etat;
    int duree = c->endurance_s;
    endu_t e;
    atomic_init(&e.blocs, 0);
    atomic_init(&e.erreurs, 0);
    atomic_init(&e.stop, 0);
    e.nb_threads = threads_test(t, c);
    e.cpus = cpus_test(t, c);
    e.p = p;
    serie_t *s_trav = serie_nouvelle(p, "travail", "Travail fait chaque seconde", "s", "Gop/s");
    serie_t *s_temp = serie_nouvelle(p, "temperature", "Temperature CPU", "s", "C");
    serie_t *s_freq = serie_nouvelle(p, "frequence", "Frequence moyenne des coeurs", "s", "MHz");
    double *trav = calloc((size_t)duree + 2, sizeof(double));

    pthread_t th;
    pthread_create(&th, NULL, controleur, &e);
    double t0 = maintenant(), t_prec = t0;
    uint64_t b_prec = 0;
    double temp_max = -1;
    int k = 0;
    for (int s = 1; s <= duree; s++) {
        double cible = t0 + s;
        double d = cible - maintenant();
        if (d > 0) usleep((useconds_t)(d * 1e6));
        double tn = maintenant();
        uint64_t b = atomic_load(&e.blocs);
        double gops = (double)(b - b_prec) * BLOC_ENDURANCE * 4.0 / (tn - t_prec) / 1e9;
        trav[k++] = gops;
        capteurs_t cap;
        sys_capteurs(&cap);
        serie_point(s_trav, s, gops);
        if (cap.temp_c >= 0) serie_point(s_temp, s, cap.temp_c);
        if (cap.freq_mhz > 0) serie_point(s_freq, s, cap.freq_mhz);
        if (cap.temp_c > temp_max) temp_max = cap.temp_c;
        b_prec = b;
        t_prec = tn;
        if (s % 10 == 0) {
            printf("    %3d s : %.2f Gop/s", s, gops);
            if (cap.temp_c >= 0) printf(", %.0f C", cap.temp_c);
            if (cap.freq_mhz > 0) printf(", %.0f MHz", cap.freq_mhz);
            printf("\n");
            fflush(stdout);
        }
    }
    atomic_store(&e.stop, 1);
    pthread_join(th, NULL);

    int fen = duree >= 120 ? 60 : 10;
    if (fen * 2 > k) fen = k / 2 > 0 ? k / 2 : 1;
    double debut = moyenne(trav, 0, fen), fin = moyenne(trav, k - fen, k);
    double perte = debut > 0 ? (debut - fin) / debut * 100.0 : 0;
    metrique(p, "perte", fen == 60 ? "Perte de performance, 1re contre derniere minute"
                                   : "Perte de performance, 10 premieres contre 10 dernieres secondes",
             "%", 0, perte);
    metrique(p, "debut", "Travail au debut", "Gop/s", 1, debut);
    metrique(p, "fin", "Travail a la fin", "Gop/s", 1, fin);
    metrique(p, "temp_max", "Temperature maximale", "C", 0, temp_max);
    metrique(p, "duree", "Duree", "s", 0, duree);
    uint64_t err = atomic_load(&e.erreurs), tot = atomic_load(&e.blocs);
    p->valide = (err == 0);
    snprintf(p->validation, sizeof p->validation, "%s : %llu blocs calcules, %llu resultat(s) faux",
             err == 0 ? "conforme" : "NON CONFORME (machine instable ?)", (unsigned long long)tot,
             (unsigned long long)err);
    free(trav);
}

#define CH_ENDU "Additions independantes (meme operation que cpu.indep) sur tous les coeurs logiques, par blocs " \
                "de 4 194 304 iterations, pendant 60 s (Express) ou 300 s (Standard). Travail, frequence et " \
                "temperature releves chaque seconde. Une seule passe : c'est une courbe."

const test_def TESTS_ENDURANCE[] = {
    {"endurance.cpu", "Endurance CPU (throttle)", "Endurance", "Courbe", CH_ENDU,
     "Travail chaque seconde ; perte en % entre le debut et la fin ; temperature maximale",
     "Exacte : chaque bloc doit donner la meme empreinte (detecte aussi une machine instable)",
     "Refroidissement, limites de puissance, turbo qui ne tient pas, pate thermique, ventilation",
     PROFIL_EXPRESS | PROFIL_STANDARD, 1, 0, 0, NULL, run_endurance, NULL},
    {0}};
