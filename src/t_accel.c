/* SUBench — accélérations matérielles (section 4.5 du cahier des charges).
 * Chaque test mesure l'implémentation de référence (C simple, sans vectorisation
 * automatique), puis chaque implémentation accélérée que le processeur sait faire,
 * détectée à l'exécution. Toutes doivent donner le même résultat (ou, pour la
 * virgule, un résultat dans la tolérance). Licence MIT. */
#include "subench.h"
#include "references.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if defined(__x86_64__)
#define ARCH_X86 1
#include <cpuid.h>
#include <immintrin.h>
#elif defined(__aarch64__)
#define ARCH_ARM64 1
#include <arm_acle.h>
#include <arm_neon.h>
#include <sys/auxv.h>
/* syntaxe des extensions dans l'attribut target : Clang « aes », GCC « +aes » */
#ifdef __clang__
#define EXT(x) x
#else
#define EXT(x) "+" x
#endif
#elif defined(__arm__) && defined(__ARM_NEON)
#define ARCH_ARM32 1                /* ARMv7 avec NEON (PS Vita) : pas d'instructions AES, SHA ni CRC */
#include <arm_neon.h>
#endif

#define ACC_OCTETS  (256 * MIO)
#define VEC_N       16384           /* éléments par tableau (64 Kio en 32 bits) */
#define VEC_REPET   131072
#define VF_N        8192
#define VF_REPET    327680
#define I8_N        65536
#define I8_REPET    49152

/* ================================================================ détection */
typedef struct { int aes, sha, crc, avx2, fma, avxvnni, avx512vnni, neon, dotprod; } capacites_t;
static capacites_t CAP;
static int cap_pret = 0;

