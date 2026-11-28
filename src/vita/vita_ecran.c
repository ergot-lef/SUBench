/* SUBench — PS Vita : écran texte, manette, journal, fréquences, anti-veille.
 * La Vita n'a pas de terminal : la sortie standard est dessinée à l'écran (120 colonnes
 * x 34 lignes, défilement) et recopiée dans ux0:data/SUBench/journal.txt.
 * Licence MIT. */
#include "../subench.h"
#include "vita.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/power.h>

extern const unsigned char police8x8[2048];

/* Taille de pile du thread principal (lue par le système au lancement) */
const unsigned int sceUserMainThreadStackSize = 1024 * 1024;

#define ECRAN_L   960
#define ECRAN_H   544
#define COLS      120                     /* 960 / 8 */
#define LIGNES    34                      /* 544 / 16 : police 8x8 doublée en hauteur */
#define FOND      0xFF2A1F1Au             /* ABGR : gris-bleu foncé */
#define ENCRE     0xFFE8E8E8u

static uint32_t *ecran;
static char texte[LIGNES][COLS + 1];
static int ligne = 0, colonne = 0;
static FILE *journal;
static pthread_mutex_t verrou = PTHREAD_MUTEX_INITIALIZER;
static int freqs[4];

static void dessiner_ligne(int l)
{
    if (!ecran) return;
    for (int c = 0; c < COLS; c++) {
        unsigned char ch = (unsigned char)texte[l][c];
        if (!ch) ch = ' ';
        const unsigned char *g = police8x8 + 8 * ch;
        for (int y = 0; y < 16; y++) {
            unsigned char bits = g[y / 2];
            uint32_t *px = ecran + (size_t)(l * 16 + y) * ECRAN_L + c * 8;
            for (int x = 0; x < 8; x++) px[x] = (bits & (0x80 >> x)) ? ENCRE : FOND;
        }
    }
}

static void tout_dessiner(void)
{
    for (int l = 0; l < LIGNES; l++) dessiner_ligne(l);
}

static void nouvelle_ligne(void)
{
    colonne = 0;
    if (ligne < LIGNES - 1) {
        ligne++;
        return;
    }
    memmove(texte[0], texte[1], sizeof texte[0] * (LIGNES - 1));     /* défilement */
    memset(texte[LIGNES - 1], 0, sizeof texte[0]);
    tout_dessiner();
}

static int ecrire_ecran(void *cookie, const char *buf, int n)
{
    (void)cookie;
    pthread_mutex_lock(&verrou);
    if (journal) {
        fwrite(buf, 1, (size_t)n, journal);
        fflush(journal);
    }
    int sale = 0;
    for (int i = 0; i < n; i++) {
        char ch = buf[i];
        if (ch == '\n') {
            dessiner_ligne(ligne);
            nouvelle_ligne();
            sale = 0;
            continue;
        }
        if (ch == '\r') { colonne = 0; continue; }
        if (ch == '\t') ch = ' ';
        if (colonne >= COLS) {
            dessiner_ligne(ligne);
            nouvelle_ligne();
        }
        texte[ligne][colonne++] = ch;
        sale = 1;
    }
    if (sale) dessiner_ligne(ligne);
    pthread_mutex_unlock(&verrou);
    return n;
}

static void effacer(void)
{
    memset(texte, 0, sizeof texte);
    ligne = colonne = 0;
    tout_dessiner();
}

/* La console ne doit pas se mettre en veille ni éteindre l'écran pendant les tests :
 * un signal toutes les 5 s (travail négligeable). */
static void *anti_veille(void *a)
{
    (void)a;
    for (;;) {
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_OLED_OFF);
        sleep(5);
    }
    return NULL;
}

int vita_freq_cpu(void) { return freqs[0]; }
int vita_freq_bus(void) { return freqs[1]; }
int vita_freq_gpu(void) { return freqs[2]; }
int vita_freq_xbar(void) { return freqs[3]; }

void vita_demarrer(void)
{
    /* fréquences maximales de la console, relues pour le rapport */
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);
    freqs[0] = scePowerGetArmClockFrequency();
    freqs[1] = scePowerGetBusClockFrequency();
    freqs[2] = scePowerGetGpuClockFrequency();
    freqs[3] = scePowerGetGpuXbarClockFrequency();

    /* écran : 960 x 544 en 32 bits, dans la mémoire vidéo (CDRAM) */
    SceUID bloc = sceKernelAllocMemBlock("SUBench ecran", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 2 * 1024 * 1024, NULL);
    if (bloc >= 0 && sceKernelGetMemBlockBase(bloc, (void **)&ecran) >= 0) {
        SceDisplayFrameBuf fb = {sizeof fb, ecran, ECRAN_L, SCE_DISPLAY_PIXELFORMAT_A8B8G8R8, ECRAN_L, ECRAN_H};
        sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
    } else {
        ecran = NULL;
    }
    effacer();

    mkdir("ux0:data", 0777);
    mkdir(VITA_DOSSIER, 0777);
    mkdir(VITA_RESULTATS, 0777);
    journal = fopen(VITA_DOSSIER "/journal.txt", "w");

    FILE *f = funopen(NULL, NULL, ecrire_ecran, NULL, NULL);
    if (f) {
        setvbuf(f, NULL, _IOLBF, 1024);
        stdout = f;
        stderr = f;
        _GLOBAL_REENT->_stdout = f;
        _GLOBAL_REENT->_stderr = f;
    }
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_DIGITAL);

    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 64 * 1024);
    pthread_create(&t, &at, anti_veille, NULL);
    pthread_attr_destroy(&at);
}

static unsigned attendre_bouton(unsigned masque)
{
    SceCtrlData pad;
    do {                                             /* attendre que tout soit relâché */
        sceCtrlPeekBufferPositive(0, &pad, 1);
        usleep(20000);
    } while (pad.buttons & masque);
    for (;;) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        if (pad.buttons & masque) return pad.buttons & masque;
        usleep(20000);
    }
}

int vita_menu(void)
{
    printf("\nChoisis un profil :\n"
           "  [X] Express  : calcul, memoire, stockage, empreintes, ZIP, endurance 60 s\n"
           "  [ ] Standard : tout ce que la Vita peut faire, endurance 300 s, cache rapide (20 Gio ecrits)\n"
           "  [^] Complet  : Standard + chaque coeur un par un, endurance 10 min\n"
           "  [O] Quitter\n\n"
           "Les fichiers de test vont dans " VITA_DOSSIER " (environ 4 Go, 24 Go en Standard).\n"
           "Laisse la console posee, branchee ou non : l'alimentation est notee dans le rapport.\n");
    fflush(stdout);
    unsigned b = attendre_bouton(SCE_CTRL_CROSS | SCE_CTRL_SQUARE | SCE_CTRL_TRIANGLE | SCE_CTRL_CIRCLE);
    if (b & SCE_CTRL_CROSS) return PROFIL_EXPRESS;
    if (b & SCE_CTRL_SQUARE) return PROFIL_STANDARD;
    if (b & SCE_CTRL_TRIANGLE) return PROFIL_COMPLET;
    return 0;
}

void vita_attendre_fin(void)
{
    printf("\nAppuie sur [O] pour quitter.\n");
    fflush(stdout);
    attendre_bouton(SCE_CTRL_CIRCLE);
    if (journal) fclose(journal);
}
