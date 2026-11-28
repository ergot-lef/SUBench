/* SUBench — couche système de la PS Vita (équivalent de sys_linux.c).
 * Processeur : ARM Cortex-A9 à 4 cœurs, dont 3 utilisables par les applications.
 * Pas de sysfs : identité, fréquences et batterie viennent des fonctions du système.
 * Licence MIT. */
#include "../subench.h"
#include "vita.h"

#include <stdio.h>
#include <string.h>

#include <psp2/io/devctl.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>

#define NB_COEURS 3

/* ------------------------------------------------------------ cœurs */
int sys_cpus_utilisables(int *cpus, int max)
{
    int n = max < NB_COEURS ? max : NB_COEURS;
    for (int i = 0; i < n; i++) cpus[i] = i;
    return n;
}

int sys_fixer_cpu(int cpu)
{
    if (cpu < 0 || cpu >= NB_COEURS) return -1;
    return sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_0 << cpu) < 0 ? -1 : 0;
}

/* La Vita ne dit pas sur quel cœur tourne un thread : on lit son masque d'affinité.
 * Un seul cœur autorisé = ce cœur ; sinon inconnu (-1). */
int sys_cpu_courant(void)
{
    int m = sceKernelGetThreadCpuAffinityMask(sceKernelGetThreadId());
    if (m < 0) return -1;
    m = (m >> 16) & 7;
    return m == 1 ? 0 : m == 2 ? 1 : m == 4 ? 2 : -1;
}

void sys_liberer_cpus(const int *cpus, int n)
{
    (void)cpus; (void)n;
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_ALL);
}

int sys_cpu_le_plus_rapide(const int *cpus, int n, char *raison, size_t nr)
{
    (void)n;
    snprintf(raison, nr, "coeurs identiques (Cortex-A9) : CPU %d", cpus[0]);
    return cpus[0];
}

/* ------------------------------------------------------------ mémoire et charge */
double sys_memoire_disponible(void) { return vita_tas_libre(); }

int sys_batterie_termux(double *temp_c, char *etat, size_t n)
{
    (void)etat; (void)n;
    *temp_c = -1;
    return -1;
}

double sys_charge_cpu(double fenetre_s)
{
    (void)fenetre_s;
    return -1;                                 /* pas de mesure de charge : pause fixe */
}

/* ------------------------------------------------------------ capteurs */
const char *sys_statut_energie(void)
{
    return "non disponible : la Vita ne donne pas le courant de la batterie aux applications";
}

void sys_capteurs(capteurs_t *c)
{
    int t = scePowerGetBatteryTemp();        /* centièmes de degré */
    c->temp_c = t > 0 ? t / 100.0 : -1;
    int f = scePowerGetArmClockFrequency();
    c->freq_mhz = f > 0 ? f : -1;
    c->energie_j = -1;
}

double energie_ecart(double avant, double apres);
double energie_ecart(double avant, double apres)
{
    if (avant < 0 || apres < 0) return -1;
    return apres - avant;
}

const char *sys_alimentation(void)
{
    return scePowerIsPowerOnline() ? "secteur" : "batterie";
}

const char *sys_gouverneur(void)
{
    static char g[128];
    snprintf(g, sizeof g, "frequences fixees par SUBench : CPU %d MHz, bus %d MHz, GPU %d MHz, crossbar GPU %d MHz",
             vita_freq_cpu(), vita_freq_bus(), vita_freq_gpu(), vita_freq_xbar());
    return g;
}

const char *sys_pages_geantes(void) { return "sans objet (PS Vita)"; }

void sys_nom_machine(char *out, size_t n)
{
    snprintf(out, n, "%s", sceKernelIsPSVitaTV() ? "pstv" : "psvita");
}

void sys_capteur_disque(const char *dossier, char *chemin, size_t n)
{
    (void)dossier;
    if (n) chemin[0] = 0;
}

/* ------------------------------------------------------------ stockage */
typedef struct {
    SceOff max_size;
    SceOff free_size;
    SceSize cluster_size;
    void *unk;
} info_peripherique_t;

double sys_espace_libre(const char *dossier)
{
    char dev[16];
    const char *deux = strchr(dossier, ':');
    if (!deux || deux - dossier > 10) return -1;
    snprintf(dev, sizeof dev, "%.*s", (int)(deux - dossier + 1), dossier);
    info_peripherique_t info;
    memset(&info, 0, sizeof info);
    if (sceIoDevctl(dev, 0x3001, NULL, 0, &info, sizeof info) < 0) return -1;
    return (double)info.free_size;
}

double sys_part_en_cache(const char *chemin, uint64_t taille)
{
    (void)chemin; (void)taille;
    return -1;
}

void sys_vider_cache(const char *chemin) { (void)chemin; }

/* newlib de la Vita : off_t sur 32 bits ; la taille vraie vient du système (64 bits). */
double sys_taille_fichier(const char *chemin)
{
    SceIoStat st;
    memset(&st, 0, sizeof st);
    return sceIoGetstat(chemin, &st) < 0 ? -1 : (double)st.st_size;
}

