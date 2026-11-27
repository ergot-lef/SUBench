/* SUBench — exécution des tests. Licence MIT. */
#ifndef SUBENCH_RUNNER_H
#define SUBENCH_RUNNER_H

#include "subench.h"

/* Exécute un test (fiche, préparation, passes, synthèse) et écrit son objet JSON.
 * premier = 1 pour le premier test du tableau JSON. Retourne 0 si valide. */
int executer_test(const test_def *t, contexte_t *c, FILE *json, int premier);

/* Médiane d'une métrique d'un test déjà exécuté. */
double resultat_precedent(const char *id, const char *nom, int *trouve);

#endif
