/* SUBench — accès au système sous Linux (et Android) : identité de la machine,
 * capteurs, placement des threads, charge CPU. Tout ce qui n'est pas lisible est
 * signalé avec sa raison, jamais estimé. Licence MIT. */
#include "subench.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysmacros.h>
#include <sys/utsname.h>
#include <math.h>
#include <unistd.h>

/* ------------------------------------------------------------ lecture de fichiers */
static int lire_fichier(const char *chemin, char *out, size_t n)
{
    FILE *f = fopen(chemin, "r");
    if (!f) return -1;
    size_t r = fread(out, 1, n - 1, f);
    fclose(f);
    out[r] = 0;
    while (r > 0 && (out[r - 1] == '\n' || out[r - 1] == ' ')) out[--r] = 0;
    return 0;
}

static int lire_fichierf(char *out, size_t n, const char *fmt, ...)
{
    char chemin[PATH_MAX];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(chemin, sizeof chemin, fmt, ap);
    va_end(ap);
    return lire_fichier(chemin, out, n);
}

static long long lire_entierf(const char *fmt, ...)
{
    char chemin[PATH_MAX], buf[64];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(chemin, sizeof chemin, fmt, ap);
    va_end(ap);
    if (lire_fichier(chemin, buf, sizeof buf) != 0) return -1;
    return atoll(buf);
}

/* ------------------------------------------------------------ CPU utilisables */
int sys_cpus_utilisables(int *cpus, int max)
{
    cpu_set_t ens;
    int n = 0;
    if (sched_getaffinity(0, sizeof ens, &ens) == 0) {
        for (int i = 0; i < CPU_SETSIZE && n < max; i++)
            if (CPU_ISSET(i, &ens)) cpus[n++] = i;
    }
    if (n == 0) {
        long k = sysconf(_SC_NPROCESSORS_ONLN);
        for (int i = 0; i < k && n < max; i++) cpus[n++] = i;
    }
    return n;
}

int sys_fixer_cpu(int cpu)
{
    cpu_set_t ens;
    CPU_ZERO(&ens);
    CPU_SET(cpu, &ens);
    return sched_setaffinity(0, sizeof ens, &ens);
}

int sys_cpu_courant(void) { return sched_getcpu(); }

/* Cœur des tests « 1 cœur » : le plus rapide que le système laisse vraiment utiliser.
 * Classement : capacité déclarée par le noyau, puis fréquence maximale, puis numéro.
 * Chaque candidat est essayé (Android peut refuser un cœur selon l'état de l'appli). */
int sys_cpu_le_plus_rapide(const int *cpus, int n, char *raison, size_t nr)
{
    int ordre[1024];
    long long cap[1024], fmax[1024];
    if (n > 1024) n = 1024;
    for (int i = 0; i < n; i++) {
        ordre[i] = i;
        cap[i] = lire_entierf("/sys/devices/system/cpu/cpu%d/cpu_capacity", cpus[i]);
        fmax[i] = lire_entierf("/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", cpus[i]);
    }
    for (int i = 1; i < n; i++)                 /* tri par insertion, stable */
        for (int j = i; j > 0; j--) {
            int a = ordre[j - 1], b = ordre[j];
            int avant = cap[b] > cap[a] || (cap[b] == cap[a] && fmax[b] > fmax[a]);
            if (!avant) break;
            ordre[j - 1] = b;
            ordre[j] = a;
        }
    cpu_set_t sauve;
    int a_sauve = sched_getaffinity(0, sizeof sauve, &sauve) == 0;
    int choisi = -1, refuses = 0;
    for (int k = 0; k < n && choisi < 0; k++) {
        int c = cpus[ordre[k]];
        if (sys_fixer_cpu(c) == 0) {
            double t0 = maintenant();
            volatile unsigned long x = 0;
            while (maintenant() - t0 < 0.02) x++;
            if (sched_getcpu() == c) { choisi = c; break; }
        }
        refuses++;
    }
    if (a_sauve) sched_setaffinity(0, sizeof sauve, &sauve);
    if (choisi < 0) {
        choisi = cpus[0];
        snprintf(raison, nr, "aucun coeur n'accepte le placement : CPU %d par defaut", choisi);
    } else if (cap[0] >= 0 && n > 1 && cap[ordre[0]] == cap[ordre[n - 1]] && fmax[ordre[0]] == fmax[ordre[n - 1]]) {
        snprintf(raison, nr, "coeurs identiques : CPU %d", choisi);
    } else {
        snprintf(raison, nr, "coeur le plus rapide utilisable : CPU %d%s", choisi,
                 refuses ? " (un coeur plus rapide est refuse par le systeme)" : "");
    }
    return choisi;
}

/* Mémoire disponible sans faire tuer d'autres programmes (MemAvailable), en octets ; -1 si inconnue. */
double sys_memoire_disponible(void)
{
    FILE *m = fopen("/proc/meminfo", "r");
    if (!m) return -1;
    char l[256];
    double r = -1;
    while (fgets(l, sizeof l, m))
        if (!strncmp(l, "MemAvailable:", 13)) {
            r = atof(l + 13) * 1024.0;
            break;
        }
    fclose(m);
    return r;
}

