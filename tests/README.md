# Tests

`tests/run.sh` builds these programs for ARM, prepares them like a converted app and runs them (about a minute).

| File | Checks |
|---|---|
| `j2.c`, `race.c`, `churn.c`, `announce.c`, `mt.c` | code generated at run time: rewriting, every way of announcing it, unmapping, threads, reuse of space |
| `al.c` | 16 KB alignment |
| `page_size.c` | 16 KB pages from every source, numbers of pages, mappings and what is given back (Bun, browsers) |
| `zone.m`, `zone2.m` | apps with their own memory allocator |
| `zone_speed.m` | the same, called without faults; prints times (`zone_speed none`: without an own allocator) |
| `fork_run.c`, `fork_exec.c` | `fork` |
| `spawn.c`, `arm_tool.c` | an ARM-only tool started by a converted app |
| `cxx.cpp` | C++ library, exceptions, threads |
| `sandbox_main.c`, `sandbox_lib.cpp` | C++ library loaded after entering a sandbox |
| `async_long.swift` | asynchronous loops of 4000 steps that never have to wait, optimised and unoptimised, compared with an Intel build |
| `deep_stack.swift` | a program that calls itself without end through macOS: a note in `crashes.log` |
| `many-key-paths.sh` | writes an app that reads 1300 values through key paths, then a few whose getters only call macOS |
| `many-types.sh` | writes an app with as many Swift types as asked for |
| `struct_results.m` | C functions that take or give structures |
| `optional_ring.swift` | lists of values that are optional twice, optimised and unoptimised |
| `enum_optionals.swift` | "nothing" around an app's own enum, optimised and unoptimised, compared with an Intel build |
| `optionals_through.swift` | such values handed through Combine, SwiftUI, tasks and collections, likewise |
| `types_in_setup.swift` | Swift types that need each other while being set up |
| `missing_values.swift` | "nothing" in 260 shapes of values |
| `video_quality.m` | video encoders asked for a quality |
| `float_literal.swift` | Swift literals in generic code, Float16 |
| `async_values.swift` | the end of asynchronous sequences of optional objects, compared with an Intel build |
| `key_paths.swift` | Swift key paths to stored and computed properties, compared with an Intel build |
| `vectors.py`, `plain_ops.c`, `floats.c`, `fcmp.c`, `fpmix.c` | single instructions with random and special operands: translated and interpreted, the same answers |
| `chains.py SEED` | 300 random programs of 6 to 40 instructions on the same registers, with branches and loops, likewise |
| `fpmodes.py SEED [quiet]` | floating point: every form in nine modes with NaNs, infinities and the smallest numbers, likewise |
| `metal.m` | graphics on a card that is not Apple's: shaders that read their target, the order of concurrent encoders, barriers inside one |
| `metal_copies.m SEED ROUNDS` | copies of shared buffers in the card's memory: random programs in which the card, the program and macOS read and write them, compared with a model |
| `signal_vectors.c` | a signal handler changes a vector register in the middle of a loop |
| `branches.c`, `pairs.c` | branches, loops and calls between blocks; pairs of registers |
| `ahead.sh`, `ahead.py`, `crowd.c` | lists of blocks translated ahead: used, damaged, and what marking them costs threads |
| `messages.m` | messages and the Objective-C runtime's helpers where a shortcut could go wrong: blocks as objects, exceptions through `super`, `+initialize` that throws, methods swapped later, forwarding, faults inside macOS, signals at any moment |
| `callbacks.py`, `pointers.m`, `no_table.c` | methods, blocks and functions handed to macOS; a library without a list of its functions |
| `sysimage.c` | addresses and names in macOS's libraries as `dladdr` and `dlsym` give them |
| `lockdown.c` | a tool that the app locks in with `sandbox-exec`: it runs, and may read and write nothing more |
| `damaged.c` | a signed library with one changed bit is refused |
| `date_components.swift` | Swift functions with more than 16 stack arguments: dates, compared with an Intel build |

`tests/converter.sh` checks the converter without its window (35 checks; `named.c` shows how macOS names the app). `tests/installer.sh` does a first installation
in an empty home folder, with `fake-ipsw.sh` for the download (26 checks); `tests/installer.sh window` opens the window on it.
Both need `dist/`.

By hand, three at once and more than once: `electron_stress.js` (JavaScript and WebAssembly load for an Electron or Chromium app, sent with `cdp_eval.py`
over the debugging port), `pictures.js` (pictures, sound, compression: the same checksums with two versions of the translator), `webgl.js` (the same for the graphics card, in the app that `electron_bench.py` makes) and `na.c`. See docs/PERFORMANCE.md.

`tests/updates.sh` (42 checks, 10 seconds) checks how new versions of converted apps are caught, checked and saved: `check_update.m` does what Squirrel, Tauri and Google's installer do, `feed_tool.swift`
signs files as Sparkle's maker does. It needs `build/kit`, uses a web server on this Mac only and shows no window.
