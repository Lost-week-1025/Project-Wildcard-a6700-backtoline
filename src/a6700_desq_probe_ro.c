/* a6700_desq_probe_ro.c -- 100% READ-ONLY Option A Anamorphic De-Squeeze Probe.
 *
 * Target: Sony ILCE-6700 (a6700) FW v2.00 ONLY (stock SHA-256 locked).
 *
 * STRICT READ-ONLY GUARANTEE (offline-verified by tests/verify_build_offline.py):
 *   - Exact 6-syscall surface: openat(56), close(57), read(63), write(64), munmap(215), mmap(222).
 *   - ZERO mprotect(226), ZERO pwrite64(68).
 *   - Single /dev/mem mmap site HARDCODES PROT_READ (1) ONLY.
 *   - Single 4 KB sen_dma_transfer call site HARDCODES dir = 0U (CP -> AP READ-ONLY).
 *   - Only file ever written is /tmp/jiritsu/rampatch.result (read & deleted by host runner).
 *
 * Verifies live on-camera before any RAM apply is allowed:
 *   1. libsencore.so & libJiritsu.so on-disk SHA-256 + 3 libsencore DMA/DMM prologues.
 *   2. appFw.so 4 x 4 KB in-RAM page SHA-256s + all 7 VDF IPC / Display-Update prologues.
 *   3. cpapp-b.bin 4 x 4 KB pure-code page SHA-256s (DSQ_CALC, VdfInputCmdSetDeSqueeze,
 *      RATIO_FN/HDMI_MANUAL_HELPER, cpActAfWindow) -- all untouched by Open Gate / FL23 / Fuji.
 *   4. Live CP VDF state: 0x001F5F9C (Stock 3 vs Open Gate 0), VdfInput 0x012059F8/0x01205C10,
 *      LCD/EVF/HDMI singletons (vtables, +0xFA dirty, +0x6F79 {mode,enable}), DISP shadow 0x01FF2928.
 *   5. Live CP AF/Tracking rect tables (0x00E99E68/EC8/E88/EE8) and all 5 adjacent guards.
 */
#include "a6700_desq_spec.h"

#define NR_openat   56
#define NR_close    57
#define NR_read     63
#define NR_write    64
#define NR_munmap   215
#define NR_mmap     222

#define AT_FDCWD      (-100)
#define O_RDONLY      0
#define O_RDONLY_SYNC 0x101000 /* O_RDONLY | O_SYNC (uncached read-only CP DMA bounce buffer) */
#define O_WRONLY      1
#define O_CREAT       0x40
#define O_TRUNC       0x200

