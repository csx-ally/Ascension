#!/usr/bin/env bash
# verify_practice.sh — one-command verification harness (,
# section "Verification").
#
# Steps (per version; JP only with --jp):
# 1. pure build make VERSION=<v> PRACTICE_ROM=0 COMPARE=0
# PASS: sha1 == pinned M1 artefact, OR the documented M1
# fallback check (code region [0x40..engine ROM end) byte-
# identical to baserom except <=13 bytes INSIDE the
# src/audio/load.o .text window — the sound-pipeline ROM-
# offset immediates, "M1-ERGEBNIS").
# 2. practice build make VERSION=<v> COMPARE=0 (PRACTICE_PATCH defaults on)
# PASS: "practice_patch: N words patched".
# base regions: "byte-identical" = PASS, "differ" = WARN
# (FAIL with --strict-base; mandatory after ).
# 3. reloc audit tools/reloc_audit.py --version <v> -> exit 0
# 4. jr guard documentation step: the jump-table guard lives INSIDE
# practice_patch.py and already failed the build on any
# violation; harness asserts the guard code is present.
# 5. emulator boot mupen64plus --testshots 600, PASS = screenshot >20 KB.
#
# NO UPLOADS here — sc64deployer stays manual (always --save-type eeprom16k).
#
# Exit code: 0 = no FAIL (WARN allowed), 1 = at least one FAIL, 2 = aborted.

set -u

# ---------------------------------------------------------------------------
# constants
# ---------------------------------------------------------------------------
PURE_SHA1_US="d071d51be34c9a7ce92d9de7468fc6123c5c4d15"  # pinned M1 pure build
PURE_SHA1_JP=""               # not pinned yet — pin after JP M1 sign-off
MAX_PURE_CODE_DIFF=13         # documented load.o immediate bytes (M1-ERGEBNIS)
TESTSHOT_FRAME=600            # same frame as the emulator runs
SHOT_MIN_BYTES=20000          # black frame compresses to ~1-2 KB
EMU_TIMEOUT=90                # seconds
NICENESS=10                   # builds/emulator run nice'd
JOBS="$(nproc)"
LOCK_TIMEOUT="${VERIFY_LOCK_TIMEOUT:-7200}"   # max seconds to wait for foreign makes

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$REPO_ROOT" || exit 2

LOGDIR="$(mktemp -d "/tmp/verify_practice.$(date +%Y%m%d-%H%M%S).XXXX")" || exit 2

# ---------------------------------------------------------------------------
# options
# ---------------------------------------------------------------------------
STRICT_BASE=0
DO_JP=0
for arg in "$@"; do
    case "$arg" in
        --strict-base) STRICT_BASE=1 ;;
        --jp)          DO_JP=1 ;;
        -h|--help)
            sed -n '2,27p' "$0" | sed 's/^# \{0,1\}//'
            echo "usage: tools/verify_practice.sh [--jp] [--strict-base]"
            exit 0 ;;
        *) echo "unknown option: $arg (try --help)"; exit 2 ;;
    esac
done

# ---------------------------------------------------------------------------
# output helpers
# ---------------------------------------------------------------------------
if [ -t 1 ]; then
    C_GRN=$'\033[32m'; C_RED=$'\033[31m'; C_YEL=$'\033[33m'; C_OFF=$'\033[0m'
else
    C_GRN=""; C_RED=""; C_YEL=""; C_OFF=""
fi

STEP_NAMES=(); STEP_RESULTS=(); STEP_NOTES=()
ANY_FAIL=0

record() {  # record <name> <PASS|FAIL|WARN|SKIP> <note>
    STEP_NAMES+=("$1"); STEP_RESULTS+=("$2"); STEP_NOTES+=("$3")
    local col=""
    case "$2" in
        PASS) col="$C_GRN" ;;
        FAIL) col="$C_RED"; ANY_FAIL=1 ;;
        WARN) col="$C_YEL" ;;
        SKIP) col="$C_YEL" ;;
    esac
    printf '  -> %s%s%s  %s\n' "$col" "$2" "$C_OFF" "$3"
}

banner() { printf '\n=== %s ===\n' "$1"; }

tail_log() {  # tail_log <file> [lines]
    echo "  --- last ${2:-15} lines of $1 ---"
    tail -n "${2:-15}" "$1" 2>/dev/null | sed 's/^/  | /'
}

