/* SUBench — Standard Universal Bench
 * Définitions communes à tout le programme.
 * Licence MIT, voir LICENSE. */
#ifndef SUBENCH_H
#define SUBENCH_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define SUBENCH_VERSION   "0.6.0"
#define SUBENCH_FORMAT    "subench-1"
#define SUBENCH_GRAINE    0x5355424E43480001ULL   /* « SUBNCH » + 1 : graine globale */

/* ------------------------------------------------------------ unités */
#define KIO  1024ULL
#define MIO  (1024ULL * 1024ULL)
#define GIO  (1024ULL * 1024ULL * 1024ULL)

/* ------------------------------------------------------------ profils */
enum { PROFIL_EXPRESS = 1, PROFIL_STANDARD = 2, PROFIL_COMPLET = 4, PROFIL_SSD = 8 };

/* ------------------------------------------------------------ statuts */
typedef enum {
    STATUT_VALIDE = 0,
    STATUT_DEGRADE,
    STATUT_INVALIDE,
    STATUT_NON_DISPONIBLE,
    STATUT_ECHEC
} statut_t;

const char *statut_nom(statut_t s);

/* ------------------------------------------------------------ métriques */
#define MAX_METRIQUES 12
#define MAX_PASSES    3
#define MAX_SERIES    4
#define MAX_POINTS    4096
#define MAX_INFOS     12

typedef struct {
    char   nom[48];       /* identifiant court : "temps", "debit_lecture"… */
    char   libelle[80];   /* texte lisible */
    char   unite[16];     /* "s", "Go/s", "Mo/s", "ns", "%"… */
    int    mieux_haut;    /* 1 = plus grand est meilleur, 0 = plus petit est meilleur */
    double valeur;
} metrique_t;

typedef struct {
    char   nom[48];
    char   libelle[80];
    char   x_unite[16];
    char   y_unite[16];
    int    n;
    double x[MAX_POINTS];
    double y[MAX_POINTS];
} serie_t;

/* Résultat d'une passe, rempli par le test. */
typedef struct {
    int        nb_metriques;
    metrique_t m[MAX_METRIQUES];
    int        nb_series;
    serie_t   *series[MAX_SERIES];  /* alloué par le test via serie_nouvelle() */
    int        valide;              /* 1 = validation réussie */
    char       validation[256];     /* détail de la validation */
    statut_t   statut;              /* VALIDE par défaut ; ECHEC/NON_DISPONIBLE si impossible */
    char       raison[256];
    int        nb_infos;
    char       info_cle[MAX_INFOS][48];
    char       info_val[MAX_INFOS][160];
    /* placement */
    char       cpus_demandes[128];
    char       cpus_utilises[128];
    char       placement[64];
} passe_t;

void metrique(passe_t *p, const char *nom, const char *libelle, const char *unite,
              int mieux_haut, double valeur);
serie_t *serie_nouvelle(passe_t *p, const char *nom, const char *libelle,
                        const char *x_unite, const char *y_unite);
void serie_point(serie_t *s, double x, double y);
void passe_info(passe_t *p, const char *cle, const char *fmt, ...);
void passe_echec(passe_t *p, statut_t s, const char *fmt, ...);

/* ------------------------------------------------------------ définition d'un test */
typedef struct contexte contexte_t;

typedef struct test_def {
    const char *id;           /* "cpu.chaine.1t" */
    const char *nom;          /* titre de la fiche */
    const char *famille;      /* "Calcul", "Mémoire"… */
    const char *methode;      /* "Chrono", "Compteur", "Courbe" */
    const char *charge;       /* charge canonique, texte complet */
    const char *mesure;       /* ce qui est mesuré */
    const char *validation;   /* "Exacte : …", "Tolérance : …" */
    const char *influence;    /* ce qui influence le résultat */
    int         profils;      /* masque PROFIL_* */
    int         passes;       /* 3 en général, 1 pour les courbes d'endurance */
    int         threads;      /* 1 = un cœur, 0 = tous les cœurs logiques */
    int         arg;          /* paramètre libre */
    /* setup : une fois avant les passes (non chronométré). 0 = ok. */
    int  (*setup)(const struct test_def *t, contexte_t *c, void **etat, passe_t *diag);
    /* run : une passe ; le test chronomètre lui-même ce qu'il mesure. */
    void (*run)(const struct test_def *t, contexte_t *c, void *etat, passe_t *p);
    void (*teardown)(const struct test_def *t, contexte_t *c, void *etat);
} test_def;

/* ------------------------------------------------------------ contexte d'exécution */
struct contexte {
    int    profil;
    int    nb_cpus;           /* CPU logiques utilisables */
    int    cpus[1024];        /* liste des CPU logiques utilisables */
    int    cpu_un;            /* CPU choisi pour les tests « 1 cœur » */
    char   dossier[1024];     /* dossier de test pour le stockage */
    int    oui;               /* confirmations automatiques */
    int    endurance_s;       /* durée de l'endurance CPU */
    int    endurance_gpu_s;   /* durée de l'endurance GPU */
    char   disque_temp[512];  /* capteur de température du disque testé, vide si absent */
    /* accès aux résultats précédents (médiane de la métrique principale) */
    double (*resultat_precedent)(const char *id, const char *metrique, int *trouve);
};

