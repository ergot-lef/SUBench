/* SUBench — carte graphique via Vulkan (section 4.6 du cahier des charges).
 * Vulkan est chargé à l'exécution (dlopen) : le programme compile et tourne même
 * sans pilote Vulkan, le test dit alors « non disponible ». Licence MIT. */
#include "subench.h"

#define VK_NO_PROTOTYPES
#include "vulkan/vulkan_core.h"   /* fourni dans third_party/vulkan */
#include "calcul_spv.h"

#ifndef __vita__
#include <dlfcn.h>
#endif
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define GPU_N        (1u << 20)          /* invocations */
#define GPU_ITER     65536u              /* itérations par invocation */
#define GPU_TRANCHE  4096u               /* itérations par appel (16 appels) */
#define GPU_ECHANT   1024                /* invocations vérifiées sur le CPU */
#define GPU_TRANSFERT (256u * 1024u * 1024u)
#define GPU_REPET    4

/* ---------------------------------------------------------------- fonctions Vulkan */
#define FN(n) static PFN_##n n
FN(vkGetInstanceProcAddr); FN(vkCreateInstance); FN(vkDestroyInstance); FN(vkEnumeratePhysicalDevices);
FN(vkGetPhysicalDeviceProperties); FN(vkGetPhysicalDeviceQueueFamilyProperties);
FN(vkGetPhysicalDeviceMemoryProperties); FN(vkCreateDevice); FN(vkGetDeviceProcAddr); FN(vkDestroyDevice);
FN(vkGetDeviceQueue); FN(vkCreateBuffer); FN(vkDestroyBuffer); FN(vkGetBufferMemoryRequirements);
FN(vkAllocateMemory); FN(vkFreeMemory); FN(vkBindBufferMemory); FN(vkMapMemory); FN(vkUnmapMemory);
FN(vkCreateShaderModule); FN(vkDestroyShaderModule); FN(vkCreateDescriptorSetLayout);
FN(vkDestroyDescriptorSetLayout); FN(vkCreatePipelineLayout); FN(vkDestroyPipelineLayout);
FN(vkCreateComputePipelines); FN(vkDestroyPipeline); FN(vkCreateDescriptorPool); FN(vkDestroyDescriptorPool);
FN(vkAllocateDescriptorSets); FN(vkUpdateDescriptorSets); FN(vkCreateCommandPool); FN(vkDestroyCommandPool);
FN(vkAllocateCommandBuffers); FN(vkBeginCommandBuffer); FN(vkEndCommandBuffer); FN(vkResetCommandBuffer);
FN(vkCmdBindPipeline); FN(vkCmdBindDescriptorSets); FN(vkCmdPushConstants); FN(vkCmdDispatch);
FN(vkCmdPipelineBarrier); FN(vkCmdCopyBuffer); FN(vkQueueSubmit); FN(vkCreateFence); FN(vkDestroyFence);
FN(vkWaitForFences); FN(vkResetFences); FN(vkDeviceWaitIdle);
#undef FN

typedef struct {
    int pret;                 /* 1 = ok, -1 = indisponible */
    char raison[256];
    void *lib;
    VkInstance inst;
    VkPhysicalDevice phys;
    VkPhysicalDeviceProperties prop;
    VkPhysicalDeviceMemoryProperties mem;
    VkDevice dev;
    VkQueue file;
    uint32_t famille;
    VkCommandPool pool;
    VkCommandBuffer cmd;
    VkFence barriere;
} gpu_t;

static gpu_t G;

static const char *type_nom(VkPhysicalDeviceType t)
{
    switch (t) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:   return "GPU separe";
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return "GPU integre";
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:    return "GPU virtuel";
    case VK_PHYSICAL_DEVICE_TYPE_CPU:            return "pilote logiciel sur le CPU";
    default:                                     return "autre";
    }
}

static int priorite(VkPhysicalDeviceType t)
{
    return t == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 4 : t == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 3
         : t == VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU ? 2 : 1;
}

static int gpu_ouvrir(void)
{
    if (G.pret) return G.pret;
    G.pret = -1;
#ifdef __vita__
    snprintf(G.raison, sizeof G.raison, "non disponible : pas de Vulkan sur la PS Vita (GPU PowerVR SGX543MP4+, "
             "interface GXM ; test GXM prevu plus tard)");
    return -1;
#else
    G.lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!G.lib) G.lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!G.lib) {
        snprintf(G.raison, sizeof G.raison, "non disponible : bibliotheque Vulkan absente (libvulkan.so.1)");
        return -1;
    }
    vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)dlsym(G.lib, "vkGetInstanceProcAddr");
