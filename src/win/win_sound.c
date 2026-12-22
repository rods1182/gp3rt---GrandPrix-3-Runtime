/* Windows output for gp3sfx (extra engine sounds and start ambience).
 *
 * GP3 calls DirectSoundCreate (DSOUND.dll ordinal 1) through its import table; we take the
 * IDirectSound it gets, make one streaming buffer of our own on it (44.1 kHz stereo 16-bit) and a
 * thread keeps ~50 ms of our mix ahead of the play cursor. The game's own buffers are not touched.
 * Raw COM vtable calls: no DirectX headers needed. */
#include <stdint.h>
#include <string.h>
#include "win32.h"
#include "../gamepatch.h"
#include "../rt.h"

DLLIMP HANDLE WINAPI CreateThread(void *, size_t, DWORD (WINAPI *)(void *), void *, DWORD, DWORD *);
extern void gp3sfx_mix_n(float *acc, uint32_t frames, int rate, int nch);
int g_snd_surround;          /* [sound] surround_51: our layer in 6 channels */
static int g_ch = 2;         /* channels of our buffer */
extern int gp3sfx_on(void);

typedef long HR;
typedef HR (WINAPI *ds_create_t)(const void *guid, void **ds, void *outer);
static ds_create_t o_create;
static void *g_ds;           /* the game's IDirectSound */
static void *g_buf;          /* our IDirectSoundBuffer */
static volatile int g_stop, g_running;
static HANDLE g_thr;

#define VT(o) (*(void ***)(o))
typedef struct { DWORD size, flags, bytes, reserved; void *wfx; uint8_t guid3d[16]; } dsbdesc_t;
#pragma pack(push, 1)
typedef struct { WORD tag, ch; DWORD rate, avg; WORD align, bits, cb; } wfx_t;
typedef struct { wfx_t f; WORD valid; DWORD mask; uint8_t sub[16]; } wfxe_t;   /* WAVEFORMATEXTENSIBLE */
#pragma pack(pop)

#define RATE 44100
#define BUFFRAMES 8192       /* ~186 ms ring */
#define LEAD 2400            /* frames kept ahead of the play cursor (~54 ms) */

static int make_buffer(void) {
    static wfx_t w = { 1, 2, RATE, RATE * 4, 4, 16, 0 };
    /* 5.1: front L R, centre, LFE, rear L R (KSAUDIO_SPEAKER_5POINT1_SURROUND mask 0x60F), 16-bit PCM */
    static wfxe_t w6 = { { 0xFFFE, 6, RATE, RATE * 12, 12, 16, 22 }, 16, 0x60F,
                         { 1, 0, 0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71 } };
    dsbdesc_t d; memset(&d, 0, sizeof d);
    d.size = 20;                                  /* DirectX 6 size: accepted everywhere */
    d.flags = 0x10000 /*GETCURRENTPOSITION2*/ | 0x80 /*CTRLVOLUME*/;
    HR (WINAPI *create)(void *, dsbdesc_t *, void **, void *) = (void *)VT(g_ds)[3];
    void *b = NULL; HR r = -1;
    if (g_snd_surround) {
        d.bytes = BUFFRAMES * 12; d.wfx = &w6;
        r = create(g_ds, &d, &b, NULL);
        if (r >= 0 && b) g_ch = 6;
        else { LOG("sound: 5.1 buffer refused (0x%08lx), extra sounds in stereo", (unsigned long)r); b = NULL; }
    }
    if (!b) { d.bytes = BUFFRAMES * 4; d.wfx = &w; g_ch = 2; r = create(g_ds, &d, &b, NULL); }
    if (r < 0 || !b) return 0;
    /* silence, then play looping */
    HR (WINAPI *lock)(void *, DWORD, DWORD, void **, DWORD *, void **, DWORD *, DWORD) = (void *)VT(b)[11];
    HR (WINAPI *unlock)(void *, void *, DWORD, void *, DWORD) = (void *)VT(b)[19];
    void *p1, *p2; DWORD n1, n2;
    if (lock(b, 0, BUFFRAMES * 2 * g_ch, &p1, &n1, &p2, &n2, 0) >= 0) { memset(p1, 0, n1); if (p2) memset(p2, 0, n2); unlock(b, p1, n1, p2, n2); }
    HR (WINAPI *play)(void *, DWORD, DWORD, DWORD) = (void *)VT(b)[12];
    if (play(b, 0, 0, 1 /*LOOPING*/) < 0) { HR (WINAPI *rel)(void *) = (void *)VT(b)[2]; rel(b); return 0; }
    g_buf = b;
    return 1;
}

