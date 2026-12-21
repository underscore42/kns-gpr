/* main.c - KNS : GPR (Generic Polygon Racer) for the Neo Geo Pocket Color (Studio So Not Kansai)
 *
 * A Ridge Racer-style polygon racer on the SKI PLANE engine (engine.c).
 * One track, Unnamed Road Course #1: 1.9 km of waterfront, a city section, a hairpin
 * and a tunnel.  Eight cars, three laps, you start at the back.
 *
 * Controls: A accelerate, B brake (tap it mid-corner to drift), Left/Right
 *           steer, Option chase/cockpit view.  MANUAL gears (chosen on the
 *           title with Up/Down): Up shifts up, Down shifts down.
 * The start: rev with A while the lights come on.  Launch in the green and
 * you get away clean; too many revs spin the wheels, too few bog it down.
 *
 * Everything on screen is polygons.  Your car is rasterised into a block of
 * sprite tiles so it can be true red over the track's four colours.
 *
 * Rules kept (see the ngpc-dev skill): no initialised data (every value is
 * set in code), const tables, C89, no ternaries, no signed / or %.
 */

#define CARTHDR_IMPL
#include "carthdr.h"
#include "ngpc.h"
#include "library.h"
#include "drift_data.h"
#include "engine.h"
#include "sound.h"

#define TRAM      ((u16 *)0xA000)
#define MAP1      ((u16 *)0x9000)
#define MAP2      ((u16 *)0x9800)
#define PAL1      ((u16 *)0x8280)
#define PAL2      ((u16 *)0x8300)
#define SPR_PAL   ((u16 *)0x8200)
#define SPR_RAM   ((u8 *)0x8800)
#define SPR_COL   ((u8 *)0x8C00)
#define R_BGPAL   (*(u16 *)0x83E0)
#define R_BGCTL   (*(volatile u8 *)0x8118)

#define UI_BASE   1
#define FB_A      64
#define FB_B      264
#define SPR_A     464
#define SPR_B     488
#define SPR_TW    6
#define SPR_TH    4
#define PAL_HUD   8
#define PAL_HUDY  9
#define PAL_HUDG  10

#define NCARS     8
#define LAPS      3
#define NEARSEG   10           /* sections drawn one by one */
#define FARSEG    6            /* then every other section */
#define NLIST     (NEARSEG + 1 + FARSEG)
#define CAMD      170
#define CAMH      50
#define TOPSP     5900U        /* Q8 units/frame, ~199 km/h */
#define WALLW     (HW - 26)

#define ST_TITLE  0
#define ST_GRID   1
#define ST_RACE   2
#define ST_DONE   3
#define ST_TRACK  4      /* track select: the map */
#define ST_SHOW   5      /* gearbox select: the showroom car */

typedef struct {
    s32 x, z;           /* world, Q8 units (player); built from track coords for rivals */
    s16 y;
    u16 h, v;           /* heading, direction of travel */
    u16 sp;             /* Q8 units/frame */
    u16 sec;
    s32 aq;             /* along the section, Q8 units */
    s16 lat, tlat;      /* across the road, units; target (rivals) */
    s16 st;             /* steering, -32..32 */
    u8  lap, drift, body, glass, done, place;
    u16 skill;          /* rivals: Q8 speed factor */
    u16 delay;          /* rivals: frames of launch delay */
    u32 prog;
    u16 tgt0;           /* rivals: cruising speed for this section (cached) */
    u8  stale;          /* rivals: x/z/y need rebuilding from track coords */
} CAR;

static CAR car[NCARS];
static u8  state, view, lamps, launch, launch_t, finished_n;
static u16 cd_t, msg_t, wall_t, title_t;
static u16 show_h, map_t, attract_t;
static u8  rev;                      /* 0..255, the engine note before the start */
static u8  rpm;
static u32 race_fr, lap_fr, best_lap, best_race;
static const char *msg;
static u16 cam_yaw;
static u8  sbank, spr_on;
static s16 spr_x, spr_y;
static const char * const DRAW_NAME[4] = { "FILL", "WIRE", "EDGE", "XFRM" };
static u8  fps, frames, vb_acc;
static u8  autopilot;
static u8  gear, trans, shift_t;     /* 1..5; trans 0 = AUTO, 1 = MANUAL */

/* the gearbox: speed at the redline per gear (Q8 units/frame), torque over
   the rev range (Q8), pull per gear, engine braking per gear */
static const u16 VRED[6] = { 0, 1781, 2820, 3858, 4897, 5936 };
static const u8  TORQ[16] = { 120, 150, 180, 205, 225, 240, 250, 255, 255, 250, 240, 228, 214, 200, 180, 160 };
static const u8  GF[6] = { 0, 30, 20, 16, 14, 12 };
static const u8  EB[6] = { 0, 6, 4, 3, 2, 2 };
static u16 girl_sec;                 /* the grid girl, while she's on the grid */
static s16 girl_al;
static u8  girl_on;
static s32 hx, hz;                   /* the TV helicopter, world units */
static s16 hy, hex, hez;
static u8  h_mode;                    /* helicopter: 0 filming, 1 leaving, 2 gone, 3 fly-past */
static u16 h_t;                       /* frames left in this mode */
static s16 h_dx, h_dz, h_spd;         /* its own motion while leaving / passing */
static u8  h_lap;                     /* the lap its fly-past was for, +1 */
static u16 hh;
static s32 plx, plz;                 /* the plane and its banner */
static s16 ply, pdx, pdz;
static u16 plh, pl_t, pl_life;
static u16 tick;
static u8  r_acc, p_acc, r_show, p_show;   /* the profiler on the HUD */
static u8  char_tile[64];

static const u8 row_pal[VP_TH] = { 0, 0, 1, 1, 2, 3, 4, 4, 5, 5 };
static const u8 bodies[NCARS] = { 3, 2, 1, 3, 2, 1, 2, 3 };
static const u8 glasses[NCARS] = { 1, 1, 2, 1, 1, 2, 1, 1 };
static const u16 skills[NCARS] = { 256, 226, 230, 233, 236, 239, 241, 243 };   /* rivals ~5% slower than before */

/* ---- small helpers ------------------------------------------------------------ */
static s16 absv(s16 v) { if (v < 0) return (s16)(0 - v); return v; }
static s16 asr16(s16 v, u8 n) {
    if (v >= 0) return (s16)((u16)v >> n);
    return (s16)(0 - (s16)((u16)(0 - v) >> n));
}
static u16 secn(u16 s) { if (s >= NSEC) return (u16)(s - NSEC); return s; }
static u16 secp(u16 s) { if (s == 0) return (u16)(NSEC - 1); return (u16)(s - 1); }
static u8 strlen_u(const char *t) { u8 n; n = 0; while (t[n]) n++; return n; }

/* ---- text ------------------------------------------------------------------------ */
static void put_text(u8 x, u8 y, const char *t, u8 pal) {
    u16 *m;
    m = MAP1 + (u16)y * 32 + x;
    while (*t && x < 20) {
        u8 ch;
        ch = (u8)*t;
        if (ch >= 'a' && ch <= 'z') ch = (u8)(ch - 32);
        *m++ = (u16)((UI_BASE + char_tile[(ch - 32) & 63]) | ((u16)pal << 9));
        t++; x++;
    }
}
static void row_clear(u8 y) { put_text(0, y, "                    ", PAL_HUD); }
static void put_centre(u8 y, const char *t, u8 pal) { row_clear(y); put_text((u8)(10 - (strlen_u(t) >> 1)), y, t, pal); }
static void put_num(char *b, u16 v, u8 w) {
    u8 i;
    for (i = 0; i < w; i++) b[i] = ' ';
    b[w] = 0;
    i = w;
    do { b[--i] = (char)('0' + (u8)(v - (v / 10U) * 10U)); v = (u16)(v / 10U); } while (v && i);
}
static void fmt_time(char *b, u32 fr) {          /* m:ss.t */
    u16 t, s, m;
    t = (u16)(fr / 6UL);                      /* tenths */
    s = (u16)(t / 10U); t = (u16)(t - s * 10U);
    m = (u16)(s / 60U); s = (u16)(s - m * 60U);
    if (m > 9) m = 9;
    b[0] = (char)('0' + m); b[1] = ':';
    b[2] = (char)('0' + s / 10U); b[3] = (char)('0' + (s - (s / 10U) * 10U));
    b[4] = '.'; b[5] = (char)('0' + t); b[6] = 0;
}

