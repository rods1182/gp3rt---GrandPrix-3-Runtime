/* Frame dump (diagnostics): a wrapper backend that, when armed (Ctrl+Print
 * Screen), writes a description of every renderer call of the next frame to
 * <dir>/frame.txt plus the textures of large draws as PNG, so a visual glitch
 * reported by a player can be traced to the exact draw call.
 * It keeps a CPU copy of level 0 of every texture while enabled. */
#include "rdr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

extern int write_png_rgba(const char *path, const uint32_t *argb, int w, int h);
extern int g_spray_opacity;
void rt_log(int lvl, const char *fmt, ...);
int plat_mkdir(const char *path);

typedef struct { rtex_t *real; int w, h, id, dumped, levels, lvl_seen; uint32_t *px; } ftex_t;
typedef struct { rtarget_t *real; int w, h, id; } ftgt_t;
static rbackend_t *g_in;
static volatile int g_armed;     /* 1 = record the next frame */
static int g_recording;
static FILE *g_ft;
static char g_dir[600];
static int g_next_tex = 1, g_next_tgt = 1, g_ndraw;
static int g_count;
static char g_base[600];
static char g_auto_base[600];   /* set by the asphalt probe: the next dump goes to its session folder */
static void p_clear(rtarget_t *t, const int *r, int n);

void rdr_framedump_arm(void) { if (g_in && !g_armed && !g_recording) g_armed = 1; }

static rtex_t *f_tex_create(int w, int h, int l) {
    ftex_t *t = calloc(1, sizeof *t); t->real = g_in->tex_create(w, h, l); t->w = w; t->h = h; t->id = g_next_tex++; t->levels = l;
    return (rtex_t *)t;
}
static void f_tex_upload(rtex_t *tt, int level, int w, int h, const uint32_t *p) {
    ftex_t *t = (ftex_t *)tt;
    if (level < 31) t->lvl_seen |= 1 << level;
    if (level == 0) { if (!t->px || w != t->w || h != t->h) { free(t->px); t->px = malloc((size_t)w * h * 4); t->w = w; t->h = h; } if (t->px) memcpy(t->px, p, (size_t)w * h * 4); t->dumped = 0; }
    g_in->tex_upload(t->real, level, w, h, p);
}
static void f_tex_destroy(rtex_t *tt) { ftex_t *t = (ftex_t *)tt; g_in->tex_destroy(t->real); free(t->px); free(t); }
static rtarget_t *f_target_create(int w, int h, int s) { ftgt_t *t = calloc(1, sizeof *t); t->real = g_in->target_create(w, h, s); t->w = w; t->h = h; t->id = g_next_tgt++; return (rtarget_t *)t; }
static void f_target_destroy(rtarget_t *tt) { ftgt_t *t = (ftgt_t *)tt; g_in->target_destroy(t->real); free(t); }
#define T(x) (((ftgt_t *)(x))->real)
static void f_target_upload(rtarget_t *t, const uint32_t *p, int pitch, int x, int y, int w, int h) {
    if (g_recording) fprintf(g_ft, "UPLOAD target#%d rect %d,%d %dx%d\n", ((ftgt_t *)t)->id, x, y, w, h);
    g_in->target_upload(T(t), p, pitch, x, y, w, h);
}
static void f_target_download(rtarget_t *t, uint32_t *p, int pitch, int y0, int n) {
    if (g_recording) fprintf(g_ft, "DOWNLOAD target#%d rows %d..%d\n", ((ftgt_t *)t)->id, y0, y0 + n - 1);
    g_in->target_download(T(t), p, pitch, y0, n);
}
static void f_clear(rtarget_t *t, const int *r, int n, int c, uint32_t argb, int d, float z, int vx, int vy, int vw, int vh) {
    if (g_recording) {
        fprintf(g_ft, "CLEAR target#%d color=%d argb=%08x depth=%d z=%.3f rects=%d vp=%d,%d %dx%d", ((ftgt_t *)t)->id, c, argb, d, z, n, vx, vy, vw, vh);
        for (int i = 0; i < n && i < 8; i++) fprintf(g_ft, " [%d,%d-%d,%d]", r[i * 4], r[i * 4 + 1], r[i * 4 + 2], r[i * 4 + 3]);
        fputc('\n', g_ft);
    }
    if (c) p_clear(t, r, n);
    g_in->clear(T(t), r, n, c, argb, d, z, vx, vy, vw, vh);
}

