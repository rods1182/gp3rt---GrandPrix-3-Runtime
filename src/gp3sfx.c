/* gp3sfx: more sound around the camera, from the game's own Samples\gp3sound.dat (GP3 1.13).
 *
 * GP3 1.13 plays the engine of one car only (the car the view is on: 3 loops at a time, slots
 * 0/1/6 of gp3sound.dat) and, from external cameras, a pass-by for at most 2 cars. The bank also
 * holds a second engine set (slots 33/34/35, the game's "outside" engine), a grid ambience with
 * cars revving (36) and a race start ambience (37) that the game never plays.
 *
 * Here: every car near the camera gets its own engine (33/34/35 at its own revs and throttle),
 * with distance (volume and fewer highs), side (pan from the camera's own view matrix) and the
 * pass-by pitch drop (doppler). At the start, 36 runs from the grid siren (slot 32) until the cars
 * move, then 37 plays once.
 *
 * Nothing is written into the game: this module only reads game memory and adds its own mix to
 * the output (Linux: the software mixer in dsound.c; Windows: a buffer of its own, win_sound.c).
 *
 * Game memory used (1.13):
 *   0xB96970 + 0x3A4*i  car records (22 cars): +0 x<<5, +4 z<<5 (world units), +0x62 revs (s16),
 *                       +0x9A speed, +0xEE throttle 0..0x400
 *   0xB9FC64            car the view is on (the game plays its engine itself)
 *   0xB240E8/EC/F0      camera position (world units, 1365 a metre)
 *   0x568188            camera matrix 3x3, 1.14 fixed point: rows right, up, forward
 *   0x53D710/14/18      revs -> playback rate factors of the three engine bands
 *   0x5819E0 + slot     bit 7: the game has that slot playing (0/1/6: engine on; 32: grid siren)
 *   0xB93FC4            race clock (stops in pause and in a paused replay)
 */
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include "gamepatch.h"
#include "rt.h"

#define NCARS 22
#define MAXV 8
/* game addresses: GP3 1.13, or GP3 2000 (found by matching the 1.13 code) */
static uint32_t CARS = 0xb96970, CSZ = 0x3a4, FOCUS = 0xb9fc64, CLOCK = 0xb93fc4, LIGHTS = 0xb93ff9,
                CAMX = 0xb240e8, CAMZ = 0xb240f0, MAT = 0x568188;
static int g_2k;                     /* GP3 2000 */
static uint32_t SLOTS = 0x5819e0, KBAND = 0x53d710;   /* sounds playing (bit 7, by the game's sound number); engine bands */
static volatile int g_game3d;        /* the game plays its own 3D sound (GP3 2000) */
static int g_cars_want;              /* extra_cars as asked */
#ifdef _WIN32
extern int win_sound_game3d(void);
#else
static int win_sound_game3d(void) { static int ig = -1; if (ig < 0) ig = getenv("GP3_SFX_IGNORE3D") != NULL; return ig ? 0 : g_game3d; }
#endif
void gp3sfx_game_3d(void) { g_game3d = 1; }
static void game3d_check(void) {     /* once per mixing block: follows the game's sound setting */
    static int was = -1;
    int now = win_sound_game3d();
    g_game3d = now;
    if (now != was && g_2k && g_cars_want) {
        if (was >= 0 || now) LOG(now ? "sound: the game's 3D sound is on - it already places the other cars, extra engines off"
                                     : "sound: the game's 3D sound is off - extra engines on");
    }
    was = now;
}
#define UNITS_PER_M 1365.f
#define RD32(a) (*(volatile int32_t *)(uintptr_t)(a))
#define RD16(a) (*(volatile int16_t *)(uintptr_t)(a))
#define RDU16(a) (*(volatile uint16_t *)(uintptr_t)(a))
#define RD8(a)  (*(volatile uint8_t *)(uintptr_t)(a))

static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
/* channel layout of the mix being made: 2 = L R, 4 = front L R + rear L R (5.1 output) */
static int g_nch = 2;
/* weights of a sound at side pan (-1..1) and front/back fb (1 in front .. -1 behind) */
static void wts(float *w, float pan, float fb) {
    float pl = sqrtf(0.5f * (1 - pan)), pr = sqrtf(0.5f * (1 + pan));
    if (g_nch == 2) { w[0] = pl; w[1] = pr; w[2] = w[3] = 0; return; }
    fb = clampf(fb, -1, 1);
    float wf = sqrtf(0.5f * (1 + fb)), wb = sqrtf(0.5f * (1 - fb));
    w[0] = pl * wf; w[1] = pr * wf; w[2] = pl * wb; w[3] = pr * wb;
}
static void put(float *o, uint32_t i, float x, const float *w) { float *q = o + g_nch * i; for (int c = 0; c < g_nch; c++) q[c] += x * w[c]; }
typedef struct { float *s; uint32_t n; uint32_t rate; } smp_t;
static smp_t g_smp[72];
static int g_on, g_nvoices = 6, g_start_amb = 1;
static float g_range = 1000.f;             /* m: cars farther than this are not heard */
static float g_vol_cars = 1.f, g_vol_amb = 1.f;

typedef struct {
    int car;                         /* -1 free */
    int want;                        /* still among the nearest */
    float gain, tgain;               /* smoothed and wanted gain */
    float pan;                       /* -1..1 */
    float fb;                        /* -1 behind .. 1 in front (surround) */
    float lpL, lpR, lpa;             /* low-pass state and coefficient */
    double ph[3];                    /* positions in the three band loops */
    float w[3], hz[3];               /* band weights and playback rates */
    float send, tsend;               /* tunnel echo send */
} voice_t;
static voice_t g_v[MAXV];

typedef struct { float x, z, d, drdt, dop; int ok, init, eng; } carst_t;
static carst_t g_c[NCARS];

typedef struct { int slot; double pos; float gain, tgain; int loop, on; } amb_t;
static amb_t g_grid = { 36, 0, 0, 0, 1, 0 }, g_start = { 37, 0, 0, 0, 0, 0 };
static int g_tv;                     /* camera away from the view car (trackside / TV) */
static int g_grid_off;               /* grid, engines not started yet: all engines off */
static int g_start_state;            /* 0 idle, 1 on the grid (36), 2 started (37 played) */
static float g_master;
static int32_t g_last_clock; static float g_clock_still;
static FILE *g_rec;
static int g_dbg_on(void) { static int d = -1; if (d < 0) d = getenv("GP3_SFX_DEBUG") != NULL; return d; }

/* ---- tunnel echo ----
 * Track data: one 208-byte record per TLU from 0x585BD4 (+26 = TLU number). Command 224
 * ("shadow zone", bridges and tunnels) marks its TLUs at +172..+174 (+173 = intensity); a long
 * run of them is a tunnel (Monaco: 77 TLU), short ones are bridges. */
