#ifndef PRACTICE_MENU_H
#define PRACTICE_MENU_H
#include "../../../include/types.h"
s32  practice_menu_is_open(void);
s32  practice_menu_repos_active(void);   /* 1 while the HUD reposition editor is open */
extern s32 gAudioMode;      /* CUSTOMIZE->MUSIC: audio mode      (persisted) */
extern s32 gMenuSound;      /* CUSTOMIZE->MENU:  menu nav sounds (persisted) */
extern s32 gMenuPlayback;   /* CUSTOMIZE->MENU:  playback mute   (persisted) */
void practice_menu_open(void);
void practice_menu_close(void);
void practice_menu_update(void);
void practice_menu_render(void);
void practice_menu_audio_enforce(void);  /* per-frame MUSIC mode / PLAYBACK enforcement */
#endif
