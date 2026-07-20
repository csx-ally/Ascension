#ifndef PRACTICE_SOUND_MUTE_H
#define PRACTICE_SOUND_MUTE_H

#include "../../../include/types.h"

/* ---------------------------------------------------------------------------
   Custom Mute — selectively silence game sounds (menu: MUTE tab).
   Master toggle + per-group toggles; checked by a hook at the top of
   play_sound() (audio/external.c). Extend by adding a group toggle + its
   sound-id list in sound_mute.c.
   --------------------------------------------------------------------------- */

extern s32 gMuteEnabled;   /* master CUSTOM MUTE on/off                 */
extern s32 gMuteSleep;     /* sleep sounds: yawn + snoring + sleep talk */

/* returns 1 if this soundBits value is currently muted */
s32 practice_sound_muted(u32 soundBits);

#endif
