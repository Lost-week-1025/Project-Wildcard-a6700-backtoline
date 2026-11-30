/* a6700_desq_ram.c -- 100% Zero-Flash, Zero-CP-Code-Patch RAM-Only Native VDF De-Squeeze (Option A).
 *
 * Target: Sony ILCE-6700 (a6700) FW v2.00 ONLY (stock SHA-256 locked).
 * Compile with:
 *   -DDESQ_OFF=0 -> a6700_desq_ram.so     (Enable native VDF De-Squeeze mode=1: 45/104 = 2.311:1)
 *   -DDESQ_OFF=1 -> a6700_desq_off_ram.so (Disable De-Squeeze; auto-restores Open Gate or Stock AF rects)
 *
 * ARCHITECTURE (ZERO flash writes, ZERO mprotect, ZERO pwrite64, ZERO CP code instructions modified!):
 *   1. Exact 6-syscall surface: openat(56), close(57), read(63), write(64), munmap(215), mmap(222).
 *   2. Calls Sony's native AP->CP VDF IPC (VdfInputCmdSetDeSqueeze, cmd 0x03272001 on route 0x9059000E)
 *      to set mode=1 (ON) or mode=0 (OFF) on LCD + EVF + HDMI simultaneously.
 *      - If any output's CP VDF device worker is asleep (e.g. HDMI unplugged during USB MSC), syncs
 *        its pure DATA fields (+0x6F79 {mode,enable} and +0xFA dirty=1) via 64B-aligned CP DMA.
 *   3. Updates CP DISP shadow (0x01FF2928: 4x u32 {mode, evf, panel, hdmi}) so CP's SendVDF_DeSqueeze
 *      preserves De-Squeeze across EVF <-> LCD switches, HDMI plug/unplug, and Rec <-> Playback.
 *   4. Updates 4 pure DATA AF/Tracking rect cells on the 640x480 grid (0x00E99E68/EC8/E88/EE8):
 *        ON : Rear LCD -> (0, 84, 640, 312), EVF -> (0, 101, 640, 278)
 *        OFF: Reads 0x001F5F9C: if Open Gate active (0) -> Rear LCD (0, 0, 640, 480);
 *             if Stock 16:9 (3) -> Rear LCD (0, 38, 640, 404); EVF always -> (0, 60, 640, 360).
 *   5. Full PASS 0 identity lock + PASS 1 dry preimage check + PASS 2 apply with automatic rollback +
 *      PASS 3 end-to-end readback verification. 10-second battery pull restores 100% factory stock.
 */
#include "a6700_desq_spec.h"

#ifndef DESQ_OFF
#define DESQ_OFF 0
#endif

#define NR_openat   56
#define NR_close    57
#define NR_read     63
#define NR_write    64
#define NR_munmap   215
#define NR_mmap     222

#define AT_FDCWD      (-100)
#define O_RDONLY      0
#define O_WRONLY      1
#define O_RDWR_SYNC   0x101002 /* O_RDWR | O_SYNC (uncached CP DMA bounce buffer) */
#define O_CREAT       0x40
#define O_TRUNC       0x200

#define PROT_READ     1
#define PROT_WRITE    2
#define MAP_SHARED    1

#define CP_PAGE       4096U
#define RAM_LO        0x400000000ULL
#define RAM_HI        0x500000000ULL
#define RESULT_PATH   "/tmp/jiritsu/rampatch.result"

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
__attribute__((noinline)) static i64 sys_munmap(void *p, u64 len)              { return sc6(NR_munmap, (i64)p, (i64)len, 0, 0, 0, 0); }
__attribute__((noinline)) static i64 sys_mmap_rw(i64 fd, u64 len, u64 off) {
    i64 r = sc6(NR_mmap, 0, (i64)len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (i64)off);
    return (r < 0 && r > -4096) ? -1 : r;
}

static void mem_barrier_sy(void) { __asm__ volatile("dsb sy" ::: "memory"); }

/* ---- Output buffer ------------------------------------------------------- */
#define OUTCAP (16u * 1024u)
static char g_out[OUTCAP];
static u32  g_olen;