static uint32_t SEGSZ = 208u;            /* GP3 2000: 228 (same fields up to +175) */
static int g_tunnel = 0, g_tunnel_min = 8;
/* is [a, a+len) committed, readable memory? car+0x1C is not always a track record (cars in the
   garage, retired, pit lane): reading through it blindly crashed */
#ifdef GP3_WIN
typedef struct { void *base, *abase; uint32_t aprot; size_t size; uint32_t state, prot, type; } mbi_t;
__declspec(dllimport) size_t __stdcall VirtualQuery(const void *, mbi_t *, size_t);
static int mem_ok(uint32_t a, uint32_t len) {
    while (len) {
        mbi_t m; if (!VirtualQuery((const void *)(uintptr_t)a, &m, sizeof m)) return 0;
        if (m.state != 0x1000 /*MEM_COMMIT*/ || !(m.prot & 0xEE) || (m.prot & 0x101) /*NOACCESS, GUARD*/) return 0;
        uint32_t end = (uint32_t)(uintptr_t)m.base + (uint32_t)m.size;
        if (end - a >= len) return 1;
        len -= end - a; a = end;
    }
    return 1;
}
#else
static int mem_ok(uint32_t a, uint32_t len) { return a >= 0x585bd4u && a + len <= 0x585bd4u + 3000u * 208u; }   /* headless: GP3 1.13 only */
#endif
static uint32_t g_seg_lo, g_seg_hi;          /* the track array found so far */
static int zone_len(uint32_t p) {
    /* the TLU array is wherever the game (or GPxPatch, for big community tracks) put it: its start
       comes from the record's own TLU number; checked readable once, then kept */
    if (p < 0x10000 || (p & 3)) return 0;
    if (!(p >= g_seg_lo && p + SEGSZ <= g_seg_hi && (p - g_seg_lo) % SEGSZ == 0)) {
        /* outside the known array: look again at most every ~500 calls (a new track, or GPxPatch's
           copy); pointers that are not track records simply give "no tunnel" */
        static unsigned calls, last = 0x80000000u;
        calls++;
        if (calls - last < 500) return 0;
        last = calls;
        if (!mem_ok(p, SEGSZ)) return 0;
        int i0 = RDU16(p + 26);
        if (i0 > 8000) return 0;
        uint32_t b = p - (uint32_t)i0 * SEGSZ;
        if (!mem_ok(b, (uint32_t)(i0 + 1) * SEGSZ) || (i0 > 0 && RDU16(p - SEGSZ + 26) != i0 - 1)) return 0;
        int n = i0 + 1;
        while (n < 8000 && mem_ok(b + (uint32_t)n * SEGSZ, SEGSZ) && RDU16(b + (uint32_t)n * SEGSZ + 26) == n) n++;
        g_seg_lo = b; g_seg_hi = b + (uint32_t)n * SEGSZ;
        LOG("sound: track records at %08x, %d TLU", (unsigned)b, n);
    }
    int idx = (int)((p - g_seg_lo) / SEGSZ);
    uint32_t base = g_seg_lo;
    int count = (int)((g_seg_hi - g_seg_lo) / SEGSZ);
    if (!RD8(p + 173)) return 0;
    /* a run of shadowed TLUs; gaps of up to 2 TLUs are bridged (tunnels built from short
       commands one after another) */
    int n = 1, gap = 0;
    for (int k = idx - 1; k >= 0 && n < 400; k--) {
        uint32_t q = base + (uint32_t)k * SEGSZ;
        if (RD8(q + 173)) { n += gap + 1; gap = 0; } else if (++gap > 2) break;
    }
    gap = 0;
    for (int k = idx + 1; k < count && n < 400; k++) {
        uint32_t q = base + (uint32_t)k * SEGSZ;
        if (RD8(q + 173)) { n += gap + 1; gap = 0; } else if (++gap > 2) break;
    }
    return n;
}
static int car_in_tunnel(int i) { return zone_len((uint32_t)RD32(CARS + CSZ * i + 0x1c)) >= g_tunnel_min; }
typedef struct { float *b; int n, i; float fb, lp; } comb_t;
typedef struct { float *b; int n, i; } apass_t;
static comb_t g_cb[8]; static apass_t g_ap[4];
static float g_wet, g_twet;
static voice_t g_ghost;                  /* the view car's engine, only into the echo */
static voice_t g_far;                    /* all the other cars in range, far away: one low rumble */
static void rev_init(int rate) {
    static const int cd[8] = { 1913, 2287, 2617, 3011, 1936, 2310, 2640, 3034 }, ad[4] = { 556, 441, 579, 464 };
    for (int k = 0; k < 8; k++) { g_cb[k].n = cd[k] * rate / 44100; g_cb[k].b = calloc(g_cb[k].n, sizeof(float)); g_cb[k].fb = 0.78f; }
    for (int k = 0; k < 4; k++) { g_ap[k].n = ad[k] * rate / 44100; g_ap[k].b = calloc(g_ap[k].n, sizeof(float)); }
}
static void rev_run(const float *in, float *out, uint32_t frames, int rate) {
    static int rr; if (rr != rate) { rr = rate; for (int k = 0; k < 8; k++) free(g_cb[k].b); for (int k = 0; k < 4; k++) free(g_ap[k].b); rev_init(rate); }
    float wa = 1.f - expf(-1.f / (0.3f * rate));
    for (uint32_t i = 0; i < frames; i++) {
        g_wet += (g_twet - g_wet) * wa;
        float x = in[i] * 0.25f, o[2] = { 0, 0 };
        for (int k = 0; k < 8; k++) {
            comb_t *c = &g_cb[k]; if (!c->b) continue;
            float y = c->b[c->i]; c->lp = y * 0.65f + c->lp * 0.35f;
            c->b[c->i] = x + c->lp * c->fb; if (++c->i >= c->n) c->i = 0;
            o[k >> 2] += y;
        }
        for (int ch = 0; ch < 2; ch++) for (int k = 0; k < 2; k++) {
            apass_t *a = &g_ap[ch * 2 + k]; if (!a->b) continue;
            float bo = a->b[a->i], y = -o[ch] + bo; a->b[a->i] = o[ch] + bo * 0.5f; if (++a->i >= a->n) a->i = 0; o[ch] = y;
        }
        out[2 * i] += o[0] * g_wet; out[2 * i + 1] += o[1] * g_wet;
    }
}

