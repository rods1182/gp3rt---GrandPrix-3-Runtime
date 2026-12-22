#include <math.h>
/* GP3 (1.13 and 2000) executable patches shared by the Windows ddraw.dll and the Linux build. */
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "gamepatch.h"
#ifdef GP3_WIN
#include "win/win32.h"
#include "ddraw_int.h"
#else
#include "rt.h"
#endif
/* Hor+ field of view (same idea as WidePrix3 by "hatcher the patcher", which scales GP3's zoom by
   (4/3)/aspect). GP3 derives its focal length from the screen WIDTH (0x568164 = W*16384/640), so a
   wider screen just crops top and bottom. The stub replaces that store at 0x4082fb with a scale based
   on min(W, H*4/3), so every view (cockpit, TV cameras, any zoom) keeps the 4:3 vertical view and
   the sides grow. 4:3 and 5:4 modes are unchanged. g_ws_div = 1920 * 100 / fov_percent. */
/* GP3 1.13 and GP3 2000: the same code at different addresses (found by matching the
   machine code around each 1.13 site, with address fields masked; tools/xmatch.py). */
static const gp3_addrs_t g_builds[] = {
    { "GP3 1.13", 0x4082fb, { 0x89, 0x0d, 0x64, 0x81, 0x56, 0x00 }, 0x568164, 0xb2415c, 0xc64a80, { 0x5148da, 0x515953 }, 0 },
    { "GP3 2000", 0x490944, { 0x89, 0x0d, 0x30, 0xb8, 0x8d, 0x00 }, 0x8db830, 0x7ea18a, 0x579c48, { 0x44779a, 0x4487e3 }, 0x52ac50 - 0x4d5a5c },
};
static int g_addrs_done; static const gp3_addrs_t *g_addrs_cur;
void gp3_addrs_reset(void) { g_addrs_done = 0; g_addrs_cur = NULL; }   /* Linux: asked before Gp3.exe was loaded */
const gp3_addrs_t *gp3_addrs(void) {
    #define done g_addrs_done
    #define cur g_addrs_cur
    if (done) return cur;
    done = 1;
    for (unsigned i = 0; i < sizeof g_builds / sizeof g_builds[0]; i++) {
        const uint8_t *p = (const uint8_t *)(uintptr_t)g_builds[i].fov_site;
        /* both sites lie inside the .text section of either build (always mapped) */
        if (!memcmp(p, g_builds[i].fov_orig, 6)) { cur = &g_builds[i]; break; }
    }
    LOG("game build: %s", cur ? cur->name : "unknown (widescreen and optimisations off)");
    return cur;
    #undef done
    #undef cur
}
__attribute__((used)) uint32_t g_ws_div __asm__("gp3_ws_div") = 1920;
__attribute__((used)) uint32_t g_ws_hptr __asm__("gp3_ws_hptr") = 0;
__attribute__((used)) uint32_t g_ws_xptr __asm__("gp3_ws_xptr") = 0;
__attribute__((naked)) static void ws_fov_stub(void) {
    __asm__ volatile(
        "push %eax\n push %edx\n push %ebx\n"
        "mov gp3_ws_hptr, %eax\n mov (%eax), %eax\n"
        "shl $16, %eax\n xor %edx, %edx\n mov gp3_ws_div, %ebx\n div %ebx\n"
        "cmp %ecx, %eax\n jb 1f\n mov %ecx, %eax\n"
        "1: mov gp3_ws_xptr, %ebx\n mov %eax, (%ebx)\n"
        "pop %ebx\n pop %edx\n pop %eax\n ret\n");
}
void gp3_hor_plus(int fov_pct) {
    const gp3_addrs_t *A = gp3_addrs();
    if (!A) { LOG("widescreen: unknown Gp3.exe build, Hor+ not applied"); return; }
    uint8_t *site = (uint8_t *)(uintptr_t)A->fov_site;
    g_ws_hptr = A->height; g_ws_xptr = A->xscale;
    if (fov_pct < 50) fov_pct = 50; if (fov_pct > 200) fov_pct = 200;
    g_ws_div = (uint32_t)(1920 * 100 / fov_pct);
    uint8_t p[6]; p[0] = 0xe8; int32_t rel = (int32_t)((uintptr_t)ws_fov_stub - (uintptr_t)(site + 5));
    memcpy(p + 1, &rel, 4); p[5] = 0x90;
    plat_patch_code(site, p, 6);
    LOG("widescreen: Hor+ field of view enabled (fov %d%%)", fov_pct);
}

void gp3_widen_modes(int w, int h) {
    const gp3_addrs_t *A = gp3_addrs();
    if (!A) { LOG("widescreen: unknown Gp3.exe build, resolution table not changed"); return; }
    uint32_t *t = (uint32_t *)(uintptr_t)A->res_table;
    if (plat_make_writable(t, 30 * 36)) return;
    int n = 0;
    for (int i = 0; i < 30; i++) {
        uint32_t *e = t + i * 9;
        if (e[0] == 1280 && e[1] == 1024) { e[0] = (uint32_t)w; e[1] = (uint32_t)h; n++; }
    }
    LOG("widescreen: %d resolution entries 1280x1024 -> %dx%d", n, w, h);
    extern void ddraw_add_mode(int w, int h); ddraw_add_mode(w, h);
}

/* GP3 1.13 language file (ldata\*.str): the game indexes 0xa70 strings, but the .str files that
   ship with it (and the community translations) hold about 0x9e8. The scan runs past the end of
   the file's buffer. Normally the heap behind it holds zeros (empty strings) and nothing shows;
   under GPxPatch's "Debug mode" Windows uses its debug heap, which is filled with non-zero
   patterns, and the scan runs off the heap: the game crashes before the menu (gp3.exe+0x105cc5).
   The buffer is allocated 16 KB larger and zeroed, so the missing strings are always empty. */
__attribute__((used)) uint32_t g_st_alloc __asm__("gp3_st_alloc") = 0;
__attribute__((naked)) static void st_alloc_stub(void) {
    __asm__ volatile(
        "push %edx\n add $0x4000, %edx\n call *gp3_st_alloc\n pop %edx\n"
        "test %eax, %eax\n jz 1f\n"
        "push %edi\n push %ecx\n push %eax\n"
        "mov %eax, %edi\n lea 0x4000(%edx), %ecx\n xor %eax, %eax\n cld\n rep stosb\n"
        "pop %eax\n pop %ecx\n pop %edi\n"
        "1: ret\n");
}
void gp3_fix_string_table(void) {
    const gp3_addrs_t *A = gp3_addrs();
    if (!A || A->fov_site != 0x4082fb) return;                    /* GP3 1.13 only */
    static const uint8_t want[] = { 0x8b, 0xd0, 0xb8, 0x73, 0x00, 0x00, 0x00, 0xe8, 0xa4, 0x5d, 0xfe, 0xff };
    uint8_t *site = (uint8_t *)(uintptr_t)0x50554e;
    if (memcmp(site, want, sizeof want)) { LOG("language file guard: code differs, not applied"); return; }
    g_st_alloc = 0x4eb2fe;
    uint8_t p[5]; p[0] = 0xe8; int32_t rel = (int32_t)((uintptr_t)st_alloc_stub - (uintptr_t)(site + 7 + 5));
    memcpy(p + 1, &rel, 4);
    if (plat_patch_code(site + 7, p, 5) == 0) LOG("language file guard: on (safe with short .str files and GPxPatch debug mode)");
}

/* 3D edge limit (GP3 1.13 and GP3 2000). Every frame the renderer gives each visible polygon edge a
   slot in a table of 2999 entries, backed by a 100 KB work area. Heavy tracks (many trees and
   objects, e.g. the 1998 "Belini" tracks) plus a far TV camera over many cars run past both: the
   edges that do not fit are marked "off" but keep the slot number from an earlier frame. The car
   bodies vanish (only the wheels remain), stray grey polygons appear, and when the stale slot points
   at reused data the game crashes (GP3 2000: gp3.exe+0x69480).
   Fix: the table and the work area move to bigger arrays here (16000 edges, 2 MB), and an edge that
   still does not fit gets a valid slot (the last one used this frame), so it can never crash. */
#define EDGE_CAP 16000
#define EDGE_POOL (2u << 20)
static uint32_t g_edge_tab[EDGE_CAP + 1];
static uint32_t g_edge_pool[EDGE_POOL / 4 + 64];
static uint32_t g_dummy_vtx[16], g_dummy_edge[8];
__attribute__((used)) uint32_t g_edge_cntp __asm__("gp3_edge_cntp") = 0;
__attribute__((used)) uint32_t g_edge_over __asm__("gp3_edge_over") = 0;
__attribute__((naked)) static void edge_over_stub(void) {
    __asm__ volatile(
        "movw $0x8080, (%edi)\n"
        "mov gp3_edge_cntp, %eax\n mov (%eax), %edx\n"
        "dec %edx\n jns 1f\n mov $" "16000" ", %edx\n"
        "1: mov %dx, 2(%edi)\n"
        "incl gp3_edge_over\n"
        "testl $0x3fff, gp3_edge_over\n jz 2f\n cmpl $1, gp3_edge_over\n jne 3f\n"
        "2: call gp3_edge_note\n"
        "3: popa\n ret\n");
}
__attribute__((used)) void edge_note(void) __asm__("gp3_edge_note");
__attribute__((used)) void edge_note(void) { LOG("3D edge limit: still too many edges in a frame (%u so far; drawn safely, no crash)", g_edge_over); }
static int text_range(uint8_t **lo, uint8_t **hi) {
    uint8_t *b = (uint8_t *)(uintptr_t)0x400000;
    if (b[0] != 'M' || b[1] != 'Z') return -1;
    uint8_t *pe = b + *(uint32_t *)(b + 0x3c);
    uint16_t ns = *(uint16_t *)(pe + 6), oh = *(uint16_t *)(pe + 20);
    uint8_t *s = pe + 24 + oh;
    for (int i = 0; i < ns; i++, s += 40)
        if (!memcmp(s, ".text", 6)) { *lo = b + *(uint32_t *)(s + 12); *hi = *lo + *(uint32_t *)(s + 8); return 0; }
    return -1;
}
uint32_t gp3_edge_overflows(void) { return g_edge_over; }
/* Resolutions over 1200 lines (2560x1440, 3840x2160): the 3D engine keeps one 0x70-byte entry per
   screen line in a static table sized for about 1200 lines (GP3 1.13 0x7e574c..0x8064c4). A taller
   mode writes past its end, over the engine's variables, and the game closes as the race starts.
   The table is moved to a bigger one of ours: it is found by the routine that fills it (the same
   code in both builds), and every use of its address in the code (27 in both builds, all
   "add/sub reg, table" or "mov reg, table") is changed. Any other use of the address = not done. */
#define LINE_ENTRY 0x70
#define LINE_CAP 4400                                   /* 8K height (4320) and some room */
static uint8_t g_line_tab[LINE_CAP * LINE_ENTRY];
static int g_line_fixed;
/* Three more per-line arrays of the 3D engine, each with room for about 1200 lines, sit just
   before the clipping tables (GP3 1.13: bytes at 0x809ad8 and 0x809f8c, words at 0x80a544;
   GP3 2000: 0xb858d8, 0xb85d8c, 0xb86344). Above 1200 lines they overwrote the clipping
   pointers and the game closed at the start of the race (gp3.exe+0x4842b, FlaGamer, 2160 lines).
   They are found by the code that uses all three and moved too. */
static uint8_t g_line_a[LINE_CAP + 8], g_line_b[LINE_CAP + 8];
static uint16_t g_line_c[LINE_CAP + 8];
static int line_arrays(uint8_t *lo, uint8_t *hi, uint8_t **site, uint32_t *val, int max) {
    uint8_t *f = NULL;
    for (uint8_t *p = lo; p + 0x5c <= hi && !f; p++)
        if (p[0] == 0xf6 && p[1] == 0x05 && p[6] == 0xff && p[7] == 0x74 && p[8] == 0x51 && p[9] == 0xf6 && p[10] == 0x05 && p[15] == 0xff
            && p[16] == 0x74 && p[17] == 0x40 && p[18] == 0x80 && p[19] == 0xba && p[24] == 0xff && p[0x28] == 0x80 && p[0x29] == 0xba
            && p[0x52] == 0x66 && p[0x53] == 0x01 && p[0x54] == 0x0c && p[0x55] == 0x55)
            f = p;
    if (!f) return -1;
    uint32_t A = *(uint32_t *)(f + 0x2a), B = *(uint32_t *)(f + 0x14), C = *(uint32_t *)(f + 0x56);
    if (B <= A || C <= B || C - A > 0x1000) return -1;
    const uint32_t from[4] = { A, A - 1, B, C };
    const uint32_t to[4] = { (uint32_t)(uintptr_t)g_line_a, (uint32_t)(uintptr_t)g_line_a - 1, (uint32_t)(uintptr_t)g_line_b, (uint32_t)(uintptr_t)g_line_c };
    const int want[4] = { 10, 7, 4, 3 };
    int n = 0;
    for (int k = 0; k < 4; k++) {
        int c = 0;
        for (uint8_t *p = lo + 3; p + 4 <= hi; p++)
            if (*(uint32_t *)p == from[k]) { if (n < max) { site[n] = p; val[n] = to[k]; } n++; c++; }
        if (c != want[k]) return -2 - k;
    }
    return n;
}
/* And the polygon edge lists: left and right x of each screen line, two word arrays that grow
   down from an end address by 2*(lines+1) bytes (GP3 1.13: ends 0x97d0c4 and 0x97da2a, 2406
   bytes apart; GP3 2000: 0x643098 and 0x6439fe). Above 1202 lines the right list runs into the
   left one, and the left one into the track data below it. Both are found by the routine that
   hands them out ("inc esi; neg esi; mov ebx,esi; lea esi,[esi*2+L]; lea ebx,[ebx*2+R]") and every
   use of the two end addresses (30 and 31 in both builds: lea, add reg and one mov edi) is
   changed to the end of a 4400-line list of ours.
   The word at each end address is not part of the list but its end mark: 0x8000 in the game's
   data. When a polygon touches a screen side, the game uses these two lists as that side's edge
   (left: x = 0, right: x = width), starting at the line the edge must end on so that the walk meets
   the end mark there and goes on with the polygon's next real edge. Our lists must carry the same
   mark, or the walk never stops and the side stays the screen edge down to the polygon's bottom:
   on a wet track the game then copies its reflection rows far outside the road and the raw mirrored
   scenery shows through (1440p/4K, corners where the road crosses the screen side). */
