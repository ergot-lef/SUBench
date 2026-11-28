/* SUBench — tas mémoire de la PS Vita.
 * Remplace sbrk.c de la newlib de VitaSDK : au lieu d'une taille fixée à la compilation
 * (128 Mio par défaut), le tas prend toute la mémoire libre au lancement, moins une
 * réserve pour les piles des threads, les fichiers et l'écran. Une taille fixe trop grande
 * ferait échouer le lancement ; trop petite, elle priverait les tests de mémoire.
 * Licence MIT. */
#include <errno.h>
#include <malloc.h>
#include <reent.h>
#include <stddef.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>

#define MIO_TAS (1024u * 1024u)
#define RESERVE (24u * MIO_TAS)          /* piles (4 × 1 Mio), fichiers, modules système */

static SceUID bloc = -1;
static unsigned taille_tas;
static char *base, *fin, *courant;
static SceKernelLwMutexWork verrou;

void *_sbrk_r(struct _reent *reent, ptrdiff_t incr)
{
    if (sceKernelLockLwMutex(&verrou, 1, 0) < 0) goto echec;
    if (!base || courant + incr >= fin || courant + incr < base) {
        sceKernelUnlockLwMutex(&verrou, 1);
echec:
        reent->_errno = ENOMEM;
        return (void *)-1;
    }
    char *avant = courant;
    courant += incr;
    sceKernelUnlockLwMutex(&verrou, 1);
    return avant;
}

void _init_vita_heap(void)
{
    if (sceKernelCreateLwMutex(&verrou, "subench tas", 0, 0, 0) < 0) return;
    SceKernelFreeMemorySizeInfo info = {.size = sizeof info};
    unsigned libre = 256u * MIO_TAS;
    if (sceKernelGetFreeMemorySize(&info) >= 0 && info.size_user > 0) libre = (unsigned)info.size_user;
    unsigned essai = libre > RESERVE + 16u * MIO_TAS ? (libre - RESERVE) & ~(MIO_TAS - 1) : 16u * MIO_TAS;
    for (; essai >= 16u * MIO_TAS; essai -= 8u * MIO_TAS) {        /* on descend jusqu'à réussir */
        bloc = sceKernelAllocMemBlock("SUBench tas", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, essai, NULL);
        if (bloc >= 0) break;
    }
    if (bloc < 0 || sceKernelGetMemBlockBase(bloc, (void **)&base) < 0) {
        base = NULL;
        return;
    }
    taille_tas = essai;
    fin = base + essai;
    courant = base;
}

void _free_vita_heap(void)
{
    sceKernelDeleteLwMutex(&verrou);
    if (bloc >= 0) sceKernelFreeMemBlock(bloc);
    bloc = -1;
    base = courant = fin = NULL;
}

unsigned int _get_vita_heap_size(void) { return taille_tas; }

/* Octets encore disponibles pour malloc : jamais pris au tas + blocs libérés. */
double vita_tas_libre(void)
{
    if (!base) return 0;
    struct mallinfo mi = mallinfo();
    return (double)(fin - courant) + (double)mi.fordblks;
}

double vita_tas_total(void) { return (double)taille_tas; }