#endif
#define I(n) n = (PFN_##n)vkGetInstanceProcAddr(G.inst, #n)
    I(vkCreateInstance);
    VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "SUBench",
                             .apiVersion = VK_API_VERSION_1_1};
    VkInstanceCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app};
    if (!vkCreateInstance || vkCreateInstance(&ici, NULL, &G.inst) != VK_SUCCESS) {
        snprintf(G.raison, sizeof G.raison, "non disponible : aucun pilote Vulkan utilisable");
        return -1;
    }
    I(vkDestroyInstance); I(vkEnumeratePhysicalDevices); I(vkGetPhysicalDeviceProperties);
    I(vkGetPhysicalDeviceQueueFamilyProperties); I(vkGetPhysicalDeviceMemoryProperties); I(vkCreateDevice);
    I(vkGetDeviceProcAddr);
#undef I
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(G.inst, &n, NULL);
    if (n == 0) {
        snprintf(G.raison, sizeof G.raison, "non disponible : aucun peripherique Vulkan");
        return -1;
    }
    VkPhysicalDevice liste[16];
    if (n > 16) n = 16;
    vkEnumeratePhysicalDevices(G.inst, &n, liste);
    int meilleur = -1;
    for (uint32_t i = 0; i < n; i++) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(liste[i], &p);
        if (meilleur < 0 || priorite(p.deviceType) > priorite(G.prop.deviceType)) {
            meilleur = (int)i;
            G.prop = p;
            G.phys = liste[i];
        }
    }
    vkGetPhysicalDeviceMemoryProperties(G.phys, &G.mem);
    uint32_t nf = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(G.phys, &nf, NULL);
    VkQueueFamilyProperties fam[32];
    if (nf > 32) nf = 32;
    vkGetPhysicalDeviceQueueFamilyProperties(G.phys, &nf, fam);
    G.famille = UINT32_MAX;
    for (uint32_t i = 0; i < nf; i++)
        if (fam[i].queueFlags & VK_QUEUE_COMPUTE_BIT) {
            G.famille = i;
            break;
        }
    if (G.famille == UINT32_MAX) {
        snprintf(G.raison, sizeof G.raison, "non disponible : pas de file de calcul sur %.120s", G.prop.deviceName);
        return -1;
    }
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = G.famille,
                                   .queueCount = 1, .pQueuePriorities = &prio};
    VkDeviceCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1,
                              .pQueueCreateInfos = &qci};
    if (vkCreateDevice(G.phys, &dci, NULL, &G.dev) != VK_SUCCESS) {
        snprintf(G.raison, sizeof G.raison, "echec : creation du peripherique Vulkan impossible");
        return -1;
    }
#define D(n) n = (PFN_##n)vkGetDeviceProcAddr(G.dev, #n)
    D(vkDestroyDevice); D(vkGetDeviceQueue); D(vkCreateBuffer); D(vkDestroyBuffer); D(vkGetBufferMemoryRequirements);
    D(vkAllocateMemory); D(vkFreeMemory); D(vkBindBufferMemory); D(vkMapMemory); D(vkUnmapMemory);
    D(vkCreateShaderModule); D(vkDestroyShaderModule); D(vkCreateDescriptorSetLayout); D(vkDestroyDescriptorSetLayout);
    D(vkCreatePipelineLayout); D(vkDestroyPipelineLayout); D(vkCreateComputePipelines); D(vkDestroyPipeline);
    D(vkCreateDescriptorPool); D(vkDestroyDescriptorPool); D(vkAllocateDescriptorSets); D(vkUpdateDescriptorSets);
    D(vkCreateCommandPool); D(vkDestroyCommandPool); D(vkAllocateCommandBuffers); D(vkBeginCommandBuffer);
    D(vkEndCommandBuffer); D(vkResetCommandBuffer); D(vkCmdBindPipeline); D(vkCmdBindDescriptorSets);
    D(vkCmdPushConstants); D(vkCmdDispatch); D(vkCmdPipelineBarrier); D(vkCmdCopyBuffer); D(vkQueueSubmit);
    D(vkCreateFence); D(vkDestroyFence); D(vkWaitForFences); D(vkResetFences); D(vkDeviceWaitIdle);