#define SPAN_N (LINE_CAP + 16)
static uint16_t g_span_l[SPAN_N], g_span_r[SPAN_N];
static uint32_t g_span_old[2];   /* the game's own end addresses */
static int span_lists(uint8_t *lo, uint8_t *hi, uint8_t **site, uint32_t *val, int max) {
    static const uint8_t pat[] = { 0x46, 0xf7, 0xde, 0x8b, 0xde, 0x8d, 0x34, 0x75 };
    uint8_t *f = NULL;
    for (uint8_t *p = lo; p + 19 <= hi && !f; p++)
        if (!memcmp(p, pat, sizeof pat) && p[12] == 0x8d && p[13] == 0x1c && p[14] == 0x5d) f = p;
    if (!f) return -1;
    uint32_t L = *(uint32_t *)(f + 8), R = *(uint32_t *)(f + 15);
    if (R <= L || R - L != 2406) return -1;
    g_span_old[0] = L; g_span_old[1] = R;
    /* the ends sit 8 words below the top of our lists: room for a write at the end address */
    const uint32_t from[2] = { L, R };
    const uint32_t to[2] = { (uint32_t)(uintptr_t)&g_span_l[SPAN_N - 8], (uint32_t)(uintptr_t)&g_span_r[SPAN_N - 8] };
    const int want[2] = { 30, 31 };
    int n = 0;
    for (int k = 0; k < 2; k++) {
        int c = 0;
        for (uint8_t *p = lo + 3; p + 4 <= hi; p++) {
            if (*(uint32_t *)p != from[k]) continue;
            uint8_t a = p[-2], b = p[-1];
            int ok = (a == 0x34 && b == 0x75) || (a == 0x1c && b == 0x5d)          /* lea esi/ebx,[reg*2+X] */
                  || (a == 0x81 && (b == 0xc6 || b == 0xc3)) || b == 0xbf;          /* add esi/ebx,X; mov edi,X */
            if (!ok) return -10 - k;
            if (n < max) { site[n] = p; val[n] = to[k]; }
            n++; c++;
        }
        if (c != want[k]) return -2 - k;
    }
    return n;
}

/* asphalt probe: a snapshot of the game's memory (its whole image) and of the tables moved here,
 * so the state behind a glitch can be studied offline. Format: "GP3RTMEM", count, then for each
 * block: name[16], address, size, bytes. */
int gp3_probe_snapshot(const char *path) {
    FILE *f = fopen(path, "wb"); if (!f) return -1;
    const uint8_t *b = (const uint8_t *)(uintptr_t)0x400000;
    uint32_t lf = *(const uint32_t *)(b + 0x3c), size = *(const uint32_t *)(b + lf + 0x50);
    struct { const char *n; const void *p; uint32_t sz; } blk[] = {
        { "gp3image", b, size }, { "line_tab", g_line_tab, sizeof g_line_tab }, { "line_a", g_line_a, sizeof g_line_a },
        { "line_b", g_line_b, sizeof g_line_b }, { "line_c", g_line_c, sizeof g_line_c }, { "span_l", g_span_l, sizeof g_span_l },
        { "span_r", g_span_r, sizeof g_span_r }, { "edge_tab", g_edge_tab, sizeof g_edge_tab }, { "edge_pool", g_edge_pool, sizeof g_edge_pool } };
    uint32_t n = sizeof blk / sizeof blk[0];
    fwrite("GP3RTMEM", 8, 1, f); fwrite(&n, 4, 1, f);
    for (uint32_t i = 0; i < n; i++) {
        char nm[16] = { 0 }; strncpy(nm, blk[i].n, 15);
        uint32_t a = (uint32_t)(uintptr_t)blk[i].p;
        fwrite(nm, 16, 1, f); fwrite(&a, 4, 1, f); fwrite(&blk[i].sz, 4, 1, f); fwrite(blk[i].p, 1, blk[i].sz, f);
    }
    long at = ftell(f); fclose(f);
    return at > (long)size ? 0 : -1;
}
/* a line about the game for the probe's log: mode, the reflections setting (GP3 1.13 only) */
int gp3_probe_game_info(char *out, int n) {
    const uint8_t *k = (const uint8_t *)(uintptr_t)0x445214;
    static const uint8_t want[] = { 0x83, 0x3d, 0xa8, 0x17, 0xc9, 0x00, 0x01 };
    if (!memcmp(k, want, sizeof want)) {
        int w = *(const int *)(uintptr_t)0x568098, h = *(const int *)(uintptr_t)0x56809c;
        return snprintf(out, n, "jogo: GP3 1.13, modo %dx%d, reflections (cards.txt) = %d, tabelas para telas altas: %s",
                        w, h, *(const int *)(uintptr_t)0xc917a8, g_line_fixed ? "sim" : "nao");
    }
    return snprintf(out, n, "jogo: nao e o GP3 1.13 (GP3 2000?), tabelas para telas altas: %s", g_line_fixed ? "sim" : "nao");
}
int gp3_fix_line_table(int lines) {
    if (g_line_fixed) return 1;
    uint8_t *lo, *hi;
    if (lines > LINE_CAP - 8) { LOG("tall resolutions: %d lines is more than %d, not supported", lines, LINE_CAP - 8); return 0; }
    if (!gp3_addrs() || text_range(&lo, &hi)) { LOG("tall resolutions: unknown Gp3.exe build, not changed"); return 0; }
    /* mov ecx,[height]; mov edi,TABLE; mov eax,0; mov edx,[width] */
    uint32_t T = 0;
    for (uint8_t *p = lo; p + 22 <= hi && !T; p++)
        if (p[0] == 0x8b && p[1] == 0x0d && p[6] == 0xbf && p[11] == 0xb8 && !*(uint32_t *)(p + 12) && p[16] == 0x8b && p[17] == 0x15
            && *(uint32_t *)(p + 18) + 4 == *(uint32_t *)(p + 2))
            T = *(uint32_t *)(p + 7);
    if (!T) { LOG("tall resolutions: line table not found, not changed"); return 0; }
    enum { MAXS = 64 };
    uint8_t *site[MAXS]; int n = 0, other = 0;
    for (uint8_t *p = lo + 2; p + 4 <= hi; p++) {
        if (*(uint32_t *)p != T) continue;
        uint8_t a = p[-2], b = p[-1];
        if (b == 0x05 || (b >= 0xb8 && b <= 0xbf) || (a == 0x81 && ((b & 0xf8) == 0xc0 || (b & 0xf8) == 0xe8))) { if (n < MAXS) site[n] = p; n++; }
        else other++;
    }
    if (n != 27 || other) { LOG("tall resolutions: unexpected code (%d uses of the line table, %d others), not changed", n, other); return 0; }
    static uint8_t *asite[32]; static uint32_t aval[32];
    int na = line_arrays(lo, hi, asite, aval, 32);
    if (na != 24) { LOG("tall resolutions: the other per-line arrays were not found (%d), not changed", na); return 0; }
    static uint8_t *ssite[72]; static uint32_t sval[72];
    int ns = span_lists(lo, hi, ssite, sval, 72);
    if (ns != 61) { LOG("tall resolutions: the polygon edge lists were not found (%d), not changed", ns); return 0; }
    uint32_t nT = (uint32_t)(uintptr_t)g_line_tab;
    for (int i = 0; i < n; i++) plat_patch_code(site[i], &nT, 4);
    for (int i = 0; i < na; i++) plat_patch_code(asite[i], &aval[i], 4);
    /* the end marks, copied from the game's data before any code can use the new lists */
    g_span_l[SPAN_N - 8] = *(const uint16_t *)(uintptr_t)g_span_old[0];
    g_span_r[SPAN_N - 8] = *(const uint16_t *)(uintptr_t)g_span_old[1];
    for (int i = 0; i < ns; i++) plat_patch_code(ssite[i], &sval[i], 4);
    g_line_fixed = 1;
    LOG("tall resolutions: line table 0x%x, 3 per-line arrays and the 2 polygon edge lists moved to %d-line ones (%d + %d + %d uses changed, end marks %04x/%04x); %d lines are fine", T, LINE_CAP, n, na, ns, g_span_l[SPAN_N - 8], g_span_r[SPAN_N - 8], lines);
    return 1;
}
/* the game's tallest mode is the widened 1280x1024 entry: above 1200 lines it needs the table fix,
   else it is lowered to 1080 lines (same shape) instead of the game closing */
void gp3_wide_mode_lines(int *w, int *h, int fix) {
    if (*h <= 1200) return;
    if (fix && gp3_fix_line_table(*h)) return;
    int ow = *w, oh = *h;
    *w = (int)((long long)ow * 1080 / oh) & ~1; *h = 1080;
    LOG("widescreen: %dx%d has more than 1200 lines (%s): using %dx%d", ow, oh, fix ? "the line table could not be moved" : "tall_res_fix=0", *w, *h);
}
void gp3_raise_edge_limit(void) {
    uint8_t *lo, *hi;
    if (!gp3_addrs() || text_range(&lo, &hi)) { LOG("3D edge limit: unknown Gp3.exe build, not changed"); return; }
    /* the edge allocator: same code in both builds, addresses masked */
    static const uint8_t pat[] = { 0x60,0x8b,0xf8,0xa1, 0,0,0,0, 0x3d, 0,0,0,0, 0x72,0x15, 0xc6,0x05, 0,0,0,0, 0xff, 0x3d, 0,0,0,0,
        0x72,0x07, 0x66,0xc7,0x07,0x80,0x80, 0x61, 0xc3, 0x89,0x08, 0x89,0x50,0x04, 0x66,0x89,0x58,0x08, 0x66,0xc7,0x40,0x0c,0x00,0x00,
        0x8b,0xf1, 0x8b,0xda, 0x8b,0x15, 0,0,0,0, 0x81,0xfa,0xb7,0x0b,0x00,0x00, 0x7d,0xd8, 0x89,0x04,0x95, 0,0,0,0, 0x66,0x89,0x57,0x02 };
    static const uint8_t wild[][2] = { {4,4},{9,4},{17,4},{23,4},{57,4},{72,4} };
    uint8_t *f = NULL;
    for (uint8_t *p = lo; p + sizeof pat <= hi && !f; p++) {
        if (p[0] != 0x60 || p[1] != 0x8b || p[2] != 0xf8) continue;
        int ok = 1;
        for (unsigned i = 0; i < sizeof pat && ok; i++) {
            int w = 0; for (unsigned k = 0; k < 6; k++) if (i >= wild[k][0] && i < (unsigned)(wild[k][0] + wild[k][1])) w = 1;
            if (!w && p[i] != pat[i]) ok = 0;
        }
        if (ok) f = p;
    }
    if (!f) { LOG("3D edge limit: allocator not found, not changed"); return; }
    uint32_t P = *(uint32_t *)(f + 4), S = *(uint32_t *)(f + 9), H = *(uint32_t *)(f + 23);
    uint32_t C = *(uint32_t *)(f + 57), T = *(uint32_t *)(f + 72);
    /* collect every site first: "[reg*4 + table]" and "mov dword [pool_ptr], base" */
    enum { MAXS = 256 };
    static uint8_t *tab_sites[MAXS], *pool_sites[16];
    int nt = 0, np = 0; uint32_t base = 0;
    for (uint8_t *p = lo + 2; p + 4 <= hi; p++) {
        uint32_t v = *(uint32_t *)p;
        if (v == T && (p[-2] & 0xc7) == 0x04 && (p[-1] & 0xc7) == 0x85) { if (nt < MAXS) tab_sites[nt] = p; nt++; }
        if (v == P && p[-2] == 0xc7 && p[-1] == 0x05 && p + 8 <= hi) {
            uint32_t b = *(uint32_t *)(p + 4);
            if (!base) base = b;
            if (b == base) { if (np < 16) pool_sites[np] = p + 4; np++; }
        }
    }
    if (nt != 110 || np != 5 || !base || H <= S || S <= base) {
        LOG("3D edge limit: unexpected code (%d table uses, %d resets), not changed", nt, np); return;
    }
    uint32_t nT = (uint32_t)(uintptr_t)g_edge_tab, nB = (uint32_t)(uintptr_t)g_edge_pool;
    uint32_t nH = nB + EDGE_POOL, nS = nH - (H - S);
    for (int i = 0; i < nt; i++) plat_patch_code(tab_sites[i], &nT, 4);
    for (int i = 0; i < np; i++) plat_patch_code(pool_sites[i], &nB, 4);
    plat_patch_code(f + 9, &nS, 4);
    plat_patch_code(f + 23, &nH, 4);
    uint32_t cap = EDGE_CAP;
#ifndef GP3_WIN
    { const char *e = getenv("GP3_EDGE_CAP"); if (e && atoi(e) > 0 && atoi(e) < EDGE_CAP) cap = (uint32_t)atoi(e); }   /* testing */
#endif
    plat_patch_code(f + 63, &cap, 4);
    /* a free slot after the last: points at a harmless dummy edge (used only if nothing fit yet) */
    g_dummy_edge[0] = g_dummy_edge[1] = (uint32_t)(uintptr_t)g_dummy_vtx;
    g_edge_tab[EDGE_CAP] = (uint32_t)(uintptr_t)g_dummy_edge;
    g_edge_cntp = C;
    uint8_t j[7]; j[0] = 0xe9; int32_t rel = (int32_t)((uintptr_t)edge_over_stub - (uintptr_t)(f + 29 + 5));
    memcpy(j + 1, &rel, 4); j[5] = 0x90; j[6] = 0x90;
    plat_patch_code(f + 29, j, 7);
    /* the pool pointer may already hold the old base (set while loading): start from the new one */
    *(uint32_t *)(uintptr_t)P = nB; *(uint32_t *)(uintptr_t)C = 0;
    LOG("3D edge limit: 2999 -> %u edges, work area %u KB -> %u KB (allocator at %p)", cap, (H - base) >> 10, EDGE_POOL >> 10, (void *)f);
}

/* GP3 2000 sound: a lock that is not a lock. The 3D sound manager keeps its buffers in a table
   that two threads use at the same time: the game thread (starting and stopping sounds) and the
   multimedia-timer thread (updating pitch and volume of every playing sound, gp3_2000.exe+0x13d3b0).
   They guard it with a byte flag that each side tests and then sets in two separate steps, and the
   game thread gives up after a few microseconds of waiting and carries on anyway. On one 2000-era
   processor core the two threads almost never met; on today's multi-core processors they do now
   and then: the game thread frees a sound while the timer thread is using it, and the game closes
   with an access violation at gp3_2000.exe+0x13d49b - typically after 20-40 minutes of a long race.
   Both sides now take the flag in one atomic step, and the game thread really waits for it. */