void sys_synchro_dossier(const char *dossier)
{
    char dev[16];
    const char *deux = strchr(dossier, ':');
    snprintf(dev, sizeof dev, "%.*s", deux ? (int)(deux - dossier + 1) : 4, dossier);
    sceIoSync(dev, 0);
}

/* ------------------------------------------------------------ identité */
static void jkv(FILE *f, const char *k, const char *v, int virgule)
{
    json_chaine(f, k);
    fputs(": ", f);
    json_chaine(f, v);
    fputs(virgule ? ",\n" : "\n", f);
}

static void jkn(FILE *f, const char *k, double v, int virgule)
{
    json_chaine(f, k);
    fputs(": ", f);
    json_nombre(f, v);
    fputs(virgule ? ",\n" : "\n", f);
}

static void version_systeme(char *out, size_t n)
{
    SceKernelFwInfo fw;
    memset(&fw, 0, sizeof fw);
    fw.size = sizeof fw;
    if (sceKernelGetSystemSwVersion(&fw) >= 0 && fw.versionString[0])
        snprintf(out, n, "PS Vita, systeme %s", fw.versionString);
    else
        snprintf(out, n, "PS Vita");
}

void sys_identite_json(FILE *f, const char *dossier)
{
    char hote[32], os[96];
    sys_nom_machine(hote, sizeof hote);
    version_systeme(os, sizeof os);
    fputs("{\n", f);
    jkv(f, "nom_hote", hote, 1);
    jkv(f, "os", os, 1);
    jkv(f, "noyau", "", 1);
    jkv(f, "architecture", "armv7 (Thumb-2, NEON)", 1);
    jkv(f, "fabricant", "Sony", 1);
    jkv(f, "produit", sceKernelIsPSVitaTV() ? "PlayStation TV" : "PlayStation Vita", 1);
    jkv(f, "carte_mere", "", 1);

    fputs("\"cpu\": {\n", f);
    jkv(f, "modele", "ARM Cortex-A9 MPCore (4 coeurs, 3 utilisables par les applications)", 1);
    jkn(f, "cpus_logiques", NB_COEURS, 1);
    fputs("\"topologie\": [\n", f);
    for (int i = 0; i < NB_COEURS; i++)
        fprintf(f, "  {\"cpu\": %d, \"paquet\": 0, \"coeur\": %d, \"cluster\": 0, \"capacite\": -1, \"freq_max_mhz\": %d, "
                   "\"freres_smt\": \"%d\"}%s\n", i, i, vita_freq_cpu(), i, i + 1 < NB_COEURS ? "," : "");
    fputs("],\n", f);
    jkn(f, "coeurs_physiques", NB_COEURS, 1);
    jkn(f, "threads_par_coeur", 1, 1);
    jkn(f, "freq_max_mhz", vita_freq_cpu(), 1);
    jkn(f, "freq_min_mhz", -1, 1);
    jkv(f, "gouverneur", sys_gouverneur(), 1);
    fputs("\"caches\": [],\n", f);
    fputs("\"jeux_instructions\": [\"vfpv3\", \"neon\"]\n", f);
    fputs("},\n", f);

    fputs("\"ram\": {\n", f);
    jkn(f, "totale_octets", 512.0 * 1024 * 1024, 1);
    jkn(f, "memoire_programme_octets", vita_tas_total(), 1);
    fputs("\"barrettes_detail\": [],\n", f);
    jkv(f, "barrettes", "sans objet : memoire soudee, 512 Mio dont une partie reservee au systeme", 0);
    fputs("},\n", f);

    fputs("\"gpu\": [{\"carte\": 0, \"vendeur\": \"PowerVR\", \"peripherique\": \"SGX543MP4+\", \"pilote\": \"GXM\"}],\n", f);

    fputs("\"stockage\": {\n", f);
    jkv(f, "dossier_test", dossier, 1);
    jkv(f, "systeme_fichiers", "", 1);
    jkv(f, "source", "ux0:", 1);
    jkv(f, "disque", "", 1);
    jkv(f, "modele", "", 1);
    jkv(f, "lien_pcie_actuel", "", 1);
    jkv(f, "lien_pcie_max", "", 1);
    jkv(f, "lien_sata_actuel", "", 1);
    jkv(f, "lien_sata_max", "", 1);
    jkn(f, "espace_libre_octets", sys_espace_libre(dossier), 0);
    fputs("}\n}", f);
}

void sys_ecrire_resume(FILE *f)
{
    char os[96];
    version_systeme(os, sizeof os);
    fprintf(f, "  Processeur : ARM Cortex-A9, %d coeurs utilisables\n", NB_COEURS);
    fprintf(f, "  Systeme    : %s\n", os);
    fprintf(f, "  Frequences : %s\n", sys_gouverneur());
    fprintf(f, "  Memoire    : %.0f Mio pour SUBench\n", vita_tas_total() / (1024.0 * 1024));
    fprintf(f, "  Batterie   : %d %%, %.1f C, %s\n", scePowerGetBatteryLifePercent(), scePowerGetBatteryTemp() / 100.0,
            sys_alimentation());
    fprintf(f, "  Energie    : %s\n", sys_statut_energie());
}