static void detecter(void)
{
    if (cap_pret) return;
    cap_pret = 1;
    memset(&CAP, 0, sizeof CAP);
#ifdef ARCH_X86
    unsigned a, b, c, d;
    if (__get_cpuid(1, &a, &b, &c, &d)) {
        CAP.crc = (c >> 20) & 1;                  /* SSE4.2 */
        CAP.aes = (c >> 25) & 1;
        int fma = (c >> 12) & 1, osxsave = (c >> 27) & 1, avx = (c >> 28) & 1;
        int ymm = 0;
        if (osxsave) {
            unsigned lo, hi;
            __asm__ volatile("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
            ymm = (lo & 6) == 6;
        }
        if (__get_cpuid_count(7, 0, &a, &b, &c, &d)) {
            CAP.avx2 = avx && ymm && ((b >> 5) & 1);
            CAP.sha = (b >> 29) & 1;
            CAP.avx512vnni = CAP.avx2 && ((c >> 11) & 1) && ((b >> 31) & 1);   /* VNNI + VL */
        }
        CAP.fma = fma && avx && ymm;
        if (__get_cpuid_count(7, 1, &a, &b, &c, &d)) CAP.avxvnni = CAP.avx2 && ((a >> 4) & 1);
    }
#elif defined(ARCH_ARM64)
    unsigned long h = getauxval(AT_HWCAP);
    CAP.neon = 1;
    CAP.aes = (h >> 3) & 1;
    CAP.sha = (h >> 6) & 1;
    CAP.crc = (h >> 7) & 1;
    CAP.dotprod = (h >> 20) & 1;
#endif
}

/* ================================================================ AES-128 */
static const uint8_t SBOX[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,
    0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,
    0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,
    0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,
    0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,
    0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16};

static const uint8_t CLE_AES[16] = {0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
                                    0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c};

static void aes_cles(const uint8_t cle[16], uint8_t rk[176])
{
    static const uint8_t rcon[10] = {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1b, 0x36};
    memcpy(rk, cle, 16);
    for (int i = 4; i < 44; i++) {
        uint8_t t[4];
        memcpy(t, rk + 4 * (i - 1), 4);
        if (i % 4 == 0) {
            uint8_t x = t[0];
            t[0] = SBOX[t[1]] ^ rcon[i / 4 - 1];
            t[1] = SBOX[t[2]];
            t[2] = SBOX[t[3]];
            t[3] = SBOX[x];
        }
        for (int k = 0; k < 4; k++) rk[4 * i + k] = rk[4 * (i - 4) + k] ^ t[k];
    }
}

static inline uint8_t xtime(uint8_t x) { return (uint8_t)((x << 1) ^ ((x >> 7) * 0x1b)); }

static void aes_bloc_ref(const uint8_t rk[176], const uint8_t in[16], uint8_t out[16])
{
    uint8_t s[16];
    for (int i = 0; i < 16; i++) s[i] = in[i] ^ rk[i];
    for (int r = 1; r <= 10; r++) {
        uint8_t t[16];
        for (int i = 0; i < 16; i++) t[i] = SBOX[s[i]];
        /* ShiftRows (état en colonnes : octet i = ligne i%4, colonne i/4) */
        for (int c = 0; c < 4; c++)
            for (int l = 0; l < 4; l++) s[4 * c + l] = t[4 * ((c + l) % 4) + l];
        if (r < 10)
            for (int c = 0; c < 4; c++) {
                uint8_t *q = s + 4 * c, a0 = q[0], a1 = q[1], a2 = q[2], a3 = q[3], tt = a0 ^ a1 ^ a2 ^ a3;
                q[0] ^= tt ^ xtime(a0 ^ a1);
                q[1] ^= tt ^ xtime(a1 ^ a2);
                q[2] ^= tt ^ xtime(a2 ^ a3);
                q[3] ^= tt ^ xtime(a3 ^ a0);
            }
        for (int i = 0; i < 16; i++) s[i] ^= rk[16 * r + i];
    }
    memcpy(out, s, 16);
}

/* Vecteur de la norme FIPS-197 (annexe C.1) : vérifie l'implémentation de référence. */
static int aes_auto_test(void)
{
    uint8_t cle[16], clair[16], rk[176], out[16];
    static const uint8_t attendu[16] = {0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30,
                                        0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a};
    for (int i = 0; i < 16; i++) {
        cle[i] = (uint8_t)i;
        clair[i] = (uint8_t)(i * 0x11);
    }
    aes_cles(cle, rk);
    aes_bloc_ref(rk, clair, out);
    return memcmp(out, attendu, 16) == 0;
}

static void aes_ref(const uint8_t *src, uint8_t *dst, size_t n)
{
    uint8_t rk[176];
    aes_cles(CLE_AES, rk);
    for (size_t i = 0; i < n; i += 16) aes_bloc_ref(rk, src + i, dst + i);
}

#ifdef ARCH_X86
__attribute__((target("aes,sse4.1"))) static void aes_ni(const uint8_t *src, uint8_t *dst, size_t n)
{
    uint8_t rk8[176];
    aes_cles(CLE_AES, rk8);
    __m128i rk[11];
    for (int i = 0; i < 11; i++) rk[i] = _mm_loadu_si128((const __m128i *)(rk8 + 16 * i));
    size_t i = 0;
    for (; i + 128 <= n; i += 128) {            /* 8 blocs en vol pour remplir le pipeline */
        __m128i b[8];
        for (int k = 0; k < 8; k++) b[k] = _mm_xor_si128(_mm_loadu_si128((const __m128i *)(src + i + 16 * k)), rk[0]);
        for (int r = 1; r < 10; r++)
            for (int k = 0; k < 8; k++) b[k] = _mm_aesenc_si128(b[k], rk[r]);
        for (int k = 0; k < 8; k++) _mm_storeu_si128((__m128i *)(dst + i + 16 * k), _mm_aesenclast_si128(b[k], rk[10]));
    }
    for (; i < n; i += 16) {
        __m128i b = _mm_xor_si128(_mm_loadu_si128((const __m128i *)(src + i)), rk[0]);
        for (int r = 1; r < 10; r++) b = _mm_aesenc_si128(b, rk[r]);
        _mm_storeu_si128((__m128i *)(dst + i), _mm_aesenclast_si128(b, rk[10]));
    }
}
#endif

#ifdef ARCH_ARM64
__attribute__((target(EXT("aes")))) static void aes_arm(const uint8_t *src, uint8_t *dst, size_t n)
{
    uint8_t rk8[176];
    aes_cles(CLE_AES, rk8);
    uint8x16_t rk[11];
    for (int i = 0; i < 11; i++) rk[i] = vld1q_u8(rk8 + 16 * i);
    size_t i = 0;
    for (; i + 64 <= n; i += 64) {
        uint8x16_t b[4];
        for (int k = 0; k < 4; k++) b[k] = vld1q_u8(src + i + 16 * k);
        for (int r = 0; r < 9; r++)
            for (int k = 0; k < 4; k++) b[k] = vaesmcq_u8(vaeseq_u8(b[k], rk[r]));
        for (int k = 0; k < 4; k++) vst1q_u8(dst + i + 16 * k, veorq_u8(vaeseq_u8(b[k], rk[9]), rk[10]));
    }
    for (; i < n; i += 16) {
        uint8x16_t b = vld1q_u8(src + i);
        for (int r = 0; r < 9; r++) b = vaesmcq_u8(vaeseq_u8(b, rk[r]));
        vst1q_u8(dst + i, veorq_u8(vaeseq_u8(b, rk[9]), rk[10]));
    }
}
#endif

/* ================================================================ SHA-256 */
#if defined(ARCH_X86) || defined(ARCH_ARM64)
static const uint32_t K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

/* Les implémentations accélérées traitent les blocs complets ; le bourrage final est
 * commun (même fonction que la référence). */
typedef void (*sha_blocs_fn)(uint32_t h[8], const uint8_t *p, size_t nb);

#ifdef ARCH_X86
__attribute__((target("sha,sse4.1,ssse3"))) static void sha_ni(uint32_t h[8], const uint8_t *p, size_t nb)
{
    const __m128i MASQUE = _mm_set_epi64x(0x0c0d0e0f08090a0bULL, 0x0405060700010203ULL);
    __m128i tmp = _mm_loadu_si128((const __m128i *)&h[0]);
    __m128i s1 = _mm_loadu_si128((const __m128i *)&h[4]);
    tmp = _mm_shuffle_epi32(tmp, 0xB1);
    s1 = _mm_shuffle_epi32(s1, 0x1B);
    __m128i s0 = _mm_alignr_epi8(tmp, s1, 8);
    s1 = _mm_blend_epi16(s1, tmp, 0xF0);
    while (nb--) {
        __m128i abef = s0, cdgh = s1, w[4], msg;
        for (int i = 0; i < 16; i++) {
            if (i < 4) w[i] = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i *)(p + 16 * i)), MASQUE);
            msg = _mm_add_epi32(w[i % 4], _mm_loadu_si128((const __m128i *)&K256[4 * i]));
            s1 = _mm_sha256rnds2_epu32(s1, s0, msg);
            if (i >= 3 && i <= 14) {
                __m128i t = _mm_alignr_epi8(w[i % 4], w[(i + 3) % 4], 4);
                w[(i + 1) % 4] = _mm_add_epi32(w[(i + 1) % 4], t);
                w[(i + 1) % 4] = _mm_sha256msg2_epu32(w[(i + 1) % 4], w[i % 4]);
            }
            msg = _mm_shuffle_epi32(msg, 0x0E);
            s0 = _mm_sha256rnds2_epu32(s0, s1, msg);
            if (i >= 1 && i <= 12) w[(i + 3) % 4] = _mm_sha256msg1_epu32(w[(i + 3) % 4], w[i % 4]);
        }
        s0 = _mm_add_epi32(s0, abef);
        s1 = _mm_add_epi32(s1, cdgh);
        p += 64;
    }
    tmp = _mm_shuffle_epi32(s0, 0x1B);
    s1 = _mm_shuffle_epi32(s1, 0xB1);
    s0 = _mm_blend_epi16(tmp, s1, 0xF0);
    s1 = _mm_alignr_epi8(s1, tmp, 8);
    _mm_storeu_si128((__m128i *)&h[0], s0);
    _mm_storeu_si128((__m128i *)&h[4], s1);
}
#endif

