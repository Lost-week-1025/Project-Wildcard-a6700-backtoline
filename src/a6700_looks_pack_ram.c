/* a6700_looks_pack_ram.c -- 100% Zero-Flash RAM-Only Resident Creative Look Pack Switcher.
 *
 * Target: Sony ILCE-6700 (a6700) FW v2.00 ONLY (stock SHA-256 + 3 CP code pages verified).
 *
 * ZERO-FLASH, ZERO-MPROTECT, ZERO-CP-CODE-PATCH ARCHITECTURE:
 *   1. Stage 1 (/tmp/jiritsu/libJit.so):
 *        - Checks if already resident via dlsym(NULL, "a6700_apply_look_pack") -> ALREADY_INSTALLED.
 *        - Verifies libJiritsu.so SHA-256, copies self to volatile RAM tmpfs
 *          /tmp_wbshd/a6700_looks_pack.so, loads with dlopen(..., RTLD_NOW | RTLD_GLOBAL),
 *          and IMMEDIATELY unlinks /tmp_wbshd/a6700_looks_pack.so.
 *        - If Stage 2 failed identity checks (ready != 1), calls dlclose cleanly.
 *   2. Stage 2 (permanently pinned in volatile RAM until battery pull):
 *        - Locks libsencore.so & libJiritsu.so SHA-256 + 3 prologues + 3 pure-code CP 4KB pages.
 *        - Exports two C functions resolved via dlsym by a6700_og_menu_ram.so:
 *            int a6700_get_look_pack(void);    // 0=Stock, 1=FX2 FL2/FL3, 2=Fujifilm 8-Sim, -1=err, -2=not_ready
 *            int a6700_apply_look_pack(int m); // safely transitions CP data tables (gamma+chroma+matrix)
 *        - Auto-detects & heals post-warm-sleep partial CP resets (where WBI retained pmap/slots
 *          while volatile cpapp-b.bin gamma curves/descriptors reset to stock) AND seamlessly
 *          auto-upgrades any prior 4-Sim WBI pmap to the full 8-Sim Fujifilm pack.
 *   3. Safe switch ordering on EVERY transition (Stock <-> FX2 <-> Fujifilm 8-Sim):
 *        - First restores desc[37..44,1,11,4,14], mode[0,1,13], & sparse 14-byte pmaps to Stock,
 *          then zeroes clean aux descriptors desc[2,12,9,19,3,13] so CP NEVER sees a NULL or half-written table.
 *        - Writes target payload caves, clean aux descriptors (incl. stock SE on 3/13), and slots 22..28 (scrubbing 29).
 *        - Flips mode-table redirects (moving SE to stock 3/13 first), direct descriptors (incl. native PT 1/11 & BW 4/14),
 *          & sparse pmaps LAST, then readback-verifies. ZERO Picture Profile slots (20..36) used!
 *   4. Cold boot (10-second battery pull) wipes all RAM -> 100% untouched factory stock.
 */
#include "a6700_fl23_spec.h"
#include "a6700_looks_compact_spec.h"
#include "a6700_desq_spec.h"

/* ---- Exact 7-syscall surface (ZERO mprotect, ZERO pwrite64, ZERO flash) -- */
#define NR_unlinkat 35
#define NR_openat   56
#define NR_close    57
#define NR_read     63
#define NR_write    64
#define NR_munmap   215
#define NR_mmap     222

#define AT_FDCWD      (-100)
#define O_RDONLY      0
#define O_WRONLY      1
#define O_RDWR_SYNC   0x101002
#define O_CREAT       0x40
#define O_TRUNC       0x200

#define PROT_READ     1
#define PROT_WRITE    2
#define MAP_SHARED    1

#define CP_PAGE       4096U
#define CP_CHUNK      2048U
#define RAM_LO        0x400000000ULL
#define RAM_HI        0x500000000ULL
#define RESULT_PATH   "/tmp/jiritsu/rampatch.result"
#define STAGE_RAM_SO  "/tmp_wbshd/a6700_looks_pack.so"
#define RTLD_NOW_GLOB 0x102 /* RTLD_NOW (2) | RTLD_GLOBAL (0x100) so og_menu resolves via dlsym(NULL, ...) */

#define LIBJIT_PLT_DLSYM   0x60E0ULL
#define LIBJIT_PLT_DLOPEN  0x63F0ULL
#define LIBJIT_PLT_DLCLOSE 0x64B0ULL

/* Legacy 4-Sim WBI pmap patterns (for seamless upgrade without requiring a battery pull) */
static const u8 LEGACY_FUJI4_U01_PMAP14[FUJI_PMAP_SPARSE_COUNT] = {
    0x00,0x02,0x06, 0x01,0x03,0x07, 0x16,0x17,0x18,0x19, 0x16,0x17,0x18,0x19
};
static const u8 LEGACY_FUJI4_U0D_PMAP14[FUJI_PMAP_SPARSE_COUNT] = {
    0x00,0x02,0x06, 0x01,0x03,0x07, 0x16,0x18,0x1a,0x1c, 0x17,0x19,0x1b,0x1d
};

static inline i64 sc6(i64 n, i64 a, i64 b, i64 c, i64 d, i64 e, i64 f) {
    register i64 x8 __asm__("x8") = n;
    register i64 x0 __asm__("x0") = a;
    register i64 x1 __asm__("x1") = b;
    register i64 x2 __asm__("x2") = c;
    register i64 x3 __asm__("x3") = d;
    register i64 x4 __asm__("x4") = e;
    register i64 x5 __asm__("x5") = f;
    __asm__ volatile("svc #0"
                     : "+r"(x0)
                     : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5)
                     : "memory", "cc");
    return x0;
}

__attribute__((noinline)) static i64 sys_open(const char *p, i64 fl, i64 mode) { return sc6(NR_openat, AT_FDCWD, (i64)p, fl, mode, 0, 0); }
__attribute__((noinline)) static i64 sys_read(i64 fd, void *b, u64 n)          { return sc6(NR_read, fd, (i64)b, (i64)n, 0, 0, 0); }
__attribute__((noinline)) static i64 sys_write(i64 fd, const void *b, u64 n)   { return sc6(NR_write, fd, (i64)b, (i64)n, 0, 0, 0); }
__attribute__((noinline)) static i64 sys_close(i64 fd)                         { return sc6(NR_close, fd, 0, 0, 0, 0, 0); }
__attribute__((noinline)) static i64 sys_unlink(const char *p)                 { return sc6(NR_unlinkat, AT_FDCWD, (i64)p, 0, 0, 0, 0); }
__attribute__((noinline)) static i64 sys_munmap(void *p, u64 len)              { return sc6(NR_munmap, (i64)p, (i64)len, 0, 0, 0, 0); }
__attribute__((noinline)) static i64 sys_mmap_rw(i64 fd, u64 len, u64 off) {
    i64 r = sc6(NR_mmap, 0, (i64)len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (i64)off);
    return (r < 0 && r > -4096) ? -1 : r;
}

static void mem_barrier_sy(void) { __asm__ volatile("dsb sy" ::: "memory"); }
static inline u64 read_cur_pc(void) { u64 pc; __asm__ volatile("adr %0, ." : "=r"(pc)); return pc; }

/* ---- Minimal helpers & output log ---------------------------------------- */
static u64 slen(const char *s) { u64 n = 0; while (s[n]) n++; return n; }
static int mem_eq(const u8 *a, const u8 *b, u64 n) {
    for (u64 i = 0; i < n; i++) if (a[i] != b[i]) return 0;
    return 1;
}
static int mem_is_zero(const u8 *a, u64 n) {
    for (u64 i = 0; i < n; i++) if (a[i] != 0U) return 0;
    return 1;
}
static int ends_with(const char *s, u64 n, const char *suf) {
    u64 m = slen(suf);
    if (n < m) return 0;
    return mem_eq((const u8 *)s + (n - m), (const u8 *)suf, m);
}
static int has_substr(const char *s, const char *needle) {
    u64 n = slen(s), m = slen(needle);
    if (m == 0 || n < m) return 0;
    for (u64 i = 0; i + m <= n; i++) {
        if (mem_eq((const u8 *)(s + i), (const u8 *)needle, m)) return 1;
    }
    return 0;
}