static int load_bank(const char *dir) {
    static const char *names[] = { "Samples/gp3sound.dat", "samples/gp3sound.dat", "SAMPLES/GP3SOUND.DAT", "Samples/GP3SOUND.DAT" };
    FILE *f = NULL; char p[1200];
    for (unsigned i = 0; i < sizeof names / sizeof *names && !f; i++) {
        snprintf(p, sizeof p, "%s/%s", dir, names[i]);
#ifdef GP3_WIN
        for (char *q = p; *q; q++) if (*q == '/') *q = '\\';
#endif
        f = fopen(p, "rb");
    }
    if (!f) { LOG("sound: Samples\\gp3sound.dat not found, extra sounds off"); return 0; }
    fseek(f, 0, 2); long len = ftell(f); fseek(f, 0, 0);
    uint8_t *d = len > 16 ? malloc((size_t)len) : NULL;
    if (!d || fread(d, 1, (size_t)len, f) != (size_t)len) { fclose(f); free(d); LOG("sound: gp3sound.dat unreadable"); return 0; }
    fclose(f);
    uint32_t n; memcpy(&n, d, 4);
    if (n < 38 || n > 72 || 4 + 12 * n > (uint32_t)len) { free(d); LOG("sound: gp3sound.dat not understood (%u sounds)", n); return 0; }
    uint32_t off = 4 + 12 * n;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t sz, rate; uint16_t bits; memcpy(&sz, d + 4 + 12 * i, 4); memcpy(&rate, d + 8 + 12 * i, 4); memcpy(&bits, d + 14 + 12 * i, 2);
        if (off + sz > (uint32_t)len) break;
        uint32_t fr = bits == 16 ? sz / 2 : sz;
        if (fr > 64 && (bits == 8 || bits == 16) && rate >= 4000 && rate <= 48000) {
            float *s = malloc(sizeof(float) * (fr + 2));
            if (s) {
                for (uint32_t k = 0; k < fr; k++) s[k] = bits == 16 ? (int16_t)(d[off + 2 * k] | d[off + 2 * k + 1] << 8) * (1.f / 32768.f) : (d[off + k] - 128) * (1.f / 128.f);
                s[fr] = s[0]; s[fr + 1] = s[1 % fr];
                g_smp[i].s = s; g_smp[i].n = fr; g_smp[i].rate = rate;
            }
        }
        off += sz;
    }
    free(d);
    if (!g_smp[33].s || !g_smp[34].s || !g_smp[35].s) { LOG("sound: engine sounds 33/34/35 missing in gp3sound.dat, extra sounds off"); return 0; }
    return 1;
}

/* one-shots: start light beeps (made here, the bank has none) and the pit lane siren (slot 32) */
typedef struct { const float *s; uint32_t n, rate; double pos; float gain, pan; int on;
                 int car; float base, g, tg, p, tp, f, tf, dop, lp, lpa, lpL, lpR; } shot_t;   /* car >= 0: follows that car */
static shot_t g_shots[6];
static float *g_beep; static uint32_t g_beep_n;
static int g_lights, g_pit;
static float g_lfe = 1.f;
void gp3sfx_lfe(int pct) { if (pct >= 0 && pct <= 400) g_lfe = pct / 100.f; }
void gp3sfx_extra(int lights, int pit) { g_lights = lights; g_pit = pit; }
void gp3sfx_range(int m) { if (m >= 50 && m <= 5000) g_range = (float)m; }
void gp3sfx_tunnel(int on) { g_tunnel = on; const char *m = getenv("GP3_SFX_TUNNEL_MIN"); if (m) g_tunnel_min = atoi(m); }
static float g_siren_vol = 2.f;               /* pit_siren_volume / 100 */
static int g_beep_hz = 500;                    /* start_light_tone */
static float g_beep_vol = 1.f;                 /* start_light_volume / 100 */
void gp3sfx_beep_volume(int v) { if (v >= 0 && v <= 400) g_beep_vol = v / 100.f; }
void gp3sfx_tone(int siren_vol, int beep_hz) {
    if (siren_vol >= 0 && siren_vol <= 400) g_siren_vol = siren_vol / 100.f;
    if (beep_hz >= 150 && beep_hz <= 3000) g_beep_hz = beep_hz;
}
/* cos/sin of a small angle by series (no libm in the Windows build) */
static void cs_small(double x, double *c, double *s) {
    double x2 = x * x;
    *c = 1 - x2 / 2 * (1 - x2 / 12 * (1 - x2 / 30 * (1 - x2 / 56)));
    *s = x * (1 - x2 / 6 * (1 - x2 / 20 * (1 - x2 / 42 * (1 - x2 / 72))));
}
static void make_beep(void) {
    g_beep_n = 44100 * 22 / 100;
    g_beep = malloc(sizeof(float) * (g_beep_n + 2)); if (!g_beep) { g_beep_n = 0; return; }
    /* fundamental plus strong harmonics 2..4: the ear keeps hearing the low pitch even on
     * notebook speakers that cannot play the fundamental itself (a 500 Hz sine alone was
     * almost silent there) */
    static const float w[4] = { 1.f, 0.8f, 0.6f, 0.35f };
    double re[4], im[4], cr[4], ci[4]; float peak = 1e-6f;
    for (int h = 0; h < 4; h++) { re[h] = 1; im[h] = 0; cs_small(6.283185307179586 * g_beep_hz * (h + 1) / 44100.0, &cr[h], &ci[h]); }
    for (uint32_t i = 0; i < g_beep_n + 2; i++) {
        float t = i / 44100.f, env = (t < 0.004f ? t / 0.004f : 1.f) * (t > 0.17f ? clampf(1 - (t - 0.17f) / 0.05f, 0, 1) : 1.f);
        float v = env * (float)(w[0] * im[0] + w[1] * im[1] + w[2] * im[2] + w[3] * im[3]);
        g_beep[i] = v; if (v > peak) peak = v; if (-v > peak) peak = -v;
        for (int h = 0; h < 4; h++) { double r = re[h] * cr[h] - im[h] * ci[h]; im[h] = re[h] * ci[h] + im[h] * cr[h]; re[h] = r; }
    }
    for (uint32_t i = 0; i < g_beep_n + 2; i++) g_beep[i] *= 0.9f / peak;
}
static shot_t *play_shot(const float *s, uint32_t n, uint32_t rate, float gain, float pan) {
    if (!s || !n) return NULL;
    for (int i = 0; i < 6; i++) if (!g_shots[i].on) { shot_t *h = &g_shots[i]; memset(h, 0, sizeof *h); h->s = s; h->n = n; h->rate = rate; h->pos = 0; h->gain = gain; h->pan = pan; h->on = 1; h->car = -1; h->dop = 1; h->lpa = 1; return h; }
    return NULL;
}
static void shots_mix(float *acc, uint32_t frames, int rate) {
    for (int k = 0; k < 6; k++) {
        shot_t *h = &g_shots[k]; if (!h->on) continue;
        double step = (double)h->rate / rate * (h->car >= 0 ? h->dop : 1);
        float ga = 1.f - expf(-1.f / (0.05f * rate));
        for (uint32_t i = 0; i < frames; i++) {
            if (h->pos >= h->n - 1) { h->on = 0; break; }
            if (h->car >= 0) { h->g += (h->tg - h->g) * ga; h->p += (h->tp - h->p) * ga; h->gain = h->base * h->g; h->pan = h->p; }
            if (h->car >= 0) h->f += (h->tf - h->f) * ga;
            float w[4]; wts(w, h->pan, h->car >= 0 ? h->f : 1);
            uint32_t j = (uint32_t)h->pos; float t = (float)(h->pos - j);
            float v = (h->s[j] + (h->s[j + 1] - h->s[j]) * t) * h->gain * g_master;
            if (h->car >= 0) { h->lpL += (v - h->lpL) * h->lpa; v = h->lpL; }
            put(acc, i, v, w);
            h->pos += step;
        }
    }
}

