/* Smooth frames (experimental, GP3 1.13): show more pictures per second than the 25.6 steps of
 * the simulation, without touching the simulation.
 *
 * GP3's race loop (0x40604e) runs one simulation step, then draws the 3D scene (0x4730da), the
 * cockpit/HUD layers (0x405f7c) and waits in 0x404167 until 10/256 s have passed since the last
 * picture; there EndScene, Flip and BeginScene happen (0x453ff4).
 * The call to the scene at 0x4061ff is sent here first: for each extra picture the scene is drawn
 * with the view moved part of the way from the previous step to this one, the HUD is drawn, the
 * picture is shown at its share of the 10/256 s, and the view is put back. Then the real scene of
 * this step is drawn as usual and the game shows it at the end of the period.
 * Nothing the simulation reads is changed outside these extra pictures. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "gamepatch.h"
#ifdef GP3_WIN
#include "win/win32.h"
#include "ddraw_int.h"
#else
#include "rt.h"
#endif

extern int plat_patch_code(void *dst, const void *src, int n);

typedef struct { const char *name; uint32_t site, render, hud, clock, period, flag, present_on, present_off; const char *regions; uint32_t camera; uint32_t view_site, view[3]; uint32_t dir_site, dir; } sm_build_t;
static const sm_build_t g_sm_builds[] = {
    { "GP3 1.13", 0x4061ff, 0x4730da, 0x405f7c, 0x507ef6, 0xb27a50, 0xb27a00, 0x453ff4, 0x488bd0, NULL, 0x4800dc, 0x4061f0, { 0x40977d, 0x4800dc, 0x47bdf6 }, 0x4061e2, 0x406e35 },
    { "GP3 2000", 0x48e612, 0x4dbd8e, 0x48e398, 0x4bd9f8, 0x7eee54, 0x7eee01, 0x4750a0, 0x487055, "8cc000:9000,8db000:1000,57e000:9000", 0, 0, { 0, 0, 0 }, 0, 0 },
};
static const sm_build_t *B;
static int g_mult;                     /* pictures per simulation step (1 = off) */
static int g_interp = 1;               /* 0: extra pictures repeat the scene (test) */
static int g_hud = 1;                  /* draw the HUD layers on extra pictures */
static int g_cam = 1;                  /* work the camera out again from the in-between cars */
/* the window thread runs the game's window procedure (keys, mouse) at any time; while an extra
   picture borrows the game's data it waits, so what it writes is never undone */
#ifdef GP3_WIN
extern void plat_gamemem_lock(void); extern void plat_gamemem_unlock(void);
#else
static void plat_gamemem_lock(void) {} static void plat_gamemem_unlock(void) {}
#endif
uint32_t g_smooth_frames, g_smooth_steps;
static uint32_t g_last_frames, g_busy_pct_sum, g_late;

/* call a GP3 routine that takes and returns values in registers: all registers are kept, eax is
   returned */
__attribute__((noinline)) static uint32_t gcall(uint32_t fn) {
    uint32_t r;
    __asm__ volatile(
        "pushal\n cld\n call *%1\n movl %%eax, 28(%%esp)\n popal\n"
        : "=a"(r) : "r"(fn) : "memory", "cc");
    return r;
}

/* the same with the registers the game had at its own call (pushal order: edi esi ebp esp ebx
   edx ecx eax; esp is not loaded) */
__attribute__((noinline)) static void gcallr(uint32_t fn, const uint32_t *r) {
    __asm__ volatile(
        "pushal\n push %1\n cld\n mov %0, %%eax\n"
        "mov 0(%%eax), %%edi\n mov 4(%%eax), %%esi\n mov 8(%%eax), %%ebp\n mov 16(%%eax), %%ebx\n"
        "mov 20(%%eax), %%edx\n mov 24(%%eax), %%ecx\n mov 28(%%eax), %%eax\n"
        "call *(%%esp)\n add $4, %%esp\n cld\n popal\n"
        :: "r"(r), "r"(fn) : "memory", "cc");
}

/* ---- state that moves between steps ----
 * A memory region (GP3 1.13: the 22 car records, 0x3c0 bytes each) is read after every step.
 * A 32-bit word whose change from step to step is steady (it moved, and the change differs little
 * from the previous one) is a position-like value and gets the in-between value on extra pictures;
 * otherwise each 16-bit half is tried the same way (angles, which wrap). Everything else (flags,
 * counters, pointers) is left alone. The whole region is put back after each extra picture. */