/* ------------------------------------------------------------ outils (util.c) */
double     maintenant(void);                 /* secondes, horloge monotone */
void      *alloc_alignee(size_t taille, size_t alignement);
void       libere_alignee(void *p);
int        ecrire_tout(int fd, const void *buf, size_t n);
int        lire_tout(int fd, void *buf, size_t n);
int        retirer_direct(int fd);
extern int sb_repli_direct;

/* Générateur pseudo-aléatoire de référence : xoshiro256** amorcé par splitmix64. */
typedef struct { uint64_t s[4]; } rng_t;
void     rng_init(rng_t *r, uint64_t graine);
uint64_t rng_u64(rng_t *r);
double   rng_double(rng_t *r);          /* [0, 1) */
uint64_t rng_borne(rng_t *r, uint64_t n); /* [0, n) sans biais */
void     rng_remplir(rng_t *r, void *buf, size_t n);

double mediane(const double *v, int n);
double ecart_pct(const double *v, int n); /* (max - min) / min × 100 */

/* ------------------------------------------------------------ empreintes (hash.c) */
typedef struct { uint32_t h[8]; uint64_t n; uint8_t buf[64]; size_t len; } sha256_t;
void sha256_init(sha256_t *s);
void sha256_maj(sha256_t *s, const void *data, size_t n);
void sha256_fin(sha256_t *s, uint8_t out[32]);
void sha256_hex(const uint8_t d[32], char out[65]);

uint32_t crc32_maj(uint32_t crc, const void *data, size_t n); /* crc initial 0 */

typedef struct { uint64_t v[4]; uint64_t total; uint8_t mem[32]; size_t memlen; } xxh64_t;
void     xxh64_init(xxh64_t *s, uint64_t graine);
void     xxh64_maj(xxh64_t *s, const void *data, size_t n);
uint64_t xxh64_fin(const xxh64_t *s);
uint64_t xxh64(const void *data, size_t n, uint64_t graine);

/* ------------------------------------------------------------ système (sys_linux.c) */
typedef struct {
    double temp_c;      /* -1 si inconnue */
    double freq_mhz;    /* moyenne des CPU, -1 si inconnue */
    double energie_j;   /* compteur cumulé RAPL, -1 si inaccessible */
} capteurs_t;

void   sys_capteurs(capteurs_t *c);
const char *sys_statut_energie(void);   /* "mesuré (powercap)" ou raison */
int    sys_cpus_utilisables(int *cpus, int max);
int    sys_fixer_cpu(int cpu);           /* 0 = ok */
int    sys_cpu_le_plus_rapide(const int *cpus, int n, char *raison, size_t nr);
double sys_memoire_disponible(void);     /* octets, -1 si inconnue */
int    sys_batterie_termux(double *temp_c, char *etat, size_t n);
int    exiger_memoire(passe_t *d, double octets);   /* 0 = assez ; sinon test non disponible */
int    sys_cpu_courant(void);
void   sys_liberer_cpus(const int *cpus, int n);         /* le thread appelant peut aller partout */
double sys_espace_libre(const char *dossier);           /* octets, -1 si inconnu */
double sys_part_en_cache(const char *chemin, uint64_t taille); /* 0 à 1, -1 si inconnue */
void   sys_vider_cache(const char *chemin);
void   sys_synchro_dossier(const char *dossier);
double sys_taille_fichier(const char *chemin);          /* octets (64 bits partout), -1 si absent */
double sys_charge_cpu(double fenetre_s); /* charge moyenne en % sur la fenêtre */
const char *sys_alimentation(void);     /* "secteur", "batterie", "inconnue" */
void   sys_identite_json(FILE *f, const char *dossier); /* objet JSON "machine" */
void   sys_ecrire_resume(FILE *f);      /* résumé lisible pour la console */
void   sys_nom_machine(char *out, size_t n);
const char *sys_gouverneur(void);
const char *sys_pages_geantes(void);

/* Lance n threads fixés sur les CPU donnés ; chaque thread exécute fn(i, arg).
 * Remplit le placement dans p. */
void lancer_threads(int n, const int *cpus, void (*fn)(int idx, void *arg), void *arg, passe_t *p);
/* Nombre de threads demandé par un test (1 ou tous). */
int  threads_test(const test_def *t, const contexte_t *c);
const int *cpus_test(const test_def *t, const contexte_t *c);

/* ------------------------------------------------------------ JSON (json.c) */
void json_chaine(FILE *f, const char *s);   /* écrit "…" échappé */
void json_nombre(FILE *f, double v);        /* null si NaN/inf */

/* ------------------------------------------------------------ catalogue */
extern const test_def TESTS_CPU[];
extern const test_def TESTS_MEM[];
extern const test_def TESTS_STOCKAGE[];
extern const test_def TESTS_QUOTIDIEN[];
extern const test_def TESTS_ENDURANCE[];
extern const test_def TESTS_SMT[];
extern const test_def TESTS_DOCUMENTS[];
extern const test_def TESTS_OCR[];
void topologie_json(FILE *f);
extern const test_def TESTS_GPU[];
extern const test_def TESTS_VIDEO[];
extern const test_def TESTS_SSD[];
extern const test_def TESTS_ACCEL[];
void gpu_fermer(void);
void video_liberer(void);
void sys_capteur_disque(const char *dossier, char *chemin, size_t n);

/* fin de liste : id == NULL */

/* nettoyage des fichiers de stockage (appelé à la fin) */
void stockage_nettoyer(void);

#endif
