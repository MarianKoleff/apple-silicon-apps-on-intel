# Briefing for Claude Code (and for people)

You are continuing a project that makes Apple-silicon-only Mac apps run on Intel Macs. This page is what the last session would tell you if it could. Read it to the end, then
[docs/CONTINUE.md](docs/CONTINUE.md) for the open points. Read the other documents when a task needs them; the table at the end says which.

## The idea in one minute

1. The **converter** (`converter/prepare-app.sh`) copies an app and puts a small Intel program (a stub) into every ARM program in it, plus our translator, `HaoRuntime/libhao.dylib`. The app is then signed on this Mac.
2. macOS starts the Intel stub. It loads `libhao`, which maps the ARM part of the same file and **translates it block by block while it runs** (`runtime/src/jit.c`).
3. Calls into macOS go to the Mac's own Intel libraries, through bridges that convert arguments, structures, callbacks and Swift values. Libraries that must be ARM come from Apple's ARM system libraries, which the
   **installer** downloads once.
4. So most faults are one of three: an ARM instruction translated wrongly or slowly; a value handed over in the wrong form; something that differs between ARM and Intel macOS (page size, signatures, missing functions).

## First steps

- Needs: an Intel Mac, macOS 26, Command Line Tools. On an Apple silicon Mac you can read and edit, but not test.
- `scripts/get-ipsw.sh` (a download, once), `scripts/build.sh kit` (translator only), `scripts/build.sh` (everything), then `tests/run.sh`. The tests need the ARM system libraries that the installer puts in place
  (5.8 GB from Apple). Ask before any download.
- `sw_vers`: another build than 25G429? Run all tests before you believe anything else. Many tables in `runtime/src/*_gen.inc` belong to certain builds of macOS. For others the translator falls back to general ways.
- Ask what the person wants: a certain app to run, more speed, or an open point.

## Rules

These hold unless the person you work for decides otherwise in plain words, knowing what it costs.

1. **Fix the class, never the app.** No app's name or identifier in the code. If a fix only helps one app, the cause has not been found yet.
2. **SIP stays on, no kernel extension, Gatekeeper is respected.** Never advise turning them off.
3. **Do not weaken the protections in the translator:** code is never writable and executable at once (W^X), and for programs that require library validation only libraries with a checked signature are used
   (`guest_sig.c`, `libval.c`, `hao_aot_system_only`). What was checked must be what runs. Shortcuts there would let any program run code with the app's camera and microphone rights.
4. **No translated code is kept in the home folder** between starts, for the same reason. The `ahead` lists hold only places in libraries.
5. **Never test on the installed app.** Copy it (`cp -Rc`), measure the copy, unregister it afterwards (`lsregister -u`). A copy can still take over links and sign-ins of the real app: say so before you open one with a window.
6. **Memory is exact at every instruction.** A signal or fault can come anywhere, so ARM registers and memory must be right there. All tricks with registers keep this promise.
7. No Apple software, no converted app and no GPL code in this repository; credit whoever found something out (NOTICE.md). No names of single apps, people, accounts or home folders in code, notes or commit messages; say "an Electron app".
8. It is somebody's Mac: ask before stopping their programs, downloading, or installing; do not answer macOS's permission questions for them; remove your test files, builds and crash reports when done.

## An app does not work

1. Look the symptom up in [docs/KNOWN-FAULTS.md](docs/KNOWN-FAULTS.md).
2. Read `~/Library/Application Support/Intel-Hao-Xcode27/crashes.log`. It names the place in the app's code and the ARM registers. macOS's crash reports show only our side. Then the app's own log and macOS's.
   Do not trust the error text in the app's window.
3. **Reduce it to a small program** of a few lines in `tests/`. Seconds instead of minutes per try. This is where most of the time is won.
4. Compare three ways: native Intel build, translated without your fix, translated with it. If the second one does not fail, the test does not show the fault.
5. Fix it, add the test to `tests/run.sh`, then try the real app for longer than the last crash took. Expect the next fault behind it; one feature once needed five fixes.

Useful reflexes: a register that should hold an object and holds 1, 2 or 9 is Swift's "nothing" in the other processor's form (`swiftvalue.c`). `SIGILL` without a note is often a full stack. "Different Team IDs", -67054 or
`tccd` messages mean signatures, not translation. A program that is thirty times slower has probably lost the right to translate at all (`crashes.log` says so).

## An app is slow

1. Measure first: [docs/PERFORMANCE.md](docs/PERFORMANCE.md), `scripts/measure/compare.py`. Same copy of the app, both versions in turn, several rounds. Compare checksums of what you compare.
2. Ask what is missing before you tune: `scripts/coverage.py APP` lists instructions without a fast form. One missing instruction once cost half the time.
3. Look at every single run, not only at medians. Our worst fault made one start in eight ten times slower and passed all tests.
4. Biggest wins so far, in order: translating libraries ahead on spare processors, values kept in registers across blocks, fast forms for missing instructions, fewer processor faults, our own symbol tables. More of the
   same gives less now; look for work that is done again and again in every process.

## Changing translated code safely