#define RMAX 0x1000000
static uint32_t g_rbase, g_rlen;                 /* bytes, multiple of 4 */
static int32_t *g_prev, *g_cur, *g_dprev;
static uint8_t *g_cls;                           /* 0 none, 1 word, 2 low half, 4 high half */
static uint8_t *g_save, *g_inreg;
static int g_rng[16][2], g_nrng;     /* word index ranges actually followed */
static int g_have_prev, g_steps_seen;
static int steady(int64_t d, int64_t dp, int64_t lim) {
    if (d == 0 || d > lim || d < -lim) return 0;
    if (dp == 0 || (d < 0) != (dp < 0)) return 0;
    int64_t a = d < 0 ? -d : d, ap = dp < 0 ? -dp : dp;
    return a <= ap * 3 + 64 && ap <= a * 3 + 64;      /* same direction, speed within 3x */
}
static void smooth_capture(void) {
    const int32_t *m = (const int32_t *)(uintptr_t)g_rbase; int n = (int)(g_rlen / 4), nc = 0;
    (void)n;
    for (int r = 0; r < g_nrng; r++) for (int i = g_rng[r][0]; i < g_rng[r][1]; i++) {
        int32_t p = g_cur[i], c = m[i];
        g_prev[i] = p; g_cur[i] = c;
        if (!g_steps_seen) { g_dprev[i] = 0; g_cls[i] = 0; continue; }
        int64_t d = (int64_t)c - p, dp = g_dprev[i];
        uint8_t k = 0;
        if (g_steps_seen < 2) { g_dprev[i] = (int32_t)d; g_cls[i] = 0; continue; }
        /* addresses (into the game image or the heap) move steadily too, but must never get an
           in-between value */
        if (((uint32_t)c >= 0x400000u && (uint32_t)c < 0xd30000u) || ((uint32_t)c >= 0x1000000u && (uint32_t)c < 0xff000000u)) {
            if (!(c < 0 && c > -0x1000000)) { g_dprev[i] = (int32_t)d; g_cls[i] = 0; continue; } }
        if (steady(d, dp, 1 << 24)) k = 1;
        else {
            int16_t dl = (int16_t)((uint16_t)c - (uint16_t)p), dh = (int16_t)((uint16_t)(c >> 16) - (uint16_t)(p >> 16));
            int16_t pl = (int16_t)(dp & 0xffff), ph = (int16_t)(dp >> 16);
            if (steady(dl, pl, 0x2000)) k |= 2;
            if (steady(dh, ph, 0x2000)) k |= 4;
        }
        if (g_inreg && !g_inreg[i]) k = 0;
        g_cls[i] = k; if (k) nc++;
        g_dprev[i] = k == 1 || !k ? (int32_t)d : (int32_t)(((uint32_t)(uint16_t)((uint16_t)(c >> 16) - (uint16_t)(p >> 16)) << 16) | (uint16_t)((uint16_t)c - (uint16_t)p));
    }
    /* clock copies: per-object time stamps (the 0x70 records at 0x560e00 hold one) move by the
       step time every step, all with the same value. An in-between stamp makes the scene skip those
       objects (the scenery vanishes), so values shared by several words, and any word moving by
       the same fixed amount, keep their real value */
    if (g_steps_seen >= 2) {
        enum { HN = 1024 }; static uint32_t hk[HN]; static uint16_t hc[HN]; static int32_t bad_d[8]; int nbad = 0;
        memset(hc, 0, sizeof hc);
        for (int r = 0; r < g_nrng; r++) for (int i = g_rng[r][0]; i < g_rng[r][1]; i++) if (g_cls[i] == 1) {
            uint32_t key = (uint32_t)g_cur[i] * 2654435761u ^ (uint32_t)g_prev[i]; unsigned h = (key >> 7) % HN;
            for (int t = 0; t < 8; t++, h = (h + 1) % HN) { if (!hc[h]) { hk[h] = key; hc[h] = 1; break; } if (hk[h] == key) { hc[h]++; break; } } }
        for (int r = 0; r < g_nrng; r++) for (int i = g_rng[r][0]; i < g_rng[r][1]; i++) if (g_cls[i] == 1) {
            uint32_t key = (uint32_t)g_cur[i] * 2654435761u ^ (uint32_t)g_prev[i]; unsigned h = (key >> 7) % HN;
            for (int t = 0; t < 8; t++, h = (h + 1) % HN) if (hc[h] && hk[h] == key) {
                if (hc[h] >= 4) { int32_t d = g_cur[i] - g_prev[i]; int seen = 0; for (int q = 0; q < nbad; q++) if (bad_d[q] == d) seen = 1;
                    if (!seen && nbad < 8) bad_d[nbad++] = d; g_cls[i] = 0; nc--; }
                break; } }
        if (nbad) for (int r = 0; r < g_nrng; r++) for (int i = g_rng[r][0]; i < g_rng[r][1]; i++) if (g_cls[i] == 1) {
            int32_t d = g_cur[i] - g_prev[i];
            for (int q = 0; q < nbad; q++) if (d == bad_d[q] && d == g_dprev[i]) { g_cls[i] = 0; nc--; break; } }
    }
    g_steps_seen++;
    static int said; if (said < 3 && g_steps_seen > 4) { said++; LOG("smooth frames: %d of %d words move steadily", nc, n);
        if (getenv("GP3RT_SMOOTH_LIST") && nc <= 400) for (int r = 0; r < g_nrng; r++) for (int i = g_rng[r][0]; i < g_rng[r][1]; i++) if (g_cls[i])
            LOG("  steady %08x k%d %08x -> %08x", g_rbase + i * 4, g_cls[i], (uint32_t)g_prev[i], (uint32_t)g_cur[i]); }
}
static void smooth_lerp(int f) {
    int32_t *m = (int32_t *)(uintptr_t)g_rbase;
    for (int r = 0; r < g_nrng; r++) for (int i = g_rng[r][0]; i < g_rng[r][1]; i++) {
        uint8_t k = g_cls[i]; if (!k) continue;
        ((int32_t *)g_save)[i] = m[i];
        int32_t a = g_prev[i], b = g_cur[i];
        if (k == 1) { m[i] = (int32_t)(a + (((int64_t)b - a) * f) / 256); continue; }
        uint32_t v = (uint32_t)b;
        if (k & 2) { int16_t d = (int16_t)((uint16_t)b - (uint16_t)a); v = (v & 0xffff0000u) | (uint16_t)((uint16_t)a + d * f / 256); }
        if (k & 4) { int16_t d = (int16_t)((uint16_t)(b >> 16) - (uint16_t)(a >> 16)); v = (v & 0xffffu) | ((uint32_t)(uint16_t)((uint16_t)(a >> 16) + d * f / 256) << 16); }
        m[i] = (int32_t)v;
    }
}
__attribute__((unused)) static void smooth_restore(void) {
    int32_t *m = (int32_t *)(uintptr_t)g_rbase; int n = (int)(g_rlen / 4);
    (void)n;
    for (int r = 0; r < g_nrng; r++) for (int i = g_rng[r][0]; i < g_rng[r][1]; i++) if (g_cls[i]) m[i] = ((int32_t *)g_save)[i];
}
/* ---- the cars (GP3 1.13) ----
 * Instead of guessing which words move, the fields the scene draws a car from are taken one by
 * one from the 22 car records (0xB96970, 0x3A4 bytes each), after every step:
 *   +0x00..+0x08  position x, y, z           (linear)
 *   +0x0C..+0x14  three words, each two 16-bit angles (wrapping)
 *   +0x18         heading (16-bit angle)
 *   +0x1C, +0x66  track segment (record pointer, 0xD0 bytes each) and the distance into it
 *                 (0..0x4000): moved along together, so the car is drawn on the right segment
 *   +0x90         sideways position on the track
 *   +0x9A         speed
 *   +0x210..+0x213 wheel turn, one byte per wheel (wrapping)
 * A car that jumped (back to the pits, a replay rewind, a new session) keeps its real values. */
