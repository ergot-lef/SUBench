/* SUBench — topologie des CPU : cœurs physiques, frères SMT, familles de cœurs.
 * Détection hiérarchique (section 4.1 bis) : topologie officielle, capacité
 * déclarée par le noyau, modèle de cœur, fréquence maximale. Licence MIT. */
#include "topologie.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int lire_texte(const char *chemin, char *out, size_t n)
{
    FILE *f = fopen(chemin, "r");
    if (!f) return -1;
    size_t r = fread(out, 1, n - 1, f);
    fclose(f);
    out[r] = 0;
    while (r && (out[r - 1] == '\n' || out[r - 1] == ' ')) out[--r] = 0;
    return 0;
}

static long long lire_nb(const char *fmt, int cpu)
{
    char ch[256], b[64];
    snprintf(ch, sizeof ch, fmt, cpu);
    if (lire_texte(ch, b, sizeof b) != 0) return -1;
    return atoll(b);
}

/* « 0-3,8,10-11 » → liste */
static int analyser_liste(const char *s, int *out, int max)
{
    int n = 0;
    while (*s && n < max) {
        char *fin;
        long a = strtol(s, &fin, 10);
        if (fin == s) break;
        long b = a;
        if (*fin == '-') b = strtol(fin + 1, &fin, 10);
        for (long i = a; i <= b && n < max; i++) out[n++] = (int)i;
        s = (*fin == ',') ? fin + 1 : fin;
        if (*fin == 0) break;
    }
    return n;
}

static int contient(const int *v, int n, int x)
{
    for (int i = 0; i < n; i++)
        if (v[i] == x) return 1;
    return 0;
}

/* Modèle de cœur (ARM : « CPU part ») par numéro de CPU, -1 si inconnu. */
static void modeles_coeurs(long long *part, int max)
{
    for (int i = 0; i < max; i++) part[i] = -1;
    FILE *f = fopen("/proc/cpuinfo", "r");
    if (!f) return;
    char l[512];
    int cpu = -1;
    while (fgets(l, sizeof l, f)) {
        if (sscanf(l, "processor : %d", &cpu) == 1) continue;
        unsigned v;
        if (cpu >= 0 && cpu < max && sscanf(l, "CPU part : %x", &v) == 1) part[cpu] = v;
    }
    fclose(f);
}

