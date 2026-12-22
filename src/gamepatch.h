#ifndef GAMEPATCH_H
#define GAMEPATCH_H
#include <stdint.h>
/* addresses that differ between GP3 builds */
typedef struct {
    const char *name;
    uint32_t fov_site; uint8_t fov_orig[6];   /* "mov [xscale], ecx" replaced by the Hor+ stub */
    uint32_t xscale, height;                  /* focal-length scale, current screen height */
    uint32_t res_table;                       /* 30 entries x 36 bytes */
    uint32_t ovl_sites[2];                    /* Lock callers that only write the back buffer */
    int32_t shadow_delta;                     /* offset of the shadow-read routine vs 1.13 */
} gp3_addrs_t;
const gp3_addrs_t *gp3_addrs(void);
void gp3_addrs_reset(void);       /* NULL = unknown build */
void gp3_widen_modes(int w, int h);   /* menu 1280x1024 entries -> w x h */
void gp3_hor_plus(int fov_percent);
void gp3_fix_sound_lock(void);     /* GP3 2000: sound threads race (crash at +0x13d49b) */
void gp3_fix_replay_effects(void); /* GP3 1.13: spray/smoke missing after rewinding the replay */
void gp3_replay_2h(void);         /* GP3 2000: replay length option up to 2 hours */
void gp3_frame_rate_guard(int allow_51);   /* GP3 1.13: periods 6..9 snapped; 51.2 only when allowed */
void gp3_frame_rate_lock(int lock);
uint32_t gp3_frame_rate_moved(void);
void gp3_pit_tv_cameras(void);
void gp3_calib_replay(void *enable_fn);   /* GP3Replay off during the graphics calibration */
void gp3_calib_tick(int have_dev, uint32_t now_ms);
void gp3_pit_tv_late(void);
extern int g_pittv_late;   /* GP3 1.13: trackside cameras follow the car in the pit lane */
void gp3_crew_gpu(void);      /* GP3 1.13: pit crew sprites through the video card */
uint32_t gp3_crew_count(uint32_t *made);
void gp3_car_lod(int pct);      /* near car shape drawn further (100 = game, 0 = always) */
void gp3_camlock_install(void); /* trackside camera lock (key toggles) */
void gp3_camlock_toggle(void);
void gp3_helmet_ai(int pct);    /* computer drivers' helmet lean in bends (100 = game) */
void gp3_ai_half(void);        /* AI decisions at 25.6 steps when running at 51.2 */
void gp3_profile_shapes(void); /* test tool: CPU cost of each 3D object in the log */
void gp3_frame_rate_51(void);   /* Frame Rate option up to 51.2 frames/sec */
uint32_t gp3_snd_lock_waits(void);
void gp3_fix_string_table(void);   /* GP3 1.13: short ldata\\*.str files */   /* Hor+ field of view for wide screens */
void gp3_raise_edge_limit(void);   /* 3D edge table 2999 -> 16000, crash fix */
uint32_t gp3_edge_overflows(void);
int gp3_fix_line_table(int lines);  /* screen-line table for modes over 1200 lines */
void gp3_wide_mode_lines(int *w, int *h, int fix);
void gp3_wet_install(void);          /* wet track kept in saved games (GPxPatch moved table) */
void gp3_wet_saved(const char *path);  /* the game wrote a saved game */
void gp3_wet_loaded(const char *path); /* the game is loading a saved game */
void gp3_wet_tick(uint32_t now_ms);
extern int g_wet_late;
int plat_patch_code(void *addr, const void *bytes, int n);
int plat_make_writable(void *addr, int n);
#endif
