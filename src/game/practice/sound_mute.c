#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_SOUND_MUTE

#include "sound_mute.h"
#include "../../../include/sounds.h"

s32 gMuteEnabled = 0;
s32 gMuteSleep   = 0;

/* compare bank+sound id, ignore the per-call priority/flag bits */
#define SND_ID(bits) ((u32)(bits) & 0xFFFF0000u)

/* sleep group: yawn, both snore loops, deep-sleep snore incl. sleep talking */
static const u32 sSleepSounds[] = {
    SND_ID(SOUND_MARIO_YAWNING),
    SND_ID(SOUND_MARIO_SNORING1),
    SND_ID(SOUND_MARIO_SNORING2),
    SND_ID(SOUND_MARIO_SNORING3),
};
#define N_SLEEP (s32)(sizeof(sSleepSounds) / sizeof(sSleepSounds[0]))

s32 practice_sound_muted(u32 soundBits) {
    u32 id;
    s32 i;
    if (!gMuteEnabled) return 0;
    id = SND_ID(soundBits);

    if (gMuteSleep) {
        for (i = 0; i < N_SLEEP; i++) {
            if (id == sSleepSounds[i]) return 1;
        }
    }
    return 0;
}

#endif /* PRACTICE_ENABLE_SOUND_MUTE */

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
