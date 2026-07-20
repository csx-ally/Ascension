#!/usr/bin/env python3
"""
Mechanical relocation audit of the SM64 practice segment.

For every practice-segment object (.o, ELF32 big-endian, REL — addend lives in
the instruction/data word), recompute every relocation per MIPS o32 REL rules
and compare against what the linker actually wrote into build/us/sm64.us.elf.

Expected resolution rules (REL):
  R_MIPS_32  : V = S + A32                 (A32 = original data word)
  R_MIPS_26  : target = S + (A26 << 2)     (A26 = insn & 0x3ffffff; targets all
               in the same 256MB kseg0 window, so no window correction needed)
  R_MIPS_HI16/LO16 pair: AHL = (AHI << 16) + sign16(ALO); V = S + AHL
               LO16 pairs with the most recent preceding HI16 (record order)
               against the same symbol; one HI16 may serve several LO16s.
               Verdict is on the COMBINED value (hi<<16)+sign16(lo) so that
               alternative-but-correct hi/lo splits don't false-positive.

S for a reloc symbol:
  - STT_SECTION (local)  : link base of that object's section (from the map)
  - named local          : link base + st_value
  - global defined here  : value from linked ELF symtab (cross-checked vs map)
  - undefined global     : value from linked ELF symtab
"""
import argparse, re, struct, sys, os
from collections import defaultdict

# Repo root = parent of the tools/ directory this script lives in.
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

_ap = argparse.ArgumentParser(description="practice-segment relocation audit "
                              "(0 mismatches = exit 0; see module docstring)")
_ap.add_argument("--version", default="us", choices=["us", "jp", "eu", "sh", "cn"],
                 help="game version -> build/<version>/ artifacts (default: us)")
_ap.add_argument("--root", default=ROOT, help="repo root (default: parent of tools/)")
_args = _ap.parse_args()
ROOT = _args.root
_BUILD = "build/" + _args.version
_TARGET = "sm64." + _args.version

MAP_PATH = os.path.join(ROOT, _BUILD, _TARGET + ".map")
ELF_PATH = os.path.join(ROOT, _BUILD, _TARGET + ".elf")

OBJECTS = (
    [_BUILD + "/asm/practice_entry.o", _BUILD + "/asm/practice_trampolines.o"]
    + sorted(
        _BUILD + "/src/game/practice/" + f
        for f in os.listdir(os.path.join(ROOT, _BUILD, "src/game/practice"))
        if f.endswith(".o")
    )
)

R_MIPS_NONE, R_MIPS_16, R_MIPS_32 = 0, 1, 2
R_MIPS_26, R_MIPS_HI16, R_MIPS_LO16 = 4, 5, 6
RTYPE_NAMES = {2: "R_MIPS_32", 4: "R_MIPS_26", 5: "R_MIPS_HI16", 6: "R_MIPS_LO16"}

SHT_PROGBITS, SHT_SYMTAB, SHT_REL, SHT_NOBITS = 1, 2, 9, 8
SHN_UNDEF, SHN_ABS, SHN_COMMON = 0, 0xFFF1, 0xFFF2
STT_SECTION, STT_FUNC = 3, 2
STB_LOCAL, STB_GLOBAL, STB_WEAK = 0, 1, 2


def sign16(x):
    return x - 0x10000 if x & 0x8000 else x


def u32(b, off):
    return struct.unpack_from(">I", b, off)[0]