static uint32_t g_snd_waits, g_snd_timeouts;
#ifdef GP3_WIN
static void snd_yield(int i) { Sleep(i < 200 ? 0 : 1); }
#else
#include <sched.h>
#include <time.h>
static void snd_yield(int i) { if (i < 200) sched_yield(); else { struct timespec ts = { 0, 1000000 }; nanosleep(&ts, NULL); } }
#endif
__attribute__((used)) int gp3_snd_lock(volatile uint8_t *f) __asm__("gp3_snd_lock");
__attribute__((used)) int gp3_snd_lock(volatile uint8_t *f) {
    for (int i = 0; i < 260; i++) {   /* about 60 ms at most, then the game's own "busy" answer */
        if (__sync_bool_compare_and_swap(f, 0, 1)) {
            if (i && ++g_snd_waits <= 3) LOG("sound lock fix: the game thread waited for the sound timer (%d tries) - the moment that used to crash", i);
            return 0;
        }
        if (i < 20) __builtin_ia32_pause(); else snd_yield(i);
    }
    if (++g_snd_timeouts <= 3) LOG("sound lock fix: sound still busy after about 60 ms, the game carries on as before");
    return 5;
}
/* replaces the game's "try to take the flag" function (thiscall, object in ecx; 0 = taken, 5 = busy) */
__attribute__((naked)) static void snd_lock_stub(void) {
    __asm__ volatile("push %ecx\n lea 0x1b(%ecx), %eax\n push %eax\n call gp3_snd_lock\n add $4, %esp\n pop %ecx\n ret\n");
}
/* the timer thread's test-and-set (object in edi): return to +0xc past the call when taken */
__attribute__((naked)) static void snd_mix_stub(void) {
    __asm__ volatile("mov $1, %al\n xchg %al, 0x1b(%edi)\n test %al, %al\n jnz 1f\n addl $0xc, (%esp)\n 1: ret\n");
}
uint32_t gp3_snd_lock_waits(void) { return g_snd_waits; }
void gp3_fix_sound_lock(void) {
    const gp3_addrs_t *A = gp3_addrs();
    if (!A || A->fov_site != 0x490944) return;                    /* GP3 2000 only (1.13 has no such code) */
    static const uint8_t want_lock[] = { 0x53,0x8a,0x59,0x1b,0xb2,0x01,0x33,0xc0,0x3a,0xda,0x5b,0x75,0x0e,0x40,0x3d,0xb8,0x0b,0x00,0x00,0x7e,0xf8,0xb8,0x05,0x00,0x00,0x00,0xc3,0x88,0x51,0x1b,0x33,0xc0,0xc3 };
    static const uint8_t want_mix[] = { 0x80,0x7f,0x1b,0x01,0x75,0x0b };
    uint8_t *lk = (uint8_t *)(uintptr_t)0x53df90, *mx = (uint8_t *)(uintptr_t)0x53d3b7;
    if (memcmp(lk, want_lock, sizeof want_lock) || memcmp(mx, want_mix, sizeof want_mix)) { LOG("sound lock fix: code differs, not applied"); return; }
    uint8_t j[5]; j[0] = 0xe9; int32_t rel = (int32_t)((uintptr_t)snd_lock_stub - (uintptr_t)(lk + 5)); memcpy(j + 1, &rel, 4);
    uint8_t c[6]; c[0] = 0xe8; rel = (int32_t)((uintptr_t)snd_mix_stub - (uintptr_t)(mx + 5)); memcpy(c + 1, &rel, 4); c[5] = 0x90;
    if (plat_patch_code(lk, j, 5) == 0 && plat_patch_code(mx, c, 6) == 0) LOG("sound lock fix: on (GP3 2000 crash at +0x13d49b in long races)");
}

/* GP3 1.13: spray and smoke missing in the replay after rewinding (also with Gp3Video).
   13 effect generators (0x560d94, stride 0xe0) keep "next allowed time" at +0x6c; every tick
   0x47caef only raises it to the race clock (0xb93fc4), never lowers it. Rewinding the replay
   moves the clock back, the generators stay at the furthest time already reached and nothing is
   emitted until the replay gets there again. The stub brings them back to the clock first. */
__attribute__((used)) uint32_t g_fx_next __asm__("gp3_fx_next") = 0x47caef;
__attribute__((naked)) static void fx_clamp_stub(void) {
    __asm__ volatile(
        "push %eax\n push %ebx\n push %ecx\n"
        "mov 0xb93fc4, %eax\n mov $0x560d94, %ebx\n mov $13, %ecx\n"
        "1: cmp %eax, 0x6c(%ebx)\n jle 2f\n mov %eax, 0x6c(%ebx)\n"
        "2: add $0xe0, %ebx\n dec %ecx\n jnz 1b\n"
        "pop %ecx\n pop %ebx\n pop %eax\n jmp *gp3_fx_next\n");
}
void gp3_fix_replay_effects(void) {
    const gp3_addrs_t *A = gp3_addrs();
    if (!A || A->fov_site != 0x4082fb) return;                    /* GP3 1.13 only */
    static const uint8_t want_call[] = { 0xe8, 0xb8, 0x00, 0x00, 0x00 };
    static const uint8_t want_fn[] = { 0xb9, 0x0d, 0x00, 0x00, 0x00, 0xbb, 0x94, 0x0d, 0x56, 0x00, 0x8b, 0x43, 0x6c, 0x3b, 0x05, 0xc4, 0x3f, 0xb9, 0x00 };
    uint8_t *site = (uint8_t *)(uintptr_t)0x47ca32;
    if (memcmp(site, want_call, 5) || memcmp((void *)(uintptr_t)0x47caef, want_fn, sizeof want_fn)) { LOG("replay effects fix: code differs, not applied"); return; }
    uint8_t c[5]; c[0] = 0xe8; int32_t rel = (int32_t)((uintptr_t)fx_clamp_stub - (uintptr_t)(site + 5)); memcpy(c + 1, &rel, 4);
    if (plat_patch_code(site, c, 5) == 0) LOG("replay effects fix: on (spray and smoke after rewinding the replay)");
}

/* GP3 2000: the replay length option goes up to 2 hours (GP3 2000 stops at 90 minutes).
   The menu's maximum (0x7ea118) is 5400 s on any PC with more than 128 MB; the replay keeps
   one snapshot every 3 s in a buffer the game sizes from the chosen length, so 7200 s only
   means a bigger buffer (about 120 MB instead of 90 MB).
   Saving a race (by hand or GPxPatch's lap autosave) copies the replay's 3 s index
   (588 bytes per entry, 7ea10c..7ea110) into the "menu prsrv vars" buffer, whose size
   (0x4796f5) reserves a fixed 0x102660 = 1800*588 bytes for it: exactly 90 minutes.
   With 2 hours the copy ran 352,800 bytes past the end and the game crashed on save
   (Stephan's log, 1.2.0: gp3_2000.exe+0x79963). So that reserve grows to 2400*588. */
void gp3_replay_2h(void) {
    const gp3_addrs_t *A = gp3_addrs();
    if (!A || A->fov_site != 0x490944) return;                  /* GP3 2000 only */
    static const uint8_t want[] = { 0x66, 0xc7, 0x05, 0x18, 0xa1, 0x7e, 0x00, 0x18, 0x15 };
    static const uint8_t want_save[] = { 0x05, 0x60, 0x26, 0x10, 0x00 };   /* add eax,0x102660 */
    uint8_t *site = (uint8_t *)(uintptr_t)0x49b5ca;
    uint8_t *save = (uint8_t *)(uintptr_t)0x479734;
    if (memcmp(site, want, sizeof want) || memcmp(save, want_save, sizeof want_save)) { LOG("replay 2h: code differs, not applied"); return; }
    static const uint8_t sv[4] = { 0x80, 0x88, 0x15, 0x00 };      /* 2400*588 = 0x158880 */
    if (plat_patch_code(save + 1, sv, 4) != 0) { LOG("replay 2h: save area patch failed, not applied"); return; }
    static const uint8_t v[2] = { 0x20, 0x1c };                   /* 7200 */
    if (plat_patch_code(site + 7, v, 2) == 0) LOG("replay 2h: on (replay length option up to 2 hours, save area sized for it)");
}

/* Frame Rate option up to 51.2 frames/sec (GP3 1.13 and GP3 2000).
   The game runs one simulation step per picture; the step length is the Frame Rate option,
   kept in 1/256 s (10 = 25.6 frames/sec) and the physics take their time step from it. The
   menu stops at 10. Here its lower limit becomes 5 (51.2 frames/sec): the three widgets of the
   option ("-", the bar, "+") carry the limit, and the bar's label comes from a table that only
   covers 10..32, so the label is computed (2560 / step) instead. Nothing changes until the
   player picks a faster rate in the menu. */
void gp3_frame_rate_51(void) {
    const gp3_addrs_t *A = gp3_addrs();
    if (!A) return;
    uint32_t lbl, w_minus, w_bar, w_plus, table;
    if (A->fov_site == 0x490944) { lbl = 0x49bd22; table = 0x87f4c3; w_minus = 0x8bd399; w_bar = 0x8bd3c3; w_plus = 0x8bd3f5; }
    else { lbl = 0x4e77d5; table = 0xc1b8ef; w_minus = 0xc53eef; w_bar = 0xc53f19; w_plus = 0xc53f4b; }
    uint8_t want[13] = { 0x83, 0xe8, 0x0a, 0xc1, 0xe0, 0x02, 0x05, 0, 0, 0, 0, 0x8b, 0x00 }; memcpy(want + 7, &table, 4);
    uint32_t *bar = (uint32_t *)(uintptr_t)(w_bar + 0x22), *plus = (uint32_t *)(uintptr_t)(w_plus + 0x26), *minus = (uint32_t *)(uintptr_t)(w_minus + 0x26);
    if (memcmp((void *)(uintptr_t)lbl, want, sizeof want) || bar[0] != 32 || bar[1] != 10 || bar[2] != 32 || bar[3] != 10 || *plus != 10 || *minus != 32) {
        LOG("frame rate 51.2: menu differs, not applied"); return; }
    /* mov ebp,eax ; mov eax,0xa00 ; xor edx,edx ; div ebp ; nop ; nop */
    static const uint8_t code[13] = { 0x89, 0xc5, 0xb8, 0x00, 0x0a, 0x00, 0x00, 0x31, 0xd2, 0xf7, 0xf5, 0x90, 0x90 };
    if (plat_patch_code((void *)(uintptr_t)lbl, code, sizeof code) != 0) { LOG("frame rate 51.2: patch failed"); return; }
    bar[1] = 5; bar[3] = 5; *plus = 5;
    LOG("frame rate 51.2: Frame Rate option goes up to 51.2 frames/sec");
}

/* Frame rate guard (GP3 1.13). 0x416FC7 turns the Frame Rate option (0xB27A50, period in 1/256 s)
 * into the step lengths; it runs when a session starts (and from the AI stub above). Rates between
 * 25.6 and 51.2 (periods 6..9) only exist because the menu limit was lowered: the computer drivers
 * are tuned for period 10 and only period 5 has them run at their own steps, so periods 6..9 are
 * moved to the nearer of 5 and 10. Without a dedicated graphics card 51.2 is moved to 25.6 unless
 * the player allowed it (frame_rate_51_integrated=1): the processor cannot keep up, the start
 * stutters and the player's replay goes wrong. */
__attribute__((used)) volatile uint32_t g_fr_lock __asm__("gp3_fr_lock") = 0;     /* 1: 51.2 not allowed */
__attribute__((used)) volatile uint32_t g_fr_moved __asm__("gp3_fr_moved") = 0;
/* GP3 1.13: Frame Rate at 0xB27A50, worked into the step lengths at 0x416FC7;
   GP3 2000: 0x7EEE54 and 0x40EBBC (the same code) */
__attribute__((used)) uint32_t g_fr_var __asm__("gp3_fr_var") = 0xb27a50;
__attribute__((used)) uint32_t g_fr_force __asm__("gp3_fr_force") = 0;   /* testing: always 51.2 */
__attribute__((naked)) static void frguard_stub(void) {
    __asm__ volatile(
        "push %ecx\n mov gp3_fr_var, %ecx\n mov (%ecx), %eax\n"
        "cmpl $0, gp3_fr_force\n je 4f\n mov $5, %eax\n mov %eax, (%ecx)\n jmp 9f\n 4:\n"
        "cmp $5, %eax\n jb 9f\n cmp $10, %eax\n jae 9f\n"
        "cmpl $0, gp3_fr_lock\n jne 2f\n"
        "cmp $5, %eax\n je 9f\n"
        "cmp $8, %eax\n jae 2f\n"
        "mov $5, %eax\n jmp 3f\n"
        "2: mov $10, %eax\n"
        "3: mov %eax, (%ecx)\n incl gp3_fr_moved\n"
        "9: pop %ecx\n ret\n");
}
void gp3_frame_rate_guard(int allow_51) {
    const gp3_addrs_t *A = gp3_addrs();
    uint32_t at, var;
    if (A && A->fov_site == 0x4082fb) { at = 0x416fc7; var = 0xb27a50; }
    else if (A && A->fov_site == 0x490944) { at = 0x40ebbc; var = 0x7eee54; }
    else return;
    uint8_t want[5] = { 0xa1, 0, 0, 0, 0 }; memcpy(want + 1, &var, 4);
    uint8_t *site = (uint8_t *)(uintptr_t)at;
    if (memcmp(site, want, sizeof want)) { LOG("frame rate guard: code differs, not installed"); return; }
    g_fr_var = var;
    g_fr_lock = !allow_51;
#ifndef GP3_WIN
    if (getenv("GP3_FORCE51")) { g_fr_force = 1; LOG("testing: race steps forced to 51.2"); }
#endif
    uint8_t p[5]; p[0] = 0xe8; int32_t rel = (int32_t)((uintptr_t)frguard_stub - (uintptr_t)(site + 5)); memcpy(p + 1, &rel, 4);
    plat_patch_code(site, p, 5);
}
void gp3_frame_rate_lock(int lock) { g_fr_lock = lock ? 1 : 0; }
uint32_t gp3_frame_rate_moved(void) { return g_fr_moved; }

/* Car detail distance (GP3 1.13). The 3D code picks a shape's detail level at 0x476AB2: the camera
 * distance (already divided by the camera zoom) is compared with the shape's list of distances
 * (+0x38, +0x3C, ...). The near car shape (0xB63ED0) has one level up to 4096; past that the game
 * draws the far shape (the "LOD", 0xB8B684). This scales that one distance while it is compared,
 * without changing the shape data. pct: 100 = as the game, 200 = twice as far, 0 = always near. */