static DWORD WINAPI sound_thread(void *arg) {
    (void)arg;
    g_running = 1;
    for (int tries = 0; !g_buf; tries++) {        /* the game sets its cooperative level just after creating */
        Sleep(300);
        if (g_stop) { g_running = 0; return 0; }
        if (make_buffer()) { LOG("sound: extra sounds playing (own buffer %d Hz, %s)", RATE, g_ch == 6 ? "5.1: cars behind the camera in the rear speakers" : "stereo"); break; }
        if (tries == 20) { LOG("sound: could not make a sound buffer, extra sounds off"); return 0; }
    }
    HR (WINAPI *getpos)(void *, DWORD *, DWORD *) = (void *)VT(g_buf)[4];
    HR (WINAPI *lock)(void *, DWORD, DWORD, void **, DWORD *, void **, DWORD *, DWORD) = (void *)VT(g_buf)[11];
    HR (WINAPI *unlock)(void *, void *, DWORD, void *, DWORD) = (void *)VT(g_buf)[19];
    HR (WINAPI *restore)(void *) = (void *)VT(g_buf)[20];
    static float acc[6 * BUFFRAMES]; static int16_t out[6 * BUFFRAMES];
    const DWORD FB = 2 * g_ch;                    /* bytes per frame */
    DWORD wpos = 0; int started = 0;
    while (!g_stop) {
        Sleep(5);
        if (g_stop) break;
        DWORD play, write;
        HR r = getpos(g_buf, &play, &write);
        if (r < 0) { if (restore) restore(g_buf); started = 0; Sleep(100); continue; }
        play /= FB; write /= FB;
        if (!started) { wpos = write; started = 1; }
        uint32_t ahead = (wpos - play + BUFFRAMES) % BUFFRAMES;
        uint32_t safe = (write - play + BUFFRAMES) % BUFFRAMES;
        if (ahead < safe || ahead > BUFFRAMES / 2) { wpos = write; ahead = safe; }   /* fell behind: start at the write cursor */
        if (ahead >= LEAD) continue;
        uint32_t n = LEAD - ahead;
        memset(acc, 0, sizeof(float) * g_ch * n);
        gp3sfx_mix_n(acc, n, RATE, g_ch);
        for (uint32_t i = 0; i < (uint32_t)g_ch * n; i++) { float v = acc[i] * 32767.f; out[i] = v > 32767.f ? 32767 : v < -32768.f ? -32768 : (int16_t)v; }
        void *p1, *p2; DWORD n1, n2;
        if (lock(g_buf, wpos * FB, n * FB, &p1, &n1, &p2, &n2, 0) < 0) continue;
        memcpy(p1, out, n1); if (p2 && n2) memcpy(p2, (uint8_t *)out + n1, n2);
        unlock(g_buf, p1, n1, p2, n2);
        wpos = (wpos + n) % BUFFRAMES;
    }
    g_running = 0;
    return 0;
}

/* stop our thread and give our buffer back before DirectSound goes away (the game releasing
   its IDirectSound, or the process ending): a buffer used after that crashes in DSOUND.dll */
