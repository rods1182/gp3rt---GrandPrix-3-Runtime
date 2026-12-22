/* In-between pictures from the draw lists (experimental, "frame interpolation").
 *
 * GP3 draws every picture with pre-transformed vertices (screen x, y, z, 1/w). This layer records
 * every command of a picture (clears, draws, pixel uploads, blits, copies). When the game presents
 * picture N, the draws of N are paired with the same objects in picture N-1 (same texture,
 * primitive, vertex count, index count, blend, z-write; in order), the whole list of N is played
 * again into a spare target with paired vertex positions half way between N-1 and N, that picture
 * is shown, and then the real picture N is shown. The game keeps running at its own pace (AI,
 * physics, sound untouched); only the screen gets twice as many pictures, half a step late.
 *
 *   GP3RT_INTERP=1         turn it on (ini [video] interp_frames=1 sets this)
 *   GP3RT_INTERP_STATS=1   log how well pictures pair up (also works with it off) */
#include "rdr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

void rt_log(int lvl, const char *fmt, ...);
uint64_t rt_now_us(void);
void os_sleep_us(uint64_t us);

enum { C_CLEAR, C_DRAW, C_UPLOAD, C_BLIT, C_COPY, C_COPYFROM };
typedef struct {
    int kind; rtarget_t *t, *src;
    /* draw */
    rstate_t st; int prim, nv, ni, vfirst, ifirst;
    const void *tex; int blend;
    int pair;                    /* index of the paired draw in the previous picture, -1 none */
    /* clear */
    int rects[16 * 4], nrects, color, depth, vx, vy, vw, vh; uint32_t argb; float z;
    /* upload / blit / copy */
    int a[8]; int keyed; size_t pfirst; int pw, ph;
} icmd_t;
typedef struct {
    icmd_t *c; int nc, ccap;
    rvert_t *v; int nv, vcap;
    uint16_t *ix; int ni, icap;
    uint32_t *px; size_t np, pcap;
    rtarget_t *presented; int ndraws;
} iframe_t;

static rbackend_t *g_in;
static iframe_t g_fr[2]; static int g_cur;
static int g_on, g_stats, g_anygap;   /* g_anygap: tests only (headless runs slowly) */
static long g_frames, g_draws, g_matched, g_verts, g_mverts, g_made, g_skipped;
static double g_disp;
static uint64_t g_last_present;
/* target sizes (for the spare target) */
typedef struct { rtarget_t *t; int w, h, s; } tinfo_t;
static tinfo_t g_ti[64]; static int g_nti;
static rtarget_t *g_prev_copy;   /* debug dumps only */
static rtarget_t *g_spare; static int g_spare_w, g_spare_h, g_spare_s;

static void *grow(void *p, int *cap, int need, size_t el, int first) {
    if (need <= *cap) return p;
    while (need > *cap) *cap = *cap ? *cap * 2 : first;
    return realloc(p, (size_t)*cap * el);
}
static icmd_t *cmd_new(iframe_t *f, int kind, rtarget_t *t) {
    f->c = grow(f->c, &f->ccap, f->nc + 1, sizeof *f->c, 1024);
    icmd_t *c = &f->c[f->nc++]; c->kind = kind; c->t = t; c->src = NULL; c->pair = -1;
    return c;
}
static size_t px_add(iframe_t *f, const uint32_t *p, int pitch, int w, int h) {
    size_t need = f->np + (size_t)w * h;
    if (need > f->pcap) { while (need > f->pcap) f->pcap = f->pcap ? f->pcap * 2 : (1u << 20); f->px = realloc(f->px, f->pcap * 4); }
    size_t at = f->np;
    for (int y = 0; y < h; y++) memcpy(f->px + at + (size_t)y * w, p + (size_t)y * pitch, (size_t)w * 4);
    f->np = need; return at;
}
static void fr_reset(iframe_t *f) { f->nc = f->nv = f->ni = 0; f->np = 0; f->presented = NULL; f->ndraws = 0; }

static int same(const icmd_t *a, const icmd_t *b) {
    return b->kind == C_DRAW && a->tex == b->tex && a->prim == b->prim && a->nv == b->nv && a->ni == b->ni &&
           a->blend == b->blend && a->st.zwrite == b->st.zwrite;
}
/* pair the draws of `now` with those of `prev` (in order, greedy, window of 64 draws) */
static void pair_up(iframe_t *now, iframe_t *prev) {
    int j = 0;
    for (int i = 0; i < now->nc; i++) {
        icmd_t *a = &now->c[i];
        if (a->kind != C_DRAW) continue;
        a->pair = -1; g_draws++; g_verts += a->nv;
        int seen = 0;
        for (int k = j; k < prev->nc && seen < 64; k++) {
            if (prev->c[k].kind != C_DRAW) continue;
            seen++;
            if (!same(a, &prev->c[k])) continue;
            a->pair = k; g_matched++; g_mverts += a->nv; j = k + 1;
            if (g_stats) {
                double m = 0;
                for (int q = 0; q < a->nv; q++) {
                    const rvert_t *p = &prev->v[prev->c[k].vfirst + q], *c = &now->v[a->vfirst + q];
                    double dx = c->x - p->x, dy = c->y - p->y; m += sqrt(dx * dx + dy * dy);
                }
                g_disp += m / (a->nv ? a->nv : 1);
            }
            break;
        }
    }
}

