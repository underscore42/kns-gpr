/* sound.h - KNS : Drift Racer sound */
#ifndef SOUND_H
#define SOUND_H
#include "ngpc.h"
#include "library.h"

/* effects, channel 2 (PlaySound ids, 1-based) */
#define SFX_BEEP     7
#define SFX_GO       8
#define SFX_SCREECH  9
#define SFX_BUMP    10
#define SFX_WALL    11
#define SFX_LAP     12
#define SFX_FINISH  13
#define SFX_MOVE    14
#define N_SFX       14

void sound_init(void);
void sfx(u8 id);               /* request an effect (most important wins the frame) */
void engine_note(u8 rpm);      /* 0..255: the drone follows it */
void sound_frame(void);        /* once a frame, after the V-blank */
#endif