void win_sound_shutdown(void) {
    if (!g_thr) return;
    g_stop = 1;
    WaitForSingleObject(g_thr, 500);
    if (g_buf) {
        HR (WINAPI *stop)(void *) = (void *)VT(g_buf)[18]; HR (WINAPI *rel)(void *) = (void *)VT(g_buf)[2];
        stop(g_buf); rel(g_buf); g_buf = NULL;
    }
    g_thr = 0;
}
typedef DWORD (WINAPI *ds_release_t)(void *);
static ds_release_t o_ds_release;
static DWORD WINAPI h_ds_release(void *self) {
    if (self == g_ds && g_thr) {
        DWORD (WINAPI *addref)(void *) = (void *)VT(self)[1];
        DWORD n = addref(self);                         /* held while we let go of our buffer */
        /* n - 1 references before this Release: the game's one, plus one our buffer may hold */
        if (n - 1 <= 2) { win_sound_shutdown(); LOG("sound: DirectSound released by the game, extra sounds stopped"); g_ds = NULL; }
        o_ds_release(self);
    }
    return o_ds_release(self);
}

static ds_create_t o_create_eax;
static void take_ds(HR r, void **ds);
/* the game's buffers made with DSBCAPS_CTRL3D (0x10): while any is alive the game's 3D sound is on
   (GP3 2000) and already gives every car its own place, so the extra engines stay quiet. They are
   counted until the game releases them, so switching back to the original sound in the menu
   brings the extra engines back */
typedef HR (WINAPI *ds_csb_t)(void *, const DWORD *, void **, void *);
typedef DWORD (WINAPI *buf_rel_t)(void *);
static ds_csb_t o_ds_csb;
static void *g_b3d[128]; static volatile int g_n3d; static volatile DWORD g_last3d;
static struct { void **vt; buf_rel_t rel; } g_bvt[4];
static DWORD WINAPI h_buf_release(void *self) {
    void **vt = VT(self); buf_rel_t o = NULL;
    for (int i = 0; i < 4; i++) if (g_bvt[i].vt == vt) { o = g_bvt[i].rel; break; }
    if (!o) return 0;
    DWORD r = o(self);
    if (r == 0) for (int i = 0; i < 128; i++) if (g_b3d[i] == self) { g_b3d[i] = NULL; g_n3d--; g_last3d = GetTickCount(); break; }
    return r;
}
/* 1 while the game plays 3D sound (and for 2 s after its last 3D buffer went, so a buffer made
   again right away does not switch the engines on and off) */
int g_snd_ignore3d;   /* [sound] engines_with_game_3d=1: extra engines even with 3D buffers around */
int win_sound_game3d(void) { return !g_snd_ignore3d && (g_n3d > 0 || (g_last3d && GetTickCount() - g_last3d < 2000)); }
/* only 3D buffers the game itself makes count: other modules in the process (GPxPatch's
   GPxSound, for one) may make 3D buffers of their own while the game's sound is the original */