void topo_detecter(topo_t *t)
{
    memset(t, 0, sizeof *t);
    t->nb_cpus = sys_cpus_utilisables(t->cpus, TOPO_MAX);

    /* ---------------- cœurs physiques et frères SMT */
    int vu[TOPO_MAX] = {0};
    for (int i = 0; i < t->nb_cpus; i++) {
        int c = t->cpus[i];
        if (vu[i]) continue;
        char ch[256], b[256];
        snprintf(ch, sizeof ch, "/sys/devices/system/cpu/cpu%d/topology/thread_siblings_list", c);
        int freres[64], nf = 0;
        if (lire_texte(ch, b, sizeof b) == 0) nf = analyser_liste(b, freres, 64);
        if (nf == 0) {
            freres[0] = c;
            nf = 1;
        }
        coeur_t *co = &t->coeurs[t->nb_coeurs++];
        co->nb = 0;
        for (int k = 0; k < nf; k++)
            for (int j = 0; j < t->nb_cpus; j++)
                if (t->cpus[j] == freres[k] && !vu[j]) {
                    vu[j] = 1;
                    co->cpus[co->nb++] = freres[k];
                }
        if (co->nb == 0) t->nb_coeurs--;
    }
    t->smt = 0;
    for (int i = 0; i < t->nb_coeurs; i++)
        if (t->coeurs[i].nb > 1) t->smt = 1;

    /* ---------------- familles : 1) topologie officielle (Intel hybride) */
    char b[1024];
    const char *pmu[] = {"/sys/devices/cpu_core/cpus", "/sys/devices/cpu_atom/cpus"};
    const char *noms_pmu[] = {"P-cores (performance)", "E-cores (efficacite)"};
    int trouve = 0;
    for (int k = 0; k < 2; k++) {
        if (lire_texte(pmu[k], b, sizeof b) != 0) continue;
        famille_cpu_t *f = &t->familles[t->nb_familles];
        int liste[TOPO_MAX];
        int n = analyser_liste(b, liste, TOPO_MAX);
        f->nb = 0;
        for (int i = 0; i < n; i++)
            if (contient(t->cpus, t->nb_cpus, liste[i])) f->cpus[f->nb++] = liste[i];
        if (f->nb) {
            snprintf(f->nom, sizeof f->nom, "%s", noms_pmu[k]);
            t->nb_familles++;
            trouve++;
        }
    }
    if (trouve >= 2) {
        snprintf(t->methode, sizeof t->methode, "topologie officielle (cpu_core / cpu_atom)");
        goto fin;
    }
    t->nb_familles = 0;

    /* 2) capacité déclarée par le noyau, 3) modèle de cœur, 4) fréquence maximale */
    long long cle[TOPO_MAX], part[TOPO_MAX];
    modeles_coeurs(part, TOPO_MAX);
    const char *methodes[] = {"capacite de calcul declaree par le noyau (cpu_capacity)",
                              "modele de coeur (CPU part)", "frequence maximale (heuristique)"};
    for (int m = 0; m < 3; m++) {
        int distinct = 0;
        long long vals[TOPO_MAX];
        int ok = 1;
        for (int i = 0; i < t->nb_cpus; i++) {
            int c = t->cpus[i];
            cle[i] = m == 0   ? lire_nb("/sys/devices/system/cpu/cpu%d/cpu_capacity", c)
                     : m == 1 ? (c < TOPO_MAX ? part[c] : -1)
                              : lire_nb("/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", c);
            if (cle[i] < 0) ok = 0;
            int nouveau = 1;
            for (int k = 0; k < distinct; k++)
                if (vals[k] == cle[i]) nouveau = 0;
            if (nouveau && distinct < TOPO_MAX) vals[distinct++] = cle[i];
        }
        if (!ok || distinct < 2 || distinct > TOPO_MAX_FAMILLES) continue;
        /* tri : la famille la plus « forte » d'abord (capacité ou fréquence décroissante) */
        for (int a = 0; a < distinct; a++)
            for (int z = a + 1; z < distinct; z++)
                if (vals[z] > vals[a]) {
                    long long tmp = vals[a];
                    vals[a] = vals[z];
                    vals[z] = tmp;
                }
        if (m == 1) {   /* le modèle ne dit pas qui est le plus fort : on range par fréquence max */
            long long fq[TOPO_MAX];
            for (int k = 0; k < distinct; k++) {
                fq[k] = -1;
                for (int i = 0; i < t->nb_cpus; i++)
                    if (cle[i] == vals[k]) {
                        long long f = lire_nb("/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", t->cpus[i]);
                        if (f > fq[k]) fq[k] = f;
                    }
            }
            for (int a = 0; a < distinct; a++)
                for (int z = a + 1; z < distinct; z++)
                    if (fq[z] > fq[a]) {
                        long long x = fq[a]; fq[a] = fq[z]; fq[z] = x;
                        x = vals[a]; vals[a] = vals[z]; vals[z] = x;
                    }
        }
        static const char *rangs3[] = {"gros coeurs", "coeurs intermediaires", "petits coeurs economes"};
        static const char *rangs2[] = {"gros coeurs", "petits coeurs economes"};
        for (int k = 0; k < distinct; k++) {
            famille_cpu_t *f = &t->familles[t->nb_familles++];
            f->nb = 0;
            for (int i = 0; i < t->nb_cpus; i++)
                if (cle[i] == vals[k]) f->cpus[f->nb++] = t->cpus[i];
            const char *r = distinct == 2 ? rangs2[k] : distinct == 3 ? rangs3[k] : "famille";
            snprintf(f->nom, sizeof f->nom, "%s %d", r, k + 1);
            if (distinct <= 3) snprintf(f->nom, sizeof f->nom, "%s", r);
        }
        snprintf(t->methode, sizeof t->methode, "%s", methodes[m]);
        goto fin;
    }

    /* une seule famille */
    t->nb_familles = 1;
    snprintf(t->familles[0].nom, sizeof t->familles[0].nom, "coeurs identiques");
    t->familles[0].nb = t->nb_cpus;
    memcpy(t->familles[0].cpus, t->cpus, sizeof(int) * (size_t)t->nb_cpus);
    snprintf(t->methode, sizeof t->methode, "une seule famille (aucune difference detectee)");

fin:
    for (int k = 0; k < t->nb_familles; k++) {
        long long fm = -1;
        for (int i = 0; i < t->familles[k].nb; i++) {
            long long f = lire_nb("/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", t->familles[k].cpus[i]);
            if (f > fm) fm = f;
        }
        t->familles[k].freq_max_mhz = fm > 0 ? (double)fm / 1000.0 : -1;
    }
}

/* CPU dans l'ordre « un thread par cœur physique d'abord, puis les frères SMT » */
int topo_ordre_remplissage(const topo_t *t, int *out)
{
    int n = 0;
    for (int niveau = 0; niveau < 64; niveau++) {
        int ajoute = 0;
        for (int i = 0; i < t->nb_coeurs; i++)
            if (niveau < t->coeurs[i].nb) {
                out[n++] = t->coeurs[i].cpus[niveau];
                ajoute = 1;
            }
        if (!ajoute) break;
    }
    return n;
}

void topo_json(FILE *f, const topo_t *t)
{
    fprintf(f, "{\"smt\": %s, \"coeurs_physiques\": %d, \"methode\": ", t->smt ? "true" : "false", t->nb_coeurs);
    json_chaine(f, t->methode);
    fputs(", \"familles\": [", f);
    for (int k = 0; k < t->nb_familles; k++) {
        if (k) fputs(", ", f);
        fputs("{\"nom\": ", f);
        json_chaine(f, t->familles[k].nom);
        fputs(", \"cpus\": [", f);
        for (int i = 0; i < t->familles[k].nb; i++) fprintf(f, i ? ", %d" : "%d", t->familles[k].cpus[i]);
        fputs("], \"freq_max_mhz\": ", f);
        json_nombre(f, t->familles[k].freq_max_mhz);
        fputs("}", f);
    }
    fputs("]}", f);
}
