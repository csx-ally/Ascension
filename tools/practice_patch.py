#!/usr/bin/env python3
"""
practice_patch.py — VANILLA-PURE patch pipeline.

Takes the PRACTICE_ROM=1 build (whose vanilla regions must be byte-identical
to the PRACTICE_ROM=0 base once M4 is complete) and applies the practice
hooks as IN-PLACE word patches, exactly like a binary patcher would — so the
base game's RAM image stays vanilla except for the listed words.

Steps:
  1. Read the build map -> symbol table (incl. ROM addresses).
  2. Verify every hook site: the word in the ROM must match the EXPECTED
     vanilla encoding from the hook table (tools/practice_hooks.py).
     Mismatch = hard build error (never ship a silently wrong patch).
  3. Apply the patches (jal/j redirects into the practice segment).
  4. Replace the entry_point body (<= 21 words) with the practice loader:
     PI-DMA the practice segment to 0x80400000, then jump to practice_entry
     (which zeroes practice BSS + does the vanilla entry work + jumps to
     main_func).
  5. Re-checksum the header (n64cksum) and write the output ROM.
  6. Emit a human-readable diff report: every word that differs from the
     pure base ROM, with symbol+offset annotation.

Usage:
  practice_patch.py --rom build/us/sm64.us.z64 --map build/us/sm64.us.map \
                    --base build/us_pure/sm64.us.z64 [--out patched.z64] \
                    [--report build/us/patch_report.txt]

The hook table lives in tools/practice_hooks.py (data only; M4 fills it).
While the table is empty the tool still performs the base-region equality
check and the entry replacement — i.e. it is safe to wire into the Makefile
from day one.
"""
import argparse
import re
import struct
import subprocess
import sys
import os

# ---------------------------------------------------------------------------
# MIPS encoding helpers (only what the loader/trampolines need)
# ---------------------------------------------------------------------------
REG = {name: i for i, name in enumerate(
    "zero at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 "
    "s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp fp ra".split())}

def lui(rt, imm):   return (0x0F << 26) | (REG[rt] << 16) | (imm & 0xFFFF)
def ori(rt, rs, imm): return (0x0D << 26) | (REG[rs] << 21) | (REG[rt] << 16) | (imm & 0xFFFF)
def addiu(rt, rs, imm): return (0x09 << 26) | (REG[rs] << 21) | (REG[rt] << 16) | (imm & 0xFFFF)
def sw(rt, off, base): return (0x2B << 26) | (REG[base] << 21) | (REG[rt] << 16) | (off & 0xFFFF)
def lw(rt, off, base): return (0x23 << 26) | (REG[base] << 21) | (REG[rt] << 16) | (off & 0xFFFF)
def andi(rt, rs, imm): return (0x0C << 26) | (REG[rs] << 21) | (REG[rt] << 16) | (imm & 0xFFFF)
def bnez(rs, off_words): return (0x05 << 26) | (REG[rs] << 21) | (0 << 16) | (off_words & 0xFFFF)
def jmp(target):    return (0x02 << 26) | ((target >> 2) & 0x03FFFFFF)
def jal(target):    return (0x03 << 26) | ((target >> 2) & 0x03FFFFFF)
def nop():          return 0

def li32(rt, value):
    """2-instruction 32-bit load (lui+ori)."""
    return [lui(rt, (value >> 16) & 0xFFFF), ori(rt, rt, value & 0xFFFF)]

# ---------------------------------------------------------------------------
# Map parsing
# ---------------------------------------------------------------------------
SYM_RE = re.compile(r"^\s+0x([0-9a-fA-F]{8,16})\s+([A-Za-z_]\w*)\s*(?:=.*)?$")

def parse_map(path):
    syms = {}
    with open(path) as f:
        for line in f:
            m = SYM_RE.match(line.rstrip())
            if m:
                addr = int(m.group(1), 16) & 0xFFFFFFFF
                name = m.group(2)
                # keep the FIRST definition (linker emits dupes for aliases)
                syms.setdefault(name, addr)
    return syms

def rom_addr_of(syms, vram, seg_vram_sym, seg_rom_sym):
    """VRAM -> ROM offset using a segment's Start/RomStart symbol pair."""
    return syms[seg_rom_sym] + (vram - syms[seg_vram_sym])