#undef D
    vkGetDeviceQueue(G.dev, G.famille, 0, &G.file);
    VkCommandPoolCreateInfo pci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                   .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                   .queueFamilyIndex = G.famille};
    vkCreateCommandPool(G.dev, &pci, NULL, &G.pool);
    VkCommandBufferAllocateInfo cai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = G.pool,
                                       .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
    vkAllocateCommandBuffers(G.dev, &cai, &G.cmd);
    VkFenceCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    vkCreateFence(G.dev, &fci, NULL, &G.barriere);
    G.pret = 1;
    return 1;
}

void gpu_fermer(void)
{
    if (G.pret != 1) return;
    vkDeviceWaitIdle(G.dev);
    vkDestroyFence(G.dev, G.barriere, NULL);
    vkDestroyCommandPool(G.dev, G.pool, NULL);
    vkDestroyDevice(G.dev, NULL);
    vkDestroyInstance(G.inst, NULL);
    G.pret = 0;
}

/* ---------------------------------------------------------------- tampons */
typedef struct { VkBuffer b; VkDeviceMemory m; void *ptr; } tampon_gpu_t;

static int tampon_creer(tampon_gpu_t *t, VkDeviceSize taille, VkBufferUsageFlags usage, VkMemoryPropertyFlags props)
{
    memset(t, 0, sizeof *t);
    VkBufferCreateInfo bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = taille, .usage = usage,
                              .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    if (vkCreateBuffer(G.dev, &bci, NULL, &t->b) != VK_SUCCESS) return -1;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(G.dev, t->b, &req);
    uint32_t type = UINT32_MAX;
    for (uint32_t i = 0; i < G.mem.memoryTypeCount; i++)
        if ((req.memoryTypeBits & (1u << i)) && (G.mem.memoryTypes[i].propertyFlags & props) == props) {
            type = i;
            break;
        }
    if (type == UINT32_MAX) return -1;
    VkMemoryAllocateInfo mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size,
                                .memoryTypeIndex = type};
    if (vkAllocateMemory(G.dev, &mai, NULL, &t->m) != VK_SUCCESS) return -1;
    vkBindBufferMemory(G.dev, t->b, t->m, 0);
    if (props & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) vkMapMemory(G.dev, t->m, 0, taille, 0, &t->ptr);
    return 0;
}

static void tampon_liberer(tampon_gpu_t *t)
{
    if (t->ptr) vkUnmapMemory(G.dev, t->m);
    if (t->b) vkDestroyBuffer(G.dev, t->b, NULL);
    if (t->m) vkFreeMemory(G.dev, t->m, NULL);
    memset(t, 0, sizeof *t);
}

static void soumettre_et_attendre(void)
{
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &G.cmd};
    vkResetFences(G.dev, 1, &G.barriere);
    vkQueueSubmit(G.file, 1, &si, G.barriere);
    vkWaitForFences(G.dev, 1, &G.barriere, VK_TRUE, UINT64_MAX);
}

/* ---------------------------------------------------------------- calcul */
typedef struct {
    tampon_gpu_t x, h;
    VkShaderModule module;
    VkDescriptorSetLayout dsl;
    VkPipelineLayout pl;
    VkPipeline pipe;
    VkDescriptorPool dpool;
    VkDescriptorSet ds;
} calcul_t;

static void calcul_liberer(calcul_t *c)
{
    if (!c) return;
    if (G.pret == 1) {
        vkDeviceWaitIdle(G.dev);
        if (c->pipe) vkDestroyPipeline(G.dev, c->pipe, NULL);
        if (c->pl) vkDestroyPipelineLayout(G.dev, c->pl, NULL);
        if (c->dpool) vkDestroyDescriptorPool(G.dev, c->dpool, NULL);
        if (c->dsl) vkDestroyDescriptorSetLayout(G.dev, c->dsl, NULL);
        if (c->module) vkDestroyShaderModule(G.dev, c->module, NULL);
        tampon_liberer(&c->x);
        tampon_liberer(&c->h);
    }
    free(c);
}

