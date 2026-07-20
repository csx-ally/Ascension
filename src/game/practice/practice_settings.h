#ifndef PRACTICE_SETTINGS_H
#define PRACTICE_SETTINGS_H

#include "../../../include/types.h"

/* ---------------------------------------------------------------------------
   Persistent practice settings — stored in the UPPER part of a 16-kbit EEPROM
   (the vanilla save uses bytes 0..511; our block starts at byte 512). The cart
   / flashcart must therefore be configured as EEPROM 16K — with a 4K EEPROM
   the block does not exist and save/load is refused (status 1).

   SC64 upload: sc64deployer upload --save-type eeprom16k ...
   --------------------------------------------------------------------------- */

/* settings_save: 0 = ok, 1 = no 16K EEPROM present, 2 = write failed */
s32  settings_save(void);

/* settings_load: 0 = ok, 1 = no 16K EEPROM, 2 = read failed, 3 = no/invalid block */
s32  settings_load(void);

/* call once per frame from practice_global_update — one-time boot load +
   debounced auto-save flush */
void settings_boot_tick(void);

/* mark the settings dirty — written ONCE when the menu closes (and only if
   the packed image actually changed) */
void settings_mark_dirty(void);
void settings_flush(void);
#if PRACTICE_EMU && PRACTICE_ENABLE_GHOSTS
void settings_emu_tick(void);   /* EMU build: apply settings loaded via the plugin bridge */
#endif

/* presets: 3 slots with full settings images (A=save, C-Up=load, Z-hold=clear);
   loading an empty slot restores the boot defaults */
s32 settings_preset_used(s32 slot);
void settings_apply_defaults(void);   /* RESET preset (vanilla defaults) */
s32 settings_preset_save(s32 slot);
s32 settings_preset_load(s32 slot);
s32 settings_preset_clear(s32 slot);

#endif