/* ---- track geometry ------------------------------------------------------------------ */
/* world point (units) of section s, along al units, across lat units */
static void track_pt(u16 s, s16 al, s16 lat, s32 *x, s32 *z, s16 *y) {
    s16 ux, uz;
    s16 y0, y1;
    ux = UX[s]; uz = UZ[s];
    *x = TX[s] + sar32(mul(ux, al) + mul(uz, lat), 14);
    *z = TZ[s] + sar32(mul(uz, al) - mul(ux, lat), 14);
    y0 = TY[s]; y1 = TY[secn((u16)(s + 1))];
    *y = (s16)(y0 + (s16)sar32(mul((s16)(y1 - y0), al), 8));
}

/* the player: work out section, along and across from the world position */
static void locate(CAR *c) {
    s32 xu, zu;
    s16 dx, dz, al;
    u8 k;
    xu = sar32(c->x, 8); zu = sar32(c->z, 8);
    for (k = 0; k < 6; k++) {
        dx = (s16)(xu - TX[c->sec]); dz = (s16)(zu - TZ[c->sec]);
        al = (s16)sar32(mul(dx, UX[c->sec]) + mul(dz, UZ[c->sec]), 14);
        if (al < 0) {
            if (c->sec == 0) { if (c->lap) c->lap--; }
            c->sec = secp(c->sec);
        } else if (al >= (s16)SLEN[c->sec]) {
            c->sec = secn((u16)(c->sec + 1));
            if (c->sec == 0) c->lap++;
        } else break;
    }
    dx = (s16)(xu - TX[c->sec]); dz = (s16)(zu - TZ[c->sec]);
    al = (s16)sar32(mul(dx, UX[c->sec]) + mul(dz, UZ[c->sec]), 14);
    c->lat = (s16)sar32(mul(dx, UZ[c->sec]) - mul(dz, UX[c->sec]), 14);
    if (al < 0) al = 0;
    c->aq = (s32)al * 256L;
    {
        s16 y0, y1;
        y0 = TY[c->sec]; y1 = TY[secn((u16)(c->sec + 1))];
        c->y = (s16)(y0 + (s16)sar32(mul((s16)(y1 - y0), al), 8));
    }
}

/* move (sec, along) by off units along the track */
static void track_walk(u16 sec, s16 al, s16 off, u16 *os, s16 *oal) {
    al = (s16)(al + off);
    while (al < 0) { sec = secp(sec); al = (s16)(al + (s16)SLEN[sec]); }
    while (al >= (s16)SLEN[sec]) { al = (s16)(al - (s16)SLEN[sec]); sec = secn((u16)(sec + 1)); }
    *os = sec; *oal = al;
}

/* the helicopter and the plane: once a physics frame, in every state */
static void sky_frame(void) {
    CAR *p;
    s32 tx, tz;
    s16 s, c;
    p = &car[0];
    tick++;
    s = isin(p->h); c = icos(p->h);
    /* the helicopter films the grid and the start, then peels off out of
       sight (fewer polygons, more frames), and comes back for a few seconds
       half way round each lap: hovering over the track ahead, you pass it */
    if (state == ST_RACE && h_mode == 0 && race_fr >= 200U) {
        h_mode = 1; h_t = 150;
        h_spd = (s16)(p->sp >> 8);
    }
    if (state == ST_RACE && h_mode == 2 && h_lap != (u8)(p->lap + 1) && !p->done &&
        p->sec >= (u16)(NSEC / 2) && p->sec < (u16)(NSEC / 2 + 12)) {
        h_mode = 3; h_t = 260; h_lap = (u8)(p->lap + 1);
        hx = sar32(p->x, 8) + sar32(mul(s, 2600) + mul(c, 170), 14);   /* ahead, right of the line */
        hz = sar32(p->z, 8) + sar32(mul(c, 2600) - mul(s, 170), 14);
        hy = (s16)(p->y + 140);
        h_dx = (s16)sar32(mul(s, -6), 14);                              /* drifting toward you */
        h_dz = (s16)sar32(mul(c, -6), 14);
        hh = (u16)(p->h + 0x8000U);
    }
    if (h_mode == 0) {
        /* filming: hold ahead and to the left of you */
        tx = sar32(p->x, 8) + sar32(mul(s, 820) - mul(c, 280), 14);
        tz = sar32(p->z, 8) + sar32(mul(c, 820) + mul(s, 280), 14);
        /* keep formation: only the offset from the target eases out, the
           helicopter itself moves with you */
        hex = (s16)(hex - asr16(hex, 4));
        hez = (s16)(hez - asr16(hez, 4));
        hx = tx + hex; hz = tz + hez;
        hy = (s16)(hy + asr16((s16)(p->y + 115 + (s16)(isin((u16)(tick << 8)) >> 10) - hy), 4));
        hh = (u16)(hh + (u16)asr16((s16)(p->h + 0x2000U - hh), 5));
    } else if (h_mode == 1) {
        /* leaving: nose down and away, faster than you, climbing */
        if (h_spd < 70) h_spd++;
        hx += sar32(mul(isin(hh), h_spd), 14);
        hz += sar32(mul(icos(hh), h_spd), 14);
        hy = (s16)(hy + 4);
        hh = (u16)(hh - 60U);                                          /* banking off to the left */
        if (h_t) h_t--; else h_mode = 2;
    } else if (h_mode == 3) {
        hx += h_dx; hz += h_dz;
        if (hy > p->y + 95) hy--;
        if (h_t) h_t--; else h_mode = 2;
        /* gone once it's well behind you */
        {
            s32 rx, rz, fwd;
            rx = hx - sar32(p->x, 8); rz = hz - sar32(p->z, 8);
            if (rx > -4000 && rx < 4000 && rz > -4000 && rz < 4000) {
                fwd = (s32)mul(s, (s16)rx) + (s32)mul(c, (s16)rz);
                if (fwd < -(400L << 14)) h_mode = 2;
            } else h_mode = 2;
        }
    }
    /* the plane and its banner: a pass across the sky ahead every 40 seconds */
    if (pl_life) {
        plx += pdx; plz += pdz;
        pl_life--;
    } else if (pl_t) pl_t--;
    else {
        plx = sar32(p->x, 8) + sar32(mul(s, 4500) - mul(c, 3000), 14);
        plz = sar32(p->z, 8) + sar32(mul(c, 4500) + mul(s, 3000), 14);
        ply = (s16)(p->y + 700);
        pdx = (s16)sar32(mul(c, 26), 14);
        pdz = (s16)sar32(mul((s16)(0 - s), 26), 14);
        plh = (u16)(p->h + 16384U);
        pl_life = 240; pl_t = 2400;
    }
}

/* race progress without a 32-bit multiply (a library call on the TLCS-900H,
   and this runs for every car, every physics frame) */
static u32 lapbase[8];
static void progress(CAR *c) {
    c->prog = lapbase[c->lap & 7] + ((u32)c->sec << 8) + (u32)((u32)c->aq >> 8);
}

static void rival_target(CAR *c) {
    c->tgt0 = (u16)(((u32)SVMAX[secn((u16)(c->sec + 2))] * (u32)c->skill) >> 8);
}

/* ---- the grid ---------------------------------------------------------------------- */
static void grid(void) {
    u8 i;
    CAR *c;
    lapbase[0] = 0;
    for (i = 1; i < 8; i++) lapbase[i] = lapbase[i - 1] + (u32)NSEC * 256UL;
    for (i = 0; i < NCARS; i++) {
        c = &car[i];
        /* slot 0 is pole; the player (car 0) takes the back slot */
        {
            u8 slot;
            if (i == 0) slot = NCARS - 1; else slot = (u8)(i - 1);
            c->sec = (u16)(NSEC - 1 - slot);
            c->lat = 50;
            if (slot & 1) c->lat = -50;
        }
        c->tlat = c->lat;
        c->aq = 64L * 256L;
        c->sp = 0; c->st = 0; c->drift = 0; c->done = 0; c->place = 0;
        c->lap = 0;
        c->place = (u8)(NCARS - (u8)(c->sec - (NSEC - NCARS)));
        c->h = TH[c->sec]; c->v = c->h;
        c->body = bodies[i]; c->glass = glasses[i];
        c->skill = skills[i];
        c->delay = (u16)(8U + (u16)(((u16)i * 37U) & 15U));
        {
            s32 x, z;
            s16 y;
            track_pt(c->sec, 64, c->lat, &x, &z, &y);
            c->x = x * 256L; c->z = z * 256L; c->y = y;
        }
        progress(c);
    }
    cam_yaw = car[0].h;
    finished_n = 0;
    for (i = 0; i < NCARS; i++) { rival_target(&car[i]); car[i].stale = 0; }
    hx = sar32(car[0].x, 8); hz = sar32(car[0].z, 8); hy = (s16)(car[0].y + 150); hh = car[0].h;
    hex = 600; hez = -400;            /* it swoops in from behind on the left */
    h_mode = 0; h_t = 0; h_lap = 0;
    pl_t = 600; pl_life = 0;
}