void gp3sfx_init(const char *game_dir, int cars, int vol_cars, int start_amb, int vol_amb) {
    const gp3_addrs_t *A = gp3_addrs();
    if (A && A->fov_site == 0x490944) {
        g_2k = 1; CARS = 0x5808ac; CSZ = 0x3f8; FOCUS = 0x58a424; CLOCK = 0x57e1d4; LIGHTS = 0x57e249;
        CAMX = 0x7ea0bc; CAMZ = 0x7ea0c4; MAT = 0x8db854; SLOTS = 0x8f50e8; KBAND = 0x8f52d4; SEGSZ = 228;
        LOG("sound: GP3 2000");
    } else if (!A || A->fov_site != 0x4082fb) { LOG("sound: extra sounds are for GP3 1.13 and GP3 2000 only"); return; }
    if (cars < 0) cars = 0; if (cars > MAXV) cars = MAXV;
    g_nvoices = cars; g_cars_want = cars; g_vol_cars = vol_cars / 100.f; g_start_amb = start_amb; g_vol_amb = vol_amb / 100.f;
    if (!cars && !start_amb && !g_lights && !g_pit && !g_tunnel) return;
    if (!load_bank(game_dir)) return;
    for (int i = 0; i < MAXV; i++) g_v[i].car = -1;
    g_ghost.car = -1; g_far.car = -1;
    const char *w = getenv("GP3_SFX_WAV"); if (w) g_rec = fopen(w, "wb");
    if (g_lights) make_beep();
    g_on = 1;
    LOG("sound: start light beeps %s (%d Hz, volume %.0f%%), pit lane siren %s (volume %.0f%%), tunnel echo %s", g_lights ? "on" : "off", g_beep_hz, g_beep_vol * 100, g_pit ? "on" : "off", g_siren_vol * 100, g_tunnel ? "on" : "off");
    LOG("sound: extra sounds on - engines of the %d cars nearest the camera (volume %d%%), start ambience %s (volume %d%%)",
        cars, vol_cars, start_amb ? "on" : "off", vol_amb);
}
int gp3sfx_on(void) { return g_on; }

static inline float smpat(const smp_t *s, double pos) {   /* looped, linear */
    uint32_t i = (uint32_t)pos; float t = (float)(pos - i);
    return s->s[i] + (s->s[i + 1] - s->s[i]) * t;
}

