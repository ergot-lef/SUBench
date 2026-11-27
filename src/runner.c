/* SUBench — exécution d'un test : fiche, passes, capteurs, médiane, écart,
 * statut, écriture JSON. Licence MIT. */
#include "runner.h"

#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

double energie_ecart(double avant, double apres);

/* ------------------------------------------------------------ mémoire des résultats */
#define MAX_MEMO 512
static struct { char id[64]; char nom[48]; double v; } memo[MAX_MEMO];
static int nb_memo = 0;

static void memoriser(const char *id, const char *nom, double v)
{
    if (nb_memo >= MAX_MEMO) return;
    snprintf(memo[nb_memo].id, sizeof memo[0].id, "%s", id);
    snprintf(memo[nb_memo].nom, sizeof memo[0].nom, "%s", nom);
    memo[nb_memo].v = v;
    nb_memo++;
}

double resultat_precedent(const char *id, const char *nom, int *trouve)
{
    for (int i = 0; i < nb_memo; i++)
        if (strcmp(memo[i].id, id) == 0 && strcmp(memo[i].nom, nom) == 0) {
            if (trouve) *trouve = 1;
            return memo[i].v;
        }
    if (trouve) *trouve = 0;
    return NAN;
}

/* ------------------------------------------------------------ échantillonneur */
typedef struct {
    volatile int actif;
    double temp_max, freq_somme;
    int freq_n;
    pthread_t th;
} echant_t;

static void *echant_corps(void *a)
{
    echant_t *e = a;
    while (e->actif) {
        capteurs_t c;
        sys_capteurs(&c);
        if (c.temp_c > e->temp_max) e->temp_max = c.temp_c;
        if (c.freq_mhz > 0) {
            e->freq_somme += c.freq_mhz;
            e->freq_n++;
        }
        for (int i = 0; i < 5 && e->actif; i++) usleep(100000);
    }
    return NULL;
}

/* ------------------------------------------------------------ affichage */
static void afficher_fiche(const test_def *t, const contexte_t *c)
{
    printf("\n------------------------------------------------------------------\n");
    printf("%s  [%s]\n", t->nom, t->id);
    printf("  Methode    : %s - %s\n", t->methode,
           t->threads == 1 ? "1 coeur" : "tous les coeurs");
    printf("  Charge     : %s\n", t->charge);
    printf("  Mesure     : %s\n", t->mesure);
    printf("  Validation : %s\n", t->validation);
    printf("  Influence  : %s\n", t->influence);
    printf("  Threads    : %d\n", threads_test(t, c));
    fflush(stdout);
}

static void ecrire_metrique_valeur(FILE *f, double v)
{
    json_nombre(f, v);
}

/* ------------------------------------------------------------ exécution */
static void jk(FILE *f, const char *cle)
{
    json_chaine(f, cle);
    fputs(": ", f);
}