/* ---- the player's car ------------------------------------------------------------------- */
/* revs (0..255 = idle..redline) for a speed in a gear; first gear slips the
   clutch below about 40%, so it pulls away */
static u16 rev_of(u16 sp, u8 g) {
    u32 r;
    r = ((u32)sp << 8) / (u32)VRED[g];
    if (r > 255) r = 255;
    if (g == 1 && r < 96) r = 96;
    return (u16)r;
}

static void steer_auto(CAR *c, s16 *tgt, u8 *thr, u8 *brk) {
    s32 tx, tz;
    s16 ty, dx, dz;
    s32 cr;
    u16 s;
    s = secn((u16)(c->sec + 3));
    track_pt(s, 0, c->tlat, &tx, &tz, &ty);
    dx = (s16)(tx - sar32(c->x, 8)); dz = (s16)(tz - sar32(c->z, 8));
    cr = mul(isin(c->h), dz) - mul(icos(c->h), dx);      /* < 0: target to the right */
    cr = sar32(cr, 14);
    *tgt = (s16)(0 - (s16)sar32(cr, 1));
    if (*tgt > 32) *tgt = 32;
    if (*tgt < -32) *tgt = -32;
    *thr = 1; *brk = 0;
    if (c->sp > SVMAX[secn((u16)(c->sec + 2))] + 300U) { *thr = 0; *brk = 1; }
    else if (c->sp > SVMAX[secn((u16)(c->sec + 2))]) *thr = 0;
}

#define STEER_IN   2      /* wheel per physics frame toward lock (was 4)  */
#define STEER_OUT  6      /* back toward centre                          */

static void player_frame(u8 pad, u8 press) {
    CAR *c;
    s16 tgt, d, yaw;
    u16 yr;
    u8 thr, brk;
    c = &car[0];
    tgt = 0; thr = 0; brk = 0;
    if (pad & J_LEFT) tgt = -32;
    if (pad & J_RIGHT) tgt = 32;
    if (pad & J_A) thr = 1;
    if (pad & J_B) brk = 1;
    if (autopilot || c->done) { c->tlat = 0; steer_auto(c, &tgt, &thr, &brk); press = 0; }
    /* the wheel winds on slowly and comes back quickly: at 5-7 frames a second
       one drawn frame of input spans ~10 physics frames, so a fast wind-on
       meant every tap went straight to full lock (oversteer) */
    if (c->st < tgt) {
        if (c->st < 0) c->st = (s16)(c->st + STEER_OUT); else c->st = (s16)(c->st + STEER_IN);
        if (c->st > tgt) c->st = tgt;
    } else if (c->st > tgt) {
        if (c->st > 0) c->st = (s16)(c->st - STEER_OUT); else c->st = (s16)(c->st - STEER_IN);
        if (c->st < tgt) c->st = tgt;
    }
    /* turning: the grip limit for this speed, more in a drift */
    {
        u16 b;
        b = (u16)(c->sp >> 6);
        if (b > 127) b = 127;
        yr = YRMAX[b];
    }
    if (c->drift) yr = (u16)(yr + (yr >> 1));
    {
        s32 m;
        m = mul((s16)yr, c->st);
        yaw = (s16)sar32(m + m + m, 7);                             /* 3/4 of the old >>5 */
    }
    c->h = (u16)(c->h + (u16)yaw);
    d = (s16)(c->h - c->v);
    if (!c->drift) c->v = (u16)(c->v + (u16)(d - asr16(d, 2)));
    else {
        c->v = (u16)(c->v + (u16)asr16(d, 4));
        d = (s16)(c->h - c->v);
        if (d > 8192) c->v = (u16)(c->h - 8192U);
        if (d < -8192) c->v = (u16)(c->h + 8192U);
    }
    /* drift: tap the brake with the wheel turned at speed */
    if (!c->drift && (press & J_B) && absv(c->st) > 16 && c->sp > 2600U) { c->drift = 1; sfx(SFX_SCREECH); msg = "DRIFT!"; msg_t = 40; }
    d = (s16)(c->h - c->v);
    if (c->drift && ((absv(d) < 700 && absv(c->st) < 10) || c->sp < 1800U)) c->drift = 0;
    /* gears: MANUAL shifts on Up/Down, AUTO near the top of the revs */
    {
        u16 r;
        if (shift_t) shift_t--;
        r = rev_of(c->sp, gear);
        if (trans && !autopilot && !c->done) {
            if ((press & J_UP) && gear < 5 && shift_t == 0) { gear++; shift_t = 8; sfx(SFX_MOVE); }
            if ((press & J_DOWN) && gear > 1 && shift_t == 0) { gear--; shift_t = 8; sfx(SFX_MOVE); }
        } else {
            if (r >= 232 && gear < 5) { gear++; shift_t = 8; }
            else if (r < 100 && gear > 1) { gear--; shift_t = 8; }
        }
    }
    /* speed: torque at these revs times the gear's pull, less drag */
    {
        s32 s;
        u16 r, q;
        s = c->sp;
        r = rev_of(c->sp, gear);
        if (thr && shift_t < 5) {
            u16 a;
            a = (u16)((u16)TORQ[r >> 4] * GF[gear] >> 8);
            if (c->sp >= VRED[gear]) a = 0;                           /* the limiter */
            if (launch_t && launch == 2) a = (u16)(a >> 2);          /* wheelspin */
            if (launch_t && launch == 3) a = (u16)(a >> 1);          /* bogged */
            s += a;
        } else if (!thr) s -= (s32)((c->sp >> 9) + 1U + EB[gear]);
        q = (u16)(c->sp >> 6);
        s -= (s32)((u32)q * q >> 11);
        if (brk) s -= 34;
        if (c->drift) s -= sar32(mul(absv(d), (s16)(c->sp >> 4)), 16);
        if (s < 0) s = 0;
        if (s > (s32)TOPSP + 200L) s = (s32)TOPSP + 200L;
        c->sp = (u16)s;
    }
    if (launch_t) launch_t--;
    /* move along the direction of travel */
    c->x += sar32(mul(isin(c->v), (s16)c->sp), 14);
    c->z += sar32(mul(icos(c->v), (s16)c->sp), 14);
    locate(c);
    /* the walls: push back, scrape speed, swing the car along the wall */
    if (c->lat > WALLW || c->lat < (s16)(0 - WALLW)) {
        s16 over, sx, sz;
        if (c->lat > WALLW) over = (s16)(c->lat - WALLW); else over = (s16)(c->lat + WALLW);
        sx = (s16)sar32(mul(UZ[c->sec], over), 14);
        sz = (s16)sar32(mul((s16)(0 - UX[c->sec]), over), 14);
        c->x -= (s32)sx * 256L; c->z -= (s32)sz * 256L;
        c->lat = (s16)(c->lat - over);
        d = (s16)(c->v - TH[c->sec]);
        c->v = (u16)(TH[c->sec] + (u16)asr16(d, 2));
        d = (s16)(c->h - TH[c->sec]);
        c->h = (u16)(TH[c->sec] + (u16)(d - asr16(d, 2)));
        c->sp = (u16)(c->sp - (c->sp >> 5));
        c->drift = 0;
        if (wall_t == 0) { sfx(SFX_WALL); wall_t = 12; }
    }
    if (wall_t) wall_t--;
    progress(c);
    /* rpm for the drone, the tacho and the dial */
    {
        u16 r;
        r = rev_of(c->sp, gear);
        if (c->sp >= VRED[gear] && thr) r = (u16)(240U + (tick & 15U));   /* bouncing off the limiter */
        if (r < 40) r = 40;
        if (r > 255) r = 255;
        rpm = (u8)r;
    }
}

