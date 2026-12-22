/* GP3 1.13 and GP3 2000: pit crew drawn by the video card.
 *
 * GP3 draws flat figures (trees, marshals, pit crew...) as "sprites": a JAM bitmap stretched on
 * screen. In the 3D card mode most go through the card, but bitmaps with flag 0x40 (0x81d25c:
 * the pit crew, the lollipop man and his "BRAKES ON" board) always go through GP3's own software
 * rasterizer: 0x45394f locks the back buffer and computes every pixel on the processor, with an
 * affine mapping (screen anchor 0x818a68/6c <-> texel 0x818a78/7c, steps per pixel 0x8064cc/d0
 * and per row 0x8064d4/d8, texel units of 1/16384). The lollipop man stands right in front of the
 * camera and covers half of the screen, so at 1920x1200 that costs a lot every frame.
 *
 * Here 0x45394f draws the same thing as one textured quad through the card instead: the four
 * screen corners come from the inverse of that mapping, the texture is the bitmap (8-bit texels,
 * rows of 256 bytes at 0x93594c) through the same colour chain as the software span routine
 * (remap 0x81d3f8 + bank 0x81d2b4 (team colours), light table 0x7c587c at shade 0x66534f, 16-bit colours 0x548ba8). Texel 0 is
 * transparent, texel 1 (GP3's shadow texel, darkens what is below) is a translucent black.
 * Mirrors and anything unusual keep the game's own code. */
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "ddraw_int.h"
#include "gamepatch.h"

int d3d_sprite_quad(void *rt, ddsurf_t *tex, const float q[4][4]);

#define CREW_MAX 256
typedef struct { uint32_t id, hash; ddraw_t *dd; ddsurf_t *s; int tw, th; } crew_tex_t;
static crew_tex_t g_ct[CREW_MAX];
static int g_ct_n, g_ct_next;
static uint32_t g_crew_made, g_crew_quads, g_crew_soft;

/* addresses: GP3 1.13, GP3 2000 (the same routine; GP3 2000 runs it for the pit crew when its
   "Use high detail pitcrew" option is off, the 1.13-style crew) */
typedef struct {
    uint32_t shade, remap, bank, light, c16, flags, mirror, mirror2, bb, ax, ay, scrw, scrh, px, w, h,
             du, dv, ru, rv, tu, tv, par1, par2, sgn, id, site, back, lock;
} crew_addr_t;
static const crew_addr_t g_ca113 = { 0x66534f, 0x81d3f8, 0x81d2b4, 0x7c587c, 0x548ba8, 0x81d25c, 0xca7f8c, 0, 0xca7f6c, 0x818a68, 0x818a6c,
    0x568098, 0x56809c, 0x93594c, 0x806638, 0x80663c, 0x8064cc, 0x8064d0, 0x8064d4, 0x8064d8, 0x818a78, 0x818a7c, 0x81b24c, 0x81b250,
    0x7c608c, 0x9302b8, 0x45394f, 0x453954, 0x514840 };
static const crew_addr_t g_ca2k = { 0x9e1157, 0xb99200, 0xb990bc, 0xb4167c, 0x5ebc70, 0xb99064, 0xcf692c, 0xcf6940, 0xcf690c, 0xb94868, 0xb9486c,
    0x8db764, 0x8db768, 0xcb34ac, 0xb8243c, 0xb82440, 0xb822d0, 0xb822d4, 0xb822d8, 0xb822dc, 0xb94878, 0xb9487c, 0xb97050, 0xb97054,
    0xb41e8c, 0xcac998, 0x474973, 0x474978, 0x447700 };
static const crew_addr_t *CA = &g_ca113;
#define U8(a) (*(const uint8_t *)(uintptr_t)(a))
#define U16(a) (*(const uint16_t *)(uintptr_t)(a))
#define S16(a) (*(const int16_t *)(uintptr_t)(a))
#define U32(a) (*(const uint32_t *)(uintptr_t)(a))
#define S32(a) (*(const int32_t *)(uintptr_t)(a))