static tinfo_t *tinfo(rtarget_t *t) { for (int i = 0; i < g_nti; i++) if (g_ti[i].t == t) return &g_ti[i]; return NULL; }

/* play picture `now` again into the spare target with paired positions half way; 1 = done */
static int make_between(iframe_t *now, iframe_t *prev, rtarget_t *shown) {
    tinfo_t *ti = tinfo(shown);
    if (!ti) return 0;
    if (!g_spare || g_spare_w != ti->w || g_spare_h != ti->h || g_spare_s != ti->s) {
        if (g_spare) g_in->target_destroy(g_spare);
        g_spare = g_in->target_create(ti->w, ti->h, ti->s); g_spare_w = ti->w; g_spare_h = ti->h; g_spare_s = ti->s;
        if (!g_spare) return 0;
    }
    static rvert_t *tmp; static int tcap;
    float lim = (float)ti->w * 0.12f;                /* a vertex jumping further than this is not the same object */
    for (int i = 0; i < now->nc; i++) {
        icmd_t *c = &now->c[i];
        if (c->t != shown) continue;                   /* pictures drawn into other targets are already there */
        rtarget_t *t = g_spare;
        switch (c->kind) {
        case C_CLEAR: g_in->clear(t, c->nrects ? c->rects : NULL, c->nrects, c->color, c->argb, c->depth, c->z, c->vx, c->vy, c->vw, c->vh); break;
        case C_UPLOAD: g_in->target_upload(t, now->px + c->pfirst, c->pw, c->a[0], c->a[1], c->pw, c->ph); break;
        case C_BLIT: g_in->blit(t, c->a[0], c->a[1], c->a[2], c->a[3], now->px + c->pfirst, c->pw, c->ph, c->pw, c->keyed); break;
        case C_COPY: g_in->copy(t, c->a[0], c->a[1], c->a[2], c->a[3], c->a[4], c->a[5], c->a[6], c->a[7]); break;
        case C_COPYFROM: g_in->copy_from(t, c->a[0], c->a[1], c->a[2], c->a[3], c->src == shown ? g_spare : c->src, c->a[4], c->a[5], c->a[6], c->a[7]); break;
        case C_DRAW: {
            const rvert_t *v = now->v + c->vfirst;
            if (c->pair >= 0) {
                tmp = grow(tmp, &tcap, c->nv, sizeof *tmp, 4096);
                const rvert_t *p = prev->v + prev->c[c->pair].vfirst;
                int ok = 1;
                for (int q = 0; q < c->nv && ok; q++) {
                    if (fabsf(v[q].x - p[q].x) > lim || fabsf(v[q].y - p[q].y) > lim || (v[q].w > 0) != (p[q].w > 0)) ok = 0;
                }
                if (ok) {
                    for (int q = 0; q < c->nv; q++) {
                        tmp[q] = v[q];
                        tmp[q].x = 0.5f * (v[q].x + p[q].x); tmp[q].y = 0.5f * (v[q].y + p[q].y);
                        tmp[q].z = 0.5f * (v[q].z + p[q].z); tmp[q].w = 0.5f * (v[q].w + p[q].w);
                    }
                    v = tmp;
                }
            }
            g_in->draw(t, &c->st, c->prim, v, c->nv, c->ni ? now->ix + c->ifirst : NULL, c->ni);
            break; }
        }
    }
    return 1;
}

static void stats_log(void) {
    if (!(g_stats || g_on) || ++g_frames % 1024) return;
    rt_log(0, "interp stats: %ld pictures, draws paired %.1f%%, vertices paired %.1f%%, mean move %.1f px; in-between made %ld, skipped %ld",
           g_frames, 100.0 * g_matched / (g_draws ? g_draws : 1), 100.0 * g_mverts / (g_verts ? g_verts : 1),
           g_disp / (g_matched ? g_matched : 1), g_made, g_skipped);
    g_draws = g_matched = g_verts = g_mverts = 0; g_disp = 0; g_made = g_skipped = 0;
}

