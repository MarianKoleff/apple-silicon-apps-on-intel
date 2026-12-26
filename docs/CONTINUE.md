# Continue here

State of 26 December 2026, version 4.1. How to work on this, the rules and the map of the code: [../CLAUDE.md](../CLAUDE.md).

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
2. **Not tried yet:** a second Mac, another Intel processor, another build of macOS, the real 5.8 GB download through the window installer, a Mac without Command Line Tools.
   **The most useful help from others.**
3. **Speed, ideas:** each process copies a library's code into memory of its own before checking it; one checked copy for all would save memory and time, but touches the protection above. Two searches of
   a library's code at the start could become one. Callbacks could save fewer registers.
4. **Programs that still cannot start ARM-only tools:** `make`, `xargs`, `system()`, `popen()` and other makers' Intel programs.
5. **Graphics:** tried with one AMD card. Others (older ones with 64 lanes, Intel's own graphics) are worth a run of `tests/metal.m`. Buffers in main memory are slow for a card (LEARNINGS, 4.1): an app that takes for granted that
   memory is shared would gain a lot if they were kept on the card, but every write of the app into them must be noticed.
6. **Known faults:** generic code with `Float16`; see KNOWN-FAULTS.md, Limits.

## When an app has a new version

Convert the new original with the converter; the old copy is replaced and goes to the Trash. macOS asks for its permissions again, because the new copy
has a new signature.