/* ---- the rivals --------------------------------------------------------------------------- */
static void rival_frame(CAR *c, u8 i) {
    u16 tgt;
    u8 k;
    if (c->delay) { c->delay--; return; }
    tgt = c->tgt0;
    /* a rubber band, so the pack stays a race: ease off once well ahead */
    if (c->prog > car[0].prog + 2500UL) tgt = (u16)(tgt - (tgt >> 4));
    if (c->prog > car[0].prog + 4500UL) tgt = (u16)(tgt - (tgt >> 4));
    if (c->prog + 3000UL < car[0].prog) tgt = (u16)(tgt + (tgt >> 5));
    if (c->done) tgt = 1600;
    if (c->sp < tgt) c->sp = (u16)(c->sp + 10U);
    else if (c->sp > tgt + 40U) c->sp = (u16)(c->sp - 30U);
    c->aq += c->sp;
    while (c->aq >= (s32)SLEN[c->sec] * 256L) {
        c->aq -= (s32)SLEN[c->sec] * 256L;
        c->sec = secn((u16)(c->sec + 1));
        if (c->sec == 0) c->lap++;
        rival_target(c);
    }
    /* lanes: drift towards the target; pull out round a slower car ahead
       (the look-ahead only every 4th frame, staggered per car) */
    if (c->lat < c->tlat) c->lat++;
    else if (c->lat > c->tlat) c->lat--;
    if (((u8)tick + i) & 3) { progress(c); c->stale = 1; c->h = (u16)(TH[c->sec] + (u16)((s16)(c->tlat - c->lat) * 24)); return; }
    for (k = 1; k < NCARS; k++) {
        CAR *o;
        u32 ahead;
        if (k == i) continue;
        o = &car[k];
        if (o->prog <= c->prog) continue;
        ahead = o->prog - c->prog;
        if (ahead < 220UL && absv((s16)(o->lat - c->lat)) < 50 && o->sp < c->sp) {
            if (o->lat > 0) c->tlat = -56; else c->tlat = 56;
            if (ahead < 130UL) c->sp = o->sp;
        }
    }
    progress(c);
    c->stale = 1;                     /* world x/z: rebuilt once per drawn frame */
    c->h = (u16)(TH[c->sec] + (u16)((s16)(c->tlat - c->lat) * 24));
}

/* rivals' world positions, from their track positions: once per drawn frame,
   not once per physics frame */
static void rivals_place(void) {
    u8 k;
    CAR *c;
    s32 x, z;
    s16 y;
    for (k = 1; k < NCARS; k++) {
        c = &car[k];
        if (!c->stale) continue;
        track_pt(c->sec, (s16)(c->aq >> 8), c->lat, &x, &z, &y);
        c->x = x * 256L; c->z = z * 256L; c->y = y;
        c->stale = 0;
    }
}

/* player against rivals: whoever is behind gives way */
static void collide(void) {
    u8 k;
    CAR *p, *o;
    p = &car[0];
    for (k = 1; k < NCARS; k++) {
        s32 dp;
        s16 dl;
        o = &car[k];
        dp = (s32)p->prog - (s32)o->prog;
        if (dp > 120 || dp < -120) continue;
        dl = (s16)(p->lat - o->lat);
        if (absv(dl) > 44) continue;
        if (dp < 0) { if (p->sp > o->sp) p->sp = (u16)(o->sp - (o->sp >> 4)); }
        else { if (o->sp > p->sp) o->sp = (u16)(p->sp - (p->sp >> 4)); }
        /* side by side: shove apart */
        {
            s16 push, sx, sz;
            push = 6;
            if (dl < 0) push = -6;
            sx = (s16)sar32(mul(UZ[p->sec], push), 14);
            sz = (s16)sar32(mul((s16)(0 - UX[p->sec]), push), 14);
            p->x += (s32)sx * 256L; p->z += (s32)sz * 256L;
            o->lat = (s16)(o->lat - push);
            o->tlat = o->lat;
        }
        if (wall_t == 0) { sfx(SFX_BUMP); wall_t = 12; }
    }
}

static void race_order(void) {
    u8 i, k, pos;
    for (i = 0; i < NCARS; i++) {
        if (car[i].done) continue;
        pos = 1;
        for (k = 0; k < NCARS; k++) {
            if (k == i) continue;
            if (car[k].done || car[k].prog > car[i].prog) pos++;
        }
        car[i].place = pos;
        if (car[i].lap > LAPS) {
            car[i].done = 1;
            finished_n++;
            car[i].place = finished_n;
            if (i == 0) {
                sfx(SFX_FINISH);
                if (best_race == 0 || race_fr < best_race) best_race = race_fr;
            }
        }
    }
}

/* ---- drawing ------------------------------------------------------------------------- */
static VX sv[NLIST][6];           /* per listed section: L, R road edge; L, R wall top; L, R roof */
static u16 sl[NLIST + 1];
static u8 nl;
static VX *qp[4];
static s16 cc, cs;                /* camera cos/sin */

static void xf(VX *v, s32 wx, s16 wy, s32 wz) {
    s16 dx, dz;
    dx = (s16)(wx - cam_x); dz = (s16)(wz - cam_z);
    v->x = (s16)sar32(mul(dx, cc) - mul(dz, cs), 14);
    v->z = (s16)sar32(mul(dx, cs) + mul(dz, cc), 14);
    v->y = (s16)(wy - cam_y);
    eng_project(v);
}

static void sec_verts(u8 i, u16 s) {
    s32 lx, lz, rx, rz;
    s16 y, wh;
    lx = TX[s] - EX[s]; lz = TZ[s] - EZ[s];
    rx = TX[s] + EX[s]; rz = TZ[s] + EZ[s];
    y = TY[s];
    wh = 24;
    if ((TFLAG[s] | TFLAG[secp(s)]) & FL_TUNNEL) wh = 140;
    xf(&sv[i][0], lx, y, lz);
    xf(&sv[i][1], rx, y, rz);
    xf(&sv[i][2], lx, (s16)(y + wh), lz);
    xf(&sv[i][3], rx, (s16)(y + wh), rz);
}

static void quad(VX *a, VX *b, VX *c, VX *d, u8 col, u8 cull) {
    qp[0] = a; qp[1] = b; qp[2] = c; qp[3] = d;
    eng_poly(qp, 4, col, cull);
}

static void draw_model(u8 m, s32 x, s16 y, s32 z, u16 h, const u8 *cmap) {
    s16 r[9];
    const MODEL *md;
    md = &models[m];
    rot_yaw(r, h);
    eng_model((const EMV *)&mvert[md->v0], md->nv, (const EMF *)&mface[md->f0], md->nf, x, y, z, r, cmap);
}

static void draw_scenery(u16 s, u8 after) {
    u8 i, cmp[2];
    const SCN *o;
    for (i = SCN_FIRST[s]; i < SCN_FIRST[s + 1]; i++) {
        o = &scn[i];
        if ((u8)(o->fl == 1) != after) continue;
        if (o->model == M_LIGHT) {
            u8 k;
            k = (u8)(o->fl - 2);
            cmp[0] = 1;
            if (lamps > k) cmp[0] = 3;
            if (state == ST_RACE && race_fr < 90 && (race_fr & 8)) cmp[0] = 2;   /* GO: flash */
            if (state != ST_GRID && !(state == ST_RACE && race_fr < 90)) continue;
            draw_model(M_LIGHT, o->x, (s16)(o->y + 68 + (s16)(4 - k) * 16), o->z, o->h, cmp);
            continue;
        }
        draw_model(o->model, o->x, o->y, o->z, o->h, 0);
    }
}

static void draw_cars(u16 s0, u16 s1) {
    u8 k, n, j, t;
    u8 ord[NCARS];
    CAR *c;
    u8 cmp[2];
    n = 0;
    for (k = 1; k < NCARS; k++) {
        u16 s;
        s = car[k].sec;
        if (s0 <= s1) { if (s < s0 || s >= s1) continue; }
        else { if (s < s0 && s >= s1) continue; }
        /* farthest first within the segment */
        j = n;
        while (j > 0 && car[ord[j - 1]].aq < car[k].aq) { ord[j] = ord[j - 1]; j--; }
        ord[j] = k; n++;
    }
    for (j = 0; j < n; j++) {
        t = ord[j];
        c = &car[t];
        cmp[0] = c->body; cmp[1] = c->glass;
        {
            s16 z;
            s16 dx, dz;
            dx = (s16)(sar32(c->x, 8) - cam_x); dz = (s16)(sar32(c->z, 8) - cam_z);
            z = (s16)sar32(mul(dx, cs) + mul(dz, cc), 14);
            if (z > 1100) draw_model(M_CARLO, sar32(c->x, 8), c->y, sar32(c->z, 8), c->h, cmp);
            else draw_model(M_CAR, sar32(c->x, 8), c->y, sar32(c->z, 8), c->h, cmp);
        }
    }
}