#define CAR0 0xb96970u
#define CARSZ 0x3a4u
#define NCARS 22
typedef struct { int32_t p[3]; uint16_t a[6]; uint16_t h; uint32_t seg; uint16_t frac; int16_t lat, spd; uint8_t w[4]; } carf_t;
static carf_t g_cprev[NCARS], g_ccur[NCARS];
static int g_car_steps, g_car_on = 1;
static uint8_t *carp(int i) { return (uint8_t *)(uintptr_t)(CAR0 + (uint32_t)i * CARSZ); }
static void car_read(int i, carf_t *f) {
    const uint8_t *c = carp(i);
    memcpy(f->p, c, 12); memcpy(f->a, c + 12, 12);
    f->h = *(const uint16_t *)(c + 0x18); f->seg = *(const uint32_t *)(c + 0x1c); f->frac = *(const uint16_t *)(c + 0x66);
    f->lat = *(const int16_t *)(c + 0x90); f->spd = *(const int16_t *)(c + 0x9a); memcpy(f->w, c + 0x210, 4);
}
static void cars_capture(void) {
    for (int i = 0; i < NCARS; i++) { g_cprev[i] = g_ccur[i]; car_read(i, &g_ccur[i]); }
    g_car_steps++;
}
static int32_t lin(int32_t a, int32_t b, int f) { return (int32_t)(a + (((int64_t)b - a) * f) / 256); }
static uint16_t ang(uint16_t a, uint16_t b, int f, int lim) {
    int d = (int16_t)(uint16_t)(b - a);
    if (d > lim || d < -lim) return b;
    return (uint16_t)(a + d * f / 256);
}
static int g_cars_lerped;
static void cars_lerp(int f) {
    g_cars_lerped = 0;
    if (g_car_steps < 2) return;
    for (int i = 0; i < NCARS; i++) {
        const carf_t *a = &g_cprev[i], *b = &g_ccur[i];
        uint8_t *c = carp(i);
        /* only a car whose record still holds this step's values, that moved by less than
           0x80000 (about 12 m) on each axis */
        carf_t now; car_read(i, &now);
        if (memcmp(now.p, b->p, 12) || now.seg != b->seg) continue;
        int jump = 0, moved = 0;
        for (int k = 0; k < 3; k++) { int64_t d = (int64_t)b->p[k] - a->p[k]; if (d > 0x80000 || d < -0x80000) jump = 1; if (d) moved = 1; }
        if (jump || !moved) continue;
        for (int k = 0; k < 3; k++) { int32_t v = lin(a->p[k], b->p[k], f); memcpy(c + k * 4, &v, 4); }
        for (int k = 0; k < 6; k++) { uint16_t v = ang(a->a[k], b->a[k], f, 0x2000); memcpy(c + 12 + k * 2, &v, 2); }
        *(uint16_t *)(c + 0x18) = ang(a->h, b->h, f, 0x2000);
        /* track position: segment index * 0x4000 + distance; only when the car went forward by
           less than 4 segments (not over the lap's end, where the segment list starts again) */
        if (b->seg >= a->seg && (b->seg - a->seg) % 0xd0 == 0 && (b->seg - a->seg) / 0xd0 < 4 && a->frac <= 0x4000 && b->frac <= 0x4000) {
            int32_t pa = a->frac, pb = (int32_t)((b->seg - a->seg) / 0xd0) * 0x4000 + b->frac;
            if (pb >= pa) {
                int32_t q = lin(pa, pb, f);
                *(uint32_t *)(c + 0x1c) = a->seg + (uint32_t)(q >> 14) * 0xd0;
                *(uint16_t *)(c + 0x66) = (uint16_t)(q & 0x3fff);
            }
        }
        { int d = b->lat - a->lat; if (d < 0x800 && d > -0x800) *(int16_t *)(c + 0x90) = (int16_t)(a->lat + d * f / 256); }
        { int d = b->spd - a->spd; if (d < 0x1000 && d > -0x1000) *(int16_t *)(c + 0x9a) = (int16_t)(a->spd + d * f / 256); }
        for (int k = 0; k < 4; k++) c[0x210 + k] = (uint8_t)(a->w[k] + (int8_t)(uint8_t)(b->w[k] - a->w[k]) * f / 256);
        g_cars_lerped++;
    }
}

/* The scene drawing keeps state between calls (lists, flags, view set-up) that GP3 expects to
   find as the previous real picture left it; a second call per step finds it changed and draws
   garbage (dark screen, missing scenery). So the game's data (STATE_LO..STATE_HI) is copied before
   the extra pictures and every word they changed is put back afterwards. Words other threads
   write (sound, timer) are learnt in the first steps and left alone. */
#define STATE_LO 0x520000u
static uint32_t STATE_HI;   /* end of the game image (from its PE header) */
static uint32_t *g_s0;          /* copy of the game's data before the extra pictures */
static uint8_t *g_foreign;      /* 1 bit per word: written by another thread, never put back */
static int g_learn; static uint32_t g_foreign_late;
static int g_learn_done(void) { return g_learn >= 3 && g_s0 && g_foreign; }
static void state_snap(void) { memcpy(g_s0, (void *)(uintptr_t)STATE_LO, STATE_HI - STATE_LO); }
static int state_range(void) {
    if (STATE_HI) return 1;
    const uint8_t *img = (const uint8_t *)(uintptr_t)0x400000; uint32_t pe = *(const uint32_t *)(img + 0x3c);
    STATE_HI = (0x400000u + *(const uint32_t *)(img + pe + 0x50)) & ~31u;
    if (STATE_HI <= STATE_LO + 0x10000) { STATE_HI = 0; return 0; }
    LOG("smooth frames: game data %x..%x put back after the extra pictures", STATE_LO, STATE_HI);
    return 1;
}
/* The view of a step is worked out in the race loop before the scene is drawn:
 *   0x40977D  places the cars and objects for drawing and builds the view from the camera,
 *   0x4800DC  moves the camera on for the next picture (TV cameras and chase views follow the
 *             car with some lag, so this is not a fixed function of the car's position),
 *   0x47BDF6  moves flying objects and trackside animations on by one step.
 * The game's data is copied before the first two (g_pre, g_mid; g_pre of the step before is kept
 * as g_pre0). An extra picture undoes what 0x40977D wrote, gives the camera's own words (those
 * 0x4800DC changes) the in-between value of the two last steps, moves the cars and the flying
 * objects part of the way, and runs 0x40977D again: the view of that moment, made by the game.
 * 0x4800DC and 0x47BDF6 are not run again (they would move the camera and the objects on by a
 * whole step, and start sounds). */
