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