# ---------------------------------------------------------------------------
# build lock: never run our make while another "make VERSION=..." is active
# (a parallel agent may be building; tools/ + assets are shared between
# build dirs, and concurrent makes corrupt each other).
# ---------------------------------------------------------------------------
wait_for_build_lock() {
    local waited=0
    while pgrep -f "make.*VERSION=" >/dev/null 2>&1; do
        if [ "$waited" -eq 0 ]; then
            echo "  ... another 'make VERSION=...' is running — waiting for it to finish"
        fi
        sleep 10
        waited=$((waited + 10))
        if [ "$waited" -ge "$LOCK_TIMEOUT" ]; then
            echo "FATAL: foreign make still running after ${waited}s — aborting (VERIFY_LOCK_TIMEOUT)"
            exit 2
        fi
    done
}

run_make() {  # run_make <logfile> <make-args...>
    local log="$1"; shift
    wait_for_build_lock
    nice -n "$NICENESS" make "$@" -j"$JOBS" >"$log" 2>&1
}

# ---------------------------------------------------------------------------
# documented M1 region check (fallback when the pure sha1 is not the pinned
# artefact): code region [0x40 .. _engineSegmentRomEnd) must be byte-identical
# to the baserom EXCEPT <= MAX_PURE_CODE_DIFF bytes, all of them INSIDE the
# src/audio/load.o .text ROM window (sound ROM-offset immediates).
# ---------------------------------------------------------------------------
region_check() {  # region_check <map> <pure_rom> <baserom> <maxdiff>
    python3 - "$1" "$2" "$3" "$4" <<'PY'
import re, sys
mapf, pure, base, maxdiff = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4])
lines = open(mapf).read().splitlines()

syms = {}
symre = re.compile(r"^\s+0x([0-9a-fA-F]{8,16})\s+([A-Za-z_]\w*)\s*(?:=.*)?$")
for ln in lines:
    m = symre.match(ln)
    if m:
        syms.setdefault(m.group(2), int(m.group(1), 16))
need = ["_engineSegmentRomEnd", "_mainSegmentStart", "_mainSegmentRomStart"]
missing = [n for n in need if n not in syms]
if missing:
    print("  region-check: map parse failed, missing symbols: " + ", ".join(missing))
    sys.exit(2)
eng_end = syms["_engineSegmentRomEnd"] & 0xFFFFFFFF
main_v = syms["_mainSegmentStart"] & 0xFFFFFFFF
main_r = syms["_mainSegmentRomStart"] & 0xFFFFFFFF

lo = None
lore = re.compile(r"^ \.text\s+0x([0-9a-fA-F]+)\s+0x([0-9a-fA-F]+)\s+\S*src/audio/load\.o\s*$")
for ln in lines:
    m = lore.match(ln)
    if m:
        lo = (int(m.group(1), 16), int(m.group(2), 16))
        break
if lo is None:
    print("  region-check: src/audio/load.o .text not found in map")
    sys.exit(2)
lo_rom = (lo[0] - main_v) + main_r
lo_end = lo_rom + lo[1]

P = open(pure, "rb").read()
B = open(base, "rb").read()
if len(P) < eng_end or len(B) < eng_end:
    print("  region-check: ROM shorter than engine ROM end (%#x)" % eng_end)
    sys.exit(2)

if P[0x40:eng_end] == B[0x40:eng_end]:
    print("  code region [0x40..%#x) fully byte-identical to baserom (0 diffs)" % eng_end)
    sys.exit(0)
diffs = [o for o in range(0x40, eng_end) if P[o] != B[o]]
outside = [o for o in diffs if not (lo_rom <= o < lo_end)]
print("  code region [0x40..%#x): %d differing byte(s); allowed window = "
      "src/audio/load.o .text ROM [%#x..%#x), max %d"
      % (eng_end, len(diffs), lo_rom, lo_end, maxdiff))
if outside:
    print("  FAIL: %d diff byte(s) OUTSIDE the documented load.o window, first: %s"
          % (len(outside), ", ".join(hex(o) for o in outside[:8])))
    sys.exit(1)
if len(diffs) > maxdiff:
    print("  FAIL: %d diff bytes > documented maximum %d" % (len(diffs), maxdiff))
    sys.exit(1)
print("  OK: all diffs inside load.o window and count <= %d "
      "(documented sound ROM-offset immediates, VANILLA_PURE.md M1-ERGEBNIS)" % maxdiff)
sys.exit(0)
PY
}

