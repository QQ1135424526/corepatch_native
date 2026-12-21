/*
 * corepatch - on-device dynamic DEX patcher for Android framework services.jar
 *
 * Usage: corepatch <input_services.jar> <output_services.jar>
 *
 * Scans every stored (uncompressed) classes*.dex in the input jar, finds the
 * package-manager signature-check methods and replaces their bytecode with
 * return stubs (same set as CorePatch's services.jar hooks). Recomputes DEX
 * checksum + SHA-1 signature and ZIP CRC32.
 *
 * Exit codes: 0 patched (output written), 2 already patched (no output), 1 error
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

/* ---------------- CRC32 ---------------- */
static uint32_t crc_table[256];
static void crc32_init(void) {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        crc_table[i] = c;
    }
}
static uint32_t crc32_buf(const uint8_t *buf, size_t len) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) c = crc_table[(c ^ buf[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

/* ---------------- Adler32 ---------------- */
static uint32_t adler32_buf(const uint8_t *buf, size_t len) {
    uint32_t a = 1, b = 0;
    const uint32_t MOD = 65521;
    size_t i = 0;
    while (i < len) {
        size_t chunk = len - i; if (chunk > 5552) chunk = 5552;
        for (size_t j = 0; j < chunk; j++) { a += buf[i + j]; b += a; }
        a %= MOD; b %= MOD; i += chunk;
    }
    return (b << 16) | a;
}

/* ---------------- SHA-1 ---------------- */
typedef struct { uint32_t h[5]; uint64_t len; uint8_t buf[64]; size_t n; } Sha1;
static uint32_t rol32(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }
static void sha1_block(Sha1 *s, const uint8_t *p) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++) w[i] = ((uint32_t)p[i*4] << 24) | ((uint32_t)p[i*4+1] << 16) | ((uint32_t)p[i*4+2] << 8) | p[i*4+3];
    for (int i = 16; i < 80; i++) w[i] = rol32(w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16], 1);
    uint32_t a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20) { f = (b & c) | ((~b) & d); k = 0x5A827999; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
        else { f = b ^ c ^ d; k = 0xCA62C1D6; }
        uint32_t t = rol32(a, 5) + f + e + k + w[i];
        e = d; d = c; c = rol32(b, 30); b = a; a = t;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e;
}
static void sha1_init(Sha1 *s) {
    s->h[0] = 0x67452301; s->h[1] = 0xEFCDAB89; s->h[2] = 0x98BADCFE; s->h[3] = 0x10325476; s->h[4] = 0xC3D2E1F0;
    s->len = 0; s->n = 0;
}
static void sha1_update(Sha1 *s, const uint8_t *p, size_t len) {
    s->len += len;
    while (len) {
        size_t take = 64 - s->n; if (take > len) take = len;
        memcpy(s->buf + s->n, p, take); s->n += take; p += take; len -= take;
        if (s->n == 64) { sha1_block(s, s->buf); s->n = 0; }
    }
}
static void sha1_final(Sha1 *s, uint8_t out[20]) {
    uint64_t bits = s->len * 8;
    uint8_t pad = 0x80;
    sha1_update(s, &pad, 1);
    uint8_t zero = 0;
    while (s->n != 56) sha1_update(s, &zero, 1);
    uint8_t lb[8];
    for (int i = 0; i < 8; i++) lb[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha1_update(s, lb, 8);
    for (int i = 0; i < 5; i++) {
        out[i*4] = (uint8_t)(s->h[i] >> 24); out[i*4+1] = (uint8_t)(s->h[i] >> 16);
        out[i*4+2] = (uint8_t)(s->h[i] >> 8); out[i*4+3] = (uint8_t)s->h[i];
    }
}
static void sha1_buf(const uint8_t *p, size_t len, uint8_t out[20]) {
    Sha1 s; sha1_init(&s); sha1_update(&s, p, len); sha1_final(&s, out);
}

/* ---------------- DEX helpers ---------------- */
static uint32_t uleb128(const uint8_t *p, const uint8_t **end) {
    uint32_t result = 0; int shift = 0;
    while (1) {
        uint8_t b = *p++;
        result |= (uint32_t)(b & 0x7F) << shift;
        if (!(b & 0x80)) break;
        shift += 7;
    }
    *end = p;
    return result;
}

typedef struct {
    uint8_t *data; size_t size;
    uint32_t str_size, str_off, type_size, type_off, proto_size, proto_off;
    uint32_t method_size, method_off, class_size, class_off;
} Dex;

static int dex_init(Dex *d, uint8_t *data, size_t size) {
    if (size < 0x70 || memcmp(data, "dex\n", 4) != 0) return -1;
    d->data = data; d->size = size;
    d->str_size = rd32(data + 0x38); d->str_off = rd32(data + 0x3C);
    d->type_size = rd32(data + 0x40); d->type_off = rd32(data + 0x44);
    d->proto_size = rd32(data + 0x48); d->proto_off = rd32(data + 0x4C);
    d->method_size = rd32(data + 0x58); d->method_off = rd32(data + 0x5C);
    d->class_size = rd32(data + 0x60); d->class_off = rd32(data + 0x64);
    if (d->str_off + d->str_size * 4 > size) return -1;
    if (d->type_off + d->type_size * 4 > size) return -1;
    if (d->proto_off + d->proto_size * 12 > size) return -1;
    if (d->method_off + d->method_size * 8 > size) return -1;
    if (d->class_off + d->class_size * 32 > size) return -1;
    return 0;
}

static const char *dex_string(const Dex *d, uint32_t idx) {
    if (idx >= d->str_size) return NULL;
    uint32_t off = rd32(d->data + d->str_off + idx * 4);
    if (off >= d->size) return NULL;
    const uint8_t *end; uleb128(d->data + off, &end);
    return (const char *)end;
}
static const char *dex_type(const Dex *d, uint32_t idx) {
    if (idx >= d->type_size) return NULL;
    uint32_t sidx = rd32(d->data + d->type_off + idx * 4);
    return dex_string(d, sidx);
}
static const char *dex_proto_ret(const Dex *d, uint32_t proto_idx) {
    if (proto_idx >= d->proto_size) return NULL;
    uint32_t rt = rd32(d->data + d->proto_off + proto_idx * 12 + 4);
    return dex_type(d, rt);
}
static const char *dex_method_name(const Dex *d, uint32_t midx) {
    if (midx >= d->method_size) return NULL;
    uint32_t nidx = rd32(d->data + d->method_off + midx * 8 + 4);
    return dex_string(d, nidx);
}
static const char *dex_method_ret(const Dex *d, uint32_t midx) {
    if (midx >= d->method_size) return NULL;
    uint32_t pidx = rd16(d->data + d->method_off + midx * 8 + 2);
    return dex_proto_ret(d, pidx);
}

/* ---------------- patch targets ---------------- */
enum stub_kind { STUB_VOID, STUB_FALSE, STUB_TRUE };
/* group: 1=签名验证核心(必需) 2=核心桩 3=扩展/旧版备用 */
typedef struct { const char *cls; const char *name; const char *ret; enum stub_kind kind; int group; int found; int already; } Target;

static Target targets[] = {
    /* === group 1: 签名验证/降级核心（必需命中至少一个） === */
    {"Lcom/android/server/pm/PackageManagerServiceUtils;", "verifySignatures", "Z", STUB_FALSE, 1, 0, 0},
    {"Lcom/android/server/pm/PackageManagerService;", "verifySignatures", "Z", STUB_FALSE, 1, 0, 0},
    /* === group 2: 核心桩（Android 14+ 主结构） === */
    {"Lcom/android/server/pm/PackageManagerServiceUtils;", "checkDowngrade", "V", STUB_VOID, 2, 0, 0},
    {"Lcom/android/server/pm/PackageManagerServiceUtils;", "canJoinSharedUserId", "Z", STUB_TRUE, 2, 0, 0},
    {"Lcom/android/server/pm/InstallPackageHelper;", "doesSignatureMatchForPermissions", "Z", STUB_TRUE, 2, 0, 0},
    {"Lcom/android/server/pm/ScanPackageUtils;", "assertMinSignatureSchemeIsValid", "V", STUB_VOID, 2, 0, 0},
    {"Lcom/android/server/pm/KeySetManagerService;", "checkUpgradeKeySetLocked", "Z", STUB_TRUE, 2, 0, 0},
    {"Lcom/android/server/pm/KeySetManagerService;", "shouldCheckUpgradeKeySetLocked", "Z", STUB_FALSE, 2, 0, 0},
    /* === group 3: 扩展/旧版备用（存在即打桩，无则跳过） === */
    {"Lcom/android/server/pm/PackageInstallerSession;", "shouldUseVerificationService", "Z", STUB_FALSE, 3, 0, 0},
    {"Lcom/android/server/pm/VerifyingSession;", "isAdbVerificationEnabled", "Z", STUB_FALSE, 3, 0, 0},
    {"Lcom/android/server/pm/VerificationParams;", "isVerificationEnabled", "Z", STUB_FALSE, 3, 0, 0},
    {"Lcom/android/server/pm/PackageManagerServiceImpl;", "verifyInstallFromShell", "V", STUB_VOID, 3, 0, 0},
    {"Lcom/android/server/pm/PackageManagerService;", "checkDowngrade", "V", STUB_VOID, 3, 0, 0},
    {"Lcom/android/server/pm/PackageManagerService;", "checkDowngrade", "Z", STUB_TRUE, 3, 0, 0},
    {"Lcom/android/server/pm/PackageManagerService;", "isVerificationEnabled", "Z", STUB_FALSE, 3, 0, 0},
    {"Lcom/android/server/pm/PackageManagerService;", "doesSignatureMatchForPermissions", "Z", STUB_TRUE, 3, 0, 0},
    /* Android 9-13 旧版备用路径（CorePatchForQ/R/S/T/U） */
    {"Lcom/android/server/pm/PackageManagerServiceUtils;", "isDowngradePermitted", "Z", STUB_TRUE, 3, 0, 0},
};
#define NTARGETS ((int)(sizeof(targets) / sizeof(targets[0])))

static int is_stub(const uint8_t *insns, uint32_t n, enum stub_kind kind) {
    uint32_t need = (kind == STUB_VOID) ? 1 : 2;
    if (n < need) return 0;
    uint16_t expect0 = (kind == STUB_VOID) ? 0x000e : (kind == STUB_TRUE ? 0x1012 : 0x0012);
    if (rd16(insns) != expect0) return 0;
    if (kind != STUB_VOID && rd16(insns + 2) != 0x000f) return 0;
    for (uint32_t i = need; i < n; i++) if (rd16(insns + i * 2) != 0x0000) return 0;
    return 1;
}

static int apply_stub(uint8_t *insns, uint32_t n, enum stub_kind kind) {
    uint32_t need = (kind == STUB_VOID) ? 1 : 2;
    if (n < need) return -1;
    if (kind == STUB_VOID) { wr16(insns, 0x000e); }
    else {
        wr16(insns, (kind == STUB_TRUE) ? 0x1012 : 0x0012);
        wr16(insns + 2, 0x000f);
    }
    for (uint32_t i = need; i < n; i++) wr16(insns + i * 2, 0x0000);
    return 0;
}

static int patch_dex(Dex *d, int *patched_any) {
    for (uint32_t ci = 0; ci < d->class_size; ci++) {
        const uint8_t *cd = d->data + d->class_off + ci * 32;
        uint32_t class_idx = rd32(cd);
        const char *cls = dex_type(d, class_idx);
        if (!cls) continue;
        int has_target = 0;
        for (int t = 0; t < NTARGETS; t++) if (strcmp(cls, targets[t].cls) == 0) { has_target = 1; break; }
        if (!has_target) continue;
        uint32_t cdata_off = rd32(cd + 24);
        if (!cdata_off || cdata_off >= d->size) continue;
        const uint8_t *p = d->data + cdata_off;
        const uint8_t *e;
        uint32_t sf = uleb128(p, &e); p = e;
        uint32_t inf = uleb128(p, &e); p = e;
        uint32_t dm = uleb128(p, &e); p = e;
        uint32_t vm = uleb128(p, &e); p = e;
        for (uint32_t i = 0; i < sf + inf; i++) { uleb128(p, &e); p = e; uleb128(p, &e); p = e; }
        for (int pass = 0; pass < 2; pass++) {
            uint32_t count = (pass == 0) ? dm : vm;
            uint32_t midx = 0;
            for (uint32_t i = 0; i < count; i++) {
                uint32_t diff = uleb128(p, &e); p = e;
                midx += diff;
                uleb128(p, &e); p = e; /* access_flags */
                uint32_t code_off = uleb128(p, &e); p = e;
                if (!code_off || code_off + 16 > d->size) continue;
                const char *name = dex_method_name(d, midx);
                if (!name) continue;
                for (int t = 0; t < NTARGETS; t++) {
                    if (strcmp(cls, targets[t].cls) != 0) continue;
                    if (strcmp(name, targets[t].name) != 0) continue;
                    const char *ret = dex_method_ret(d, midx);
                    if (!ret || strcmp(ret, targets[t].ret) != 0) continue;
                    uint8_t *ci_p = d->data + code_off;
                    uint32_t insns_size = rd32(ci_p + 12);
                    if (insns_size == 0 || code_off + 16 + (size_t)insns_size * 2 > d->size) continue;
                    uint8_t *insns = ci_p + 16;
                    targets[t].found++;
                    if (is_stub(insns, insns_size, targets[t].kind)) {
                        targets[t].already++;
                    } else {
                        if (apply_stub(insns, insns_size, targets[t].kind) == 0) *patched_any = 1;
                    }
                }
            }
        }
    }
    return 0;
}

static void dex_fix_header(uint8_t *data, size_t size) {
    uint32_t file_size = rd32(data + 0x20);
    if (file_size > size) file_size = (uint32_t)size;
    uint8_t sig[20];
    sha1_buf(data + 32, file_size - 32, sig);
    memcpy(data + 12, sig, 20);
    uint32_t ck = adler32_buf(data + 12, file_size - 12);
    wr32(data + 8, ck);
}

int main(int argc, char **argv) {
    if (argc != 3) { fprintf(stderr, "usage: %s <in_services.jar> <out_services.jar>\n", argv[0]); return 1; }
    crc32_init();

    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror("open input"); return 1; }
    fseek(f, 0, SEEK_END); long fsz = ftell(f); fseek(f, 0, SEEK_SET);
    if (fsz <= 0) { fclose(f); fprintf(stderr, "empty input\n"); return 1; }
    uint8_t *jar = malloc((size_t)fsz);
    if (!jar || fread(jar, 1, (size_t)fsz, f) != (size_t)fsz) { fclose(f); fprintf(stderr, "read input failed\n"); return 1; }
    fclose(f);
    size_t jsize = (size_t)fsz;

    /* locate EOCD */
    size_t eocd = (size_t)-1;
    size_t minpos = (jsize > 65557) ? jsize - 65557 : 0;
    for (size_t i = jsize - 22; ; i--) {
        if (rd32(jar + i) == 0x06054b50u) { eocd = i; break; }
        if (i == minpos) break;
    }
    if (eocd == (size_t)-1) { fprintf(stderr, "not a zip (no EOCD)\n"); return 1; }
    uint32_t cd_off = rd32(jar + eocd + 16);
    uint32_t cd_size = rd32(jar + eocd + 12);
    uint16_t entries = rd16(jar + eocd + 10);
    if ((size_t)cd_off + cd_size > jsize) { fprintf(stderr, "bad central directory\n"); return 1; }

    int patched_any = 0;
    int dex_count = 0;
    size_t p = cd_off;
    for (uint16_t i = 0; i < entries; i++) {
        if (p + 46 > jsize || rd32(jar + p) != 0x02014b50u) break;
        uint16_t method = rd16(jar + p + 10);
        uint32_t comp_size = rd32(jar + p + 20);
        uint32_t uncomp_size = rd32(jar + p + 24);
        uint16_t nlen = rd16(jar + p + 28);
        uint16_t elen = rd16(jar + p + 30);
        uint16_t clen = rd16(jar + p + 32);
        uint32_t lhoff = rd32(jar + p + 42);
        const char *name = (const char *)(jar + p + 46);
        size_t name_len = nlen;
        size_t next = p + 46 + nlen + elen + clen;
        int is_dex = (name_len >= 4 && memcmp(name + name_len - 4, ".dex", 4) == 0);
        if (is_dex) {
            if (method != 0) { fprintf(stderr, "skip compressed dex entry %.*s (unsupported)\n", (int)name_len, name); p = next; continue; }
            if (lhoff + 30 > jsize) { p = next; continue; }
            uint16_t lnlen = rd16(jar + lhoff + 26);
            uint16_t lelen = rd16(jar + lhoff + 28);
            size_t data_off = (size_t)lhoff + 30 + lnlen + lelen;
            if (data_off + comp_size > jsize || comp_size != uncomp_size) { p = next; continue; }
            Dex d;
            if (dex_init(&d, jar + data_off, comp_size) != 0) { p = next; continue; }
            dex_count++;
            int before = patched_any;
            patch_dex(&d, &patched_any);
            if (patched_any != before) {
                dex_fix_header(jar + data_off, comp_size);
                uint32_t crc = crc32_buf(jar + data_off, comp_size);
                wr32(jar + lhoff + 14, crc);
                wr32(jar + p + 16, crc);
            }
        }
        p = next;
    }

    int total_found = 0, total_already = 0;
    for (int t = 0; t < NTARGETS; t++) {
        printf("[G%d] %-46s %-36s found=%d already=%d\n", targets[t].group, targets[t].cls, targets[t].name, targets[t].found, targets[t].already);
        total_found += targets[t].found;
        total_already += targets[t].already;
    }
    printf("dex_entries=%d targets_found=%d already=%d patched=%d\n", dex_count, total_found, total_already, patched_any);

    {
        int sig_found = 0;
        for (int t = 0; t < NTARGETS; t++) if (targets[t].group == 1 && targets[t].found > 0) sig_found = 1;
        if (!sig_found) {
            fprintf(stderr, "no required signature-verification method found - unsupported system\n");
            free(jar);
            return 1;
        }
    }
    /* 若 7 个核心目标全部已是桩（ROM 内置核心破解），直接 no-op，
       不再为补充扩展桩而替换系统 jar（避免动已破解的 ROM）。 */
    {
        int core_seen = 0, core_ok = 0;
        for (int t = 0; t < NTARGETS; t++) {
            if (targets[t].group <= 2 && targets[t].found > 0) {
                core_seen++;
                if (targets[t].already == targets[t].found) core_ok++;
            }
        }
        if (core_seen > 0 && core_seen == core_ok) {
            fprintf(stderr, "core targets already patched by ROM - no-op\n");
            free(jar);
            return 2;
        }
    }
    if (!patched_any) {
        free(jar);
        return 2; /* already patched */
    }
    FILE *o = fopen(argv[2], "wb");
    if (!o) { perror("open output"); free(jar); return 1; }
    size_t wr = fwrite(jar, 1, jsize, o);
    fclose(o);
    free(jar);
    if (wr != jsize) { fprintf(stderr, "write output failed\n"); return 1; }
    return 0;
}
