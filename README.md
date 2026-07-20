# Ascension Practice ROM

A Super Mario 64 practice ROM for console (N64 + SummerCart64) and emulator (Project64),
built on the [sm64 decompilation](https://github.com/n64decomp/sm64).

## Features

- Instant L-reset (level / warp / star), savestates, RTA + section timers
- Ghost recording, replay and racing — ghosts stored on SD (console) or via the
  Ghost Bridge plugin (emulator)
- Online mode: upload, browse and race ghosts from the community database
- Practice menu with stage scenarios, HUD/font options and more
- JP and US versions, each as a console and an emulator build

All practice code lives in `src/game/practice/`.

## Building

**This repository contains no ROMs and no extracted game assets.** Place your own
legally dumped base ROM in the repo root:

```
baserom.jp.z64   and/or   baserom.us.z64
```

Assets are extracted from it automatically on the first `make`. Then:

```sh
make VERSION=jp COMPARE=0 -j$(nproc)                  # JP console
make VERSION=us COMPARE=0 -j$(nproc)                  # US console
make VERSION=jp COMPARE=0 PRACTICE_EMU=1 -j$(nproc)   # JP emulator (PJ64)
make VERSION=us COMPARE=0 PRACTICE_EMU=1 -j$(nproc)   # US emulator (PJ64)
```

Output: `build/<version>/sm64.<version>.z64` (practice-patched automatically).
See the [sm64 decompilation](https://github.com/n64decomp/sm64) for the required
toolchain/dependencies.

Notes:

- The ghost billboard texture in this tree is an original placeholder sprite
  (`src/game/practice/ghost_mario_tex.h`); release builds use different art.
- The optional `GRUCODE=f3dex*` variants are not buildable here (microcode blobs
  removed); the default grucode used by the practice ROM builds fine.

## Credits

- [n64decomp/sm64](https://github.com/n64decomp/sm64) — the decompilation this is based on
- Inspired by the Usamune practice ROM

This project is not affiliated with or endorsed by Nintendo. Super Mario 64 is a
trademark of Nintendo. You must own the game to build and use this ROM.