/* once per block: read the game, choose the cars, set gains, pitches and filters */
static void update(float dt, int rate) {
    int engine_on = (RD8(SLOTS) | RD8(SLOTS + 1) | RD8(SLOTS + 6)) & 0x80;
    int32_t clk = RD32(CLOCK);
    if (clk != g_last_clock) { g_last_clock = clk; g_clock_still = 0; } else g_clock_still += dt;
    uint32_t fc = (uint32_t)RD32(FOCUS);
    int running = (engine_on || (fc >= CARS && fc < CARS + NCARS * CSZ)) && g_clock_still < 0.25f;
    g_master += (((float)running) - g_master) * clampf(dt / 0.12f, 0, 1);

    uint32_t focus = (uint32_t)RD32(FOCUS);
    /* on the grid before the engines are started (GP3 1.13: the cars wait silent, the siren
       sounds, then the starters and the engines): the game keeps the computer cars' revs at idle,
       but no engine runs yet. While the game plays no engine for the view car, no car moves and
       the view car is not in the garage, every engine here is off too */
    {
        int moving = 0; for (int i = 0; i < NCARS; i++) if (RDU16(CARS + CSZ * i + 0x9a) > 400) moving++;
        int fgar = focus >= CARS && focus < CARS + NCARS * CSZ && (RD8(focus + 0x8d) & 0x80);
        int off = !engine_on && !moving && !fgar && focus >= CARS && focus < CARS + NCARS * CSZ;
        static int nl; if (off != g_grid_off && nl++ < 20) LOG("sound: %s", off ? "engines off on the grid (the game has not started them)" : "engines on");
        g_grid_off = off;
    }
    float rcx = RD32(CAMX) / UNITS_PER_M, rcz = RD32(CAMZ) / UNITS_PER_M;
    /* camera: smoothed (the game alternates between two nearby camera positions within a frame);
       a cut to another camera resets the cars' distance history, no pitch jump */
    static float scx, scz; static int cam_init; int cut = 0;
    if (!cam_init || fabsf(rcx - scx) > 20 || fabsf(rcz - scz) > 20) { scx = rcx; scz = rcz; cam_init = 1; cut = 1; }
    else { float a = clampf(dt / 0.1f, 0, 1); scx += (rcx - scx) * a; scz += (rcz - scz) * a; }
    float cx = scx, cz = scz;
    /* the camera's right and forward from its matrix; mirrors look backwards: then flip to the
       side the view car is heading */
    float rx = RD32((MAT)) / 16384.f, rz = RD32((MAT + 8)) / 16384.f;
    float fx = RD32((MAT + 0x18)) / 16384.f, fz = RD32((MAT + 0x20)) / 16384.f;
    float rl = sqrtf(rx * rx + rz * rz); if (rl > 1e-3f) { rx /= rl; rz /= rl; } else { rx = 1; rz = 0; }
    if (focus >= CARS && focus < CARS + NCARS * CSZ) {
        float hx = (RD32(focus) >> 5) / UNITS_PER_M - cx, hz = (RD32(focus + 4) >> 5) / UNITS_PER_M - cz;
        { float dd = hx * hx + hz * hz; if (dd > 30.f * 30.f) g_tv = 1; else if (dd < 20.f * 20.f) g_tv = 0; }
        static float hand = 1;                          /* right = hand * (fz, -fx), learnt from outside views */
        int fi = (int)((focus - CARS) / CSZ);
        if (hx * hx + hz * hz > 25.f) {
            float fl = sqrtf(fx * fx + fz * fz);
            if (fl > 0.3f && hx * fx + hz * fz > 0) hand = (rx * fz - rz * fx) >= 0 ? 1.f : -1.f;
            if (hx * fx + hz * fz < 0) { rx = -rx; rz = -rz; fx = -fx; fz = -fz; }
        } else if (g_c[fi].init) {                      /* on board: the car's heading, not the matrix (mirrors) */
            static float px, pz, hdx, hdz; float mx = g_c[fi].x - px, mz = g_c[fi].z - pz; px = g_c[fi].x; pz = g_c[fi].z;
            float ml = sqrtf(mx * mx + mz * mz);
            if (ml > 0.02f && ml < 10) { hdx += (mx / ml - hdx) * 0.2f; hdz += (mz / ml - hdz) * 0.2f; }
            float hl = sqrtf(hdx * hdx + hdz * hdz);
            if (hl > 0.1f) { fx = hdx / hl; fz = hdz / hl; rx = hand * fz; rz = -hand * fx; }
        }
    }

    { float fl = sqrtf(fx * fx + fz * fz); if (fl > 1e-3f) { fx /= fl; fz /= fl; } }   /* unit: front/back for 5.1 */
    float kband[3] = { RD32(KBAND), RD32(KBAND + 4), RD32(KBAND + 8) };
    static const float kdef[3] = { 4992, 6400, 8960 };
    for (int b = 0; b < 3; b++) if (kband[b] < 500 || kband[b] > 60000) kband[b] = kdef[b];

    /* car states */
    for (int i = 0; i < NCARS; i++) {
        uint32_t c = CARS + CSZ * i;
        float x = (RD32(c) >> 5) / UNITS_PER_M, z = (RD32(c + 4) >> 5) / UNITS_PER_M;
        carst_t *s = &g_c[i];
        /* +0x7A bit 5: out of the race (retired, or not taking part); bit 7: off the track (garage):
           no engine is heard from those (the game's own end-of-session test, 0x43CFE6, reads them) */
        s->ok = !(RD32(c) == 0 && RD32(c + 4) == 0) && c != focus && !(RD8(c + 0x7a) & 0xa0);
        /* engine on or off, as the game has it for the player's car: off in the garage (+0x8D
           bit 7, the car on its jacks) and while the revs are 0 (engine not started yet) */
        s->eng = s->ok && !g_grid_off && !(RD8(c + 0x8d) & 0x80) && RD16(c + 0x62) >= 500;
        if (!s->init || cut || fabsf(x - s->x) > 60 || fabsf(z - s->z) > 60) {   /* first sight or a jump (replay) */
            s->x = x; s->z = z; s->init = 1;
            s->d = sqrtf((x - cx) * (x - cx) + (z - cz) * (z - cz)); s->drdt = 0; s->dop = 1;
            continue;
        }
        float a = clampf(dt / 0.08f, 0, 1);
        s->x += (x - s->x) * a; s->z += (z - s->z) * a;
        float d = sqrtf((s->x - cx) * (s->x - cx) + (s->z - cz) * (s->z - cz));
        float v = dt > 0 ? (d - s->d) / dt : 0; s->d = d;
        s->drdt += (clampf(v, -120, 120) - s->drdt) * clampf(dt / 0.25f, 0, 1);
        s->dop = clampf(343.f / (343.f + s->drdt), 0.6f, 1.6f);
        { static int dc = -1; if (dc < 0) dc = getenv("GP3_SFX_TRACE") ? atoi(getenv("GP3_SFX_TRACE")) : 0;
          static int cnt; if (dc && i == 0 && RDU16(c + 0x9a) > 3000 && RD32(CLOCK) > 0 && fabsf(v) > 0.01f && (cnt++ % 4) == 0 && cnt < 4 * dc) LOG("sfxt: dt %.4f car0 raw %.2f %.2f sm %.2f %.2f cam %.2f %.2f d %.2f v %.1f clk %d", dt, x, z, s->x, s->z, cx, cz, d, v, RD32(CLOCK)); }
    }

    /* nearest cars within the hearing range */
    if (g_2k) game3d_check();
    int pick[MAXV], np = 0, nvo = (g_2k && g_game3d) ? 0 : g_nvoices;   /* the game's 3D sound already has them */
    for (int k = 0; k < nvo; k++) {
        int best = -1; float bd = g_range;
        for (int i = 0; i < NCARS; i++) {
            if (!g_c[i].eng || g_c[i].d >= bd) continue;
            int used = 0; for (int j = 0; j < np; j++) if (pick[j] == i) used = 1;
            if (!used) { bd = g_c[i].d; best = i; }
        }
        if (best < 0) break;
        pick[np++] = best;
    }
    /* keep voices on their car; free the ones whose car left, after they faded */
    for (int k = 0; k < MAXV; k++) {
        voice_t *v = &g_v[k]; if (v->car < 0) continue;
        int still = 0; for (int j = 0; j < np; j++) if (pick[j] == v->car) { still = 1; pick[j] = -1; }
        v->want = still;
        if (!still) { v->tgain = 0; if (v->gain < 1e-4f) v->car = -1; }
    }
    for (int j = 0; j < np; j++) {
        if (pick[j] < 0) continue;
        for (int k = 0; k < MAXV; k++) if (g_v[k].car < 0) { memset(&g_v[k], 0, sizeof g_v[k]); g_v[k].car = pick[j]; g_v[k].want = 1; g_v[k].ph[1] = 0.37 * g_smp[34].n; g_v[k].ph[2] = 0.71 * g_smp[35].n; break; }
    }

    /* per voice: revs -> band rates and weights, distance -> gain and highs, side -> pan */
    static const int bslot[3] = { 33, 34, 35 };
    for (int k = 0; k < MAXV; k++) {
        voice_t *v = &g_v[k]; if (v->car < 0) continue;
        uint32_t c = CARS + CSZ * v->car; carst_t *s = &g_c[v->car];
        float rpm = clampf(RD16(c + 0x62), 0, 18000), thr = clampf(RD16(c + 0xee), 0, 0x400) / 1024.f;
        int alive = g_c[v->car].eng;
        if (rpm < 500) rpm = 500;
        float nat[3];
        for (int b = 0; b < 3; b++) { nat[b] = g_smp[bslot[b]].rate * 3044.f / kband[b]; v->hz[b] = rpm * kband[b] / 3044.f * s->dop; }
        /* bands: 35 idle (~3700 rpm), 34 middle (~10500), 33 high (~13500); crossfade between them */
        float wi = 0, wm = 0, wh = 0;
        if (rpm <= nat[2]) wi = 1;
        else if (rpm < nat[1]) { float t = (rpm - nat[2]) / (nat[1] - nat[2]); wi = 1 - t; wm = t; }
        else if (rpm < nat[0]) { float t = (rpm - nat[1]) / (nat[0] - nat[1]); wm = 1 - t; wh = t; }
        else wh = 1;
        v->w[0] = sqrtf(wh); v->w[1] = sqrtf(wm); v->w[2] = sqrtf(wi);
        float dx = s->x - cx, dz = s->z - cz, d = s->d < 1 ? 1 : s->d;
        float side = (dx * rx + dz * rz) / d;              /* -1 left .. 1 right */
        float front = (dx * fx + dz * fz);
        float near = clampf(d / 4.f, 0, 1);                /* on top of the camera: centred */
        float tp = clampf(side * near, -1, 1) * 0.85f;
        v->pan += (tp - v->pan) * clampf(dt / 0.05f, 0, 1);
        v->fb += (clampf(front / d, -1, 1) * near - v->fb) * clampf(dt / 0.05f, 0, 1);
        float g = 1.f / (1.f + d / (g_tv ? 60.f : 20.f)) * (0.5f + 0.5f * thr) * (g_tv ? 1.1f : 0.8f) * g_vol_cars;
        if (front < 0) g *= 0.8f;
        v->tgain = alive && v->want && g_c[v->car].ok ? g : 0;
        float fc = clampf(16000.f / (1.f + d / 45.f), 350, 16000) * (front < 0 ? 0.7f : 1.f);
        v->lpa = 1.f - expf(-6.2832f * fc / rate);
    }
    { static float acc_t; acc_t += dt; static int dbg = -1; if (dbg < 0) dbg = getenv("GP3_SFX_DEBUG") != NULL;
      if (dbg && acc_t > 2) { acc_t = 0; char b[400]; int k = 0; b[0] = 0;
        for (int i = 0; i < MAXV; i++) if (g_v[i].car >= 0 && k < 350) k += snprintf(b + k, sizeof b - k, " car%d %.0fm g%.3f pan%.2f dop%.2f", g_v[i].car, g_c[g_v[i].car].d, g_v[i].tgain, g_v[i].pan, g_c[g_v[i].car].dop);
        LOG("sfx: tv %d master %.2f eng %02x %02x %02x | %02x %02x %02x mode %02x clockstill %.2f cam %.0f %.0f |%s", g_tv, g_master, RD8(SLOTS), RD8(SLOTS + 1), RD8(SLOTS + 6), RD8(SLOTS + 33), RD8(SLOTS + 34), RD8(SLOTS + 35), g_2k ? 0 : RD8(0xb93f18), g_clock_still, cx, cz, b); } }
    /* start: grid ambience from the siren until the cars move, then the start ambience once */
    /* the far field: every car in range without a voice of its own adds to one muffled engine
       (power sum of their gains, their revs and side averaged by gain), so a circuit is heard from afar */
    {
        float sg2 = 0, sr = 0, sp = 0, sw = 0, st = 0, sf = 0;
        for (int i = 0; i < NCARS; i++) {
            if (!g_c[i].eng || g_c[i].d >= g_range) continue;
            int has = 0; for (int k = 0; k < MAXV; k++) if (g_v[k].car == i && g_v[k].want) has = 1;
            if (has) continue;
            uint32_t c = CARS + CSZ * i;
            float rpm = clampf(RD16(c + 0x62), 0, 18000); if (rpm < 500) continue;
            float thr = clampf(RD16(c + 0xee), 0, 0x400) / 1024.f;
            float d = g_c[i].d < 1 ? 1 : g_c[i].d;
            float g = 1.f / (1.f + d / (g_tv ? 60.f : 20.f)) * (0.5f + 0.5f * thr) * (g_tv ? 1.1f : 0.8f) * g_vol_cars;
            float dx = g_c[i].x - cx, dz = g_c[i].z - cz;
            sg2 += g * g; sr += rpm * g; sp += (dx * rx + dz * rz) / d * g; sf += (dx * fx + dz * fz) / d * g; sw += g; st += thr * g;
        }
        voice_t *v = &g_far;
        if (sw > 1e-5f && nvo > 0) {                 /* only with the other cars' engines on */
            float rpm = sr / sw;
            if (v->car < 0) { memset(v, 0, sizeof *v); v->ph[1] = 0.21 * g_smp[34].n; v->ph[2] = 0.53 * g_smp[35].n; }
            v->car = NCARS; v->want = 1;
            float nat[3];
            for (int b = 0; b < 3; b++) { nat[b] = g_smp[33 + b].rate * 3044.f / kband[b]; v->hz[b] = rpm * kband[b] / 3044.f; }
            float wi = 0, wm = 0, wh = 0;
            if (rpm <= nat[2]) wi = 1; else if (rpm < nat[1]) { float t = (rpm - nat[2]) / (nat[1] - nat[2]); wi = 1 - t; wm = t; }
            else if (rpm < nat[0]) { float t = (rpm - nat[1]) / (nat[0] - nat[1]); wm = 1 - t; wh = t; } else wh = 1;
            v->w[0] = sqrtf(wh); v->w[1] = sqrtf(wm); v->w[2] = sqrtf(wi);
            v->tgain = sqrtf(sg2) * 0.9f;
            v->pan += (clampf(sp / sw, -1, 1) * 0.6f - v->pan) * clampf(dt / 0.3f, 0, 1);
            v->fb += (clampf(sf / sw, -1, 1) * 0.6f - v->fb) * clampf(dt / 0.3f, 0, 1);
            v->lpa = 1.f - expf(-6.2832f * 500.f / rate);
        } else { v->tgain = 0; if (v->gain < 1e-4f) v->car = -1; }
    }
    /* tunnel echo: sends for the cars inside, and the view car's own engine when the listener is inside */
    if (g_tunnel) {
        int fi = (focus >= CARS && focus < CARS + NCARS * CSZ) ? (int)((focus - CARS) / CSZ) : -1;
        int lis = 0;
        if (!g_tv) lis = fi >= 0 && car_in_tunnel(fi);
        else { float bd = 40; for (int i = 0; i < NCARS; i++) if (g_c[i].init && g_c[i].d < bd) { bd = g_c[i].d; lis = car_in_tunnel(i); } }
        static int was; if (lis != was && g_dbg_on()) LOG("sound: %s the tunnel", lis ? "into" : "out of"); was = lis;
        g_twet = lis ? 0.55f : 0.f;
        for (int k = 0; k < MAXV; k++) { voice_t *v = &g_v[k]; if (v->car < 0) continue; v->tsend = car_in_tunnel(v->car) ? 1.f : lis ? 0.6f : 0.f; }
        /* ghost: the view car (the game plays it dry; here only its echo) */
        voice_t *gv = &g_ghost;
        if (fi >= 0 && lis) {
            uint32_t c = focus; float rpm = clampf(RD16(c + 0x62), 500, 18000), thr = clampf(RD16(c + 0xee), 0, 0x400) / 1024.f;
            gv->car = fi; gv->pan = 0; gv->fb = 0; gv->lpa = 1;
            float nat[3];
            for (int b = 0; b < 3; b++) { nat[b] = g_smp[33 + b].rate * 3044.f / kband[b]; gv->hz[b] = rpm * kband[b] / 3044.f; }
            float wi = 0, wm = 0, wh = 0;
            if (rpm <= nat[2]) wi = 1; else if (rpm < nat[1]) { float t = (rpm - nat[2]) / (nat[1] - nat[2]); wi = 1 - t; wm = t; }
            else if (rpm < nat[0]) { float t = (rpm - nat[1]) / (nat[0] - nat[1]); wm = 1 - t; wh = t; } else wh = 1;
            gv->w[0] = sqrtf(wh); gv->w[1] = sqrtf(wm); gv->w[2] = sqrtf(wi);
            gv->tgain = (0.5f + 0.5f * thr) * 0.9f * g_vol_cars; gv->tsend = 1;
        } else { gv->tgain = 0; gv->tsend = 0; if (gv->gain < 1e-4f) gv->car = -1; }
    }
    /* a beep for each red light coming on (0xB93FF9: lights on, 0..5; back to 0 at the start) */
    if (g_lights) {
        static int prev = -1; int n = RD8(LIGHTS);
        if (n != prev && g_dbg_on()) LOG("sound: lights %d -> %d (running %d, clock still %.2f s)", prev, n, running, g_clock_still);
        if (prev >= 0 && n > prev && n <= 5 && running) { play_shot(g_beep, g_beep_n, 44100, 0.6f * g_beep_vol, 0); if (g_dbg_on()) LOG("sound: start light %d", n); }
        prev = n;
    }
    /* pit lane: the siren where the car's pit limiter takes over - its pit lane flag (+0x9D bit 0x20)
       is on and its speed comes down to the limit (the game's own limiter test: 0x1280) */
    if (g_pit && g_smp[32].s) {
        static uint8_t done[NCARS];
        for (int i = 0; i < NCARS; i++) {
            uint32_t c = CARS + CSZ * i; uint8_t f = RD8(c + 0x9d) & 0x20;
            unsigned spd = RDU16(c + 0x9a);
            if (!f) { done[i] = 0; continue; }
            if (!done[i] && running && spd > 600 && spd <= 0x1280 + 0x180) {
                done[i] = 1;
                shot_t *h = play_shot(g_smp[32].s, g_smp[32].n, g_smp[32].rate, 0, 0);
                if (h) { h->car = i; h->base = g_siren_vol; h->g = -1; }
                float dx = g_c[i].x - cx, dz = g_c[i].z - cz, d = sqrtf(dx * dx + dz * dz);
                LOG("sound: car %d at the pit limiter (%.0f m from the camera)", i, d);
            } else if (!done[i] && spd <= 600) done[i] = 1;          /* started in the pits: no siren */
        }
    }
    /* sounds that follow a car: distance (volume, fewer highs), side, pass-by pitch */
    for (int k = 0; k < 6; k++) {
        shot_t *h = &g_shots[k]; if (!h->on || h->car < 0) continue;
        carst_t *c = &g_c[h->car];
        float dx = c->x - cx, dz = c->z - cz, d = sqrtf(dx * dx + dz * dz);
        uint32_t cp = CARS + CSZ * h->car;
        if (cp == focus && !g_tv) d = 0;                               /* on board this car: right here */
        h->tg = 0.45f / (1.f + d / 60.f) + 0.02f;
        h->tp = d > 1 ? clampf((dx * rx + dz * rz) / d, -1, 1) * 0.7f : 0;
        h->tf = d > 1 ? clampf((dx * fx + dz * fz) / d, -1, 1) * 0.8f : 0;
        h->dop = (cp == focus && !g_tv) ? 1 : c->dop;
        h->lpa = clampf(1.f - d / 400.f, 0.08f, 1.f);
        if (h->g < 0) { h->g = h->tg; h->p = h->tp; h->f = h->tf; }
    }
    if (g_start_amb && g_smp[36].s && g_smp[37].s) {
        int siren = RD8(SLOTS + 32) & 0x80, moving = 0;
        for (int i = 0; i < NCARS; i++) if (RDU16(CARS + CSZ * i + 0x9a) > 400) moving++;
        static int rearm = 1;                     /* the grid ambience starts again only after the siren flag went off */
        if (!siren) rearm = 1;
        /* cars revving: only with engines running, as many as are running (all off on the grid
           or in the garage: silence, like the player's car) */
        int ncar = 0, nrun = 0;
        for (int i = 0; i < NCARS; i++) { uint32_t c = CARS + CSZ * i; if (RD32(c) == 0 && RD32(c + 4) == 0) continue; if (RD8(c + 0x7a) & 0xa0) continue;
            ncar++; if (!g_grid_off && !(RD8(c + 0x8d) & 0x80) && RD16(c + 0x62) >= 500) nrun++; }
        float runf = ncar ? (float)nrun / ncar : 0;
        static int armed;                         /* siren heard; the ambience waits for the engines */
        if (siren && rearm) { rearm = 0; armed = 1; }
        if (moving >= 6 && g_start_state != 1) armed = 0;
        if (g_start_state == 0 && armed && runf >= 0.5f) { armed = 0; g_start_state = 1; g_grid.on = 1; g_grid.pos = 0; g_grid.tgain = 0.3f * g_vol_amb * runf; LOG("sound: grid ambience (%d of %d engines running)", nrun, ncar); }
        else if (g_start_state == 1 && moving >= 6) {
            g_start_state = 2; g_grid.tgain = 0; g_start.on = 1; g_start.pos = 0; g_start.gain = g_start.tgain = 0.35f * g_vol_amb;
            LOG("sound: start ambience");
        }
        if (g_start_state == 1) g_grid.tgain = 0.3f * g_vol_amb * runf;   /* follows the engines running */
        if (g_start_state == 1 && !engine_on && g_clock_still > 3) { g_start_state = 0; g_grid.tgain = 0; }
        if (g_start_state == 2 && moving < 2 && !siren) g_start_state = 0;   /* next session */
    }
}