# ---------------------------------------------------------------------------
# per-version verification chain
# ---------------------------------------------------------------------------
verify_chain() {  # verify_chain <us|jp>
    local ver="$1"
    local VER_UC; VER_UC="$(echo "$ver" | tr '[:lower:]' '[:upper:]')"
    local baserom="baserom.${ver}.z64"
    local pure_rom="build/${ver}_pure/sm64.${ver}.z64"
    local pure_map="build/${ver}_pure/sm64.${ver}.map"
    local prac_rom="build/${ver}/sm64.${ver}.z64"
    local prac_elf="build/${ver}/sm64.${ver}.elf"
    local pinned_sha1=""
    case "$ver" in
        us) pinned_sha1="$PURE_SHA1_US" ;;
        jp) pinned_sha1="$PURE_SHA1_JP" ;;
    esac

    if [ ! -f "$baserom" ]; then
        record "$VER_UC chain" "SKIP" "$baserom not present"
        return
    fi

    # ---- step 1: pure build --------------------------------------------
    banner "[$VER_UC 1/5] pure build (PRACTICE_ROM=0) == vanilla?"
    local log="$LOGDIR/${ver}_pure_build.log"
    if ! run_make "$log" VERSION="$ver" PRACTICE_ROM=0 COMPARE=0; then
        tail_log "$log" 25
        record "$VER_UC pure build" "FAIL" "make failed — see $log"
    else
        local got_sha1
        got_sha1="$(sha1sum "$pure_rom" | cut -d' ' -f1)"
        if [ -n "$pinned_sha1" ] && [ "$got_sha1" = "$pinned_sha1" ]; then
            record "$VER_UC pure build" "PASS" "sha1 == pinned M1 artefact ($got_sha1)"
        else
            if [ -n "$pinned_sha1" ]; then
                echo "  sha1 $got_sha1 != pinned $pinned_sha1 — running documented M1 region check"
            else
                echo "  no pinned sha1 for $ver (got $got_sha1) — running documented M1 region check"
            fi
            if region_check "$pure_map" "$pure_rom" "$baserom" "$MAX_PURE_CODE_DIFF"; then
                record "$VER_UC pure build" "PASS" \
                    "documented region check OK (sha1 $got_sha1 — pin it in this script if intended)"
            else
                record "$VER_UC pure build" "FAIL" \
                    "code region deviates from baserom beyond the documented load.o bytes"
            fi
        fi
    fi

    # ---- step 2: practice build + patch pipeline ------------------------
    banner "[$VER_UC 2/5] practice build (PRACTICE_ROM=1, patch pipeline)"
    log="$LOGDIR/${ver}_practice_build.log"
    local prac_build_ok=0
    # Force the ROM rule so practice_patch.py actually re-runs even when the
    # ELF is up to date (the patcher runs inside the ROM rule). touch instead
    # of rm: if the build then fails early (compile error), the previous ROM
    # artefact survives untouched.
    [ -f "$prac_elf" ] && touch "$prac_elf"
    if ! run_make "$log" VERSION="$ver" COMPARE=0; then
        tail_log "$log" 25
        record "$VER_UC practice build" "FAIL" "make failed — see $log"
        record "$VER_UC base regions" "SKIP" "no build"
    else
        local patched
        patched="$(grep -oE "practice_patch: [0-9]+ words patched" "$log" | tail -1)"
        if [ -n "$patched" ]; then
            record "$VER_UC practice build" "PASS" "$patched -> $prac_rom"
            prac_build_ok=1
        else
            tail_log "$log" 25
            record "$VER_UC practice build" "FAIL" "no 'practice_patch: N words patched' in $log"
        fi
        if grep -q "base regions byte-identical" "$log"; then
            record "$VER_UC base regions" "PASS" "byte-identical to pure ROM outside patch words"
        elif grep -q "base regions differ" "$log"; then
            local msg
            msg="$(grep -m1 -oE "base regions differ from pure ROM at 0x[0-9A-Fa-f]+( \(\+[0-9]+ more[^)]*\))?" "$log")"
            [ -n "$msg" ] || msg="base regions differ (see $log)"
            if [ "$STRICT_BASE" -eq 1 ]; then
                record "$VER_UC base regions" "FAIL" "--strict-base: $msg"
            else
                record "$VER_UC base regions" "WARN" \
                    "$msg (expected until M4 batch 3; --strict-base makes this FAIL)"
            fi
        else
            record "$VER_UC base regions" "WARN" \
                "patcher did not report a base verdict (pure ROM missing at make time?)"
        fi
    fi

    # ---- step 3: relocation audit ---------------------------------------
    banner "[$VER_UC 3/5] relocation audit (tools/reloc_audit.py)"
    log="$LOGDIR/${ver}_reloc_audit.log"
    if [ "$prac_build_ok" -ne 1 ]; then
        record "$VER_UC reloc audit" "SKIP" "practice build failed — map/ELF would be stale"
    elif nice -n "$NICENESS" python3 tools/reloc_audit.py --version "$ver" >"$log" 2>&1; then
        local total
        total="$(grep -oE "total: [0-9]+" "$log" | head -1)"
        record "$VER_UC reloc audit" "PASS" "0 mismatches/anomalies (${total:-?} relocs audited)"
    else
        tail_log "$log" 30
        record "$VER_UC reloc audit" "FAIL" "mismatches or structural problems — see $log"
    fi

    # ---- step 4: jr jump-table guard (documentation) ---------------------
    banner "[$VER_UC 4/5] jr jump-table guard"
    if grep -q "JUMP-TABLE GUARD" tools/practice_patch.py; then
        record "$VER_UC jr guard" "PASS" \
            "enforced inside practice_patch.py on every patched build (step 2 green proves it)"
    else
        record "$VER_UC jr guard" "FAIL" "guard code missing from tools/practice_patch.py!"
    fi

    # ---- step 5: emulator boot proof -------------------------------------
    banner "[$VER_UC 5/5] emulator boot proof (mupen64plus --testshots $TESTSHOT_FRAME)"
    log="$LOGDIR/${ver}_emu.log"
    if [ "$prac_build_ok" -ne 1 ]; then
        record "$VER_UC emu boot" "SKIP" "practice build failed — would boot a stale ROM"
    elif [ ! -f "$prac_rom" ]; then
        record "$VER_UC emu boot" "SKIP" "no practice ROM to boot"
    elif ! command -v mupen64plus >/dev/null 2>&1; then
        record "$VER_UC emu boot" "FAIL" "mupen64plus not installed — boot unproven"
    else
        [ -n "${DISPLAY:-}" ] || export DISPLAY=:0   # headless fallback
        local shotdir="$LOGDIR/shots_${ver}"
        mkdir -p "$shotdir"
        timeout "$EMU_TIMEOUT" nice -n "$NICENESS" mupen64plus \
            --testshots "$TESTSHOT_FRAME" --sshotdir "$shotdir" \
            --set "Core[DisableExtraMem]=False" --nosaveoptions \
            "$prac_rom" >"$log" 2>&1
        local rc=$?
        local shot size=0
        shot="$(find "$shotdir" -name '*.png' -printf '%s %p\n' 2>/dev/null | sort -rn | head -1)"
        if [ -n "$shot" ]; then
            size="${shot%% *}"
            shot="${shot#* }"
        fi
        if [ -n "$shot" ] && [ "$size" -gt "$SHOT_MIN_BYTES" ]; then
            record "$VER_UC emu boot" "PASS" \
                "$(basename "$shot") = ${size} B @frame $TESTSHOT_FRAME (>$SHOT_MIN_BYTES)"
        elif [ "$rc" -eq 124 ]; then
            tail_log "$log" 15
            record "$VER_UC emu boot" "FAIL" "timeout after ${EMU_TIMEOUT}s, no usable screenshot — see $log"
        elif [ -n "$shot" ]; then
            record "$VER_UC emu boot" "FAIL" \
                "screenshot only ${size} B (<= $SHOT_MIN_BYTES — black screen?) — $shot"
        else
            tail_log "$log" 15
            record "$VER_UC emu boot" "FAIL" "no screenshot produced (rc=$rc) — see $log"
        fi
    fi
}