static void draw_track(void) {
    u16 s0, s;
    u8 i, near, col;
    s16 j;
    /* the list of sections to draw: one by one near the camera, then every other */
    s0 = car[0].sec;
    if (view == 0) s0 = secp(secp(s0));
    else s0 = secp(s0);
    s = s0; nl = 0;
    for (i = 0; i < NLIST; i++) {
        sl[nl] = s;
        sec_verts(nl, s);
        nl++;
        if (i < NEARSEG) s = secn((u16)(s + 1)); else s = secn((u16)(s + 2));
    }
    /* far to near */
    for (j = (s16)(nl - 2); j >= 0; j--) {
        VX *a, *b;
        u16 sa, sb, k;
        u8 tun;
        a = sv[j]; b = sv[j + 1];
        sa = sl[j]; sb = sl[j + 1];
        near = (u8)(j < NEARSEG);
        tun = (u8)(TFLAG[sa] & FL_TUNNEL);
        for (k = sa; k != sb; k = secn((u16)(k + 1))) draw_scenery(k, 0);
        quad(&a[0], &b[0], &b[1], &a[1], 1, 0);                       /* road */
        if (near && !(sa & 1)) {                                     /* centre dash */
            VX d[4];
            u8 q;
            for (q = 0; q < 2; q++) {
                VX *e, *f;
                e = &a[0]; f = &a[1];
                if (q) { e = &b[0]; f = &b[1]; }
                d[q * 2].x = (s16)(asr16(e->x, 1) + asr16(f->x, 1) - 3);
                d[q * 2].y = (s16)(asr16(e->y, 1) + asr16(f->y, 1));
                d[q * 2].z = (s16)(asr16(e->z, 1) + asr16(f->z, 1));
                d[q * 2 + 1] = d[q * 2];
                d[q * 2 + 1].x = (s16)(d[q * 2].x + 6);
            }
            /* half a section long */
            d[2].x = (s16)asr16((s16)(d[0].x + d[2].x), 1); d[2].y = (s16)asr16((s16)(d[0].y + d[2].y), 1); d[2].z = (s16)asr16((s16)(d[0].z + d[2].z), 1);
            d[3].x = (s16)(d[2].x + 6); d[3].y = d[2].y; d[3].z = d[2].z;
            for (q = 0; q < 4; q++) eng_project(&d[q]);
            quad(&d[0], &d[2], &d[3], &d[1], 2, 0);
        }
        if (tun) col = (u8)(1 + ((sa >> 1) & 1));
        else { col = 3; if (sa & 1) col = 2; }
        quad(&a[0], &a[2], &b[2], &b[0], col, 1);                     /* left wall */
        quad(&b[1], &b[3], &a[3], &a[1], col, 1);                     /* right wall */
        if (tun) quad(&a[3], &b[3], &b[2], &a[2], 1, 1);              /* roof */
        draw_cars(sa, sb);
        if (girl_on && ((sa <= sb && girl_sec >= sa && girl_sec < sb) || (sa > sb && (girl_sec >= sa || girl_sec < sb)))) {
            s32 x, z;
            s16 y;
            track_pt(girl_sec, girl_al, 0, &x, &z, &y);
            eng_sort = 1;
            if ((cd_t >> 3) & 1) draw_model(M_GIRLA, x, y, z, (u16)(TH[girl_sec] + 32768U), 0);
            else draw_model(M_GIRLB, x, y, z, (u16)(TH[girl_sec] + 32768U), 0);
            eng_sort = 0;
        }
        for (k = sa; k != sb; k = secn((u16)(k + 1))) draw_scenery(k, 1);
    }
}

/* far landmarks, fixed bearings from the camera: the tower and the island */
static void draw_landmarks(void) {
    s16 r[9];
    const MODEL *md;
    rot_yaw(r, cam_yaw);
    md = &models[M_TOWER];
    eng_model((const EMV *)&mvert[md->v0], md->nv, (const EMF *)&mface[md->f0], md->nf,
              cam_x - 2600, (s16)(cam_y - 70), cam_z + 2900, r, 0);
    md = &models[M_ISLAND];
    eng_model((const EMV *)&mvert[md->v0], md->nv, (const EMF *)&mface[md->f0], md->nf,
              cam_x + 2800, (s16)(cam_y - 60), cam_z + 2600, r, 0);
}

/* ---- the track strip: every car's place on this lap, one sprite each --------------
   Sprites 24..31, after the 24 of the player's car.  Row 15 holds the line, 144 px
   from x 8 to 151 (start/finish at the right end).  The player's marker is sprite 24,
   so it sits on top of any rival it overlaps. */
#define MK_SPR   24
#define MK_X0    8
#define MK_W     144
#define MK_Y     (15 * 8)
#define MK_K     ((u16)(((u32)MK_W << 16) / ((u32)NSEC << 8)))   /* px per (sec<<8), Q16 */

static u8 strip_on;

static void strip_present(void) {
    u8 i, *q;
    CAR *c;
    for (i = 0; i < NCARS; i++) {
        q = SPR_RAM + (u16)(MK_SPR + i) * 4;
        if (!strip_on) { q[1] = 0; continue; }
        c = &car[i];
        {
            u32 at;
            u16 x;
            at = ((u32)c->sec << 8) + (u32)(c->aq >> 8);
            x = (u16)((at * (u32)MK_K) >> 16);
            if (x > MK_W - 1) x = MK_W - 1;
            q[0] = (u8)(UI_BASE + T_MRIV);
            if (i == 0) q[0] = (u8)(UI_BASE + T_MPLR);
            q[1] = 0x18;
            q[2] = (u8)(MK_X0 + x - 2U);          /* both markers centre on tile column 2 */
            q[3] = (u8)MK_Y;
        }
        SPR_COL[MK_SPR + i] = 0;
    }
}

static void sprites_present(void) {
    u8 i, r, c;
    s16 x, y;
    u16 t;
    u8 *q;
    t = SPR_A;
    if (sbank) t = SPR_B;
    for (i = 0; i < SPR_TW * SPR_TH; i++) {
        q = SPR_RAM + (u16)i * 4;
        r = (u8)(i / 6U); c = (u8)(i - r * 6U);
        x = (s16)(spr_x + (s16)(c << 3)); y = (s16)(spr_y + (s16)(r << 3));
        if (!spr_on || x <= -8 || x >= VP_W || y <= -8 || y >= VP_H) { q[1] = 0; continue; }
        q[0] = (u8)(t + i);
        q[1] = (u8)(0x18 | (u8)((u16)(t + i) >> 8));
        q[2] = (u8)x; q[3] = (u8)y;
        SPR_COL[i] = 0;
    }
    if (spr_on) sbank = (u8)(sbank ^ 1);
}

/* ---- the cockpit dash: two dials, drawn as polygons into the view ------------------- */
#define DIAL_R   8
static s16 dial_y;                  /* centre row of the dials: 71 cockpit, 68 chase */
static VX dv[16];
static VX *dp[16];

/* a point on a dial: frac 0..256 along the 270-degree sweep, r pixels out */
static void dial_pt(VX *v, s16 cx, u16 frac, s16 r) {
    u16 a;
    a = (u16)(40960U - (u16)(((u32)frac * 49152UL) >> 8));      /* 225 deg down to -45 */
    v->sx = (s16)(cx * 4 + (s16)sar32(mul(icos(a), (s16)(r * 4)), 14));
    v->sy = (s16)(dial_y * 4 - (s16)sar32(mul(isin(a), (s16)(r * 4)), 14));
    v->z = 100;
}

