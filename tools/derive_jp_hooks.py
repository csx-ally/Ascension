#!/usr/bin/env python3
"""
derive_jp_hooks.py — derive the JP_OVERRIDES table for practice_hooks.py
from the pure builds' disassemblies of the pure builds.

The US hook table in practice_hooks.py carries vanilla EXPECT words (and,
for site-jal wraps, byte offsets) taken from the US pure build. On JP:
  * prologue words (detour/replace/gate, off 0/4) are usually identical,
    but ADDRESS-BEARING ones differ (play_sound's lui/addiu pair);
  * site-jal wrap encodings ALWAYS differ (jal = absolute target) and the
    site offset may shift when earlier code in the victim differs.

This tool compares both objdumps and prints:
  1. a ready-to-paste JP_OVERRIDES dict for practice_hooks.py,
  2. the detour/gate victims whose DISPLACED words differ (those also need
     an #ifdef VERSION_JP in asm/practice_trampolines.s — the trampoline
     executes the displaced originals!).

Wrap-site matching: decode the US jal -> callee name (US objdump), then
pick the SAME-ORDINAL `jal callee` inside the JP victim. Refuses (and
reports) when the callee count differs between versions.

Usage (from sm64/):
  mips64-elf-objdump -d build/us_pure/sm64.us.elf > /tmp/us_pure.objdump
  mips64-elf-objdump -d build/jp_pure/sm64.jp.elf > /tmp/jp_pure.objdump
  python3 tools/derive_jp_hooks.py /tmp/us_pure.objdump /tmp/jp_pure.objdump
"""
import re
import sys
import os

SYM_RE  = re.compile(r"^([0-9a-f]{8,16}) <([^>]+)>:")
INSN_RE = re.compile(r"^\s*([0-9a-f]{8,16}):\s+([0-9a-f]{8})\s")


def parse_objdump(path):
    """-> (funcs: name -> [(addr, word), ...], rev: addr -> name)"""
    funcs = {}
    rev = {}
    cur = None
    with open(path) as f:
        for line in f:
            m = SYM_RE.match(line)
            if m:
                cur = m.group(2)
                addr = int(m.group(1), 16) & 0xFFFFFFFF
                # keep the FIRST body seen for a name (dupes don't occur in -d)
                funcs.setdefault(cur, [])
                rev.setdefault(addr, cur)
                continue
            m = INSN_RE.match(line)
            if m and cur is not None:
                funcs[cur].append((int(m.group(1), 16) & 0xFFFFFFFF,
                                   int(m.group(2), 16)))
    return funcs, rev


def word_at(funcs, sym, off):
    body = funcs.get(sym)
    if not body:
        return None
    base = body[0][0]
    for addr, w in body:
        if addr - base == off:
            return w
    return None


def jal_target(addr, word):
    if (word >> 26) != 0x03:
        return None
    return ((addr + 4) & 0xF0000000) | ((word & 0x03FFFFFF) << 2)


def jal_sites(funcs, rev, sym, callee):
    """all (off, word) sites in sym whose jal resolves to function `callee`"""
    body = funcs.get(sym) or []
    base = body[0][0] if body else 0
    out = []
    for addr, w in body:
        t = jal_target(addr, w)
        if t is not None and rev.get(t) == callee:
            out.append((addr - base, w))
    return out


def main():
    us_path = sys.argv[1] if len(sys.argv) > 2 else "/tmp/us_pure.objdump"
    jp_path = sys.argv[2] if len(sys.argv) > 2 else "/tmp/jp_pure.objdump"
    us_funcs, us_rev = parse_objdump(us_path)
    jp_funcs, jp_rev = parse_objdump(jp_path)

    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import practice_hooks

    overrides = {}      # (sym, us_off) -> dict(off=, expect=)
    tramp_diffs = []    # (victim, jp_w0, jp_w1) for detour/gate displaced words
    problems = []

    # group word-0/word-1 pairs so we can report trampoline-relevant victims
    by_sym = {}
    for h in practice_hooks.HOOKS:
        by_sym.setdefault(h["sym"], []).append(h)

    for h in practice_hooks.HOOKS:
        sym, off, expect = h["sym"], h["off"], h["expect"]

        us_w = word_at(us_funcs, sym, off)
        if us_w is None:
            problems.append("%s: not found in US objdump" % sym)
            continue
        if us_w != expect:
            problems.append("%s+0x%X: US objdump %08X != table expect %08X"
                            % (sym, off, us_w, expect))
            continue

        if h["kind"] == "jal" and off != 0:
            # site-jal wrap: match by callee name + ordinal
            callee = us_rev.get(jal_target(
                us_funcs[sym][0][0] + off, expect))
            if callee is None:
                problems.append("%s+0x%X: cannot resolve US callee" % (sym, off))
                continue
            us_sites = jal_sites(us_funcs, us_rev, sym, callee)
            jp_sites = jal_sites(jp_funcs, jp_rev, sym, callee)
            ordinal = [o for o, _ in us_sites].index(off)
            if len(jp_sites) != len(us_sites):
                problems.append("%s -> %s: %d US sites vs %d JP sites — match by hand!"
                                % (sym, callee, len(us_sites), len(jp_sites)))
                continue
            jp_off, jp_w = jp_sites[ordinal]
            if jp_off != off or jp_w != expect:
                overrides[(sym, off)] = dict(off=jp_off, expect=jp_w)
        else:
            jp_w = word_at(jp_funcs, sym, off)
            if jp_w is None:
                problems.append("%s: not found in JP objdump" % sym)
                continue
            if jp_w != expect:
                overrides[(sym, off)] = dict(off=off, expect=jp_w)

    # trampoline check: detour/gate victims execute displaced words 0+4
    for sym, hs in by_sym.items():
        offs = sorted(x["off"] for x in hs)
        if offs != [0, 4]:
            continue                      # wraps / not a 2-word patch
        tgt = next((x.get("target", "") for x in hs if x["off"] == 0), "")
        if not (tgt.startswith("practice_tramp_") or tgt.startswith("practice_gtramp_")):
            continue                      # replace: no displaced words
        w0 = word_at(jp_funcs, sym, 0)
        w1 = word_at(jp_funcs, sym, 4)
        u0 = next(x["expect"] for x in hs if x["off"] == 0)
        u1 = next(x["expect"] for x in hs if x["off"] == 4)
        if (w0, w1) != (u0, u1):
            tramp_diffs.append((sym, w0, w1))

    print("# ---- paste into practice_hooks.py ----------------------------------")
    print("JP_OVERRIDES = {")
    for (sym, off), ov in sorted(overrides.items()):
        print('    ("%s", 0x%03X): dict(off=0x%03X, expect=0x%08X),'
              % (sym, off, ov["off"], ov["expect"]))
    print("}")
    print()
    if tramp_diffs:
        print("# ---- trampolines needing #ifdef VERSION_JP (displaced words!) ------")
        for sym, w0, w1 in tramp_diffs:
            print("#   %-28s JP w0=0x%08X w1=0x%08X" % (sym, w0, w1))
    else:
        print("# trampoline displaced words: all identical on JP")
    if problems:
        print()
        print("# ---- PROBLEMS (resolve by hand) ------------------------------------")
        for p in problems:
            print("#   " + p)
        sys.exit(1)


if __name__ == "__main__":
    main()
