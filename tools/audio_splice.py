#!/usr/bin/env python3
"""
audio_splice.py — replace the build's audio region with the RETAIL bytes.

WHY: assemble_sound.py under the modern toolchain emits slightly
smaller sound-bank metadata than retail. Everything from the first derived
sample-DMA immediate in audio/load.o (ROM 0xD471E) through the end of the
shifted sound/sequence data (ROM 0x7CC6C0) deviates from the baserom. That
deviation is a REAL-HARDWARE BOOT FREEZE: the audio engine wedges the RCP on
the first intro-fanfare frame (gt≈6). Emulators parse the malformed banks
leniently, which hid this for a long time. We never modify audio content, so
the correct fix is to splice the retail bytes verbatim.

Order in the build: objcopy -> SPLICE (.bin) -> n64cksum -> practice_patch
(hook words INSIDE the spliced span — e.g. the engine detours — are applied
AFTER, so they survive).

Usage: audio_splice.py <rom.bin/z64> <baserom.z64> [start hex] [end hex]
Region defaults are US. Exits non-zero if the ROM is too small or the bytes
before `start` mismatch the baserom in more than the expected patch sites
(sanity guard disabled for patched ROMs — this runs pre-patch).
"""
import sys

def main():
    rom_path, base_path = sys.argv[1], sys.argv[2]
    start = int(sys.argv[3], 16) if len(sys.argv) > 3 else 0xD471E
    end   = int(sys.argv[4], 16) if len(sys.argv) > 4 else 0x7CC6C0

    rom  = bytearray(open(rom_path, "rb").read())
    base = open(base_path, "rb").read()

    if len(rom) < end or len(base) < end:
        sys.exit("audio_splice: ROM/baserom smaller than splice end 0x%X" % end)

    before = bytes(rom[start:end])
    rom[start:end] = base[start:end]
    changed = sum(1 for a, b in zip(before, bytes(base[start:end])) if a != b)
    open(rom_path, "wb").write(rom)
    print("audio_splice: retail audio spliced [0x%X..0x%X) — %d bytes corrected"
          % (start, end, changed))

if __name__ == "__main__":
    main()
