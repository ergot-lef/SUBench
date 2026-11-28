/* SUBench — programme principal : menu, profils, contrôles avant départ,
 * enchaînement des familles, rapport JSON + HTML. Licence MIT. */
#include "runner.h"
#include "subench.h"

#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifdef __vita__
#include "vita/vita.h"
#endif

extern const test_def TEST_CHECKSUM_DISQUE;
int ecrire_html(const char *chemin_json, const char *chemin_html);

#ifndef SUBENCH_CFLAGS
#define SUBENCH_CFLAGS "inconnues"
#endif

static void sur_signal(int s)
{
    (void)s;
    stockage_nettoyer();
    _exit(130);
}

static void aide(void)
{
    printf("SUBench %s - Standard Universal Bench\n\n"
           "Usage : subench [options]\n"
           "  --profil NOM                express, standard, complet ou endurance-ssd (sans option : menu)\n"
           "  --dossier CHEMIN            dossier de test pour le stockage (defaut : dossier courant)\n"
           "  --sortie CHEMIN             dossier des resultats (defaut : ./subench-resultats)\n"
           "  --test ID[,ID...]           lancer seulement ces tests (charge inchangee)\n"
           "  --cpu N                     CPU utilise pour les tests 1 coeur (defaut : le premier)\n"
           "  --liste                     afficher toutes les fiches et quitter\n"
           "  --oui                       pas de questions\n"
           "  --aide                      cette aide\n",
           SUBENCH_VERSION);
}

typedef struct { const test_def *liste; const test_def *seul; const char *nom; } famille_t;

static int selectionne(const test_def *t, int profil, const char *filtre)
{
    if (filtre) {
        char tmp[2048];
        snprintf(tmp, sizeof tmp, "%s", filtre);
        for (char *tok = strtok(tmp, ","); tok; tok = strtok(NULL, ","))
            if (strcmp(tok, t->id) == 0) return 1;
        return 0;
    }
    int masque = profil;
    if (profil == PROFIL_COMPLET) masque |= PROFIL_STANDARD;       /* Complet = Standard + tests longs */
    return (t->profils & masque) != 0;
}

static void lister(const famille_t *fam, int nf)
{
    for (int f = 0; f < nf; f++) {
        printf("\n== %s\n", fam[f].nom);
        for (const test_def *t = fam[f].liste; t && t->id; t++)
            printf("  %-22s %s (%s)%s%s\n    %s\n", t->id, t->nom, t->threads == 1 ? "1 coeur" : "tous les coeurs",
                   t->profils & PROFIL_EXPRESS ? " [Express]" : "", t->profils & PROFIL_STANDARD ? " [Standard]" : "",
                   t->charge);
        if (fam[f].seul)
            printf("  %-22s %s\n    %s\n", fam[f].seul->id, fam[f].seul->nom, fam[f].seul->charge);
    }
}

static void attendre_repos(double *attente, int *atteint)
{
    printf("\nAttente du repos du CPU (charge < 10 %% pendant 10 s, 90 s maximum)...\n");
    fflush(stdout);
    double t0 = maintenant();
    int calme = 0;
    *atteint = 0;
    if (sys_charge_cpu(0.2) < 0) {
        /* Android interdit la lecture de /proc/stat aux applications : pas de mesure de charge */
        printf("  Charge du CPU illisible (/proc/stat inaccessible, normal sous Android) : pause fixe de 10 s.\n");
        sleep(10);
        *attente = maintenant() - t0;
        *atteint = -1;
        return;
    }
    while (maintenant() - t0 < 90) {
        double ch = sys_charge_cpu(1.0);
        calme = (ch >= 0 && ch < 10.0) ? calme + 1 : 0;
        if (calme >= 10) {
            *atteint = 1;
            break;
        }
    }
    *attente = maintenant() - t0;
    printf(*atteint ? "  Repos atteint apres %.0f s.\n" : "  /!\\ Repos non atteint apres %.0f s : resultats peut-etre perturbes.\n",
           *attente);
}

static void pause_thermique(double temp_depart)
{
    if (temp_depart < 0) return;
    double t0 = maintenant();
    capteurs_t c;
    sys_capteurs(&c);
    if (c.temp_c < 0 || c.temp_c <= temp_depart + 5) return;
    printf("\nPause thermique : %.0f C, retour vers %.0f C attendu (120 s maximum)...\n", c.temp_c, temp_depart + 5);
    while (maintenant() - t0 < 120) {
        sleep(2);
        sys_capteurs(&c);
        if (c.temp_c <= temp_depart + 5) break;
    }
    printf("  Reprise a %.0f C apres %.0f s.\n", c.temp_c, maintenant() - t0);
}