static void amb_mix(amb_t *a, float *acc, uint32_t frames, int rate) {
    if (!a->on) return;
    const smp_t *s = &g_smp[a->slot]; if (!s->s) { a->on = 0; return; }
    double step = (double)s->rate / rate;
    float ga = 1.f / (0.4f * rate);
    for (uint32_t i = 0; i < frames; i++) {
        a->gain += (a->tgain > a->gain ? 1 : -1) * ga * (a->tgain > a->gain ? 1.f : 1.5f);
        if (fabsf(a->gain - a->tgain) < ga * 2) a->gain = a->tgain;
        if (a->pos >= s->n) { if (a->loop) a->pos -= s->n; else { a->on = 0; return; } }
        float v = smpat(s, a->pos) * a->gain * g_master;
        static const float w4[4] = { 1, 1, 0.6f, 0.6f };   /* the crowd and the grid around: some behind too */
        put(acc, i, v, w4);
        a->pos += step;
    }
    if (a->tgain == 0 && a->gain == 0) a->on = 0;
}

/* adds the extra sounds to a float mix at the given rate: nch 2 = interleaved L R; nch 6 = 5.1
   (front L, front R, centre, LFE, rear L, rear R), with the cars behind the camera in the rear pair */
void gp3sfx_mix_n(float *acc, uint32_t frames, int rate, int nch) {
    if (!g_on || !frames) return;
    g_nch = nch == 6 ? 4 : 2;
    const int S = g_nch;
    update((float)frames / rate, rate);
    static float *out; static uint32_t outn;
    if (outn < frames * 4) { free(out); out = malloc(sizeof(float) * 4 * frames); outn = out ? frames * 4 : 0; }
    if (!out) return;
    memset(out, 0, sizeof(float) * S * frames);
    static const int bslot[3] = { 33, 34, 35 };
    float ga = 1.f - expf(-1.f / (0.03f * rate));
    static float *rin; static uint32_t rinn;
    if (rinn < frames) { free(rin); rin = malloc(sizeof(float) * frames); rinn = rin ? frames : 0; }
    if (rin) memset(rin, 0, sizeof(float) * frames);
    for (int k = 0; k <= MAXV + 1; k++) {
        voice_t *v = k < MAXV ? &g_v[k] : k == MAXV ? &g_ghost : &g_far;
        if (v->car < 0 || (k == MAXV && !g_tunnel)) continue;
        int dry = k != MAXV;
        double st[3]; for (int b = 0; b < 3; b++) st[b] = v->hz[b] / rate;
        float w[4]; wts(w, v->pan, v->fb);
        for (uint32_t i = 0; i < frames; i++) {
            v->gain += (v->tgain - v->gain) * ga;
            float x = 0;
            for (int b = 0; b < 3; b++) {
                if (v->w[b] < 0.01f) { v->ph[b] += st[b]; while (v->ph[b] >= g_smp[bslot[b]].n) v->ph[b] -= g_smp[bslot[b]].n; continue; }
                const smp_t *s = &g_smp[bslot[b]];
                x += smpat(s, v->ph[b]) * v->w[b];
                v->ph[b] += st[b]; if (v->ph[b] >= s->n) v->ph[b] -= s->n;
            }
            x *= v->gain * g_master;
            v->send += (v->tsend - v->send) * ga;
            if (rin) rin[i] += x * v->send;
            if (!dry) continue;
            v->lpL += (x - v->lpL) * v->lpa;
            put(out, i, v->lpL, w);
        }
    }
    if (g_tunnel && rin && (g_twet > 0 || g_wet > 1e-4f)) {
        if (S == 2) rev_run(rin, out, frames, rate);
        else {                                   /* the echo all around: front and rear */
            static float *rv; static uint32_t rvn;
            if (rvn < frames) { free(rv); rv = malloc(sizeof(float) * 2 * frames); rvn = rv ? frames : 0; }
            if (rv) { memset(rv, 0, sizeof(float) * 2 * frames); rev_run(rin, rv, frames, rate);
                for (uint32_t i = 0; i < frames; i++) { out[4 * i] += rv[2 * i] * 0.8f; out[4 * i + 1] += rv[2 * i + 1] * 0.8f; out[4 * i + 2] += rv[2 * i] * 0.8f; out[4 * i + 3] += rv[2 * i + 1] * 0.8f; } }
        }
    }
    amb_mix(&g_grid, out, frames, rate);
    amb_mix(&g_start, out, frames, rate);
    shots_mix(out, frames, rate);
    /* limiter: the extra layer (a buffer of its own on Windows) never goes past 0.92. The gain comes down ahead of a
       peak (2 ms look-ahead) and goes back up slowly, so loud beeps get louder without being
       clipped into a harsh buzz (it used to bend every sample over 0.3) */
    #define LA 96
    static float dl[4 * LA]; static uint32_t dp; static float lg = 1.f;
    const float ceil_ = 0.92f, rel = 1.f - expf(-1.f / (0.15f * rate));
    static float need[LA]; static uint32_t np2;
    for (uint32_t i = 0; i < frames; i++) {
        float a = 0; for (int c = 0; c < S; c++) { float b = fabsf(out[S * i + c]); if (b > a) a = b; }
        float want = a > ceil_ ? ceil_ / a : 1.f;
        need[np2] = want; np2 = (np2 + 1) % LA;
        float m = 1.f; for (int q = 0; q < LA; q++) if (need[q] < m) m = need[q];   /* lowest gain needed in the window */
        if (m < lg) lg += (m - lg) * 0.25f; else lg += (m - lg) * rel;
        float y[4];
        for (int c = 0; c < 4; c++) { y[c] = c < S ? dl[4 * dp + c] : 0; dl[4 * dp + c] = c < S ? out[S * i + c] : 0; }
        dp = (dp + 1) % LA;
        for (int c = 0; c < S; c++) { y[c] *= lg; if (y[c] > ceil_) y[c] = ceil_; else if (y[c] < -ceil_) y[c] = -ceil_; out[S * i + c] = y[c]; }
        if (nch == 6) {
            float *q = acc + 6 * i; q[0] += y[0]; q[1] += y[1]; q[4] += y[2]; q[5] += y[3];
            /* LFE (subwoofer): the low end (below 120 Hz) of everything this layer plays, as a
               home cinema's bass management would send it; the centre stays free for voices */
            static float l1, l2, la; static int brate;   /* two one-pole low-pass stages at 120 Hz */
            if (brate != rate) { brate = rate; la = 1.f - expf(-2.f * 3.14159265f * 120.f / rate); l1 = l2 = 0; }
            float m = (y[0] + y[1] + y[2] + y[3]) * 0.5f;
            l1 += (m - l1) * la; l2 += (l1 - l2) * la;
            float o = l2;
            q[3] += o * g_lfe;
        }
        else { acc[2 * i] += y[0]; acc[2 * i + 1] += y[1]; }
    }
    if (g_rec) {                                 /* testing: the layer as stereo (rear folded in) */
        int16_t buf[2048]; uint32_t done = 0;
        while (done < frames) {
            uint32_t n = frames - done > 1024 ? 1024 : frames - done;
            for (uint32_t i = 0; i < n; i++) for (int c = 0; c < 2; c++) {
                const float *q = out + S * (done + i); float v = (q[c] + (S == 4 ? 0.7f * q[2 + c] : 0)) * 32767.f;
                buf[2 * i + c] = v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v; }
            fwrite(buf, 4, n, g_rec); done += n;
        }
    }
}
void gp3sfx_mix(float *acc, uint32_t frames, int rate) { gp3sfx_mix_n(acc, frames, rate, 2); }