__attribute__((used)) uint32_t g_lod_pct __asm__("gp3_lod_pct") = 100;
__attribute__((used)) uint32_t g_lod_lo __asm__("gp3_lod_lo") = 0xb63ed0 + 0x38;
__attribute__((used)) uint32_t g_lod_hi __asm__("gp3_lod_hi") = 0xb63ed0 + 0x38 + 0x20;
__attribute__((naked)) static void lod_stub(void) {
    __asm__ volatile(
        "mov 0x38(%edi), %eax\n and $0x7fffffff, %eax\n"
        "cmp $0x7fffffff, %eax\n je 9f\n"
        "push %edx\n lea 0x38(%edi), %edx\n"
        "sub 0xb41ba4, %edx\n cmp $0x20, %edx\n jb 7f\n"          /* the car shape the game uses now (slot 0) */
        "lea 0x38(%edi), %edx\n"
        "cmp gp3_lod_lo, %edx\n jb 8f\n cmp gp3_lod_hi, %edx\n jae 8f\n"
        "7:\n"
        "cmpl $0, gp3_lod_pct\n jne 1f\n mov $0x7ffffffe, %eax\n jmp 8f\n"
        "1: mull gp3_lod_pct\n push %ecx\n mov $100, %ecx\n"
        "cmp %ecx, %edx\n jae 2f\n div %ecx\n cmp $0x7ffffffe, %eax\n jbe 3f\n"
        "2: mov $0x7ffffffe, %eax\n"
        "3: pop %ecx\n"
        "8: pop %edx\n"
        "9: ret\n");
}
void gp3_car_lod(int pct) {
    static const uint8_t want[] = { 0x8b, 0x47, 0x38, 0x25, 0xff, 0xff, 0xff, 0x7f, 0x3b, 0xc8 };
    uint8_t *site = (uint8_t *)(uintptr_t)0x476ab2;
    const gp3_addrs_t *A = gp3_addrs();
    if (!A || A->fov_site == 0x490944 || memcmp(site, want, sizeof want)) { LOG("car detail distance: needs GP3 1.13, not changed"); return; }
    if (pct < 0) pct = 0; if (pct > 100000) pct = 100000;
    g_lod_pct = (uint32_t)pct;
    uint8_t p[8]; p[0] = 0xe8; int32_t rel = (int32_t)((uintptr_t)lod_stub - (uintptr_t)(site + 5));
    memcpy(p + 1, &rel, 4); p[5] = p[6] = p[7] = 0x90;
    plat_patch_code(site, p, 8);
    if (pct) LOG("car detail distance: near car shape drawn up to %d%% of the game's distance", pct);
    else LOG("car detail distance: near car shape at any distance (far shape not used)");
}

/* Trackside camera lock (GP3 1.13 and GP3 2000). The game already has "static" trackside shots:
 * with the static flag (1.13 0x937374, 2000 0x5FD348) = 0xFF and no end time (0x9372FC / 0x5FD2D0)
 * the camera keeps looking at the point it looked at when the shot began (0x407362 / 0x48F9AB skip
 * refreshing the look-at point). The zoom is set every frame through the call at 0x407DE7 /
 * 0x490430; while locked, the first zoom of each camera (current camera 0xB9FAD4 / 0x58A27C) is
 * kept. gp3_camlock_toggle() flips it (a key, from the window side); the stub on the zoom call
 * keeps the flags set while locked. */
typedef struct { const char *name; uint32_t zoom_site, zoom_fn, sw_site, sw_fn, flag, endt, cam; } camlock_build_t;
static const camlock_build_t g_cl_builds[] = {
    { "GP3 1.13", 0x407de7, 0x4089cd, 0x407810, 0x40748a, 0x937374, 0x9372fc, 0xb9fad4 },
    { "GP3 2000", 0x490430, 0x491016, 0x48fe59, 0x48fad3, 0x5fd348, 0x5fd2d0, 0x58a27c },
};
__attribute__((used)) volatile uint32_t g_cl_on __asm__("gp3_cl_on") = 0;
__attribute__((used)) uint32_t g_cl_was __asm__("gp3_cl_was") = 0;
__attribute__((used)) uint32_t g_cl_cam __asm__("gp3_cl_cam") = 0xffffffff;
__attribute__((used)) uint32_t g_cl_zoom __asm__("gp3_cl_zoom") = 0;
__attribute__((used)) uint32_t g_cl_flag __asm__("gp3_cl_flag") = 0;
__attribute__((used)) uint32_t g_cl_endt __asm__("gp3_cl_endt") = 0;
__attribute__((used)) uint32_t g_cl_camv __asm__("gp3_cl_camv") = 0;
__attribute__((used)) uint32_t g_cl_zoomfn __asm__("gp3_cl_zoomfn") = 0;
__attribute__((used)) uint32_t g_cl_swfn __asm__("gp3_cl_swfn") = 0;
static int g_cl_installed;
__attribute__((naked)) static void camlock_stub(void) {
    __asm__ volatile(
        "cmpl $0, gp3_cl_on\n jne 1f\n"
        "cmpl $0, gp3_cl_was\n je 9f\n"
        "movl $0, gp3_cl_was\n push %edx\n mov gp3_cl_flag, %edx\n movb $0, (%edx)\n pop %edx\n"
        "movl $0xffffffff, gp3_cl_cam\n jmp 9f\n"
        "1: movl $1, gp3_cl_was\n push %edx\n"
        "mov gp3_cl_flag, %edx\n movb $0xff, (%edx)\n mov gp3_cl_endt, %edx\n movl $0, (%edx)\n"
        "mov gp3_cl_camv, %edx\n mov (%edx), %edx\n cmp gp3_cl_cam, %edx\n je 2f\n"
        "mov %edx, gp3_cl_cam\n mov %eax, gp3_cl_zoom\n pop %edx\n jmp 9f\n"
        "2: pop %edx\n mov gp3_cl_zoom, %eax\n"
        "9: jmp *gp3_cl_zoomfn\n");
}
/* while locked the camera also stays: the automatic "car has reached the next camera" check
 * (0x407810 / 0x48FE59) answers "not yet" (carry set), so the camera routine skips the switch */
__attribute__((naked)) static void camstay_stub(void) {
    __asm__ volatile(
        "cmpl $0, gp3_cl_on\n jne 1f\n"
        "jmp *gp3_cl_swfn\n"
        "1: stc\n ret\n");
}
static int call_to(uint32_t site, uint32_t fn) {
    const uint8_t *s = (const uint8_t *)(uintptr_t)site;
    return s[0] == 0xe8 && (uint32_t)(site + 5 + *(const int32_t *)(s + 1)) == fn;
}
void gp3_camlock_install(void) {
    const camlock_build_t *B = NULL;
    if (!gp3_addrs()) { LOG("camera lock: game not recognised, not installed"); return; }
    for (unsigned i = 0; i < sizeof g_cl_builds / sizeof *g_cl_builds; i++)
        if (call_to(g_cl_builds[i].zoom_site, g_cl_builds[i].zoom_fn)) { B = &g_cl_builds[i]; break; }
    if (!B) { LOG("camera lock: camera code not found in this game, not installed"); return; }
    g_cl_flag = B->flag; g_cl_endt = B->endt; g_cl_camv = B->cam; g_cl_zoomfn = B->zoom_fn; g_cl_swfn = B->sw_fn;
    uint8_t p[5]; p[0] = 0xe8; int32_t rel = (int32_t)((uintptr_t)camlock_stub - (uintptr_t)(B->zoom_site + 5)); memcpy(p + 1, &rel, 4);
    if (plat_patch_code((void *)(uintptr_t)B->zoom_site, p, 5)) return;
    if (call_to(B->sw_site, B->sw_fn)) {
        rel = (int32_t)((uintptr_t)camstay_stub - (uintptr_t)(B->sw_site + 5)); memcpy(p + 1, &rel, 4);
        plat_patch_code((void *)(uintptr_t)B->sw_site, p, 5);
    } else LOG("camera lock: camera switch call differs, the camera may still change");
    g_cl_installed = 1;
    LOG("camera lock: on, %s (the key keeps the trackside camera, its direction and zoom; again to release)", B->name);
}
/* TV cameras in the pit lane (GP3 1.13). Each trackside camera covers a stretch of track, from
 * 0x9366E0[cam] to 0x9369E0[cam] (pointers to 208-byte track records); every frame 0x40748A and
 * 0x40742F step the camera back or on by comparing the view car's record (car+0x1C) with them.
 * The pit lane is a separate run of records, from [0x582E10]: with the car in it the comparisons
 * never answer, so the camera freezes where the car left the track. Here those three reads give,
 * for a car in the pit lane, the track record beside it (a pit record carries the number of the
 * track record it runs along, +0x1A & 0x7FF, counted on past the line: modulo the track length,
 * [0x5619CC] / 208, from [0x582E14]); the trackside cameras then follow the car in the pits. */
extern int g_pittv_late;
/* addresses for GP3 1.13; GP3 2000 has the same code at other addresses (records of 228 bytes) */
__attribute__((used)) uint32_t g_ptv_focus __asm__("gp3_ptv_focus") = 0xb9fc64;   /* view car pointer */
__attribute__((used)) uint32_t g_ptv_pit __asm__("gp3_ptv_pit") = 0x582e10;       /* -> first pit lane record */
__attribute__((used)) uint32_t g_ptv_base __asm__("gp3_ptv_base") = 0x582e14;     /* -> first track record */
__attribute__((used)) uint32_t g_ptv_n __asm__("gp3_ptv_n") = 0x56305c;           /* track length in records (word) */
__attribute__((used)) uint32_t g_ptv_rec __asm__("gp3_ptv_rec") = 208;            /* record size */
__attribute__((naked)) static void pittv_stub(void) {
    __asm__ volatile(
        "push %ecx\n"
        "mov gp3_ptv_focus, %eax\n mov (%eax), %eax\n"
        "mov 0x1c(%eax), %eax\n"
        "mov gp3_ptv_pit, %ecx\n cmp (%ecx), %eax\n jb 9f\n"
        "push %edx\n"
        "movzwl 0x1a(%eax), %eax\n and $0x7ff, %eax\n"
        "mov gp3_ptv_n, %ecx\n movzwl (%ecx), %ecx\n"
        "test %ecx, %ecx\n jz 1f\n"
        "xor %edx, %edx\n div %ecx\n mov %edx, %eax\n jmp 2f\n"
        "1: xor %eax, %eax\n"
        "2: imul gp3_ptv_rec, %eax\n"
        "mov gp3_ptv_base, %ecx\n add (%ecx), %eax\n"
        "pop %edx\n"
        "9: pop %ecx\n ret\n");
}
void gp3_pit_tv_cameras(void) {
    const gp3_addrs_t *A = gp3_addrs();
    uint32_t sites[3], vc;
    if (A && A->fov_site == 0x4082fb) { sites[0] = 0x40743c; sites[1] = 0x4074b0; sites[2] = 0x407516; vc = 0xb9fc64; }
    else if (A && A->fov_site == 0x490944) {
        sites[0] = 0x48fa85; sites[1] = 0x48faf9; sites[2] = 0x48fb5f; vc = 0x58a424;
        g_ptv_focus = 0x58a424; g_ptv_pit = 0x8f6ab4; g_ptv_base = 0x8f6ab8; g_ptv_n = 0x8d6718; g_ptv_rec = 0xe4;
    } else { LOG("pit lane TV cameras: needs GP3 1.13 or GP3 2000, not installed"); return; }
    uint8_t want[8] = { 0xa1, 0, 0, 0, 0, 0x8b, 0x40, 0x1c }; memcpy(want + 1, &vc, 4);
    for (int i = 0; i < 3; i++) if (memcmp((void *)(uintptr_t)sites[i], want, 8)) { LOG("pit lane TV cameras: camera code at %06x differs (changed by another tool?), not installed", sites[i]); return; }
    for (int i = 0; i < 3; i++) {
        uint8_t *site = (uint8_t *)(uintptr_t)sites[i];
        uint8_t p[8]; p[0] = 0xe8; int32_t rel = (int32_t)((uintptr_t)pittv_stub - (uintptr_t)(site + 5)); memcpy(p + 1, &rel, 4);
        p[5] = p[6] = p[7] = 0x90;
        plat_patch_code(site, p, 8);
    }
    LOG("pit lane TV cameras: on (the trackside cameras follow the car through the pit lane)");
    g_pittv_late = 1;
}
/* The game itself does not allow the TV view in the pit lane: 0x40EF6B answers "no" while the
 * view car's pit lane flag (car+0x8D bit 1) is set, or while it is beside the track edge (a car
 * in the pit lane always is), and the view goes back to the cockpit.
 * GPxLap's "pit lane external view" option lifts that; this does the same when that option is
 * off. Done at the first picture, after GPxPatch has made its own changes: if those bytes are no
 * longer the game's own, GPxLap has already taken care of it and nothing is changed. */
int g_pittv_late;
void gp3_pit_tv_late(void) {
    static const uint8_t want[11] = { 0x50, 0xf6, 0x86, 0x8d, 0x00, 0x00, 0x00, 0x02, 0x75, 0x3c, 0xf6 };
    const gp3_addrs_t *A = gp3_addrs();
    uint8_t *f = (uint8_t *)(uintptr_t)(A && A->fov_site == 0x490944 ? 0x4061ff : 0x40ef6b);   /* GP3 2000 / 1.13 */
    g_pittv_late = 0;
    if (memcmp(f, want, sizeof want)) { LOG("pit lane TV cameras: the pit lane view check was already changed (GPxLap's pit lane view option?): left as it is"); return; }
    /* the pit lane flag now jumps to the "allowed" exit (clc) instead of the "not allowed" one: the
       second test (the car beside the track edge, which a car in the pit lane always is) is
       not reached for it */
    static const uint8_t to_ok = 0x39;
    plat_patch_code(f + 9, &to_ok, 1);
    /* and "beside the track edge" no longer counts: on the way into and out of the pit lane the
       car is already outside the track width before (and after) the pit lane flag is on */
    if (f[0x41] == 0x7d && f[0x42] == 0x03) { static const uint8_t nop2[2] = { 0x90, 0x90 }; plat_patch_code(f + 0x41, nop2, 2); }
    /* the third test (car+0x9D bit 7, on as the car turns into the pit entry) went to the cockpit too:
       the whole check now answers "allowed" (clc; ret) */
    static const uint8_t ok[2] = { 0xf8, 0xc3 };
    plat_patch_code(f, ok, 2);
    LOG("pit lane TV cameras: TV view allowed in the pit lane");
}

/* Graphics calibration with GP3Replay.dll (GP3 1.13). The calibration and the graphics test
 * (menu action 0x4EBA61 -> 0x4EE9B2) load bitmaps\gcalib.xxx, a saved race of the game's own
 * format, which the whole-race replay code turns down ("wrong file type"). Here the game's own
 * replay code is put back for it, and the whole-race replay comes back once the game is back
 * in its menus (its 3D device gone for 3 s). */
static int (__stdcall *g_gv_enable)(int);
/* 0x47E773 works out the smallest and largest saved race (0xB24685 / 0xB24689) from the
   replay layout: run again after each switch (with the whole-race replay every save holds the
   13.5 MB buffer, so the calibration's small one was "the wrong file type") */