/* Termux:API : état de la batterie d'un téléphone quand /sys/class/power_supply est fermé.
 * Appel lent (plus d'une seconde) : seulement avant et après les tests, jamais pendant. */
int sys_batterie_termux(double *temp_c, char *etat, size_t n)
{
    *temp_c = -1;
    if (etat && n) etat[0] = 0;
    if (access("/data/data/com.termux", F_OK) != 0) return -1;
    FILE *p = popen("command -v termux-battery-status >/dev/null 2>&1 && timeout 8 termux-battery-status 2>/dev/null", "r");
    if (!p) return -1;
    char buf[2048];
    size_t k = fread(buf, 1, sizeof buf - 1, p);
    pclose(p);
    buf[k] = 0;
    char *t = strstr(buf, "\"temperature\"");
    if (!t) return -1;
    t = strchr(t, ':');
    if (t) *temp_c = atof(t + 1);
    char *pl = strstr(buf, "\"plugged\""), *st = strstr(buf, "\"status\"");
    if (etat && n) {
        int branche = pl && !strstr(pl, "UNPLUGGED") && strstr(pl, "PLUGGED");
        int decharge = st && strstr(st, "DISCHARGING") && (!strchr(st, ',') || strstr(st, "DISCHARGING") < strchr(st, ','));
        snprintf(etat, n, "%s", decharge || !branche ? "batterie" : "secteur");
    }
    return 0;
}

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
    for (int i = 0; i < n; i++) {
        fils[i] = (fil_t){.idx = i, .cpu = cpus[i], .fn = fn, .arg = arg};
        pthread_create(&th[i], NULL, fil_corps, &fils[i]);
    }
    for (int i = 0; i < n; i++)
        pthread_join(th[i], NULL);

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

static void cpuinfo_champ(const char *cle, char *out, size_t n);

/* ------------------------------------------------------------ Android (getprop) */
/* Propriété système Android ; chaîne vide ailleurs ou si absente. */
static void propriete(const char *nom, char *out, size_t n)
{
    out[0] = 0;
    if (access("/system/bin/getprop", X_OK) != 0) return;
    char cmd[160];
    snprintf(cmd, sizeof cmd, "/system/bin/getprop %s 2>/dev/null", nom);
    FILE *p = popen(cmd, "r");
    if (!p) return;
    if (fgets(out, (int)n, p)) {
        size_t k = strlen(out);
        while (k && (out[k - 1] == '\n' || out[k - 1] == '\r' || out[k - 1] == ' ')) out[--k] = 0;
    }
    pclose(p);
}

/* Modèle du processeur : « model name » (x86), sinon la puce annoncée par Android,
 * sinon « Hardware », sinon le numéro de cœur ARM. */
static void modele_cpu(char *m, size_t n)
{
    cpuinfo_champ("model name", m, n);
    if (m[0]) return;
    char fab[64], soc[96];
    propriete("ro.soc.manufacturer", fab, sizeof fab);
    propriete("ro.soc.model", soc, sizeof soc);
    if (!soc[0]) propriete("ro.board.platform", soc, sizeof soc);
    if (soc[0]) {
        snprintf(m, n, "%s%s%s", fab, fab[0] ? " " : "", soc);
        return;
    }
    cpuinfo_champ("Hardware", m, n);
    if (m[0]) return;
    char part[32], impl[32];
    cpuinfo_champ("CPU part", part, sizeof part);
    cpuinfo_champ("CPU implementer", impl, sizeof impl);
    if (part[0]) snprintf(m, n, "ARM (constructeur %s, coeur %s)", impl[0] ? impl : "?", part);
}

/* ------------------------------------------------------------ charge CPU */
static int lire_stat(unsigned long long *occupe, unsigned long long *total)
{
    char buf[512];
    if (lire_fichier("/proc/stat", buf, sizeof buf) != 0) return -1;
    unsigned long long v[10] = {0};
    if (sscanf(buf, "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
               &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) < 4)
        return -1;
    unsigned long long inactif = v[3] + v[4];
    *total = 0;
    for (int i = 0; i < 8; i++) *total += v[i];
    *occupe = *total - inactif;
    return 0;
}

double sys_charge_cpu(double fenetre_s)
{
    unsigned long long o1, t1, o2, t2;
    if (lire_stat(&o1, &t1) != 0) return -1;
    usleep((useconds_t)(fenetre_s * 1e6));
    if (lire_stat(&o2, &t2) != 0 || t2 == t1) return -1;
    return 100.0 * (double)(o2 - o1) / (double)(t2 - t1);
}

/* ------------------------------------------------------------ capteurs */
static char chemin_temp[PATH_MAX];
static int  temp_cherchee = 0;