#define OUTCAP 4096U
static char g_out[OUTCAP];
static u32  g_olen;
static void out_c(u8 c) { if (g_olen < OUTCAP - 1u) g_out[g_olen++] = (char)c; }
__attribute__((noinline)) static void out_s(const char *s) { if (s) while (*s) out_c((u8)*s++); }
__attribute__((noinline)) static void out_u64(u64 v) {
    char b[24]; int i = 23; b[i--] = 0;
    if (!v) b[i--] = '0';
    while (v) { b[i--] = (char)('0' + (int)(v % 10u)); v /= 10u; }
    out_s(&b[i + 1]);
}
static void flush_result(void) {
    i64 fd = sys_open(RESULT_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    u32 off = 0;
    while (off < g_olen) {
        i64 w = sys_write(fd, g_out + off, (u64)(g_olen - off));
        if (w <= 0) break;
        off += (u32)w;
    }
    sys_close(fd);
}

/* ---- FIPS 180-4 SHA-256 -------------------------------------------------- */
struct sha256_ctx { u32 h[8]; u8 blk[64]; u64 len; u32 fill; };
static const u32 SHA_K[64] = {
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
    0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
    0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
    0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
    0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
    0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
};
static inline u32 ror32(u32 x, int n) { return (x >> n) | (x << (32 - n)); }
__attribute__((noinline)) static void sha_blk(struct sha256_ctx *s, const u8 *p) {
    u32 w[64], a, b, c, d, e, f, g, h;
    for (int i = 0; i < 16; i++)
        w[i] = ((u32)p[4*i]<<24) | ((u32)p[4*i+1]<<16) | ((u32)p[4*i+2]<<8) | ((u32)p[4*i+3]);
    for (int i = 16; i < 64; i++)
        w[i] = w[i-16] + (ror32(w[i-15],7)^ror32(w[i-15],18)^(w[i-15]>>3))
             + w[i-7]  + (ror32(w[i-2],17)^ror32(w[i-2],19)^(w[i-2]>>10));
    a=s->h[0]; b=s->h[1]; c=s->h[2]; d=s->h[3]; e=s->h[4]; f=s->h[5]; g=s->h[6]; h=s->h[7];
    for (int i = 0; i < 64; i++) {
        u32 t1 = h + (ror32(e,6)^ror32(e,11)^ror32(e,25)) + ((e&f)^(~e&g)) + SHA_K[i] + w[i];
        u32 t2 = (ror32(a,2)^ror32(a,13)^ror32(a,22)) + ((a&b)^(a&c)^(b&c));
        h=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
    }
    s->h[0]+=a; s->h[1]+=b; s->h[2]+=c; s->h[3]+=d;
    s->h[4]+=e; s->h[5]+=f; s->h[6]+=g; s->h[7]+=h;
}
static void sha_init(struct sha256_ctx *s) {
    static const u32 iv[8] = {
        0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
        0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u
    };
    for (int i = 0; i < 8; i++) s->h[i] = iv[i];
    s->len = 0; s->fill = 0;
}
static void sha_add(struct sha256_ctx *s, const u8 *p, u64 n) {
    s->len += n;
    while (n--) {
        s->blk[s->fill++] = *p++;
        if (s->fill == 64u) { sha_blk(s, s->blk); s->fill = 0; }
    }
}
static void sha_end(struct sha256_ctx *s, u8 dig[32]) {
    u64 bits = s->len * 8ULL;
    u8 pad = 0x80; sha_add(s, &pad, 1);
    pad = 0; while (s->fill != 56u) sha_add(s, &pad, 1);
    for (int i = 7; i >= 0; i--) { u8 b = (u8)(bits >> (8 * i)); sha_add(s, &b, 1); }
    for (int i = 0; i < 8; i++) {
        dig[4*i]   = (u8)(s->h[i] >> 24); dig[4*i+1] = (u8)(s->h[i] >> 16);
        dig[4*i+2] = (u8)(s->h[i] >> 8);  dig[4*i+3] = (u8)(s->h[i]);
    }
}
static void sha_buf(const u8 *p, u64 n, u8 dig[32]) {
    struct sha256_ctx ctx; sha_init(&ctx); sha_add(&ctx, p, n); sha_end(&ctx, dig);
}

/* ---- /proc/self/maps parser ---------------------------------------------- */
#define MAPS_CAP (256u * 1024u)
static char g_maps[MAPS_CAP];
static u64  g_maps_len;
static u8   g_iobuf[4096];
static u8   g_zeros[CP_CHUNK];

static u64 read_text_file(const char *path, char *dst, u64 cap) {
    i64 fd = sys_open(path, O_RDONLY, 0);
    if (fd < 0) { dst[0] = 0; return 0; }
    u64 got = 0;
    while (got + 1u < cap) {
        i64 r = sys_read(fd, dst + got, (cap - 1u) - got);
        if (r <= 0) break;
        got += (u64)r;
    }
    sys_close(fd);
    dst[got] = 0;
    return got;
}
static u64 parse_hex(const char **p) {
    u64 v = 0; const char *s = *p;
    for (;;) {
        char c = *s;
        if (c >= '0' && c <= '9')      v = (v << 4) | (u64)(c - '0');
        else if (c >= 'a' && c <= 'f') v = (v << 4) | (u64)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v = (v << 4) | (u64)(c - 'A' + 10);
        else break;
        s++;
    }
    *p = s; return v;
}
static u64 find_mapped_slice(const char *suffix, u64 file_off, u64 len, u8 req_perms,
                             char *path_out, u64 path_cap) {
    const char *p = g_maps, *end = g_maps + g_maps_len;
    u64 found = 0;
    while (p < end) {
        const char *line = p;
        while (p < end && *p != '\n') p++;
        u64 n = (u64)(p - line);
        if (p < end) p++;
        if (!ends_with(line, n, suffix)) continue;
        const char *q = line;
        u64 lo = parse_hex(&q); if (q >= line + n || *q != '-') continue; q++;
        u64 hi = parse_hex(&q); if (q >= line + n || *q != ' ') continue; q++;
        u8 perms = 0;
        if (q + 4 <= line + n) {
            if (q[0] == 'r') perms |= 1u;
            if (q[1] == 'w') perms |= 2u;
            if (q[2] == 'x') perms |= 4u;
            q += 4;
        }
        while (q < line + n && *q == ' ') q++;
        u64 foff = parse_hex(&q);
        if (path_out && !path_out[0]) {
            const char *s = line + n;
            while (s > line && s[-1] != ' ') s--;
            u64 k = 0;
            for (; s < line + n && k + 1u < path_cap; s++) path_out[k++] = *s;
            path_out[k] = 0;
        }
        if (!found && ((perms & req_perms) == req_perms) &&
            file_off >= foff && (file_off + len) <= foff + (hi - lo)) {
            found = lo + (file_off - foff);
        }
    }
    return found;
}
static int find_addr_path(u64 addr, char *path_out, u64 path_cap) {
    const char *p = g_maps, *end = g_maps + g_maps_len;
    while (p < end) {
        const char *line = p;
        while (p < end && *p != '\n') p++;
        u64 n = (u64)(p - line);
        if (p < end) p++;
        const char *q = line;
        u64 lo = parse_hex(&q); if (q >= line + n || *q != '-') continue; q++;
        u64 hi = parse_hex(&q); if (q >= line + n || *q != ' ') continue; q++;
        if (addr < lo || addr >= hi) continue;
        const char *s = q;
        while (s < line + n && *s != '/') s++;
        u64 k = 0;
        if (s < line + n && *s == '/') {
            for (; s < line + n && k + 1u < path_cap; s++) path_out[k++] = *s;
        }
        path_out[k] = 0;
        return 1;
    }
    return 0;
}
static int hash_disk_file(const char *path, u64 *out_sz, u8 dig[32]) {
    i64 fd = sys_open(path, O_RDONLY, 0);
    if (fd < 0) { *out_sz = 0; return 0; }
    struct sha256_ctx ctx; sha_init(&ctx);
    u64 total = 0;
    for (;;) {
        i64 r = sys_read(fd, g_iobuf, sizeof(g_iobuf));
        if (r < 0) { sys_close(fd); *out_sz = total; return 0; }
        if (r == 0) break;
        sha_add(&ctx, g_iobuf, (u64)r);
        total += (u64)r;
    }
    sys_close(fd);
    sha_end(&ctx, dig);
    *out_sz = total;
    return 1;
}

/* ---- Runtime bindings & CP DMA engine ------------------------------------ */
typedef u64   (*fn_dmm_alloc_t)(u32 size, u32 *handle);
typedef u64   (*fn_dmm_free_t)(u32 handle);
typedef u32   (*fn_sen_dma_t)(u32 dir, u64 src, u64 dst, u32 size);
typedef void *(*fn_dlopen_t)(const char *path, int flags);
typedef void *(*fn_dlsym_t)(void *handle, const char *sym);
typedef int   (*fn_dlclose_t)(void *handle);
typedef int   (*fn_get_pack_t)(void);
typedef void  (*fn_mbx_ctor_t)(u32 mbx[4], u32 kind);
typedef void  (*fn_mbx_dtor_t)(u32 mbx[4]);
typedef int   (*fn_vdf_send_t)(const void *cmd, u32 len, u32 reply_mbx, u32 route, u32 flag);
typedef int   (*fn_vdf_recv_t)(void *resp, u32 len, u32 reply_mbx);

static fn_dmm_alloc_t g_dmm_alloc;
static fn_dmm_free_t  g_dmm_free;
static fn_sen_dma_t   g_sen_dma;
static fn_mbx_ctor_t  g_mbx_ctor;
static fn_mbx_dtor_t  g_mbx_dtor;
static fn_vdf_send_t  g_vdf_send;
static fn_vdf_recv_t  g_vdf_recv;
static volatile int   g_ready;
static volatile int   g_desq_ready;
static volatile int   g_cp_lock;

static u8 *g_cp_buf;
static u64 g_cp_phys;

static void cp_lock(void)   { while (__atomic_exchange_n(&g_cp_lock, 1, __ATOMIC_ACQUIRE) != 0) {} }
static void cp_unlock(void) { __atomic_store_n(&g_cp_lock, 0, __ATOMIC_RELEASE); }

__attribute__((noinline))
static u8 *cp_dma_read_span(u32 cp_va, u32 len, u32 *out_aligned_va, u32 *out_dma_len) {
    if (cp_va < OG_CP_LO || (cp_va + len) > OG_CP_HI) return 0;
    u32 al_start = cp_va & ~0x3FU;
    u32 al_end   = (cp_va + len + 0x3FU) & ~0x3FU;
    u32 dma_len  = al_end - al_start;
    if (dma_len == 0U || dma_len > CP_PAGE) return 0;
    for (u32 i = 0; i < dma_len; i++) g_cp_buf[i] = 0xEEU;
    mem_barrier_sy();
    if (g_sen_dma(0U, (u64)al_start, g_cp_phys, dma_len) != 0U) return 0;
    mem_barrier_sy();
    if (out_aligned_va) *out_aligned_va = al_start;
    if (out_dma_len)    *out_dma_len = dma_len;
    return g_cp_buf + (cp_va - al_start);
}

__attribute__((noinline))
static int cp_dma_write_contig(u32 cp_va, const u8 *src, u32 len) {
    u32 al_start = 0, dma_len = 0;
    u8 *p = cp_dma_read_span(cp_va, len, &al_start, &dma_len);
    if (!p) return 0;
    for (u32 i = 0; i < len; i++) p[i] = src[i];
    mem_barrier_sy();
    if (g_sen_dma(1U, g_cp_phys, (u64)al_start, dma_len) != 0U) return 0;
    u8 *rb = cp_dma_read_span(cp_va, len, 0, 0);
    return (rb != 0) && mem_eq(rb, src, len);
}

static int pmap14_eq(const u8 *span49, const u8 exp[FUJI_PMAP_SPARSE_COUNT]) {
    for (u32 i = 0; i < FUJI_PMAP_SPARSE_COUNT; i++) {
        if (span49[FUJI_PMAP_OFFS[i]] != exp[i]) return 0;
    }
    return 1;
}

__attribute__((noinline))
static int cp_dma_write_pmap14(u32 base_va, const u8 src[FUJI_PMAP_SPARSE_COUNT]) {
    u32 al_start = 0, dma_len = 0;
    u8 *p = cp_dma_read_span(base_va, FUJI_PMAP_SPAN_LEN, &al_start, &dma_len);
    if (!p) return 0;
    for (u32 i = 0; i < FUJI_PMAP_SPARSE_COUNT; i++) p[FUJI_PMAP_OFFS[i]] = src[i];
    mem_barrier_sy();
    if (g_sen_dma(1U, g_cp_phys, (u64)al_start, dma_len) != 0U) return 0;
    u8 *rb = cp_dma_read_span(base_va, FUJI_PMAP_SPAN_LEN, 0, 0);
    return (rb != 0) && pmap14_eq(rb, src);
}

static int cp_dma_eq_pmap14(u32 base_va, const u8 exp[FUJI_PMAP_SPARSE_COUNT]) {
    u8 *p = cp_dma_read_span(base_va, FUJI_PMAP_SPAN_LEN, 0, 0);
    return (p != 0) && pmap14_eq(p, exp);
}

static int cp_dma_write_chunked(u32 cp_va, const u8 *src, u32 total_len) {
    u32 off = 0;
    while (off < total_len) {
        u32 n = total_len - off;
        if (n > CP_CHUNK) n = CP_CHUNK;
        if (!cp_dma_write_contig(cp_va + off, src ? (src + off) : g_zeros, n)) return 0;
        off += n;
    }
    return 1;
}

static int cp_dma_check_chunked(u32 cp_va, const u8 *exp, u32 total_len) {
    u32 off = 0;
    while (off < total_len) {
        u32 n = total_len - off;
        if (n > CP_CHUNK) n = CP_CHUNK;
        u8 *p = cp_dma_read_span(cp_va + off, n, 0, 0);
        if (!p) return 0;
        if (exp ? !mem_eq(p, exp + off, n) : !mem_is_zero(p, n)) return 0;
        off += n;
    }
    return 1;
}

struct cp_session {
    u32 handle;
    i64 fd;
    i64 map_raw;
    u64 map_len;
};

static int cp_session_open(struct cp_session *s) {
    s->handle = 0; s->fd = -1; s->map_raw = -1; s->map_len = 0;
    g_cp_phys = g_dmm_alloc(CP_PAGE, &s->handle);
    if (!g_cp_phys || (g_cp_phys & 0x3FULL) || g_cp_phys < RAM_LO || (g_cp_phys + CP_PAGE) > RAM_HI) {
        if (s->handle) g_dmm_free(s->handle);
        s->handle = 0;
        return 0;
    }
    s->fd = sys_open("/dev/mem", O_RDWR_SYNC, 0);
    if (s->fd < 0) { g_dmm_free(s->handle); s->handle = 0; return 0; }
    u64 lead = g_cp_phys & 0xFFFULL;
    s->map_len = (lead + CP_PAGE + 0xFFFULL) & ~0xFFFULL;
    s->map_raw = sys_mmap_rw(s->fd, s->map_len, g_cp_phys - lead);
    if (s->map_raw == -1) {
        sys_close(s->fd); g_dmm_free(s->handle);
        s->fd = -1; s->handle = 0;
        return 0;
    }
    g_cp_buf = (u8 *)s->map_raw + lead;
    return 1;
}

static void cp_session_close(struct cp_session *s) {
    if (s->map_raw != -1) sys_munmap((void *)s->map_raw, s->map_len);
    if (s->fd >= 0) sys_close(s->fd);
    if (s->handle) g_dmm_free(s->handle);
    g_cp_buf = 0;
}

static int verify_cp_code_guards(void) {
    for (u32 i = 0; i < 3U; i++) {
        u8 *p = cp_dma_read_span(OG_ID_PAGES[i].cp_va, CP_PAGE, 0, 0);
        u8 dig[32];
        if (!p || (sha_buf(p, CP_PAGE, dig), !mem_eq(dig, OG_ID_PAGES[i].sha256, 32U))) return 0;
    }
    return 1;
}

/* ---- Compact Runtime Decoders (.bss buffers -> 0 bytes in .so!) ---------- */
static u8  g_gamma_pack_buf[FUJI_GAMMA_CAVE_LEN] __attribute__((aligned(4)));
static u8  g_u01_pack_buf[FUJI_U01_SLOTS_LEN];
static i16 g_stock_u0d[5][288];
static i16 g_u0d_slot_buf[288];

static void decode_gamma_curve_u32(const struct gamma_delta16 *src, u32 out[144]) {
    u32 acc = (u32)src->c0;
    out[0] = acc;
    for (u32 k = 1U; k <= 120U; k++) {
        acc += (u32)src->d[k - 1U];
        out[k] = acc;
    }
    for (u32 k = 121U; k <= 128U; k++) out[k] = acc;
    out[129] = 0x02010000U;
    out[130] = 0x04050403U;
    out[131] = 0x03040403U;
    out[132] = 0U;
    out[133] = 0U;
    out[134] = ((u32)src->tag134 << 24) | 0x00010010U;
    out[135] = (u32)src->val135;
    out[136] = acc;
    for (u32 k = 137U; k <= 142U; k++) out[k] = 0U;
    out[143] = 2U;
}

static void decode_gamma_pack(const struct gamma_delta16 src[24]) {
    for (u32 idx = 0; idx < 24U; idx++) {
        decode_gamma_curve_u32(&src[idx], (u32 *)(g_gamma_pack_buf + idx * 576U));
    }
}

static void expand_u01_pack(const u8 src[7][48]) {
    for (u32 s = 0; s < 7U; s++) {
        u8 *dst = g_u01_pack_buf + s * 64U;
        for (u32 i = 0; i < 48U; i++) dst[i] = src[s][i];
        for (u32 i = 48U; i < 64U; i++) dst[i] = 0U;
    }
}

static int load_stock_u0d_5(void) {
    for (u32 k = 0; k < 5U; k++) {
        u32 va = STOCK_U0D_BASE_VA + (u32)STOCK_U0D_SLOT_IDX[k] * FUJI_U0D_SLOT_STRIDE;
        u8 *p = cp_dma_read_span(va, FUJI_U0D_ACTIVE_LEN, 0, 0);
        if (!p) return 0;
        u8 *dst = (u8 *)g_stock_u0d[k];
        for (u32 i = 0; i < FUJI_U0D_ACTIVE_LEN; i++) dst[i] = p[i];
    }
    u8 dig[32];
    sha_buf((const u8 *)g_stock_u0d, sizeof(g_stock_u0d), dig);
    return mem_eq(dig, STOCK_U0D_5SLOTS_SHA256, 32U);
}

static i32 round_div_q14(i32 v) {
    return (v >= 0) ? ((v + 8192) >> 14) : -(((-v) + 8192) >> 14);
}

static void build_u0d_slot_q14(const struct u0d_q14_spec *sp, i16 out[288]) {
    const i16 *a0 = g_stock_u0d[sp->s0];
    const i16 *a1 = g_stock_u0d[sp->s1];
    const i32 w0 = (i32)sp->w0;
    const i32 w1 = 16384 - w0;
    for (u32 sec = 0; sec < 48U; sec++) {
        u32 base = sec * 6U;
        i32 c[6];
        for (u32 j = 0; j < 6U; j++) {
            c[j] = round_div_q14(w0 * (i32)a0[base + j] + w1 * (i32)a1[base + j]);
        }
        i32 m00 = 1024 + c[0] + c[1], m01 = -c[0], m02 = -c[1];
        i32 m10 = -c[2], m11 = 1024 + c[2] + c[3], m12 = -c[3];
        i32 m20 = -c[4], m21 = -c[5], m22 = 1024 + c[4] + c[5];

        i32 p01 = (i32)sp->t[0][0] * m01 + (i32)sp->t[0][1] * m11 + (i32)sp->t[0][2] * m21;
        i32 p02 = (i32)sp->t[0][0] * m02 + (i32)sp->t[0][1] * m12 + (i32)sp->t[0][2] * m22;
        i32 p10 = (i32)sp->t[1][0] * m00 + (i32)sp->t[1][1] * m10 + (i32)sp->t[1][2] * m20;
        i32 p12 = (i32)sp->t[1][0] * m02 + (i32)sp->t[1][1] * m12 + (i32)sp->t[1][2] * m22;
        i32 p20 = (i32)sp->t[2][0] * m00 + (i32)sp->t[2][1] * m10 + (i32)sp->t[2][2] * m20;
        i32 p21 = (i32)sp->t[2][0] * m01 + (i32)sp->t[2][1] * m11 + (i32)sp->t[2][2] * m21;

        i32 raw6[6] = {
            round_div_q14(-p01), round_div_q14(-p02),
            round_div_q14(-p10), round_div_q14(-p12),
            round_div_q14(-p20), round_div_q14(-p21),
        };
        for (u32 col = 0; col < 6U; col++) {
            i32 v = raw6[col];
            if (v < (i32)U0D_COL_LO[col]) v = (i32)U0D_COL_LO[col];
            if (v > (i32)U0D_COL_HI[col]) v = (i32)U0D_COL_HI[col];
            out[base + col] = (i16)v;
        }
    }
}

/* ---- Core Look Pack Prober & Live Switcher (0=Stock, 1=FX2, 2=Fuji, 3=Leica) */
static int apply_look_pack_impl(int mode);

static int set_stock_pointers_and_pmaps(void) {
    /* 1. Restore direct descriptors desc[37..44,1,11,4,14] to Stock FIRST (SE still safe on stock 3/13) */
    for (u32 i = 0; i < FUJI_DESC_COUNT; i++) {
        if (!cp_dma_write_contig(FUJI_DESCS[i].cp_va, FUJI_DESCS[i].stock, 28U)) return 0;
    }
    /* 2. Restore mode[0,1,13] @ 0x00DE08CC to Stock so CP stops referencing aux descs */
    for (u32 i = 0; i < FUJI_MODE_COUNT; i++) {
        if (!cp_dma_write_contig(FUJI_MODES[i].cp_va, FUJI_MODES[i].stock, 8U)) return 0;
    }
    /* 3. Restore sparse 14-byte Chroma & Matrix pmaps to Stock */
    if (!cp_dma_write_pmap14(FUJI_U01_PMAP_BASE_VA, FUJI_PMAP14_STOCK)) return 0;
    if (!cp_dma_write_pmap14(FUJI_U0D_PMAP_BASE_VA, FUJI_PMAP14_STOCK)) return 0;
    /* 4. Zero all 6 clean aux descriptors desc[2,12,9,19,3,13] now that NO mode references them */
    for (u32 i = 0; i < FUJI_AUX_DESC_COUNT; i++) {
        if (!cp_dma_write_contig(FUJI_AUX_DESCS[i].cp_va, g_zeros, 28U)) return 0;
    }
    return 1;
}

static int get_look_pack_impl(void) {
    if (!__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE)) return -2;
    int res = -1;
    int need_heal = -1;
    cp_lock();
    struct cp_session s;
    if (cp_session_open(&s)) {
        int pm_mode = -1;
        u8 *pm = cp_dma_read_span(FUJI_U01_PMAP_BASE_VA, FUJI_PMAP_SPAN_LEN, 0, 0);
        if (pm) {
            if (pmap14_eq(pm, FUJI_PMAP14_NEW))               pm_mode = 2; /* 8-Sim (Fuji 2 or Leica 3) */
            else if (pmap14_eq(pm, LEGACY_FUJI4_U01_PMAP14))  pm_mode = 4; /* legacy 4-Sim -> upgrade to Fuji 8-Sim */
            else if (pmap14_eq(pm, FUJI_PMAP14_FL23))         pm_mode = 1;
            else if (pmap14_eq(pm, FUJI_PMAP14_STOCK))        pm_mode = 0;
        }
        /* Separate DMA read (single bounce buffer!): verify desc[39] & mode[0] match volatile CP state */
        if (pm_mode == 0) {
            u8 *d39 = cp_dma_read_span(FUJI_DESCS[2].cp_va, 28U, 0, 0);
            if (d39 && mem_eq(d39, FUJI_DESCS[2].stock, 28U)) res = 0;
            else need_heal = 0;
        } else if (pm_mode == 1) {
            u8 *d39 = cp_dma_read_span(FL23_DESCS[0].cp_va, 28U, 0, 0);
            if (d39 && mem_eq(d39, FL23_DESCS[0].target, 28U)) res = 1;
            else need_heal = 1;
        } else if (pm_mode == 2) {
            /* Distinguish Pack 2 (Fuji) vs Pack 3 (Leica) via persistent WBI U01 slot 22! */
            int want_pack = 2;
            u8 *u22 = cp_dma_read_span(FUJI_U01_SLOTS_VA, 48U, 0, 0);
            if (u22 && mem_eq(u22, LEICA_U01_48[0], 48U)) want_pack = 3;

            u8 *d39 = cp_dma_read_span(FUJI_DESCS[2].cp_va, 28U, 0, 0);
            int d_ok = (d39 != 0) && mem_eq(d39, FUJI_DESCS[2].target, 28U);
            u8 *d4  = d_ok ? cp_dma_read_span(FUJI_DESCS[10].cp_va, 28U, 0, 0) : 0;
            int a_ok = (d4 != 0) && mem_eq(d4, FUJI_DESCS[10].target, 28U);
            u8 *m0  = a_ok ? cp_dma_read_span(FUJI_MODES[0].cp_va, 8U, 0, 0) : 0;
            int m_ok = (m0 != 0) && mem_eq(m0, FUJI_MODES[0].target, 8U);
            /* Also spot-check decoded Still Main curve 1 (c[0..15]) so gamma cave matches want_pack */
            int g_ok = 0;
            if (m_ok) {
                u32 exp_c1[144];
                decode_gamma_curve_u32((want_pack == 3) ? &LEICA_GAMMA_D16[1] : &FUJI_GAMMA_D16[1], exp_c1);
                u8 *gc1 = cp_dma_read_span(FUJI_GAMMA_CAVE_VA + 576U, 64U, 0, 0);
                g_ok = (gc1 != 0) && mem_eq(gc1, (const u8 *)exp_c1, 64U);
            }
            if (g_ok) res = want_pack;
            else need_heal = want_pack;
        } else if (pm_mode == 4) {
            need_heal = 2;
        }
        cp_session_close(&s);
    }
    cp_unlock();

    /* Auto-heal warm-sleep partial CP reset or legacy 4-Sim WBI pmap in <15ms */
    if (need_heal >= 0) {
        if (apply_look_pack_impl(need_heal)) return need_heal;
        if (need_heal != 0 && apply_look_pack_impl(0)) return 0;
    }
    return res;
}