int executer_test(const test_def *t, contexte_t *c, FILE *json, int premier)
{
    afficher_fiche(t, c);

    static passe_t passes[MAX_PASSES];
    memset(passes, 0, sizeof passes);
    double temp_max[MAX_PASSES], freq_moy[MAX_PASSES], energie[MAX_PASSES];
    int nb = t->passes > 0 ? t->passes : 3;
    if (nb > MAX_PASSES) nb = MAX_PASSES;

    void *etat = NULL;
    passe_t diag;
    memset(&diag, 0, sizeof diag);
    int ok_setup = 1;
    printf("  Preparation (non chronometree)...\n");
    fflush(stdout);
    if (t->setup && t->setup(t, c, &etat, &diag) != 0) {
        ok_setup = 0;
        if (diag.statut == STATUT_VALIDE) diag.statut = STATUT_ECHEC;
    }

    int faites = 0;
    if (ok_setup) {
        for (int i = 0; i < nb; i++) {
            passe_t *p = &passes[i];
            p->statut = STATUT_VALIDE;
            p->valide = 0;
            echant_t e = {.actif = 1, .temp_max = -1};
            pthread_create(&e.th, NULL, echant_corps, &e);
            capteurs_t avant, apres;
            sys_capteurs(&avant);
            t->run(t, c, etat, p);
            sys_capteurs(&apres);
            e.actif = 0;
            pthread_join(e.th, NULL);
            temp_max[i] = e.temp_max;
            freq_moy[i] = e.freq_n ? e.freq_somme / e.freq_n : -1;
            energie[i] = energie_ecart(avant.energie_j, apres.energie_j);
            faites++;
            if (p->nb_metriques > 0)
                printf("  Passe %d/%d : %s = %.4g %s%s\n", i + 1, nb, p->m[0].libelle, p->m[0].valeur,
                       p->m[0].unite, (p->statut != STATUT_VALIDE && p->statut != STATUT_DEGRADE) ? "  (echec)" : (p->valide ? (p->statut == STATUT_DEGRADE ? "  (degrade)" : "") : "  (INVALIDE)"));
            else
                printf("  Passe %d/%d : %s\n", i + 1, nb, p->raison[0] ? p->raison : "pas de resultat");
            fflush(stdout);
            if (p->statut != STATUT_VALIDE && p->statut != STATUT_DEGRADE) break;   /* échec : inutile d'insister */
        }
    }
    if (t->teardown) t->teardown(t, c, etat);

    /* ---------------- synthèse */
    statut_t statut = STATUT_VALIDE;
    const char *raison = "";
    if (!ok_setup) {
        statut = diag.statut;
        raison = diag.raison;
    } else {
        for (int i = 0; i < faites; i++) {
            if (passes[i].statut == STATUT_DEGRADE) {
                if (statut == STATUT_VALIDE) {
                    statut = STATUT_DEGRADE;
                    raison = passes[i].raison;
                }
                if (!passes[i].valide) {
                    statut = STATUT_INVALIDE;
                    raison = passes[i].validation;
                }
                continue;
            }
            if (passes[i].statut != STATUT_VALIDE) {
                statut = passes[i].statut;
                raison = passes[i].raison;
                break;
            }
            if (!passes[i].valide && statut == STATUT_VALIDE) {
                statut = STATUT_INVALIDE;
                raison = passes[i].validation;
            }
        }
    }

    int nbm = faites > 0 ? passes[0].nb_metriques : 0;
    double med[MAX_METRIQUES], ec[MAX_METRIQUES];
    for (int k = 0; k < nbm; k++) {
        double v[MAX_PASSES];
        for (int i = 0; i < faites; i++) v[i] = passes[i].m[k].valeur;
        med[k] = mediane(v, faites);
        ec[k] = ecart_pct(v, faites);
        memoriser(t->id, passes[0].m[k].nom, med[k]);
    }
    int similaire = (nbm == 0 || faites < 2 || ec[0] <= 5.0);

    /* passe médiane pour les courbes */
    int ipm = 0;
    if (nbm > 0 && faites > 1) {
        for (int i = 0; i < faites; i++)
            if (passes[i].m[0].valeur == med[0]) ipm = i;
        if (faites == 2) ipm = 0;
    }

    /* console */
    if (nbm > 0 && statut != STATUT_ECHEC && statut != STATUT_NON_DISPONIBLE) {
        printf("  => %s : %.4g %s (mediane)", passes[0].m[0].libelle, med[0], passes[0].m[0].unite);
        if (faites > 1) printf(", ecart %.1f %%", ec[0]);
        printf("\n");
        if (!similaire)
            printf("  /!\\ RESULTATS NON SIMILAIRES - ecart de %.1f %% (seuil 5 %%)\n", ec[0]);
    }
    printf("  => Statut : %s%s%s\n", statut_nom(statut), raison[0] ? " - " : "", raison);
    if (faites > 0 && passes[0].validation[0])
        printf("  => Validation : %s\n", passes[ipm].validation);
    fflush(stdout);

    /* ---------------- JSON */
    if (!premier) fputs(",\n", json);
    fputs("{\n", json);
    jk(json, "id"); json_chaine(json, t->id); fputs(",\n", json);
    jk(json, "nom"); json_chaine(json, t->nom); fputs(",\n", json);
    jk(json, "famille"); json_chaine(json, t->famille); fputs(",\n", json);
    jk(json, "methode"); json_chaine(json, t->methode); fputs(",\n", json);
    jk(json, "mode"); json_chaine(json, t->threads == 1 ? "1 coeur" : "tous les coeurs"); fputs(",\n", json);
    jk(json, "threads"); fprintf(json, "%d,\n", threads_test(t, c));
    jk(json, "fiche"); fputs("{", json);
    jk(json, "charge"); json_chaine(json, t->charge); fputs(", ", json);
    jk(json, "mesure"); json_chaine(json, t->mesure); fputs(", ", json);
    jk(json, "validation"); json_chaine(json, t->validation); fputs(", ", json);
    jk(json, "influence"); json_chaine(json, t->influence); fputs(", ", json);
    jk(json, "implementation"); json_chaine(json, "reference C portable"); fputs("},\n", json);
    jk(json, "statut"); json_chaine(json, statut_nom(statut)); fputs(",\n", json);
    jk(json, "raison"); json_chaine(json, raison); fputs(",\n", json);
    jk(json, "passes_prevues"); fprintf(json, "%d,\n", nb);
    jk(json, "passes_faites"); fprintf(json, "%d,\n", faites);
    jk(json, "similaire"); fputs(similaire ? "true" : "false", json); fputs(",\n", json);
    jk(json, "validation"); fputs("{", json);
    jk(json, "ok"); fputs((statut == STATUT_VALIDE || statut == STATUT_DEGRADE) ? "true" : "false", json); fputs(", ", json);
    jk(json, "detail"); json_chaine(json, faites ? passes[ipm].validation : ""); fputs("},\n", json);

    jk(json, "metriques"); fputs("[\n", json);
    for (int k = 0; k < nbm; k++) {
        metrique_t *m = &passes[0].m[k];
        fputs("  {", json);
        jk(json, "nom"); json_chaine(json, m->nom); fputs(", ", json);
        jk(json, "libelle"); json_chaine(json, m->libelle); fputs(", ", json);
        jk(json, "unite"); json_chaine(json, m->unite); fputs(", ", json);
        jk(json, "mieux"); json_chaine(json, m->mieux_haut ? "haut" : "bas"); fputs(", ", json);
        jk(json, "principale"); fputs(k == 0 ? "true" : "false", json); fputs(", ", json);
        jk(json, "mediane"); ecrire_metrique_valeur(json, med[k]); fputs(", ", json);
        jk(json, "ecart_pct"); json_nombre(json, ec[k]); fputs(", ", json);
        jk(json, "valeurs"); fputs("[", json);
        for (int i = 0; i < faites; i++) {
            if (i) fputs(", ", json);
            ecrire_metrique_valeur(json, passes[i].m[k].valeur);
        }
        fputs("]}", json);
        fputs(k + 1 < nbm ? ",\n" : "\n", json);
    }
    fputs("],\n", json);

    jk(json, "placement"); fputs("{", json);
    jk(json, "demandes"); json_chaine(json, faites ? passes[ipm].cpus_demandes : ""); fputs(", ", json);
    jk(json, "utilises"); json_chaine(json, faites ? passes[ipm].cpus_utilises : ""); fputs(", ", json);
    const char *pire = "";
    for (int i = 0; i < faites; i++)
        if (passes[i].placement[0] && (!pire[0] || strcmp(passes[i].placement, "place et respecte") != 0))
            pire = passes[i].placement;
    jk(json, "statut"); json_chaine(json, pire); fputs("},\n", json);

    jk(json, "capteurs"); fputs("[", json);
    for (int i = 0; i < faites; i++) {
        if (i) fputs(", ", json);
        fputs("{", json);
        jk(json, "temp_max_c"); json_nombre(json, temp_max[i] >= 0 ? temp_max[i] : NAN); fputs(", ", json);
        jk(json, "freq_moy_mhz"); json_nombre(json, freq_moy[i] > 0 ? freq_moy[i] : NAN); fputs(", ", json);
        jk(json, "energie_j"); json_nombre(json, energie[i] >= 0 ? energie[i] : NAN);
        fputs("}", json);
    }
    fputs("],\n", json);

    jk(json, "infos"); fputs("{", json);
    if (faites) {
        passe_t *p = &passes[ipm];
        for (int i = 0; i < p->nb_infos; i++) {
            if (i) fputs(", ", json);
            jk(json, p->info_cle[i]);
            json_chaine(json, p->info_val[i]);
        }
    }
    fputs("},\n", json);

    jk(json, "series"); fputs("[", json);
    if (faites) {
        passe_t *p = &passes[ipm];
        for (int s = 0; s < p->nb_series; s++) {
            serie_t *se = p->series[s];
            if (s) fputs(",", json);
            fputs("\n  {", json);
            jk(json, "nom"); json_chaine(json, se->nom); fputs(", ", json);
            jk(json, "libelle"); json_chaine(json, se->libelle); fputs(", ", json);
            jk(json, "x_unite"); json_chaine(json, se->x_unite); fputs(", ", json);
            jk(json, "y_unite"); json_chaine(json, se->y_unite); fputs(", ", json);
            jk(json, "points"); fputs("[", json);
            for (int k = 0; k < se->n; k++) {
                if (k) fputs(",", json);
                fputs("[", json);
                json_nombre(json, se->x[k]);
                fputs(",", json);
                json_nombre(json, se->y[k]);
                fputs("]", json);
            }
            fputs("]}", json);
        }
    }
    fputs("]\n}", json);
    fflush(json);

    for (int i = 0; i < faites; i++)
        for (int s = 0; s < passes[i].nb_series; s++) free(passes[i].series[s]);
    return (statut == STATUT_VALIDE || statut == STATUT_DEGRADE) ? 0 : 1;
}