static void chercher_temp(void)
{
    temp_cherchee = 1;
    static const char *noms[] = {"coretemp", "k10temp", "zenpower", "cpu_thermal",
                                 "cpu-thermal", "soc_thermal", "acpitz", NULL};
    for (int k = 0; noms[k]; k++) {
        for (int i = 0; i < 32; i++) {
            char nom[64];
            if (lire_fichierf(nom, sizeof nom, "/sys/class/hwmon/hwmon%d/name", i) != 0) continue;
            if (strcmp(nom, noms[k]) != 0) continue;
            snprintf(chemin_temp, sizeof chemin_temp, "/sys/class/hwmon/hwmon%d/temp1_input", i);
            if (access(chemin_temp, R_OK) == 0) return;
        }
    }
    static const char *zones[] = {"x86_pkg_temp", "cpu-thermal", "cpu_thermal", "soc_thermal",
                                  "cpu", "cpuss-0-usr", NULL};
    for (int k = 0; zones[k]; k++) {
        for (int i = 0; i < 64; i++) {
            char type[64];
            if (lire_fichierf(type, sizeof type, "/sys/class/thermal/thermal_zone%d/type", i) != 0) continue;
            if (strcmp(type, zones[k]) != 0) continue;
            snprintf(chemin_temp, sizeof chemin_temp, "/sys/class/thermal/thermal_zone%d/temp", i);
            if (access(chemin_temp, R_OK) == 0) return;
        }
    }
    chemin_temp[0] = 0;
}

static const char *RAPL = "/sys/class/powercap/intel-rapl:0/energy_uj";
static const char *RAPL_MAX = "/sys/class/powercap/intel-rapl:0/max_energy_range_uj";

/* Batterie : puissance = tension x courant, intégrée par l'échantillonneur (toutes les 0,5 s).
 * Mesure l'appareil entier (écran compris), et seulement quand il fonctionne sur batterie. */
static char bat_dir[300];
static int bat_cherchee = 0;
static pthread_mutex_t bat_mutex = PTHREAD_MUTEX_INITIALIZER;
static double bat_cumul_j = 0, bat_t = -1, bat_p = -1;

static void chercher_batterie(void)
{
    bat_cherchee = 1;
    DIR *d = opendir("/sys/class/power_supply");
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char type[32];
        if (lire_fichierf(type, sizeof type, "/sys/class/power_supply/%s/type", e->d_name) != 0) continue;
        if (strcmp(type, "Battery") != 0) continue;
        if (lire_entierf("/sys/class/power_supply/%s/voltage_now", e->d_name) > 0 &&
            lire_entierf("/sys/class/power_supply/%s/current_now", e->d_name) != -1) {
            snprintf(bat_dir, sizeof bat_dir, "/sys/class/power_supply/%s", e->d_name);
            break;
        }
    }
    closedir(d);
}

static double puissance_batterie(void)
{
    char st[32];
    if (lire_fichierf(st, sizeof st, "%s/status", bat_dir) != 0 || strcmp(st, "Discharging") != 0) return -1;
    long long uv = lire_entierf("%s/voltage_now", bat_dir);
    char brut[32];
    if (uv <= 0 || lire_fichierf(brut, sizeof brut, "%s/current_now", bat_dir) != 0) return -1;
    double ua = fabs(atof(brut));    /* le signe dépend du constructeur */
    return (double)uv * 1e-6 * ua * 1e-6;
}

static double energie_batterie(void)
{
    if (!bat_cherchee) chercher_batterie();
    if (!bat_dir[0]) return -1;
    double p = puissance_batterie();
    pthread_mutex_lock(&bat_mutex);
    double t = maintenant();
    if (p < 0) {
        bat_t = -1;
        pthread_mutex_unlock(&bat_mutex);
        return -1;
    }
    if (bat_t >= 0) bat_cumul_j += 0.5 * (p + bat_p) * (t - bat_t);
    bat_t = t;
    bat_p = p;
    double r = bat_cumul_j;
    pthread_mutex_unlock(&bat_mutex);
    return r;
}

const char *sys_statut_energie(void)
{
    if (access(RAPL, F_OK) != 0) {
        if (!bat_cherchee) chercher_batterie();
        if (bat_dir[0]) {
            if (puissance_batterie() >= 0)
                return "mesure (batterie : tension x courant, appareil entier ecran compris, echantillonne toutes les 0,5 s)";
            return "non disponible : appareil branche sur secteur (mesure possible seulement sur batterie)";
        }
        return "non disponible sur ce materiel (pas de RAPL powercap)";
    }
    if (access(RAPL, R_OK) != 0) return "non accessible : permission powercap (lecture reservee a root)";
    return "mesure (RAPL powercap, paquet CPU)";
}

void sys_capteurs(capteurs_t *c)
{
    if (!temp_cherchee) chercher_temp();
    c->temp_c = -1;
    if (chemin_temp[0]) {
        long long v = lire_entierf("%s", chemin_temp);
        if (v > 0) c->temp_c = (double)v / 1000.0;
    }
    /* fréquence moyenne des CPU utilisables */
    int cpus[1024];
    int n = sys_cpus_utilisables(cpus, 1024), k = 0;
    double somme = 0;
    for (int i = 0; i < n; i++) {
        long long f = lire_entierf("/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", cpus[i]);
        if (f > 0) { somme += (double)f / 1000.0; k++; }
    }
    c->freq_mhz = k ? somme / k : -1;
    c->energie_j = -1;
    long long e = lire_entierf("%s", RAPL);
    if (e >= 0) c->energie_j = (double)e / 1e6;
    else c->energie_j = energie_batterie();
}

double energie_ecart(double avant, double apres);
double energie_ecart(double avant, double apres)
{
    if (avant < 0 || apres < 0) return -1;
    double d = apres - avant;
    if (d < 0) {                 /* le compteur a fait le tour */
        long long mx = lire_entierf("%s", RAPL_MAX);
        if (mx > 0) d += (double)mx / 1e6;
    }
    return d;
}