static void out_c(u8 c) { if (g_olen < OUTCAP - 1u) g_out[g_olen++] = (char)c; }
__attribute__((noinline)) static void out_s(const char *s) {
    if (!s) { out_c('?'); return; }
    while (*s) out_c((u8)*s++);
}
__attribute__((noinline)) static void out_u64(u64 v) {
    char b[24]; int i = 23; b[i--] = 0;
    if (!v) b[i--] = '0';
    while (v) { b[i--] = (char)('0' + (int)(v % 10u)); v /= 10u; }
    out_s(&b[i + 1]);
}
__attribute__((noinline)) static void out_hex(u64 v) {
    static const char H[] = "0123456789abcdef";
    char b[18]; int i = 17; b[i--] = 0;
    if (!v) b[i--] = '0';
    while (v) { b[i--] = H[(int)(v & 15u)]; v >>= 4; }
    out_s("0x"); out_s(&b[i + 1]);
}
__attribute__((noinline)) static void out_hex_bytes(const u8 *p, u64 n) {
    static const char H[] = "0123456789abcdef";
    for (u64 i = 0; i < n; i++) { out_c((u8)H[p[i] >> 4]); out_c((u8)H[p[i] & 15]); }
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

/* ---- Helpers & FIPS 180-4 SHA-256 ---------------------------------------- */
static u64 slen(const char *s) { u64 n = 0; while (s[n]) n++; return n; }
static int mem_eq(const u8 *a, const u8 *b, u64 n) {
    for (u64 i = 0; i < n; i++) if (a[i] != b[i]) return 0;
    return 1;
}
static void mem_cpy(u8 *dst, const u8 *src, u64 n) {
    for (u64 i = 0; i < n; i++) dst[i] = src[i];
}
static int ends_with(const char *s, u64 n, const char *suf) {
    u64 m = slen(suf);
    if (n < m) return 0;
    return mem_eq((const u8 *)s + (n - m), (const u8 *)suf, m);
}
static u16 rd_u16(const u8 *p) { return (u16)p[0] | (u16)((u16)p[1] << 8); }
static u32 rd_u32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static void wr_u32(u8 *p, u32 v) {
    p[0] = (u8)(v & 0xFFU);
    p[1] = (u8)((v >> 8) & 0xFFU);
    p[2] = (u8)((v >> 16) & 0xFFU);
    p[3] = (u8)((v >> 24) & 0xFFU);
}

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
        w[i] = ((u32)p[4*i]<<24) | ((u32)p[4*i+1]<<16) | ((u32)p[4*i+2]<<8) | (u32)p[4*i+3];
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
    struct sha256_ctx ctx;
    sha_init(&ctx);
    sha_add(&ctx, p, n);
    sha_end(&ctx, dig);
}

/* ---- /proc/self/maps & library verification ------------------------------ */
#define MAPS_CAP (256u * 1024u)
static char g_maps[MAPS_CAP];
static u64  g_maps_len;
static u8   g_iobuf[8192];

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
    u64 v = 0;
    const char *s = *p;
    for (;;) {
        char c = *s;
        if (c >= '0' && c <= '9')      v = (v << 4) | (u64)(c - '0');
        else if (c >= 'a' && c <= 'f') v = (v << 4) | (u64)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v = (v << 4) | (u64)(c - 'A' + 10);
        else break;
        s++;
    }
    *p = s;
    return v;
}