static int apply_look_pack_impl(int mode) {
    if (!__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE)) return 0;
    if (mode < 0 || mode > 3) return 0;
    cp_lock();
    struct cp_session s;
    int ok = 0;
    if (!cp_session_open(&s)) { cp_unlock(); return 0; }
    if (!verify_cp_code_guards()) goto out;

    /* Verify live sparse pmaps are each one of our known states (checked separately: single DMA bounce buf!) */
    {
        u8 *m1 = cp_dma_read_span(FUJI_U01_PMAP_BASE_VA, FUJI_PMAP_SPAN_LEN, 0, 0);
        if (!m1) goto out;
        int m1_ok = pmap14_eq(m1, FUJI_PMAP14_STOCK) || pmap14_eq(m1, FUJI_PMAP14_FL23) ||
                    pmap14_eq(m1, FUJI_PMAP14_NEW)   || pmap14_eq(m1, LEGACY_FUJI4_U01_PMAP14);
        if (!m1_ok) goto out;

        u8 *m2 = cp_dma_read_span(FUJI_U0D_PMAP_BASE_VA, FUJI_PMAP_SPAN_LEN, 0, 0);
        if (!m2) goto out;
        int m2_ok = pmap14_eq(m2, FUJI_PMAP14_STOCK) || pmap14_eq(m2, FUJI_PMAP14_FL23) ||
                    pmap14_eq(m2, FUJI_PMAP14_NEW)   || pmap14_eq(m2, LEGACY_FUJI4_U0D_PMAP14);
        if (!m2_ok) goto out;
    }

    /* For 8-Sim packs (2=Fuji, 3=Leica): pre-read & SHA-256 verify factory-stock U0D BEFORE touching CP! */
    if ((mode == 2 || mode == 3) && !load_stock_u0d_5()) goto out;

    /* Step 1: Always park mode-table, descriptors, & sparse pmaps on Stock BEFORE rewriting slots 22..29! */
    if (!set_stock_pointers_and_pmaps()) goto out;

    if (mode == 0) {
        /* 0 = 100% Factory Stock: scrub all 8 slots (22..29) & both gamma caves */
        if (!cp_dma_write_chunked(FUJI_U01_SLOTS_VA, 0, FUJI_U01_SCRUB_LEN)) goto out;
        for (u32 sl = 0; sl < FUJI_U0D_SCRUB_SLOTS; sl++) {
            if (!cp_dma_write_chunked(FUJI_U0D_SLOTS_VA + sl * FUJI_U0D_SLOT_STRIDE, 0, FUJI_U0D_SLOT_STRIDE)) goto out;
        }
        if (!cp_dma_write_chunked(ALL_LOOKS_GAMMA_VA, 0, ALL_LOOKS_GAMMA_LEN)) goto out;

        /* Verify Stock readback */
        for (u32 i = 0; i < FUJI_MODE_COUNT; i++) {
            u8 *p = cp_dma_read_span(FUJI_MODES[i].cp_va, 8U, 0, 0);
            if (!p || !mem_eq(p, FUJI_MODES[i].stock, 8U)) goto out;
        }
        for (u32 i = 0; i < FUJI_DESC_COUNT; i++) {
            u8 *p = cp_dma_read_span(FUJI_DESCS[i].cp_va, 28U, 0, 0);
            if (!p || !mem_eq(p, FUJI_DESCS[i].stock, 28U)) goto out;
        }
        for (u32 i = 0; i < FUJI_AUX_DESC_COUNT; i++) {
            u8 *p = cp_dma_read_span(FUJI_AUX_DESCS[i].cp_va, 28U, 0, 0);
            if (!p || !mem_is_zero(p, 28U)) goto out;
        }
        if (!cp_dma_eq_pmap14(FUJI_U01_PMAP_BASE_VA, FUJI_PMAP14_STOCK) ||
            !cp_dma_eq_pmap14(FUJI_U0D_PMAP_BASE_VA, FUJI_PMAP14_STOCK)) goto out;
        if (!cp_dma_check_chunked(ALL_LOOKS_GAMMA_VA, 0, ALL_LOOKS_GAMMA_LEN)) goto out;
        ok = 1;
    } else if (mode == 1) {
        /* 1 = Sony FX2 FL2 (IN) & FL3 (SH) */
        if (!cp_dma_write_chunked(FL23_GAMMA_CAVE_VA, FL23_GAMMA_CURVES, FL23_GAMMA_CAVE_LEN)) goto out;
        if (!cp_dma_write_chunked(FUJI_GAMMA_CAVE_VA, 0, FUJI_GAMMA_CAVE_LEN)) goto out;
        if (!cp_dma_write_contig(FL23_U01_SLOTS_VA, FL23_U01_SLOTS_NEW, FL23_U01_SLOTS_LEN)) goto out;
        if (!cp_dma_write_contig(FL23_U01_SLOTS_VA + FL23_U01_SLOTS_LEN, g_zeros, FUJI_U01_SCRUB_LEN - FL23_U01_SLOTS_LEN)) goto out;
        if (!cp_dma_write_chunked(FL23_U0D_SLOTS_VA, FL23_U0D_SLOTS_NEW, FL23_U0D_SLOTS_LEN)) goto out;
        for (u32 sl = 4U; sl < FUJI_U0D_SCRUB_SLOTS; sl++) {
            if (!cp_dma_write_chunked(FUJI_U0D_SLOTS_VA + sl * FUJI_U0D_SLOT_STRIDE, 0, FUJI_U0D_SLOT_STRIDE)) goto out;
        }
        /* Flip pointers & sparse pmaps LAST */
        for (u32 i = 0; i < FL23_DESC_COUNT; i++) {
            if (!cp_dma_write_contig(FL23_DESCS[i].cp_va, FL23_DESCS[i].target, 28U)) {
                (void)set_stock_pointers_and_pmaps();
                goto out;
            }
        }
        if (!cp_dma_write_pmap14(FUJI_U01_PMAP_BASE_VA, FUJI_PMAP14_FL23) ||
            !cp_dma_write_pmap14(FUJI_U0D_PMAP_BASE_VA, FUJI_PMAP14_FL23)) {
            (void)set_stock_pointers_and_pmaps();
            goto out;
        }
        /* Verify FX2 readback (checked separately: single DMA bounce buf!) */
        if (!cp_dma_eq_pmap14(FUJI_U01_PMAP_BASE_VA, FUJI_PMAP14_FL23) ||
            !cp_dma_eq_pmap14(FUJI_U0D_PMAP_BASE_VA, FUJI_PMAP14_FL23)) {
            (void)set_stock_pointers_and_pmaps();
            goto out;
        }
        ok = 1;
    } else {
        /* 2 = Fujifilm 8-Sim | 3 = Leica 8-Sim (clean hook-free slots, 0 PP slots, NT & SE 100% stock!) */
        int is_leica = (mode == 3);
        decode_gamma_pack(is_leica ? LEICA_GAMMA_D16 : FUJI_GAMMA_D16);
        expand_u01_pack(is_leica ? LEICA_U01_48 : FUJI_U01_48);
        const struct u0d_q14_spec *u0d_specs = is_leica ? LEICA_U0D_Q14 : FUJI_U0D_Q14;

        if (!cp_dma_write_chunked(FL23_GAMMA_CAVE_VA, 0, FL23_GAMMA_CAVE_LEN)) goto out;
        if (!cp_dma_write_chunked(FUJI_GAMMA_CAVE_VA, g_gamma_pack_buf, FUJI_GAMMA_CAVE_LEN)) goto out;
        /* Write 6 clean aux descriptors WHILE 0x00DE08CC still points to Stock! */
        for (u32 i = 0; i < FUJI_AUX_DESC_COUNT; i++) {
            if (!cp_dma_write_contig(FUJI_AUX_DESCS[i].cp_va, FUJI_AUX_DESCS[i].target, 28U)) goto out;
        }
        /* Write Chroma slots 22..28 + zero scrub slot 29 */
        if (!cp_dma_write_contig(FUJI_U01_SLOTS_VA, g_u01_pack_buf, FUJI_U01_SLOTS_LEN)) goto out;
        if (!cp_dma_write_contig(FUJI_U01_SLOTS_VA + FUJI_U01_SLOTS_LEN, g_zeros, FUJI_U01_SCRUB_LEN - FUJI_U01_SLOTS_LEN)) goto out;
        /* Compute Q14 Lmat Matrix slots 22..28 + zero scrub slot 29 */
        for (u32 sl = 0; sl < FUJI_U0D_SLOT_COUNT; sl++) {
            u32 sva = FUJI_U0D_SLOTS_VA + sl * FUJI_U0D_SLOT_STRIDE;
            build_u0d_slot_q14(&u0d_specs[sl], g_u0d_slot_buf);
            if (!cp_dma_write_contig(sva, (const u8 *)g_u0d_slot_buf, FUJI_U0D_ACTIVE_LEN) ||
                !cp_dma_write_contig(sva + FUJI_U0D_ACTIVE_LEN, g_zeros, FUJI_U0D_SLOT_STRIDE - FUJI_U0D_ACTIVE_LEN)) {
                goto out;
            }
        }
        for (u32 sl = FUJI_U0D_SLOT_COUNT; sl < FUJI_U0D_SCRUB_SLOTS; sl++) {
            if (!cp_dma_write_chunked(FUJI_U0D_SLOTS_VA + sl * FUJI_U0D_SLOT_STRIDE, 0, FUJI_U0D_SLOT_STRIDE)) goto out;
        }
        /* Flip mode-table redirects FIRST (parks SE safely on pre-populated Stock desc[3/13]),
         * then direct descriptors (incl. native PT 1/11 & BW 4/14), then sparse pmaps LAST */
        for (u32 i = 0; i < FUJI_MODE_COUNT; i++) {
            if (!cp_dma_write_contig(FUJI_MODES[i].cp_va, FUJI_MODES[i].target, 8U)) {
                (void)set_stock_pointers_and_pmaps();
                goto out;
            }
        }
        for (u32 i = 0; i < FUJI_DESC_COUNT; i++) {
            if (!cp_dma_write_contig(FUJI_DESCS[i].cp_va, FUJI_DESCS[i].target, 28U)) {
                (void)set_stock_pointers_and_pmaps();
                goto out;
            }
        }
        if (!cp_dma_write_pmap14(FUJI_U01_PMAP_BASE_VA, FUJI_PMAP14_NEW) ||
            !cp_dma_write_pmap14(FUJI_U0D_PMAP_BASE_VA, FUJI_PMAP14_NEW)) {
            (void)set_stock_pointers_and_pmaps();
            goto out;
        }
        /* Verify 8-Sim readback (checked separately: single DMA bounce buf!) */
        if (!cp_dma_eq_pmap14(FUJI_U01_PMAP_BASE_VA, FUJI_PMAP14_NEW) ||
            !cp_dma_eq_pmap14(FUJI_U0D_PMAP_BASE_VA, FUJI_PMAP14_NEW)) {
            (void)set_stock_pointers_and_pmaps();
            goto out;
        }
        for (u32 i = 0; i < FUJI_MODE_COUNT; i++) {
            u8 *pm = cp_dma_read_span(FUJI_MODES[i].cp_va, 8U, 0, 0);
            if (!pm || !mem_eq(pm, FUJI_MODES[i].target, 8U)) {
                (void)set_stock_pointers_and_pmaps();
                goto out;
            }
        }
        ok = 1;
    }