/* ------------------------------------------------------------ alimentation */
const char *sys_alimentation(void)
{
    static char termux[32];
    DIR *d = opendir("/sys/class/power_supply");
    double tb;
    if (!d) return sys_batterie_termux(&tb, termux, sizeof termux) == 0 ? termux : "inconnue";
    int batterie = 0, decharge = 0, secteur = 0, lisible = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char type[32], st[32];
        if (lire_fichierf(type, sizeof type, "/sys/class/power_supply/%s/type", e->d_name) != 0) continue;
        lisible = 1;
        if (strcmp(type, "Battery") == 0) {
            batterie = 1;
            if (lire_fichierf(st, sizeof st, "/sys/class/power_supply/%s/status", e->d_name) == 0 &&
                strcmp(st, "Discharging") == 0)
                decharge = 1;
        } else if (strcmp(type, "Mains") == 0) {
            if (lire_entierf("/sys/class/power_supply/%s/online", e->d_name) == 1) secteur = 1;
        }
    }
    closedir(d);
    if (!lisible && sys_batterie_termux(&tb, termux, sizeof termux) == 0) return termux;
    if (decharge) return "batterie";
    if (secteur) return "secteur";
    if (!batterie) return "secteur (pas de batterie)";
    return "inconnue";
}

const char *sys_gouverneur(void)
{
    static char g[64];
    if (lire_fichier("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor", g, sizeof g) != 0)
        snprintf(g, sizeof g, "inconnu");
    return g;
}

const char *sys_pages_geantes(void)
{
    static char buf[160];
    char brut[128];
    if (lire_fichier("/sys/kernel/mm/transparent_hugepage/enabled", brut, sizeof brut) != 0)
        return "inconnu";
    char *a = strchr(brut, '['), *b = a ? strchr(a, ']') : NULL;
    if (a && b) {
        *b = 0;
        snprintf(buf, sizeof buf, "THP %s", a + 1);
    } else {
        snprintf(buf, sizeof buf, "THP %s", brut);
    }
    return buf;
}

void sys_nom_machine(char *out, size_t n)
{
    if (gethostname(out, n) != 0) snprintf(out, n, "machine");
    out[n - 1] = 0;
}

/* ------------------------------------------------------------ /proc/cpuinfo */
static void cpuinfo_champ(const char *cle, char *out, size_t n)
{
    out[0] = 0;
    FILE *f = fopen("/proc/cpuinfo", "r");
    if (!f) return;
    char ligne[8192];
    size_t lc = strlen(cle);
    while (fgets(ligne, sizeof ligne, f)) {
        if (strncmp(ligne, cle, lc) == 0 && (ligne[lc] == ' ' || ligne[lc] == '\t' || ligne[lc] == ':')) {
            char *v = strchr(ligne, ':');
            if (!v) continue;
            v++;
            while (*v == ' ') v++;
            size_t l = strlen(v);
            while (l && (v[l - 1] == '\n' || v[l - 1] == ' ')) v[--l] = 0;
            snprintf(out, n, "%s", v);
            break;
        }
    }
    fclose(f);
}

static int a_drapeau(const char *flags, const char *d)
{
    size_t l = strlen(d);
    for (const char *p = flags; (p = strstr(p, d)); p += l) {
        if ((p == flags || p[-1] == ' ') && (p[l] == ' ' || p[l] == 0)) return 1;
    }
    return 0;
}

/* ------------------------------------------------------------ stockage du dossier de test */
static void periph_bloc(const char *dossier, char *fs, size_t nfs, char *source, size_t nsrc)
{
    fs[0] = source[0] = 0;
    char reel[PATH_MAX];
    if (!realpath(dossier, reel)) snprintf(reel, sizeof reel, "%s", dossier);
    FILE *f = fopen("/proc/self/mounts", "r");
    if (!f) return;
    char dev[512], mnt[512], type[64];
    size_t meilleur = 0;
    while (fscanf(f, "%511s %511s %63s %*[^\n]", dev, mnt, type) == 3) {
        size_t l = strlen(mnt);
        if (strncmp(reel, mnt, l) == 0 && (reel[l] == '/' || reel[l] == 0 || l == 1) && l >= meilleur) {
            meilleur = l;
            snprintf(fs, nfs, "%s", type);
            snprintf(source, nsrc, "%s", dev);
        }
    }
    fclose(f);
}

/* /dev/mapper/x ou /dev/dm-0 → disque physique sous-jacent (nvme0n1, sda…) */
static void disque_physique(const char *source, char *out, size_t n)
{
    out[0] = 0;
    char reel[PATH_MAX];
    if (strncmp(source, "/dev/", 5) != 0 || !realpath(source, reel)) return;
    char nom[256];
    snprintf(nom, sizeof nom, "%s", strrchr(reel, '/') + 1);
    for (int tour = 0; tour < 8; tour++) {
        char chemin[PATH_MAX];
        snprintf(chemin, sizeof chemin, "/sys/class/block/%s/slaves", nom);
        DIR *d = opendir(chemin);
        int suivi = 0;
        if (d) {
            struct dirent *e;
            while ((e = readdir(d))) {
                if (e->d_name[0] == '.') continue;
                snprintf(nom, sizeof nom, "%s", e->d_name);
                suivi = 1;
                break;
            }
            closedir(d);
        }
        if (!suivi) break;
    }
    /* partition → disque parent */
    char chemin[PATH_MAX], lien[PATH_MAX];
    snprintf(chemin, sizeof chemin, "/sys/class/block/%s/partition", nom);
    if (access(chemin, F_OK) == 0) {
        snprintf(chemin, sizeof chemin, "/sys/class/block/%s", nom);
        ssize_t l = readlink(chemin, lien, sizeof lien - 1);
        if (l > 0) {
            lien[l] = 0;
            char *fin = strrchr(lien, '/');
            if (fin) {
                *fin = 0;
                char *parent = strrchr(lien, '/');
                if (parent) snprintf(nom, sizeof nom, "%s", parent + 1);
            }
        }
    }
    snprintf(out, n, "%s", nom);
}