static uint32_t *g_pre, *g_pre0, *g_mid; static uint8_t *g_camw;   /* camera words: 1 bit per word */
static uint32_t g_vstep, g_pre_at, g_mid_at, g_cam_at, g_pre0_at;
static uint32_t g_regs_view[8], g_regs_render[8];
static int view_ready(void) { return g_mult != 0 && g_mult != 1 && g_learn_done() && state_range(); }
static int view_alloc(void) {
    uint32_t n = STATE_HI - STATE_LO;
    if (!g_pre) g_pre = malloc(n); if (!g_pre0) g_pre0 = malloc(n); if (!g_mid) g_mid = malloc(n);
    if (!g_camw) g_camw = calloc(n / 32 + 1, 1);
    return g_pre && g_pre0 && g_mid && g_camw;
}
__attribute__((used)) void smooth_pre(const uint32_t *regs) __asm__("gp3_smooth_pre");
static uint32_t g_regs_dir[8];
__attribute__((used)) void smooth_view(const uint32_t *regs) __asm__("gp3_smooth_view");
__attribute__((used)) void smooth_view(const uint32_t *regs) { memcpy(g_regs_view, regs, sizeof g_regs_view); }
__attribute__((used)) void smooth_pre(const uint32_t *regs) {
    memcpy(g_regs_dir, regs, sizeof g_regs_dir);
    g_vstep++;
    if (!view_ready() || !view_alloc()) return;
    { uint32_t *t = g_pre0; g_pre0 = g_pre; g_pre = t; g_pre0_at = g_pre_at; }
    memcpy(g_pre, (void *)(uintptr_t)STATE_LO, STATE_HI - STATE_LO);
    g_pre_at = g_vstep;
}
__attribute__((used)) void smooth_mid(void) __asm__("gp3_smooth_mid");
__attribute__((used)) void smooth_mid(void) {   /* before 0x4800DC */
    if (g_pre_at != g_vstep) return;
    memcpy(g_mid, (void *)(uintptr_t)STATE_LO, STATE_HI - STATE_LO);
    g_mid_at = g_vstep;
}
__attribute__((used)) void smooth_cam(void) __asm__("gp3_smooth_cam");
__attribute__((used)) void smooth_cam(void) {   /* after 0x4800DC: what it changed is the camera */
    if (g_mid_at != g_vstep) return;
    const uint32_t *m = (const uint32_t *)(uintptr_t)STATE_LO; uint32_t n = (STATE_HI - STATE_LO) / 4;
    for (uint32_t w = 0; w < n; w += 8) {
        if (!memcmp(m + w, g_mid + w, 32)) continue;
        for (uint32_t j = w; j < w + 8; j++) if (m[j] != g_mid[j] && !(g_foreign[j >> 3] & (1u << (j & 7)))) g_camw[j >> 3] |= (uint8_t)(1u << (j & 7));
    }
    g_cam_at = g_vstep;
}
static int g_view_ok(void) { return g_pre_at == g_vstep && g_mid_at == g_vstep && g_cam_at == g_vstep && g_pre0_at == g_vstep - 1; }
/* in-between value of a camera word: positions straight, 16-bit angles the short way round;
   a jump (another camera, a new view) keeps the newer value */
/* a word that points into the game (aligned, inside its image) is never given an in-between value */
static int ptr_like(uint32_t v) { return !(v & 3) && v >= 0x400000u && v < 0xd30000u; }
static uint32_t cam_lerp(uint32_t a, uint32_t b, int f) {
    if (a == b || (ptr_like(a) && ptr_like(b))) return b;
    int64_t d = (int64_t)(int32_t)b - (int32_t)a;
    if (d > -0x80000 && d < 0x80000) return (uint32_t)((int32_t)a + (int32_t)(d * f / 256));
    int16_t dl = (int16_t)(uint16_t)((uint16_t)b - (uint16_t)a), dh = (int16_t)(uint16_t)((uint16_t)(b >> 16) - (uint16_t)(a >> 16));
    if (dl > -0x2000 && dl < 0x2000 && dh > -0x2000 && dh < 0x2000)
        return ((uint32_t)(uint16_t)((uint16_t)(a >> 16) + dh * f / 256) << 16) | (uint16_t)((uint16_t)a + dl * f / 256);
    return b;
}
static void view_to_between(int f) {
    uint32_t *m = (uint32_t *)(uintptr_t)STATE_LO; uint32_t n = (STATE_HI - STATE_LO) / 4;
    for (uint32_t w = 0; w < n; w += 8) {
        int any = memcmp(g_mid + w, g_pre + w, 32) != 0 || g_camw[w >> 3];
        if (!any) continue;
        for (uint32_t j = w; j < w + 8; j++) {
            if (g_foreign[j >> 3] & (1u << (j & 7))) continue;
            /* what 0x40977D and 0x4800DC carry from picture to picture (the camera following the car
               with some lag, among others) starts from in between the last two steps: their
               update is a straight-line function of it, so the view comes out in between too */
            if ((g_camw[j >> 3] & (1u << (j & 7))) || g_mid[j] != g_pre[j]) m[j] = cam_lerp(g_pre0[j], g_pre[j], f);
        }
    }
}
/* flying objects (0x5598DC, 0x80 of 0xE0 bytes; +0x4C bit 0 = in use, position at +0x18..+0x20):
   0x47BDF6 moved them on after g_pre was taken */