out:
    cp_session_close(&s);
    cp_unlock();
    return ok;
}

/* ---- Zero-Code-Patch Native VDF Anamorphic De-Squeeze (Option A: mode=1) -- */
static u16 desq_rd_u16(const u8 *p) { return (u16)p[0] | (u16)((u16)p[1] << 8); }
static u32 desq_rd_u32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static void desq_wr_u32(u8 *p, u32 v) {
    p[0] = (u8)(v & 0xFFU); p[1] = (u8)((v >> 8) & 0xFFU);
    p[2] = (u8)((v >> 16) & 0xFFU); p[3] = (u8)((v >> 24) & 0xFFU);
}
static void desq_cpy(u8 *d, const u8 *s, u32 n) { for (u32 i = 0; i < n; i++) d[i] = s[i]; }

/* Hard-refuse any CP write below CP DATA region (0x00E99000) -> 0 CP code patches! */
static int desq_dma_write_data(u32 cp_va, const u8 *src, u32 len) {
    if (cp_va < 0x00E99000U || (cp_va + len) > OG_CP_HI) return 0;
    return cp_dma_write_contig(cp_va, src, len);
}

static int desq_verify_cp_guards(void) {
    for (u32 i = 0; i < DESQ_CP_PAGE_COUNT; i++) {
        u8 *p = cp_dma_read_span(DESQ_CP_PAGES[i].cp_va, CP_PAGE, 0, 0);
        u8 dig[32];
        if (!p || (sha_buf(p, CP_PAGE, dig), !mem_eq(dig, DESQ_CP_PAGES[i].sha256, 32U))) return 0;
    }
    return 1;
}