`jit.c` is where one wrong line gives a wrong number once a day. After every change there: `tests/run.sh`, then `tests/chains.py`, `tests/vectors.py` and `tests/fpmodes.py` with **new** seeds, several at once, then `scripts/coverage.py --try` on whole
apps, then the load test, three copies side by side. A failing chain is cut down by `scripts/measure/shrink.py`. The full table is in PERFORMANCE.md. `HAO_INTERP=1` runs a test program without translated code: if that is right and the
translated answer is not, the fault is in `jit*.c` or `x86_emit.c`.

## Traps that cost us the most

- Replace a library in use by a new file and `mv`; writing into it ends every later start with "Code Signature Invalid".
- Never allocate memory while holding a translator lock: the app may bring its own allocator, which calls us back. New locks also belong into the `*_fork_child` functions. `libhao` must not have thread-local variables.
- Never let many threads write the same byte in translated code. Read first, write once.
- macOS remembers one signer per file: the Intel part is registered first (`hao_codesig_intel_first`).
- Signed apps ignore the `HAO_...` switches on purpose. Use a build of your own in a copy.
- Seconds lie on a warm Mac: compare processor cycles for long work. And look at what an app draws; black is fast.
- A test that ran 0 rounds also reports no error, and a copy that failed leaves the old version to be measured.
- Python of an app writes cache files into it and breaks its file list: `-B`, or a copy.
- Sign outside folders that iCloud syncs (or in one ending in `.nosync`).
- In Apple's ARM assembler `;` starts a comment.
- A fault whose signal is blocked hangs its thread for ever, without a word. And macOS writing into a protected page (`read`) does not fault, it fails: new calls of that kind belong into `metal_writes.c`.
- A graphics driver keeps what you attach to its objects: a texture view attached to its own texture keeps both for ever.
- Use `hao_realpath`, not `realpath`: locked-in tools may not look at the folders above them.

## Map of the code

| Where | What |
|---|---|
| `converter/` | `prepare-app.sh` (the conversion), `ConverterApp.swift` (window), `seal.py` (the app's file list), `launch-info.py`, `prepare-program.sh` (tools an app starts), `AppUpdateSaver.swift` and `guard-updates.sh` (new versions) |
| `installer/` | `InstallerApp.swift`, `install.sh`, `payload/scripts` (download of Apple's libraries) |
| `runtime/src/runtime.c`, `main.c`, `opts.c` | start, main loop, notes in `crashes.log`, switches |
| `jit.c`, `jit_fp.inc`, `jit_vf.inc`, `jit_simd.inc`, `x86_emit.c`, `ahead.inc` | translation, registers, floating point where ARM and Intel differ, Intel encoder, translating ahead |
| `metal_gate.c`, `metal.m` | graphics on cards that are not Apple's (`libhao_metal.dylib`) |
| `metal_copies.m`, `metal_writes.c`, `metal_hooks.h` | copies of shared buffers in the card's own memory; who writes into them |
| `a64_interp.c`, `a64_fp.c`, `a64_simd.c` | the interpreter: slow and right, the reference for tests |
| `macho.c`, `dsc.c`, `sysimage.c` | loading ARM files, Apple's ARM libraries, symbols of macOS's libraries |
| `bridge.c`, `abi.c`, `interpose.c`, `callbacks.c`, `fnslots.c`, `blocks.c`, `objc.c` | calls in both directions |
| `swift*.c`, `swmd_*.c` | Swift: calls, values, types |
| `signals.c`, `unwind.c`, `machthread.c`, `pagesize.c` | signals, exceptions, threads, 16 KB pages |
| `libval.c`, `guest_sig.c`, `process_identity.c`, `shell_exec.c` | signatures, who a process is, tools started through shells |
| `*_gen.inc` | generated tables; upstream's generator is not public, so do not edit them by hand |
| `tests/`, `scripts/measure/` | [tests/README.md](tests/README.md), [docs/PERFORMANCE.md](docs/PERFORMANCE.md) |

Our changes to upstream are marked `LOCAL`; `git diff $(git rev-list --max-parents=0 HEAD) -- runtime` shows them all.

## Finishing a piece of work

1. `scripts/build.sh`, then the four test scripts: `run.sh` first, `converter.sh`, `installer.sh` and `updates.sh` side by side.
2. `VERSION`, an entry in `CHANGELOG.md` (what was wrong, for whom, how found), the row in KNOWN-FAULTS.md, and the lesson in LEARNINGS.md, **dead ends too**. Knowledge that is only in a chat is lost.
3. `scripts/install-local.sh` puts it on this Mac and into all closed converted apps, without a new conversion. Permissions stay.
4. A release: `gh release create vX.Y.Z` with the `.dmg` from `dist/` and its SHA-256. `build.sh` stops if a file names folders of the Mac it was built on; look into the image all the same.
5. Say honestly what was not tested.

## Which document when

| Question | Document |
|---|---|
| Why is it built like this? | [HOW-IT-WORKS.md](docs/HOW-IT-WORKS.md) |
| Has somebody tried this already? | [LEARNINGS.md](docs/LEARNINGS.md), "Dead ends" and "Tried and dropped" |
| Why does this app fail? | [KNOWN-FAULTS.md](docs/KNOWN-FAULTS.md), [DEBUGGING.md](docs/DEBUGGING.md) |
| How do I measure? | [PERFORMANCE.md](docs/PERFORMANCE.md) |
| What is next? | [CONTINUE.md](docs/CONTINUE.md) |
