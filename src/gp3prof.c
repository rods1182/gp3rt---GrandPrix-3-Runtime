/* Shape cost profiler (GP3 1.13, a test tool). Every 3D object the game draws goes through
 * 0x476864 (ax = shape number: 0 = car, small numbers = track objects, people, pit crew...;
 * the shape itself is 0xB41BA4[ax]). This times each call with the CPU's cycle counter (time of
 * nested shape calls is given to the inner shape) and every 5 seconds logs the shapes that cost
 * the most: calls per second, milliseconds per second, and the share of the time the game
 * thread was busy. [debug] profile_shapes=1 (Windows), GP3RT_PROFILE=1 (headless). */
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "rt.h"
#include "gamepatch.h"

int plat_patch_code(void *addr, const void *bytes, int n);

#define NSH 160            /* shape numbers -16 .. 143 */
#define BIAS 16
static uint64_t g_cyc[NSH], g_calls[NSH], g_child_all;
static struct { uint64_t t, child; uint32_t ret; int idx; } g_st[64];
static int g_d;
static uint64_t g_t0_us, g_t0_cyc, g_cyc_total;
static int g_on;
/* the game's own work per picture: from the end of one present to the start of the next */
static uint64_t g_busy_us, g_wait_us, g_last_end, g_pres_start; static uint32_t g_frames;
void gp3prof_present(int end) {
    if (!g_on) return;
    uint64_t t = rt_now_us();
    if (!end) { if (g_last_end) g_busy_us += t - g_last_end; g_pres_start = t; g_frames++; }
    else { g_wait_us += t - g_pres_start; g_last_end = t; }
}

static inline uint64_t rdtsc(void) { uint32_t lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); return ((uint64_t)hi << 32) | lo; }
void prof_exit(void);
void prof_enter_c(uint32_t *slot, uint32_t eaxv) __asm__("gp3_prof_enter_c");
uint32_t prof_exit_c(void) __asm__("gp3_prof_exit_c");

__attribute__((used)) void prof_enter_c(uint32_t *slot, uint32_t eaxv) {
    if (g_d >= 64) return;
    int idx = (int16_t)(eaxv & 0xffff);
    g_st[g_d].idx = idx; g_st[g_d].ret = *slot; g_st[g_d].child = 0; g_st[g_d].t = rdtsc();
    *slot = (uint32_t)(uintptr_t)prof_exit;
    g_d++;
}
static void report(void) {
    uint64_t now = rt_now_us(), cyc = rdtsc();
    if (!g_t0_us) { g_t0_us = now; g_t0_cyc = cyc; return; }
    if (now - g_t0_us < 5000000) return;
    double us = (double)(now - g_t0_us), cyc_per_us = (double)(cyc - g_t0_cyc) / us, sec = us / 1e6;
    uint64_t tot = 0; for (int i = 0; i < NSH; i++) tot += g_cyc[i];
    double step_ms = 1000.0 * *(int32_t *)(uintptr_t)0xb27a50 / 256.0;
    rt_log(0, "shape profile (%.1f s): all 3D objects %.1f ms per second of play; per picture the game works %.1f ms, "
              "presenting/waiting %.1f ms (game step %.1f ms: busy %.0f%%)", sec, tot / cyc_per_us / 1000.0 / sec,
              g_frames ? g_busy_us / 1000.0 / g_frames : 0.0, g_frames ? g_wait_us / 1000.0 / g_frames : 0.0, step_ms,
              g_frames ? 100.0 * g_busy_us / 1000.0 / g_frames / step_ms : 0.0);
    g_busy_us = g_wait_us = 0; g_frames = 0;
    for (int k = 0; k < 12; k++) {
        int best = -1; for (int i = 0; i < NSH; i++) if (g_cyc[i] && (best < 0 || g_cyc[i] > g_cyc[best])) best = i;
        if (best < 0) break;
        int idx = best - BIAS;
        uint32_t shp = (idx >= -8 && idx < 128) ? *(uint32_t *)(uintptr_t)(0xb41ba4 + 4 * idx) : 0;
        rt_log(0, "  shape %4d (data %08X): %7.1f calls/s %6.2f ms/s  (%4.1f%%)", idx, shp, g_calls[best] / sec,
               g_cyc[best] / cyc_per_us / 1000.0 / sec, tot ? 100.0 * g_cyc[best] / tot : 0.0);
        g_cyc[best] = 0;
    }
    memset(g_cyc, 0, sizeof g_cyc); memset(g_calls, 0, sizeof g_calls);
    g_t0_us = now; g_t0_cyc = cyc;
}
__attribute__((used)) uint32_t prof_exit_c(void) {
    uint64_t t = rdtsc();
    g_d--;
    uint64_t el = t - g_st[g_d].t, ex = el > g_st[g_d].child ? el - g_st[g_d].child : 0;
    int i = g_st[g_d].idx + BIAS; if (i < 0) i = 0; if (i >= NSH) i = NSH - 1;
    g_cyc[i] += ex; g_calls[i]++;
    if (g_d > 0) g_st[g_d - 1].child += el;
    uint32_t r = g_st[g_d].ret;
    if (g_d == 0) report();
    return r;
}
__attribute__((naked)) static void prof_enter(void) {
    __asm__ volatile(
        "pushf\n pusha\n"
        "mov 28(%esp), %edx\n lea 36(%esp), %eax\n push %edx\n push %eax\n call gp3_prof_enter_c\n add $8, %esp\n"
        "popa\n popf\n"
        "push $0x476870\n ret\n");
}
__attribute__((naked)) void prof_exit(void) {
    __asm__ volatile(
        "sub $4, %esp\n pushf\n pusha\n"
        "call gp3_prof_exit_c\n mov %eax, 36(%esp)\n"
        "popa\n popf\n ret\n");
}
void gp3_profile_shapes(void) {
    static const uint8_t want[] = { 0x66, 0x3d, 0x80, 0x00, 0x7d, 0x06, 0x66, 0x83, 0xf8, 0xfb, 0x7d, 0x00, 0x60 };
    uint8_t *site = (uint8_t *)(uintptr_t)0x476864;
    if (memcmp(site, want, sizeof want)) { LOG("shape profile: needs GP3 1.13 (code differs), off"); return; }
    uint8_t p[5]; p[0] = 0xe9; int32_t rel = (int32_t)((uintptr_t)prof_enter - (uintptr_t)(site + 5)); memcpy(p + 1, &rel, 4);
    plat_patch_code(site, p, 5);
    g_on = 1;
    LOG("shape profile: on (every 5 s the most expensive 3D objects go to this log)");
}