static void objects_lerp(int f) {
    for (int i = 0; i < 0x80; i++) {
        uint32_t a = 0x5598dcu + (uint32_t)i * 0xe0u, w = (a - STATE_LO) / 4;
        int32_t *m = (int32_t *)(uintptr_t)a; const int32_t *p = (const int32_t *)(g_pre + w);
        if (!(m[0x4c / 4] & 1) || !(p[0x4c / 4] & 1)) continue;
        for (int k = 0x18 / 4; k <= 0x20 / 4; k++) { int64_t d = (int64_t)m[k] - p[k]; if (d > -0x80000 && d < 0x80000) m[k] = (int32_t)(p[k] + d * f / 256); }
    }
}
/* test: viewed car and camera-like words, each picture */
static int g_camlog = -1; int g_camlog_left;
static void camlog(const char *tag) {
    if (g_camlog_left > 0) { static int once; if (!once++) LOG("camlog: called (%d, car %x)", g_camlog, *(uint32_t *)(uintptr_t)0xb9fc60); }
    if (g_camlog < 0) g_camlog = getenv("GP3RT_SMOOTH_CAMLOG") != NULL;
    if (!g_camlog) return;
    const int32_t *car = *(int32_t *const *)(uintptr_t)0xb9fc60; if (!car) return;
    if (g_camlog_left <= 0) return;
    g_camlog_left--;
    const int32_t *c1 = (const int32_t *)(uintptr_t)0xb9fb08, *c2 = (const int32_t *)(uintptr_t)0xb240e8;
    LOG("camlog %s car %d %d %d cam %d %d %d tgt %d %d %d m %d %d %d", tag, car[0] >> 5, car[1] >> 5, car[2] >> 5, c1[0], c1[1], c1[2], c2[0], c2[1], c2[2],
        *(int32_t *)(uintptr_t)0x5681a0, *(int32_t *)(uintptr_t)0x5681b4, *(int32_t *)(uintptr_t)0x5684d8);
}
static void camdiff(void) {   /* test: every word 0x40977D / 0x4800DC changed, a few steps */
    static int left = -1; if (left < 0) left = getenv("GP3RT_SMOOTH_CAMDIFF") ? 3 : 0;
    if (!left || !g_view_ok()) return;
    const int32_t *car = *(int32_t *const *)(uintptr_t)0xb9fc60; if (!car) return;
    { int32_t px = ((int32_t *)g_pre0)[((uint32_t)(uintptr_t)car - STATE_LO) / 4]; int32_t py = ((int32_t *)g_pre0)[((uint32_t)(uintptr_t)car - STATE_LO) / 4 + 1]; int64_t dx = (int64_t)car[0] - px, dy = (int64_t)car[1] - py, d = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy); if (d < 20000) return; }
    left--;
    const int32_t *m = (const int32_t *)(uintptr_t)STATE_LO; uint32_t nw = (STATE_HI - STATE_LO) / 4; int k = 0;
    LOG("camdiff step %u car %d %d %d", g_vstep, car[0], car[1], car[2]);
    for (uint32_t j = 0; j < nw && k < 1500; j++) {
        int a = g_mid[j] != g_pre[j], c = m[j] != (int32_t)g_mid[j];
        uint32_t ad = STATE_LO + j * 4; if (ad >= 0x5598dc && ad < 0x55d0dc) continue;
        if (a || c) { k++; LOG("  %x %s%s pre0 %d pre %d mid %d now %d", STATE_LO + j * 4, a ? "V" : "-", c ? "C" : "-", (int32_t)g_pre0[j], (int32_t)g_pre[j], (int32_t)g_mid[j], m[j]); }
    }
}
__attribute__((naked)) static void view_stub(void) {
    __asm__ volatile(
        "pushal\n cld\n push %esp\n call gp3_smooth_view\n add $4, %esp\n popal\n"
        "jmp *gp3_sm_view\n");
}
__attribute__((naked)) static void dir_stub(void) {
    __asm__ volatile(
        "pushal\n cld\n push %esp\n call gp3_smooth_pre\n add $4, %esp\n popal\n"
        "jmp *gp3_sm_dir\n");
}
__attribute__((naked)) static void mid_stub(void) {
    __asm__ volatile("pushal\n cld\n call gp3_smooth_mid\n popal\n jmp *gp3_sm_view1\n");
}
__attribute__((naked)) static void cam_stub(void) {
    __asm__ volatile("pushal\n cld\n call gp3_smooth_cam\n popal\n jmp *gp3_sm_view2\n");
}
static void state_put_back(void) {
    uint32_t *m = (uint32_t *)(uintptr_t)STATE_LO; uint32_t n = (STATE_HI - STATE_LO) / 4;
    for (uint32_t w = 0; w < n; w += 8) {
        /* fast skip of 8 unchanged words */
        if (!memcmp(m + w, g_s0 + w, 32)) continue;
        for (uint32_t j = w; j < w + 8; j++) if (m[j] != g_s0[j] && !(g_foreign[j >> 3] & (1u << (j & 7)))) m[j] = g_s0[j];
    }
}
/* waits until GP3's step clock reaches 'due'; gives up if the clock does not move (it stands
   still in some screens, e.g. the graphics calibration) or would take more than 2 steps */
static int wait_clock(uint32_t due) {
    uint32_t last = gcall(B->clock), still = 0;
    if (due - last > 65536u / 12 && (int32_t)(due - last) > 0) return 0;
    while ((int32_t)(gcall(B->clock) - due) < 0) {
        uint32_t now = gcall(B->clock);
        if (now == last) { if (++still > 2000000) return 0; } else { still = 0; last = now; }
    }
    return 1;
}
static void state_learn(void) {   /* watch the data for a while without drawing: what changes is not ours */
    uint32_t *m = (uint32_t *)(uintptr_t)STATE_LO; uint32_t n = (STATE_HI - STATE_LO) / 4, nf = 0;
    state_snap();
    uint32_t t0 = gcall(B->clock); if (!wait_clock(t0 + 65536 / 25)) return;
    for (uint32_t j = 0; j < n; j++) if (m[j] != g_s0[j] && !(g_foreign[j >> 3] & (1u << (j & 7)))) { g_foreign[j >> 3] |= 1u << (j & 7); nf++; }
    LOG("smooth frames: %u words written by other threads", nf);
}


/* GPxPatch (a debugger) adds its own pictures (timing tower, TV bars) by changing the game's code
   while it runs, after we are installed. An extra picture must go the same way the game's own
   picture goes, so the HUD and the "show the picture" routines are taken from the game's own calls
   at each picture (race loop 0x406204; 0x4041B4 / 0x4041BB in the wait routine), not from fixed
   addresses. The first time, what sits at those places is written to the log. */