/* Capteur de température du disque qui porte le dossier (NVMe ou SATA avec drivetemp). */
void sys_capteur_disque(const char *dossier, char *chemin, size_t n)
{
    chemin[0] = 0;
    char fs[64], source[512], disque[256];
    periph_bloc(dossier, fs, sizeof fs, source, sizeof source);
    disque_physique(source, disque, sizeof disque);
    if (!disque[0]) return;
    const char *bases[] = {"/sys/block/%s/device", "/sys/block/%s/device/device"};
    for (int b = 0; b < 2; b++)
        for (int h = 0; h < 16; h++) {
            char base[300], ch[600];
            snprintf(base, sizeof base, bases[b], disque);
            snprintf(ch, sizeof ch, "%s/hwmon%d/temp1_input", base, h);
            if (access(ch, R_OK) == 0) { snprintf(chemin, n, "%s", ch); return; }
            snprintf(ch, sizeof ch, "%s/hwmon/hwmon%d/temp1_input", base, h);
            if (access(ch, R_OK) == 0) { snprintf(chemin, n, "%s", ch); return; }
        }
}

/* ------------------------------------------------------------ identité JSON */
static void jkv(FILE *f, const char *cle, const char *val, int virgule)
{
    json_chaine(f, cle);
    fputs(": ", f);
    json_chaine(f, val);
    if (virgule) fputs(",\n", f);
}

static void jkn(FILE *f, const char *cle, double v, int virgule)
{
    json_chaine(f, cle);
    fputs(": ", f);
    json_nombre(f, v);
    if (virgule) fputs(",\n", f);
}