static int desq_send_vdf_ipc(u8 mode, u8 panel, u8 evf, u8 hdmi) {
    if (!g_mbx_ctor || !g_mbx_dtor || !g_vdf_send || !g_vdf_recv) return 0;
    u8 cmd[DESQ_VDF_CMD_LEN] = {
        0x01U, 0x20U, 0x27U, 0x03U, 0x0CU, 0x00U, 0x01U, 0x00U,
        mode, panel, evf, hdmi
    };
    u8 resp[DESQ_VDF_RESP_LEN];
    for (u32 i = 0; i < DESQ_VDF_RESP_LEN; i++) resp[i] = 0xFFU;
    u32 mbx[4] = { 0U, 0U, 0U, 0U };
    g_mbx_ctor(mbx, 2U);
    if (mbx[0] == 0U) return 0;
    int s_rc = g_vdf_send(cmd, DESQ_VDF_CMD_LEN, mbx[0], DESQ_VDF_IPC_ROUTE, 0U);
    int r_rc = (s_rc == 0) ? g_vdf_recv(resp, DESQ_VDF_RESP_LEN, mbx[0]) : -1;
    g_mbx_dtor(mbx);
    if (s_rc != 0 || r_rc != 0) return 0;
    return (desq_rd_u16(resp + 2U) == DESQ_VDF_RESP_CMD) && (desq_rd_u32(resp + 8U) == 0U);
}