static uint32_t call_at(uint32_t site, uint32_t dflt) {
    const uint8_t *c = (const uint8_t *)(uintptr_t)site;
    if (c[0] != 0xe8) return dflt;
    return site + 5 + *(const int32_t *)(c + 1);
}
static void hexlog(const char *what, uint32_t a, int n) {
    char buf[400]; int k = snprintf(buf, sizeof buf, "smooth frames: %s %08x:", what, a);
    for (int i = 0; i < n && k < (int)sizeof buf - 4; i++) k += snprintf(buf + k, sizeof buf - k, " %02x", ((const uint8_t *)(uintptr_t)a)[i]);
    LOG("%s", buf);
}
static uint32_t hud_fn(void) {
    if (B->hud != 0x405f7c) return B->hud;
    return call_at(0x406204, B->hud);
}
#ifdef GP3_WIN
/* a copy of the code another tool put into the game (GPxPatch), for study; written once to
   <game>\screens: GPxPatch's files are not touched */
typedef struct { void *base, *alloc_base; uint32_t alloc_prot; size_t size; uint32_t state, prot, type; } mbi_t;
__declspec(dllimport) size_t __stdcall VirtualQuery(const void *, mbi_t *, size_t);
static void dump_foreign_code(uint32_t addr, const char *what) {
    extern char g_game_dir[]; extern int plat_mkdir(const char *);
    mbi_t mb; if (!VirtualQuery((void *)(uintptr_t)addr, &mb, sizeof mb) || mb.state != 0x1000) return;
    uint8_t *base = (uint8_t *)mb.alloc_base, *p = base; size_t total = 0;
    char fn[1200]; snprintf(fn, sizeof fn, "%s\\screens", g_game_dir); plat_mkdir(fn);
    snprintf(fn, sizeof fn, "%s\\screens\\code-%s-%08x.bin", g_game_dir, what, (uint32_t)(uintptr_t)base);
    FILE *f = fopen(fn, "wb"); if (!f) return;
    while (total < 0x800000 && VirtualQuery(p, &mb, sizeof mb) && mb.alloc_base == (void *)base) {
        if (mb.state == 0x1000 && !(mb.prot & 0x101)) fwrite(p, 1, mb.size, f); else { static const uint8_t z[4096]; for (size_t k = 0; k < mb.size; k += 4096) fwrite(z, 1, 4096, f); }
        total += mb.size; p += mb.size;
    }
    fclose(f);
    LOG("smooth frames: code at %08x (%s) copied to %s (%u bytes, base %08x)", addr, what, fn, (unsigned)total, (uint32_t)(uintptr_t)base);
}
#else
static void dump_foreign_code(uint32_t addr, const char *what) { (void)addr; (void)what; }
#endif
static uint32_t present_fn(void) {
    int on = *(volatile uint8_t *)(uintptr_t)B->flag != 0;
    if (B->present_on != 0x453ff4) return on ? B->present_on : B->present_off;
    static int said;
    if (!said) { said = 1;
        hexlog("wait/show routine", 0x404167, 0x82); hexlog("race loop", 0x4061e2, 0x31);
        hexlog("show", 0x453ff4, 0x20); hexlog("hud", 0x405f7c, 0x20); hexlog("scene", 0x4730da, 0x10);
        LOG("smooth frames: hud %08x, show %08x / %08x", call_at(0x406204, 0), call_at(0x4041b4, 0), call_at(0x4041bb, 0));
        uint32_t t = call_at(0x4041b4, 0);
        if (t && (t < 0x400000 || t >= 0xd30000)) dump_foreign_code(t, "show");
        t = call_at(0x405f8f, 0);
        if (t && (t < 0x400000 || t >= 0xd30000) && t != call_at(0x4041b4, 0)) dump_foreign_code(t, "hud"); }
    return on ? call_at(0x4041b4, B->present_on) : call_at(0x4041bb, B->present_off);
}
int g_smooth_shots;
volatile int g_sm_in_extra;
void gp3_smooth_cfg(int cars, int cam) { g_car_on = cars; g_cam = cam; LOG("smooth frames: cars %d camera %d", cars, cam); }   /* debug: screenshots of the pictures around extra ones */

