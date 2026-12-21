/* KNS Drift Racer scenario: PLAN="frames:buttons;..." (A B U D L R O), AUTO=1 for the autopilot,
   EVERY=n renders every n vblanks, LOGN=n logs every n. */
#include "shim/library.h"
#include <string.h>
extern void dbg_line(char *b); extern u8 dbg_state(void); extern u8 dbg_fps(void); extern void dbg_secs(void);
extern u8 dbg_hmode(void); extern u16 dbg_sec(void); extern u8 dbg_lap(void);
extern void dbg_auto(int on); extern void dbg_view(int v); extern void dbg_trans(int t);
int scenario_end = 200000;
extern u8 eng_mode; extern void dbg_profile(void);
static int plan_f[256], plan_b[256], nplan, plan_i, plan_t0, inited;
static int env(const char *n, int d) { const char *e = getenv(n); return e ? atoi(e) : d; }
static void init(void) {
    char b[4096], *t, *u;
    if (inited) return;
    inited = 1;
    if (getenv("PLAN")) { strcpy(b, getenv("PLAN"));
        for (t = strtok_r(b, ";", &u); t; t = strtok_r(0, ";", &u)) { char bb[16] = ""; int k = 0; sscanf(t, "%d:%15s", &plan_f[nplan], bb);
            for (; bb[k]; k++) plan_b[nplan] |= bb[k]=='A'?J_A:bb[k]=='B'?J_B:bb[k]=='U'?J_UP:bb[k]=='D'?J_DOWN:bb[k]=='L'?J_LEFT:bb[k]=='R'?J_RIGHT:bb[k]=='O'?J_OPTION:0;
            nplan++; } }
}
int scenario_frame(int vb) {
    int e = env("EVERY", 0); const char *at = getenv("AT");
    init();
    if (at) { char b[512], *t, *u; strcpy(b, at); for (t = strtok_r(b, ",", &u); t; t = strtok_r(0, ",", &u)) if (atoi(t) == vb) return 1; }
    return e && vb % e == 0;
}
void scenario_tick(int vb) {
    char b[512];
    init();
    if (getenv("DRAWMODE")) eng_mode = (u8)env("DRAWMODE", 0);
    if (env("AUTO", 0) && (vb == 40 || (dbg_state() >= 1 && dbg_state() <= 3))) dbg_auto(1);
    if (vb == 20 && env("MANUAL", 0)) dbg_trans(1);
    if (env("PROF", 0) && vb % env("PROF", 0) == 0) dbg_profile();
    if (vb % env("LOGN", 120) == 0) { dbg_line(b); printf("vb %5d fps %2u heli %u sec %3u lap %u %s\n", vb, dbg_fps(), dbg_hmode(), dbg_sec(), dbg_lap(), b); if (env("SECS", 0)) dbg_secs(); }
}
int script_pad(int vb) {
    int f;
    init();
    if (vb < 30) return 0;
    if (vb < 34) return env("TITLE", 0) ? 0 : J_A;
    f = vb - 34;
    while (plan_i < nplan && f - plan_t0 >= plan_f[plan_i]) { plan_t0 += plan_f[plan_i]; plan_i++; }
    if (plan_i >= nplan) { if (scenario_end > vb + 1) scenario_end = vb + 1; return 0; }
    return plan_b[plan_i];
}