static void save_sizes(void) { __asm__ volatile("pusha\n mov $0x47e773, %%eax\n call *%%eax\n popa\n" ::: "memory"); }
static int g_calib_state;            /* 1: calibration asked, replay off; 2: its 3D picture seen */
static uint32_t g_calib_t0;
__attribute__((used)) static void calib_begin(void) __asm__("gp3_calib_begin");
__attribute__((used)) static void calib_begin(void) {
    if (g_gv_enable && g_gv_enable(0)) { save_sizes(); LOG("GP3Replay: off for the graphics calibration (the game's own replay plays bitmaps\\gcalib.xxx)"); }
    g_calib_state = 1; g_calib_t0 = 0;
}
__attribute__((naked)) static void calib_stub(void) {
    __asm__ volatile("pusha\n call gp3_calib_begin\n popa\n push $0x4ee9b2\n ret\n");
}
void gp3_calib_replay(void *enable_fn) {
    uint8_t *site = (uint8_t *)(uintptr_t)0x4eba61;
    const gp3_addrs_t *A = gp3_addrs();
    if (!enable_fn || !A || A->fov_site != 0x4082fb || site[0] != 0xe8 || site + 5 + *(int32_t *)(site + 1) != (uint8_t *)(uintptr_t)0x4ee9b2) return;
    g_gv_enable = (int (__stdcall *)(int))enable_fn;
    uint8_t p[5]; p[0] = 0xe8; int32_t rel = (int32_t)((uintptr_t)calib_stub - (uintptr_t)(site + 5)); memcpy(p + 1, &rel, 4);
    plat_patch_code(site, p, 5);
    LOG("GP3Replay: switched off by itself during the graphics calibration and test");
}
void gp3_calib_tick(int have_dev, uint32_t now_ms) {
    if (!g_calib_state) return;
    if (have_dev) { g_calib_state = 2; g_calib_t0 = 0; return; }
    if (g_calib_state != 2) return;                 /* not started yet: the race is loaded first */
    if (!g_calib_t0) { g_calib_t0 = now_ms ? now_ms : 1; return; }
    if (now_ms - g_calib_t0 > 3000) {
        g_calib_state = 0;
        if (g_gv_enable && g_gv_enable(1)) { save_sizes(); LOG("GP3Replay: on again (calibration over)"); }
    }
}

void gp3_camlock_toggle(void) {
    if (!g_cl_installed) return;
    g_cl_on = !g_cl_on;
    LOG("camera lock: %s", g_cl_on ? "locked" : "released");
}

/* Helmet lean for computer drivers (GP3 1.13 and GP3 2000). The helmet angles come from 0x40FBF2
 * (GP3 2000: 0x406FBD, the same code): a car on the full physics model (player, or a computer car
 * out of control) uses its lateral acceleration (+0xAC); a computer car on its normal model uses
 * +0xBA (its cornering) times the gain at 0x530AE8 / 0x551E48 (8192 = 0.5) times the step length
 * (0x531988 / 0x552C9C, 0xA00 at 25.6), which gives only a few degrees. +0xBA follows +0xB6, the
 * heading change of one step, so it also shrinks with the step: the lean went with the square of
 * the step length - at 51.2 a quarter of the 25.6 lean (measured in GP3 2000: at 36.6 frames/sec
 * about half). The stub keeps the gain and computes the lean for a 25.6 step whatever the frame
 * rate; at 25.6 it is the game's own number. The game's own limits on the helmet angles stay.
 * pct: 100 = as the game. */
__attribute__((used)) uint32_t g_hl_gain __asm__("gp3_hl_gain") = 0;
__attribute__((used)) uint32_t g_hl_dt __asm__("gp3_hl_dt") = 0;
__attribute__((used)) uint32_t g_hl_ret __asm__("gp3_hl_ret") = 0;
__attribute__((naked)) static void helmet_stub(void) {
    __asm__ volatile(
        "push %ecx\n"
        "movswl 0xba(%esi), %eax\n"
        "mov gp3_hl_gain, %ecx\n imull (%ecx)\n shrd $14, %edx, %eax\n"
        "imul $2560, %eax, %eax\n"
        "mov $2560, %ecx\n imul %ecx\n"                    /* x * 2560 * 2560 in edx:eax */
        "mov gp3_hl_dt, %ecx\n mov (%ecx), %ecx\n"
        "cmp $256, %ecx\n jge 1f\n mov $256, %ecx\n1:\n"
        "idiv %ecx\n sar $8, %eax\n"                       /* = x * 2560/dt * 2560 >> 8 */
        "pop %ecx\n"
        "jmp *gp3_hl_ret\n");
}
void gp3_helmet_ai(int pct) {
    /* the same code in both games: GP3 1.13 at 0x40FBFC, GP3 2000 at 0x406FC7 */
    static const struct { uint32_t site, gain, dt; const char *name; } v[] = {
        { 0x40fbfc, 0x530ae8, 0x531988, "GP3 1.13" }, { 0x406fc7, 0x551e48, 0x552c9c, "GP3 2000" } };
    if (!gp3_addrs()) { LOG("helmet lean: game not recognised, not changed"); return; }
    for (unsigned i = 0; i < sizeof v / sizeof v[0]; i++) {
        /* movswl 0xba(%esi),%eax; imull gain; shrd $14; imull dt; shrd $8; jmp +9 */
        uint8_t want[29] = { 0x0f, 0xbf, 0x86, 0xba, 0x00, 0x00, 0x00, 0xf7, 0x2d, 0,0,0,0, 0x0f, 0xac, 0xd0, 0x0e,
                             0xf7, 0x2d, 0,0,0,0, 0x0f, 0xac, 0xd0, 0x08, 0xeb, 0x09 };
        memcpy(want + 9, &v[i].gain, 4); memcpy(want + 19, &v[i].dt, 4);
        if (memcmp((void *)(uintptr_t)v[i].site, want, sizeof want)) continue;
        if (pct < 0) pct = 0; if (pct > 900) pct = 900;
        int32_t g = 8192 * pct / 100;
        plat_patch_code((void *)(uintptr_t)v[i].gain, &g, 4);
        g_hl_gain = v[i].gain; g_hl_dt = v[i].dt; g_hl_ret = v[i].site + 0x26;
        uint8_t p[5]; p[0] = 0xe9; int32_t rel = (int32_t)((uintptr_t)helmet_stub - (uintptr_t)(v[i].site + 5)); memcpy(p + 1, &rel, 4);
        plat_patch_code((void *)(uintptr_t)v[i].site, p, 5);
        LOG("helmet lean: computer drivers' helmets lean %d%% of the game's amount in bends, the same at any frame rate (%s)", pct, v[i].name);
        return;
    }
    LOG("helmet lean: code not found in this game, not changed");
}

/* Computer drivers' decisions at the game's own 25.6 steps while the game runs faster (GP3 1.13).
 * Each step 0x433B74 calls 0x43264C (the decisions of all computer cars: car ahead, following,
 * overtaking, line) and then moves every car. The decisions were tuned for 25.6 steps a second;
 * at 51.2 (period 5) this stub runs them every other step, with the step-length variables of
 * period 10 set for that call (0x416FC7 recomputes them from 0xB27A50), so they see the steps
 * they were made for. Cars keep moving every step. */
__attribute__((used)) uint32_t g_aih_phase __asm__("gp3_aih_phase") = 0;
__attribute__((used)) uint32_t g_aih_calls __asm__("gp3_aih_calls") = 0;
/* GP3 1.13 addresses; GP3 2000: Frame Rate 0x7EEE54, step lengths 0x40EBBC, clock 0x57E1D4,
   decisions 0x42C7B4 called at 0x42DDED */
__attribute__((used)) uint32_t g_aih_fr __asm__("gp3_aih_fr") = 0xb27a50;
__attribute__((used)) uint32_t g_aih_clk __asm__("gp3_aih_clk") = 0xb93fc4;
__attribute__((used)) uint32_t g_aih_len __asm__("gp3_aih_len") = 0x416fc7;
__attribute__((used)) uint32_t g_aih_dec __asm__("gp3_aih_dec") = 0x43264c;
/* The step length the computer drivers' brake uses (see gp3_ai_half): never shorter than a 25.6 step */
__attribute__((used)) uint32_t g_aih_dtv __asm__("gp3_aih_dtv") = 0x531988;
__attribute__((used)) uint32_t g_brake_dt __asm__("gp3_brake_dt") = 0xa00;
/* testing (GP3_AI_FIXED): decisions every step, always with the 25.6 step length */
__attribute__((used)) uint32_t g_aih_fixed __asm__("gp3_aih_fixed") = 0;
__attribute__((used)) static void step_hook(void) __asm__("gp3_step_hook");
__attribute__((naked)) static void aihalf_stub(void) {
    __asm__ volatile(
        "pusha\n call gp3_step_hook\n popa\n"
        "push %ecx\n mov gp3_aih_fr, %ecx\n cmpl $5, (%ecx)\n pop %ecx\n jne 8f\n"
        "movl $0xa00, gp3_brake_dt\n"
        /* odd step: no decisions. The step parity comes from the game clock (period x 4 = 20 per
         * step), not from a counter of ours, so a replay that runs the race again from a saved
         * moment makes the same decisions on the same steps */
        "push %eax\n push %edx\n push %ecx\n mov gp3_aih_clk, %eax\n mov (%eax), %eax\n xor %edx, %edx\n mov $20, %ecx\n div %ecx\n"
        "mov %eax, gp3_aih_phase\n pop %ecx\n pop %edx\n pop %eax\n"
        "cmpl $0, gp3_aih_fixed\n jne 1f\n"
        "testl $1, gp3_aih_phase\n jz 1f\n ret\n"
        "1: pusha\n mov gp3_aih_fr, %eax\n movl $10, (%eax)\n call *gp3_aih_len\n popa\n"
        "incl gp3_aih_calls\n"
        "call *gp3_aih_dec\n"
        "pusha\n mov gp3_aih_fr, %eax\n movl $5, (%eax)\n call *gp3_aih_len\n popa\n ret\n"
        "8: push %eax\n mov gp3_aih_dtv, %eax\n mov (%eax), %eax\n mov %eax, gp3_brake_dt\n pop %eax\n jmp *gp3_aih_dec\n");
}
/* testing (GP3_DRIVER25): the per-step driver of each computer car (0x41885F, called from the car
   physics at 0x41BDCC: brake, steering mode, pedals) runs with the step lengths of a 25.6 step */
__attribute__((used)) uint32_t g_drv_was5 __asm__("gp3_drv_was5") = 0;
__attribute__((naked)) static void driver25_stub(void) {
    __asm__ volatile(
        "push %eax\n mov gp3_aih_fr, %eax\n cmpl $5, (%eax)\n pop %eax\n jne 7f\n"
        "pusha\n mov gp3_aih_fr, %eax\n movl $10, (%eax)\n call *gp3_aih_len\n popa\n"
        "push $0x41885f\n call *(%esp)\n add $4, %esp\n"
        "pusha\n mov gp3_aih_fr, %eax\n movl $5, (%eax)\n call *gp3_aih_len\n popa\n ret\n"
        "7: push $0x41885f\n ret\n");
}
/* testing (GP3_DRIVERHOLD): the per-step driver decides on the even steps only (like at 25.6) and
   its commands are kept for the odd step: pedal/steer bits 0x6F, 0x179 bit 2, the brake amount
   0x53077C and the steering mode 0x531C4E (both global, set again car by car) */
static struct { uint8_t b6f, b179; uint32_t brake; uint8_t mode, ok; } g_hold[22];
__attribute__((used)) static int drvhold(uint32_t car, int save) __asm__("gp3_drvhold");
__attribute__((used)) static int drvhold(uint32_t car, int save) {
    uint32_t i = (car - 0xb96970) / 0x3a4; if (i >= 22) return 0;
    uint8_t *c = (uint8_t *)(uintptr_t)car;
    if (save) { g_hold[i].b6f = c[0x6f]; g_hold[i].b179 = c[0x179]; g_hold[i].brake = *(uint32_t *)(uintptr_t)0x53077c; g_hold[i].mode = *(uint8_t *)(uintptr_t)0x531c4e; g_hold[i].ok = 1; return 1; }
    if (!g_hold[i].ok) return 0;
    c[0x6f] = (c[0x6f] & 0xe0) | (g_hold[i].b6f & 0x1f); c[0x179] = (c[0x179] & ~2) | (g_hold[i].b179 & 2);
    *(uint32_t *)(uintptr_t)0x53077c = g_hold[i].brake; *(uint8_t *)(uintptr_t)0x531c4e = g_hold[i].mode; return 1;
}
__attribute__((naked)) static void drvhold_stub(void) {
    __asm__ volatile(
        "push %eax\n mov gp3_aih_fr, %eax\n cmpl $5, (%eax)\n pop %eax\n jne 7f\n"
        "testl $1, gp3_aih_phase\n jz 2f\n"
        "pusha\n push $0\n push %esi\n call gp3_drvhold\n add $8, %esp\n test %eax, %eax\n popa\n jz 7f\n ret\n"   /* odd: commands kept */
        "2: push $0x41885f\n call *(%esp)\n add $4, %esp\n"
        "pusha\n push $1\n push %esi\n call gp3_drvhold\n add $8, %esp\n popa\n ret\n"
        "7: push $0x41885f\n ret\n");
}
static void drvhold_install(void) {
    if (!getenv("GP3_DRIVERHOLD")) return;
    uint8_t *site = (uint8_t *)(uintptr_t)0x41bdcc;
    if (site[0] != 0xe8 || site + 5 + *(int32_t *)(site + 1) != (uint8_t *)(uintptr_t)0x41885f) { LOG("testing: driver call differs"); return; }
    uint8_t p[5]; p[0] = 0xe8; int32_t rel = (int32_t)((uintptr_t)drvhold_stub - (uintptr_t)(site + 5)); memcpy(p + 1, &rel, 4);
    plat_patch_code(site, p, 5); LOG("testing: computer cars' driver decides every other step, commands kept in between");
}
/* testing (GP3_MIXED): at 51.2 the computer cars move only on the even steps, each move a whole
   25.6 step (step lengths of period 10); the player's car moves every step at 51.2 */
__attribute__((naked)) static void mixed_stub(void) {
    __asm__ volatile(
        "push %eax\n mov gp3_aih_fr, %eax\n cmpl $5, (%eax)\n pop %eax\n jne 7f\n"
        "cmp 0xb9fae0, %esi\n je 7f\n"                       /* the player's car: every step */
        "testl $1, gp3_aih_phase\n jz 2f\n ret\n"            /* odd step: computer cars stay */
        "2: pusha\n mov gp3_aih_fr, %eax\n movl $10, (%eax)\n call *gp3_aih_len\n popa\n"
        "push $0x4335b6\n call *(%esp)\n add $4, %esp\n"
        "pusha\n mov gp3_aih_fr, %eax\n movl $5, (%eax)\n call *gp3_aih_len\n popa\n ret\n"
        "7: push $0x4335b6\n ret\n");
}
/* testing (GP3_MIXED2): also the rest of the step after the cars moved (0x433C34..0x433C79:
   collisions, positions, timing...) only on the even steps with 25.6 step lengths */