__attribute__((used)) int smooth_frame(void) __asm__("gp3_smooth_frame");
__attribute__((used)) int smooth_frame(void) {
    if ((++g_smooth_steps & 255) == 0) {
        LOG("smooth frames: %u steps, %u extra pictures (%.2f per step lately, extra pictures took %u%% of the step time, %u steps ran late, %d cars drawn in between, %u words of other threads found later)",
            g_smooth_steps, g_smooth_frames, (g_smooth_frames - g_last_frames) / 256.0, g_busy_pct_sum / 256, g_late, g_cars_lerped, g_foreign_late);
        g_last_frames = g_smooth_frames; g_busy_pct_sum = 0; g_late = 0;
    }
    if (g_mult == 0 || g_mult == 1) return 0;
    if (STATE_HI) { camlog("real"); camdiff(); }
    uint32_t period = *(volatile uint32_t *)(uintptr_t)B->period;   /* 1/256 s per step (10) */
    if (period < 8 || period > 40) {          /* not the normal race pace (menus, calibration, 51.2) */
        static int said; if (period >= 4 && period < 8 && !said) { said = 1; LOG("smooth frames: the race runs at %.1f steps/s, no extra pictures (put the Frame Rate back to 25.6)", 2560.0 / period); }
        return 0; }
    if (g_car_on) cars_capture();
    if (g_rlen) smooth_capture();
    if (!g_have_prev) { g_have_prev = 1; return 0; }
    if (!state_range()) { g_mult = 1; return 0; }
    if (!g_s0) { g_s0 = malloc(STATE_HI - STATE_LO); g_foreign = calloc((STATE_HI - STATE_LO) / 32 + 1, 1); if (!g_s0 || !g_foreign) { g_mult = 1; return 0; } }
    if (g_learn < 3) { g_learn++; state_learn(); return 0; }
    int shots = g_smooth_shots > 0;
    /* auto (g_mult 0 internally -1): as many pictures as fit, each placed by the clock */
    uint32_t periodU = period * 256;                     /* in 1/65536 s */
    int count = g_mult > 0 ? g_mult : 9;
    uint32_t last = 0;
    for (int k = 1; k < count; k++) {
        int f = 256 * k / count;
        if (g_mult <= 0) {
            uint32_t now = gcall(B->clock);
            uint32_t frame = last ? now - last : periodU / 4;    /* time one extra picture takes */
            if (now + frame + frame / 2 >= periodU) break;
            f = (int)((uint64_t)(now + frame) * 256 / periodU);
            if (f < 1) f = 1; if (f > 255) f = 255;
            last = now;
        }
        plat_gamemem_lock();
        state_snap();
        g_sm_in_extra = 1;
        int pre = g_interp && g_cam && B->view_site && g_view_ok();
        if (pre && g_cam == 2) {   /* test: the teste 47 way (everything back to before the view, all three again) */
            uint32_t *mm = (uint32_t *)(uintptr_t)STATE_LO; uint32_t nn = (STATE_HI - STATE_LO) / 4;
            for (uint32_t j = 0; j < nn; j++) if (mm[j] != g_pre[j] && !(g_foreign[j >> 3] & (1u << (j & 7)))) mm[j] = g_pre[j];
            if (g_car_on) cars_lerp(f);
            for (int v = 0; v < 3; v++) gcallr(B->view[v], g_regs_view);
            pre = 0;
        } else if (pre) { view_to_between(f); objects_lerp(f); }
        if (g_interp && g_car_on && g_cam != 2) cars_lerp(f);
        if (g_interp && g_rlen) smooth_lerp(f);
        if (pre) { gcallr(B->dir, g_regs_dir); gcallr(B->view[0], g_regs_view); }   /* camera director and view of the in-between moment */
        camlog("extra");
        static int diffed; static uint32_t *sA, *sB; const uint32_t DLO = 0x520000, DHI = 0xd20000;
        int dodiff = !diffed && g_smooth_steps > 12 && getenv("GP3RT_SMOOTH_DIFF");
        if (dodiff && k == 1) { sA = malloc(DHI - DLO); sB = malloc(DHI - DLO); if (sA) memcpy(sA, (void *)(uintptr_t)DLO, DHI - DLO); }
        gcallr(B->render, g_regs_render);       /* scene */
        if (dodiff && k == 1 && sB) memcpy(sB, (void *)(uintptr_t)DLO, DHI - DLO);
        if (dodiff && k == 2 && sA && sB) { diffed = 1; int nlog = 0; const uint32_t *now = (const uint32_t *)(uintptr_t)DLO;
            for (uint32_t w = 0; w < (DHI - DLO) / 4 && nlog < 100000; w++) if (sA[w] == now[w] && sA[w] != sB[w]) { nlog++; if (nlog < 20000) LOG("  render toggles %08x: %08x / %08x", DLO + w * 4, sA[w], sB[w]); }
            LOG("  render toggles: %d", nlog); free(sA); free(sB); }
        if (shots) { extern void plat_screenshot(const char *); extern int g_probe_active; g_probe_active = 1; char nm[40]; snprintf(nm, sizeof nm, "smooth_%04u_b%d", g_smooth_steps, k); plat_screenshot(nm); }
        if (g_hud) gcall(hud_fn());             /* cockpit / HUD layers */
        g_sm_in_extra = 0;
        state_put_back();                       /* the game's data as the step left it (also undoes the in-between values) */
        plat_gamemem_unlock();
        if (g_mult > 0) wait_clock(periodU * k / g_mult);
        gcall(present_fn());                    /* EndScene, Flip, BeginScene (and whatever another tool added there) */
        g_smooth_frames++;
    }
    { uint32_t t = gcall(B->clock); g_busy_pct_sum += t >= periodU ? 100 : t * 100 / periodU; if (t >= periodU) g_late++; }
    /* Other threads of the game (sound, timers) write some of its data at any moment; what they
       write during an extra picture must not be put back. They are learnt at the start (above)
       and then again every 16 steps, in the time left after the extra pictures: the data is
       watched for a few milliseconds while this thread does nothing with it. */
    if ((g_smooth_steps & 15) == 0) {
        uint32_t t = gcall(B->clock);
        static int lt = -1; if (lt < 0) lt = getenv("GP3RT_SMOOTH_LEARNTEST") != NULL;
        if (t < periodU / 2 || lt) {
            uint32_t *m = (uint32_t *)(uintptr_t)STATE_LO; uint32_t n = (STATE_HI - STATE_LO) / 4, nf = 0;
            state_snap();
            uint32_t until = t + periodU / 5; if (until > periodU * 7 / 10) until = periodU * 7 / 10;
            wait_clock(until);
            for (uint32_t w = 0; w < n; w += 8) {
                if (!memcmp(m + w, g_s0 + w, 32)) continue;
                for (uint32_t j = w; j < w + 8; j++) if (m[j] != g_s0[j] && !(g_foreign[j >> 3] & (1u << (j & 7)))) {
                    g_foreign[j >> 3] |= 1u << (j & 7); nf++;
                    static int said; if (said < 40) { said++; LOG("smooth frames: %08x written by another thread (%08x -> %08x)", STATE_LO + j * 4, g_s0[j], m[j]); }
                }
            }
            g_foreign_late += nf;
        }
    }
    if (shots) {   /* debug: draw this step's own scene now and keep a picture of it */
        gcall(B->render);
        extern void plat_screenshot(const char *); extern int g_probe_active; g_probe_active = 1;
        char nm[40]; snprintf(nm, sizeof nm, "smooth_%04u_c", g_smooth_steps); plat_screenshot(nm);
        g_smooth_shots--;
        return 1;
    }
    return 0;
}

__attribute__((used)) uint32_t g_sm_render __asm__("gp3_sm_render");
__attribute__((used)) uint32_t g_sm_view __asm__("gp3_sm_view");
__attribute__((used)) uint32_t g_sm_view1 __asm__("gp3_sm_view1");
__attribute__((used)) uint32_t g_sm_dir __asm__("gp3_sm_dir");
__attribute__((used)) uint32_t g_sm_view2 __asm__("gp3_sm_view2");
__attribute__((used)) void smooth_regs(const uint32_t *r) __asm__("gp3_smooth_regs");
__attribute__((used)) void smooth_regs(const uint32_t *r) { memcpy(g_regs_render, r, sizeof g_regs_render); }
__attribute__((naked)) static void smooth_stub(void) {
    __asm__ volatile(
        "pushal\n cld\n push %esp\n call gp3_smooth_regs\n add $4, %esp\n call gp3_smooth_frame\n test %eax, %eax\n popal\n"
        "jnz 2f\n"
        "jmp *gp3_sm_render\n"
        "2: ret\n");
}