static uint32_t fnv(const uint8_t *p, int n, uint32_t h) { for (int i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u; return h; }

static crew_tex_t *crew_tex(uint32_t id, ddraw_t *dd, const uint8_t *px, int w, int h) {
    uint8_t shade = U8(CA->shade);
    const uint8_t *remap = (const uint8_t *)(uintptr_t)(CA->remap + (U32(CA->bank) & 0xff00u)), *light = (const uint8_t *)(uintptr_t)(CA->light + shade * 256);
    uint32_t hash = fnv(remap, 256, 2166136261u ^ id);
    hash = fnv(light, 256, hash);
    hash = fnv((const uint8_t *)&px, sizeof px, hash);
    hash ^= (uint32_t)w << 20 ^ (uint32_t)h << 8;
    for (int i = 0; i < g_ct_n; i++)
        if (g_ct[i].id == id && g_ct[i].hash == hash && g_ct[i].dd == dd) return &g_ct[i];
    int tw = 1, th = 1; while (tw < w) tw <<= 1; while (th < h) th <<= 1;
    DDSURFACEDESC2 d; memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.flags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.width = tw; d.height = th;
    d.caps.caps = DDSCAPS_TEXTURE;
    d.pf.size = sizeof d.pf; d.pf.flags = DDPF_RGB | DDPF_ALPHAPIXELS; d.pf.bpp = 32;
    d.pf.rmask = 0xff0000; d.pf.gmask = 0xff00; d.pf.bmask = 0xff; d.pf.amask = 0xff000000u;
    DDLOCK();
    ddsurf_t *s = dds_create(dd, &d);
    DDUNLOCK();
    if (!s || !s->bits) return NULL;
    const uint32_t *c16 = (const uint32_t *)(uintptr_t)CA->c16;
    for (int y = 0; y < th; y++) {
        uint32_t *row = (uint32_t *)(s->bits + (size_t)y * s->pitch);
        for (int x = 0; x < tw; x++) {
            uint32_t c = 0;
            int sx = x < w ? x : w - 1, sy = y < h ? y : h - 1;   /* edge texels repeated (bilinear) */
            uint8_t t = px[sy * 256 + sx];
            if (t == 1) c = 0x70000000u;
            else if (t > 1) {
                uint32_t v = c16[light[remap[t]]] & 0xffff;
                uint32_t r = v >> 11, g = v >> 5 & 63, b = v & 31;
                c = 0xff000000u | (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
            }
            if (x >= w || y >= h) c &= 0x00ffffffu;
            row[x] = c;
        }
    }
    s->version++;
    g_crew_made++;
    if (g_crew_made <= 24) LOG("pit crew on the video card: texture for bitmap %x (%dx%d)", id, w, h);
    if (getenv("GP3_CREW_DUMP")) {
        extern int write_png(const char *path, const uint32_t *xrgb, int w, int h, int pitch_px);
        char pth[300]; snprintf(pth, sizeof pth, "%s/crew_%x_%08x.png", getenv("GP3_CREW_DUMP"), id, hash);
        write_png(pth, (const uint32_t *)s->bits, tw, th, (int)(s->pitch / 4));
    }
    crew_tex_t *e;
    if (g_ct_n < CREW_MAX) e = &g_ct[g_ct_n++];
    else { e = &g_ct[g_ct_next]; g_ct_next = (g_ct_next + 1) % CREW_MAX; if (e->s && e->s->vtbl) ((uint32_t (__attribute__((stdcall)) *)(void *))e->s->vtbl[2])(e->s); }
    e->id = id; e->hash = hash; e->dd = dd; e->s = s; e->tw = tw; e->th = th;
    return e;
}

/* called at 0x45394f with the sprite's mapping set up; 1 = drawn here, 0 = game's own code */
static void crew_why(int r) { static uint32_t seen; if (!(seen & 1u << r)) { seen |= 1u << r; LOG("pit crew: software (reason %d)", r); } }
__attribute__((used, cdecl)) static uint32_t crew_draw(void) __asm__("gp3_crew_draw");
volatile uint8_t g_crew_off;   /* testing: 1 = the game's own drawing (poked by the headless runner) */
__attribute__((used, cdecl)) static uint32_t crew_draw(void) {
    if (g_crew_off) return 0;
    if (U8(CA->mirror) || (CA->mirror2 && U8(CA->mirror2))) { crew_why(1); return 0; }   /* mirror */
    uint16_t f = U16(CA->flags);
    if ((f & 0x44) != 0x40) { crew_why(3); return 0; }
    ddsurf_t *bb = *(ddsurf_t **)(uintptr_t)CA->bb;                    /* surface 0x514840 would lock */
    if (!bb || !bb->dd) { crew_why(4); return 0; }
    int32_t ax = S32(CA->ax), ay = S32(CA->ay);
    if ((uint32_t)ax >= U32(CA->scrw) || (uint32_t)ay >= U32(CA->scrh)) { crew_why(5); return 0; }
    const uint8_t *px = *(const uint8_t **)(uintptr_t)CA->px;
    int W = S32(CA->w), H = S32(CA->h);
    int w = W >> 14, h = H >> 14;
    if (!px || w <= 0 || h <= 0 || w > 256 || h > 256 || (W & 0x3fff) || (H & 0x3fff)) { crew_why(6); return 0; }
    double du = S32(CA->du), dv = S32(CA->dv);
    double ru = S32(CA->ru), rv = S32(CA->rv);
    double det = du * rv - ru * dv;
    if (det > -1e-3 && det < 1e-3) { crew_why(7); return 0; }
    double tu = S32(CA->tu), tv = S32(CA->tv);
    if (!(U32(CA->par1) & 1)) tu += 0x2000;
    if (S16(CA->sgn) < 0) tu -= 0x4000;
    if (!(U32(CA->par2) & 1)) tv += 0x2000;
    crew_tex_t *e = crew_tex(U32(CA->id), bb->dd, px, w, h);
    if (!e) { crew_why(8); return 0; }
    /* software: texel(x, y) = t + (x - ax) * (du, dv) + (y - ay) * (ru, rv), sampled at pixel x,y
       (a D3D pixel centre). Texel coordinates are floored, so texel i covers [i, i+1). */
    static const double cu[4] = { 0, 1, 1, 0 }, cv[4] = { 0, 0, 1, 1 };
    float q[4][4];
    for (int i = 0; i < 4; i++) {
        double U = cu[i] * W - tu, V = cv[i] * H - tv;
        double dx = (rv * U - ru * V) / det, dy = (-dv * U + du * V) / det;
        q[i][0] = (float)(ax + dx); q[i][1] = (float)(ay + dy);
        q[i][2] = (float)(cu[i] * w / e->tw); q[i][3] = (float)(cv[i] * h / e->th);
    }
    if (!d3d_sprite_quad(bb, e->s, q)) { g_crew_soft++; { crew_why(9); return 0; } }
    g_crew_quads++;
    return 1;
}

__attribute__((used)) uint32_t g_crew_res __asm__("gp3_crew_res");
__attribute__((used)) uint32_t g_crew_back __asm__("gp3_crew_back") = 0x453954;
__attribute__((used)) uint32_t g_crew_lock __asm__("gp3_crew_lock") = 0x514840;
__attribute__((naked)) static void crew_stub(void) {     /* replaces "call 0x514840" at 0x45394f */
    __asm__ volatile(
        "pusha\n mov %esp, %ebx\n and $-16, %esp\n call gp3_crew_draw\n mov %ebx, %esp\n mov %eax, gp3_crew_res\n popa\n"
        "cmpl $0, gp3_crew_res\n je 1f\n"
        "clc\n ret\n"                                  /* = 0x453f63: the sprite is drawn */
        "1: call *gp3_crew_lock\n jmp *gp3_crew_back\n");
}

uint32_t gp3_crew_count(uint32_t *soft) { if (soft) *soft = g_crew_soft; return g_crew_quads; }

void gp3_crew_gpu(void) {
    const gp3_addrs_t *A = gp3_addrs();
    if (!A) return;
    static const uint8_t want113[] = { 0xe8, 0xec, 0x0e, 0x0c, 0x00, 0xe8, 0xe7, 0x0f, 0x0c, 0x00 };   /* call 514840; call 514940 */
    static const uint8_t want2k[] = { 0xe8, 0x88, 0x2d, 0xfd, 0xff, 0xe8, 0x83, 0x2e, 0xfd, 0xff };    /* call 447700; call 447800 */
    const uint8_t *want;
    if (A->fov_site == 0x4082fb) { CA = &g_ca113; want = want113; }
    else if (A->fov_site == 0x490944) { CA = &g_ca2k; want = want2k; }
    else return;
    g_crew_back = CA->back; g_crew_lock = CA->lock;
    uint8_t *a = (uint8_t *)(uintptr_t)CA->site;
    if (memcmp(a, want, 10)) { LOG("pit crew on the video card: code differs, not applied"); return; }
    uint8_t j[5] = { 0xe9 };
    int32_t rel = (int32_t)((uintptr_t)crew_stub - (uintptr_t)(a + 5)); memcpy(j + 1, &rel, 4);
    if (plat_patch_code(a, j, 5) == 0) LOG("pit crew on the video card: on%s", CA == &g_ca2k ? " (GP3 2000: the crew drawn when \"Use high detail pitcrew\" is off)" : "");
}