static int get_desq_on_impl(void) {
    if (!__atomic_load_n(&g_desq_ready, __ATOMIC_ACQUIRE)) return -2;
    cp_lock();
    struct cp_session s;
    int res = -1;
    if (cp_session_open(&s)) {
        u8 *ds = cp_dma_read_span(DESQ_DEV_LCD_BASE + DESQ_DEV_STATE_OFF, 2U, 0, 0);
        if (ds) res = (ds[0] != 0U && ds[1] == 1U) ? 1 : 0;
        cp_session_close(&s);
    }
    cp_unlock();
    return res;
}

static int apply_desq_impl(int enable) {
    if (!__atomic_load_n(&g_desq_ready, __ATOMIC_ACQUIRE)) return 0;
    static const u32 kDevBases[3] = { DESQ_DEV_LCD_BASE, DESQ_DEV_EVF_BASE, DESQ_DEV_HDMI_BASE };
    static const u32 kDevVtbls[3] = { DESQ_DEV_LCD_VTBL, DESQ_DEV_EVF_VTBL, DESQ_DEV_HDMI_VTBL };
    static const u32 kRectVas[4]  = { DESQ_AF_LCD_VA, DESQ_TRK_LCD_VA, DESQ_AF_EVF_VA, DESQ_TRK_EVF_VA };

    cp_lock();
    struct cp_session s;
    int ok = 0;
    if (!cp_session_open(&s)) { cp_unlock(); return 0; }
    if (!desq_verify_cp_guards()) goto out;

    /* PASS 1: Dry preimage check (fit word, VDF vtables, 5 guards, 4 AF/TRK rects) */
    u8 *pf = cp_dma_read_span(DESQ_FIT_169_VA, 4U, 0, 0);
    if (!pf) goto out;
    u32 fit_v = desq_rd_u32(pf);
    if (fit_v != DESQ_FIT_STOCK_VAL && fit_v != DESQ_FIT_OG_VAL) goto out;
    int og_active = (fit_v == DESQ_FIT_OG_VAL);

    u8 orig_master[4], orig_dev[3][2], orig_disp[16], orig_rects[4][8];
    u8 t_rects[4] = { 0, 0, 0, 0 };
    u8 t_disp = 0, t_vdf = 0;

    u8 *pv = cp_dma_read_span(DESQ_VDF_INPUT_BASE, 4U, 0, 0);
    if (!pv || desq_rd_u32(pv) != DESQ_VDF_INPUT_VTBL) goto out;
    u8 *pm = cp_dma_read_span(DESQ_VDF_MASTER_VA, 4U, 0, 0);
    if (!pm) goto out;
    desq_cpy(orig_master, pm, 4U);

    for (u32 d = 0; d < 3U; d++) {
        u8 *dv = cp_dma_read_span(kDevBases[d], 4U, 0, 0);
        if (!dv || desq_rd_u32(dv) != kDevVtbls[d]) goto out;
        u8 *ds = cp_dma_read_span(kDevBases[d] + DESQ_DEV_STATE_OFF, 2U, 0, 0);
        if (!ds) goto out;
        orig_dev[d][0] = ds[0]; orig_dev[d][1] = ds[1];
    }
    u8 *ps = cp_dma_read_span(DESQ_DISP_SHADOW_VA, 16U, 0, 0);
    if (!ps) goto out;
    desq_cpy(orig_disp, ps, 16U);

    {
        u8 *g0 = cp_dma_read_span(DESQ_GUARD_AF_PRE_VA,  8U, 0, 0);
        if (!g0 || !mem_eq(g0, DESQ_GUARD_PRE, 8U)) goto out;
        u8 *g1 = cp_dma_read_span(DESQ_GUARD_AF_MID_VA, 24U, 0, 0);
        if (!g1 || !mem_eq(g1, DESQ_GUARD_MID, 24U)) goto out;
        u8 *g2 = cp_dma_read_span(DESQ_GUARD_TRK_PRE_VA, 8U, 0, 0);
        if (!g2 || !mem_eq(g2, DESQ_GUARD_PRE, 8U)) goto out;
        u8 *g3 = cp_dma_read_span(DESQ_GUARD_TRK_MID_VA, 24U, 0, 0);
        if (!g3 || !mem_eq(g3, DESQ_GUARD_MID, 24U)) goto out;
        u8 *g4 = cp_dma_read_span(DESQ_GUARD_TAIL_VA,   16U, 0, 0);
        if (!g4 || !mem_eq(g4, DESQ_GUARD_TAIL, 16U)) goto out;
    }
    for (u32 i = 0; i < 4U; i++) {
        u8 *pr = cp_dma_read_span(kRectVas[i], 8U, 0, 0);
        if (!pr) goto out;
        desq_cpy(orig_rects[i], pr, 8U);
        int valid = (i < 2U)
            ? (mem_eq(pr, DESQ_RECT_LCD_STOCK, 8U) || mem_eq(pr, DESQ_RECT_LCD_OG, 8U) || mem_eq(pr, DESQ_RECT_LCD_M1, 8U))
            : (mem_eq(pr, DESQ_RECT_EVF_STOCK, 8U) || mem_eq(pr, DESQ_RECT_EVF_M1, 8U));
        if (!valid) goto out;
    }

    const u8 want_mode = enable ? 1U : 0U;
    const u8 want_en   = enable ? 1U : 0U;
    const u8 *want_lcd = enable ? DESQ_RECT_LCD_M1 : (og_active ? DESQ_RECT_LCD_OG : DESQ_RECT_LCD_STOCK);
    const u8 *want_evf = enable ? DESQ_RECT_EVF_M1 : DESQ_RECT_EVF_STOCK;
    const u8 want_master[4] = { want_mode, want_en, want_en, want_en };
    const u8 want_dev[2]    = { want_mode, want_en };
    u8 want_disp[16];
    desq_wr_u32(want_disp +  0U, (u32)want_mode);
    desq_wr_u32(want_disp +  4U, (u32)want_en);
    desq_wr_u32(want_disp +  8U, (u32)want_en);
    desq_wr_u32(want_disp + 12U, (u32)want_en);

    /* PASS 2: Apply pure DATA rects + DISP shadow + Native VDF IPC (+ DMA sync for sleeping devs) */
    for (u32 i = 0; i < 4U; i++) {
        const u8 *tgt = (i < 2U) ? want_lcd : want_evf;
        if (!mem_eq(orig_rects[i], tgt, 8U)) {
            if (!desq_dma_write_data(kRectVas[i], tgt, 8U)) goto rollback;
            t_rects[i] = 1U;
        }
    }
    if (!mem_eq(orig_disp, want_disp, 16U)) {
        if (!desq_dma_write_data(DESQ_DISP_SHADOW_VA, want_disp, 16U)) goto rollback;
        t_disp = 1U;
    }
    t_vdf = 1U;
    (void)desq_send_vdf_ipc(want_mode, want_en, want_en, want_en);

    int all_devs_ok = 0;
    for (u32 tries = 0; tries < 20U; tries++) {
        int now = 1;
        u8 *m2 = cp_dma_read_span(DESQ_VDF_MASTER_VA, 4U, 0, 0);
        if (!m2 || !mem_eq(m2, want_master, 4U)) now = 0;
        for (u32 d = 0; d < 3U && now; d++) {
            u8 *ds = cp_dma_read_span(kDevBases[d] + DESQ_DEV_STATE_OFF, 2U, 0, 0);
            if (!ds || !mem_eq(ds, want_dev, 2U)) now = 0;
        }
        if (now) { all_devs_ok = 1; break; }
    }
    if (!all_devs_ok) {
        u8 *m2 = cp_dma_read_span(DESQ_VDF_MASTER_VA, 4U, 0, 0);
        if (!m2 || !mem_eq(m2, want_master, 4U)) {
            if (!desq_dma_write_data(DESQ_VDF_MASTER_VA, want_master, 4U)) goto rollback;
        }
        u8 dirty1 = 1U;
        for (u32 d = 0; d < 3U; d++) {
            u8 *ds = cp_dma_read_span(kDevBases[d] + DESQ_DEV_STATE_OFF, 2U, 0, 0);
            if (!ds || !mem_eq(ds, want_dev, 2U)) {
                if (!desq_dma_write_data(kDevBases[d] + DESQ_DEV_STATE_OFF, want_dev, 2U) ||
                    !desq_dma_write_data(kDevBases[d] + DESQ_DEV_DIRTY_OFF, &dirty1, 1U)) goto rollback;
            }
        }
    }

    /* PASS 3: End-to-end readback verify */
    for (u32 i = 0; i < 4U; i++) {
        const u8 *tgt = (i < 2U) ? want_lcd : want_evf;
        u8 *pr = cp_dma_read_span(kRectVas[i], 8U, 0, 0);
        if (!pr || !mem_eq(pr, tgt, 8U)) goto rollback;
    }
    {
        u8 *s2 = cp_dma_read_span(DESQ_DISP_SHADOW_VA, 16U, 0, 0);
        if (!s2 || !mem_eq(s2, want_disp, 16U)) goto rollback;
        u8 *m2 = cp_dma_read_span(DESQ_VDF_MASTER_VA, 4U, 0, 0);
        if (!m2 || !mem_eq(m2, want_master, 4U)) goto rollback;
        for (u32 d = 0; d < 3U; d++) {
            u8 *ds = cp_dma_read_span(kDevBases[d] + DESQ_DEV_STATE_OFF, 2U, 0, 0);
            if (!ds || !mem_eq(ds, want_dev, 2U)) goto rollback;
        }
    }
    ok = 1;
    goto out;

rollback:
    for (u32 i = 0; i < 4U; i++) {
        if (t_rects[i]) (void)desq_dma_write_data(kRectVas[i], orig_rects[i], 8U);
    }
    if (t_disp) (void)desq_dma_write_data(DESQ_DISP_SHADOW_VA, orig_disp, 16U);
    if (t_vdf) {
        if (!desq_send_vdf_ipc(orig_master[0], orig_master[1], orig_master[2], orig_master[3])) {
            (void)desq_dma_write_data(DESQ_VDF_MASTER_VA, orig_master, 4U);
        }
        u8 dirty1 = 1U;
        for (u32 d = 0; d < 3U; d++) {
            (void)desq_dma_write_data(kDevBases[d] + DESQ_DEV_STATE_OFF, orig_dev[d], 2U);
            (void)desq_dma_write_data(kDevBases[d] + DESQ_DEV_DIRTY_OFF, &dirty1, 1U);
        }
    }

out:
    cp_session_close(&s);
    cp_unlock();
    return ok;
}