static u64 find_mapped_slice(const char *suffix, u64 file_off, u64 len, u8 req_perms,
                             char *path_out, u64 path_cap) {
    const char *p = g_maps;
    const char *end = g_maps + g_maps_len;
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

static int hash_disk_file(const char *path, u64 *out_sz, u8 dig[32]) {
    i64 fd = sys_open(path, O_RDONLY, 0);
    if (fd < 0) { *out_sz = 0; return 0; }
    struct sha256_ctx ctx;
    sha_init(&ctx);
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

/* ---- Function pointers (verified libsencore.so + appFw.so VDF IPC) ------- */
typedef u64  (*fn_dmm_alloc_t)(u32 size, u32 *handle);
typedef u64  (*fn_dmm_free_t)(u32 handle);
typedef u32  (*fn_sen_dma_t)(u32 dir, u64 src, u64 dst, u32 size);
typedef void (*fn_mbx_ctor_t)(u32 mbx[4], u32 kind);
typedef void (*fn_mbx_dtor_t)(u32 mbx[4]);
typedef int  (*fn_vdf_send_t)(const void *cmd, u32 len, u32 reply_mbx, u32 route, u32 flag);
typedef int  (*fn_vdf_recv_t)(void *resp, u32 len, u32 reply_mbx);

static fn_dmm_alloc_t g_dmm_alloc;
static fn_dmm_free_t  g_dmm_free;
static fn_sen_dma_t   g_sen_dma;
static fn_mbx_ctor_t  g_mbx_ctor;
static fn_mbx_dtor_t  g_mbx_dtor;
static fn_vdf_send_t  g_vdf_send;
static fn_vdf_recv_t  g_vdf_recv;

static u8  *g_cp_buf;
static u64  g_cp_phys;

/* ---- 64-byte-aligned CP DATA DMA read-modify-write engine ---------------- */
__attribute__((noinline))
static u8 *cp_dma_read_span(u32 cp_va, u32 len, u32 *out_aligned_va, u32 *out_dma_len) {
    if (cp_va < DESQ_CP_LO || (cp_va + len) > DESQ_CP_HI) return 0;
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

/* Hard-refuse any CP write below CP DATA region (0x00E99000) -> 0 CP code patches possible! */
__attribute__((noinline))
static int cp_dma_write_data(u32 cp_va, const u8 *src, u32 len) {
    if (cp_va < 0x00E99000U || (cp_va + len) > DESQ_CP_HI) return 0;
    u32 al_start = 0, dma_len = 0;
    u8 *p = cp_dma_read_span(cp_va, len, &al_start, &dma_len);
    if (!p) return 0;
    for (u32 i = 0; i < len; i++) p[i] = src[i];
    mem_barrier_sy();
    if (g_sen_dma(1U, g_cp_phys, (u64)al_start, dma_len) != 0U) return 0;
    u8 *rb = cp_dma_read_span(cp_va, len, 0, 0);
    return (rb != 0) && mem_eq(rb, src, len);
}

static int send_vdf_desq_ipc(u8 mode, u8 panel, u8 evf, u8 hdmi, u32 *out_status) {
    u8 cmd[DESQ_VDF_CMD_LEN] = {
        0x01U, 0x20U, 0x27U, 0x03U, /* 0x03272001 = VdfInputCmdSetDeSqueeze */
        0x0CU, 0x00U, 0x01U, 0x00U, /* len=12, count=1 */
        mode, panel, evf, hdmi
    };
    u8 resp[DESQ_VDF_RESP_LEN];
    for (u32 i = 0; i < DESQ_VDF_RESP_LEN; i++) resp[i] = 0xFFU;
    u32 mbx[4] = { 0U, 0U, 0U, 0U };
    g_mbx_ctor(mbx, 2U);
    if (mbx[0] == 0U) {
        if (out_status) *out_status = 0xFFFFFF01U;
        return 0;
    }
    int s_rc = g_vdf_send(cmd, DESQ_VDF_CMD_LEN, mbx[0], DESQ_VDF_IPC_ROUTE, 0U);
    int r_rc = -1;
    if (s_rc == 0) {
        r_rc = g_vdf_recv(resp, DESQ_VDF_RESP_LEN, mbx[0]);
    }
    g_mbx_dtor(mbx);
    if (s_rc != 0) {
        if (out_status) *out_status = 0xFFFFFF02U;
        return 0;
    }
    if (r_rc != 0) {
        if (out_status) *out_status = 0xFFFFFF03U;
        return 0;
    }
    u16 rcmd = rd_u16(resp + 2U);
    u32 rst  = rd_u32(resp + 8U);
    if (out_status) *out_status = rst;
    return (rcmd == DESQ_VDF_RESP_CMD) && (rst == 0U);
}

/* ---- Touched-site tracking & automatic rollback -------------------------- */
static const u32 kDevBases[3] = { DESQ_DEV_LCD_BASE, DESQ_DEV_EVF_BASE, DESQ_DEV_HDMI_BASE };
static const u32 kDevVtbls[3] = { DESQ_DEV_LCD_VTBL, DESQ_DEV_EVF_VTBL, DESQ_DEV_HDMI_VTBL };
static const u32 kRectVas[4]  = { DESQ_AF_LCD_VA, DESQ_TRK_LCD_VA, DESQ_AF_EVF_VA, DESQ_TRK_EVF_VA };

static u8 g_orig_rects[4][8];
static u8 g_orig_disp[16];
static u8 g_orig_master[4];
static u8 g_orig_dev[3][2];
static u8 g_t_rects[4];
static u8 g_t_disp;
static u8 g_t_vdf;

static void rollback_all(void) {
    out_s("== ROLLBACK: restoring prior state to all touched CP De-Squeeze sites\n");
    u32 fail = 0;
    for (u32 i = 0; i < 4U; i++) {
        if (g_t_rects[i] && !cp_dma_write_data(kRectVas[i], g_orig_rects[i], 8U)) fail++;
    }
    if (g_t_disp && !cp_dma_write_data(DESQ_DISP_SHADOW_VA, g_orig_disp, 16U)) fail++;
    if (g_t_vdf) {
        u32 st = 0;
        if (!send_vdf_desq_ipc(g_orig_master[0], g_orig_master[1], g_orig_master[2], g_orig_master[3], &st)) {
            if (!cp_dma_write_data(DESQ_VDF_MASTER_VA, g_orig_master, 4U)) fail++;
        }
        u8 dirty1 = 1U;
        for (u32 d = 0; d < 3U; d++) {
            if (!cp_dma_write_data(kDevBases[d] + DESQ_DEV_STATE_OFF, g_orig_dev[d], 2U)) fail++;
            (void)cp_dma_write_data(kDevBases[d] + DESQ_DEV_DIRTY_OFF, &dirty1, 1U);
        }
    }
    out_s("ROLLBACK_FAILURES="); out_u64(fail); out_s("\n");
}

__attribute__((visibility("default"))) void _init(void) {
    g_olen = 0;
    g_t_disp = 0;
    g_t_vdf = 0;
    for (u32 i = 0; i < 4U; i++) g_t_rects[i] = 0;

#if DESQ_OFF
    out_s("A6700_DESQ_OFF_RAM_V1 " DESQ_SPEC_LABEL "\n");
#else
    out_s("A6700_DESQ_RAM_V1 " DESQ_SPEC_LABEL "\n");
#endif

    /* ==== PASS 0: Cryptographic Identity Lock (libsencore + libJiritsu + appFw + CP) === */
    g_maps_len = read_text_file("/proc/self/maps", g_maps, sizeof(g_maps));

    int sencore_ok = 0;
    for (u32 i = 0; i < DESQ_ID_FILE_COUNT; i++) {
        const struct desq_id_file *f = &DESQ_ID_FILES[i];
        char path[200]; path[0] = 0;
        u64 base = find_mapped_slice(f->suffix, 0, 4096, 5u, path, sizeof(path));
        u64 fsz = 0; u8 dig[32];
        if (!path[0] || !base || !hash_disk_file(path, &fsz, dig) ||
            fsz != f->size || !mem_eq(dig, f->sha256, 32)) {
            out_s("RESULT=ABORT_IDENTITY reason=lib_sha_mismatch lib=");
            out_s(f->suffix); out_s(" writes=0\n");
            flush_result();
            return;
        }
        if (i == 0U) {
            u64 a_alloc = find_mapped_slice(f->suffix, DESQ_SENCORE_ALLOC_OFF, 8, 5u, 0, 0);
            u64 a_free  = find_mapped_slice(f->suffix, DESQ_SENCORE_FREE_OFF,  8, 5u, 0, 0);
            u64 a_dma   = find_mapped_slice(f->suffix, DESQ_SENCORE_DMA_OFF,   8, 5u, 0, 0);
            if (a_alloc && a_free && a_dma &&
                mem_eq((const u8 *)a_alloc, DESQ_SENCORE_PROL_ALLOC, 8) &&
                mem_eq((const u8 *)a_free,  DESQ_SENCORE_PROL_FREE,  8) &&
                mem_eq((const u8 *)a_dma,   DESQ_SENCORE_PROL_DMA,   8)) {
                g_dmm_alloc = (fn_dmm_alloc_t)a_alloc;
                g_dmm_free  = (fn_dmm_free_t)a_free;
                g_sen_dma   = (fn_sen_dma_t)a_dma;
                sencore_ok = 1;
            }
        }
    }
    if (!sencore_ok) {
        out_s("RESULT=ABORT_IDENTITY reason=sencore_prologue_mismatch writes=0\n");
        flush_result();
        return;
    }

    /* Verify appFw.so 4 x 4 KB in-RAM page guards & bind 4 VDF IPC helpers */
    for (u32 i = 0; i < DESQ_AF_PAGE_COUNT; i++) {
        const struct desq_af_page *pg = &DESQ_AF_PAGES[i];
        u64 va = find_mapped_slice("/appFw.so", pg->file_off, CP_PAGE, 5u, 0, 0);
        u8 dig[32];
        if (!va || (sha_buf((const u8 *)va, CP_PAGE, dig), !mem_eq(dig, pg->sha256, 32))) {
            out_s("RESULT=ABORT_IDENTITY reason=appfw_page_mismatch page=");
            out_s(pg->name); out_s(" writes=0\n");
            flush_result();
            return;
        }
    }
    {
        u64 a_ctor = find_mapped_slice("/appFw.so", DESQ_AF_MBX_CTOR_OFF, 8, 5u, 0, 0);
        u64 a_dtor = find_mapped_slice("/appFw.so", DESQ_AF_MBX_DTOR_OFF, 8, 5u, 0, 0);
        u64 a_send = find_mapped_slice("/appFw.so", DESQ_AF_VDF_SEND_OFF, 8, 5u, 0, 0);
        u64 a_recv = find_mapped_slice("/appFw.so", DESQ_AF_VDF_RECV_OFF, 8, 5u, 0, 0);
        if (!a_ctor || !a_dtor || !a_send || !a_recv ||
            !mem_eq((const u8 *)a_ctor, DESQ_AF_PROL_MBX_CTOR, 8) ||
            !mem_eq((const u8 *)a_dtor, DESQ_AF_PROL_MBX_DTOR, 8) ||
            !mem_eq((const u8 *)a_send, DESQ_AF_PROL_VDF_SEND, 8) ||
            !mem_eq((const u8 *)a_recv, DESQ_AF_PROL_VDF_RECV, 8)) {
            out_s("RESULT=ABORT_IDENTITY reason=appfw_vdf_prologue_mismatch writes=0\n");
            flush_result();
            return;
        }
        g_mbx_ctor = (fn_mbx_ctor_t)a_ctor;
        g_mbx_dtor = (fn_mbx_dtor_t)a_dtor;
        g_vdf_send = (fn_vdf_send_t)a_send;
        g_vdf_recv = (fn_vdf_recv_t)a_recv;
    }

    /* Set up uncached CP DMA bounce buffer */
    u32 dmm_handle = 0;
    g_cp_phys = g_dmm_alloc(CP_PAGE, &dmm_handle);
    if (!g_cp_phys || (g_cp_phys & 0x3FULL) != 0ULL || g_cp_phys < RAM_LO || (g_cp_phys + CP_PAGE) > RAM_HI) {
        if (dmm_handle) g_dmm_free(dmm_handle);
        out_s("RESULT=ABORT_IDENTITY reason=dmm_alloc_failed writes=0\n");
        flush_result();
        return;
    }
    i64 cp_mem_fd = sys_open("/dev/mem", O_RDWR_SYNC, 0);
    if (cp_mem_fd < 0) {
        g_dmm_free(dmm_handle);
        out_s("RESULT=ABORT_IDENTITY reason=devmem_open_failed writes=0\n");
        flush_result();
        return;
    }
    u64 cp_lead = g_cp_phys & 0xFFFULL;
    u64 cp_maplen = (cp_lead + CP_PAGE + 0xFFFULL) & ~0xFFFULL;
    i64 cp_map = sys_mmap_rw(cp_mem_fd, cp_maplen, g_cp_phys - cp_lead);
    if (cp_map == -1) {
        sys_close(cp_mem_fd);
        g_dmm_free(dmm_handle);
        out_s("RESULT=ABORT_IDENTITY reason=devmem_mmap_failed writes=0\n");
        flush_result();
        return;
    }
    g_cp_buf = (u8 *)cp_map + cp_lead;

    /* Verify all 4 pure-code CP 4 KB pages */
    for (u32 i = 0; i < DESQ_CP_PAGE_COUNT; i++) {
        const struct desq_cp_page *pg = &DESQ_CP_PAGES[i];
        u8 *p = cp_dma_read_span(pg->cp_va, CP_PAGE, 0, 0);
        u8 dig[32];
        if (!p || (sha_buf(p, CP_PAGE, dig), !mem_eq(dig, pg->sha256, 32))) {
            out_s("RESULT=ABORT_IDENTITY reason=cp_page_mismatch page=");
            out_s(pg->name); out_s(" writes=0\n");
            goto cleanup;
        }
    }
    out_s("PASS0_IDENTITY=OK\n");

    /* ==== PASS 1: 100% Dry Preimage Check (ZERO writes before 100% match) == */
    u32 pre_errs = 0;

    /* 1a. Detect Stock 16:9 (3) vs Open Gate lcdfill_v2 (0) */
    int og_active = 0;
    {
        u8 *pf = cp_dma_read_span(DESQ_FIT_169_VA, 4U, 0, 0);
        if (!pf) { out_s("PRE_FAIL fit_169_read\n"); pre_errs++; }
        else {
            u32 fv = rd_u32(pf);
            if (fv == DESQ_FIT_OG_VAL) og_active = 1;
            else if (fv != DESQ_FIT_STOCK_VAL) {
                out_s("PRE_FAIL fit_169_val="); out_u64(fv); out_s("\n");
                pre_errs++;
            }
        }
    }

    /* 1b. Verify VdfInput & LCD/EVF/HDMI singleton vtables + save original VDF state */
    {
        u8 *pv = cp_dma_read_span(DESQ_VDF_INPUT_BASE, 4U, 0, 0);
        if (!pv || rd_u32(pv) != DESQ_VDF_INPUT_VTBL) {
            out_s("PRE_FAIL vdf_input_vtbl="); out_hex(pv ? rd_u32(pv) : 0U); out_s("\n");
            pre_errs++;
        }
        u8 *pm = cp_dma_read_span(DESQ_VDF_MASTER_VA, 4U, 0, 0);
        if (!pm) { out_s("PRE_FAIL vdf_master_read\n"); pre_errs++; }
        else mem_cpy(g_orig_master, pm, 4U);

        for (u32 d = 0; d < 3U; d++) {
            u8 *dv = cp_dma_read_span(kDevBases[d], 4U, 0, 0);
            if (!dv || rd_u32(dv) != kDevVtbls[d]) {
                out_s("PRE_FAIL dev_vtbl idx="); out_u64(d);
                out_s(" got="); out_hex(dv ? rd_u32(dv) : 0U); out_s("\n");
                pre_errs++;
            }
            u8 *ds = cp_dma_read_span(kDevBases[d] + DESQ_DEV_STATE_OFF, 2U, 0, 0);
            if (!ds) { out_s("PRE_FAIL dev_state_read idx="); out_u64(d); out_s("\n"); pre_errs++; }
            else { g_orig_dev[d][0] = ds[0]; g_orig_dev[d][1] = ds[1]; }
        }

        u8 *ps = cp_dma_read_span(DESQ_DISP_SHADOW_VA, 16U, 0, 0);
        if (!ps) { out_s("PRE_FAIL disp_shadow_read\n"); pre_errs++; }
        else mem_cpy(g_orig_disp, ps, 16U);
    }

    /* 1c. Verify all 5 adjacent untouched AF/TRK rect guards */
    {
        u8 *g0 = cp_dma_read_span(DESQ_GUARD_AF_PRE_VA,  8U, 0, 0);
        if (!g0 || !mem_eq(g0, DESQ_GUARD_PRE, 8U))   { out_s("PRE_FAIL guard_af_pre\n"); pre_errs++; }
        u8 *g1 = cp_dma_read_span(DESQ_GUARD_AF_MID_VA, 24U, 0, 0);
        if (!g1 || !mem_eq(g1, DESQ_GUARD_MID, 24U))  { out_s("PRE_FAIL guard_af_mid\n"); pre_errs++; }
        u8 *g2 = cp_dma_read_span(DESQ_GUARD_TRK_PRE_VA, 8U, 0, 0);
        if (!g2 || !mem_eq(g2, DESQ_GUARD_PRE, 8U))   { out_s("PRE_FAIL guard_trk_pre\n"); pre_errs++; }
        u8 *g3 = cp_dma_read_span(DESQ_GUARD_TRK_MID_VA, 24U, 0, 0);
        if (!g3 || !mem_eq(g3, DESQ_GUARD_MID, 24U))  { out_s("PRE_FAIL guard_trk_mid\n"); pre_errs++; }
        u8 *g4 = cp_dma_read_span(DESQ_GUARD_TAIL_VA,   16U, 0, 0);
        if (!g4 || !mem_eq(g4, DESQ_GUARD_TAIL, 16U)) { out_s("PRE_FAIL guard_tail\n"); pre_errs++; }
    }

    /* 1d. Verify all 4 target AF/TRK rect cells are strictly known states + save originals */
    for (u32 i = 0; i < 4U; i++) {
        u8 *pr = cp_dma_read_span(kRectVas[i], 8U, 0, 0);
        if (!pr) { out_s("PRE_FAIL rect_read idx="); out_u64(i); out_s("\n"); pre_errs++; continue; }
        mem_cpy(g_orig_rects[i], pr, 8U);
        int ok = (i < 2U)
            ? (mem_eq(pr, DESQ_RECT_LCD_STOCK, 8U) || mem_eq(pr, DESQ_RECT_LCD_OG, 8U) || mem_eq(pr, DESQ_RECT_LCD_M1, 8U))
            : (mem_eq(pr, DESQ_RECT_EVF_STOCK, 8U) || mem_eq(pr, DESQ_RECT_EVF_M1, 8U));
        if (!ok) {
            out_s("PRE_FAIL rect_unknown idx="); out_u64(i);
            out_s(" got="); out_hex_bytes(pr, 8U); out_s("\n");
            pre_errs++;
        }
    }

    if (pre_errs != 0U) {
        out_s("RESULT=ABORT_MISMATCH pre_errors="); out_u64(pre_errs); out_s(" writes=0\n");
        goto cleanup;
    }

    /* Compute exact target state (ON vs OFF with automatic Open Gate coexistence) */
#if DESQ_OFF
    const u8 want_mode = 0U;
    const u8 want_en   = 0U;
    const u8 *want_lcd = og_active ? DESQ_RECT_LCD_OG : DESQ_RECT_LCD_STOCK;
    const u8 *want_evf = DESQ_RECT_EVF_STOCK;
#else
    const u8 want_mode = 1U;
    const u8 want_en   = 1U;
    const u8 *want_lcd = DESQ_RECT_LCD_M1;
    const u8 *want_evf = DESQ_RECT_EVF_M1;
#endif
    const u8 want_master[4] = { want_mode, want_en, want_en, want_en };
    const u8 want_dev[2]    = { want_mode, want_en };
    u8 want_disp[16];
    wr_u32(want_disp +  0U, (u32)want_mode); /* mode  */
    wr_u32(want_disp +  4U, (u32)want_en);   /* evf   */
    wr_u32(want_disp +  8U, (u32)want_en);   /* panel */
    wr_u32(want_disp + 12U, (u32)want_en);   /* hdmi  */

    /* Idempotency check */
    {
        int same = mem_eq(g_orig_master, want_master, 4U) &&
                   mem_eq(g_orig_disp, want_disp, 16U) &&
                   mem_eq(g_orig_rects[0], want_lcd, 8U) &&
                   mem_eq(g_orig_rects[1], want_lcd, 8U) &&
                   mem_eq(g_orig_rects[2], want_evf, 8U) &&
                   mem_eq(g_orig_rects[3], want_evf, 8U);
        for (u32 d = 0; d < 3U; d++) {
            if (!mem_eq(g_orig_dev[d], want_dev, 2U)) same = 0;
        }
        if (same) {
            out_s("PASS1_PREIMAGE=OK og_active="); out_u64((u64)og_active); out_s("\n");
            out_s("RESULT=ALREADY_APPLIED writes=0\n");
            goto cleanup;
        }
    }
    out_s("PASS1_PREIMAGE=OK og_active="); out_u64((u64)og_active); out_s("\n");

    /* ==== PASS 2: Apply Pure DATA + Native VDF IPC (with Auto-Rollback) === */
    /* 2a. Update 4 pure DATA AF/Tracking rect entries */
    for (u32 i = 0; i < 4U; i++) {
        const u8 *tgt = (i < 2U) ? want_lcd : want_evf;
        if (!mem_eq(g_orig_rects[i], tgt, 8U)) {
            if (!cp_dma_write_data(kRectVas[i], tgt, 8U)) {
                out_s("WRITE_FAIL rect idx="); out_u64(i); out_s("\n");
                rollback_all();
                out_s("RESULT=ABORT_WRITE_FAIL\n");
                goto cleanup;
            }
            g_t_rects[i] = 1U;
        }
    }

    /* 2b. Update CP DISP shadow (0x01FF2928: 4x u32) so SendVDF_DeSqueeze stays in sync */
    if (!mem_eq(g_orig_disp, want_disp, 16U)) {
        if (!cp_dma_write_data(DESQ_DISP_SHADOW_VA, want_disp, 16U)) {
            out_s("WRITE_FAIL disp_shadow\n");
            rollback_all();
            out_s("RESULT=ABORT_WRITE_FAIL\n");
            goto cleanup;
        }
        g_t_disp = 1U;
    }

    /* 2c. Send native VdfInputCmdSetDeSqueeze IPC (with CP DMA fallback for sleeping outputs) */
    g_t_vdf = 1U;
    u32 ipc_st = 0;
    int ipc_ok = send_vdf_desq_ipc(want_mode, want_en, want_en, want_en, &ipc_st);
    out_s("VDF_IPC="); out_s(ipc_ok ? "OK" : "FALLBACK_DMA");
    out_s(" status="); out_hex(ipc_st); out_s("\n");

    /* Wait briefly via bounded CP DMA readbacks for CP VDF device tasks to drain DevCmdSetDeSqueeze */
    int all_devs_ok = 0;
    for (u32 tries = 0; tries < 20U; tries++) {
        int ok_now = 1;
        u8 *pm = cp_dma_read_span(DESQ_VDF_MASTER_VA, 4U, 0, 0);
        if (!pm || !mem_eq(pm, want_master, 4U)) ok_now = 0;
        for (u32 d = 0; d < 3U && ok_now; d++) {
            u8 *ds = cp_dma_read_span(kDevBases[d] + DESQ_DEV_STATE_OFF, 2U, 0, 0);
            if (!ds || !mem_eq(ds, want_dev, 2U)) ok_now = 0;
        }
        if (ok_now) { all_devs_ok = 1; break; }
    }

    u32 dma_synced = 0;
    if (!all_devs_ok) {
        u8 *pm = cp_dma_read_span(DESQ_VDF_MASTER_VA, 4U, 0, 0);
        if (!pm || !mem_eq(pm, want_master, 4U)) {
            if (!cp_dma_write_data(DESQ_VDF_MASTER_VA, want_master, 4U)) {
                out_s("WRITE_FAIL vdf_master\n");
                rollback_all();
                out_s("RESULT=ABORT_WRITE_FAIL\n");
                goto cleanup;
            }
            dma_synced++;
        }
        u8 dirty1 = 1U;
        for (u32 d = 0; d < 3U; d++) {
            u8 *ds = cp_dma_read_span(kDevBases[d] + DESQ_DEV_STATE_OFF, 2U, 0, 0);
            if (!ds || !mem_eq(ds, want_dev, 2U)) {
                if (!cp_dma_write_data(kDevBases[d] + DESQ_DEV_STATE_OFF, want_dev, 2U) ||
                    !cp_dma_write_data(kDevBases[d] + DESQ_DEV_DIRTY_OFF, &dirty1, 1U)) {
                    out_s("WRITE_FAIL vdf_dev idx="); out_u64(d); out_s("\n");
                    rollback_all();
                    out_s("RESULT=ABORT_WRITE_FAIL\n");
                    goto cleanup;
                }
                dma_synced++;
            }
        }
    }
    out_s("VDF_DMA_SYNCED="); out_u64(dma_synced); out_s("\n");

    /* ==== PASS 3: Full End-to-End Readback Verification =================== */
    u32 rb_errs = 0;
    {
        u8 *g0 = cp_dma_read_span(DESQ_GUARD_AF_PRE_VA,  8U, 0, 0);
        if (!g0 || !mem_eq(g0, DESQ_GUARD_PRE, 8U))   rb_errs++;
        u8 *g1 = cp_dma_read_span(DESQ_GUARD_AF_MID_VA, 24U, 0, 0);
        if (!g1 || !mem_eq(g1, DESQ_GUARD_MID, 24U))  rb_errs++;
        u8 *g2 = cp_dma_read_span(DESQ_GUARD_TRK_PRE_VA, 8U, 0, 0);
        if (!g2 || !mem_eq(g2, DESQ_GUARD_PRE, 8U))   rb_errs++;
        u8 *g3 = cp_dma_read_span(DESQ_GUARD_TRK_MID_VA, 24U, 0, 0);
        if (!g3 || !mem_eq(g3, DESQ_GUARD_MID, 24U))  rb_errs++;
        u8 *g4 = cp_dma_read_span(DESQ_GUARD_TAIL_VA,   16U, 0, 0);
        if (!g4 || !mem_eq(g4, DESQ_GUARD_TAIL, 16U)) rb_errs++;

        for (u32 i = 0; i < 4U; i++) {
            const u8 *tgt = (i < 2U) ? want_lcd : want_evf;
            u8 *pr = cp_dma_read_span(kRectVas[i], 8U, 0, 0);
            if (!pr || !mem_eq(pr, tgt, 8U)) rb_errs++;
        }
        u8 *ps = cp_dma_read_span(DESQ_DISP_SHADOW_VA, 16U, 0, 0);
        if (!ps || !mem_eq(ps, want_disp, 16U)) rb_errs++;
        u8 *pm = cp_dma_read_span(DESQ_VDF_MASTER_VA, 4U, 0, 0);
        if (!pm || !mem_eq(pm, want_master, 4U)) rb_errs++;
        for (u32 d = 0; d < 3U; d++) {
            u8 *ds = cp_dma_read_span(kDevBases[d] + DESQ_DEV_STATE_OFF, 2U, 0, 0);
            if (!ds || !mem_eq(ds, want_dev, 2U)) rb_errs++;
        }
    }

    if (rb_errs != 0U) {
        out_s("PASS3_READBACK=FAIL errs="); out_u64(rb_errs); out_s("\n");
        rollback_all();
        out_s("RESULT=ABORT_READBACK_FAIL\n");
        goto cleanup;
    }

    out_s("PASS3_READBACK=OK rects=4 disp_shadow=OK vdf_devs=3\n");
#if DESQ_OFF
    out_s("RESULT=DESQ_OFF_OK mode=0 og_active="); out_u64((u64)og_active);
    out_s(" lcd_rect="); out_s(og_active ? "OG_640x480" : "STOCK_640x404"); out_s("\n");
#else
    out_s("RESULT=APPLY_OK feature=desq_optA_m1 mode=1 ratio=45/104 og_active=");
    out_u64((u64)og_active); out_s(" outputs=LCD+EVF+HDMI\n");
#endif

cleanup:
    sys_munmap((void *)cp_map, cp_maplen);
    sys_close(cp_mem_fd);
    g_dmm_free(dmm_handle);
    flush_result();
}