#define PROT_READ     1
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
/* HARDCODED PROT_READ (1) ONLY -- single mmap site in entire read-only binary! */
__attribute__((noinline)) static i64 sys_mmap_ro(i64 fd, u64 len, u64 off) {
    i64 r = sc6(NR_mmap, 0, (i64)len, PROT_READ, MAP_SHARED, fd, (i64)off);
    return (r < 0 && r > -4096) ? -1 : r;
}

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
__attribute__((noinline)) static void out_i64(i64 v) {
    if (v < 0) { out_c('-'); out_u64((u64)(-(v + 1)) + 1ULL); }
    else out_u64((u64)v);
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
static int ends_with(const char *s, u64 n, const char *suf) {
    u64 m = slen(suf);
    if (n < m) return 0;
    return mem_eq((const u8 *)s + (n - m), (const u8 *)suf, m);
}
static u16 rd_u16(const u8 *p) { return (u16)p[0] | (u16)((u16)p[1] << 8); }
static u32 rd_u32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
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

/* ---- Coprocessor read-only DMA engine via verified libsencore.so --------- */
typedef u64 (*fn_dmm_alloc_t)(u32 size, u32 *handle);
typedef u64 (*fn_dmm_free_t)(u32 handle);
typedef u32 (*fn_sen_dma_t)(u32 dir, u64 src, u64 dst, u32 size);

static fn_dmm_alloc_t g_dmm_alloc;
static fn_dmm_free_t  g_dmm_free;
static fn_sen_dma_t   g_sen_dma;
static const u8      *g_cp_buf;
static u64            g_cp_phys;
static u32            g_cp_cached_page = 0xFFFFFFFFU;
static int            g_cp_ok;
static u32            g_checked;
static u32            g_mismatches;

__attribute__((noinline))
static int cp_read_page(u32 page) {
    if (!g_cp_ok) return 0;
    if ((page & 0xFFFU) != 0U || page < DESQ_CP_LO || page >= DESQ_CP_HI) {
        out_s("!! cp_read_page out_of_range="); out_hex(page); out_s("\n");
        return 0;
    }
    if (page == g_cp_cached_page) return 1;
    /* HARDCODED dir = 0U (CP -> AP READ-ONLY), size = 4096U (single DMA site in binary). */
    u32 rc = g_sen_dma(0U, (u64)page, g_cp_phys, CP_PAGE);
    if (rc != 0U) {
        out_s("!! sen_dma_transfer failed rc="); out_u64(rc);
        out_s(" page="); out_hex(page); out_s("\n");
        g_cp_ok = 0;
        g_cp_cached_page = 0xFFFFFFFFU;
        return 0;
    }
    g_cp_cached_page = page;
    return 1;
}

static int cp_read_bytes(u32 addr, u8 *dst, u32 len) {
    while (len > 0U) {
        u32 page = addr & ~0xFFFU;
        u32 off  = addr & 0xFFFU;
        u32 take = CP_PAGE - off;
        if (take > len) take = len;
        if (!cp_read_page(page)) return 0;
        for (u32 i = 0; i < take; i++) dst[i] = g_cp_buf[off + i];
        addr += take;
        dst  += take;
        len  -= take;
    }
    return 1;
}

static void check_af_prol(const char *name, u64 off, const u8 exp[8]) {
    g_checked++;
    u64 va = find_mapped_slice("/appFw.so", off, 8, 5u, 0, 0);
    out_s("AF_PROL "); out_s(name); out_s(" off="); out_hex(off);
    if (!va) {
        out_s(" status=NOT_MAPPED\n");
        g_mismatches++;
        return;
    }
    int ok = mem_eq((const u8 *)va, exp, 8);
    out_s(" va="); out_hex(va);
    out_s(" got="); out_hex_bytes((const u8 *)va, 8);
    out_s(ok ? " status=OK\n" : " status=MISMATCH\n");
    if (!ok) g_mismatches++;
}

static void check_cp_dev(const char *name, u32 base, u32 exp_vtbl) {
    u8 vbuf[4], dbuf[1], sbuf[4];
    g_checked++;
    out_s("CP_DEV "); out_s(name); out_s(" base="); out_hex(base);
    if (!cp_read_bytes(base, vbuf, 4U) ||
        !cp_read_bytes(base + DESQ_DEV_DIRTY_OFF, dbuf, 1U) ||
        !cp_read_bytes(base + DESQ_DEV_STATE_OFF, sbuf, 4U)) {
        out_s(" status=READ_ERR\n");
        g_mismatches++;
        return;
    }
    u32 vtbl = rd_u32(vbuf);
    int ok = (vtbl == exp_vtbl);
    out_s(" vtbl="); out_hex(vtbl);
    out_s(" dirty="); out_u64(dbuf[0]);
    out_s(" mode="); out_u64(sbuf[0]);
    out_s(" en="); out_u64(sbuf[1]);
    out_s(" raw4="); out_hex_bytes(sbuf, 4U);
    out_s(ok ? " status=OK\n" : " status=VTBL_MISMATCH\n");
    if (!ok) g_mismatches++;
}

static void check_cp_guard(const char *name, u32 va, const u8 *exp, u32 len) {
    u8 got[24];
    g_checked++;
    out_s("CP_GUARD "); out_s(name); out_s(" va="); out_hex(va);
    if (!cp_read_bytes(va, got, len)) {
        out_s(" status=READ_ERR\n");
        g_mismatches++;
        return;
    }
    int ok = mem_eq(got, exp, len);
    out_s(ok ? " status=OK\n" : " status=MISMATCH\n");
    if (!ok) {
        out_s("  got="); out_hex_bytes(got, len); out_s("\n");
        g_mismatches++;
    }
}

static void check_cp_rect(const char *name, u32 va, int is_evf) {
    u8 got[8];
    g_checked++;
    out_s("CP_RECT "); out_s(name); out_s(" va="); out_hex(va);
    if (!cp_read_bytes(va, got, 8U)) {
        out_s(" status=READ_ERR\n");
        g_mismatches++;
        return;
    }
    out_s(" xywh=(");
    out_u64(rd_u16(got + 0)); out_c(',');
    out_u64(rd_u16(got + 2)); out_c(',');
    out_u64(rd_u16(got + 4)); out_c(',');
    out_u64(rd_u16(got + 6)); out_s(") hex=");
    out_hex_bytes(got, 8U);
    if (is_evf) {
        if (mem_eq(got, DESQ_RECT_EVF_STOCK, 8U))   out_s(" state=STOCK\n");
        else if (mem_eq(got, DESQ_RECT_EVF_M1, 8U)) out_s(" state=DESQ_M1\n");
        else                                      { out_s(" state=OTHER\n"); g_mismatches++; }
    } else {
        if (mem_eq(got, DESQ_RECT_LCD_STOCK, 8U))   out_s(" state=STOCK\n");
        else if (mem_eq(got, DESQ_RECT_LCD_OG, 8U)) out_s(" state=OG_FILL\n");
        else if (mem_eq(got, DESQ_RECT_LCD_M1, 8U)) out_s(" state=DESQ_M1\n");
        else                                      { out_s(" state=OTHER\n"); g_mismatches++; }
    }
}

__attribute__((visibility("default"))) void _init(void) {
    g_olen = 0;
    g_checked = 0;
    g_mismatches = 0;
    g_cp_ok = 0;

    out_s("A6700_DESQ_PROBE_V1 " DESQ_SPEC_LABEL "\n");
    out_s("MODE=READ_ONLY_ZERO_WRITE\n");

    g_maps_len = read_text_file("/proc/self/maps", g_maps, sizeof(g_maps));
    out_s("MAPS_BYTES="); out_u64(g_maps_len); out_s("\n");

    /* 1. Verify on-disk SHA-256 of libsencore.so & libJiritsu.so + bind libsencore */
    out_s("== identity: helper libraries\n");
    int sencore_ready = 0;
    for (u32 i = 0; i < DESQ_ID_FILE_COUNT; i++) {
        const struct desq_id_file *f = &DESQ_ID_FILES[i];
        char path[200]; path[0] = 0;
        u64 base = find_mapped_slice(f->suffix, 0, 4096, 5u, path, sizeof(path));
        g_checked++;
        out_s("LIB "); out_s(f->suffix);
        if (!path[0] || !base) {
            out_s(" status=NOT_MAPPED\n");
            g_mismatches++;
            continue;
        }
        u64 fsz = 0; u8 dig[32];
        int ok = hash_disk_file(path, &fsz, dig) && fsz == f->size && mem_eq(dig, f->sha256, 32);
        out_s(" base="); out_hex(base);
        out_s(" size="); out_u64(fsz);
        out_s(ok ? " status=OK\n" : " status=MISMATCH\n");
        if (!ok) { g_mismatches++; continue; }

        if (i == 0U) {
            u64 a_alloc = find_mapped_slice(f->suffix, DESQ_SENCORE_ALLOC_OFF, 8, 5u, 0, 0);
            u64 a_free  = find_mapped_slice(f->suffix, DESQ_SENCORE_FREE_OFF,  8, 5u, 0, 0);
            u64 a_dma   = find_mapped_slice(f->suffix, DESQ_SENCORE_DMA_OFF,   8, 5u, 0, 0);
            int p_ok = (a_alloc && a_free && a_dma) &&
                       mem_eq((const u8 *)a_alloc, DESQ_SENCORE_PROL_ALLOC, 8) &&
                       mem_eq((const u8 *)a_free,  DESQ_SENCORE_PROL_FREE,  8) &&
                       mem_eq((const u8 *)a_dma,   DESQ_SENCORE_PROL_DMA,   8);
            g_checked++;
            out_s("SENCORE_BIND alloc="); out_hex(a_alloc);
            out_s(" free="); out_hex(a_free);
            out_s(" dma="); out_hex(a_dma);
            out_s(p_ok ? " status=OK\n" : " status=PROLOGUE_MISMATCH\n");
            if (p_ok) {
                g_dmm_alloc = (fn_dmm_alloc_t)a_alloc;
                g_dmm_free  = (fn_dmm_free_t)a_free;
                g_sen_dma   = (fn_sen_dma_t)a_dma;
                sencore_ready = 1;
            } else {
                g_mismatches++;
            }
        }
    }

    /* 2. Verify appFw.so 4 x 4 KB in-RAM cryptographic page guards + 7 VDF/Seq prologues */
    out_s("== identity: appFw.so pages & VDF IPC prologues\n");
    for (u32 i = 0; i < DESQ_AF_PAGE_COUNT; i++) {
        const struct desq_af_page *pg = &DESQ_AF_PAGES[i];
        u64 va = find_mapped_slice("/appFw.so", pg->file_off, CP_PAGE, 5u, 0, 0);
        g_checked++;
        out_s("AF_PAGE "); out_s(pg->name); out_s(" off="); out_hex(pg->file_off);
        if (!va) {
            out_s(" status=NOT_MAPPED\n");
            g_mismatches++;
            continue;
        }
        u8 dig[32];
        sha_buf((const u8 *)va, CP_PAGE, dig);
        int ok = mem_eq(dig, pg->sha256, 32);
        out_s(ok ? " status=OK\n" : " status=MISMATCH\n");
        if (!ok) g_mismatches++;
    }
    check_af_prol("MBX_CTOR",       DESQ_AF_MBX_CTOR_OFF,       DESQ_AF_PROL_MBX_CTOR);
    check_af_prol("MBX_DTOR",       DESQ_AF_MBX_DTOR_OFF,       DESQ_AF_PROL_MBX_DTOR);
    check_af_prol("VDF_SEND",       DESQ_AF_VDF_SEND_OFF,       DESQ_AF_PROL_VDF_SEND);
    check_af_prol("VDF_RECV",       DESQ_AF_VDF_RECV_OFF,       DESQ_AF_PROL_VDF_RECV);
    check_af_prol("GET_SEQ_MGR",    DESQ_AF_GET_SEQ_MGR_OFF,    DESQ_AF_PROL_GET_SEQ_MGR);
    check_af_prol("SEQ_DISP_UPD",   DESQ_AF_SEQ_DISP_UPD_OFF,   DESQ_AF_PROL_SEQ_DISP_UPD);
    check_af_prol("SEQ_IS_RUNNING", DESQ_AF_SEQ_IS_RUNNING_OFF, DESQ_AF_PROL_SEQ_IS_RUNNING);

    /* 3. Coprocessor 100% read-only probe */
    out_s("== coprocessor VDF de-squeeze read-only probe\n");
    if (!sencore_ready) {
        out_s("!! CP_SKIP reason=libsencore_not_verified\n");
        g_mismatches++;
        goto done;
    }

    u32 handle = 0;
    g_cp_phys = g_dmm_alloc(CP_PAGE, &handle);
    out_s("CP_DMM_BUF phys="); out_hex(g_cp_phys); out_s(" handle="); out_u64(handle); out_s("\n");
    if (!g_cp_phys || (g_cp_phys & 0x3FULL) != 0ULL || g_cp_phys < RAM_LO || (g_cp_phys + CP_PAGE) > RAM_HI) {
        out_s("!! CP_SKIP reason=bad_dmm_phys\n");
        if (handle) g_dmm_free(handle);
        g_mismatches++;
        goto done;
    }

    i64 fd = sys_open("/dev/mem", O_RDONLY_SYNC, 0);
    if (fd < 0) {
        out_s("!! CP_SKIP reason=devmem_open_err rc="); out_i64(fd); out_s("\n");
        g_dmm_free(handle);
        g_mismatches++;
        goto done;
    }

    u64 lead = g_cp_phys & 0xFFFULL;
    u64 maplen = (lead + CP_PAGE + 0xFFFULL) & ~0xFFFULL;
    i64 mapped = sys_mmap_ro(fd, maplen, g_cp_phys - lead);
    if (mapped == -1) {
        out_s("!! CP_SKIP reason=devmem_mmap_ro_failed\n");
        sys_close(fd);
        g_dmm_free(handle);
        g_mismatches++;
        goto done;
    }

    g_cp_buf = (const u8 *)mapped + lead;
    g_cp_cached_page = 0xFFFFFFFFU;
    g_cp_ok = 1;

    /* 3a. Verify 4 pure-code CP 4 KB pages */
    for (u32 i = 0; i < DESQ_CP_PAGE_COUNT && g_cp_ok; i++) {
        const struct desq_cp_page *pg = &DESQ_CP_PAGES[i];
        g_checked++;
        out_s("CP_PAGE "); out_s(pg->name); out_s(" va="); out_hex(pg->cp_va);
        if (!cp_read_page(pg->cp_va)) {
            out_s(" status=READ_ERR\n");
            g_mismatches++;
            break;
        }
        u8 dig[32];
        sha_buf(g_cp_buf, CP_PAGE, dig);
        int ok = mem_eq(dig, pg->sha256, 32);
        out_s(ok ? " status=OK\n" : " status=MISMATCH\n");
        if (!ok) g_mismatches++;
    }

    /* 3b. Read Open Gate lcdfill_v2 fit word (0x001F5F9C: 3=Stock 16:9, 0=OG 3:2) */
    if (g_cp_ok) {
        u8 fbuf[4];
        g_checked++;
        out_s("CP_FIT_169 va="); out_hex(DESQ_FIT_169_VA);
        if (!cp_read_bytes(DESQ_FIT_169_VA, fbuf, 4U)) {
            out_s(" status=READ_ERR\n");
            g_mismatches++;
        } else {
            u32 fv = rd_u32(fbuf);
            out_s(" val="); out_u64(fv);
            if (fv == DESQ_FIT_STOCK_VAL)   out_s(" mode=STOCK_16_9 status=OK\n");
            else if (fv == DESQ_FIT_OG_VAL) out_s(" mode=OPEN_GATE_3_2 status=OK\n");
            else                          { out_s(" mode=UNKNOWN status=MISMATCH\n"); g_mismatches++; }
        }
    }

    /* 3c. Read VdfInput master + LCD/EVF/HDMI singletons + DISP shadow */
    if (g_cp_ok) {
        u8 iv[4], mv[4], sh[16];
        g_checked++;
        out_s("CP_VDF_INPUT base="); out_hex(DESQ_VDF_INPUT_BASE);
        if (!cp_read_bytes(DESQ_VDF_INPUT_BASE, iv, 4U) ||
            !cp_read_bytes(DESQ_VDF_MASTER_VA, mv, 4U)) {
            out_s(" status=READ_ERR\n");
            g_mismatches++;
        } else {
            u32 vtbl = rd_u32(iv);
            int ok = (vtbl == DESQ_VDF_INPUT_VTBL);
            out_s(" vtbl="); out_hex(vtbl);
            out_s(" master={mode="); out_u64(mv[0]);
            out_s(",panel="); out_u64(mv[1]);
            out_s(",evf="); out_u64(mv[2]);
            out_s(",hdmi="); out_u64(mv[3]);
            out_s(ok ? "} status=OK\n" : "} status=VTBL_MISMATCH\n");
            if (!ok) g_mismatches++;
        }

        check_cp_dev("LCD",  DESQ_DEV_LCD_BASE,  DESQ_DEV_LCD_VTBL);
        check_cp_dev("EVF",  DESQ_DEV_EVF_BASE,  DESQ_DEV_EVF_VTBL);
        check_cp_dev("HDMI", DESQ_DEV_HDMI_BASE, DESQ_DEV_HDMI_VTBL);

        g_checked++;
        out_s("CP_DISP_SHADOW va="); out_hex(DESQ_DISP_SHADOW_VA);
        if (!cp_read_bytes(DESQ_DISP_SHADOW_VA, sh, 16U)) {
            out_s(" status=READ_ERR\n");
            g_mismatches++;
        } else {
            out_s(" {mode="); out_u64(rd_u32(sh + 0));
            out_s(",evf=");   out_u64(rd_u32(sh + 4));
            out_s(",panel="); out_u64(rd_u32(sh + 8));
            out_s(",hdmi=");  out_u64(rd_u32(sh + 12));
            out_s("} status=OK\n");
        }
    }

    /* 3d. Verify all 5 adjacent AF/TRK rect table guards + 4 target rect entries */
    if (g_cp_ok) {
        check_cp_guard("af_pre",   DESQ_GUARD_AF_PRE_VA,  DESQ_GUARD_PRE,  8U);
        check_cp_guard("af_mid",   DESQ_GUARD_AF_MID_VA,  DESQ_GUARD_MID,  24U);
        check_cp_guard("trk_pre",  DESQ_GUARD_TRK_PRE_VA, DESQ_GUARD_PRE,  8U);
        check_cp_guard("trk_mid",  DESQ_GUARD_TRK_MID_VA, DESQ_GUARD_MID,  24U);
        check_cp_guard("tbl_tail", DESQ_GUARD_TAIL_VA,    DESQ_GUARD_TAIL, 16U);

        check_cp_rect("AF_LCD",  DESQ_AF_LCD_VA,  0);
        check_cp_rect("TRK_LCD", DESQ_TRK_LCD_VA, 0);
        check_cp_rect("AF_EVF",  DESQ_AF_EVF_VA,  1);
        check_cp_rect("TRK_EVF", DESQ_TRK_EVF_VA, 1);
    }

    sys_munmap((void *)mapped, maplen);
    sys_close(fd);
    g_dmm_free(handle);

done:
    out_s("SUMMARY checked="); out_u64(g_checked);
    out_s(" mismatches="); out_u64(g_mismatches);
    out_s(" STATUS="); out_s(g_mismatches == 0U ? "READY" : "MISMATCH");
    out_s("\n");
    flush_result();
}