/* ---------------------------------------------------------------------------------------------
 * Asphalt probe ([debug] asphalt_probe=1): a collector for the track surface glitch above 1080p.
 * GP3 copies rows of the picture (the scenery, mirrored) into the area of each road segment and
 * then draws the segment over them: the copies are the wet track reflection. Where no draw covers
 * a copied pixel, the raw reflection stays on screen. Every frame the probe marks the pixels of
 * those copies and unmarks the ones a later draw, clear or blit covers; what is left at the
 * present is the glitch. It logs when it starts and stops, how big it is and where, and, the
 * first times it is big, saves the exact pixels, the next frame's draw list, a screenshot and a
 * snapshot of the game's memory - all in gp3rt_coleta/<session>/.
 * ------------------------------------------------------------------------------------------- */
#include <math.h>
int g_asphalt_probe; char g_probe_dir[600], g_probe_logpath[600];
__attribute__((weak)) char g_gl_info[300];   /* filled by rdr_gl.c where it is linked */
extern int gp3_probe_snapshot(const char *path);
extern int gp3_probe_game_info(char *out, int n);
void plat_request_shot(void);
static ftgt_t *g_pt;                       /* the target the reflection copies go to */
static uint8_t *g_pm; static int g_pw, g_ph; /* the mask: 1 = reflection pixel not covered (yet) */
static int *g_prow; static int g_pmin = 1 << 30, g_pmax = -1;
static long g_pmarked_frame;               /* reflection pixels copied this frame */
static FILE *g_plog; static char g_psess[700];
static long g_pframes, g_pbad_frames, g_pmax_px, g_pep_max, g_pep_start, g_pep_frames, g_pgood_run, g_pnext_dump;
static int g_pdumps, g_pin_ep, g_pep_n; static uint64_t g_pt0, g_plast_sum;
uint64_t rt_now_us(void);
static long g_psum_frames, g_psum_bad, g_psum_max, g_psum_refl;