/* Which parts of the 3D object data differ from GP3.EXE on disk (test tool, with profile_shapes):
 * shows what GPxPatch (or another tool) put in memory: car shape, cockpit, steering wheel, helmet,
 * tyre, far car, and where the object table points. Logged once, at the first 3D device. */
void gp3prof_memdiff(void) {
    static int done; if (!g_on || done) return; done = 1;
    char path[1200]; FILE *f = NULL;
    static const char *names[] = { "gp3.exe", "GP3.exe", "GP3.EXE", "Gp3.exe" };
    for (int i = 0; i < 4 && !f; i++) { snprintf(path, sizeof path, "%s/%s", g_game_dir, names[i]); f = fopen(path, "rb"); }
    if (!f) { LOG("object data check: GP3.EXE not found"); return; }
    static const struct { const char *name; uint32_t a, b; } blk[] = {
        { "near car shape (slot 0)",       0xb63ed0, 0xb7abf0 },
        { "cockpit",                       0xb7abf0, 0xb80860 },
        { "steering wheel",                0xb80860, 0xb80a50 },
        { "helmet",                        0xb80a50, 0xb84a10 },
        { "tyre",                          0xb84a10, 0xb89bdc },
        { "after tyre, before far car",    0xb89bdc, 0xb8b558 },
        { "far car (LOD) and its holder",  0xb8b558, 0xb8cb84 },
        { "object table slots -8..+4",     0xb41b84, 0xb41bb8 },
    };
    /* the data section: VA 0x52F000 = file 0x12F000 in GP3 1.13 */
    for (unsigned k = 0; k < sizeof blk / sizeof blk[0]; k++) {
        uint32_t n = blk[k].b - blk[k].a, diff = 0, first = 0, last = 0;
        uint8_t *buf = malloc(n); if (!buf) break;
        fseek(f, (long)(blk[k].a - 0x52f000 + 0x12f000), SEEK_SET);
        if (fread(buf, 1, n, f) != n) { free(buf); continue; }
        const uint8_t *mem = (const uint8_t *)(uintptr_t)blk[k].a;
        for (uint32_t i = 0; i < n; i++) if (mem[i] != buf[i]) { if (!diff) first = i; last = i; diff++; }
        if (diff) LOG("object data check: %-28s %08X..%08X: %u of %u bytes differ from GP3.EXE (first at +%X, last at +%X)",
                      blk[k].name, blk[k].a, blk[k].b, diff, n, first, last);
        else LOG("object data check: %-28s %08X..%08X: same as GP3.EXE", blk[k].name, blk[k].a, blk[k].b);
        free(buf);
    }
    fclose(f);
    char t[400]; int o = 0;
    for (int i = -8; i <= 4; i++) o += snprintf(t + o, sizeof t - o, " %d:%08X", i, *(uint32_t *)(uintptr_t)(0xb41ba4 + 4 * i));
    LOG("object table now:%s", t);
}
