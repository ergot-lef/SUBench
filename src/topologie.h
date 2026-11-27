/* SUBench — topologie des CPU. Licence MIT. */
#ifndef SUBENCH_TOPOLOGIE_H
#define SUBENCH_TOPOLOGIE_H

#include "subench.h"

#define TOPO_MAX          1024
#define TOPO_MAX_FAMILLES 4

typedef struct { int cpus[64]; int nb; } coeur_t;

typedef struct {
    char   nom[48];
    int    cpus[TOPO_MAX];
    int    nb;
    double freq_max_mhz;
} famille_cpu_t;

typedef struct {
    int cpus[TOPO_MAX];
    int nb_cpus;
    coeur_t coeurs[TOPO_MAX];
    int nb_coeurs;
    int smt;                                  /* au moins un cœur à plusieurs threads */
    famille_cpu_t familles[TOPO_MAX_FAMILLES];
    int nb_familles;
    char methode[96];                         /* méthode de détection des familles */
} topo_t;

void topo_detecter(topo_t *t);
int  topo_ordre_remplissage(const topo_t *t, int *out);
void topo_json(FILE *f, const topo_t *t);

#endif