static void dial(s16 cx, u16 frac, u8 red) {
    u8 i;
    u16 f;
    /* face: a 12-sided white disc on a dark rim */
    for (i = 0; i < 12; i++) {
        u16 a;
        a = (u16)((u16)i * 5461U);
        dv[i].sx = (s16)(cx * 4 + (s16)sar32(mul(icos(a), (DIAL_R + 2) * 4), 14));
        dv[i].sy = (s16)(dial_y * 4 - (s16)sar32(mul(isin(a), (DIAL_R + 2) * 4), 14));
        dv[i].z = 100; dp[i] = &dv[i];
    }
    eng_poly(dp, 12, 1, 0);
    for (i = 0; i < 12; i++) {
        u16 a;
        a = (u16)((u16)i * 5461U);
        dv[i].sx = (s16)(cx * 4 + (s16)sar32(mul(icos(a), DIAL_R * 4), 14));
        dv[i].sy = (s16)(dial_y * 4 - (s16)sar32(mul(isin(a), DIAL_R * 4), 14));
    }
    eng_poly(dp, 12, 2, 0);
    /* the redline: a red band round the top end of the tacho */
    if (red) {
        dial_pt(&dv[0], cx, 214, DIAL_R); dial_pt(&dv[1], cx, 256, DIAL_R);
        dial_pt(&dv[2], cx, 256, DIAL_R - 3); dial_pt(&dv[3], cx, 214, DIAL_R - 3);
        dp[0] = &dv[0]; dp[1] = &dv[1]; dp[2] = &dv[2]; dp[3] = &dv[3];
        eng_poly(dp, 4, 3, 0);
    }
    /* ticks */
    for (f = 0; f <= 256; f = (u16)(f + 32U)) {
        dial_pt(&dv[0], cx, f, DIAL_R - 1);
        eng_span((u8)(dv[0].sy >> 2), (s16)(dv[0].sx >> 2), (s16)(dv[0].sx >> 2), 1);
    }
    /* the needle: a thin red triangle from the hub */
    if (frac > 256) frac = 256;
    dial_pt(&dv[0], cx, frac, DIAL_R - 1);
    dial_pt(&dv[1], cx, (u16)(frac + 91U), 2);          /* 91 = 96 degrees round the sweep */
    dial_pt(&dv[2], cx, (u16)(frac - 91U), 2);
    dp[0] = &dv[0]; dp[1] = &dv[1]; dp[2] = &dv[2];
    eng_poly(dp, 3, 3, 0);
    eng_span((u8)dial_y, (s16)(cx - 1), (s16)(cx + 1), 1);           /* the hub */
}

static void draw_dash(void) {
    u8 y;
    u16 kmh;
    /* the bonnet, then the dash panel across the bottom */
    for (y = 58; y < 63; y++) eng_span(y, (s16)(36 - (s16)(y - 58) * 2), (s16)(123 + (s16)(y - 58) * 2), 3);
    for (y = 62; y < VP_H; y++) eng_span(y, 0, VP_W - 1, 1);
    eng_span(62, 0, VP_W - 1, 2);
    kmh = (u16)(((u32)car[0].sp * 69UL) >> 11);
    dial_y = 71;
    dial(52, (u16)((u32)kmh * 256UL / 240UL), 0);                  /* speedo: 0-240 */
    dial(108, rpm, 1);                                             /* tacho, red at the top */
}

/* ---- the select screens ------------------------------------------------------------------ */
/* the track map: a 2x2 pen walked along each section (Bresenham, no division) */
static void map_line(s16 x0, s16 y0, s16 x1, s16 y1, u8 col) {
    s16 dx, dy, sx, sy, err, e2;
    dx = x1 - x0; sx = 1; if (dx < 0) { dx = (s16)(0 - dx); sx = -1; }
    dy = y1 - y0; sy = 1; if (dy < 0) { dy = (s16)(0 - dy); sy = -1; }
    dy = (s16)(0 - dy);
    err = (s16)(dx + dy);
    while (1) {
        eng_span((u8)y0, x0, (s16)(x0 + 1), col);
        if (y0 + 1 < VP_H) eng_span((u8)(y0 + 1), x0, (s16)(x0 + 1), col);
        if (x0 == x1 && y0 == y1) break;
        e2 = (s16)(err * 2);
        if (e2 >= dy) { err = (s16)(err + dy); x0 = (s16)(x0 + sx); }
        if (e2 <= dx) { err = (s16)(err + dx); y0 = (s16)(y0 + sy); }
    }
}

static void render_map(void) {
    u8 y;
    u16 s, t;
    eng_begin();
    for (y = 0; y < VP_H; y++) eng_span(y, 0, VP_W - 1, 1);
    for (s = 0; s < NSEC; s++) {
        t = secn((u16)(s + 1));
        map_line(MAPX[s], MAPY[s], MAPX[t], MAPY[t], 2);
    }
    /* start/finish, then a car lapping it */
    for (y = 0; y < 6; y++) eng_span((u8)(MAPY[0] - 2 + y), (s16)(MAPX[0] - 1), (s16)MAPX[0], 3);
    s = (u16)((map_t >> 1) % NSEC);
    for (y = 0; y < 4; y++) eng_span((u8)(MAPY[s] - 1 + y), (s16)(MAPX[s] - 1), (s16)(MAPX[s] + 2), 3);
    spr_on = 0;
}

/* the showroom: the detailed car turning on a white turntable */
static void render_show(void) {
    u8 i;
    VX tv[12];
    VX *tp[12];
    cm[0] = 16384; cm[1] = 0; cm[2] = 0;
    cm[3] = 0; cm[4] = 16384; cm[5] = 0;
    cm[6] = 0; cm[7] = 0; cm[8] = 16384;
    cam_x = 0; cam_y = 40; cam_z = -150;
    eng_begin();
    eng_clear();
    for (i = 0; i < 12; i++) {
        u16 a;
        a = (u16)((u16)i * 5461U);
        eng_xform(&tv[i], (s32)sar32(mul(icos(a), 78), 14), 0, (s32)sar32(mul(isin(a), 78), 14));
        tp[i] = &tv[i];
    }
    eng_poly(tp, 12, 2, 0);
    eng_sort = 1;
    draw_model(M_SHOW, 0, 1, 0, show_h, 0);
    eng_sort = 0;
    spr_on = 0;
}

static void render(void) {
    CAR *p;
    s32 px, pz;
    p = &car[0];
    rivals_place();
    px = sar32(p->x, 8); pz = sar32(p->z, 8);
    if (view == 0) {
        cs = isin(cam_yaw); cc = icos(cam_yaw);
        cam_x = px - sar32(mul(cs, CAMD), 14);
        cam_z = pz - sar32(mul(cc, CAMD), 14);
        cam_y = (s16)(p->y + CAMH);
    } else {
        cs = isin(p->h); cc = icos(p->h);
        cam_x = px + sar32(mul(cs, 12), 14);
        cam_z = pz + sar32(mul(cc, 12), 14);
        cam_y = (s16)(p->y + 26);
    }
    cm[0] = cc; cm[1] = 0; cm[2] = (s16)(0 - cs);
    cm[3] = 0; cm[4] = 16384; cm[5] = 0;
    cm[6] = cs; cm[7] = 0; cm[8] = cc;
    eng_begin();
    eng_clear();
    draw_landmarks();
    if (pl_life) {
        eng_sort = 1;
        draw_model(M_PLANE, plx, ply, plz, plh, 0);
        eng_sort = 0;
        draw_model(M_BANNER, plx, ply, plz, plh, 0);
    }
    draw_track();
    if (!(TFLAG[car[0].sec] & FL_TUNNEL) && h_mode != 2) {
        eng_sort = 1;
        if ((tick >> 1) & 1) draw_model(M_HELIA, hx, hy, hz, hh, 0);
        else draw_model(M_HELIB, hx, hy, hz, hh, 0);
        eng_sort = 0;
    }
    spr_on = 0;
    if (view == 0) {
        VX c;
        xf(&c, px, (s16)(p->y + 14), pz);
        if (c.z >= NEAR_Z) {
            u8 cmp[2];
            spr_x = (s16)((c.sx >> 2) - SPR_TW * 4);
            spr_y = (s16)((c.sy >> 2) - SPR_TH * 4);
            if (sbank) eng_target_sprite(SPR_B, SPR_TW, SPR_TH, spr_x, spr_y);
            else eng_target_sprite(SPR_A, SPR_TW, SPR_TH, spr_x, spr_y);
            eng_clear_target();
            cmp[0] = 3; cmp[1] = 1;
            eng_sort = 1;
            draw_model(M_PCAR, px, p->y, pz, p->h, cmp);
            eng_sort = 0;
            eng_target_main();
            spr_on = 1;
        }
        if (state != ST_TITLE) {
            /* chase view: the same two dials, out in the bottom corners clear of
               the car, with no panel behind them */
            u16 kmh;
            kmh = (u16)(((u32)p->sp * 69UL) >> 11);
            dial_y = 68;
            dial(13, (u16)((u32)kmh * 256UL / 240UL), 0);
            dial(146, rpm, 1);
        }
    } else draw_dash();
}