# ---------------------------------------------------------------------------
# main
# ---------------------------------------------------------------------------
echo "verify_practice.sh — VANILLA-PURE S23 verification harness"
echo "repo:   $REPO_ROOT"
echo "logs:   $LOGDIR"
echo "flags:  strict-base=$STRICT_BASE jp=$DO_JP jobs=$JOBS nice=$NICENESS"
echo "note:   NO uploads here — sc64deployer stays manual (--save-type eeprom16k)"

verify_chain us

if [ "$DO_JP" -eq 1 ]; then
    verify_chain jp
else
    banner "[JP] chain"
    record "JP chain" "SKIP" "run with --jp to verify VERSION=jp"
fi

# ---- summary ---------------------------------------------------------------
banner "SUMMARY"
printf '  %-26s %-6s %s\n' "STEP" "RESULT" "NOTE"
printf '  %-26s %-6s %s\n' "----" "------" "----"
for i in "${!STEP_NAMES[@]}"; do
    res="${STEP_RESULTS[$i]}"
    col=""
    case "$res" in
        PASS) col="$C_GRN" ;;
        FAIL) col="$C_RED" ;;
        WARN|SKIP) col="$C_YEL" ;;
    esac
    printf '  %-26s %s%-6s%s %s\n' "${STEP_NAMES[$i]}" "$col" "$res" "$C_OFF" "${STEP_NOTES[$i]}"
done
echo
if [ "$ANY_FAIL" -eq 1 ]; then
    echo "${C_RED}OVERALL: FAIL${C_OFF} (logs: $LOGDIR)"
    exit 1
fi
echo "${C_GRN}OVERALL: PASS${C_OFF} (logs: $LOGDIR)"
exit 0