static int from_game(uintptr_t ra) {
    uint8_t *m = (uint8_t *)GetModuleHandleA(0); uint32_t pe = *(uint32_t *)(m + 0x3c), img = *(uint32_t *)(m + pe + 0x50);
    return ra >= (uintptr_t)m && ra < (uintptr_t)m + img;
}
static HR WINAPI h_ds_csb(void *self, const DWORD *desc, void **buf, void *outer) {
    uintptr_t ra = (uintptr_t)__builtin_return_address(0);
    HR r = o_ds_csb(self, desc, buf, outer);
    if (r >= 0 && desc && (desc[1] & 0x10) && buf && *buf) {
        static int nlog; int mine = from_game(ra);
        if (nlog < 6) { nlog++; extern void win_describe_addr(uintptr_t, char *, int); char c[300]; win_describe_addr(ra, c, sizeof c);
                        LOG("sound: 3D sound buffer made by %s%s", c, mine ? "" : " (not the game: not counted as the game's 3D sound)"); }
        if (!mine) return r;
        void **vt = VT(*buf); int k;
        for (k = 0; k < 4 && g_bvt[k].vt && g_bvt[k].vt != vt; k++) ;
        if (k < 4 && !g_bvt[k].vt) {
            DWORD old;
            if (VirtualProtect(&vt[2], 4, 0x04, &old)) { g_bvt[k].vt = vt; g_bvt[k].rel = (buf_rel_t)vt[2]; vt[2] = (void *)h_buf_release; VirtualProtect(&vt[2], 4, old, &old); }
        }
        if (k < 4 && g_bvt[k].vt == vt)
            for (int i = 0; i < 128; i++) if (!g_b3d[i]) { g_b3d[i] = *buf; g_n3d++; break; }
        extern void gp3sfx_game_3d(void); gp3sfx_game_3d();
    }
    return r;
}
static HR WINAPI h_DirectSoundCreate(const void *guid, void **ds, void *outer) {
    HR r = o_create(guid, ds, outer);
    take_ds(r, ds);
    return r;
}
/* GP3 2000 tries Creative's EAXDirectSoundCreate (EAX.DLL) first: an IDirectSound too */
static HR WINAPI h_EAXDirectSoundCreate(const void *guid, void **ds, void *outer) {
    HR r = o_create_eax(guid, ds, outer);
    take_ds(r, ds);
    return r;
}
static void take_ds(HR r, void **ds) {
    if (r >= 0 && ds && *ds && !g_ds && gp3sfx_on()) {
        g_ds = *ds;
        /* watch the game's last Release of it (the vtable is DirectSound's own, shared: only this object acts) */
        void **vt = VT(g_ds);
        if (!o_ds_release) {
            DWORD old; o_ds_release = (ds_release_t)vt[2];
            if (VirtualProtect(&vt[2], 4, 0x04, &old)) { vt[2] = (void *)h_ds_release; VirtualProtect(&vt[2], 4, old, &old); }
            else o_ds_release = NULL;
        }
        if (!o_ds_csb) {
            DWORD old; o_ds_csb = (ds_csb_t)vt[3];
            if (VirtualProtect(&vt[3], 4, 0x04, &old)) { vt[3] = (void *)h_ds_csb; VirtualProtect(&vt[3], 4, old, &old); }
            else o_ds_csb = NULL;
        }
        g_stop = 0;
        g_thr = CreateThread(NULL, 0, sound_thread, NULL, 0, NULL);
        if (!g_thr) LOG("sound: no thread for the extra sounds");
    }
}

static void hook_slot(void **slot, void *fn) {
    DWORD old; VirtualProtect(slot, 4, 0x04 /*PAGE_READWRITE*/, &old);
    *slot = fn;
    VirtualProtect(slot, 4, old, &old);
}
/* GP3 1.13 imports DirectSoundCreate by ordinal at 0x52C024; GP3 2000 at 0x54E02C, and
   EAX.DLL's EAXDirectSoundCreate (ordinal 5) at 0x54E038 */
void win_sound_install(void) {
    if (!gp3sfx_on()) return;
    const gp3_addrs_t *A = gp3_addrs();
    int is2k = A && A->fov_site == 0x490944;
    if (is2k) {
        void **eax = (void **)(uintptr_t)0x54e038;
        if (*eax) { o_create_eax = (ds_create_t)*eax; hook_slot(eax, (void *)h_EAXDirectSoundCreate); }
    }
    void **slot = (void **)(uintptr_t)(is2k ? 0x54e02c : 0x52c024);
    HMODULE dsm = GetModuleHandleA("dsound.dll");
    void *want = dsm ? GetProcAddress(dsm, (const char *)(uintptr_t)1) : NULL;
    if (!*slot || (want && *slot != want)) {
        /* GPxPatch or another tool may already sit there: keep calling whatever is there */
        if (!*slot) { LOG("sound: DirectSound import not found, extra sounds off"); return; }
    }
    o_create = (ds_create_t)*slot;
    hook_slot(slot, (void *)h_DirectSoundCreate);
}