#ifdef ARCH_ARM64
__attribute__((target(EXT("sha2")))) static void sha_arm(uint32_t h[8], const uint8_t *p, size_t nb)
{
    uint32x4_t s0 = vld1q_u32(&h[0]), s1 = vld1q_u32(&h[4]);
    while (nb--) {
        uint32x4_t abcd = s0, efgh = s1, w[4];
        for (int k = 0; k < 4; k++) w[k] = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 16 * k)));
        uint32x4_t cur = vaddq_u32(w[0], vld1q_u32(&K256[0]));
        for (int i = 0; i < 16; i++) {
            if (i < 12) w[i % 4] = vsha256su0q_u32(w[i % 4], w[(i + 1) % 4]);
            uint32x4_t s0_avant = s0;
            uint32x4_t suivant = cur;
            if (i < 15) suivant = vaddq_u32(w[(i + 1) % 4], vld1q_u32(&K256[4 * (i + 1)]));
            s0 = vsha256hq_u32(s0, s1, cur);
            s1 = vsha256h2q_u32(s1, s0_avant, cur);
            if (i < 12) w[i % 4] = vsha256su1q_u32(w[i % 4], w[(i + 2) % 4], w[(i + 3) % 4]);
            cur = suivant;
        }
        s0 = vaddq_u32(s0, abcd);
        s1 = vaddq_u32(s1, efgh);
        p += 64;
    }
    vst1q_u32(&h[0], s0);
    vst1q_u32(&h[4], s1);
}
#endif

static void sha_avec(sha_blocs_fn f, const uint8_t *d, size_t n, uint8_t out[32])
{
    sha256_t s;
    sha256_init(&s);
    size_t nb = n / 64;
    f(s.h, d, nb);
    s.n = nb * 64;
    s.len = 0;
    sha256_maj(&s, d + nb * 64, n - nb * 64);
    s.n = n;
    sha256_fin(&s, out);
}
#endif

/* ================================================================ CRC32C */
static uint32_t crc32c_table[8][256];

