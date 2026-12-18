/* sound.c - KNS : Drift Racer sound.
 *
 * The table is const: the startup never copies initialised data into RAM,
 * so a non-const table would be all zeros and silent (the lesson of
 * December 2026).  Channels 1 and 2 only, like the games proven on hardware.
 *
 * Channel 1: the engine drone, six pitches (ids 1-6), each a short buzzing
 * warble, re-triggered every 10 frames at the pitch for the current rpm.
 * Channel 2: effects (ids 7-14).
 *
 * PlaySound() is one mailbox read once a frame, so sound_frame() sends one
 * request a frame: a waiting effect first, otherwise the drone if it's due.
 */
#include "sound.h"

static const SOUNDEFFECT game_sounds[N_SFX] = {
 /*        Ch Len Rpt  Tone   Step  TSpd OWB  TLo    THi   Vol VS VSpd OWB VLo VHi */
 /* 1 DRONE0 */ { 1, 12, 0, 0x0300,0x0010,1,1, 0x02F0,0x0320,  9,1,2,0,0,15 },
 /* 2 DRONE1 */ { 1, 12, 0, 0x0280,0x0010,1,1, 0x0270,0x02A0,  9,1,2,0,0,15 },
 /* 3 DRONE2 */ { 1, 12, 0, 0x0210,0x0010,1,1, 0x0200,0x0230, 10,1,2,0,0,15 },
 /* 4 DRONE3 */ { 1, 12, 0, 0x01B0,0x0010,1,1, 0x01A0,0x01D0, 10,1,2,0,0,15 },
 /* 5 DRONE4 */ { 1, 12, 0, 0x0160,0x0010,1,1, 0x0150,0x0180, 11,1,2,0,0,15 },
 /* 6 DRONE5 */ { 1, 12, 0, 0x0120,0x0010,1,1, 0x0110,0x0140, 11,1,2,0,0,15 },
 /* 7 BEEP   */ { 2,  8, 0, 0x0180,0x0001,8,0, 0x0180,0x0190, 13,2,2,0,0,15 },
 /* 8 GO     */ { 2, 18, 0, 0x00C0,0x0001,8,0, 0x00C0,0x00D0, 15,1,2,0,0,15 },
 /* 9 SCREECH*/ { 2, 14, 0, 0x0040,0x0008,1,1, 0x0038,0x0050, 12,1,2,0,0,15 },
 /*10 BUMP   */ { 2,  6, 0, 0x0300,0x0080,1,0, 0x0300,0x0400, 14,3,1,0,0,15 },
 /*11 WALL   */ { 2,  6, 0, 0x0280,0x0040,1,1, 0x0260,0x02C0, 12,3,1,0,0,15 },
 /*12 LAP    */ { 2, 10, 0, 0x0090,0x0010,2,1, 0x0080,0x00A0, 14,1,2,0,0,15 },
 /*13 FINISH */ { 2, 28, 0, 0x00A0,0x0008,2,1, 0x0070,0x00C0, 15,1,2,1,6,15 },
 /*14 MOVE   */ { 2,  3, 0, 0x0180,0x0040,1,0, 0x0180,0x0200,  9,4,1,0,0,15 }
};

/* which effect wins a frame: bigger = more important */
static const u8 prio[N_SFX + 1] = { 0, 0,0,0,0,0,0, 6, 8, 3, 5, 2, 7, 9, 1 };

static u8 pending, drone_id, drone_t, drone_on;

void sound_init(void) {
    InstallSoundDriver();
    InstallSounds(game_sounds, N_SFX);
    pending = 0; drone_id = 1; drone_t = 0; drone_on = 0;
}

void sfx(u8 id) {
    if (id < SFX_BEEP || id > N_SFX) return;
    if (pending == 0 || prio[id] >= prio[pending]) pending = id;
}

void engine_note(u8 rpm) {
    u8 id;
    if (rpm == 0) { drone_on = 0; return; }
    drone_on = 1;
    id = (u8)(1 + (u8)((u16)rpm * 6U >> 8));
    if (id > 6) id = 6;
    if (id != drone_id) { drone_id = id; drone_t = 0; }   /* a new band: send at once */
}

void sound_frame(void) {
    if (pending) { PlaySound(pending); pending = 0; return; }
    if (drone_t) { drone_t--; return; }
    if (drone_on) { PlaySound(drone_id); drone_t = 10; }
}