static void p_mark(int x0, int x1, int y) {
    if (y < 0 || y >= g_ph) return; if (x0 < 0) x0 = 0; if (x1 > g_pw) x1 = g_pw;
    uint8_t *m = g_pm + (size_t)y * g_pw; int n = 0;
    for (int x = x0; x < x1; x++) if (!m[x]) { m[x] = 1; n++; }
    if (n) { g_prow[y] += n; if (y < g_pmin) g_pmin = y; if (y > g_pmax) g_pmax = y; }
    g_pmarked_frame += x1 > x0 ? x1 - x0 : 0;
}
static void p_unmark(int x0, int x1, int y) {
    if (y < 0 || y >= g_ph || !g_prow[y]) return; if (x0 < 0) x0 = 0; if (x1 > g_pw) x1 = g_pw;
    uint8_t *m = g_pm + (size_t)y * g_pw; int n = 0;
    for (int x = x0; x < x1; x++) if (m[x]) { m[x] = 0; n++; }
    g_prow[y] -= n;
}
static void p_unmark_rect(int x0, int y0, int x1, int y1) {
    if (y0 < g_pmin) y0 = g_pmin; if (y1 > g_pmax + 1) y1 = g_pmax + 1;
    for (int y = y0; y < y1; y++) p_unmark(x0, x1, y);
}
static int p_active(rtarget_t *t) { return g_asphalt_probe && g_pm && (ftgt_t *)t == g_pt && g_pmax >= 0; }
static void p_copy(rtarget_t *t, int dx, int dy, int dw, int dh, int sx, int sy, int sw, int sh) {
    if (!g_asphalt_probe) return;
    ftgt_t *tg = (ftgt_t *)t;
    int refl = dh == 1 && sh == 1 && dw == sw && sy < dy;   /* a row from above put lower down: reflection */
    if (refl) {
        if (tg != g_pt || !g_pm) {
            if (g_pt && g_pm && g_pmax >= 0) return;          /* another target in the same frame: keep the first */
            if (!g_pm || g_pw != tg->w || g_ph != tg->h) {
                free(g_pm); free(g_prow); g_pw = tg->w; g_ph = tg->h;
                g_pm = calloc((size_t)g_pw * g_ph, 1); g_prow = calloc((size_t)g_ph, sizeof(int));
                g_pmin = 1 << 30; g_pmax = -1;
                if (!g_pm || !g_prow) { free(g_pm); free(g_prow); g_pm = NULL; g_prow = NULL; g_asphalt_probe = 0; return; }
            }
            g_pt = tg;
        }
        p_mark(dx, dx + dw, dy);
    } else if (tg == g_pt && g_pm && g_pmax >= 0) p_unmark_rect(dx, dy, dx + dw, dy + dh);   /* overwritten */
}
static void p_tri(const float *a, const float *b, const float *c) {
    float y0 = fminf(a[1], fminf(b[1], c[1])), y1 = fmaxf(a[1], fmaxf(b[1], c[1]));
    int r0 = (int)ceilf(y0 - 0.5f), r1 = (int)ceilf(y1 - 0.5f);   /* rows whose centre is inside [y0, y1) */
    if (r0 < g_pmin) r0 = g_pmin; if (r1 > g_pmax + 1) r1 = g_pmax + 1;
    const float *e[3][2] = { { a, b }, { b, c }, { c, a } };
    for (int y = r0; y < r1; y++) {
        if (!g_prow[y]) continue;
        float yc = y + 0.5f, xl = 1e30f, xr = -1e30f;
        for (int k = 0; k < 3; k++) {
            const float *p = e[k][0], *q = e[k][1];
            if ((p[1] <= yc && q[1] > yc) || (q[1] <= yc && p[1] > yc)) {
                float x = p[0] + (yc - p[1]) * (q[0] - p[0]) / (q[1] - p[1]);
                if (x < xl) xl = x; if (x > xr) xr = x;
            }
        }
        if (xr < xl) continue;
        p_unmark((int)ceilf(xl - 0.5f), (int)ceilf(xr - 0.5f), y);
    }
}
static void p_draw(rtarget_t *t, const rstate_t *s, int prim, const rvert_t *v, int nv, const uint16_t *idx, int ni) {
    if (!p_active(t) || nv < 3) return;
    float (*P)[2] = malloc(sizeof(float[2]) * (size_t)nv); if (!P) return;
    float vx = s->vw > 0 ? (float)s->vx : 0, vy = s->vh > 0 ? (float)s->vy : 0, vw = s->vw > 0 ? (float)s->vw : (float)g_pw, vh = s->vh > 0 ? (float)s->vh : (float)g_ph;
    for (int i = 0; i < nv; i++) {
        float w = v[i].w != 0 ? v[i].w : 1;   /* the same mapping as the DRAW lines of the dump */
        P[i][0] = vx + (v[i].x / w + 1) * 0.5f * vw; P[i][1] = vy + (1 - v[i].y / w) * 0.5f * vh;
    }
    int n = idx ? ni : nv;
#define IX(k) (idx ? idx[k] : (k))
    if (prim == RPRIM_TRIS) { for (int k = 0; k + 2 < n; k += 3) if (IX(k) < nv && IX(k + 1) < nv && IX(k + 2) < nv) p_tri(P[IX(k)], P[IX(k + 1)], P[IX(k + 2)]); }
    else if (prim == RPRIM_TRISTRIP) { for (int k = 0; k + 2 < n; k++) if (IX(k) < nv && IX(k + 1) < nv && IX(k + 2) < nv) p_tri(P[IX(k)], P[IX(k + 1)], P[IX(k + 2)]); }
    else if (prim == RPRIM_TRIFAN) { for (int k = 1; k + 1 < n; k++) if (IX(0) < nv && IX(k) < nv && IX(k + 1) < nv) p_tri(P[IX(0)], P[IX(k)], P[IX(k + 1)]); }
#undef IX
    free(P);
}
static void p_clear(rtarget_t *t, const int *r, int n) {
    if (!p_active(t)) return;
    if (!n || !r) { p_unmark_rect(0, 0, g_pw, g_ph); return; }
    for (int i = 0; i < n; i++) p_unmark_rect(r[i * 4], r[i * 4 + 1], r[i * 4 + 2], r[i * 4 + 3]);
}
static void p_blit(rtarget_t *t, int dx, int dy, int dw, int dh, int keyed) { if (p_active(t) && !keyed) p_unmark_rect(dx, dy, dx + dw, dy + dh); }

