/*
 * Super Mario 64 ROM header
 * Only the first 0x18 bytes matter to the console.
 */

.byte  0x80, 0x37, 0x12, 0x40   /* PI BSD Domain 1 register */
.word  0x0000000F               /* Clockrate setting*/
.word  entry_point              /* Entrypoint */

/* Revision */
#ifdef VERSION_SH
    .word  0x00001448
#elif defined(VERSION_CN)
    .word  0x0000144C
#elif defined(VERSION_EU)
    .word  0x00001446
#else /* NTSC-U and NTSC-J 1.0 */
    .word  0x00001444
#endif

#ifdef VERSION_CN
    .fill 0x30
#else

.word  0x4EAA3D0E               /* Checksum 1 */
.word  0x74757C24               /* Checksum 2 */
.word  0x00000000               /* Unknown */
.word  0x00000000               /* Unknown */
#ifdef VERSION_SH
.ascii "SUPERMARIO64        "   /* Internal ROM name */
#elif PRACTICE_ROM
/* Unique internal name so emulators do NOT match the retail SM64 database entry
   (which forces EEPROM 4k + shares the .eep save with the vanilla ROM). A
   distinct name = its own save file + auto-detected EEPROM 16k. Exactly 20 bytes. */
.ascii "SM64 Ascension      "   /* Internal ROM name (practice) */
#else
.ascii "SUPER MARIO 64      "   /* Internal ROM name */
#endif
.word  0x00000000               /* Unknown */
.word  0x0000004E               /* Cartridge */
/* Homebrew header: cart ID "ED" + save type in the version byte (0x3F) makes
   flashcart menus take EEPROM 16k from the ROM itself instead of their game
   DB (the SM64 DB entry says eeprom4k, which truncates the practice settings
   stored past byte 512). PRACTICE_ROM=0 keeps the retail "SM" header bytes. */
#if PRACTICE_ROM
.ascii "ED"                     /* Cartridge ID (homebrew convention) */
#else
.ascii "SM"                     /* Cartridge ID (retail) */
#endif

/* Region */
#ifdef VERSION_EU
    .ascii "P"                  /* PAL (Europe) */
#elif defined(VERSION_US)
    .ascii "E"                  /* NTSC-U (North America) */
#else
    .ascii "J"                  /* NTSC-J (Japan) */
#endif


#ifdef VERSION_SH
    .byte  0x03                 /* Version (Shindou) */
#elif PRACTICE_ROM
    .byte  0x20                 /* Version — homebrew save type: EEPROM 16k */
#else
    .byte  0x00                 /* Version (retail) */
#endif

#endif