static uint32_t crc32c_ref(uint32_t crc, const uint8_t *p, size_t n)
{
    if (!crc32c_table[0][1]) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? 0x82F63B78u ^ (c >> 1) : c >> 1;
            crc32c_table[0][i] = c;
        }
        for (uint32_t i = 0; i < 256; i++)
            for (int t = 1; t < 8; t++)
                crc32c_table[t][i] = (crc32c_table[t - 1][i] >> 8) ^ crc32c_table[0][crc32c_table[t - 1][i] & 0xFF];
    }
    crc = ~crc;
    while (n >= 8) {
        uint32_t a = crc ^ ((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
        uint32_t b = (uint32_t)p[4] | (uint32_t)p[5] << 8 | (uint32_t)p[6] << 16 | (uint32_t)p[7] << 24;
        crc = crc32c_table[7][a & 0xFF] ^ crc32c_table[6][(a >> 8) & 0xFF] ^ crc32c_table[5][(a >> 16) & 0xFF] ^
              crc32c_table[4][a >> 24] ^ crc32c_table[3][b & 0xFF] ^ crc32c_table[2][(b >> 8) & 0xFF] ^
              crc32c_table[1][(b >> 16) & 0xFF] ^ crc32c_table[0][b >> 24];
        p += 8;
        n -= 8;
    }
    while (n--) crc = crc32c_table[0][(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

#ifdef ARCH_X86
__attribute__((target("sse4.2"))) static uint32_t crc32c_x86(uint32_t crc, const uint8_t *p, size_t n)
{
    uint64_t c = ~crc & 0xFFFFFFFFu;
    while (n >= 8) {
        uint64_t v;
        memcpy(&v, p, 8);
        c = _mm_crc32_u64(c, v);
        p += 8;
        n -= 8;
    }
    uint32_t c32 = (uint32_t)c;
    while (n--) c32 = _mm_crc32_u8(c32, *p++);
    return ~c32;
}
#endif

#ifdef ARCH_ARM64
__attribute__((target(EXT("crc")))) static uint32_t crc32c_arm(uint32_t crc, const uint8_t *p, size_t n)
{
    uint32_t c = ~crc;
    while (n >= 8) {
        uint64_t v;
        memcpy(&v, p, 8);
        c = __crc32cd(c, v);
        p += 8;
        n -= 8;
    }
    while (n--) c = __crc32cb(c, *p++);
    return ~c;
}
#endif

/* ================================================================ vectoriel entier */
/* somme de a[i] × b[i] sur 32 bits non signés, répétée ; les accumulateurs débordent volontairement */
__attribute__((noinline)) static uint32_t vec_entier_ref(const uint32_t *a, const uint32_t *b)
{
    uint32_t s = 0;
#if defined(__clang__)
#pragma clang loop vectorize(disable) interleave(disable)
#endif
    for (int r = 0; r < VEC_REPET; r++)
        for (int i = 0; i < VEC_N; i++) s += a[i] * b[i] + (uint32_t)r;
    return s;
}

#ifdef ARCH_X86
__attribute__((target("avx2"))) static uint32_t vec_entier_avx2(const uint32_t *a, const uint32_t *b)
{
    __m256i acc = _mm256_setzero_si256();
    for (int r = 0; r < VEC_REPET; r++) {
        __m256i vr = _mm256_set1_epi32(r);
        for (int i = 0; i < VEC_N; i += 8) {
            __m256i p = _mm256_mullo_epi32(_mm256_loadu_si256((const __m256i *)(a + i)),
                                           _mm256_loadu_si256((const __m256i *)(b + i)));
            acc = _mm256_add_epi32(acc, _mm256_add_epi32(p, vr));
        }
    }
    uint32_t t[8];
    _mm256_storeu_si256((__m256i *)t, acc);
    uint32_t s = 0;
    for (int k = 0; k < 8; k++) s += t[k];
    return s;
}
#endif

#ifdef ARCH_ARM64
static uint32_t vec_entier_neon(const uint32_t *a, const uint32_t *b)
{
    uint32x4_t acc0 = vdupq_n_u32(0), acc1 = vdupq_n_u32(0);
    for (int r = 0; r < VEC_REPET; r++) {
        uint32x4_t vr = vdupq_n_u32((uint32_t)r);
        for (int i = 0; i < VEC_N; i += 8) {
            acc0 = vmlaq_u32(vaddq_u32(acc0, vr), vld1q_u32(a + i), vld1q_u32(b + i));
            acc1 = vmlaq_u32(vaddq_u32(acc1, vr), vld1q_u32(a + i + 4), vld1q_u32(b + i + 4));
        }
    }
    return vaddvq_u32(vaddq_u32(acc0, acc1));
}
#endif

#ifdef ARCH_ARM32
static uint32_t somme_u32x4(uint32x4_t v)
{
    uint32x2_t s = vadd_u32(vget_low_u32(v), vget_high_u32(v));
    return vget_lane_u32(vpadd_u32(s, s), 0);
}

static uint32_t vec_entier_neon32(const uint32_t *a, const uint32_t *b)
{
    uint32x4_t acc0 = vdupq_n_u32(0), acc1 = vdupq_n_u32(0);
    for (int r = 0; r < VEC_REPET; r++) {
        uint32x4_t vr = vdupq_n_u32((uint32_t)r);
        for (int i = 0; i < VEC_N; i += 8) {
            acc0 = vmlaq_u32(vaddq_u32(acc0, vr), vld1q_u32(a + i), vld1q_u32(b + i));
            acc1 = vmlaq_u32(vaddq_u32(acc1, vr), vld1q_u32(a + i + 4), vld1q_u32(b + i + 4));
        }
    }
    return somme_u32x4(vaddq_u32(acc0, acc1));
}
#endif

/* ================================================================ vectoriel à virgule */
/* y[i] = y[i] × 0,5 + x[i], répété : converge vers 2·x[i] */
__attribute__((noinline)) static double vec_virgule_ref(float *y, const float *x)
{
#if defined(__clang__)
#pragma clang loop vectorize(disable) interleave(disable)
#endif
    for (int r = 0; r < VF_REPET; r++)
        for (int i = 0; i < VF_N; i++) y[i] = y[i] * 0.5f + x[i];
    double s = 0;
    for (int i = 0; i < VF_N; i++) s += y[i];
    return s;
}

#ifdef ARCH_X86
__attribute__((target("avx2"))) static double vec_virgule_avx2(float *y, const float *x)
{
    __m256 m = _mm256_set1_ps(0.5f);
    for (int r = 0; r < VF_REPET; r++)
        for (int i = 0; i < VF_N; i += 8)
            _mm256_storeu_ps(y + i, _mm256_add_ps(_mm256_mul_ps(_mm256_loadu_ps(y + i), m), _mm256_loadu_ps(x + i)));
    double s = 0;
    for (int i = 0; i < VF_N; i++) s += y[i];
    return s;
}
__attribute__((target("avx2,fma"))) static double vec_virgule_fma(float *y, const float *x)
{
    __m256 m = _mm256_set1_ps(0.5f);
    for (int r = 0; r < VF_REPET; r++)
        for (int i = 0; i < VF_N; i += 8)
            _mm256_storeu_ps(y + i, _mm256_fmadd_ps(_mm256_loadu_ps(y + i), m, _mm256_loadu_ps(x + i)));
    double s = 0;
    for (int i = 0; i < VF_N; i++) s += y[i];
    return s;
}
#endif

#ifdef ARCH_ARM64
static double vec_virgule_neon(float *y, const float *x)
{
    float32x4_t m = vdupq_n_f32(0.5f);
    for (int r = 0; r < VF_REPET; r++)
        for (int i = 0; i < VF_N; i += 4) vst1q_f32(y + i, vfmaq_f32(vld1q_f32(x + i), vld1q_f32(y + i), m));
    double s = 0;
    for (int i = 0; i < VF_N; i++) s += y[i];
    return s;
}
#endif

#ifdef ARCH_ARM32
/* Cortex-A9 : pas de FMA (VFPv3) ; VMLA arrondit le produit puis la somme, comme la référence */
static double vec_virgule_neon32(float *y, const float *x)
{
    float32x4_t m = vdupq_n_f32(0.5f);
    for (int r = 0; r < VF_REPET; r++)
        for (int i = 0; i < VF_N; i += 4) vst1q_f32(y + i, vmlaq_f32(vld1q_f32(x + i), vld1q_f32(y + i), m));
    double s = 0;
    for (int i = 0; i < VF_N; i++) s += y[i];
    return s;
}
#endif

/* ================================================================ IA int8 */
/* somme de a[i] × b[i], a dans [0, 127] (non signé), b signé, en 32 bits */
__attribute__((noinline)) static int32_t i8_ref(const uint8_t *a, const int8_t *b)
{
    uint32_t s = 0;                      /* non signé : débordement défini, comme les instructions */
#if defined(__clang__)
#pragma clang loop vectorize(disable) interleave(disable)
#endif
    for (int r = 0; r < I8_REPET; r++)
        for (int i = 0; i < I8_N; i++) s += (uint32_t)((int32_t)a[i] * (int32_t)b[i]);
    return (int32_t)s;
}

#ifdef ARCH_X86
__attribute__((target("avx2"))) static int32_t i8_avx2(const uint8_t *a, const int8_t *b)
{
    __m256i q[4] = {_mm256_setzero_si256(), _mm256_setzero_si256(), _mm256_setzero_si256(), _mm256_setzero_si256()};
    __m256i un = _mm256_set1_epi16(1);
    for (int r = 0; r < I8_REPET; r++)
        for (int i = 0; i < I8_N; i += 128)
            for (int k = 0; k < 4; k++) {
                __m256i p = _mm256_maddubs_epi16(_mm256_loadu_si256((const __m256i *)(a + i + 32 * k)),
                                                 _mm256_loadu_si256((const __m256i *)(b + i + 32 * k)));
                q[k] = _mm256_add_epi32(q[k], _mm256_madd_epi16(p, un));
            }
    __m256i acc = _mm256_add_epi32(_mm256_add_epi32(q[0], q[1]), _mm256_add_epi32(q[2], q[3]));
    int32_t t[8];
    _mm256_storeu_si256((__m256i *)t, acc);
    int32_t s = 0;
    for (int k = 0; k < 8; k++) s += t[k];
    return s;
}
__attribute__((target("avx2,avxvnni"))) static int32_t i8_avxvnni(const uint8_t *a, const int8_t *b)
{
    __m256i q[4] = {_mm256_setzero_si256(), _mm256_setzero_si256(), _mm256_setzero_si256(), _mm256_setzero_si256()};
    for (int r = 0; r < I8_REPET; r++)
        for (int i = 0; i < I8_N; i += 128)
            for (int k = 0; k < 4; k++)
                q[k] = _mm256_dpbusd_avx_epi32(q[k], _mm256_loadu_si256((const __m256i *)(a + i + 32 * k)),
                                         _mm256_loadu_si256((const __m256i *)(b + i + 32 * k)));
    __m256i acc = _mm256_add_epi32(_mm256_add_epi32(q[0], q[1]), _mm256_add_epi32(q[2], q[3]));
    int32_t t[8];
    _mm256_storeu_si256((__m256i *)t, acc);
    int32_t s = 0;
    for (int k = 0; k < 8; k++) s += t[k];
    return s;
}
__attribute__((target("avx2,avx512vnni,avx512vl"))) static int32_t i8_avx512vnni(const uint8_t *a, const int8_t *b)
{
    __m256i q[4] = {_mm256_setzero_si256(), _mm256_setzero_si256(), _mm256_setzero_si256(), _mm256_setzero_si256()};
    for (int r = 0; r < I8_REPET; r++)
        for (int i = 0; i < I8_N; i += 128)
            for (int k = 0; k < 4; k++)
                q[k] = _mm256_dpbusd_epi32(q[k], _mm256_loadu_si256((const __m256i *)(a + i + 32 * k)),
                                         _mm256_loadu_si256((const __m256i *)(b + i + 32 * k)));
    __m256i acc = _mm256_add_epi32(_mm256_add_epi32(q[0], q[1]), _mm256_add_epi32(q[2], q[3]));
    int32_t t[8];
    _mm256_storeu_si256((__m256i *)t, acc);
    int32_t s = 0;
    for (int k = 0; k < 8; k++) s += t[k];
    return s;
}
#endif

#ifdef ARCH_ARM64
static int32_t i8_neon(const uint8_t *a, const int8_t *b)
{
    int32x4_t acc = vdupq_n_s32(0);
    for (int r = 0; r < I8_REPET; r++)
        for (int i = 0; i < I8_N; i += 16) {
            int8x16_t va = vreinterpretq_s8_u8(vld1q_u8(a + i)), vb = vld1q_s8(b + i);
            int16x8_t lo = vmull_s8(vget_low_s8(va), vget_low_s8(vb));
            int16x8_t hi = vmull_s8(vget_high_s8(va), vget_high_s8(vb));
            acc = vpadalq_s16(acc, lo);
            acc = vpadalq_s16(acc, hi);
        }
    return vaddvq_s32(acc);
}
__attribute__((target(EXT("dotprod")))) static int32_t i8_dotprod(const uint8_t *a, const int8_t *b)
{
    int32x4_t acc0 = vdupq_n_s32(0), acc1 = vdupq_n_s32(0);
    for (int r = 0; r < I8_REPET; r++)
        for (int i = 0; i < I8_N; i += 32) {
            acc0 = vdotq_s32(acc0, vreinterpretq_s8_u8(vld1q_u8(a + i)), vld1q_s8(b + i));
            acc1 = vdotq_s32(acc1, vreinterpretq_s8_u8(vld1q_u8(a + i + 16)), vld1q_s8(b + i + 16));
        }
    return vaddvq_s32(vaddq_s32(acc0, acc1));
}
#endif

#ifdef ARCH_ARM32
static int32_t i8_neon32(const uint8_t *a, const int8_t *b)
{
    int32x4_t acc = vdupq_n_s32(0);
    for (int r = 0; r < I8_REPET; r++)
        for (int i = 0; i < I8_N; i += 16) {
            int8x16_t va = vreinterpretq_s8_u8(vld1q_u8(a + i)), vb = vld1q_s8(b + i);
            acc = vpadalq_s16(acc, vmull_s8(vget_low_s8(va), vget_low_s8(vb)));
            acc = vpadalq_s16(acc, vmull_s8(vget_high_s8(va), vget_high_s8(vb)));
        }
    return (int32_t)somme_u32x4(vreinterpretq_u32_s32(acc));
}
#endif

/* ================================================================ données communes */
typedef struct {
    uint8_t *src, *dst;
    uint32_t *va, *vb;
    float *fx, *fy;
    uint8_t *ia;
    int8_t *ib;
} donnees_t;

static int setup_accel(const test_def *t, contexte_t *c, void **etat, passe_t *d)
{
    (void)c;
    detecter();
    if (t->arg <= 2 && exiger_memoire(d, 2.0 * ACC_OCTETS) != 0) return -1;
    if (t->arg == 0 && !aes_auto_test()) {
        passe_echec(d, STATUT_INVALIDE, "invalide : l'AES de reference ne donne pas le vecteur FIPS-197");
        return -1;
    }
    donnees_t *x = calloc(1, sizeof *x);
    rng_t r;
    rng_init(&r, SUBENCH_GRAINE ^ 0xACC);
    if (t->arg <= 2) {
        x->src = alloc_alignee(ACC_OCTETS, 64);
        x->dst = alloc_alignee(ACC_OCTETS, 64);
        if (!x->src || !x->dst) {
            passe_echec(d, STATUT_ECHEC, "echec : memoire insuffisante (2 x 256 Mio)");
            libere_alignee(x->src);
            libere_alignee(x->dst);
            free(x);
            return -1;
        }
        rng_remplir(&r, x->src, ACC_OCTETS);
    } else {
        x->va = alloc_alignee(VEC_N * 4, 64);
        x->vb = alloc_alignee(VEC_N * 4, 64);
        x->fx = alloc_alignee(VF_N * 4, 64);
        x->fy = alloc_alignee(VF_N * 4, 64);
        x->ia = alloc_alignee(I8_N, 64);
        x->ib = alloc_alignee(I8_N, 64);
        for (int i = 0; i < VEC_N; i++) {
            x->va[i] = (uint32_t)rng_u64(&r);
            x->vb[i] = (uint32_t)rng_u64(&r);
        }
        for (int i = 0; i < VF_N; i++) x->fx[i] = (float)(rng_borne(&r, 1000)) / 250.0f;
        for (int i = 0; i < I8_N; i++) {
            x->ia[i] = (uint8_t)rng_borne(&r, 128);
            x->ib[i] = (int8_t)((int)rng_borne(&r, 256) - 128);
        }
    }
    *etat = x;
    return 0;
}

static void teardown_accel(const test_def *t, contexte_t *c, void *etat)
{
    (void)t; (void)c;
    donnees_t *x = etat;
    if (!x) return;
    libere_alignee(x->src); libere_alignee(x->dst);
    libere_alignee(x->va); libere_alignee(x->vb);
    libere_alignee(x->fx); libere_alignee(x->fy);
    libere_alignee(x->ia); libere_alignee(x->ib);
    free(x);
}

/* ---------------------------------------------------------------- exécution d'une variante */
typedef struct {
    int test;                 /* t->arg */
    int variante;             /* 0 = référence, puis spécifiques */
    donnees_t *x;
    double dt;
    uint64_t res;             /* résultat exact (ou bits du double) */
    double res_f;
} var_t;

static void corps_var(int idx, void *arg)
{
    (void)idx;
    var_t *v = arg;
    donnees_t *x = v->x;
    double t0 = maintenant();
    switch (v->test) {
    case 0: {                                           /* AES */
        void (*f)(const uint8_t *, uint8_t *, size_t) = aes_ref;
#ifdef ARCH_X86
        if (v->variante == 1) f = aes_ni;
#endif
#ifdef ARCH_ARM64
        if (v->variante == 1) f = aes_arm;
#endif
        f(x->src, x->dst, ACC_OCTETS);
        v->dt = maintenant() - t0;
        v->res = xxh64(x->dst, ACC_OCTETS, 0);
        break;
    }
    case 1: {                                           /* SHA-256 */
        uint8_t d[32];
        if (v->variante == 0) {
            sha256_t s;
            sha256_init(&s);
            sha256_maj(&s, x->src, ACC_OCTETS);
            sha256_fin(&s, d);
        }
#ifdef ARCH_X86
        if (v->variante == 1) sha_avec(sha_ni, x->src, ACC_OCTETS, d);
#endif
#ifdef ARCH_ARM64
        if (v->variante == 1) sha_avec(sha_arm, x->src, ACC_OCTETS, d);
#endif
        v->dt = maintenant() - t0;
        v->res = xxh64(d, 32, 0);
        break;
    }
    case 2: {                                           /* CRC32C */
        uint32_t c = 0;
        if (v->variante == 0) c = crc32c_ref(0, x->src, ACC_OCTETS);
#ifdef ARCH_X86
        if (v->variante == 1) c = crc32c_x86(0, x->src, ACC_OCTETS);
#endif
#ifdef ARCH_ARM64
        if (v->variante == 1) c = crc32c_arm(0, x->src, ACC_OCTETS);
#endif
        v->dt = maintenant() - t0;
        v->res = c;
        break;
    }
    case 3: {                                           /* vectoriel entier */
        uint32_t s = 0;
        if (v->variante == 0) s = vec_entier_ref(x->va, x->vb);
#ifdef ARCH_X86
        if (v->variante == 1) s = vec_entier_avx2(x->va, x->vb);
#endif
#ifdef ARCH_ARM64
        if (v->variante == 1) s = vec_entier_neon(x->va, x->vb);
#endif
#ifdef ARCH_ARM32
        if (v->variante == 1) s = vec_entier_neon32(x->va, x->vb);
#endif
        v->dt = maintenant() - t0;
        v->res = s;
        break;
    }
    case 4: {                                           /* vectoriel virgule */
        memset(x->fy, 0, VF_N * 4);
        t0 = maintenant();
        double s = 0;
        if (v->variante == 0) s = vec_virgule_ref(x->fy, x->fx);
#ifdef ARCH_X86
        if (v->variante == 1) s = vec_virgule_avx2(x->fy, x->fx);
        if (v->variante == 2) s = vec_virgule_fma(x->fy, x->fx);
#endif
#ifdef ARCH_ARM64
        if (v->variante == 1) s = vec_virgule_neon(x->fy, x->fx);
#endif
#ifdef ARCH_ARM32
        if (v->variante == 1) s = vec_virgule_neon32(x->fy, x->fx);
#endif
        v->dt = maintenant() - t0;
        v->res_f = s;
        break;
    }
    case 5: {                                           /* IA int8 */
        int32_t s = 0;
        if (v->variante == 0) s = i8_ref(x->ia, x->ib);
#ifdef ARCH_X86
        if (v->variante == 1) s = i8_avx2(x->ia, x->ib);
        if (v->variante == 2) s = i8_avxvnni(x->ia, x->ib);
        if (v->variante == 3) s = i8_avx512vnni(x->ia, x->ib);
#endif
#ifdef ARCH_ARM64
        if (v->variante == 1) s = i8_neon(x->ia, x->ib);
        if (v->variante == 2) s = i8_dotprod(x->ia, x->ib);
#endif
#ifdef ARCH_ARM32
        if (v->variante == 1) s = i8_neon32(x->ia, x->ib);
#endif
        v->dt = maintenant() - t0;
        v->res = (uint32_t)s;
        break;
    }
    }
}

/* Variantes accélérées disponibles : noms (vide = non compilée pour cette architecture). */
static int variantes(int test, const char *noms[4], int dispo[4])
{
    detecter();
    for (int i = 0; i < 4; i++) { noms[i] = NULL; dispo[i] = 0; }
    noms[0] = "reference C";
    dispo[0] = 1;
#ifdef ARCH_X86
    switch (test) {
    case 0: noms[1] = "AES-NI"; dispo[1] = CAP.aes; return 2;
    case 1: noms[1] = "SHA-NI"; dispo[1] = CAP.sha; return 2;
    case 2: noms[1] = "SSE4.2 (instruction CRC32)"; dispo[1] = CAP.crc; return 2;
    case 3: noms[1] = "AVX2"; dispo[1] = CAP.avx2; return 2;
    case 4: noms[1] = "AVX2"; dispo[1] = CAP.avx2; noms[2] = "AVX2 + FMA"; dispo[2] = CAP.fma && CAP.avx2; return 3;
    case 5: noms[1] = "AVX2"; dispo[1] = CAP.avx2; noms[2] = "AVX-VNNI"; dispo[2] = CAP.avxvnni;
            noms[3] = "AVX-512 VNNI"; dispo[3] = CAP.avx512vnni; return 4;
    }
#elif defined(ARCH_ARM64)
    switch (test) {
    case 0: noms[1] = "ARMv8 AES"; dispo[1] = CAP.aes; return 2;
    case 1: noms[1] = "ARMv8 SHA2"; dispo[1] = CAP.sha; return 2;
    case 2: noms[1] = "ARMv8 CRC32"; dispo[1] = CAP.crc; return 2;
    case 3: noms[1] = "NEON"; dispo[1] = 1; return 2;
    case 4: noms[1] = "NEON (FMA)"; dispo[1] = 1; return 2;
    case 5: noms[1] = "NEON"; dispo[1] = 1; noms[2] = "dotprod (SDOT)"; dispo[2] = CAP.dotprod; return 3;
    }
#elif defined(ARCH_ARM32)
    switch (test) {
    case 3: noms[1] = "NEON (ARMv7)"; dispo[1] = 1; return 2;
    case 4: noms[1] = "NEON (ARMv7, sans FMA)"; dispo[1] = 1; return 2;
    case 5: noms[1] = "NEON (ARMv7)"; dispo[1] = 1; return 2;
    }
#endif
    (void)test;
    return 1;
}

static uint64_t attendu(int test)
{
    switch (test) {
    case 0: return REF_ACC_AES;
    case 1: return REF_ACC_SHA;
    case 2: return REF_ACC_CRC;
    case 3: return REF_ACC_VEC;
    case 5: return REF_ACC_I8;
    }
    return 0;
}

static void run_accel(const test_def *t, contexte_t *c, void *etat, passe_t *p)
{
    const char *noms[4];
    int dispo[4];
    int nv = variantes(t->arg, noms, dispo);
    double t_ref = 0, t_best = 0;
    int ok = 1, meilleur = -1;
    double ref_f = 0;
    char det[200] = "";
    size_t pos = 0;
    for (int k = 0; k < nv; k++) {
        if (!dispo[k]) {
            passe_info(p, k == 1 ? "variante_1" : k == 2 ? "variante_2" : "variante_3", "%s : non disponible sur ce processeur",
                       noms[k]);
            continue;
        }
        var_t v = {.test = t->arg, .variante = k, .x = etat};
        lancer_threads(1, cpus_test(t, c), corps_var, &v, p);
        char nom[48], lib[96];
        if (k == 0) {
            t_ref = v.dt;
            ref_f = v.res_f;
            metrique(p, "temps_reference", "Implementation de reference (C simple)", "s", 0, v.dt);
        } else {
            snprintf(nom, sizeof nom, "temps_v%d", k);
            snprintf(lib, sizeof lib, "%s", noms[k]);
            metrique(p, nom, lib, "s", 0, v.dt);
            if (meilleur < 0 || v.dt < t_best) {
                t_best = v.dt;
                meilleur = k;
            }
        }
        int conforme;
        if (t->arg == 4) {
            double e = fabs(v.res_f - ref_f) / fabs(ref_f);
            conforme = e < 1e-5;
            pos += (size_t)snprintf(det + pos, sizeof det - pos, "%s%s %s", pos ? ", " : "", noms[k], conforme ? "ok" : "ECART");
        } else {
            conforme = v.res == attendu(t->arg);
            pos += (size_t)snprintf(det + pos, sizeof det - pos, "%s%s %s", pos ? ", " : "", noms[k], conforme ? "ok" : "FAUX");
        }
        ok &= conforme;
    }
    if (meilleur > 0) {
        metrique(p, "gain", "Gain de la meilleure acceleration (reference / accelere)", "x", 1, t_ref / t_best);
        passe_info(p, "acceleration", "%s", noms[meilleur]);
    } else {
        passe_info(p, "acceleration", "aucune acceleration materielle disponible sur ce processeur");
    }
    p->valide = ok;
    snprintf(p->validation, sizeof p->validation, "%s : %s%s", ok ? "conforme" : "NON CONFORME", det,
             t->arg == 4 ? " (tolerance relative 1e-5)" : " (resultat identique a la reference)");
}

/* Pour tools/references.c : résultats de la référence. */
void references_accel(uint64_t out[6]);
void references_accel(uint64_t out[6])
{
    test_def t = {0};
    passe_t d;
    memset(&d, 0, sizeof d);
    for (int k = 0; k < 6; k++) {
        if (k == 4) { out[k] = 0; continue; }
        t.arg = k <= 2 ? k : 3;
        void *e = NULL;
        setup_accel(&t, NULL, &e, &d);
        var_t v = {.test = k, .variante = 0, .x = e};
        corps_var(0, &v);
        out[k] = v.res;
        teardown_accel(&t, NULL, e);
    }
}

/* ---------------------------------------------------------------- catalogue */
#define CH_AES "Chiffrement AES-128 (mode ECB, cle de test de la norme FIPS-197) de 256 Mio pseudo-aleatoires, " \
               "d'abord avec l'implementation de reference (C simple, octet par octet), puis avec les instructions " \
               "AES du processeur si elles existent."
#define CH_SHA "SHA-256 de 256 Mio pseudo-aleatoires : reference C, puis instructions SHA (SHA-NI sur x86, " \
               "extensions SHA2 sur ARM)."
#define CH_CRC "CRC32C (polynome de Castagnoli, celui des instructions materielles) de 256 Mio : reference par " \
               "tables, puis instruction CRC32 du processeur."
#define CH_VEC "Somme de a[i] x b[i] + r sur deux tableaux de 16 384 entiers 32 bits (64 Kio chacun, dans le cache), " \
               "repetee 131 072 fois : reference scalaire, puis calcul vectoriel (AVX2 ou NEON)."
#define CH_VF "y[i] = y[i] x 0,5 + x[i] sur 8 192 nombres a virgule simple precision, repete 327 680 fois : reference " \
              "scalaire, puis vectoriel (AVX2, AVX2 + FMA, NEON)."
#define CH_I8 "Produit scalaire de 65 536 octets non signes (0 a 127) par 65 536 octets signes, en entiers 32 bits, " \
              "repete 49 152 fois : le calcul de base des modeles d'IA quantifies. Reference scalaire, puis AVX2, " \
              "AVX-VNNI, AVX-512 VNNI, NEON ou dotprod selon le processeur."
#define A(id, nom, arg, ch, val, infl)                                                                             \
    {id, nom, "Accelerations", "Chrono", ch, "Temps de la reference et de chaque acceleration ; gain", val, infl, \
     PROFIL_STANDARD, 3, 1, arg, setup_accel, run_accel, teardown_accel}

const test_def TESTS_ACCEL[] = {
    A("acc.aes", "Chiffrement AES", 0, CH_AES, "Exacte : empreinte du texte chiffre (et vecteur de test FIPS-197)",
      "Instructions AES (AES-NI, ARMv8 AES) ; disques chiffres, VPN"),
    A("acc.sha256", "Empreinte SHA-256", 1, CH_SHA, "Exacte : empreinte identique a la reference",
      "Instructions SHA (absentes du 4770K) ; verification de fichiers"),
    A("acc.crc32c", "CRC32C", 2, CH_CRC, "Exacte : CRC identique a la reference", "Instruction CRC32 ; stockage, reseau"),
    A("acc.vec_entier", "Calcul vectoriel entier", 3, CH_VEC, "Exacte : somme identique a la reference",
      "Largeur des registres vectoriels (128 ou 256 bits)"),
    A("acc.vec_virgule", "Calcul vectoriel a virgule", 4, CH_VF, "Tolerance relative 1e-5 sur la somme (FMA arrondit une fois)",
      "Largeur des registres vectoriels, FMA"),
    A("acc.ia_int8", "Calcul IA int8", 5, CH_I8, "Exacte : produit scalaire identique a la reference",
      "Instructions de produit scalaire 8 bits (VNNI, dotprod) ; IA locale"),
    {0}};
