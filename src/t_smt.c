/* SUBench — threads, SMT et familles de cœurs (section 4.1 bis du cahier des charges).
 * Licence MIT. */
#include "subench.h"
#include "topologie.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

double chaine_parallele(int indep, int n, const int *cpus, passe_t *p, int *ok);
double crible_parallele(int n, const int *cpus, passe_t *p, uint64_t *total);
double energie_ecart(double avant, double apres);

#define N_CHAINE 1000000000.0

static topo_t *topo = NULL;

static const topo_t *topologie(void)
{
    if (!topo) {
        topo = calloc(1, sizeof *topo);
        topo_detecter(topo);
    }
    return topo;
}

void topologie_json(FILE *f) { topo_json(f, topologie()); }

/* ---------------------------------------------------------------- relevé de fréquence d'un CPU */
typedef struct { volatile int actif; int cpu; double somme; int n; pthread_t th; } freq_t;

static void *freq_corps(void *a)
{
    freq_t *f = a;
    char ch[128], b[32];
    snprintf(ch, sizeof ch, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", f->cpu);
    while (f->actif) {
        FILE *fi = fopen(ch, "r");
        if (fi) {
            if (fgets(b, sizeof b, fi)) {
                f->somme += atof(b) / 1000.0;
                f->n++;
            }
            fclose(fi);
        }
        usleep(100000);
    }
    return NULL;
}

/* ---------------------------------------------------------------- gain SMT */
static int setup_smt(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    (void)t; (void)c; (void)etat;
    const topo_t *tp = topologie();
    if (!tp->smt) {
        passe_echec(d, STATUT_NON_DISPONIBLE, "non disponible : pas de SMT (un seul thread par coeur physique)");
        return -1;
    }
    return 0;
}

static void run_smt_gain(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    (void)t; (void)c; (void)etat;
    const topo_t *tp = topologie();
    int phys[TOPO_MAX], tous[TOPO_MAX];
    for (int i = 0; i < tp->nb_coeurs; i++) phys[i] = tp->coeurs[i].cpus[0];
    int nt = topo_ordre_remplissage(tp, tous), np = tp->nb_coeurs;
    int ok1, ok2, ok3, ok4;
    double tc_p = chaine_parallele(0, np, phys, p, &ok1);
    double tc_t = chaine_parallele(0, nt, tous, p, &ok2);
    double ti_p = chaine_parallele(1, np, phys, p, &ok3);
    double ti_t = chaine_parallele(1, nt, tous, p, &ok4);
    /* débit = threads × opérations / temps ; gain = débit tous threads / débit cœurs physiques */
    double gc = ((nt / tc_t) / (np / tc_p) - 1.0) * 100.0;
    double gi = ((nt / ti_t) / (np / ti_p) - 1.0) * 100.0;
    metrique(p, "gain_chaine", "Gain du SMT sur la chaine dependante (latence)", "%", 1, gc);
    metrique(p, "gain_indep", "Gain du SMT sur les additions independantes (debit)", "%", 1, gi);
    metrique(p, "chaine_physiques", "Chaine : un thread par coeur physique", "s", 0, tc_p);
    metrique(p, "chaine_tous", "Chaine : tous les threads", "s", 0, tc_t);
    metrique(p, "indep_physiques", "Independantes : un thread par coeur physique", "s", 0, ti_p);
    metrique(p, "indep_tous", "Independantes : tous les threads", "s", 0, ti_t);
    p->valide = ok1 && ok2 && ok3 && ok4;
    snprintf(p->validation, sizeof p->validation, "%s : resultat de chaque thread conforme (%d coeurs, %d threads)",
             p->valide ? "conforme" : "NON CONFORME", np, nt);
    passe_info(p, "lecture", "chaque thread fait la charge complete ; gain = debit avec tous les threads / debit "
                             "avec un thread par coeur physique - 1");
}

/* ---------------------------------------------------------------- montée en charge */
static void run_smt_montee(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    (void)t; (void)c; (void)etat;
    const topo_t *tp = topologie();
    int ordre[TOPO_MAX];
    int n = topo_ordre_remplissage(tp, ordre);
    int points[64], np = 0;
    if (n <= 16) {
        for (int k = 1; k <= n; k++) points[np++] = k;
    } else {   /* points significatifs */
        int cand[] = {1, 2, 4, tp->familles[0].nb, tp->nb_coeurs, n};
        for (int i = 0; i < 6; i++) {
            int dup = 0;
            for (int j = 0; j < np; j++) dup |= points[j] == cand[i];
            if (!dup && cand[i] >= 1 && cand[i] <= n) points[np++] = cand[i];
        }
        for (int a = 0; a < np; a++)
            for (int b = a + 1; b < np; b++)
                if (points[b] < points[a]) { int x = points[a]; points[a] = points[b]; points[b] = x; }
    }
    serie_t *s = serie_nouvelle(p, "montee", "Temps du crible jusqu'a 10^9 selon le nombre de threads", "threads", "s");
    int ok = 1;
    double t1 = 0, tmin = 1e30;
    int kmin = 1;
    for (int i = 0; i < np; i++) {
        uint64_t tot;
        double dt = crible_parallele(points[i], ordre, p, &tot);
        if (tot != 50847534ULL) ok = 0;
        serie_point(s, points[i], dt);
        if (points[i] == 1) t1 = dt;
        if (dt < tmin) { tmin = dt; kmin = points[i]; }
    }
    metrique(p, "acceleration", "Acceleration maximale (temps 1 thread / meilleur temps)", "x", 1, t1 / tmin);
    metrique(p, "temps_1", "Temps avec 1 thread", "s", 0, t1);
    metrique(p, "temps_min", "Meilleur temps", "s", 0, tmin);
    metrique(p, "threads_meilleur", "Nombre de threads du meilleur temps", "threads", 1, kmin);
    p->valide = ok;
    snprintf(p->validation, sizeof p->validation, "%s : 50 847 534 premiers a chaque point (%d points)",
             ok ? "conforme" : "NON CONFORME", np);
    passe_info(p, "ordre", "un thread par coeur physique d'abord (%d coeurs), puis les freres SMT", tp->nb_coeurs);
}

/* ---------------------------------------------------------------- partage d'un cœur */
static void run_smt_partage(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    (void)t; (void)c; (void)etat;
    const topo_t *tp = topologie();
    int meme[2] = {-1, -1}, deux[2] = {-1, -1};
    for (int i = 0; i < tp->nb_coeurs; i++)
        if (tp->coeurs[i].nb >= 2) {
            meme[0] = tp->coeurs[i].cpus[0];
            meme[1] = tp->coeurs[i].cpus[1];
            break;
        }
    if (tp->nb_coeurs < 2 || meme[0] < 0) {
        passe_echec(p, STATUT_NON_DISPONIBLE, "non disponible : il faut deux coeurs physiques et le SMT");
        return;
    }
    deux[0] = tp->coeurs[0].cpus[0];
    deux[1] = tp->coeurs[1].cpus[0];
    int ok1, ok2;
    double t_meme = chaine_parallele(1, 2, meme, p, &ok1);
    double t_deux = chaine_parallele(1, 2, deux, p, &ok2);
    metrique(p, "cout", "Cout du partage (temps meme coeur / deux coeurs - 1)", "%", 0, (t_meme / t_deux - 1) * 100);
    metrique(p, "temps_meme_coeur", "Deux threads sur le meme coeur physique", "s", 0, t_meme);
    metrique(p, "temps_deux_coeurs", "Deux threads sur deux coeurs", "s", 0, t_deux);
    p->valide = ok1 && ok2;
    snprintf(p->validation, sizeof p->validation, "%s : resultats des deux threads conformes",
             p->valide ? "conforme" : "NON CONFORME");
    passe_info(p, "cpus", "meme coeur : %d et %d ; deux coeurs : %d et %d", meme[0], meme[1], deux[0], deux[1]);
}

/* ---------------------------------------------------------------- familles de cœurs */
static int setup_familles(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    (void)t; (void)c; (void)etat;
    const topo_t *tp = topologie();
    if (tp->nb_familles < 2) {
        passe_echec(d, STATUT_NON_DISPONIBLE, "non disponible : une seule famille de coeurs (%s)", tp->methode);
        return -1;
    }
    return 0;
}

static void run_familles(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    (void)c; (void)etat;
    const topo_t *tp = topologie();
    int entiere = t->arg;
    int ok = 1;
    for (int k = 0; k < tp->nb_familles; k++) {
        const famille_cpu_t *f = &tp->familles[k];
        int n = entiere ? f->nb : 1;
        freq_t fr = {.actif = 1, .cpu = f->cpus[0]};
        pthread_create(&fr.th, NULL, freq_corps, &fr);
        capteurs_t a, b;
        sys_capteurs(&a);
        int okf;
        double dt = chaine_parallele(1, n, f->cpus, p, &okf);
        sys_capteurs(&b);
        fr.actif = 0;
        pthread_join(fr.th, NULL);
        ok &= okf;
        char nom[64], lib[128];
        snprintf(nom, sizeof nom, "temps_f%d", k + 1);
        snprintf(lib, sizeof lib, "%s : temps (%d thread%s)", f->nom, n, n > 1 ? "s" : "");
        metrique(p, nom, lib, "s", 0, dt);
        if (entiere) {
            snprintf(nom, sizeof nom, "debit_f%d", k + 1);
            snprintf(lib, sizeof lib, "%s : operations par seconde", f->nom);
            metrique(p, nom, lib, "Gop/s", 1, n * 4.0 * N_CHAINE / dt / 1e9);
        } else {
            snprintf(nom, sizeof nom, "freq_f%d", k + 1);
            snprintf(lib, sizeof lib, "%s : frequence moyenne pendant le test", f->nom);
            metrique(p, nom, lib, "MHz", 1, fr.n ? fr.somme / fr.n : -1);
        }
        double e = energie_ecart(a.energie_j, b.energie_j);
        if (e >= 0) {
            snprintf(nom, sizeof nom, "energie_f%d", k + 1);
            snprintf(lib, sizeof lib, "%s : energie du paquet CPU", f->nom);
            metrique(p, nom, lib, "J", 0, e);
        }
        snprintf(nom, sizeof nom, "cpus_f%d", k + 1);
        passe_info(p, nom, "%s : CPU %d%s", f->nom, f->cpus[0], entiere ? " et suivants" : "");
    }
    p->valide = ok;
    snprintf(p->validation, sizeof p->validation, "%s : resultats conformes pour chaque famille (%s)",
             ok ? "conforme" : "NON CONFORME", tp->methode);
}

/* ---------------------------------------------------------------- chaque cœur un par un */
static void run_chaque(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    (void)t; (void)etat;
    serie_t *s = serie_nouvelle(p, "chaque_coeur", "Temps des additions independantes sur chaque CPU", "CPU", "s");
    double tmin = 1e30, tmax = 0;
    int cmin = -1, cmax = -1, ok = 1;
    for (int i = 0; i < c->nb_cpus; i++) {
        int okc;
        double dt = chaine_parallele(1, 1, &c->cpus[i], p, &okc);
        ok &= okc;
        serie_point(s, c->cpus[i], dt);
        if (dt < tmin) { tmin = dt; cmin = c->cpus[i]; }
        if (dt > tmax) { tmax = dt; cmax = c->cpus[i]; }
    }
    metrique(p, "temps_min", "Temps du CPU le plus rapide", "s", 0, tmin);
    metrique(p, "ecart", "Ecart entre le CPU le plus lent et le plus rapide", "%", 0, (tmax / tmin - 1) * 100);
    metrique(p, "temps_max", "Temps du CPU le plus lent", "s", 0, tmax);
    passe_info(p, "extremes", "le plus rapide : CPU %d ; le plus lent : CPU %d", cmin, cmax);
    p->valide = ok;
    snprintf(p->validation, sizeof p->validation, "%s : resultat conforme sur chacun des %d CPU",
             ok ? "conforme" : "NON CONFORME", c->nb_cpus);
}

/* ---------------------------------------------------------------- catalogue */
#define CH_GAIN "Chaine dependante puis additions independantes (memes charges que cpu.chaine et cpu.indep, " \
                "chaque thread fait la charge complete) : d'abord un thread par coeur physique, puis un thread par " \
                "CPU logique. Freres SMT lus dans la topologie du systeme."
#define CH_MONTEE "Crible jusqu'a 10^9 (meme charge que cpu.crible) avec 1, 2, 3... threads jusqu'au maximum " \
                  "(points reduits au-dela de 16 threads). Un thread par coeur physique d'abord, puis les freres SMT."
#define CH_PARTAGE "Additions independantes (charge de cpu.indep) sur deux threads : sur les deux threads " \
                   "logiques d'un meme coeur physique, puis sur deux coeurs physiques differents."
#define CH_FAM1 "Additions independantes (charge de cpu.indep) sur un seul coeur de chaque famille, l'une apres " \
                "l'autre. Familles detectees dans l'ordre : topologie officielle, capacite declaree par le noyau, " \
                "modele de coeur, frequence maximale."
#define CH_FAMN "Additions independantes (charge de cpu.indep) sur tous les coeurs d'une famille, famille par famille."

const test_def TESTS_SMT[] = {
    {"smt.gain", "Gain du SMT (hyperthreading)", "Calcul", "Chrono", CH_GAIN,
     "Gain en % sur la chaine (latence) et sur les additions independantes (debit) ; temps de chaque cas",
     "Exacte : resultat de chaque thread", "Partage des unites de calcul d'un coeur ; le gain depend du type de calcul",
     PROFIL_STANDARD, 3, 0, 0, setup_smt, run_smt_gain, NULL},
    {"smt.montee", "Montee en charge de 1 a N threads", "Calcul", "Courbe", CH_MONTEE,
     "Temps a chaque nombre de threads ; acceleration maximale", "Exacte : nombre de premiers a chaque point",
     "Nombre de coeurs, SMT, frequence qui baisse quand plus de coeurs travaillent, partage du cache L3",
     PROFIL_STANDARD, 3, 0, 0, NULL, run_smt_montee, NULL},
    {"smt.partage", "Partage d'un coeur", "Calcul", "Chrono", CH_PARTAGE,
     "Temps sur un meme coeur et sur deux coeurs ; cout du partage en %", "Exacte : resultat de chaque thread",
     "Unites de calcul partagees entre deux threads SMT", PROFIL_STANDARD, 3, 0, 0, setup_smt, run_smt_partage, NULL},
    {"famille.un", "Un coeur de chaque famille", "Calcul", "Chrono", CH_FAM1,
     "Temps, frequence moyenne et energie (si lisible) pour chaque famille", "Exacte : resultat de chaque famille",
     "Ecart reel entre gros et petits coeurs, en vitesse et en energie", PROFIL_STANDARD, 3, 0, 0, setup_familles,
     run_familles, NULL},
    {"famille.entiere", "Chaque famille a pleine charge", "Calcul", "Chrono", CH_FAMN,
     "Temps, operations par seconde et energie (si lisible) pour chaque famille", "Exacte : resultat de chaque thread",
     "Ce que vaut chaque groupe de coeurs a pleine charge", PROFIL_STANDARD, 3, 0, 1, setup_familles, run_familles,
     NULL},
    {"cpu.chaque", "Chaque coeur un par un", "Calcul", "Courbe",
     "Additions independantes (charge de cpu.indep) sur chaque CPU logique, l'un apres l'autre, un seul a la fois.",
     "Temps sur chaque CPU ; ecart entre le plus rapide et le plus lent", "Exacte : resultat sur chaque CPU",
     "Familles de coeurs, coeurs favoris du turbo (preferred cores), temperature", PROFIL_COMPLET, 3, 1, 0, NULL,
     run_chaque, NULL},
    {0}};