/* ---- Offloaded Wild Looks UI & Creative Look String Table (0 GLOB_DAT) --- */
static const char *get_look_str_impl(int lp, u32 rid) {
    /* 1. Wild Looks virtual menu RIDs (0x02FFFF30..0x02FFFFC3) */
    switch (rid) {
        /* Left-column label (single clean Creative Look Pack row — zero clutter!) */
        case 0x02FFFF30U: return "Creative Look Pack";

        /* Right-column value (short pack badge) */
        case 0x02FFFF90U:
            if (lp == 0) return "Stock";
            if (lp == 1) return "FL2 / FL3";
            if (lp == 2) return "Fujifilm";
            if (lp == 3) return "Leica";
            return "N/A";

        /* Wild Looks ? help description */
        case 0x02FFFFB0U: return "Switch live between Stock, FL2/FL3, Fujifilm, and Leica looks (RAM-only).";

        /* 0x2A7 4-way Creative Look Pack picker choices */
        case 0x02FFFF70U: return "Stock";
        case 0x02FFFF71U: return "FL2 / FL3";
        case 0x02FFFF72U: return "Fujifilm";
        case 0x02FFFF73U: return "Leica";

        /* 0x2A7 4-way picker ? help text */
        case 0x02FFFFC0U: return "Restores all Creative Looks and menu names to 100% Sony factory stock.";
        case 0x02FFFFC1U: return "Replaces IN with FL2 and SH with FL3 (with live FL2/FL3 menu names).";
        case 0x02FFFFC2U: return "Fujifilm film simulation looks (NT and SE stay Sony stock).";
        case 0x02FFFFC3U: return "ST=Classic PT=Contemp VV=Eternal VV2=M9 CCD FL=Chrome IN=Brass SH=Teal BW=MonoHC (NT/SE stock).";

        /* 2. Native Sony Creative Look RIDs (1=FX2, 2=Fujifilm 8-Sim, 3=Leica 8-Sim) */
        /* ST -> Provia (2) | Leica Classic (3) */
        case 0x021C658EU:
        case 0x021C6FE8U:
        case 0x021C71EBU: return (lp == 2) ? "Provia" : ((lp == 3) ? "Leica Classic" : 0);
        case 0x021C61CEU: return (lp == 2)
            ? "Provia: Balanced everyday slide film.\nRec WB: AWB Std or 5500K (Daylight), shift 0,0 (or A1 outdoors)."
            : ((lp == 3) ? "Leica Classic: Deep blacks, warm reds & muted greens.\nRec WB: AWB Amb or 5600K, shift A1 M0.25." : 0);

        /* PT -> Astia (2) | Leica Contemporary (3) */
        case 0x021C6654U:
        case 0x021C6F8BU: return (lp == 2) ? "Astia" : ((lp == 3) ? "Leica Contemp." : 0);
        case 0x021C718EU: return (lp == 2) ? "Astia" : ((lp == 3) ? "Leica Contemporary" : 0);
        case 0x0204E581U: return (lp == 2)
            ? "Astia: Soft portrait slide film, smooth skin.\nRec WB: AWB Ambience or 5500-5800K, shift A1 (M0.5 opt)."
            : ((lp == 3) ? "Leica Contemporary: Open shadows, rosy portrait skin.\nRec WB: AWB Std or 5400K, shift A0.5 M0.5." : 0);

        /* VV -> Velvia (2) | Leica Eternal (3) */
        case 0x021C687BU:
        case 0x021C6F80U:
        case 0x021C71BCU: return (lp == 2) ? "Velvia" : ((lp == 3) ? "Leica Eternal" : 0);
        case 0x021C6190U: return (lp == 2)
            ? "Velvia: Vivid landscape slide, rich greens/blues.\nRec WB: 5500K Daylight (6000K sunset), shift 0 or A1."
            : ((lp == 3) ? "Leica Eternal: High contrast, crimson & deep blues.\nRec WB: AWB Std or 5400K, shift 0 M1 (cast)." : 0);

        /* VV2 -> Classic Neg. (2) | Leica M9 CCD (3) */
        case 0x021C689AU:
        case 0x021C6F4DU:
        case 0x021C70DDU: return (lp == 2) ? "Classic Neg." : ((lp == 3) ? "Leica M9 CCD" : 0);
        case 0x021C6617U: return (lp == 2)
            ? "Classic Neg.: Street film, teal shadows & warm skin.\nRec WB: 5500-5800K (or AWB Amb), shift A2 G1."
            : ((lp == 3) ? "Leica M9 CCD: Fiery reds, rosy skin & cobalt skies.\nRec WB: AWB White or 5300K, shift 0 M0.5." : 0);

        /* FL -> Classic Chrome (2) | Leica Chrome (3) */
        case 0x021C6CC9U:
        case 0x021C6FDAU:
        case 0x021C725DU: return (lp == 2) ? "Classic Chrome" : ((lp == 3) ? "Leica Chrome" : 0);
        case 0x021C6CA9U: return (lp == 2)
            ? "Classic Chrome: Documentary film, muted tones.\nRec WB: 5500-5800K Daylight, shift A2-A3, G1."
            : ((lp == 3) ? "Leica Chrome: Muted documentary, cool neutral roll-off.\nRec WB: AWB Std or 5200K, shift 0,0 (or B0.5)." : 0);

        /* IN -> FL2 (1) | Pro Neg. Hi (2) | Leica Brass (3) */
        case 0x021C6857U:
        case 0x021C7092U: return (lp == 1) ? "FL2" : ((lp == 2) ? "Pro Neg. Hi" : ((lp == 3) ? "Leica Brass" : 0));
        case 0x021C7129U: return (lp == 1) ? "FL2 (Film 2)" : ((lp == 2) ? "Pro Neg. Hi" : ((lp == 3) ? "Leica Brass" : 0));
        case 0x021C626CU:
            if (lp == 1) return "FL2 (Film 2): Nostalgic cinema film look with soft contrast and calm colors.";
            if (lp == 2) return "Pro Neg. Hi: Studio portrait, clean skin tones.\nRec WB: AWB White or 5500K day / 3200K indoor, shift 0,0.";
            if (lp == 3) return "Leica Brass: Golden-hour warmth, amber & muted blues.\nRec WB: 5800-6500K (or AWB Amb), shift A2-A3.";
            return 0;

        /* SH -> FL3 (1) | Eterna (2) | Leica Teal (3) */
        case 0x021C6961U:
        case 0x021C6F11U: return (lp == 1) ? "FL3" : ((lp == 2) ? "Eterna" : ((lp == 3) ? "Leica Teal" : 0));
        case 0x021C70FBU: return (lp == 1) ? "FL3 (Film 3)" : ((lp == 2) ? "Eterna" : ((lp == 3) ? "Leica Teal" : 0));
        case 0x021C6287U:
            if (lp == 1) return "FL3 (Film 3): Clean cinema film look with gentle contrast and glossy tones.";
            if (lp == 2) return "Eterna: Wide-latitude cinema film, soft highlights.\nRec WB: 5600K day / 3200K indoor, shift A1 G0.5.";
            if (lp == 3) return "Leica Teal: Cool teal shadows/skies, warm copper skin.\nRec WB: 4600-5200K, shift B1.5-B2, G0.5.";
            return 0;

        /* BW -> Acros (2) | Leica Mono HC (3) */
        case 0x021C65F8U:
        case 0x021C6F63U:
        case 0x021C71A2U: return (lp == 2) ? "Acros" : ((lp == 3) ? "Leica Mono HC" : 0);
        case 0x0204E587U: return (lp == 2)
            ? "Acros: Fine-art B&W, rich blacks & smooth tones.\nRec WB: AWB Std or 5500K (6500K / A4 = yellow filter)."
            : ((lp == 3) ? "Leica Mono HC: Dramatic B&W, deep blacks & sharp bite.\nRec WB: AWB Std (or A2 for yellow filter)." : 0);

        default: return 0;
    }
}

/* Exported symbols (NEVER referenced internally -> 0 R_AARCH64_GLOB_DAT!) */
__attribute__((visibility("default"))) int a6700_get_look_pack(void) {
    return get_look_pack_impl();
}
__attribute__((visibility("default"))) int a6700_apply_look_pack(int mode) {
    return apply_look_pack_impl(mode);
}
__attribute__((visibility("default"))) const char *a6700_get_look_str(int pack, u32 rid) {
    return get_look_str_impl(pack, rid);
}
__attribute__((visibility("default"))) int a6700_get_desq_on(void) {
    return get_desq_on_impl();
}
__attribute__((visibility("default"))) int a6700_apply_desq(int enable) {
    return apply_desq_impl(enable);
}