void sys_identite_json(FILE *f, const char *dossier)
{
    struct utsname u;
    uname(&u);
    char buf[1024], hote[256];
    sys_nom_machine(hote, sizeof hote);

    fputs("{\n", f);
    jkv(f, "nom_hote", hote, 1);
    char os[512] = "inconnu";
    FILE *osr = fopen("/etc/os-release", "r");
    if (osr) {
        char l[512];
        while (fgets(l, sizeof l, osr))
            if (strncmp(l, "PRETTY_NAME=", 12) == 0) {
                char *v = l + 12;
                size_t k = strlen(v);
                while (k && (v[k - 1] == '\n' || v[k - 1] == '"')) v[--k] = 0;
                if (*v == '"') v++;
                snprintf(os, sizeof os, "%s", v);
            }
        fclose(osr);
    }
    char ver[32];
    propriete("ro.build.version.release", ver, sizeof ver);
    if (ver[0]) {
        char sdk[16];
        propriete("ro.build.version.sdk", sdk, sizeof sdk);
        snprintf(os, sizeof os, "Android %s (API %s)%s", ver, sdk[0] ? sdk : "?",
                 getenv("TERMUX_VERSION") || access("/data/data/com.termux", F_OK) == 0 ? ", Termux" : "");
    }
    jkv(f, "os", os, 1);
    jkv(f, "noyau", u.release, 1);
    jkv(f, "architecture", u.machine, 1);

    char fab[128] = "", prod[128] = "", carte[128] = "";
    lire_fichier("/sys/class/dmi/id/sys_vendor", fab, sizeof fab);
    lire_fichier("/sys/class/dmi/id/product_name", prod, sizeof prod);
    lire_fichier("/sys/class/dmi/id/board_name", carte, sizeof carte);
    if (!fab[0]) propriete("ro.product.manufacturer", fab, sizeof fab);
    if (!prod[0]) {
        char marque[64], modele_tel[64];
        propriete("ro.product.model", modele_tel, sizeof modele_tel);
        propriete("ro.product.device", marque, sizeof marque);
        if (modele_tel[0]) snprintf(prod, sizeof prod, "%.60s%s%.60s%s", modele_tel, marque[0] ? " (" : "", marque, marque[0] ? ")" : "");
    }
    jkv(f, "fabricant", fab, 1);
    jkv(f, "produit", prod, 1);
    jkv(f, "carte_mere", carte, 1);

    /* CPU */
    char modele[256];
    modele_cpu(modele, sizeof modele);
    int cpus[1024];
    int n = sys_cpus_utilisables(cpus, 1024);
    fputs("\"cpu\": {\n", f);
    jkv(f, "modele", modele, 1);
    jkn(f, "cpus_logiques", n, 1);

    /* topologie */
    int paquets[1024], coeurs[1024], physiques = 0;
    fputs("\"topologie\": [\n", f);
    for (int i = 0; i < n; i++) {
        int c = cpus[i];
        long long pk = lire_entierf("/sys/devices/system/cpu/cpu%d/topology/physical_package_id", c);
        long long co = lire_entierf("/sys/devices/system/cpu/cpu%d/topology/core_id", c);
        long long cl = lire_entierf("/sys/devices/system/cpu/cpu%d/topology/cluster_id", c);
        long long cap = lire_entierf("/sys/devices/system/cpu/cpu%d/cpu_capacity", c);
        long long fmax = lire_entierf("/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", c);
        char freres[128] = "";
        lire_fichierf(freres, sizeof freres, "/sys/devices/system/cpu/cpu%d/topology/thread_siblings_list", c);
        int nouveau = 1;
        for (int k = 0; k < physiques; k++)
            if (paquets[k] == (int)pk && coeurs[k] == (int)co) nouveau = 0;
        if (nouveau && physiques < 1024) {
            paquets[physiques] = (int)pk;
            coeurs[physiques] = (int)co;
            physiques++;
        }
        fprintf(f, "  {\"cpu\": %d, \"paquet\": %lld, \"coeur\": %lld, \"cluster\": %lld, "
                   "\"capacite\": %lld, \"freq_max_mhz\": %lld, \"freres_smt\": ",
                c, pk, co, cl, cap, fmax > 0 ? fmax / 1000 : -1);
        json_chaine(f, freres);
        fputs(i + 1 < n ? "},\n" : "}\n", f);
    }
    fputs("],\n", f);
    jkn(f, "coeurs_physiques", physiques, 1);
    jkn(f, "threads_par_coeur", physiques ? (double)n / physiques : 1, 1);
    long long fmax = -1, fmin = -1;              /* sur tous les cœurs : gros et petits n'ont pas les mêmes */
    for (int i = 0; i < n; i++) {
        long long a = lire_entierf("/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", cpus[i]);
        long long b = lire_entierf("/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_min_freq", cpus[i]);
        if (a > fmax) fmax = a;
        if (b > 0 && (fmin < 0 || b < fmin)) fmin = b;
    }
    jkn(f, "freq_max_mhz", fmax > 0 ? (double)fmax / 1000 : -1, 1);
    jkn(f, "freq_min_mhz", fmin > 0 ? (double)fmin / 1000 : -1, 1);
    jkv(f, "gouverneur", sys_gouverneur(), 1);

    /* caches de cpu0 */
    fputs("\"caches\": [\n", f);
    int premier = 1;
    for (int i = 0; i < 8; i++) {
        char niv[16], type[32], taille[32], partage[128];
        if (lire_fichierf(niv, sizeof niv, "/sys/devices/system/cpu/cpu%d/cache/index%d/level", cpus[0], i) != 0)
            continue;
        lire_fichierf(type, sizeof type, "/sys/devices/system/cpu/cpu%d/cache/index%d/type", cpus[0], i);
        lire_fichierf(taille, sizeof taille, "/sys/devices/system/cpu/cpu%d/cache/index%d/size", cpus[0], i);
        partage[0] = 0;
        lire_fichierf(partage, sizeof partage, "/sys/devices/system/cpu/cpu%d/cache/index%d/shared_cpu_list",
                      cpus[0], i);
        fputs(premier ? "  {" : ",\n  {", f);
        premier = 0;
        fprintf(f, "\"niveau\": %s, ", niv);
        jkv(f, "type", type, 0);
        fputs(", ", f);
        jkv(f, "taille", taille, 0);
        fputs(", ", f);
        jkv(f, "partage_cpus", partage, 0);
        fputs("}", f);
    }
    fputs("\n],\n", f);

    /* jeux d'instructions */
    char flags[8192];
    cpuinfo_champ("flags", flags, sizeof flags);
    if (!flags[0]) cpuinfo_champ("Features", flags, sizeof flags);
    static const char *cherches[] = {"sse2", "ssse3", "sse4_2", "avx", "avx2", "fma", "avx512f", "avx512_vnni",
                                     "avx_vnni", "aes", "pclmulqdq", "sha_ni", "asimd", "neon", "sve", "asimddp",
                                     "i8mm", "pmull", "sha1", "sha2", "crc32", NULL};
    fputs("\"jeux_instructions\": [", f);
    int pr = 1;
    for (int k = 0; cherches[k]; k++) {
        if (a_drapeau(flags, cherches[k])) {
            if (!pr) fputs(", ", f);
            json_chaine(f, cherches[k]);
            pr = 0;
        }
    }
    fputs("]\n},\n", f);

    /* RAM */
    char meminfo[256];
    long long memtotal = -1;
    FILE *mi = fopen("/proc/meminfo", "r");
    if (mi) {
        while (fgets(meminfo, sizeof meminfo, mi))
            if (sscanf(meminfo, "MemTotal: %lld kB", &memtotal) == 1) break;
        fclose(mi);
    }
    fputs("\"ram\": {\n", f);
    jkn(f, "totale_octets", memtotal > 0 ? (double)memtotal * 1024.0 : -1, 1);
    const char *barrettes = "non accessible : droits admin requis (tables DMI type 17)";
    const char *dossier_dmi = getenv("SUBENCH_DMI") ? getenv("SUBENCH_DMI") : "/sys/firmware/dmi/entries";
    DIR *dmi = opendir(dossier_dmi);
    int lisibles = 0;
    char detail[8192];
    size_t dpos = 0;
    detail[0] = 0;
    if (!dmi) barrettes = "non disponible (pas de tables DMI)";
    else {
        struct dirent *e;
        while ((e = readdir(dmi))) {
            if (strncmp(e->d_name, "17-", 3) != 0) continue;
            char ch[PATH_MAX];
            snprintf(ch, sizeof ch, "%s/%s/raw", dossier_dmi, e->d_name);
            FILE *rf = fopen(ch, "rb");
            if (!rf) continue;
            unsigned char raw[1024];
            size_t n = fread(raw, 1, sizeof raw, rf);
            fclose(rf);
            if (n < 0x17 || raw[0] != 17) continue;
            lisibles++;
            int lg = raw[1];
            /* chaînes après la zone formatée, numérotées à partir de 1 */
            const char *chaines[16] = {0};
            int nc = 0;
            for (size_t k = (size_t)lg; k < n && nc < 15 && raw[k];) {
                chaines[++nc] = (const char *)raw + k;
                k += strlen((const char *)raw + k) + 1;
            }
#define CH(i) ((i) > 0 && (i) <= nc && chaines[i] ? chaines[i] : "")
            unsigned taille = raw[0x0C] | raw[0x0D] << 8;
            double mio = 0;
            if (taille == 0x7FFF && lg >= 0x20) mio = (double)(raw[0x1C] | raw[0x1D] << 8 | raw[0x1E] << 16 | (unsigned)raw[0x1F] << 24);
            else if (taille != 0 && taille != 0xFFFF) mio = (taille & 0x8000) ? (taille & 0x7FFF) / 1024.0 : taille;
            static const struct { int c; const char *n; } types[] = {{0x12, "DDR"}, {0x13, "DDR2"}, {0x18, "DDR3"},
                {0x1A, "DDR4"}, {0x1B, "LPDDR"}, {0x1C, "LPDDR2"}, {0x1D, "LPDDR3"}, {0x1E, "LPDDR4"}, {0x22, "DDR5"},
                {0x23, "LPDDR5"}, {0, NULL}};
            const char *type = "?";
            for (int k = 0; types[k].n; k++)
                if (types[k].c == raw[0x12]) type = types[k].n;
            unsigned vit = n > 0x16 ? (raw[0x15] | raw[0x16] << 8) : 0;
            unsigned conf = (lg > 0x21 && n > 0x21) ? (raw[0x20] | raw[0x21] << 8) : 0;
            char un[1024], b1[128], b2[128], b3[128], b4[128];
            snprintf(b1, sizeof b1, "%s", CH(raw[0x10]));
            snprintf(b2, sizeof b2, "%s", n > 0x17 ? CH(raw[0x17]) : "");
            snprintf(b3, sizeof b3, "%s", n > 0x1A ? CH(raw[0x1A]) : "");
            snprintf(b4, sizeof b4, "%s", CH(raw[0x11]));
#undef CH
            for (char *q = b1; *q; q++) if (*q == '"' || *q == '\\') *q = ' ';
            for (char *q = b2; *q; q++) if (*q == '"' || *q == '\\') *q = ' ';
            for (char *q = b3; *q; q++) if (*q == '"' || *q == '\\') *q = ' ';
            for (char *q = b4; *q; q++) if (*q == '"' || *q == '\\') *q = ' ';
            snprintf(un, sizeof un,
                     "%s{\"emplacement\": \"%s\", \"banque\": \"%s\", \"taille_mio\": %.0f, \"type\": \"%s\", "
                     "\"vitesse_mts\": %u, \"vitesse_configuree_mts\": %u, \"fabricant\": \"%s\", \"reference\": \"%s\"}",
                     dpos ? ", " : "", b1, b4, mio, mio > 0 ? type : "vide", vit, conf, b2, b3);
            if (dpos + strlen(un) + 1 < sizeof detail) {
                memcpy(detail + dpos, un, strlen(un) + 1);
                dpos += strlen(un);
            }
        }
        closedir(dmi);
        if (lisibles) barrettes = "lisible (tables DMI type 17)";
    }
    fputs("\"barrettes_detail\": [", f);
    fputs(detail, f);
    fputs("],\n", f);
    jkv(f, "barrettes", barrettes, 0);
    fputs("\n},\n", f);

    /* GPU */
    fputs("\"gpu\": [", f);
    pr = 1;
    for (int i = 0; i < 8; i++) {
        char ven[32], dev[32], lien[PATH_MAX], ch[PATH_MAX];
        if (lire_fichierf(ven, sizeof ven, "/sys/class/drm/card%d/device/vendor", i) != 0) continue;
        lire_fichierf(dev, sizeof dev, "/sys/class/drm/card%d/device/device", i);
        snprintf(ch, sizeof ch, "/sys/class/drm/card%d/device/driver", i);
        ssize_t l = readlink(ch, lien, sizeof lien - 1);
        const char *pilote = "inconnu";
        if (l > 0) {
            lien[l] = 0;
            pilote = strrchr(lien, '/') ? strrchr(lien, '/') + 1 : lien;
        }
        char gv[64] = "", gl[16] = "", gvm[64] = "", glm[16] = "", lienpc[128], lienmax[128];
        lire_fichierf(gv, sizeof gv, "/sys/class/drm/card%d/device/current_link_speed", i);
        lire_fichierf(gl, sizeof gl, "/sys/class/drm/card%d/device/current_link_width", i);
        lire_fichierf(gvm, sizeof gvm, "/sys/class/drm/card%d/device/max_link_speed", i);
        lire_fichierf(glm, sizeof glm, "/sys/class/drm/card%d/device/max_link_width", i);
        snprintf(lienpc, sizeof lienpc, "%s%s%s", gv, gl[0] ? " x" : "", gl);
        snprintf(lienmax, sizeof lienmax, "%s%s%s", gvm, glm[0] ? " x" : "", glm);
        if (!pr) fputs(", ", f);
        pr = 0;
        fprintf(f, "{\"carte\": %d, ", i);
        jkv(f, "vendeur", ven, 0);
        fputs(", ", f);
        jkv(f, "peripherique", dev, 0);
        fputs(", ", f);
        jkv(f, "pilote", pilote, 0);
        fputs(", ", f);
        jkv(f, "lien_pcie_actuel", lienpc, 0);
        fputs(", ", f);
        jkv(f, "lien_pcie_max", lienmax, 0);
        fputs("}", f);
    }
    fputs("],\n", f);

    /* stockage du dossier de test */
    char fs[64], source[512], disque[256];
    periph_bloc(dossier, fs, sizeof fs, source, sizeof source);
    disque_physique(source, disque, sizeof disque);
    fputs("\"stockage\": {\n", f);
    jkv(f, "dossier_test", dossier, 1);
    jkv(f, "systeme_fichiers", fs, 1);
    jkv(f, "source", source, 1);
    jkv(f, "disque", disque, 1);
    char mod[128] = "", vit[64] = "", lar[32] = "", vitmax[64] = "", larmax[32] = "";
    if (disque[0]) {
        lire_fichierf(mod, sizeof mod, "/sys/block/%s/device/model", disque);
        if (lire_fichierf(vit, sizeof vit, "/sys/block/%s/device/device/current_link_speed", disque) != 0)
            lire_fichierf(vit, sizeof vit, "/sys/block/%s/device/current_link_speed", disque);
        if (lire_fichierf(lar, sizeof lar, "/sys/block/%s/device/device/current_link_width", disque) != 0)
            lire_fichierf(lar, sizeof lar, "/sys/block/%s/device/current_link_width", disque);
        if (lire_fichierf(vitmax, sizeof vitmax, "/sys/block/%s/device/device/max_link_speed", disque) != 0)
            lire_fichierf(vitmax, sizeof vitmax, "/sys/block/%s/device/max_link_speed", disque);
        if (lire_fichierf(larmax, sizeof larmax, "/sys/block/%s/device/device/max_link_width", disque) != 0)
            lire_fichierf(larmax, sizeof larmax, "/sys/block/%s/device/max_link_width", disque);
    }
    jkv(f, "modele", mod, 1);
    snprintf(buf, sizeof buf, "%s%s%s", vit, lar[0] ? " x" : "", lar);
    jkv(f, "lien_pcie_actuel", buf, 1);
    snprintf(buf, sizeof buf, "%s%s%s", vitmax, larmax[0] ? " x" : "", larmax);
    jkv(f, "lien_pcie_max", buf, 1);
    /* SATA : vitesse négociée du lien (1,5 / 3 / 6 Gbit/s) et maximum du contrôleur */
    char sata[64] = "", satamax[64] = "";
    if (disque[0]) {
        char chemin[PATH_MAX], lien[PATH_MAX];
        snprintf(lien, sizeof lien, "/sys/block/%s", disque);
        if (realpath(lien, chemin)) {
            char *a = strstr(chemin, "/ata");
            if (a) {
                int num = atoi(a + 4);
                if (num > 0) {
                    lire_fichierf(sata, sizeof sata, "/sys/class/ata_link/link%d/sata_spd", num);
                    lire_fichierf(satamax, sizeof satamax, "/sys/class/ata_link/link%d/hw_sata_spd_limit", num);
                }
            }
        }
    }
    jkv(f, "lien_sata_actuel", sata, 1);
    jkv(f, "lien_sata_max", satamax, 1);
    struct statvfs sv;
    double libre = -1;
    if (statvfs(dossier, &sv) == 0) libre = (double)sv.f_bavail * (double)sv.f_frsize;
    jkn(f, "espace_libre_octets", libre, 0);
    fputs("\n}\n}", f);
}

void sys_ecrire_resume(FILE *f)
{
    char modele[256];
    modele_cpu(modele, sizeof modele);
    struct utsname u;
    uname(&u);
    int cpus[1024];
    int n = sys_cpus_utilisables(cpus, 1024);
    fprintf(f, "  Processeur : %s (%d CPU logiques)\n", modele[0] ? modele : "inconnu", n);
    fprintf(f, "  Systeme    : %s %s (%s)\n", u.sysname, u.release, u.machine);
    fprintf(f, "  Gouverneur : %s - Alimentation : %s\n", sys_gouverneur(), sys_alimentation());
    fprintf(f, "  Energie    : %s\n", sys_statut_energie());
}