class Elf:
    """Minimal big-endian ELF32 reader."""

    def __init__(self, path):
        self.path = path
        with open(path, "rb") as f:
            self.data = f.read()
        d = self.data
        assert d[:4] == b"\x7fELF", path
        assert d[4] == 1 and d[5] == 2, "need ELF32 big-endian: " + path
        (self.e_shoff,) = struct.unpack_from(">I", d, 0x20)
        (self.e_shentsize, self.e_shnum, self.e_shstrndx) = struct.unpack_from(
            ">HHH", d, 0x2E
        )
        self.sections = []
        for i in range(self.e_shnum):
            off = self.e_shoff + i * self.e_shentsize
            (name, typ, flags, addr, offset, size, link, info, align, entsize) = (
                struct.unpack_from(">10I", d, off)
            )
            self.sections.append(
                dict(nameoff=name, type=typ, flags=flags, addr=addr, off=offset,
                     size=size, link=link, info=info, entsize=entsize)
            )
        shstr = self.sections[self.e_shstrndx]
        strdata = d[shstr["off"]: shstr["off"] + shstr["size"]]
        for s in self.sections:
            end = strdata.index(b"\0", s["nameoff"])
            s["name"] = strdata[s["nameoff"]:end].decode()

    def strtab(self, idx):
        s = self.sections[idx]
        return self.data[s["off"]: s["off"] + s["size"]]

    def symbols(self):
        """Return list of dicts for the first SYMTAB section."""
        for s in self.sections:
            if s["type"] == SHT_SYMTAB:
                strd = self.strtab(s["link"])
                syms = []
                n = s["size"] // 16
                for i in range(n):
                    off = s["off"] + i * 16
                    name, value, size, info, other, shndx = struct.unpack_from(
                        ">IIIBBH", self.data, off
                    )
                    end = strd.index(b"\0", name)
                    syms.append(
                        dict(name=strd[name:end].decode(), value=value, size=size,
                             bind=info >> 4, typ=info & 0xF, shndx=shndx)
                    )
                return syms
        return []

    def rel_sections(self):
        out = []
        for s in self.sections:
            if s["type"] == SHT_REL:
                rels = []
                for i in range(s["size"] // 8):
                    off, info = struct.unpack_from(">II", self.data, s["off"] + i * 8)
                    rels.append((off, info >> 8, info & 0xFF))
                out.append((self.sections[s["info"]]["name"], rels))
        return out

    def section_word(self, secname, off):
        for s in self.sections:
            if s["name"] == secname and s["type"] == SHT_PROGBITS:
                assert off + 4 <= s["size"], (self.path, secname, hex(off))
                return u32(self.data, s["off"] + off)
        raise KeyError((self.path, secname))


class LinkedElf(Elf):
    def __init__(self, path):
        super().__init__(path)
        # VMA -> file data map for alloc PROGBITS sections
        self.mem = [
            (s["addr"], s["size"], s["off"])
            for s in self.sections
            if s["type"] == SHT_PROGBITS and s["flags"] & 0x2 and s["size"] > 0
        ]
        # global symbol values
        self.globals = {}
        self.global_dupes = defaultdict(set)
        for sym in self.symbols():
            if sym["bind"] in (STB_GLOBAL, STB_WEAK) and sym["shndx"] != SHN_UNDEF:
                if sym["name"] in self.globals and self.globals[sym["name"]] != sym["value"]:
                    self.global_dupes[sym["name"]].add(sym["value"])
                self.globals[sym["name"]] = sym["value"]

    def read4(self, vma):
        for addr, size, off in self.mem:
            if addr <= vma and vma + 4 <= addr + size:
                return u32(self.data, off + (vma - addr))
        return None


def parse_map(path):
    """(objpath, secname) -> vma for sections placed at >= 0x80000000."""
    bases = {}
    pend_name = None
    line_re = re.compile(
        r"^ (\.[\w.$]+)\s+0x([0-9a-f]{8,16})\s+0x([0-9a-f]+)\s+(\S+\.o)\s*$"
    )
    cont_re = re.compile(r"^\s+0x([0-9a-f]{8,16})\s+0x([0-9a-f]+)\s+(\S+\.o)\s*$")
    name_re = re.compile(r"^ (\.[\w.$]+)\s*$")
    with open(path) as f:
        for line in f:
            line = line.rstrip("\n")
            m = line_re.match(line)
            if m:
                sec, addr, size, obj = m.group(1), int(m.group(2), 16), m.group(3), m.group(4)
                pend_name = None
            else:
                m2 = name_re.match(line)
                if m2:
                    pend_name = m2.group(1)
                    continue
                m3 = cont_re.match(line) if pend_name else None
                if m3:
                    sec, addr, size, obj = pend_name, int(m3.group(1), 16), m3.group(2), m3.group(3)
                    pend_name = None
                else:
                    pend_name = None
                    continue
            if addr >= 0x80000000:
                key = (obj, sec)
                if key in bases and bases[key] != addr:
                    print(f"!! map duplicate for {key}: {bases[key]:#x} vs {addr:#x}")
                bases[key] = addr
    return bases


def main():
    linked = LinkedElf(ELF_PATH)
    bases = parse_map(MAP_PATH)

    anomalies = []      # structural oddities (unpaired hi16, missing symbols, ...)
    mismatches = []     # actual != expected
    opcode_changes = [] # non-immediate bits of an instruction changed
    counts = defaultdict(int)
    crosscheck_bad = []

    for relobj in OBJECTS:
        obj = Elf(os.path.join(ROOT, relobj))
        syms = obj.symbols()
        secname_by_idx = {i: s["name"] for i, s in enumerate(obj.sections)}

        # function attribution: named symbols per section sorted by value
        labels = defaultdict(list)
        for sym in syms:
            if sym["name"] and sym["shndx"] not in (SHN_UNDEF, SHN_ABS, SHN_COMMON) \
               and sym["shndx"] < len(obj.sections):
                labels[secname_by_idx[sym["shndx"]]].append((sym["value"], sym["name"]))
        for k in labels:
            labels[k].sort()

        def func_at(sec, off):
            best = None
            for v, n in labels.get(sec, []):
                if v <= off:
                    best = n
                else:
                    break
            return best or "?"

        # cross-check: globals defined in this object, map-computed vs linked symtab
        for sym in syms:
            if sym["bind"] in (STB_GLOBAL, STB_WEAK) and sym["shndx"] not in (
                SHN_UNDEF, SHN_ABS, SHN_COMMON
            ) and sym["shndx"] < len(obj.sections):
                sec = secname_by_idx[sym["shndx"]]
                base = bases.get((relobj, sec))
                if base is None:
                    crosscheck_bad.append(f"{relobj}: no map base for {sec} (sym {sym['name']})")
                    continue
                want = (base + sym["value"]) & 0xFFFFFFFF
                got = linked.globals.get(sym["name"])
                if got is None:
                    crosscheck_bad.append(f"{relobj}: {sym['name']} missing in linked symtab")
                elif got != want:
                    crosscheck_bad.append(
                        f"{relobj}: {sym['name']} map={want:#010x} linked-symtab={got:#010x}"
                    )

        def resolve_S(symidx):
            """-> (S, desc) or (None, reason)."""
            sym = syms[symidx]
            if sym["shndx"] == SHN_UNDEF:
                v = linked.globals.get(sym["name"])
                if v is None:
                    return None, f"UNDEF {sym['name']} not in linked symtab"
                return v, sym["name"]
            if sym["shndx"] in (SHN_ABS, SHN_COMMON):
                return sym["value"], f"{sym['name']}(abs)"
            sec = secname_by_idx.get(sym["shndx"])
            base = bases.get((relobj, sec))
            if sym["typ"] == STT_SECTION:
                if base is None:
                    return None, f"no map base for section {sec}"
                return base, f"[{sec}]"
            if sym["bind"] in (STB_GLOBAL, STB_WEAK):
                v = linked.globals.get(sym["name"])
                if v is not None:
                    return v, sym["name"]
            if base is None:
                return None, f"no map base for {sec} (sym {sym['name']})"
            return (base + sym["value"]) & 0xFFFFFFFF, f"{sym['name']}(local)"

        for target_sec, rels in obj.rel_sections():
            base = bases.get((relobj, target_sec))
            if base is None:
                anomalies.append(f"{relobj}: relocs for {target_sec} but no link base in map")
                continue
            # pending HI16 per symbol index: (offset, ahi_field, orig_word)
            last_hi = {}
            last_hi_any = None
            hi_unconsumed = {}

            for r_off, symidx, rtype in rels:
                counts[RTYPE_NAMES.get(rtype, str(rtype))] += 1
                orig = obj.section_word(target_sec, r_off)
                laddr = (base + r_off) & 0xFFFFFFFF
                lw = linked.read4(laddr)
                if lw is None:
                    anomalies.append(
                        f"{relobj} {target_sec}+{r_off:#x}: linked addr {laddr:#010x} unreadable"
                    )
                    continue
                S, sdesc = resolve_S(symidx)
                ctx = dict(obj=relobj, sec=target_sec, off=r_off, laddr=laddr,
                           rtype=RTYPE_NAMES.get(rtype, str(rtype)), sym=sdesc,
                           func=func_at(target_sec, r_off) if target_sec == ".text" else "-")
                if S is None:
                    anomalies.append(f"{relobj} {target_sec}+{r_off:#x}: cannot resolve S: {sdesc}")
                    continue

                if rtype == R_MIPS_32:
                    expected = (S + orig) & 0xFFFFFFFF
                    if lw != expected:
                        mismatches.append({**ctx, "expected": expected, "actual": lw,
                                           "note": f"A32={orig:#x} S={S:#x}"})

                elif rtype == R_MIPS_26:
                    if (lw >> 26) != (orig >> 26):
                        opcode_changes.append({**ctx, "orig": orig, "linked": lw})
                    A = orig & 0x3FFFFFF
                    if A & 0x2000000:
                        A -= 0x4000000
                    expected = (S + (A << 2)) & 0xFFFFFFFF
                    actual = (((lw & 0x3FFFFFF) << 2) | (laddr & 0xF0000000)) & 0xFFFFFFFF
                    if actual != expected:
                        mismatches.append({**ctx, "expected": expected, "actual": actual,
                                           "note": f"A26<<2={A<<2:#x} S={S:#x}"})

                elif rtype == R_MIPS_HI16:
                    if (lw >> 16) != (orig >> 16):
                        opcode_changes.append({**ctx, "orig": orig, "linked": lw})
                    last_hi[symidx] = (r_off, orig & 0xFFFF, lw & 0xFFFF)
                    last_hi_any = (symidx, r_off, orig & 0xFFFF, lw & 0xFFFF)
                    hi_unconsumed[(symidx, r_off)] = ctx

                elif rtype == R_MIPS_LO16:
                    if (lw >> 16) != (orig >> 16):
                        opcode_changes.append({**ctx, "orig": orig, "linked": lw})
                    alo = sign16(orig & 0xFFFF)
                    pair = last_hi.get(symidx)
                    pair_note = ""
                    if pair is None and last_hi_any is not None:
                        # lo16 without same-symbol hi16: pair with most recent any-symbol hi
                        osym, hoff, ahi, lhi = last_hi_any
                        pair = (hoff, ahi, lhi)
                        pair_note = f" [PAIRED-CROSS-SYM hi@+{hoff:#x} symidx {osym}]"
                        anomalies.append(
                            f"{relobj} {target_sec}+{r_off:#x}: LO16({sdesc}) paired with "
                            f"HI16 of different symbol at +{hoff:#x}"
                        )
                    if pair is None:
                        # orphan LO16
                        V = (S + alo) & 0xFFFFFFFF
                        if (lw & 0xFFFF) != (V & 0xFFFF):
                            mismatches.append({**ctx, "expected": V & 0xFFFF,
                                               "actual": lw & 0xFFFF,
                                               "note": "orphan LO16"})
                        continue
                    hoff, ahi, linked_hi = pair
                    hi_unconsumed.pop((symidx, hoff), None)
                    ahl = (ahi << 16) + alo
                    expected_V = (S + ahl) & 0xFFFFFFFF
                    actual_V = ((linked_hi << 16) + sign16(lw & 0xFFFF)) & 0xFFFFFFFF
                    if actual_V != expected_V:
                        mismatches.append({
                            **ctx, "expected": expected_V, "actual": actual_V,
                            "note": (f"hi@+{hoff:#x} AHL={ahl:#x} S={S:#x} "
                                     f"linked hi={linked_hi:#06x} lo={lw & 0xFFFF:#06x}"
                                     + pair_note)})

            for (symidx, hoff), ctx in hi_unconsumed.items():
                anomalies.append(
                    f"{ctx['obj']} {ctx['sec']}+{hoff:#x}: HI16({ctx['sym']}) never paired with LO16"
                )

    # ---- report ----
    print("=" * 78)
    print("RELOC AUDIT — practice segment vs build/us/sm64.us.elf")
    print("=" * 78)
    print("audited:", dict(counts), " total:", sum(counts.values()))
    print(f"objects: {len(OBJECTS)}")
    print()
    if crosscheck_bad:
        print(f"-- SYMBOL CROSS-CHECK FAILURES (map vs linked symtab): {len(crosscheck_bad)}")
        for c in crosscheck_bad:
            print("   ", c)
    else:
        print("-- symbol cross-check (map-derived vs linked symtab, all practice globals): OK")
    print()
    if anomalies:
        print(f"-- STRUCTURAL ANOMALIES: {len(anomalies)}")
        for a in anomalies:
            print("   ", a)
    else:
        print("-- structural anomalies: none")
    print()
    if opcode_changes:
        print(f"-- NON-IMMEDIATE INSTRUCTION BITS CHANGED: {len(opcode_changes)}")
        for o in opcode_changes:
            print(f"    {o['obj']} {o['sec']}+{o['off']:#x} ({o['func']}) "
                  f"{o['rtype']} {o['sym']}: {o['orig']:#010x} -> {o['linked']:#010x}")
    else:
        print("-- non-immediate instruction bits: all preserved")
    print()

    # boot-path ranking
    TIER1_FUNCS = {
        "practice_menu_audio_enforce", "practice_global_update", "practice_main_update",
        "settings_boot_tick", "settings_load", "settings_save", "settings_flush",
        "settings_mark_dirty", "settings_preset_used", "settings_preset_save",
        "settings_preset_load", "settings_preset_clear",
        "practice_render_hook", "practice_main_render", "practice_menu_render",
        "practice_menu_is_open", "frame_counter_vblank", "frame_counter_render",
        "timer_render", "timer_global_update", "values_render", "savestates_render",
        "input_display_render", "hud_repos_render",
        "practice_update_level", "practice_play_mode_normal", "practice_basic_update",
        "practice_set_mario_action", "sc64_get_play_mode", "practice_get_play_mode",
    }

    def tier(m):
        if m["obj"].endswith("practice_entry.o") or m["obj"].endswith("practice_trampolines.o"):
            return 0
        if m["func"] in TIER1_FUNCS or m["func"].startswith("pgfx_"):
            return 1
        if m["obj"].endswith("practice_settings.o") and m["sec"] != ".text":
            return 1
        return 2

    if not mismatches:
        print("=" * 78)
        print("RESULT: 0 MISMATCHES — every audited relocation in the practice segment")
        print("resolved exactly as the REL rules + map layout demand.")
        print("=" * 78)
    else:
        mismatches.sort(key=lambda m: (tier(m), m["obj"], m["off"]))
        print("=" * 78)
        print(f"RESULT: {len(mismatches)} MISMATCHES")
        print("=" * 78)
        tnames = {0: "TIER 0 — BOOT (entry/trampolines)",
                  1: "TIER 1 — frame-1 path / settings tables",
                  2: "TIER 2 — other"}
        cur = None
        for m in mismatches:
            t = tier(m)
            if t != cur:
                print(f"\n### {tnames[t]}")
                cur = t
            print(f"  {m['obj']}")
            print(f"    {m['sec']}+{m['off']:#x} (vma {m['laddr']:#010x}, func {m['func']}) "
                  f"{m['rtype']} sym {m['sym']}")
            print(f"    expected {m['expected']:#010x}  actual {m['actual']:#010x}  "
                  f"delta {((m['actual'] - m['expected']) & 0xFFFFFFFF):#x}  | {m['note']}")

    # exit code for harnesses (tools/verify_practice.sh):
    #   0 = fully clean, 1 = mismatches and/or structural problems
    problems = len(mismatches) + len(crosscheck_bad) + len(anomalies) + len(opcode_changes)
    return 1 if problems else 0

if __name__ == "__main__":
    sys.exit(main())