# ---------------------------------------------------------------------------
# Entry-point loader (replaces the body of entry_point; <= 21 words — word 21
# would already clobber handle_debug_key_sequences, the next function)
# ---------------------------------------------------------------------------
PI_BASE = 0xA4600000

def build_entry_loader(practice_rom_start, practice_rom_end,
                       practice_vram, practice_entry_vram):
    """The only code in the vanilla 4MB that differs from retail. Runs ONCE.
       DMAs the practice segment into the Expansion Pak, waits, jumps to
       practice_entry (which zeroes BSS, redoes the vanilla entry work and
       jumps to main_func). Clobbers t8/t9 only (nothing is live yet)."""
    length = practice_rom_end - practice_rom_start
    dram = li32("t9", practice_vram & 0x1FFFFFFF)    # DRAM addr (lui+ori)
    w = []
    w += li32("t8", PI_BASE | 0x80000000)            # KSEG1 PI base (0xA4600000)
    # wait PI idle — PROVEN 21-word sequence. The 20-word delay-slot-lui
    # trick was reverted: formally sound, but it coincided with marginal real-
    # hardware boots (PI-race suspicion) and the proven layout costs only the
    # one word that lands on dead handle_debug_key_sequences (0 callers).
    w += [lw("t9", 0x10, "t8"),
          andi("t9", "t9", 3),
          bnez("t9", -3 & 0xFFFF),                   # back to the lw
          nop()]
    w += [dram[0], dram[1]]                          # lui+ori DRAM addr
    w += [sw("t9", 0x00, "t8")]
    w += li32("t9", 0x10000000 + practice_rom_start) # CART addr
    w += [sw("t9", 0x04, "t8")]
    w += li32("t9", length - 1)                      # WR_LEN = go
    w += [sw("t9", 0x0C, "t8")]
    # wait done
    w += [lw("t9", 0x10, "t8"),
          andi("t9", "t9", 3),
          bnez("t9", -3 & 0xFFFF),
          nop()]
    w += [jmp(practice_entry_vram), nop()]
    return w

# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rom", required=True, help="PRACTICE_ROM=1 build ROM (gets patched in place unless --out)")
    ap.add_argument("--map", required=True, help="matching .map file")
    ap.add_argument("--base", help="PRACTICE_ROM=0 pure ROM for the region-equality check")
    ap.add_argument("--base-warn-only", action="store_true",
                    help="report base-region diffs but do not fail (migration mode while "
                         "source hooks still exist; M4-end removes this)")
    ap.add_argument("--out", help="output ROM (default: overwrite --rom)")
    ap.add_argument("--report", help="write a word-level diff report here")
    ap.add_argument("--cksum-tool", default=None, help="path to n64cksum (default: tools/n64cksum next to this script)")
    ap.add_argument("--ver", default="us", help="game version (us/jp) — selects the hook-table")
    args = ap.parse_args()

    syms = parse_map(args.map)
    rom = bytearray(open(args.rom, "rb").read())

    def need(name):
        if name not in syms:
            sys.exit("practice_patch: missing symbol in map: " + name)
        return syms[name]

    # ---- gather segment geometry --------------------------------------
    entry_vram   = need("entry_point")
    main_vram    = need("_mainSegmentStart")
    main_rom     = need("_mainSegmentRomStart")
    prac_rom_s   = need("_practiceSegmentRomStart")
    prac_rom_e   = need("_practiceSegmentRomEnd")
    prac_vram    = need("_practiceSegmentStart")

    entry_rom = rom_addr_of(syms, entry_vram, "_mainSegmentStart", "_mainSegmentRomStart")

    # ---- hook table -----------------------------------------------------
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import practice_hooks  # data module; provides get_hooks(version)

    patches = []  # (rom_off, new_word, label)

    for h in practice_hooks.get_hooks(args.ver):
        # h = dict(sym=, off=, expect=, kind="jal"|"j"|"word", target=|word=)
        site_vram = need(h["sym"]) + h["off"]
        site_rom  = rom_addr_of(syms, site_vram, "_mainSegmentStart", "_mainSegmentRomStart") \
                    if site_vram < need("_engineSegmentStart") else \
                    rom_addr_of(syms, site_vram, "_engineSegmentStart", "_engineSegmentRomStart")
        old = struct.unpack(">I", rom[site_rom:site_rom+4])[0]
        if old != h["expect"]:
            sys.exit("practice_patch: %s+0x%X: expected %08X found %08X — vanilla drifted, refusing to patch"
                     % (h["sym"], h["off"], h["expect"], old))
        if h["kind"] == "jal":
            new = jal(need(h["target"]))
        elif h["kind"] == "j":
            new = jmp(need(h["target"]))
        else:
            new = h["word"]
        patches.append((site_rom, new, "%s+0x%X -> %s" % (h["sym"], h["off"], h.get("target", "word"))))

    # ---- entry loader ----------------------------------------------------
    if "practice_entry" in syms:
        loader = build_entry_loader(prac_rom_s, prac_rom_e, prac_vram, syms["practice_entry"])
        if len(loader) > 21:
            sys.exit("practice_patch: entry loader too big (%d words > 20 — "
                     "word 20 clobbers handle_debug_key_sequences)" % len(loader))
        for i, wrd in enumerate(loader):
            patches.append((entry_rom + 4 * i, wrd, "entry_point loader word %d" % i))
    else:
        print("practice_patch: NOTE: no practice_entry symbol — entry replacement skipped (M2 pending)")

    # ---- base-region equality check --------------------------------------
    if args.base:
        base = open(args.base, "rb").read()
        # compare the IPL3 window + engine ROM image, EXCLUDING patched words
        patched_offs = set()
        for off, _, _ in patches:
            patched_offs.update((off, off+1, off+2, off+3))
        diff = []
        check_end = need("_engineSegmentRomEnd")
        for off in range(0x1000, check_end):
            if off in patched_offs:
                continue
            if off < len(base) and rom[off] != base[off]:
                diff.append(off)
                if len(diff) > 16:
                    break
        if diff:
            msg = ("practice_patch: base regions differ from pure ROM at 0x%X (+%d more shown max 16) — "
                   "an unported source hook is still shifting vanilla code!"
                   % (diff[0], len(diff) - 1))
            if args.base_warn_only:
                print("WARNING: " + msg)
            else:
                sys.exit(msg)
        else:
            print("practice_patch: base regions byte-identical to pure ROM (outside %d patch words)" % len(patches))

    # ---- jump-table guard ---------------------------------------------------
    # binutils 2.45 mips64-elf mis-resolves HI16/LO16 relocs against local
    # .rodata section symbols in the high practice segment LAYOUT-DEPENDENTLY
    # (an IDO switch jump-table dispatch once jumped to 0x54494D45 "TIME" and
    # killed the boot). Practice code must not contain compiler jump tables —
    # scan the segment for `jr $tN` dispatches (jr $ra = returns, allowed).
    prac_size = prac_rom_e - prac_rom_s
    jr_bad = []
    for woff in range(0, prac_size, 4):
        w = struct.unpack(">I", rom[prac_rom_s + woff:prac_rom_s + woff + 4])[0]
        if (w & 0xFC1FFFFF) == 0x00000008:           # jr <rs>
            rs = (w >> 21) & 0x1F
            # $ra = returns; $t2 = practice_entry's main_func jump; $zero =
            # a 0x00000008 DATA word (no compiler ever emits jr $zero)
            if rs not in (31, 10, 0):
                jr_bad.append((prac_vram + woff, rs))
    if jr_bad:
        sys.exit("practice_patch: JUMP-TABLE GUARD: %d jr-dispatch(es) in the practice "
                 "segment (first at 0x%08X via $%d) — rewrite the switch as if/else! "
                 "(binutils HI16/LO16 reloc lottery)"
                 % (len(jr_bad), jr_bad[0][0], jr_bad[0][1]))

    # ---- apply ------------------------------------------------------------
    for off, wrd, label in patches:
        rom[off:off+4] = struct.pack(">I", wrd)

    out = args.out or args.rom
    open(out, "wb").write(rom)

    # ---- checksum ----------------------------------------------------------
    cks = args.cksum_tool or os.path.join(os.path.dirname(os.path.abspath(__file__)), "n64cksum")
    if os.path.exists(cks):
        subprocess.check_call([cks, out])
    else:
        print("practice_patch: WARNING: n64cksum not found, header checksum NOT fixed")

    # ---- report -------------------------------------------------------------
    if args.report:
        with open(args.report, "w") as f:
            f.write("practice_patch report — %d patched words\n" % len(patches))
            for off, wrd, label in sorted(patches):
                f.write("  ROM 0x%06X = %08X  %s\n" % (off, wrd, label))
    print("practice_patch: %d words patched -> %s" % (len(patches), out))

if __name__ == "__main__":
    main()