/* ---- HUD -------------------------------------------------------------------------------- */
static void hud_static(void) {
    u8 x;
    u16 *m;
    m = MAP1 + 10 * 32;
    for (x = 0; x < 20; x++) m[x] = (u16)((UI_BASE + T_RULE) | (PAL_HUD << 9));
    for (x = 11; x < 19; x++) row_clear(x);
}

static void hud(void) {
    char b[24], n[8];
    CAR *p;
    u8 i, bars;
    p = &car[0];
    if (state == ST_TITLE) { strip_on = 0; return; }
    /* position and lap */
    put_num(n, p->place, 1);
    put_text(1, 11, "POS", PAL_HUD); put_text(5, 11, n, PAL_HUDY); put_text(6, 11, "/8", PAL_HUD);
    {
        u8 l;
        l = p->lap;
        if (l < 1) l = 1;
        if (l > LAPS) l = LAPS;
        put_num(n, l, 1);
        put_text(11, 11, "LAP", PAL_HUD); put_text(15, 11, n, PAL_HUDY); put_text(16, 11, "/3", PAL_HUD);
    }
    fmt_time(b, race_fr);
    put_text(1, 12, "TIME", PAL_HUD); put_text(6, 12, b, PAL_HUD);
    fmt_time(b, best_lap);
    put_text(1, 13, "BEST", PAL_HUD);
    if (best_lap) put_text(6, 13, b, PAL_HUD); else put_text(6, 13, "-:--.-", PAL_HUD);
    /* speed and gear; in the cockpit the dials carry speed and revs, so the
       text speed goes, and the bar only stays on the grid as the launch guide */
    put_text(1, 14, "         ", PAL_HUD);
    b[0] = 'G'; b[1] = (char)('0' + gear); b[2] = ' ';
    b[3] = 'A'; if (trans) b[3] = 'M';
    b[4] = 0;
    put_text(12, 14, b, PAL_HUDY);
    /* tacho: green to the launch window, red at the top */
    bars = (u8)((u16)rpm * 18U >> 8);
    strip_on = 0;
    if (state != ST_GRID) {
        u16 *m;
        m = MAP1 + 15 * 32;
        m[0] = (u16)(UI_BASE + T_BLANK) | ((u16)PAL_HUD << 9);
        for (i = 1; i < 18; i++) m[i] = (u16)((UI_BASE + T_TRACK) | ((u16)PAL_HUD << 9));
        m[18] = (u16)((UI_BASE + T_TEND) | ((u16)PAL_HUD << 9));
        m[19] = (u16)(UI_BASE + T_BLANK) | ((u16)PAL_HUD << 9);
        strip_on = 1;
    } else {
        u16 *m;
        m = MAP1 + 15 * 32 + 1;
        for (i = 0; i < 18; i++) {
            u16 t;
            u8 pal;
            t = T_BAR0; pal = PAL_HUD;
            if (i < bars) {
                t = T_BAR1; pal = PAL_HUDG;
                if (i >= 14) { t = T_BAR2; pal = PAL_HUD; }
            }
            m[i] = (u16)((UI_BASE + t) | ((u16)pal << 9));
        }
    }
    /* message line */
    if (msg_t) put_centre(16, msg, PAL_HUDY);
    else row_clear(16);
    put_num(n, fps, 2);
    put_text(13, 17, "FPS", PAL_HUD); put_text(17, 17, n, PAL_HUD);
    /* profiler: vblanks out of the last 60 spent drawing (R) and in the
       physics catch-up (P). The rest is waiting for the next vblank. */
    put_text(1, 17, "R", PAL_HUD); put_num(n, r_show, 2); put_text(2, 17, n, PAL_HUD);
    put_text(5, 17, "P", PAL_HUD); put_num(n, p_show, 2); put_text(6, 17, n, PAL_HUD);
    put_text(8, 17, DRAW_NAME[eng_mode], PAL_HUD);
}

static void track_text(void) {
    u8 y;
    char n[8];
    for (y = 11; y < 19; y++) row_clear(y);
    put_centre(11, "SELECT TRACK", PAL_HUDY);
    put_centre(13, "< UNNAMED ROAD >", PAL_HUD);
    put_centre(14, "COURSE NO.1", PAL_HUD);
    put_centre(15, "1.92 KM   3 LAPS", PAL_HUD);
    if (best_race) {
        fmt_time(n, best_race);
        put_text(4, 16, "BEST", PAL_HUD); put_text(9, 16, n, PAL_HUD);
    }
    put_centre(17, "A OK  B BACK", PAL_HUDY);
}

static void show_text(void) {
    u8 y;
    for (y = 11; y < 19; y++) row_clear(y);
    put_centre(11, "KNS GPR GT", PAL_HUDY);
    put_centre(12, "5 SPEED  200 KM/H", PAL_HUD);
    put_centre(14, "GEARBOX", PAL_HUD);
    if (trans) put_centre(15, "<  MANUAL  >", PAL_HUDY);
    else put_centre(15, "<   AUTO   >", PAL_HUDY);
    if (trans) put_centre(16, "UP/DOWN TO SHIFT", PAL_HUD);
    put_centre(17, "A RACE  B BACK", PAL_HUDY);
}

static void title_text(void) {
    u8 y;
    char n[8];
    for (y = 11; y < 19; y++) row_clear(y);
    put_centre(11, "KNS : GPR", PAL_HUDY);
    put_centre(12, "GENERIC POLYGON", PAL_HUD);
    put_centre(13, "RACER", PAL_HUD);
    put_centre(15, "A GAS  B BRAKE/DRIFT", PAL_HUD);
    put_centre(16, "OPTION  CHANGE VIEW", PAL_HUD);
    if (best_race) {
        fmt_time(n, best_race);
        put_text(4, 17, "BEST", PAL_HUD); put_text(9, 17, n, PAL_HUD);
    }
    put_centre(18, "PRESS A", PAL_HUDY);
}

/* ---- states ---------------------------------------------------------------------------------- */
static void start_grid(void) {
    grid();
    state = ST_GRID; cd_t = 0; lamps = 0; rev = 0; launch = 0; launch_t = 0; gear = 1; shift_t = 0;
    race_fr = 0; lap_fr = 0; best_lap = 0; msg_t = 0; view = 0;
    autopilot = 0;
    hud_static();
}

static void grid_frame(u8 pad) {
    u8 k;
    /* rev: A raises it, it falls back by itself */
    if (pad & J_A) { if (rev < 249) rev = (u8)(rev + 6); else rev = 255; }
    else { if (rev > 4) rev = (u8)(rev - 4); else rev = 0; }
    rpm = (u8)(50U + (u16)((u16)rev * 205U >> 8));
    cd_t++;
    /* the grid girl walks down the middle of the grid, past you, then off */
    girl_on = (u8)(cd_t < 300);
    if (girl_on) {
        s16 off;
        off = (s16)(300 - (s16)((u16)(cd_t * 7U) / 5U));
        track_walk(car[0].sec, (s16)(car[0].aq >> 8), off, &girl_sec, &girl_al);
    }
    k = 0;
    if (cd_t >= 270) k = 1;
    if (cd_t >= 310) k = 2;
    if (cd_t >= 350) k = 3;
    if (cd_t >= 390) k = 4;
    if (cd_t >= 430) k = 5;
    if (k != lamps) { lamps = k; sfx(SFX_BEEP); }
    if (cd_t >= 460) {
        girl_on = 0;
        /* GO: how good was the launch? */
        state = ST_RACE; lamps = 0;
        sfx(SFX_GO);
        if (rev >= 150 && rev <= 205) { launch = 1; car[0].sp = 900; msg = "GREAT START"; }
        else if (rev > 205) { launch = 2; launch_t = 70; msg = "WHEELSPIN"; }
        else { launch = 3; launch_t = 50; msg = "BOGGED DOWN"; }
        msg_t = 90;
    }
}

static void race_frame(u8 pad, u8 press) {
    u8 k;
    player_frame(pad, press);
    for (k = 1; k < NCARS; k++) rival_frame(&car[k], k);
    collide();
    if ((tick & 3) == 0 || car[0].lap > LAPS) race_order();
    if (!car[0].done) race_fr++;
    if (msg_t) msg_t--;
}