static rtex_t *i_tex_create(int w, int h, int l) { return g_in->tex_create(w, h, l); }
static void i_tex_upload(rtex_t *t, int level, int w, int h, const uint32_t *p) { g_in->tex_upload(t, level, w, h, p); }
static void i_tex_destroy(rtex_t *t) { g_in->tex_destroy(t); }
static rtarget_t *i_target_create(int w, int h, int s) {
    rtarget_t *t = g_in->target_create(w, h, s);
    if (t) { tinfo_t *ti = tinfo(t); if (!ti && g_nti < 64) ti = &g_ti[g_nti++]; if (ti) { ti->t = t; ti->w = w; ti->h = h; ti->s = s; } }
    return t;
}
static void i_target_destroy(rtarget_t *t) {
    tinfo_t *ti = tinfo(t); if (ti) *ti = g_ti[--g_nti];
    fr_reset(&g_fr[0]); fr_reset(&g_fr[1]);          /* forget recorded pictures that may mention it */
    g_in->target_destroy(t);
}
static void i_target_upload(rtarget_t *t, const uint32_t *p, int pitch, int x, int y, int w, int h) {
    if (g_on && w > 0 && h > 0) { iframe_t *f = &g_fr[g_cur]; icmd_t *c = cmd_new(f, C_UPLOAD, t); c->a[0] = x; c->a[1] = y; c->pw = w; c->ph = h; c->pfirst = px_add(f, p, pitch, w, h); }
    g_in->target_upload(t, p, pitch, x, y, w, h);
}
static void i_target_download(rtarget_t *t, uint32_t *p, int pitch, int y0, int n) { g_in->target_download(t, p, pitch, y0, n); }
static int i_target_read_async(rtarget_t *t, uint32_t *p, int pitch) { return g_in->target_read_async ? g_in->target_read_async(t, p, pitch) : 0; }
static void i_clear(rtarget_t *t, const int *r, int n, int col, uint32_t argb, int d, float z, int vx, int vy, int vw, int vh) {
    if (g_on) {
        icmd_t *c = cmd_new(&g_fr[g_cur], C_CLEAR, t);
        c->nrects = r && n > 0 && n <= 16 ? n : 0; if (c->nrects) memcpy(c->rects, r, c->nrects * 4 * sizeof(int));
        c->color = col; c->argb = argb; c->depth = d; c->z = z; c->vx = vx; c->vy = vy; c->vw = vw; c->vh = vh;
    }
    g_in->clear(t, r, n, col, argb, d, z, vx, vy, vw, vh);
}
static void i_draw(rtarget_t *t, const rstate_t *s, int prim, const rvert_t *v, int nv, const uint16_t *idx, int ni) {
    if (g_on || g_stats) {
        iframe_t *f = &g_fr[g_cur];
        icmd_t *c = cmd_new(f, C_DRAW, t);
        c->st = *s; c->prim = prim; c->nv = nv; c->ni = idx ? ni : 0;
        c->tex = s->nstages > 0 ? (const void *)s->st[0].tex : NULL; c->blend = s->blend ? s->srcblend * 16 + s->dstblend : 0;
        f->v = grow(f->v, &f->vcap, f->nv + nv, sizeof *f->v, 65536);
        c->vfirst = f->nv; memcpy(f->v + f->nv, v, nv * sizeof *v); f->nv += nv;
        if (c->ni) { f->ix = grow(f->ix, &f->icap, f->ni + c->ni, sizeof *f->ix, 65536); c->ifirst = f->ni; memcpy(f->ix + f->ni, idx, c->ni * sizeof *idx); f->ni += c->ni; }
        f->ndraws++;
    }
    g_in->draw(t, s, prim, v, nv, idx, ni);
}
static void i_blit(rtarget_t *t, int dx, int dy, int dw, int dh, const uint32_t *p, int sw, int sh, int pitch, int keyed) {
    if (g_on && sw > 0 && sh > 0) { iframe_t *f = &g_fr[g_cur]; icmd_t *c = cmd_new(f, C_BLIT, t); c->a[0] = dx; c->a[1] = dy; c->a[2] = dw; c->a[3] = dh; c->pw = sw; c->ph = sh; c->keyed = keyed; c->pfirst = px_add(f, p, pitch, sw, sh); }
    g_in->blit(t, dx, dy, dw, dh, p, sw, sh, pitch, keyed);
}
static void i_copy(rtarget_t *t, int dx, int dy, int dw, int dh, int sx, int sy, int sw, int sh) {
    if (g_on) { icmd_t *c = cmd_new(&g_fr[g_cur], C_COPY, t); int a[8] = { dx, dy, dw, dh, sx, sy, sw, sh }; memcpy(c->a, a, sizeof a); }
    g_in->copy(t, dx, dy, dw, dh, sx, sy, sw, sh);
}
static void i_copy_from(rtarget_t *d, int dx, int dy, int dw, int dh, rtarget_t *s, int sx, int sy, int sw, int sh) {
    if (g_on) { icmd_t *c = cmd_new(&g_fr[g_cur], C_COPYFROM, d); c->src = s; int a[8] = { dx, dy, dw, dh, sx, sy, sw, sh }; memcpy(c->a, a, sizeof a); }
    g_in->copy_from(d, dx, dy, dw, dh, s, sx, sy, sw, sh);
}
static void next_picture(void) { g_cur ^= 1; fr_reset(&g_fr[g_cur]); }