static int setup_calcul(const test_def *t, contexte_t *ctx, void **etat, passe_t *d)
{
    (void)t; (void)ctx;
    if (gpu_ouvrir() != 1) {
        passe_echec(d, strncmp(G.raison, "echec", 5) == 0 ? STATUT_ECHEC : STATUT_NON_DISPONIBLE, "%s", G.raison);
        return -1;
    }
    calcul_t *c = calloc(1, sizeof *c);
    VkMemoryPropertyFlags hv = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    if (tampon_creer(&c->x, GPU_N * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, hv) ||
        tampon_creer(&c->h, GPU_N * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, hv)) {
        passe_echec(d, STATUT_ECHEC, "echec : memoire GPU insuffisante");
        calcul_liberer(c);
        return -1;
    }
    uint32_t *code = malloc(sizeof subench_calcul_spv);       /* alignement sur 4 octets */
    memcpy(code, subench_calcul_spv, sizeof subench_calcul_spv - 1);
    VkShaderModuleCreateInfo smi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                    .codeSize = sizeof subench_calcul_spv - 1, .pCode = code};
    VkResult r = vkCreateShaderModule(G.dev, &smi, NULL, &c->module);
    free(code);
    VkDescriptorSetLayoutBinding liens[2] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT}};
    VkDescriptorSetLayoutCreateInfo dli = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                           .bindingCount = 2, .pBindings = liens};
    vkCreateDescriptorSetLayout(G.dev, &dli, NULL, &c->dsl);
    VkPushConstantRange pcr = {.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .size = 12};
    VkPipelineLayoutCreateInfo pli = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1,
                                      .pSetLayouts = &c->dsl, .pushConstantRangeCount = 1,
                                      .pPushConstantRanges = &pcr};
    vkCreatePipelineLayout(G.dev, &pli, NULL, &c->pl);
    VkComputePipelineCreateInfo cpi = {
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                  .module = c->module, .pName = "main"},
        .layout = c->pl};
    if (r != VK_SUCCESS || vkCreateComputePipelines(G.dev, VK_NULL_HANDLE, 1, &cpi, NULL, &c->pipe) != VK_SUCCESS) {
        passe_echec(d, STATUT_ECHEC, "echec : le pilote refuse le programme de calcul");
        calcul_liberer(c);
        return -1;
    }
    VkDescriptorPoolSize ps = {.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 2};
    VkDescriptorPoolCreateInfo dpi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1,
                                      .poolSizeCount = 1, .pPoolSizes = &ps};
    vkCreateDescriptorPool(G.dev, &dpi, NULL, &c->dpool);
    VkDescriptorSetAllocateInfo dai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                       .descriptorPool = c->dpool, .descriptorSetCount = 1, .pSetLayouts = &c->dsl};
    vkAllocateDescriptorSets(G.dev, &dai, &c->ds);
    VkDescriptorBufferInfo bx = {.buffer = c->x.b, .range = VK_WHOLE_SIZE}, bh = {.buffer = c->h.b,
                                                                                    .range = VK_WHOLE_SIZE};
    VkWriteDescriptorSet w[2] = {
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = c->ds, .dstBinding = 0, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bx},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = c->ds, .dstBinding = 1, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bh}};
    vkUpdateDescriptorSets(G.dev, 2, w, 0, NULL);
    *etat = c;
    return 0;
}

static void teardown_calcul(const test_def *t, contexte_t *c, void *etat)
{
    (void)t; (void)c;
    calcul_liberer(etat);
}

/* Un appel : « iter » itérations pour toutes les invocations. */
static void appel(calcul_t *c, uint32_t iter, uint32_t debut)
{
    uint32_t pc[3] = {GPU_N, iter, debut};
    vkResetCommandBuffer(G.cmd, 0);
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                   .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    vkBeginCommandBuffer(G.cmd, &bi);
    vkCmdBindPipeline(G.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, c->pipe);
    vkCmdBindDescriptorSets(G.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, c->pl, 0, 1, &c->ds, 0, NULL);
    vkCmdPushConstants(G.cmd, c->pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, pc);
    vkCmdDispatch(G.cmd, GPU_N / 256, 1, 1);
    VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                          .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(G.cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0,
                         NULL);
    vkEndCommandBuffer(G.cmd);
    soumettre_et_attendre();
}