/* ---- Stage 1: Relocate self to volatile RAM /tmp_wbshd & pin globally ---- */
static int stage_self_to_ram_and_pin(const char *self_path, u64 libjit_base) {
    fn_dlopen_t  fn_dlopen  = (fn_dlopen_t)(libjit_base + LIBJIT_PLT_DLOPEN);
    fn_dlsym_t   fn_dlsym   = (fn_dlsym_t)(libjit_base + LIBJIT_PLT_DLSYM);
    fn_dlclose_t fn_dlclose = (fn_dlclose_t)(libjit_base + LIBJIT_PLT_DLCLOSE);
    i64 in_fd = sys_open(self_path, O_RDONLY, 0);
    if (in_fd < 0) return 0;
    i64 out_fd = sys_open(STAGE_RAM_SO, O_WRONLY | O_CREAT | O_TRUNC, 0755);
    if (out_fd < 0) { sys_close(in_fd); return 0; }
    int copy_ok = 1;
    for (;;) {
        i64 r = sys_read(in_fd, g_iobuf, sizeof(g_iobuf));
        if (r < 0) { copy_ok = 0; break; }
        if (r == 0) break;
        i64 off = 0;
        while (off < r) {
            i64 w = sys_write(out_fd, g_iobuf + off, (u64)(r - off));
            if (w <= 0) { copy_ok = 0; break; }
            off += w;
        }
        if (!copy_ok) break;
    }
    sys_close(out_fd);
    sys_close(in_fd);
    if (!copy_ok) { (void)sys_unlink(STAGE_RAM_SO); return 0; }
    void *h = fn_dlopen(STAGE_RAM_SO, RTLD_NOW_GLOB);
    (void)sys_unlink(STAGE_RAM_SO);
    if (!h) return 0;
    fn_get_pack_t gp = (fn_get_pack_t)fn_dlsym(h, "a6700_get_look_pack");
    if (!gp || gp() == -2) (void)fn_dlclose(h);
    return 1;
}

__attribute__((visibility("default"))) void _init(void) {
    g_olen = 0;
    g_maps_len = read_text_file("/proc/self/maps", g_maps, sizeof(g_maps));

    char self_path[200]; self_path[0] = 0;
    (void)find_addr_path(read_cur_pc(), self_path, sizeof(self_path));

    u64 libjit_base = find_mapped_slice("/libJiritsu.so", 0, 4096, 5u, 0, 0);
    if (!libjit_base) {
        out_s("A6700_LOOKS_PACK_RAM_V1\nRESULT=ABORT_MAPS_MISSING\n");
        flush_result();
        return;
    }

    /* Stage 1: Transient /tmp/jiritsu/libJit.so -> relocate & pin in /tmp_wbshd */
    if (ends_with(self_path, slen(self_path), "/libJit.so")) {
        char jpath[200]; jpath[0] = 0;
        u64 jsz = 0; u8 jdig[32];
        (void)find_mapped_slice(OG_ID_FILES[2].suffix, 0, 4096, 5u, jpath, sizeof(jpath));
        if (!jpath[0] || !hash_disk_file(jpath, &jsz, jdig) ||
            jsz != OG_ID_FILES[2].size || !mem_eq(jdig, OG_ID_FILES[2].sha256, 32U)) {
            out_s("A6700_LOOKS_PACK_RAM_V1\nRESULT=ABORT_IDENTITY reason=libjit_sha_mismatch\n");
            flush_result();
            return;
        }
        fn_dlsym_t fn_dlsym = (fn_dlsym_t)(libjit_base + LIBJIT_PLT_DLSYM);
        void *existing = fn_dlsym((void *)0, "a6700_apply_look_pack");
        if (existing != 0) {
            char epath[200]; epath[0] = 0;
            if (find_addr_path((u64)existing, epath, sizeof(epath)) &&
                has_substr(epath, "a6700_looks_pack.so")) {
                out_s("A6700_LOOKS_PACK_RAM_V1\nRESULT=ALREADY_INSTALLED feature=looks_pack_ram_v2_8sim\n");
                flush_result();
                return;
            }
        }
        if (!stage_self_to_ram_and_pin(self_path, libjit_base)) {
            out_s("A6700_LOOKS_PACK_RAM_V1\nRESULT=ABORT_RAM_STAGE_FAIL\n");
            flush_result();
        }
        return;
    }

    /* Stage 2: Pinned in volatile RAM! Lock libsencore + 3 CP pure-code pages */
    out_s("A6700_LOOKS_PACK_RAM_V1 " LOOKS_PACK_LABEL " self="); out_s(self_path); out_s("\n");
    int sencore_ok = 0;
    for (u32 i = 0; i < OG_ID_FILE_COUNT; i++) {
        const struct og_id_file *f = &OG_ID_FILES[i];
        char path[200]; path[0] = 0;
        u64 base = find_mapped_slice(f->suffix, 0, 4096, 5u, path, sizeof(path));
        u64 fsz = 0; u8 dig[32];
        if (!path[0] || !base || !hash_disk_file(path, &fsz, dig) ||
            fsz != f->size || !mem_eq(dig, f->sha256, 32U)) {
            out_s("RESULT=ABORT_IDENTITY reason=lib_sha_mismatch lib="); out_s(f->suffix); out_s("\n");
            flush_result();
            return;
        }
        if (i == 0U) {
            u64 a_alloc = find_mapped_slice(f->suffix, SENCORE_DMM_ALLOC_OFF, 8, 5u, 0, 0);
            u64 a_free  = find_mapped_slice(f->suffix, SENCORE_DMM_FREE_OFF,  8, 5u, 0, 0);
            u64 a_dma   = find_mapped_slice(f->suffix, SENCORE_DMA_XFER_OFF,  8, 5u, 0, 0);
            if (a_alloc && a_free && a_dma &&
                mem_eq((const u8 *)a_alloc, SENCORE_PROL_ALLOC, 8) &&
                mem_eq((const u8 *)a_free,  SENCORE_PROL_FREE,  8) &&
                mem_eq((const u8 *)a_dma,   SENCORE_PROL_DMA,   8)) {
                g_dmm_alloc = (fn_dmm_alloc_t)a_alloc;
                g_dmm_free  = (fn_dmm_free_t)a_free;
                g_sen_dma   = (fn_sen_dma_t)a_dma;
                sencore_ok = 1;
            }
        }
    }
    if (!sencore_ok) {
        out_s("RESULT=ABORT_IDENTITY reason=sencore_prologue\n");
        flush_result();
        return;
    }

    struct cp_session s;
    if (!cp_session_open(&s)) {
        out_s("RESULT=ABORT_CP_SESSION\n");
        flush_result();
        return;
    }
    int guards_ok = verify_cp_code_guards();
    int desq_cp_ok = guards_ok ? desq_verify_cp_guards() : 0;
    cp_session_close(&s);
    if (!guards_ok) {
        out_s("RESULT=ABORT_IDENTITY reason=cp_page_mismatch\n");
        flush_result();
        return;
    }

    /* Verify appFw.so 4 x 4 KB in-RAM VDF IPC pages + 4 prologues for Option A De-Squeeze */
    int desq_af_ok = 1;
    for (u32 i = 0; i < DESQ_AF_PAGE_COUNT && desq_af_ok; i++) {
        u64 va = find_mapped_slice("/appFw.so", DESQ_AF_PAGES[i].file_off, CP_PAGE, 5u, 0, 0);
        u8 dig[32];
        if (!va || (sha_buf((const u8 *)va, CP_PAGE, dig), !mem_eq(dig, DESQ_AF_PAGES[i].sha256, 32U)))
            desq_af_ok = 0;
    }
    if (desq_af_ok) {
        u64 a_ctor = find_mapped_slice("/appFw.so", DESQ_AF_MBX_CTOR_OFF, 8, 5u, 0, 0);
        u64 a_dtor = find_mapped_slice("/appFw.so", DESQ_AF_MBX_DTOR_OFF, 8, 5u, 0, 0);
        u64 a_send = find_mapped_slice("/appFw.so", DESQ_AF_VDF_SEND_OFF, 8, 5u, 0, 0);
        u64 a_recv = find_mapped_slice("/appFw.so", DESQ_AF_VDF_RECV_OFF, 8, 5u, 0, 0);
        if (a_ctor && a_dtor && a_send && a_recv &&
            mem_eq((const u8 *)a_ctor, DESQ_AF_PROL_MBX_CTOR, 8) &&
            mem_eq((const u8 *)a_dtor, DESQ_AF_PROL_MBX_DTOR, 8) &&
            mem_eq((const u8 *)a_send, DESQ_AF_PROL_VDF_SEND, 8) &&
            mem_eq((const u8 *)a_recv, DESQ_AF_PROL_VDF_RECV, 8)) {
            g_mbx_ctor = (fn_mbx_ctor_t)a_ctor;
            g_mbx_dtor = (fn_mbx_dtor_t)a_dtor;
            g_vdf_send = (fn_vdf_send_t)a_send;
            g_vdf_recv = (fn_vdf_recv_t)a_recv;
        } else {
            desq_af_ok = 0;
        }
    }
    if (desq_cp_ok && desq_af_ok) {
        __atomic_store_n(&g_desq_ready, 1, __ATOMIC_RELEASE);
    }

    __atomic_store_n(&g_ready, 1, __ATOMIC_RELEASE);
    /* Always initialize cleanly to standard Sony Stock (0) on fresh inject so any
     * Fuji/FX2 pmap persisted by Sony into /setting/BACKUP on a prior shutdown is
     * cleared back to Stock; the user switches to FX2 or Fujifilm from the menu.
     * De-Squeeze always starts OFF until toggled ON in Red -> Shooting Display. */
    int cur = apply_look_pack_impl(0) ? 0 : get_look_pack_impl();
    out_s("CURRENT_PACK="); out_u64((u64)(cur >= 0 ? cur : 9)); out_s(" (0=Stock 1=FX2 2=Fuji8Sim 3=Leica8Sim)");
    out_s(" DESQ_READY="); out_u64((u64)(desq_cp_ok && desq_af_ok)); out_s("\n");
    out_s("RESULT=APPLY_OK feature=looks_pack_ram_v2 packs=Stock,FX2_FL23,Fuji8Sim_LmatV4,Leica8Sim\n");
    flush_result();
}
