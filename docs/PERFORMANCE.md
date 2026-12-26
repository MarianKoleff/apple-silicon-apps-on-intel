# Measuring and speed

## What 4.0 gained

Core i9-10910, against 3.4, medians, the same copy of the app with both translators. Times in ms.

| | 3.4 | 4.0 |
|---|---|---|
| Electron: start until the window is there | 5795 | 2142 |
| Electron: another window | 1639 | 481 |
| Browser: start | 7564 | 3631 |
| Browser: a new tab | 1272 | 73 |
| Browser: processor time of the whole test, s | 70.6 | 28.5 |
| Page: integers / floating point | 844 / 190 | 219 / 61 |
| Page: objects / calls | 294 / 360 | 130 / 110 |
| Page: strings / JSON | 373 / 391 | 239 / 241 |
| Page: DOM / canvas / cryptography | 2110 / 287 / 555 | 1236 / 198 / 192 |
| A Bun program says its version | 1070 to 3830 | 400 |
| Node: hashes, zlib, JSON | 8370 | 4340 |
| FFmpeg: MPEG-4 / DNxHD / AAC | 2310 / 7000 / 29680 | 560 / 2520 / 15990 |
| FFmpeg: scaling and sharpening / colour space | 4030 / 3920 | 1730 / 1610 |
| FFmpeg: ProRes (mostly divisions) | 16930 | 15380 |

What the programs wrote was the same byte for byte. An app gets faster over its first few launches, while it learns which code its processes need.

## What 4.1 gained

A 3D app in a copy, against 4.0.1. Billions of processor cycles, because seconds depend on how warm the Mac is. All pictures and simulations were the same bit for bit.

| | 4.0.1 | 4.1 |
|---|---|---|
| Path tracing on the processor (2 samples a pixel) | 524 to 550 | 145 to 149 |
| Rigid bodies | 236 | 222 to 225 |
| Geometry programs | 90 | 88 |
| Drawing with the graphics card, a deferred renderer | black | right, 5 to 6 s (first time longer: shaders) |

## What 4.1.1 gained

Copies of shared buffers in the card's memory, `scripts/measure/card_memory.m`, milliseconds. "Best": everything put on the card by hand.

| | Radeon Pro 5700 XT: 4.1 / 4.1.1 / best | Radeon Pro 450 (2 GB): 4.1 / 4.1.1 / best |
|---|---|---|
| Still 3D model, 6 million triangles | 15.3 / 1.5 / 1.5 | 32.3 / 5.9 / 6.0 |
| Model that changes for every picture | 5.2 / 3.1 / 3.1 | 11.2 / 6.6 / 6.6 |
| Language model of 1 GB, one token | 349 / 77 / 78 | 385 / 352 / 353 |
| 20,000 tiny draws | 1.2 / 1.4 / 1.2 | 2.4 / 3.4 / - |

A 3D app and an Electron app, which look after the card's memory themselves: the same time, the same pictures.

## What 4.1.3 gained

`scripts/measure/crossings.m`, nanoseconds per call, Core i9-10910:

| | Intel | 4.1.2 | 4.1.3 |
|---|---|---|---|
| A function of the app | 1.1 | 3.3 | 3.1 |
| Message to an object of the app | 2.0 | 35 | 26 |
| Method of the app through `super` | 3.8 | 87 | 50 |
| Message to an object of macOS (`-count`) | 1.7 | 68 | 44 |
| `CFArrayGetCount` | 4.3 | 64 | 21 |
| `CFRetain` and `CFRelease` | 18 | 138 | 42 |
| `alloc`, `init`, `release` | 71 | 322 | 124 |
| Block called by macOS | 15 | 232 | 245 |

Whole programs, milliseconds, Intel / 4.1.2 / 4.1.3: 30 rows in SwiftUI laid out and drawn 81 / 81 / 82; 40 rows in AppKit 186 / 190 / 190; JSON in Swift 3.8 / 9.8 / 9.6. An Electron app: the same within 1 to 3 %. So calls were dear, but few apps
spend their time on them.

## How to measure

1. Copy the app: `cp -Rc /Applications/X.app /tmp/X.app`. Never measure or change the installed one, never open a copy that registers URL schemes or shares its settings with the real app.
2. Keep each version of the translator: `cp build/kit/bin/libhao.dylib /tmp/before.dylib`.
3. Compare them in the same copy. Lists of blocks belong to a path, so two copies would not be the same.

       python3 scripts/measure/compare.py browser  /tmp/Browser.app /tmp/before.dylib /tmp/after.dylib
       python3 scripts/measure/electron_bench.py --packages zod,parse5 /Applications/SomeElectron.app /tmp/Bench.app
       python3 scripts/measure/compare.py electron /tmp/Bench.app /tmp/before.dylib /tmp/after.dylib
       python3 scripts/measure/compare.py MacOS/ffmpeg /tmp/X.app /tmp/before.dylib /tmp/after.dylib -- -i in.mov -f avi %O

   `electron_bench.py` makes an app of its own with the Electron of a converted one, for apps that must not be opened as a copy. Programs with the sandbox permission `inherit` cannot be started alone.
   Long work on all processors: compare cycles (`ri_cycles` of `proc_pid_rusage`), not seconds; `pmset -g therm` shows how far the Mac has slowed down.
4. Look at every run, not only the median. One slow run in eight was a fault, not noise.
5. Where does the time go? `scripts/build-profile.sh`, put `build/profile/libhao.dylib` into the copy, start it with stderr in a file, then `scripts/profile-report.py FILE`. It names the
   translator's functions, macOS's and the hot blocks. `HF` lines count processor faults by cause.
   Single costs: `scripts/measure/crossings.m` (calls in both directions), `scripts/measure/interface.swift` (an interface without a window). Build them for both processors, run the ARM one with `build/kit/bin/hao`.
   A slow Mac somewhere else: `scripts/measure/slow-mac.sh APP` writes one report (heat, memory, graphics, translated against native, the app at its start and in use).
6. Which instructions have no fast form? `scripts/coverage.py APP` reads all its programs without running them; those in inner loops count most.

## How to change the translator without breaking it

| Check | What it finds |
|---|---|
| `tests/vectors.py SEED` | an instruction that gives another answer than the interpreter: every form, random and special operands |
| `tests/fpmodes.py SEED [quiet]` | floating point in nine modes with NaNs, infinities and the smallest numbers; `quiet` is the usual way, in which the flags are never read |
| `tests/chains.py SEED` | faults that need several instructions: values kept in registers, branches, loops. Use new seeds, several at once |
| `scripts/measure/shrink.py FILE CHAIN` | the few instructions of a failing chain that matter |
| `scripts/coverage.py --try APP` | blocks the encoder rejects, in the code of whole apps (80 million blocks take about two minutes) |
| `tests/signal_vectors.c`, `mt.c`, `branches.c`, `announce.c`, `race.c` | signals, threads, rewritten code |
| `tests/pictures.js` through `browser.py` (`RAW=1 BENCH=...`) | pictures, sound, compression as checksums: must be the same with both versions |
| `tests/webgl.js` in the app of `electron_bench.py` | the same for the graphics card, through a browser engine |
| `tests/electron_stress.js`, three at once, twice | rare faults under load |
| `tests/run.sh` | all the quick ones |