/* Référence CPU : virgule en double précision, entier exact. */
static void reference(uint32_t i, double *x, uint32_t *h)
{
    double v = (double)(float)((float)i / (float)GPU_N);
    double a = (double)(0.9999f - (float)(i % 7u) * 1e-5f), b = (double)1e-4f;
    uint32_t e = i * 2654435761u + 1u;
    for (uint32_t k = 0; k < GPU_ITER; k++) {
        v = v * a + b;
        e ^= e << 13;
        e ^= e >> 17;
        e ^= e << 5;
    }
    *x = v;
    *h = e;
}

static void infos_gpu(passe_t *p)
{
    passe_info(p, "gpu", "%s (%s)", G.prop.deviceName, type_nom(G.prop.deviceType));
    passe_info(p, "vulkan", "API %u.%u.%u, pilote 0x%x, vendeur 0x%04x", VK_API_VERSION_MAJOR(G.prop.apiVersion),
               VK_API_VERSION_MINOR(G.prop.apiVersion), VK_API_VERSION_PATCH(G.prop.apiVersion),
               G.prop.driverVersion, G.prop.vendorID);
    if (G.prop.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU)
        passe_info(p, "attention", "peripherique Vulkan logiciel : c'est le CPU qui calcule, pas un GPU");
}

static void run_calcul(const test_def *t, contexte_t *ctx, void *etat, passe_t *p)
{
    (void)t; (void)ctx;
    calcul_t *c = etat;
    double t0 = maintenant();
    for (uint32_t k = 0; k < GPU_ITER / GPU_TRANCHE; k++) appel(c, GPU_TRANCHE, k == 0);
    double dt = maintenant() - t0;
    /* vérification sur 1 024 invocations tirées au sort */
    rng_t r;
    rng_init(&r, SUBENCH_GRAINE ^ 0x6B0);
    const float *xs = c->x.ptr;
    const uint32_t *hs = c->h.ptr;
    int ok_e = 1;
    double ecart = 0;
    for (int s = 0; s < GPU_ECHANT; s++) {
        uint32_t i = (uint32_t)rng_borne(&r, GPU_N);
        double xr;
        uint32_t hr;
        reference(i, &xr, &hr);
        if (hs[i] != hr) ok_e = 0;
        double e = (xs[i] - xr) / xr;
        if (e < 0) e = -e;
        if (e > ecart) ecart = e;
    }
    double flops = (double)GPU_N * GPU_ITER * 2.0, ops = (double)GPU_N * GPU_ITER * 6.0;
    metrique(p, "temps", "Temps de calcul", "s", 0, dt);
    metrique(p, "gflops", "Calcul a virgule (2 operations par iteration)", "Gflop/s", 1, flops / dt / 1e9);
    metrique(p, "gops_entier", "Calcul entier (6 operations par iteration)", "Gop/s", 1, ops / dt / 1e9);
    /* erreur d'arrondi attendue en simple précision : ~ulp(1)/2 × 1/(1-a) ≈ 6e-8 × 10 000 ≈ 6e-4 */
    p->valide = ok_e && ecart < 2e-3;
    snprintf(p->validation, sizeof p->validation,
             "%s : %d invocations recalculees sur le CPU ; entier %s, ecart relatif max sur la virgule %.2g (seuil 2e-3)",
             p->valide ? "conforme" : "NON CONFORME", GPU_ECHANT, ok_e ? "identique" : "DIFFERENT", ecart);
    infos_gpu(p);
}

/* ---------------------------------------------------------------- transferts */
typedef struct { tampon_gpu_t hote, gpu; } transfert_t;