static void p_copy_log(void) {   /* a copy of gp3rt.log in the session folder (settings, video card, scales) */
    if (!g_probe_logpath[0] || !g_psess[0]) return;
    FILE *i = fopen(g_probe_logpath, "rb"); if (!i) return;
    char p[800]; snprintf(p, sizeof p, "%s/gp3rt_log.txt", g_psess);
    FILE *o = fopen(p, "wb"); if (!o) { fclose(i); return; }
    char buf[16384]; size_t n; while ((n = fread(buf, 1, sizeof buf, i)) > 0) fwrite(buf, 1, n, o);
    fclose(i); fclose(o);
}
static int g_pseen_refl;
static void p_session(int w, int h) {
    if (g_plog) return;
    plat_mkdir(g_probe_dir);
    for (int k = 1; k < 1000; k++) {   /* one folder per game session: sessao_N_<w>x<h> */
        snprintf(g_psess, sizeof g_psess, "%s/sessao_%03d", g_probe_dir, k);
        char t[800]; snprintf(t, sizeof t, "%s/coleta.txt", g_psess);
        FILE *x = fopen(t, "r"); if (!x) break; fclose(x);
    }
    plat_mkdir(g_psess);
    char p[800]; snprintf(p, sizeof p, "%s/coleta.txt", g_psess);
    g_plog = fopen(p, "w"); if (!g_plog) { g_asphalt_probe = 0; return; }
    fprintf(g_plog, "GP3RT - coleta do asfalto (asphalt probe)\nplaca de video: %s\n", g_gl_info[0] ? g_gl_info : "(sem OpenGL)");
    fprintf(g_plog, "falha = pixel de reflexo copiado que nenhum desenho cobriu (contados so trechos de 4+ pixels seguidos)\n\n");
    fflush(g_plog); g_pt0 = g_plast_sum = rt_now_us();
    rt_log(0, "asphalt probe: writing to %s", g_psess);
}
/* writes the uncovered pixels (runs of 2+), returns the count in runs of 4+ */
static long p_count(FILE *out, long *raw, int *bx0, int *by0, int *bx1, int *by1) {
    long big = 0; *raw = 0; *bx0 = *by0 = 1 << 30; *bx1 = *by1 = -1;
    for (int y = g_pmin; y <= g_pmax; y++) {
        if (!g_prow[y]) continue;
        *raw += g_prow[y];
        uint8_t *m = g_pm + (size_t)y * g_pw; int wrote = 0;
        for (int x = 0; x < g_pw;) {
            if (!m[x]) { x++; continue; }
            int x0 = x; while (x < g_pw && m[x]) x++;
            int len = x - x0;
            if (len >= 4) { big += len; if (x0 < *bx0) *bx0 = x0; if (x - 1 > *bx1) *bx1 = x - 1; if (y < *by0) *by0 = y; if (y > *by1) *by1 = y; }
            if (out && len >= 2) { if (!wrote) { fprintf(out, "%d:", y); wrote = 1; } fprintf(out, " %d-%d", x0, x - 1); }
        }
        if (wrote) fputc('\n', out);
    }
    return big;
}
static void p_end_frame(const char *dump_dir, int pw, int ph) {
    if (!g_asphalt_probe) return;
    p_session(pw, ph);
    if (!g_plog) return;
    { static int lw, lh;   /* the window size and the game's settings, each time the size changes */
      if (pw != lw || ph != lh) { lw = pw; lh = ph; char gi[600] = ""; gp3_probe_game_info(gi, sizeof gi);
        fprintf(g_plog, "[%5.0fs] tela %dx%d | %s\n", (double)(rt_now_us() - g_pt0) / 1e6, pw, ph, gi); } }
    g_pframes++;
    long raw = 0, big = 0; int bx0, by0, bx1, by1;
    if (g_pmax >= 0) {
        FILE *mf = NULL;
        if (dump_dir) { char p[800]; snprintf(p, sizeof p, "%s/falha_pixels.txt", dump_dir); mf = fopen(p, "w"); if (mf) fprintf(mf, "pixels de reflexo sem asfalto por cima neste quadro (linha: x0-x1 ...)\n"); }
        big = p_count(mf, &raw, &bx0, &by0, &bx1, &by1);
        if (mf) { fprintf(mf, "total %ld (trechos de 4+: %ld)\n", raw, big); fclose(mf); }
    }
    if (g_pmarked_frame > 0 && !g_pseen_refl) { g_pseen_refl = 1; fprintf(g_plog, "[%5.0fs] primeiro reflexo na pista; imagem do jogo %dx%d\n", (double)(rt_now_us() - g_pt0) / 1e6, g_pw, g_ph); char gi[600] = ""; gp3_probe_game_info(gi, sizeof gi); fprintf(g_plog, "        %s\n", gi); p_copy_log(); }
    long thr = (long)g_pw * g_ph / 20000; if (thr < 100) thr = 100;
    int bad = big > thr;
    if (g_plog) {
        uint64_t now = rt_now_us(); double t = (double)(now - g_pt0) / 1e6;
        g_psum_frames++; if (g_pmarked_frame > 0) g_psum_refl++;
        if (bad) {
            g_pbad_frames++; g_psum_bad++; if (big > g_psum_max) g_psum_max = big; if (big > g_pmax_px) g_pmax_px = big;
            g_pgood_run = 0;
            if (!g_pin_ep) { g_pin_ep = 1; g_pep_n++; g_pep_start = g_pframes; g_pep_max = 0; g_pep_frames = 0;
                fprintf(g_plog, "[%5.0fs quadro %ld] FALHA #%d comecou: %ld px, area x %d-%d, y %d-%d (reflexo copiado no quadro: %ld px)\n", t, g_pframes, g_pep_n, big, bx0, bx1, by0, by1, g_pmarked_frame); }
            g_pep_frames++; if (big > g_pep_max) g_pep_max = big;
            long dthr = (long)g_pw * g_ph / 4000;
            if (big > dthr && g_pdumps < 3 && g_pframes >= g_pnext_dump && !g_recording && !g_armed) {
                g_pdumps++; g_pnext_dump = g_pframes + 600;
                char p[800];
                snprintf(p, sizeof p, "%s/falha%d_pixels.txt", g_psess, g_pdumps);
                FILE *mf = fopen(p, "w");
                if (mf) { fprintf(mf, "quadro %ld, %.0fs: pixels de reflexo sem asfalto por cima (linha: x0-x1 ...)\n", g_pframes, t); long r2; int a, b, c, d2; p_count(mf, &r2, &a, &b, &c, &d2); fclose(mf); }
                snprintf(p, sizeof p, "%s/falha%d_memoria.bin", g_psess, g_pdumps);
                int ok = gp3_probe_snapshot(p) == 0;
                /* the next frame: draw list (with the polygons' corners) and a screenshot */
                snprintf(g_auto_base, sizeof g_auto_base, "%s", g_psess); g_armed = 1; plat_request_shot();
                p_copy_log(); fprintf(g_plog, "    -> salvo: falha%d_pixels.txt, falha%d_memoria.bin%s, lista de desenho do proximo quadro e foto da tela\n", g_pdumps, g_pdumps, ok ? "" : " (falhou)");
            }
        } else if (g_pin_ep && ++g_pgood_run >= 30) {
            g_pin_ep = 0;
            fprintf(g_plog, "[%5.0fs quadro %ld] FALHA #%d parou: durou %ld quadros (%ld com falha), maior %ld px\n", t, g_pframes, g_pep_n, g_pframes - 30 - g_pep_start + 1, g_pep_frames, g_pep_max);
        }
        if (now - g_plast_sum >= 10000000u) {
            fprintf(g_plog, "[%5.0fs] ultimos 10s: %ld quadros, %ld com reflexo, %ld com falha, maior %ld px | total: %ld quadros, %ld com falha, maior %ld px\n",
                    t, g_psum_frames, g_psum_refl, g_psum_bad, g_psum_max, g_pframes, g_pbad_frames, g_pmax_px);
            g_psum_frames = g_psum_bad = g_psum_max = g_psum_refl = 0; { static int k; if (++k % 6 == 0) p_copy_log(); } g_plast_sum = now;
        }
        fflush(g_plog);
    }
    /* reset for the next frame */
    if (g_pmax >= 0) { memset(g_pm + (size_t)g_pmin * g_pw, 0, (size_t)(g_pmax - g_pmin + 1) * g_pw); memset(g_prow + g_pmin, 0, sizeof(int) * (size_t)(g_pmax - g_pmin + 1)); }
    g_pmin = 1 << 30; g_pmax = -1; g_pmarked_frame = 0;
}
static int g_frame_no;
static void dump_tex(ftex_t *t) {
    if (!t || !t->px || t->dumped == g_frame_no) return;
    char p[700]; snprintf(p, sizeof p, "%s/tex%04d_%dx%d.png", g_dir, t->id, t->w, t->h);
    write_png_rgba(p, t->px, t->w, t->h); t->dumped = g_frame_no;
    /* how much of level 0 is empty (all zero) - a half-filled texture page shows here */
    long z = 0; for (long i = 0; i < (long)t->w * t->h; i++) z += t->px[i] == 0 || t->px[i] == 0xff000000u;
    fprintf(g_ft, "TEX #%d %dx%d levels=%d uploaded-levels=%x black=%.0f%%\n", t->id, t->w, t->h, t->levels, t->lvl_seen, 100.0 * z / ((double)t->w * t->h));
}
static void f_draw(rtarget_t *t, const rstate_t *s, int prim, const rvert_t *v, int nv, const uint16_t *idx, int ni) {
    if (g_recording) {
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f, z0 = 1e9f, z1 = -1e9f, w0 = 1e9f, w1 = -1e9f;
        ftgt_t *tg0 = (ftgt_t *)t; int wone = 0;
        for (int i = 0; i < nv; i++) {
            float w = v[i].w != 0 ? v[i].w : 1, x = (v[i].x / w + 1) * 0.5f * tg0->w, y = (1 - v[i].y / w) * 0.5f * tg0->h, z = v[i].z / w;
            if (v[i].w == 1.0f) wone++;
            if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y;
            if (z < z0) z0 = z; if (z > z1) z1 = z; if (w < w0) w0 = w; if (w > w1) w1 = w;
        }
        ftgt_t *tg = (ftgt_t *)t;
        float bw = (x1 < tg->w ? x1 : tg->w) - (x0 > 0 ? x0 : 0), bh = (y1 < tg->h ? y1 : tg->h) - (y0 > 0 ? y0 : 0);
        float cover = bw > 0 && bh > 0 ? bw * bh / ((float)tg->w * tg->h) : 0;
        ftex_t *t0 = (ftex_t *)s->st[0].tex, *t1 = s->nstages > 1 ? (ftex_t *)s->st[1].tex : NULL;
        fprintf(g_ft, "DRAW #%d target#%d prim=%d nv=%d ni=%d screen=[%.0f,%.0f]-[%.0f,%.0f] cover=%.1f%% z=%.4f..%.4f w=%.3f..%.3f w1=%d "
                "vp=%d,%d %dx%d tex0=%d(%dx%d a%d k%d op%d/%d,%d aop%d) tex1=%d blend=%d %d/%d atest=%d f%d ref%u zen=%d zw=%d zf=%d cull=%d fog=%d/%d c%08x spec=%d ckey=%d diff0=%08x spec0=%08x\n",
                g_ndraw++, tg->id, prim, nv, ni, x0, y0, x1, y1, cover * 100, z0, z1, w0, w1, wone, s->vx, s->vy, s->vw, s->vh,
                t0 ? t0->id : 0, t0 ? t0->w : 0, t0 ? t0->h : 0, s->st[0].has_alpha, s->st[0].has_ckey, s->st[0].colorop, s->st[0].carg1, s->st[0].carg2, s->st[0].alphaop,
                t1 ? t1->id : 0, s->blend, s->srcblend, s->dstblend, s->atest, s->afunc, s->aref, s->zenable, s->zwrite, s->zfunc, s->cull,
                s->fog, s->fogtable, s->fogcolor, s->specular, s->ckey, nv ? v[0].diffuse : 0, nv ? v[0].specular : 0);
        if (nv <= 12) {   /* the corners on screen, to compare with copies of rows (reflections) */
            fprintf(g_ft, "   v");
            for (int i = 0; i < nv; i++) { float w = v[i].w != 0 ? v[i].w : 1; fprintf(g_ft, " (%.1f,%.1f)", (v[i].x / w + 1) * 0.5f * tg0->w, (1 - v[i].y / w) * 0.5f * tg0->h); }
            fprintf(g_ft, " a=%02x\n", v[0].diffuse >> 24);
        }
        for (int k = 0; k < s->nstages && k < 2; k++) {
            const rstage_t *q = &s->st[k];
            float u0 = 1e9f, u1 = -1e9f, w0_ = 1e9f, w1_ = -1e9f; int tc = q->texcoord & 1;
            for (int i = 0; i < nv; i++) { float u = v[i].uv[tc][0], vv = v[i].uv[tc][1]; if (u < u0) u0 = u; if (u > u1) u1 = u; if (vv < w0_) w0_ = vv; if (vv > w1_) w1_ = vv; }
            fprintf(g_ft, "   st%d op%d(%x,%x) aop%d(%x,%x) tci=%d addr=%d/%d filt=%d/%d/%d bias=%.2f uv=[%.3f..%.3f]x[%.3f..%.3f]\n", k, q->colorop, q->carg1, q->carg2,
                    q->alphaop, q->aarg1, q->aarg2, q->texcoord, q->addru, q->addrv, q->magf, q->minf, q->mipf, q->lodbias, u0, u1, w0_, w1_);
        }
        dump_tex(t0); dump_tex(t1);
    }
    p_draw(t, s, prim, v, nv, idx, ni);
    if (s->st[0].tex || s->st[1].tex) {
        rstate_t c = *s;
        for (int i = 0; i < 2; i++) if (c.st[i].tex) c.st[i].tex = ((ftex_t *)c.st[i].tex)->real;
        g_in->draw(T(t), &c, prim, v, nv, idx, ni);
    } else g_in->draw(T(t), s, prim, v, nv, idx, ni);
}
static void f_blit(rtarget_t *t, int dx, int dy, int dw, int dh, const uint32_t *p, int sw, int sh, int pitch, int keyed) {
    if (g_recording) fprintf(g_ft, "BLIT target#%d to %d,%d %dx%d from %dx%d keyed=%d\n", ((ftgt_t *)t)->id, dx, dy, dw, dh, sw, sh, keyed);
    p_blit(t, dx, dy, dw, dh, keyed);
    g_in->blit(T(t), dx, dy, dw, dh, p, sw, sh, pitch, keyed);
}
static void f_copy(rtarget_t *t, int dx, int dy, int dw, int dh, int sx, int sy, int sw, int sh) {
    if (g_recording) fprintf(g_ft, "COPY target#%d %d,%d %dx%d <- %d,%d %dx%d\n", ((ftgt_t *)t)->id, dx, dy, dw, dh, sx, sy, sw, sh);
    p_copy(t, dx, dy, dw, dh, sx, sy, sw, sh);
    g_in->copy(T(t), dx, dy, dw, dh, sx, sy, sw, sh);
}
static void f_copy_from(rtarget_t *t, int dx, int dy, int dw, int dh, rtarget_t *src, int sx, int sy, int sw, int sh) {
    if (g_recording) fprintf(g_ft, "COPYFROM target#%d %d,%d %dx%d <- target#%d %d,%d %dx%d\n", ((ftgt_t *)t)->id, dx, dy, dw, dh, ((ftgt_t *)src)->id, sx, sy, sw, sh);
    if (p_active(t)) p_unmark_rect(dx, dy, dx + dw, dy + dh);
    g_in->copy_from(T(t), dx, dy, dw, dh, T(src), sx, sy, sw, sh);
}
static void frame_boundary(const char *what, int w, int h) {
    p_end_frame(g_recording ? g_dir : NULL, w, h);
    if (g_recording) {
        fprintf(g_ft, "%s %dx%d\n", what, w, h);
        fclose(g_ft); g_ft = NULL; g_recording = 0;
        rt_log(0, "frame dump written to %s", g_dir);
    }
    if (g_armed) {
        g_armed = 0;
        const char *base = g_auto_base[0] ? g_auto_base : g_base;
        snprintf(g_dir, sizeof g_dir, "%s/frame_%05d", base, ++g_count);
        while (1) { FILE *x = NULL; char t[700]; snprintf(t, sizeof t, "%s/frame.txt", g_dir); x = fopen(t, "r"); if (!x) break; fclose(x); snprintf(g_dir, sizeof g_dir, "%s/frame_%05d", base, ++g_count); }
        g_auto_base[0] = 0;
        plat_mkdir(g_base); plat_mkdir(g_dir);
        char p[700]; snprintf(p, sizeof p, "%s/frame.txt", g_dir);
        g_ft = fopen(p, "w");
        if (g_ft) { g_recording = 1; g_ndraw = 0; g_frame_no++; fprintf(g_ft, "GP3RT frame dump (spray %d%%)\n", g_spray_opacity); }
    }
}
static void f_present(rtarget_t *t, int w, int h) { frame_boundary("PRESENT", w, h); g_in->present(T(t), w, h); }
static void f_present_argb(const uint32_t *p, int w, int h, int pitch) { frame_boundary("PRESENT_ARGB", w, h); g_in->present_argb(p, w, h, pitch); }

static rbackend_t g_fd = { "framedump", f_tex_create, f_tex_upload, f_tex_destroy, f_target_create, f_target_destroy,
                           f_target_upload, f_target_download, f_clear, f_draw, f_blit, f_copy, f_present, f_present_argb, f_copy_from };
static int f_target_read_async(rtarget_t *t, uint32_t *p, int pitch) {
    if (g_recording) fprintf(g_ft, "READASYNC target#%d\n", ((ftgt_t *)t)->id);
    return g_in->target_read_async ? g_in->target_read_async(T(t), p, pitch) : 0;
}
rbackend_t *rdr_framedump_wrap(rbackend_t *inner, const char *dir) {
    g_in = inner;
    g_fd.target_read_async = inner->target_read_async ? f_target_read_async : NULL; snprintf(g_base, sizeof g_base, "%s", dir);
    if (g_asphalt_probe) rt_log(0, "asphalt probe on: results go to %s", g_probe_dir);
    rt_log(1, "frame dump ready: Ctrl+F11 (or Ctrl+Print Screen) saves the next frame's draw list to %s", dir);
    return &g_fd;
}
