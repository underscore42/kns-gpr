/* sim-only: appended to main.c */
u8 dbg_state(void) { return state; }
u8 dbg_fps(void) { return fps; }
void dbg_line(char *b) {
    CAR *p = &car[0];
    sprintf(b, "st%u view%u lap%u pos%u sec%3u lat%4d sp%5u(%3ukmh) drift%u gear%u rev%3u rpm%3u launch%u lamps%u race_fr%lu polys%u spans%u | rival1 sec%u lap%u",
            state, view, p->lap, p->place, p->sec, p->lat, p->sp, (unsigned)((p->sp * 69U) >> 11), p->drift, gear, rev, rpm, launch, lamps,
            (unsigned long)race_fr, st_poly, st_span, car[1].sec, car[1].lap);
}
void dbg_auto(int on) { autopilot = (u8)on; }
void dbg_view(int v) { view = (u8)v; }
u8 dbg_gear(void) { return gear; }
void dbg_trans(int t) { trans = (u8)t; }
void dbg_secs(void) { int i; printf("secs:"); for (i = 0; i < NCARS; i++) printf(" %u/%u", car[i].lap, car[i].sec); printf("\n"); }
u8 dbg_hmode(void){ return h_mode; } u16 dbg_sec(void){ return car[0].sec; } u8 dbg_lap(void){ return car[0].lap; }
/* profile one frame's render() in each draw mode, from the same game state */
extern long long sim_cycles;
void dbg_profile(void) {
    u8 m, save;
    long long c;
    if (state != ST_RACE) return;
    save = eng_mode;
    printf("PROF sec%3u view%u", car[0].sec, view);
    for (m = 0; m < 4; m++) {
        eng_mode = m;
        c = sim_cycles;
        render();
        printf(" m%u %7lld p%3u s%4u", m, sim_cycles - c, st_poly, st_span);
    }
    printf("\n");
    eng_mode = save;
}