void gp3_smooth_install(int mult, int interp, int hud) {
    { const char *e = getenv("GP3RT_SMOOTH_NOCAM"); if (e) g_cam = 0; e = getenv("GP3RT_SMOOTH_NOCARS"); if (e) g_car_on = 0; }
    const gp3_addrs_t *A = gp3_addrs();
    B = NULL;
    if (A) for (unsigned i = 0; i < sizeof g_sm_builds / sizeof g_sm_builds[0]; i++) if (!strcmp(A->name, g_sm_builds[i].name)) B = &g_sm_builds[i];
    if (!B) { if (mult) LOG("smooth frames: unknown game build, not applied"); return; }
    if (mult == 1 || mult == 0) return;
    if (B != &g_sm_builds[0] && !getenv("GP3RT_SMOOTH_TRY")) { LOG("smooth frames: not ready for %s yet, not applied", B->name); return; }
    uint8_t *site = (uint8_t *)(uintptr_t)B->site;
    int32_t want = (int32_t)(B->render - (B->site + 5));
    if (site[0] != 0xe8 || memcmp(site + 1, &want, 4)) { LOG("smooth frames: code differs, not applied"); return; }
    g_sm_render = B->render;
    g_mult = mult < 0 ? -1 : mult > 8 ? 8 : mult; g_interp = interp; g_hud = hud;
    /* what the scene is drawn from (GP3 1.13): view and camera (0x559000..0x562000, 0x568000) and
       the 22 car records (0x946000, 0x3c0 bytes each) */
    const char *def_regions = B->regions;
    static char mask_spec[512] = "";
    { const char *e = getenv("GP3RT_SMOOTH_REGION"); if (!e) e = def_regions;
      if (e) { unsigned lo = ~0u, hi = 0; const char *p = e; unsigned a, l; int n;
        while (sscanf(p, "%x:%x%n", &a, &l, &n) == 2) { if (a < lo) lo = a; if (a + l > hi) hi = a + l; p += n; if (*p == ',') p++; else break; }
        if (hi > lo && hi - lo <= RMAX) { g_rbase = lo & ~3u; g_rlen = (hi - g_rbase + 3) & ~3u; snprintf(mask_spec, sizeof mask_spec, "%s", e); } } }
    if (g_rlen) {
    g_prev = calloc(g_rlen / 4, 4); g_cur = calloc(g_rlen / 4, 4); g_dprev = calloc(g_rlen / 4, 4);
    g_cls = calloc(g_rlen / 4, 1); g_save = malloc(g_rlen);
    if (!g_prev || !g_cur || !g_dprev || !g_cls || !g_save) { g_rlen = 0; LOG("smooth frames: no memory for the region"); }
    g_inreg = calloc(g_rlen / 4 + 1, 1);
    if (g_inreg) {
        if (!mask_spec[0]) memset(g_inreg, 1, g_rlen / 4);
        else { const char *p = mask_spec; unsigned a, l; int n;
          while (sscanf(p, "%x:%x%n", &a, &l, &n) == 2) { for (unsigned x = a; x < a + l; x += 4) if (x >= g_rbase && x < g_rbase + g_rlen) g_inreg[(x - g_rbase) / 4] = 1; p += n; if (*p == ',') p++; else break; } }
        /* ranges of followed words */
        int nw = (int)(g_rlen / 4);
        for (int i = 0; i < nw && g_nrng < 16; ) {
            while (i < nw && !g_inreg[i]) i++;
            if (i >= nw) break;
            int j = i; while (j < nw && g_inreg[j]) j++;
            g_rng[g_nrng][0] = i; g_rng[g_nrng][1] = j; g_nrng++; i = j;
        }
    }
    LOG("smooth frames: also following %x..%x", g_rbase, g_rbase + g_rlen);
    }
    uint8_t p[5]; p[0] = 0xe8; int32_t rel = (int32_t)((uintptr_t)smooth_stub - (uintptr_t)(site + 5)); memcpy(p + 1, &rel, 4);
    if (B->view_site) {
        static void (*const stubs[3])(void) = { view_stub, mid_stub, cam_stub };
        uint32_t *tg[3] = { &g_sm_view, &g_sm_view1, &g_sm_view2 };
        int ok = 1;
        for (int v = 0; v < 3; v++) {
            uint8_t *vs = (uint8_t *)(uintptr_t)(B->view_site + 5 * v); int32_t vw = (int32_t)(B->view[v] - (B->view_site + 5 * v + 5));
            if (vs[0] != 0xe8 || memcmp(vs + 1, &vw, 4)) ok = 0;
        }
        for (int v = 0; ok && v < 3; v++) {
            uint8_t *vs = (uint8_t *)(uintptr_t)(B->view_site + 5 * v);
            *tg[v] = B->view[v];
            uint8_t q[5]; q[0] = 0xe8; int32_t r2 = (int32_t)((uintptr_t)stubs[v] - (uintptr_t)(vs + 5)); memcpy(q + 1, &r2, 4);
            if (plat_patch_code(vs, q, 5) != 0) ok = 0;
        }
        if (ok && B->dir_site) {
            uint8_t *ds = (uint8_t *)(uintptr_t)B->dir_site; int32_t dw = (int32_t)(B->dir - (B->dir_site + 5));
            if (ds[0] == 0xe8 && !memcmp(ds + 1, &dw, 4)) {
                g_sm_dir = B->dir;
                uint8_t q[5]; q[0] = 0xe8; int32_t r2 = (int32_t)((uintptr_t)dir_stub - (uintptr_t)(ds + 5)); memcpy(q + 1, &r2, 4);
                if (plat_patch_code(ds, q, 5) != 0) ok = 0;
            } else ok = 0;
        }
        if (!ok) { LOG("smooth frames: view code differs, the camera is not moved in between"); g_cam = 0; }
    }
    if (plat_patch_code(site, p, 5) == 0) LOG("smooth frames: the race steps at 25.6, %s pictures per step (%s, hud %d, camera %d)", g_mult < 0 ? "auto" : g_mult == 2 ? "2" : g_mult == 3 ? "3" : "4+",
        !interp ? "repeated" : g_car_on ? "cars drawn in between" : "in-between view", hud, g_cam);
}