void main(void) {
    u8 pad, prev, press, vb, now, el, i, lap_seen;
    const char *fc;
    u16 k;
    static const u16 sky0[6] = { 0x0E95, 0x0FB8, 0x0B84, 0x0494, 0x0383, 0x0272 };
    static const u16 c1[6]   = { 0x0666, 0x0666, 0x0777, 0x0666, 0x0555, 0x0444 };
    static const u16 c3[6]   = { 0x044D, 0x044D, 0x055D, 0x033D, 0x022D, 0x002C };
    InitNGPC();
    SysSetSystemFont();
    ClearScreen(SCR_1_PLANE);
    ClearScreen(SCR_2_PLANE);
    /* tiles, palettes, the backdrop plane */
    InstallTileSetAt((const unsigned short (*)[8])ui_tiles, (u16)(N_UI * 8), UI_BASE);
    for (k = 0; k < 8; k++) TRAM[k] = 0;
    for (i = 0; i < 6; i++) {
        u16 *q;
        q = PAL1 + (u16)i * 4;
        q[0] = sky0[i]; q[1] = c1[i]; q[2] = 0x0DDD; q[3] = c3[i];
        q = PAL2 + (u16)i * 4;
        q[0] = sky0[i]; q[1] = sky0[i]; q[2] = sky0[i]; q[3] = sky0[i];
    }
    {
        u16 *q;
        q = PAL1 + PAL_HUD * 4;  q[0] = 0x0211; q[1] = 0x0211; q[2] = 0x0EEE; q[3] = 0x003E;
        q = PAL1 + PAL_HUDY * 4; q[0] = 0x0211; q[1] = 0x0211; q[2] = 0x00EF; q[3] = 0x003E;
        q = PAL1 + PAL_HUDG * 4; q[0] = 0x0211; q[1] = 0x0211; q[2] = 0x00E2; q[3] = 0x003E;
        q = SPR_PAL;             q[0] = 0;      q[1] = 0x0222; q[2] = 0x0FFF; q[3] = 0x002E;
    }
    R_BGPAL = sky0[1];
    R_BGCTL = 0x80;
    for (i = 0; i < 32; i++)
        for (k = 0; k < 32; k++) {
            if (i < VP_TH) MAP2[(u16)i * 32 + k] = (u16)((UI_BASE + T_SOLID) | ((u16)row_pal[i] << 9));
            else MAP2[(u16)i * 32 + k] = 0;
        }
    fc = FONT_CHARS;
    k = 0;
    for (i = 0; fc[i]; i++) if (fc[i] == ' ') k = i;
    for (i = 0; i < 64; i++) char_tile[i] = (u8)k;
    for (i = 0; fc[i]; i++) char_tile[((u8)fc[i] - 32) & 63] = i;
    sound_init();
    eng_hz = 32; eng_f = F_LEN;
    eng_init(FB_A, FB_B, row_pal, 0);
    /* every value set here: no initialised data on this hardware */
    best_lap = 0; best_race = 0; view = 0; sbank = 0; spr_on = 0; msg_t = 0; wall_t = 0;
    fps = 0; frames = 0; vb_acc = 0; title_t = 0; msg = ""; rpm = 0; lamps = 0;
    girl_on = 0; strip_on = 0; show_h = 0; map_t = 0; attract_t = 0; tick = 0; pl_t = 600; pl_life = 0; gear = 1; trans = 0; shift_t = 0;
    grid();
    state = ST_TITLE; autopilot = 1;
    for (i = 0; i < NCARS; i++) car[i].delay = 0;
    hud_static();
    title_text();
    prev = 0; lap_seen = 0;
    vb = VBCounter;
    while (1) {
        u8 t0;
        t0 = VBCounter;
        if (state == ST_TRACK) render_map();
        else if (state == ST_SHOW) render_show();
        else render();
        r_acc = (u8)(r_acc + (u8)(VBCounter - t0));
        while (VBCounter == vb) ;
        now = VBCounter;
        eng_present();
        sprites_present();
        strip_present();
        sound_frame();
        el = (u8)(now - vb);
        vb = now;
        if (el > 30) el = 30;              /* a slow frame must not slow the race */
        frames++; vb_acc = (u8)(vb_acc + el);
        if (vb_acc >= 60) {
            fps = frames; frames = 0; vb_acc = (u8)(vb_acc - 60);
            r_show = r_acc; p_show = p_acc; r_acc = 0; p_acc = 0;
        }
        pad = JOYPAD;
        press = (u8)(pad & (u8)~prev);
        prev = pad;
        if (state == ST_TITLE) {
            for (i = 0; i < el; i++) {
                sky_frame();
                player_frame(0, 0);
                for (k = 1; k < NCARS; k++) rival_frame(&car[k], (u8)k);
                {
                    s16 d;
                    d = (s16)(car[0].v - cam_yaw);
                    cam_yaw = (u16)(cam_yaw + (u16)asr16(d, 3));
                }
            }
            /* attract: the demo race swaps between chase and cockpit, and starts
               again from the grid once the leader is home */
            attract_t = (u16)(attract_t + el);
            if (attract_t >= 540) { attract_t = 0; view = (u8)(view ^ 1); }
            if (car[0].lap > LAPS) { grid(); for (k = 0; k < NCARS; k++) car[k].delay = 0; }
            engine_note(0);
            if (press & J_A) { sfx(SFX_MOVE); state = ST_TRACK; view = 0; map_t = 0; track_text(); }
            continue;
        }
        if (state == ST_TRACK || state == ST_SHOW) {
            map_t = (u16)(map_t + el);
            show_h = (u16)(show_h + (u16)el * 150U);
            engine_note(0);
            if (state == ST_TRACK) {
                if (press & J_A) { sfx(SFX_MOVE); state = ST_SHOW; show_text(); }
                else if (press & J_B) { sfx(SFX_MOVE); state = ST_TITLE; attract_t = 0; title_text(); }
                else if (press & (J_LEFT | J_RIGHT)) sfx(SFX_BUMP);          /* one track, for now */
            } else {
                if (press & (J_UP | J_DOWN | J_LEFT | J_RIGHT)) { trans = (u8)(trans ^ 1); sfx(SFX_MOVE); show_text(); }
                if (press & J_A) { sfx(SFX_GO); start_grid(); lap_seen = 0; }
                else if (press & J_B) { sfx(SFX_MOVE); state = ST_TRACK; track_text(); }
            }
            continue;
        }
        if (press & J_OPTION) {
            /* B + Option: cycle the draw mode (profiling); Option alone: change view */
            if (pad & J_B) { eng_mode = (u8)((eng_mode + 1) & 3); sfx(SFX_MOVE); }
            else { view = (u8)(view ^ 1); sfx(SFX_MOVE); }
        }
        t0 = VBCounter;
        for (i = 0; i < el; i++) {
            sky_frame();
            if (state == ST_GRID) grid_frame(pad);
            else if (state == ST_RACE || state == ST_DONE) race_frame(pad, press);
            press = 0;
            {
                s16 d;
                d = (s16)(car[0].v - cam_yaw);
                cam_yaw = (u16)(cam_yaw + (u16)asr16(d, 3));
            }
        }
        p_acc = (u8)(p_acc + (u8)(VBCounter - t0));
        /* lap times */
        if (state == ST_RACE && car[0].lap != lap_seen) {
            if (car[0].lap > lap_seen && car[0].lap >= 2) {
                u32 t;
                t = race_fr - lap_fr;
                if (best_lap == 0 || t < best_lap) best_lap = t;
                lap_fr = race_fr;
                if (car[0].lap == LAPS) { msg = "FINAL LAP"; msg_t = 90; }
                sfx(SFX_LAP);
            }
            if (car[0].lap == 1 && lap_seen == 0) lap_fr = race_fr;
            lap_seen = car[0].lap;
        }
        if (state == ST_RACE && car[0].done) {
            state = ST_DONE;
            {
                static const char * const places[8] = { "1ST PLACE!", "2ND PLACE", "3RD PLACE", "4TH PLACE",
                                                  "5TH PLACE", "6TH PLACE", "7TH PLACE", "8TH PLACE" };
                msg = places[(car[0].place - 1) & 7];
            }
            msg_t = 600;
        }
        if (state == ST_DONE && (press & J_A)) {
            state = ST_TITLE; autopilot = 1; grid(); attract_t = 0; view = 0;
            for (i = 0; i < NCARS; i++) car[i].delay = 0;
            hud_static(); title_text();
            continue;
        }
        engine_note(rpm);
        hud();
    }
}
