# Continue here

State of 26 December 2026, version 4.1.3. How to work on this, the rules and the map of the code: [../CLAUDE.md](../CLAUDE.md).

## What is where

| What | Where |
|---|---|
| Source, tests, documentation | this repository, branch `main` |
| The converter | in any folder; `converter/where.sh` prints where |
| The installer | `~/Applications` |
| Converted apps | `/Applications` or the Desktop |
| ARM system libraries (5.8 GB), prepared tools, shell copies, lists for translating ahead, `crashes.log` | `~/Library/Application Support/Intel-Hao-Xcode27` |
| Not in the repository, can be made again | `build/`, `dist/`, `vendor/` |

## Open, in a sensible order

1. **Apps converted before 2.4 have the old file list.** Their helper programs may not get permissions given to the app. `scripts/update-app.sh --seal APP`
   repairs it on a closed app, but macOS then forgets that app's permissions once. Ask first.
2. **Second Mac, begun:** a MacBook Pro from 2016 (Core i7-6700HQ, macOS 26.7.3, build 25G342, OpenCore Legacy Patcher). 4.1.1 was installed with `install.sh` in Terminal, because "Open Anyway" fails there (docs/KNOWN-FAULTS.md). The ARM libraries of 25G429 work on that build
   and a very large SwiftUI app was converted there and works, slowly (no measurements). **Not tried yet:** other apps there, the installer's window there, the real 5.8 GB download followed from start to end, a Mac without Command Line Tools.
   **The most useful help from others.**
   **Older macOS, looked at but not tried:** all that our four libraries import is also in the SDK of macOS 15.4 (compared symbol by symbol), though they are built for 26.0. The tables of the translator already belong to another build than the Macs we use.
   Open: the ARM libraries are those of 26 and would have to be those of the older system; the Metal and Swift parts; `install.sh` only warns in its log on other versions, and the self-test comes after the 5.8 GB download. Needs an Intel Mac or a second volume with macOS 15.
3. **Speed, ideas:** each process copies a library's code into memory of its own before checking it; one checked copy for all would save memory and time, but touches the protection above. Two searches of
   a library's code at the start could become one. Callbacks (232 ns) could save fewer registers.
   On the MacBook of 2016 everything feels slow. Drawing is macOS's own work and calls are no longer dear, so look at the Mac first: `scripts/measure/slow-mac.sh` was written for that; its report is still missing.
4. **Programs that still cannot start ARM-only tools:** `make`, `xargs`, `system()`, `popen()` and other makers' Intel programs.
5. **Graphics:** tried with a Radeon Pro 5700 XT and, the graphics part alone, a Radeon Pro 450. Others (Vega, cards with 4 to 8 GB) are worth a run of `tests/metal.m`, `tests/metal_copies.m` and `scripts/measure/card_memory.m`.
   The copies on the card have not met a real app yet that needs them: the next graphics app that does not ask for `hasUnifiedMemory` is the test (`hao_metal_copies_stats` counts them).
6. **Known faults:** generic code with `Float16`; see KNOWN-FAULTS.md, Limits.

## When an app has a new version

Convert the new original with the converter; the old copy is replaced and goes to the Trash. macOS asks for its permissions again, because the new copy
has a new signature.