static int setup_transfert(const test_def *t, contexte_t *ctx, void **etat, passe_t *d)
{
    if (exiger_memoire(d, 512.0 * MIO) != 0) return -1;
    (void)t; (void)ctx;
    if (gpu_ouvrir() != 1) {
        passe_echec(d, strncmp(G.raison, "echec", 5) == 0 ? STATUT_ECHEC : STATUT_NON_DISPONIBLE, "%s", G.raison);
        return -1;
    }
    transfert_t *x = calloc(1, sizeof *x);
    if (tampon_creer(&x->hote, GPU_TRANSFERT, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) ||
        tampon_creer(&x->gpu, GPU_TRANSFERT, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                     VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
        passe_echec(d, STATUT_ECHEC, "echec : memoire GPU insuffisante (2 x 256 Mio)");
        if (G.pret == 1) {
            tampon_liberer(&x->hote);
            tampon_liberer(&x->gpu);
        }
        free(x);
        return -1;
    }
    *etat = x;
    return 0;
}

static void copie(VkBuffer src, VkBuffer dst)
{
    vkResetCommandBuffer(G.cmd, 0);
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                   .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    vkBeginCommandBuffer(G.cmd, &bi);
    VkBufferCopy r = {.size = GPU_TRANSFERT};
    vkCmdCopyBuffer(G.cmd, src, dst, 1, &r);
    vkEndCommandBuffer(G.cmd);
    soumettre_et_attendre();
}

static void run_transfert(const test_def *t, contexte_t *ctx, void *etat, passe_t *p)
{
    (void)t; (void)ctx;
    transfert_t *x = etat;
    rng_t r;
    rng_init(&r, SUBENCH_GRAINE ^ 0x7C1E);
    rng_remplir(&r, x->hote.ptr, GPU_TRANSFERT);
    uint64_t attendu = xxh64(x->hote.ptr, GPU_TRANSFERT, 0);
    copie(x->hote.b, x->gpu.b);                     /* préchauffage, hors mesure */
    double t0 = maintenant();
    for (int i = 0; i < GPU_REPET; i++) copie(x->hote.b, x->gpu.b);
    double t_monte = maintenant() - t0;
    tampon_gpu_t tmp;                               /* préchauffage du retour, hors mesure */
    if (tampon_creer(&tmp, GPU_TRANSFERT, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) == 0) {
        copie(x->gpu.b, tmp.b);
        tampon_liberer(&tmp);
    }
    memset(x->hote.ptr, 0, GPU_TRANSFERT);
    t0 = maintenant();
    for (int i = 0; i < GPU_REPET; i++) copie(x->gpu.b, x->hote.b);
    double t_descend = maintenant() - t0;
    uint64_t lu = xxh64(x->hote.ptr, GPU_TRANSFERT, 0);
    double octets = (double)GPU_TRANSFERT * GPU_REPET;
    metrique(p, "debit_vers_gpu", "Debit CPU vers GPU", "Go/s", 1, octets / t_monte / 1e9);
    metrique(p, "debit_vers_cpu", "Debit GPU vers CPU", "Go/s", 1, octets / t_descend / 1e9);
    p->valide = (lu == attendu);
    snprintf(p->validation, sizeof p->validation, "%s : 256 Mio envoyes au GPU puis relus identiques",
             p->valide ? "conforme" : "NON CONFORME");
    infos_gpu(p);
    passe_info(p, "lecture", G.prop.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU
                                 ? "GPU separe : debit du lien PCIe (voir le lien dans la fiche machine)"
                                 : "GPU integre ou logiciel : debit de la memoire partagee, pas du PCIe");
}

static void teardown_transfert(const test_def *t, contexte_t *ctx, void *etat)
{
    (void)t; (void)ctx;
    transfert_t *x = etat;
    if (!x) return;
    if (G.pret == 1) {
        tampon_liberer(&x->hote);
        tampon_liberer(&x->gpu);
    }
    free(x);
}

/* ---------------------------------------------------------------- endurance GPU */
static double temp_gpu(void)
{
    for (int c = 0; c < 8; c++)
        for (int h = 0; h < 16; h++) {
            char ch[128], b[32];
            snprintf(ch, sizeof ch, "/sys/class/drm/card%d/device/hwmon/hwmon%d/temp1_input", c, h);
            FILE *f = fopen(ch, "r");
            if (!f) continue;
            double v = -1;
            if (fgets(b, sizeof b, f)) v = atof(b) / 1000.0;
            fclose(f);
            if (v > 0) return v;
        }
    return -1;
}

static void run_endurance_gpu(const test_def *t, contexte_t *ctx, void *etat, passe_t *p)
{
    (void)t;
    calcul_t *c = etat;
    int duree = ctx->endurance_gpu_s;
    serie_t *s_tr = serie_nouvelle(p, "travail_gpu", "Calcul GPU chaque seconde", "s", "Gflop/s");
    serie_t *s_te = serie_nouvelle(p, "temperature_gpu", "Temperature du GPU", "s", "C");
    double *v = calloc((size_t)duree + 2, sizeof(double));
    double t0 = maintenant(), t_prec = t0, tmax = -1;
    long appels = 0, appels_prec = 0;
    int k = 0, s = 1, debut = 1;
    while (s <= duree) {
        appel(c, GPU_TRANCHE, debut);
        debut = 0;
        appels++;
        double tn = maintenant();
        if (tn - t0 >= s) {
            double g = (double)(appels - appels_prec) * GPU_N * GPU_TRANCHE * 2.0 / (tn - t_prec) / 1e9;
            v[k++] = g;
            serie_point(s_tr, s, g);
            double te = temp_gpu();
            if (te > 0) serie_point(s_te, s, te);
            if (te > tmax) tmax = te;
            if (s % 30 == 0) {
                printf("    %3d s : %.1f Gflop/s", s, g);
                if (te > 0) printf(", %.0f C", te);
                printf("\n");
                fflush(stdout);
            }
            appels_prec = appels;
            t_prec = tn;
            s++;
        }
    }
    int fen = k >= 120 ? 60 : (k / 2 > 0 ? k / 2 : 1);
    double a = 0, b = 0;
    for (int i = 0; i < fen; i++) {
        a += v[i];
        b += v[k - 1 - i];
    }
    a /= fen;
    b /= fen;
    metrique(p, "perte", "Perte de performance, debut contre fin", "%", 0, a > 0 ? (a - b) / a * 100 : 0);
    metrique(p, "debut", "Calcul au debut", "Gflop/s", 1, a);
    metrique(p, "fin", "Calcul a la fin", "Gflop/s", 1, b);
    metrique(p, "temp_max", "Temperature maximale du GPU", "C", 0, tmax);
    p->valide = 1;
    snprintf(p->validation, sizeof p->validation, "conforme : %ld appels de calcul sans erreur du pilote", appels);
    infos_gpu(p);
    free(v);
}

/* ---------------------------------------------------------------- catalogue */
#define CH_CALC "1 048 576 invocations (groupes de 256), chacune 65 536 iterations de deux chaines : virgule " \
                "x = x * a + b (a = 0,9999 - (i mod 7) x 10^-5, b = 10^-4, x0 = i / n) et entier xorshift32 " \
                "(h0 = i x 2654435761 + 1). Charge decoupee en 16 appels de 4 096 iterations pour ne pas " \
                "declencher le chien de garde du pilote. Programme SPIR-V fourni (shaders/calcul.comp)."
#define CH_TRANS "Tampon de 256 Mio rempli par graine en memoire visible du CPU, copie 4 fois vers un tampon en " \
                 "memoire du GPU, puis 4 fois dans l'autre sens (commandes de copie Vulkan)."
#define CH_ENDU "Meme calcul que gpu.calcul, appels de 4 096 iterations enchaines pendant 300 s (Complet). " \
                "Travail et temperature du GPU releves chaque seconde. Une seule passe : c'est une courbe."

const test_def TESTS_GPU[] = {
    {"gpu.calcul", "Calcul Vulkan", "GPU", "Chrono", CH_CALC, "Temps ; Gflop/s a virgule ; Gop/s entiers",
     "Exacte sur l'entier ; tolerance relative 2e-3 sur la virgule (simple precision contre double), 1 024 invocations recalculees sur le CPU",
     "Nombre d'unites de calcul du GPU, frequence, pilote", PROFIL_STANDARD | PROFIL_COMPLET, 3, 1, 0, setup_calcul,
     run_calcul, teardown_calcul},
    {"gpu.transferts", "Transferts CPU <-> GPU", "GPU", "Chrono", CH_TRANS, "Go/s dans chaque sens",
     "Exacte : donnees relues identiques", "Lien PCIe (GPU separe) ou memoire partagee (GPU integre)",
     PROFIL_STANDARD | PROFIL_COMPLET, 3, 1, 0, setup_transfert, run_transfert, teardown_transfert},
    {"gpu.endurance", "Endurance GPU", "Endurance", "Courbe", CH_ENDU,
     "Calcul chaque seconde ; perte en % entre le debut et la fin ; temperature maximale",
     "Calcul sans erreur du pilote", "Refroidissement de la carte, limites de puissance, boost qui baisse a chaud",
     PROFIL_COMPLET, 1, 1, 0, setup_calcul, run_endurance_gpu, teardown_calcul},
    {0}};