__attribute__((used)) uint8_t g_mx_even __asm__("gp3_mx_even") = 0;
__attribute__((naked)) static void mixed2_stub(void) {
    __asm__ volatile(
        "push %eax\n mov gp3_aih_fr, %eax\n cmpl $5, (%eax)\n pop %eax\n jne 6f\n"
        "testl $1, gp3_aih_phase\n jz 2f\n push $0x43cc2e\n call *(%esp)\n add $4, %esp\n push $0x433c7e\n ret\n"   /* odd: only the race clock */
        "2: pusha\n mov gp3_aih_fr, %eax\n movl $10, (%eax)\n call *gp3_aih_len\n popa\n"
        "movb $1, gp3_mx_even\n call 5f\n movb $0, gp3_mx_even\n"
        "pusha\n mov gp3_aih_fr, %eax\n movl $5, (%eax)\n call *gp3_aih_len\n popa\n push $0x433c7e\n ret\n"
        "6: call 5f\n push $0x433c7e\n ret\n"
        "5: push $0x433b50\n call *(%esp)\n add $4, %esp\n"
        "cmpb $0, 0x544e8c\n je 4f\n push $0x43d3f3\n call *(%esp)\n add $4, %esp\n 4:\n"
        "push $0x432eb8\n call *(%esp)\n add $4, %esp\n"
        "push $0x430cc8\n call *(%esp)\n add $4, %esp\n"
        "push $0x43659b\n call *(%esp)\n add $4, %esp\n"
        "push $0x41c39c\n call *(%esp)\n add $4, %esp\n"
        "push $0x4361bf\n call *(%esp)\n add $4, %esp\n"
        "push $0x432f43\n call *(%esp)\n add $4, %esp\n"
        "push $0x412fb3\n call *(%esp)\n add $4, %esp\n"
        "push $0x41e961\n call *(%esp)\n add $4, %esp\n"
        "push $0x4149cf\n call *(%esp)\n add $4, %esp\n"
        "cmpb $0, gp3_mx_even\n je 3f\n"
        "pusha\n mov gp3_aih_fr, %eax\n movl $5, (%eax)\n call *gp3_aih_len\n popa\n"     /* the clock at the real step */
        "push $0x43cc2e\n call *(%esp)\n add $4, %esp\n"
        "pusha\n mov gp3_aih_fr, %eax\n movl $10, (%eax)\n call *gp3_aih_len\n popa\n jmp 1f\n"
        "3: push $0x43cc2e\n call *(%esp)\n add $4, %esp\n"
        "1: push $0x402859\n call *(%esp)\n add $4, %esp\n ret\n");
}
/* testing (GP3_MIXED3): the two calls before the decisions (0x4372DD, 0x432C61) too, on even steps at 25.6 */
__attribute__((used)) uint32_t g_mx3_tgt __asm__("gp3_mx3_tgt") = 0;
#define MX3_STUB(name, tgt) \
__attribute__((naked)) static void name(void) { __asm__ volatile( \
    "push %eax\n mov gp3_aih_fr, %eax\n cmpl $5, (%eax)\n pop %eax\n jne 7f\n" \
    "push %eax\n push %edx\n push %ecx\n mov gp3_aih_clk, %eax\n mov (%eax), %eax\n xor %edx, %edx\n mov $20, %ecx\n div %ecx\n test $1, %eax\n pop %ecx\n pop %edx\n pop %eax\n jz 2f\n ret\n" \
    "2: pusha\n mov gp3_aih_fr, %eax\n movl $10, (%eax)\n call *gp3_aih_len\n popa\n" \
    "push $" #tgt "\n call *(%esp)\n add $4, %esp\n" \
    "pusha\n mov gp3_aih_fr, %eax\n movl $5, (%eax)\n call *gp3_aih_len\n popa\n ret\n" \
    "7: push $" #tgt "\n ret\n"); }
MX3_STUB(mx3a_stub, 0x4372dd)
MX3_STUB(mx3b_stub, 0x432c61)
int g_ai_world25 = 0;   /* [game] frame_rate_51_world: the whole race at 25.6, only the player's car at 51.2 */
static void mixed_install(void) {
    if (!getenv("GP3_MIXED") && !g_ai_world25) return;
    if (g_aih_dec != 0x43264c) { LOG("race at 25.6 with the player at 51.2: GP3 1.13 only for now"); return; }
    uint8_t *site = (uint8_t *)(uintptr_t)0x433c26;
    if (site[0] != 0xe8 || site + 5 + *(int32_t *)(site + 1) != (uint8_t *)(uintptr_t)0x4335b6) { LOG("testing: car move call differs"); return; }
    uint8_t p[5]; p[0] = 0xe8; int32_t rel = (int32_t)((uintptr_t)mixed_stub - (uintptr_t)(site + 5)); memcpy(p + 1, &rel, 4);
    if (getenv("GP3_MIXED3") || g_ai_world25) {
        uint8_t *q1 = (uint8_t *)(uintptr_t)0x433b94, *q2 = (uint8_t *)(uintptr_t)0x433b99; uint8_t pp[5]; int32_t r;
        pp[0] = 0xe8; r = (int32_t)((uintptr_t)mx3a_stub - (uintptr_t)(q1 + 5)); memcpy(pp + 1, &r, 4); plat_patch_code(q1, pp, 5);
        r = (int32_t)((uintptr_t)mx3b_stub - (uintptr_t)(q2 + 5)); memcpy(pp + 1, &r, 4); plat_patch_code(q2, pp, 5);
        LOG("testing: the calls before the decisions too, at 25.6"); }
    if (getenv("GP3_MIXED2") || g_ai_world25) { uint8_t *q = (uint8_t *)(uintptr_t)0x433c34; uint8_t pp[5]; pp[0] = 0xe9; int32_t r2 = (int32_t)((uintptr_t)mixed2_stub - (uintptr_t)(q + 5)); memcpy(pp + 1, &r2, 4); plat_patch_code(q, pp, 5); LOG("testing: the rest of the step too, at 25.6"); }
    plat_patch_code(site, p, 5); LOG("testing: computer cars move at 25.6 (every other step, a whole 25.6 step), the player's car at 51.2");
}
static void driver25_install(void) {
    if (!getenv("GP3_DRIVER25")) return;
    uint8_t *site = (uint8_t *)(uintptr_t)0x41bdcc;
    if (site[0] != 0xe8 || site + 5 + *(int32_t *)(site + 1) != (uint8_t *)(uintptr_t)0x41885f) { LOG("testing: driver call differs"); return; }
    uint8_t p[5]; p[0] = 0xe8; int32_t rel = (int32_t)((uintptr_t)driver25_stub - (uintptr_t)(site + 5)); memcpy(p + 1, &rel, 4);
    plat_patch_code(site, p, 5); LOG("testing: computer cars' driver runs with the 25.6 step length");
}
/* testing (GP3_STEPDUMP=file): every step (before the decisions), clock + the 4 wheel values and
   a few fields of every car */
__attribute__((used)) static void step_hook(void) {
#ifndef GP3_WIN
    static FILE *f; static int on = -1;
    if (on < 0) { const char *p = getenv("GP3_STEPDUMP"); on = p && (f = fopen(p, "wb")); }
    if (!on || (*(volatile uint8_t *)(uintptr_t)0x55929e & 0x80)) return;
    int32_t c = *(const int32_t *)(uintptr_t)0xb93fc4; if (c < 60000) return;
    fwrite(&c, 4, 1, f);
    for (int i = 0; i < 22; i++) { uint8_t *cr = (uint8_t *)(uintptr_t)(0xb96970 + 0x3a4 * i);
        fwrite(cr + 0x2f4, 4, 4, f); fwrite(cr + 0x9a, 2, 1, f); fwrite(cr + 0xb4, 2, 1, f); fwrite(cr + 0x6f, 1, 1, f); fwrite(cr + 0x7a, 1, 1, f);
        fwrite(cr + 0x18, 2, 1, f); fwrite(cr + 0x23c, 2, 1, f); fwrite(cr + 0x90, 2, 1, f); }
#endif
}
void gp3_ai_half(void) {
    const gp3_addrs_t *A = gp3_addrs();
    uint32_t at;
    uint32_t brake = 0x4186b8;
    if (A && A->fov_site == 0x4082fb) at = 0x433ba5;
    else if (A && A->fov_site == 0x490944) { at = 0x42dded; g_aih_fr = 0x7eee54; g_aih_clk = 0x57e1d4; g_aih_len = 0x40ebbc; g_aih_dec = 0x42c7b4; g_aih_dtv = 0x552c9c; brake = 0x410a5c; }
    else { LOG("AI at 25.6: needs GP3 1.13 or GP3 2000, not changed"); return; }
    uint8_t *site = (uint8_t *)(uintptr_t)at;
    if (site[0] != 0xe8 || site + 5 + *(int32_t *)(site + 1) != (uint8_t *)(uintptr_t)g_aih_dec) { LOG("AI at 25.6: code differs, not changed"); return; }
    uint8_t p[5]; p[0] = 0xe8; int32_t rel = (int32_t)((uintptr_t)aihalf_stub - (uintptr_t)(site + 5)); memcpy(p + 1, &rel, 4);
    plat_patch_code(site, p, 5);
    driver25_install();
    drvhold_install();
    mixed_install();
    if (getenv("GP3_AI_FIXED")) { g_aih_fixed = 1; LOG("testing: decisions every step with the 25.6 step length"); }
    LOG("AI at 25.6: at 51.2 frames/sec the computer drivers decide every other step, at the game's own step");
    /* Their brake: (target speed - speed) / step length, up to full brake. Made for 25.6 steps,
       at 51.2 it asked twice the brake for the same speed to lose, locking the front wheels
       (in a test race at Detroit: 16 lock-ups in 5 minutes instead of 0 to 4). It now divides by
       the length of a 25.6 step whenever the steps are shorter. TESTING ONLY (GP3_BRAKEFIX): a
       second test race showed no clear gain; races vary too much to tell from one each. */
    uint8_t *b = (uint8_t *)(uintptr_t)brake;
    if (b[0] == 0xf7 && b[1] == 0x3d && *(uint32_t *)(b + 2) == g_aih_dtv && getenv("GP3_BRAKEFIX") != NULL) {
        uint32_t na = (uint32_t)(uintptr_t)&g_brake_dt; plat_patch_code(b + 2, &na, 4);
        LOG("AI at 25.6: their brake works on 25.6 steps too");
    } else LOG("AI at 25.6: brake code differs, not changed");
}

/* ---- Wet track kept in saved games when GPxPatch has moved the wetness table ----------------
 * GP3 keeps how wet every stretch of track is in a table of 10 bytes per row of track surface
 * (one row per track and pit lane record; GP3 1.13 0xB9B992, GP3 2000 0x586126, room for 1290
 * rows); the track surface is drawn from it (wet bits of the 64-byte rows at 0x980BD8 / 0x646BAC)
 * and the grip comes from it. A saved game keeps that table at its fixed address. GPxPatch's
 * track length option moves the table to memory of its own (the 26 instructions that use it are
 * given the new address), so a saved game keeps the unused fixed copy and the track is dry after
 * loading. Here the table in use is written to gp3rt-saves\\<save>.wet in the game folder and put back
 * when that saved game is loaded, just before the game builds the track surface from it
 * (0x444262 / 0x4652A6, run as the track is set up). Nothing happens when the table is where the
 * game has it (the saved game then keeps it by itself). */
#include <stdio.h>
typedef struct {
    const char *name;
    uint32_t stat;                    /* the game's own table (10 bytes per row) */
    uint32_t init, initvar;           /* track surface set-up: "pushad; mov byte [initvar], 0" */
    uint32_t clock;                   /* race clock (saved with the game) */
    uint32_t trk_first, trk_end, pit_first, pit_end, rec;   /* -> records; record size */
    const uint32_t *sites;            /* the 26 immediates holding the table address */
} wet_build_t;
static const uint32_t g_wet_sites113[26] = { 0x411fc8, 0x41272c, 0x41288d, 0x412a6b, 0x412a84, 0x412abd, 0x412ad6, 0x412b02, 0x412b15,
    0x412b9b, 0x412fef, 0x41300a, 0x41302c, 0x421ccb, 0x422021, 0x427578, 0x43708e, 0x4376ef, 0x437783, 0x441f84, 0x441fb1, 0x441ff5,
    0x44253c, 0x442582, 0x4425c8, 0x457928 };
static const uint32_t g_wet_sites2k[26] = { 0x4093fe, 0x409b68, 0x409cc9, 0x409ea7, 0x409ec0, 0x409ef9, 0x409f12, 0x409f3e, 0x409f51,
    0x409fd7, 0x40a42b, 0x40a446, 0x40a468, 0x41a48e, 0x41a7e4, 0x42161f, 0x433928, 0x433f89, 0x43401d, 0x462fc8, 0x462ff5, 0x463039,
    0x463580, 0x4635c6, 0x46360c, 0x4c055c };
static const wet_build_t g_wet_b[2] = {
    { "GP3 1.13", 0xb9b992, 0x444262, 0x9809bd, 0xb93fc4, 0x582e14, 0x5619d4, 0x582e10, 0x561a00, 208, g_wet_sites113 },
    { "GP3 2000", 0x586126, 0x4652a6, 0x646991, 0x57e1d4, 0x8f6ab8, 0x8d5090, 0x8f6ab4, 0x8d50bc, 228, g_wet_sites2k },
};
#define WET_ROW 10
#define WET_MAXROWS 16384
static const wet_build_t *wet_build(void) {
    const gp3_addrs_t *A = gp3_addrs();
    if (!A) return NULL;
    return A->fov_site == 0x490944 ? &g_wet_b[1] : A->fov_site == 0x4082fb ? &g_wet_b[0] : NULL;
}
/* the table address the game uses now: the one most of the 26 instructions hold */
static uint32_t wet_live(const wet_build_t *B) {
    uint32_t v[26]; int best = 0; uint32_t bv = 0;
    for (int i = 0; i < 26; i++) v[i] = *(const uint32_t *)(uintptr_t)B->sites[i];
    for (int i = 0; i < 26; i++) { int n = 0; for (int j = 0; j < 26; j++) n += v[j] == v[i]; if (n > best) { best = n; bv = v[i]; } }
    return best >= 20 ? bv : 0;
}
static int wet_rows_in(uint32_t first, uint32_t end, uint32_t rec, int *mx) {
    if (!first || end <= first || (end - first) % rec || (end - first) / rec > WET_MAXROWS) return 0;
    for (uint32_t r = first; r < end; r += rec) { int i = *(const uint16_t *)(uintptr_t)(r + 0x7a); if (i + 1 > *mx) *mx = i + 1; }
    return 1;
}
/* rows of the table: the highest row number of the track and pit lane records, plus one */
static int wet_rows(const wet_build_t *B) {
    int mx = 0;
    uint32_t tf = *(const uint32_t *)(uintptr_t)B->trk_first, te = *(const uint32_t *)(uintptr_t)B->trk_end;
    uint32_t pf = *(const uint32_t *)(uintptr_t)B->pit_first, pe = *(const uint32_t *)(uintptr_t)B->pit_end;
    if (!wet_rows_in(tf, te, B->rec, &mx) || !wet_rows_in(pf, pe, B->rec, &mx)) return 0;
    return mx > 0 && mx <= WET_MAXROWS ? mx : 0;
}
static int wet_file_hash(const char *path, uint32_t *size, uint32_t *hash) {
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    uint8_t buf[8192]; size_t n; uint32_t h = 2166136261u, s = 0;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) { for (size_t i = 0; i < n; i++) h = (h ^ buf[i]) * 16777619u; s += (uint32_t)n; }
    fclose(f); *size = s; *hash = h; return 1;
}
typedef struct { char magic[8]; uint32_t ver, build, save_size, save_hash, clock, rows, rowsize; } wet_hdr_t;
/* the kept table: <game folder>\gp3rt-saves\<save path, \ / : as _>.wet (out of the save folder:
   the game's load list shows any file whose name contains the save extension) */
extern int plat_mkdir(const char *path);
static void wet_side_name(const char *path, char *out, size_t n, int mk) {
#ifdef GP3_WIN
    const char sep = '\\';
#else
    const char sep = '/';
#endif
    snprintf(out, n, "%s%cgp3rt-saves", g_game_dir, sep);
    if (mk) plat_mkdir(out);
    size_t l = strlen(out); if (l + 2 < n) { out[l++] = sep; out[l] = 0; }
    for (const char *p = path; *p && l + 5 < n; p++) out[l++] = (*p == '\\' || *p == '/' || *p == ':') ? '_' : *p;
    out[l] = 0; snprintf(out + l, n - l, ".wet");
}
static void wh_reset(void);
static uint8_t *g_wet_data; static wet_hdr_t g_wet_pend; static int g_wet_pending;
static uint32_t g_wet_check_at; static int g_wet_said_home;
/* the game has written a saved game (path): keep the table in use next to it */
void gp3_wet_saved(const char *path) {
    const wet_build_t *B = wet_build(); if (!B || !path) return;
    uint32_t live = wet_live(B);
    if (!live || live == B->stat) {
        if (!g_wet_said_home) { g_wet_said_home = 1; LOG("wet track in saved games: the wetness table is the game's own on this track, the saved game keeps it"); }
        return;
    }
    int rows = wet_rows(B);
    if (!rows) { LOG("wet track in saved games: track records not readable, %s.gp3rt not written", path); return; }
    wet_hdr_t h; memset(&h, 0, sizeof h); memcpy(h.magic, "GP3RTWET", 8);
    h.ver = 1; h.build = (uint32_t)(B - g_wet_b) + 1; h.clock = *(const uint32_t *)(uintptr_t)B->clock; h.rows = (uint32_t)rows; h.rowsize = WET_ROW;
    if (!wet_file_hash(path, &h.save_size, &h.save_hash)) { LOG("wet track in saved games: %s could not be read back", path); return; }
    char fn[2200]; wet_side_name(path, fn, sizeof fn, 1);
    { char old[1100]; snprintf(old, sizeof old, "%s.gp3rt", path); remove(old); }   /* teste 36 kept it beside the save */
    FILE *f = fopen(fn, "wb");
    if (!f) { LOG("wet track in saved games: %s could not be written", fn); return; }
    int ok = fwrite(&h, sizeof h, 1, f) == 1 && fwrite((const void *)(uintptr_t)live, WET_ROW, rows, f) == (size_t)rows;
    ok = !fclose(f) && ok;
    int wet = 0; for (int i = 0; i < rows; i++) { const uint8_t *r = (const uint8_t *)(uintptr_t)live + i * WET_ROW; if ((r[0] | r[1]) & 0xf0) wet++; }
    LOG("wet track in saved games: %s %s (%d rows, %d of them wet; table moved by GPxPatch to %08x)", fn, ok ? "written" : "NOT written", rows, wet, live);
}
/* the game is loading a saved game (path): its table is put back when the track is set up */
void gp3_wet_loaded(const char *path) {
    const wet_build_t *B = wet_build(); if (!B || !path) return;
    g_wet_pending = 0;
    char fn[2200]; wet_side_name(path, fn, sizeof fn, 0);
    FILE *f = fopen(fn, "rb");
    if (!f) {   /* teste 36 kept it beside the save, where the game's load list shows it: moved */
        char old[1100]; snprintf(old, sizeof old, "%s.gp3rt", path);
        if (!(f = fopen(old, "rb"))) return;
        fclose(f); wet_side_name(path, fn, sizeof fn, 1);
        if (rename(old, fn)) snprintf(fn, sizeof fn, "%s", old);
        else LOG("wet track in saved games: %s moved to %s", old, fn);
        if (!(f = fopen(fn, "rb"))) return;
    }
    wet_hdr_t h; uint8_t *d = NULL; uint32_t sz, hs;
    int ok = fread(&h, sizeof h, 1, f) == 1 && !memcmp(h.magic, "GP3RTWET", 8) && h.ver == 1 && h.rowsize == WET_ROW
             && h.rows && h.rows <= WET_MAXROWS && h.build == (uint32_t)(B - g_wet_b) + 1
             && (d = malloc(h.rows * WET_ROW)) && fread(d, WET_ROW, h.rows, f) == h.rows;
    fclose(f);
    if (!ok) { free(d); LOG("wet track in saved games: %s is not for this game, left out", fn); return; }
    if (!wet_file_hash(path, &sz, &hs) || sz != h.save_size || hs != h.save_hash) {
        free(d); LOG("wet track in saved games: %s belongs to an older version of this saved game, left out", fn); return;
    }
    free(g_wet_data); g_wet_data = d; g_wet_pend = h; g_wet_pending = 1;
    wh_reset();   /* another race: the kept wetness is not its own */
    LOG("wet track in saved games: %s read (%u rows), put back when the track is set up", fn, h.rows);
}
int g_wet_late;
__attribute__((used)) uint32_t g_wet_var __asm__("gp3_wet_var") = 0;
__attribute__((used)) static void wet_apply(void) __asm__("gp3_wet_apply");
__attribute__((used)) static void wet_apply(void) {
    wh_reset();   /* a track being set up: a new session */
    if (!g_wet_pending) return;
    const wet_build_t *B = wet_build(); if (!B) return;
    uint32_t live = wet_live(B), clk = *(const uint32_t *)(uintptr_t)B->clock;
    int rows = wet_rows(B);
    if (clk != g_wet_pend.clock) return;   /* not the loaded race (yet): the clock comes from the save */
    g_wet_pending = 0;
    if (!live || live == B->stat) { LOG("wet track in saved games: the table is the game's own now, nothing put back"); return; }
    if ((uint32_t)rows != g_wet_pend.rows) { LOG("wet track in saved games: the track has %d rows, the saved table %u: not put back", rows, g_wet_pend.rows); return; }
    memcpy((void *)(uintptr_t)live, g_wet_data, rows * WET_ROW);
    int wet = 0; for (int i = 0; i < rows; i++) if ((g_wet_data[i * WET_ROW] | g_wet_data[i * WET_ROW + 1]) & 0xf0) wet++;
    LOG("wet track in saved games: wetness put back (%d rows, %d of them wet)", rows, wet);
    g_wet_check_at = 1;
}
__attribute__((naked)) static void wet_stub(void) {
    __asm__ volatile("pusha\n pushf\n call gp3_wet_apply\n popf\n popa\n"
                     "push %eax\n mov gp3_wet_var, %eax\n movb $0, (%eax)\n pop %eax\n ret\n");
}

/* Wetness through the replay (GP3 1.13). The replay runs the race again from snapshots of the
   game's state block, and the game's own table is inside that block. Moved by GPxPatch it is not,
   so every replay started from the wetness the last one left, and each showed a different race
   (and the live race went on with it after the replay). Here the moved table is kept, as it
   changes, against the race clock, and put back whenever a snapshot is restored (0x47F02C,
   also when the replay ends and the live race comes back). Changes are kept as changed rows, with
   a full copy every 64 versions. */
#define WH_KEY 64
typedef struct { int32_t clock; uint32_t off, n; } wh_ver_t;   /* rows changed: n x (uint16 row + 10 bytes) at off; n = 0xffffffff full */
static wh_ver_t *g_wh; static int g_wh_n, g_wh_cap;
static uint8_t *g_wh_buf; static uint32_t g_wh_len, g_wh_bcap;
static uint8_t *g_wh_cur; static int g_wh_rows; static uint32_t g_wh_addr; static int32_t g_wh_last = -1; static int g_wh_full, g_wh_on;
static uint32_t g_wh_restores;
static void wh_reset(void) { g_wh_n = 0; g_wh_len = 0; g_wh_last = -1; g_wh_full = 0; free(g_wh_cur); g_wh_cur = NULL; g_wh_rows = 0; }
static int wh_put(const void *d, uint32_t n) {
    if (g_wh_len + n > g_wh_bcap) {
        uint32_t nc = g_wh_bcap ? g_wh_bcap * 2 : 1 << 20; while (nc < g_wh_len + n) nc *= 2;
        if (nc > (96u << 20)) { if (!g_wh_full) { g_wh_full = 1; LOG("wet track in the replay: 96 MB of wetness history used, no more is kept this session"); } return 0; }
        uint8_t *nb = realloc(g_wh_buf, nc); if (!nb) return 0; g_wh_buf = nb; g_wh_bcap = nc;
    }
    memcpy(g_wh_buf + g_wh_len, d, n); g_wh_len += n; return 1;
}
#define INREPLAY113 (*(volatile uint8_t *)(uintptr_t)0x55929e & 0x80)
/* every picture of the live race: keep the moved table if it changed */
static void wh_record(void) {
    if (INREPLAY113) return;
    const wet_build_t *B = wet_build(); if (!B) return;
    uint32_t live = wet_live(B); if (!live || live == B->stat) return;
#ifndef GP3_WIN
    {   /* testing: the track dries at once at this race time (GP3_WET_DRYTEST=ms) */
        static int32_t at = -2; if (at == -2) at = getenv("GP3_WET_DRYTEST") ? atoi(getenv("GP3_WET_DRYTEST")) : -1;
        if (at >= 0 && *(const int32_t *)(uintptr_t)B->clock >= at) { at = -1; uint8_t *w = (uint8_t *)(uintptr_t)live; int rows = wet_rows(B); for (int r = 0; r < rows; r++) { w[r * WET_ROW] &= 0x0f; w[r * WET_ROW + 1] &= 0x0f; } LOG("testing: track dried at %d s", *(const int32_t *)(uintptr_t)B->clock / 1000); }
    }
#endif
    if (!g_wh_on || g_wh_full) return;
    int32_t c = *(const int32_t *)(uintptr_t)B->clock;
    if (c < g_wh_last - 2000 || live != g_wh_addr) wh_reset();          /* a new session, or the table moved again */
    if (!g_wh_cur) { int rows = wet_rows(B); if (!rows) return; g_wh_rows = rows; g_wh_addr = live; g_wh_cur = malloc(rows * WET_ROW); if (!g_wh_cur) return; }
    g_wh_last = c;
    const uint8_t *t = (const uint8_t *)(uintptr_t)live; int rows = g_wh_rows;

    if (g_wh_n && !memcmp(t, g_wh_cur, rows * WET_ROW)) return;
    if (g_wh_n == g_wh_cap) { int nc = g_wh_cap ? g_wh_cap * 2 : 1024; wh_ver_t *nv = realloc(g_wh, nc * sizeof *nv); if (!nv) return; g_wh = nv; g_wh_cap = nc; }
    wh_ver_t v = { c, g_wh_len, 0 };
    if (g_wh_n % WH_KEY == 0) { v.n = 0xffffffffu; if (!wh_put(t, rows * WET_ROW)) return; }
    else for (int r = 0; r < rows; r++) {
        if (!memcmp(t + r * WET_ROW, g_wh_cur + r * WET_ROW, WET_ROW)) continue;
        uint16_t ri = (uint16_t)r; if (!wh_put(&ri, 2) || !wh_put(t + r * WET_ROW, WET_ROW)) return; v.n++;
    }
    memcpy(g_wh_cur, t, rows * WET_ROW);
    g_wh[g_wh_n++] = v;
    if (g_wh_n == 1) LOG("wet track in the replay: keeping the wetness (table moved by GPxPatch to %08x, %d rows) for the replay", live, rows);
}
/* a snapshot was put back: the table as it was at that moment of the race */
__attribute__((used)) static void wh_restore(void) __asm__("gp3_wh_restore");
/* Taking and putting back a snapshot both go 0x47EFC1 (pointers made relative), block copied,
   0x47F02C (absolute again). Put back = the race clock changed in between; taken = it did not */
__attribute__((used)) int32_t g_wh_clk0 __asm__("gp3_wh_clk0") = -1;
__attribute__((used)) static void wh_restore(void) {
    int32_t c0 = g_wh_clk0; g_wh_clk0 = -1;
    if (c0 == *(const int32_t *)(uintptr_t)0xb93fc4) return;
    if (!g_wh_on || !g_wh_n || !g_wh_cur) return;
    const wet_build_t *B = wet_build(); if (!B) return;
    uint32_t live = wet_live(B); if (live != g_wh_addr) return;
    int32_t c = *(const int32_t *)(uintptr_t)B->clock;
    int lo = 0, hi = g_wh_n - 1, v = -1;
    while (lo <= hi) { int m = (lo + hi) / 2; if (g_wh[m].clock <= c) { v = m; lo = m + 1; } else hi = m - 1; }
    if (v < 0) return;
    uint8_t *t = (uint8_t *)(uintptr_t)live; int rows = g_wh_rows;
    int k = v - v % WH_KEY;
    memcpy(t, g_wh_buf + g_wh[k].off, rows * WET_ROW);
    for (int i = k + 1; i <= v; i++) {
        const uint8_t *p = g_wh_buf + g_wh[i].off;
        for (uint32_t j = 0; j < g_wh[i].n; j++, p += 2 + WET_ROW) { uint16_t r; memcpy(&r, p, 2); if (r < rows) memcpy(t + r * WET_ROW, p + 2, WET_ROW); }
    }
    if (++g_wh_restores <= 3 || getenv("GP3_WET_DEBUG")) {
        int wet = 0; for (int r = 0; r < rows; r++) wet += ((t[r * WET_ROW] | t[r * WET_ROW + 1]) & 0xf0) != 0;
        LOG("wet track in the replay: snapshot at %d.%03d s put back with its wetness (%d rows wet)%s", c / 1000, c % 1000, wet, g_wh_restores == 3 ? " (further ones not logged)" : "");
    }
}
__attribute__((used)) uint32_t g_wh_call __asm__("gp3_wh_call") = 0;
__attribute__((used)) uint32_t g_wh_back __asm__("gp3_wh_back") = 0;
__attribute__((used)) uint32_t g_wh_call2 __asm__("gp3_wh_call2") = 0;
__attribute__((used)) uint32_t g_wh_back2 __asm__("gp3_wh_back2") = 0;
__attribute__((naked)) static void wh_save_stub(void) {
    __asm__ volatile("push %eax\n mov 0xb93fc4, %eax\n mov %eax, gp3_wh_clk0\n pop %eax\n pusha\n call *gp3_wh_call2\n jmp *gp3_wh_back2\n");
}
__attribute__((naked)) static void wh_stub(void) {
    __asm__ volatile("pusha\n pushf\n call gp3_wh_restore\n popf\n popa\n"
                     "pusha\n call *gp3_wh_call\n jmp *gp3_wh_back\n");
}
static void wh_install(void) {
    const gp3_addrs_t *A = gp3_addrs();
    if (!A || A->fov_site != 0x4082fb) return;                    /* GP3 1.13 */
    uint8_t *f = (uint8_t *)(uintptr_t)0x47f02c, *f2 = (uint8_t *)(uintptr_t)0x47efc1;
    if (f[0] != 0x60 || f[1] != 0xe8 || f2[0] != 0x60 || f2[1] != 0xe8) { LOG("wet track in the replay: snapshot code at 47efc1/47f02c differs, not installed"); return; }
    {   g_wh_call2 = (uint32_t)(uintptr_t)(f2 + 6 + *(int32_t *)(f2 + 2)); g_wh_back2 = (uint32_t)(uintptr_t)(f2 + 6);
        uint8_t q[6]; q[0] = 0xe9; int32_t r2 = (int32_t)((uintptr_t)wh_save_stub - (uintptr_t)(f2 + 5)); memcpy(q + 1, &r2, 4); q[5] = 0x90;
        plat_patch_code(f2, q, 6); }
    g_wh_call = (uint32_t)(uintptr_t)(f + 6 + *(int32_t *)(f + 2)); g_wh_back = (uint32_t)(uintptr_t)(f + 6);
    uint8_t p[6]; p[0] = 0xe9; int32_t rel = (int32_t)((uintptr_t)wh_stub - (uintptr_t)(f + 5)); memcpy(p + 1, &rel, 4); p[5] = 0x90;
    plat_patch_code(f, p, 6);
    g_wh_on = !getenv("GP3_NO_WETHIST");
}
/* at the first picture, after GPxPatch's own changes */
void gp3_wet_install(void) {
    const wet_build_t *B = wet_build(); if (!B) return;
    uint8_t *f = (uint8_t *)(uintptr_t)B->init;
    uint8_t want[8] = { 0x60, 0xc6, 0x05, 0, 0, 0, 0, 0x00 }; memcpy(want + 3, &B->initvar, 4);
    if (memcmp(f, want, 8)) { LOG("wet track in saved games: the track surface set-up at %06x was changed by another tool, not installed", B->init); return; }
    g_wet_var = B->initvar;
    uint8_t p[7]; p[0] = 0xe8; int32_t rel = (int32_t)((uintptr_t)wet_stub - (uintptr_t)(f + 1 + 5)); memcpy(p + 1, &rel, 4); p[5] = p[6] = 0x90;
    plat_patch_code(f + 1, p, 7);
    uint32_t live = wet_live(B);
    LOG("wet track in saved games: on (table %s%08x)", live && live != B->stat ? "moved by GPxPatch, now at " : "at ", live);
    wh_install();
}
/* a few seconds after putting it back: is it still there? (diagnostic) */
#ifndef GP3_WIN
/* testing (GP3 1.13, GP3_INCIDENTS): computer cars that suddenly lose speed (spin, crash, off into
   the gravel) and cars that drop out. Speed from the positions every 0.5 s of race time; an
   incident = from over 25 m/s to under 40% of it in 0.5 s, away (80 m) from the player's car. */
static void incidents(void) {
    static int on = -1; if (on < 0) on = getenv("GP3_INCIDENTS") != NULL; if (!on) return;
    static int32_t lastb = -1, cool[22]; static float px[22], pz[22], pv[22], h1[22], h2[22]; static uint8_t pf[22]; static int n_inc, n_out;
    int32_t c = *(const int32_t *)(uintptr_t)0xb93fc4; int32_t b = c / 500;
    if (INREPLAY113 || b == lastb) return;
    int first = lastb < 0 || b != lastb + 1; lastb = b;
    uint32_t me = *(const uint32_t *)(uintptr_t)0xb9fae0;
    float mx = 0, mz = 0; if (me) { mx = (*(int32_t *)(uintptr_t)me >> 5) / 1365.f; mz = (*(int32_t *)(uintptr_t)(me + 4) >> 5) / 1365.f; }
    float ax[22], az[22];
    for (int i = 0; i < 22; i++) { uint32_t cr = 0xb96970 + 0x3a4 * i; ax[i] = (*(int32_t *)(uintptr_t)cr >> 5) / 1365.f; az[i] = (*(int32_t *)(uintptr_t)(cr + 4) >> 5) / 1365.f; }
    for (int i = 0; i < 22; i++) {
        uint32_t cr = 0xb96970 + 0x3a4 * i;
        float x = ax[i], z = az[i];
        float nd = 1e9f; int nj = -1; for (int j = 0; j < 22; j++) { if (j == i) continue; float dd = (ax[j] - x) * (ax[j] - x) + (az[j] - z) * (az[j] - z); if (dd < nd) { nd = dd; nj = j; } }
        nd = sqrtf(nd);
        uint8_t fl = *(uint8_t *)(uintptr_t)(cr + 0x7a);
        float v = first ? 0 : sqrtf((x - px[i]) * (x - px[i]) + (z - pz[i]) * (z - pz[i])) / 0.5f;
        if (!first && cr != me) {
            if ((fl & 0x80) && !(pf[i] & 0x80)) { n_out++; LOG("incident: t=%d.%d car %d OUT (flags %02x) speeds %.0f %.0f %.0f %.0f m/s, %.0f m from the player, nearest car %d at %.1f m, at %.0f,%.0f [out %d]", c / 1000, (c % 1000) / 100, i, fl, h2[i], h1[i], pv[i], v, sqrtf((x - mx) * (x - mx) + (z - mz) * (z - mz)), nj, nd, x, z, n_out); }
            float dm = sqrtf((x - mx) * (x - mx) + (z - mz) * (z - mz));
            float hm = pv[i] > h1[i] ? pv[i] : h1[i]; if (h2[i] > hm) hm = h2[i];
            if (hm > 20 && v < hm * 0.5f && !(fl & 0xa0) && dm > 80 && c > cool[i]) {
                n_inc++; cool[i] = c + 5000;
                LOG("incident: t=%d.%d car %d %.0f -> %.0f m/s at %.0f,%.0f (flags %02x), nearest car %d at %.1f m [incidents %d]", c / 1000, (c % 1000) / 100, i, hm, v, x, z, fl, nj, nd, n_inc);
            }
        }
        px[i] = x; pz[i] = z; h2[i] = h1[i]; h1[i] = pv[i]; pv[i] = v > 120 ? 0 : v; pf[i] = fl;
        if (first) h1[i] = h2[i] = 0;
    }
}
#endif
#ifndef GP3_WIN
/* testing (GP3_DTFIX=addr,addr..): these "idiv/div [step length]" use the 25.6 step length instead */
__attribute__((used)) static uint32_t g_dt_ref = 0xa00;
static void dtfix_install(void) {
    static int done; if (done) return; done = 1;
    const char *e = getenv("GP3_DTFIX"); if (!e) return;
    char buf[512]; snprintf(buf, sizeof buf, "%s", e);
    for (char *t = strtok(buf, ","); t; t = strtok(NULL, ",")) {
        uint32_t a = (uint32_t)strtoul(t, NULL, 16); uint8_t *p = (uint8_t *)(uintptr_t)a;
        if (p[0] == 0xf7 && (p[1] == 0x3d || p[1] == 0x35) && *(uint32_t *)(p + 2) == 0x531988) {
            uint32_t na = (uint32_t)(uintptr_t)&g_dt_ref; plat_patch_code(p + 2, &na, 4); LOG("testing: %x divides by the 25.6 step length", a);
        } else LOG("testing: %x is not a division by the step length", a);
    }
}
/* testing: wheel-over-limit (0x231 bit 0x10) starts, counted live */
static void flagcount(void) {
    static int on = -1; if (on < 0) on = getenv("GP3_INCIDENTS") != NULL; if (!on) return;
    static uint8_t pv[22]; static int n; static int32_t last = -1, rep;
    int32_t c = *(const int32_t *)(uintptr_t)0xb93fc4; if (c == last || INREPLAY113) return; last = c;
    if (c < 60000) { memset(pv, 0, 22); n = 0; rep = 120000; return; }
    for (int i = 0; i < 22; i++) { uint8_t v = *(uint8_t *)(uintptr_t)(0xb96970 + 0x3a4 * i + 0x231) & 0x10; if (v && !pv[i] && i != 5) n++; pv[i] = v; }
    if (c >= rep) { LOG("wheel-over-limit starts: %d in %d s of race (from 60 s)", n, (c - 60000) / 1000); rep += 60000; }
}
/* testing (GP3_RNGSTAT): who asks the game's random numbers (0x40A77A), how often per race second */
#define RNG_N 128
static uint32_t g_rng_ra[RNG_N], g_rng_cnt[RNG_N];
__attribute__((used)) static void rng_count(uint32_t ra) __asm__("gp3_rng_count");
__attribute__((used)) static void rng_count(uint32_t ra) {
    if (INREPLAY113) return;
    for (int i = 0; i < RNG_N; i++) { if (g_rng_ra[i] == ra) { g_rng_cnt[i]++; return; } if (!g_rng_ra[i]) { g_rng_ra[i] = ra; g_rng_cnt[i] = 1; return; } }
}
__attribute__((naked)) static void rng_stub(void) {
    __asm__ volatile("pusha\n push 32(%esp)\n call gp3_rng_count\n add $4, %esp\n popa\n"
                     "push %edx\n .byte 0x66, 0xa1\n .long 0xb9402a\n push $0x40a781\n ret\n");
}
static void rng_report(void) {
    static int on = -1; static int32_t t0 = -1, next;
    if (on < 0) { on = getenv("GP3_RNGSTAT") != NULL; if (on) { uint8_t *f = (uint8_t *)(uintptr_t)0x40a77a; uint8_t pt[7]; pt[0] = 0xe9; int32_t r = (int32_t)((uintptr_t)rng_stub - (uintptr_t)(f + 5)); memcpy(pt + 1, &r, 4); pt[5] = pt[6] = 0x90; plat_patch_code(f, pt, 7); } }
    if (!on) return;
    int32_t c = *(const int32_t *)(uintptr_t)0xb93fc4;
    if (c < 60000) { memset(g_rng_cnt, 0, sizeof g_rng_cnt); t0 = -1; return; }
    if (t0 < 0) { t0 = c; next = c + 120000; memset(g_rng_cnt, 0, sizeof g_rng_cnt); return; }
    if (c < next) return;
    next = c + 120000; float sec = (c - t0) / 1000.f;
    char ln[4096]; int k = 0;
    for (int i = 0; i < RNG_N && g_rng_ra[i]; i++) if (g_rng_cnt[i]) k += snprintf(ln + k, sizeof ln - k, " %x:%.2f", g_rng_ra[i] - 5, g_rng_cnt[i] / sec);
    LOG("rng per race second over %.0f s:%s", sec, ln);
}
#endif
/* testing (GP3_CARDUMP=file): all 22 car records + the race clock, every step, to a file */
static void cardump(void) {
    static FILE *f; static int on = -1; static int32_t last = -1;
    if (on < 0) { const char *p = getenv("GP3_CARDUMP"); on = p != NULL; if (on) f = fopen(p, "wb"); if (!f) on = 0; }
    if (!on || INREPLAY113) return;
    int32_t c = *(const int32_t *)(uintptr_t)0xb93fc4; if (c == last) return; last = c;
    fwrite(&c, 4, 1, f); fwrite((void *)(uintptr_t)0xb96970, 0x3a4, 22, f);
}
void gp3_wet_tick(uint32_t now_ms) {
#ifndef GP3_WIN
    dtfix_install();
    cardump();
    rng_report();
    flagcount();
    incidents();
#endif
    wh_record();
    {   /* testing: where the cars are every 5 s of race time, live and in the replay (GP3_POS_TRACE) */
        static int on = -1; static int32_t last = -1;
        if (on < 0) on = getenv("GP3_POS_TRACE") != NULL;
        const gp3_addrs_t *A = gp3_addrs();
        if (on && A && A->fov_site == 0x4082fb) {
            int32_t c = *(const int32_t *)(uintptr_t)0xb93fc4, b = c / 5000;
            if (b != last && c % 5000 < 400) {
                last = b; uint32_t h = 2166136261u; char ln[300]; int k = 0;
                for (int i = 0; i < 22; i++) { uint32_t cr = 0xb96970 + 0x3a4 * i; int32_t x = *(int32_t *)(uintptr_t)cr, z = *(int32_t *)(uintptr_t)(cr + 4);
                    h = (h ^ (uint32_t)x) * 16777619u; h = (h ^ (uint32_t)z) * 16777619u;
                    if (i < 4) k += snprintf(ln + k, sizeof ln - k, " %d,%d", x >> 10, z >> 10); }
                LOG("pos %s t=%d.%03d hash %08x%s", INREPLAY113 ? "replay" : "live", c / 1000, c % 1000, h, ln);
            }
        }
    }
    if (!g_wet_check_at) return;
    if (g_wet_check_at == 1) { if (getenv("GP3_WET_DEBUG")) LOG("wet track: check armed at %u", now_ms); g_wet_check_at = now_ms + 5000; if (g_wet_check_at < 2) g_wet_check_at = 2; return; }
    if ((int32_t)(now_ms - g_wet_check_at) < 0) return;
    g_wet_check_at = 0;
    const wet_build_t *B = wet_build(); if (!B || !g_wet_data) return;
    uint32_t live = wet_live(B); int rows = (int)g_wet_pend.rows, wet = 0, was = 0;
    if (!live || live == B->stat) return;
    for (int i = 0; i < rows; i++) {
        const uint8_t *r = (const uint8_t *)(uintptr_t)live + i * WET_ROW;
        wet += ((r[0] | r[1]) & 0xf0) != 0; was += ((g_wet_data[i * WET_ROW] | g_wet_data[i * WET_ROW + 1]) & 0xf0) != 0;
    }
    LOG("wet track in saved games: 5 s later %d rows wet (%d when put back)", wet, was);
}

#ifndef GP3_WIN
/* testing (Linux): the 26 instructions get the address of a table of our own */
void gp3_wet_sim_move(void) {
    const wet_build_t *B = wet_build(); if (!B) return;
    static uint8_t *t; if (!t) t = calloc(WET_MAXROWS, WET_ROW);
    uint32_t a = (uint32_t)(uintptr_t)t;
    for (int i = 0; i < 26; i++) plat_patch_code((void *)(uintptr_t)B->sites[i], &a, 4);
    LOG("testing: wetness table moved to %08x", a);
}
#endif