static int principal(int argc, char **argv);

int main(int argc, char **argv)
{
#ifdef __vita__
    /* PS Vita : pas de terminal ni d'arguments ; écran, manette et dossier ux0:data/SUBench */
    vita_demarrer();
    int r = principal(0, argv);
    vita_attendre_fin();
    return r;
#else
    return principal(argc, argv);
#endif
}

static int principal(int argc, char **argv)
{
#ifndef __vita__
    /* Tesseract utilise OpenMP, qui lit ses réglages au chargement de la bibliothèque,
     * avant main() : on relance donc le programme une fois avec les bons réglages.
     * Un moteur OCR = un thread ; le parallélisme est géré par SUBench (ocr.nt). */
    const char *omp = getenv("OMP_THREAD_LIMIT");
    if (!omp || strcmp(omp, "1") != 0) {
        setenv("OMP_THREAD_LIMIT", "1", 1);
        setenv("OMP_NUM_THREADS", "1", 1);
        setenv("OMP_WAIT_POLICY", "PASSIVE", 1);
        setenv("SVT_LOG", "1", 1);           /* SVT-AV1 : seulement les erreurs */
        execv("/proc/self/exe", argv);       /* en cas d'échec, on continue tel quel */
    }
#endif
    setenv("TZ", "UTC0", 1);         /* dates du ZIP identiques partout */
    tzset();
    setvbuf(stdout, NULL, _IOLBF, 0);

    const char *profil_txt = NULL, *filtre = NULL, *sortie = "subench-resultats";
    char dossier[1024];
#ifdef __vita__
    snprintf(dossier, sizeof dossier, "%s", VITA_DOSSIER);
    sortie = VITA_RESULTATS;
#else
    if (!getcwd(dossier, sizeof dossier)) snprintf(dossier, sizeof dossier, ".");
#endif
    int oui = 0, liste = 0, cpu_choisi = -1;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--profil") && i + 1 < argc) profil_txt = argv[++i];
        else if (!strcmp(argv[i], "--dossier") && i + 1 < argc) snprintf(dossier, sizeof dossier, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--sortie") && i + 1 < argc) sortie = argv[++i];
        else if (!strcmp(argv[i], "--test") && i + 1 < argc) filtre = argv[++i];
        else if (!strcmp(argv[i], "--cpu") && i + 1 < argc) cpu_choisi = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--liste")) liste = 1;
        else if (!strcmp(argv[i], "--oui")) oui = 1;
        else if (!strcmp(argv[i], "--aide") || !strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            aide();
            return 0;
        } else {
            fprintf(stderr, "Option inconnue : %s (voir --aide)\n", argv[i]);
            return 2;
        }
    }

    famille_t fam[] = {{TESTS_CPU, NULL, "Calcul"},
                       {TESTS_SMT, NULL, "Threads, SMT et familles de coeurs"},
                       {TESTS_MEM, NULL, "Memoire"},
                       {TESTS_ACCEL, NULL, "Accelerations materielles"},
                       {TESTS_GPU, NULL, "Carte graphique (Vulkan)"},
                       {TESTS_STOCKAGE, NULL, "Stockage"},
                       {TESTS_SSD, NULL, "Endurance du SSD"},
                       {TESTS_QUOTIDIEN, &TEST_CHECKSUM_DISQUE, "Quotidien"},
                       {TESTS_DOCUMENTS, NULL, "Documents (PDF, audio)"},
                       {TESTS_OCR, NULL, "OCR"},
                       {TESTS_VIDEO, NULL, "Video"},
                       {TESTS_ENDURANCE, NULL, "Endurance"}};
    int nf = (int)(sizeof fam / sizeof fam[0]);
    if (liste) {
        lister(fam, nf);
        return 0;
    }

    printf("SUBench %s - Standard Universal Bench\n", SUBENCH_VERSION);
    printf("Mesure ce que fait la machine, en secondes, Go/s et joules. Aucun score global.\n\n");
    sys_ecrire_resume(stdout);

    int profil = 0;
    if (profil_txt) {
        if (!strcmp(profil_txt, "express")) profil = PROFIL_EXPRESS;
        else if (!strcmp(profil_txt, "standard")) profil = PROFIL_STANDARD;
        else if (!strcmp(profil_txt, "complet")) profil = PROFIL_COMPLET;
        else if (!strcmp(profil_txt, "endurance-ssd")) profil = PROFIL_SSD;
        else {
            fprintf(stderr, "Profil inconnu : %s (express, standard, complet ou endurance-ssd)\n", profil_txt);
            return 2;
        }
    } else if (filtre) {
        profil = PROFIL_STANDARD;
    } else {
#ifdef __vita__
        profil = vita_menu();
        if (!profil) return 0;
        oui = 1;
#else
        printf("\nChoisis un profil :\n"
               "  1. Express  (environ 5 min sur le PC de reference)\n"
               "  2. Standard (30 a 45 min)\n"
               "  3. Complet  (environ 1 h 30 : Standard + video, chaque coeur, endurances CPU et GPU longues)\n"
               "  4. Endurance SSD (10 min, ecrit plusieurs centaines de Go : confirmation demandee)\n"
               "  5. Lister les tests\n"
               "  0. Quitter\n> ");
        fflush(stdout);
        char rep[16] = "";
        if (!fgets(rep, sizeof rep, stdin)) return 0;
        if (rep[0] == '1') profil = PROFIL_EXPRESS;
        else if (rep[0] == '2') profil = PROFIL_STANDARD;
        else if (rep[0] == '3') profil = PROFIL_COMPLET;
        else if (rep[0] == '4') profil = PROFIL_SSD;
        else if (rep[0] == '5') {
            lister(fam, nf);
            return 0;
        } else return 0;
#endif
    }
    const char *nom_profil = filtre ? "selection"
                             : profil == PROFIL_EXPRESS ? "express"
                             : profil == PROFIL_STANDARD ? "standard"
                             : profil == PROFIL_COMPLET ? "complet" : "endurance-ssd";

    contexte_t ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.profil = profil;
    ctx.nb_cpus = sys_cpus_utilisables(ctx.cpus, 1024);
    char choix_un[160];
    if (cpu_choisi >= 0) {
        ctx.cpu_un = cpu_choisi;
        snprintf(choix_un, sizeof choix_un, "impose par --cpu : CPU %d", cpu_choisi);
    } else {
        ctx.cpu_un = sys_cpu_le_plus_rapide(ctx.cpus, ctx.nb_cpus, choix_un, sizeof choix_un);
    }
    snprintf(ctx.dossier, sizeof ctx.dossier, "%s", dossier);
    ctx.oui = oui;
    ctx.endurance_s = filtre ? 60 : profil == PROFIL_COMPLET ? 600 : profil == PROFIL_STANDARD ? 300 : 60;
    ctx.endurance_gpu_s = filtre ? 60 : 300;
    sys_capteur_disque(ctx.dossier, ctx.disque_temp, sizeof ctx.disque_temp);
    ctx.resultat_precedent = resultat_precedent;

    signal(SIGINT, sur_signal);
    signal(SIGTERM, sur_signal);

    /* ---------------- contrôles avant départ */
    const char *alim = sys_alimentation();
    if (!strcmp(alim, "batterie"))
        printf("\n/!\\ L'appareil est sur batterie : il peut brider ses performances. Branche-le si possible.\n");
    printf("\nDossier de test du stockage : %s\n", ctx.dossier);
    printf("Les fichiers temporaires (jusqu'a 20 Gio en Standard) sont effaces a la fin.\n");
    if (!oui && isatty(0)) {
        printf("Entree pour commencer, Ctrl+C pour annuler... ");
        fflush(stdout);
        char tmp[8];
        if (!fgets(tmp, sizeof tmp, stdin)) return 0;
    }
    printf("Tests sur 1 coeur : %s\n", choix_un);
    double attente;
    int repos;
    attendre_repos(&attente, &repos);
    capteurs_t cap0;
    sys_capteurs(&cap0);
    double temp_bat0 = -1;
    char etat_bat[32];
    sys_batterie_termux(&temp_bat0, etat_bat, sizeof etat_bat);

    /* ---------------- fichiers de sortie */
    mkdir(sortie, 0755);
    char hote[128], horo[32], chemin_json[1400], chemin_html[1400];
    sys_nom_machine(hote, sizeof hote);
    time_t now = time(NULL);
    struct tm tmu;
    gmtime_r(&now, &tmu);
    strftime(horo, sizeof horo, "%Y%m%d-%H%M%S", &tmu);
    snprintf(chemin_json, sizeof chemin_json, "%s/subench-%s-%s-%s.json", sortie, hote, horo, nom_profil);
    snprintf(chemin_html, sizeof chemin_html, "%s/subench-%s-%s-%s.html", sortie, hote, horo, nom_profil);
    FILE *json = fopen(chemin_json, "w");
    if (!json) {
        fprintf(stderr, "Impossible de creer %s : %s\n", chemin_json, strerror(errno));
        return 1;
    }
    char date_iso[32];
    strftime(date_iso, sizeof date_iso, "%Y-%m-%dT%H:%M:%SZ", &tmu);

    fputs("{\n", json);
    fprintf(json, "\"format\": \"%s\",\n\"version\": \"%s\",\n", SUBENCH_FORMAT, SUBENCH_VERSION);
    fputs("\"profil\": ", json); json_chaine(json, nom_profil); fputs(",\n", json);
    fputs("\"date\": ", json); json_chaine(json, date_iso); fputs(",\n", json);
    fputs("\"compilation\": {\"compilateur\": ", json);
#ifdef __clang__
    json_chaine(json, "clang " __clang_version__);
#elif defined(__GNUC__)
    json_chaine(json, "gcc " __VERSION__);
#else
    json_chaine(json, "inconnu");
#endif
    fputs(", \"options\": ", json); json_chaine(json, SUBENCH_CFLAGS);
    fputs(", \"miniz\": ", json); json_chaine(json, "3.0.2");
    fputs("},\n\"machine\": ", json);
    sys_identite_json(json, ctx.dossier);
    fputs(",\n\"topologie_coeurs\": ", json);
    topologie_json(json);
    fputs(",\n\"conditions\": {", json);
    fputs("\"repos_atteint\": ", json); fputs(repos < 0 ? "null" : repos ? "true" : "false", json);
    fputs(", \"attente_repos_s\": ", json); json_nombre(json, attente);
    fputs(", \"temperature_depart_c\": ", json); json_nombre(json, cap0.temp_c >= 0 ? cap0.temp_c : -1);
    fputs(", \"alimentation\": ", json); json_chaine(json, alim);
    fputs(", \"gouverneur\": ", json); json_chaine(json, sys_gouverneur());
    fputs(", \"energie\": ", json); json_chaine(json, sys_statut_energie());
    fputs(", \"cpu_un_coeur\": ", json); json_nombre(json, ctx.cpu_un);
    fputs(", \"cpu_un_coeur_choix\": ", json); json_chaine(json, choix_un);
    fputs(", \"memoire_disponible_octets\": ", json); json_nombre(json, sys_memoire_disponible());
    if (temp_bat0 >= 0) { fputs(", \"temperature_batterie_depart_c\": ", json); json_nombre(json, temp_bat0); }
    fputs(", \"endurance_s\": ", json); json_nombre(json, ctx.endurance_s);
    fputs(", \"capteur_disque\": ", json); json_chaine(json, ctx.disque_temp);
    fputs("},\n\"tests\": [\n", json);

    /* ---------------- tests */
    double debut = maintenant();
    int premier = 1, nb = 0, nb_ok = 0;
    for (int f = 0; f < nf; f++) {
        int dans = 0;
        for (const test_def *t = fam[f].liste; t && t->id; t++) dans |= selectionne(t, profil, filtre);
        if (fam[f].seul) dans |= selectionne(fam[f].seul, profil, filtre);
        if (!dans) continue;
        if (f > 0) pause_thermique(cap0.temp_c);
        printf("\n================ %s ================\n", fam[f].nom);
        for (const test_def *t = fam[f].liste; t && t->id; t++) {
            if (!selectionne(t, profil, filtre)) continue;
            nb_ok += executer_test(t, &ctx, json, premier) == 0;
            premier = 0;
            nb++;
        }
        if (fam[f].seul && selectionne(fam[f].seul, profil, filtre)) {
            nb_ok += executer_test(fam[f].seul, &ctx, json, premier) == 0;
            premier = 0;
            nb++;
        }
    }
    stockage_nettoyer();
    gpu_fermer();
    video_liberer();
    double duree = maintenant() - debut;
    double temp_bat1 = -1;
    char etat_fin[32];
    if (temp_bat0 >= 0) sys_batterie_termux(&temp_bat1, etat_fin, sizeof etat_fin);
    fprintf(json, "\n],\n");
    if (temp_bat1 >= 0) { fputs("\"temperature_batterie_fin_c\": ", json); json_nombre(json, temp_bat1); fputs(",\n", json); }
    fputs("\"duree_totale_s\": ", json);
    json_nombre(json, duree);
    fputs("\n}\n", json);
    fclose(json);

    int html = ecrire_html(chemin_json, chemin_html);
    printf("\n==================================================================\n");
    int minutes = (int)(duree / 60);
    printf("Termine en %d min %02d s : %d test(s), %d valide(s).\n", minutes, (int)(duree - 60.0 * minutes), nb,
           nb_ok);
    printf("Resultats : %s\n", chemin_json);
    if (html == 0) printf("Rapport   : %s\n", chemin_html);
    return 0;
}