int write_png(const char *path, const uint32_t *xrgb, int w, int h, int pitch_px);
static void dump_one(rtarget_t *t, int w, int h, const char *name) {
    uint32_t *b = malloc((size_t)w * h * 4); if (!b) return;
    g_in->target_download(t, b, w, 0, h);
    write_png(name, b, w, h, w);
    free(b);
}
static void dump_pair(rtarget_t *t, int w, int h) {
    static int n; char nm[700]; const char *d = getenv("GP3RT_INTERP_DUMP");
    if (n >= 15) return;
    snprintf(nm, sizeof nm, "%s/interp%02d_a_anterior.png", d, n); if (g_prev_copy) dump_one(g_prev_copy, w, h, nm);
    snprintf(nm, sizeof nm, "%s/interp%02d_b_meio.png", d, n); dump_one(g_spare, w, h, nm);
    snprintf(nm, sizeof nm, "%s/interp%02d_c_atual.png", d, n); dump_one(t, w, h, nm);
    if (++n == 15) rt_log(0, "frame interpolation: 15 sets of pictures saved in %s", d);
}
static void i_present(rtarget_t *t, int w, int h) {
    iframe_t *now = &g_fr[g_cur], *prev = &g_fr[g_cur ^ 1];
    uint64_t t0 = rt_now_us(), gap = t0 - g_last_present;
    if ((g_on || g_stats) && prev->ndraws && now->ndraws) pair_up(now, prev);
    /* only during the 3D view: both pictures mostly drawn, shown at the game's step (not menus,
     * not fast-forward replays), into a target we know */
    if (g_on && prev->ndraws > 50 && now->ndraws > 50 && (g_anygap || (gap > 20000 && gap < 80000)) && prev->presented && tinfo(t)) {
        long m0 = 0, n0 = 0;
        for (int i = 0; i < now->nc; i++) if (now->c[i].kind == C_DRAW) { n0++; if (now->c[i].pair >= 0) m0++; }
        if (m0 * 10 >= n0 * 7 && make_between(now, prev, t)) {
            if (getenv("GP3RT_INTERP_DUMP") && g_made % 60 == 30) dump_pair(t, w, h);
            g_in->present(g_spare, w, h);
            g_made++;
            /* the real picture half a step later (with vsync the present above already waited one refresh) */
            uint64_t half = gap / 2, el = rt_now_us() - t0;
            if (!g_anygap && el + 2000 < half) os_sleep_us(half - el - 2000);
        } else g_skipped++;
    }
    g_last_present = rt_now_us();
    now->presented = t;
    if (getenv("GP3RT_INTERP_DUMP") && g_spare) { if (!g_prev_copy) g_prev_copy = g_in->target_create(g_spare_w, g_spare_h, g_spare_s); if (g_prev_copy) g_in->copy_from(g_prev_copy, 0, 0, w, h, t, 0, 0, w, h); }
    stats_log();
    g_in->present(t, w, h);
    next_picture();
}
static void i_present_argb(const uint32_t *p, int w, int h, int pitch) {
    g_last_present = rt_now_us();
    fr_reset(&g_fr[g_cur ^ 1]); next_picture();          /* software picture: nothing to pair with */
    g_in->present_argb(p, w, h, pitch);
}

static rbackend_t g_ib = { "interp", i_tex_create, i_tex_upload, i_tex_destroy, i_target_create, i_target_destroy,
                           i_target_upload, i_target_download, i_clear, i_draw, i_blit, i_copy, i_present, i_present_argb, i_copy_from };
rbackend_t *rdr_interp_wrap(rbackend_t *inner) {
    g_in = inner;
    const char *e = getenv("GP3RT_INTERP"); g_on = e && atoi(e) != 0;
    g_anygap = getenv("GP3RT_INTERP_ANYGAP") != NULL;
    e = getenv("GP3RT_INTERP_STATS"); g_stats = e && atoi(e) != 0;
    rt_log(0, "frame interpolation: %s%s", g_on ? "on (an in-between picture before each game picture)" : "off", g_stats ? ", logging pairing" : "");
    g_ib.name = inner->name;
    g_ib.target_read_async = inner->target_read_async ? i_target_read_async : NULL;
    return &g_ib;
}
