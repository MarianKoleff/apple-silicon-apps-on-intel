# Changelog

Converter and installer share one version number (`VERSION`). Raise it for every build that leaves this repository.

## 4.1.4 (2026-12-27)

- **Python tools that an app fetches find their packages** (`ModuleNotFoundError` right after a successful download). An ARM-only tool runs as a prepared copy from another folder, and asked macOS for its own path it got that folder. A Python in an
  environment of its own (`bin/python` is a link, as `uvx`, `uv` and `venv` make it) recognises the environment only by that path. It went well when the app named the full path, because Python then looks there, and failed when it started plain
  `python`. The tool now hears the path it was started by, as natively; only a path that leads to the original of the copy is believed.
- Found with a connector of an Electron app that runs `uvx --from PACKAGE python -c ...`. Two new tests: started by bare name from the app, and from a shell script.
- Existing apps need no new conversion.

## 4.1.3 (2026-12-26)

- **Calls from an app into macOS cost less.** Nanoseconds on an iMac of 2020, before / now (native Intel): a CoreFoundation function 64 / 21 (4), retain and release 138 / 42 (18), making and freeing an object 322 / 124 (71), a message to an
  object of macOS 68 / 44 (2), to the app's own object 35 / 26 (2), through `super` 87 / 50 (4). Three causes: every message left the translated code and came back; every call had all its registers searched for blocks, also `retain`; and for
  each object the same question was asked several times.
- **No more processor faults from numbers that look like addresses.** Swift passes two small numbers in one register; read as an address they point into empty space. The search for blocks tried each and took a fault, twice. Reading and writing JSON:
  10,000 faults a second before, none now.
- **What it does not change:** apps that mostly draw. An interface in SwiftUI or AppKit was already as fast as native (that work is macOS's own), and an Electron app starts and runs as before. An app gains where it calls macOS in small steps:
  2 % for JSON in Swift.
- New test `tests/messages.m` (59,000 checks: blocks as objects, exceptions through `super`, methods swapped later, faults inside macOS, signals at any moment). New measurements: `scripts/measure/crossings.m` (each kind of call),
  `interface.swift` (an app's interface), `slow-mac.sh` (one report about a slow Mac and one app on it).
- Not tried: the gain on the MacBook Pro of 2016.
- Existing apps need no new conversion.

## 4.1.2 (2026-12-26)

- **The converter no longer seems to hang at 36 %.** Some apps mark all their files as executable; the converter started a separate check for each of over a thousand texts and pictures, and showed nothing meanwhile. It now reads the first four bytes of each
  file and checks only programs. For an app of 790 MB: 0.1 seconds instead of 16 on a fast iMac, where an old MacBook Pro looked stuck. The programs found are the same.
- The progress bar follows the size of the programs, not their number.
- Tried on a second Mac: on the MacBook Pro of 2016 (macOS 26.7.3) a very large SwiftUI app was converted with 4.1.1 and works. It is slow there.
- Existing apps need no new conversion.

## 4.1.1 (2026-12-26)

- **Shared buffers get a copy in the graphics card's own memory** (`runtime/src/metal_copies.m`, `metal_writes.c`). Apple silicon has one memory, so programs made only for it keep everything in shared buffers. A card reads those over the
  bus, 8 to 35 times slower than its own memory. A buffer that the card only reads and nobody changes is now copied to the card by itself. The app's own buffer always stays the current one: its pages are write-protected while a copy is in use,
  so the first change, by the program, by macOS or by the card, ends the use of the copy.
  - Gain in our test programs on a Radeon Pro 5700 XT (16 GB) / Radeon Pro 450 (2 GB): a still 3D model 10 / 5.5 times faster, a model that changes for every picture 1.7 / 1.7, a language model 4.5 / 1.1. This is all these cards can give:
    the same as with the data put on the card by hand. 20,000 tiny draws cost 0.3 / 1 ms more.
  - **Apps that ask whether the card has a memory of its own gain nothing**, because they do this themselves. Every large app we looked at asks. It is meant for those that do not.
  - Cards with 2 to 8 GB: at least a quarter of the card, 512 MB or more, stays free, counted over all programs. Copies that are no longer read make room for new ones, and all give way before the app allocates something large.
- **Barriers inside a concurrent compute encoder hold on AMD cards.** With the usual barrier for buffers the next step started too early in over 90 of 100 cases on the Radeon Pro 5700 XT; results were silently wrong. The barrier now names
  textures as well, which holds. (The Radeon Pro 450 does not have this fault.) In 4.1 only the order *between* encoders was repaired.
- **Memory leak on the graphics card, new in 4.1:** targets that a shader reads were never given back if they had several layers. A renderer lost about 200 MB for each picture; long animations would have run out of memory, and heavy pictures came out empty.
- A thread that blocked the signals for processor faults and then met one hung for ever. These two signals are no longer really blocked.
- New tests: `metal_copies.m` (random programs, compared with a model on the processor; with a deliberately broken version it finds the faults), barriers in `metal.m`; `scripts/measure/card_memory.m` measures what a card can gain.
- Tried on two Macs for the first time: the graphics part also on a MacBook Pro of 2016 (Radeon Pro 450, macOS 26.7.3). Not tried: other cards, the whole translator on that MacBook.
- Existing apps need no new conversion.

## 4.1 (2026-12-26)

- **Floating point in vectors is translated natively in every mode.** Programs that render or simulate run their threads with "flush to zero" on (`FPCR.FZ`). Every vector operation of such a thread went through the slow, exact way, about a
  hundred times slower. Now the Intel instruction runs first and only its result is checked; what ARM would answer differently (NaNs, the smallest numbers, the order of signs) is repaired behind the block
  (`runtime/src/jit_vf.inc`). A path tracer needs about a quarter of the processor cycles (524 to 145 billion in the test, measured by seconds up to ten times faster), with the same picture bit for bit. Simulations gain 2 to 10 %.
- **Graphics on AMD cards** (`runtime/src/metal.m`, a library of its own, `libhao_metal.dylib`, loaded only when an app asks for a graphics processor that is not Apple's):
  - Shaders that read the target they draw into (`[[color(n)]]` as an input) always got 0 on these cards; a deferred renderer gave black pictures. They now read it as a texture behind a barrier.
  - One concurrent compute encoder after another: AMD's driver drops the order Metal promises, and results are silently wrong. A barrier at the start of each brings it back, at no measurable cost.
  - Textures in tile memory, which these cards do not have, become ordinary ones.
  - Built on what llama.cpp, iRon-Llama, ToshLLM and DigUp found out: [NOTICE.md](NOTICE.md).
- **The installer from the internet no longer waits for ever.** Opened from a downloaded image, it started its download helper straight from there. macOS holds back a program with the mark of a download until somebody answers a question that
  does not name the installer; the window only said "working". Its script for checking the download was held back the same way. The helper is now copied first and its checksum compared, and scripts of the image are only read. If nothing arrives for a while, the window says so.
- New tests: `fpmodes.py` (every floating point form in nine modes with odd numbers, with and without use of the flags), `metal.m`; `installer.sh` now runs with the mark of a download.
- Tried before release: the finished image, marked as downloaded, installed to the end in an empty home folder; the four test suites (177 checks); 12 new random seeds; every block of three large apps; two rounds of three
  Electron apps under load. Not tried: another Mac, another graphics card, a Mac without Command Line Tools.
- Found with a 3D app. Existing apps need no new conversion.

## 4.0.1 (2026-12-26)

- **Tools that an app locks in start again.** Apps with AI agents start their tools (Python, FFmpeg) through macOS's `sandbox-exec` with strict rules of their own: "deny everything but these folders". Those rules
  cannot know of the translator, so macOS refused it to the tool, which ended at once ("Library not loaded: ... libhao.dylib ... blocked by sandbox"). A converted app now adds one right to such rules: to read
  the translator and Apple's ARM libraries. Nothing else can be read, and nothing written (`runtime/src/arm_program.h`, `arm_sandbox`; `tests/lockdown.c` checks both). In every version before.
- Inside such a lock `realpath` is refused, because it asks about every folder above a file. The translator then found neither the ARM libraries nor a tool's own (Python extensions). It now takes the path of the opened file, as
  macOS's loader does (`runtime/include/hao/path.h`).
- Tools with ARM code only can be started that way, too.
- The first version to download as a disk image. The translator no longer contains the paths of the Mac it was built on.
- Found with an Electron app whose agent runs Python and FFmpeg. Existing apps need no new conversion.

## 4.0 (2026-12-26)

**Speed.** Electron apps start in about 40 % of the time, a new browser tab opens in 73 instead of 1,272 ms, pages run two to four times faster, and command-line tools in apps up to four times. Numbers and
how to measure: [docs/PERFORMANCE.md](docs/PERFORMANCE.md); how it works: [docs/HOW-IT-WORKS.md](docs/HOW-IT-WORKS.md), "Speed". All of it is in the translator, for every converted app.

- **Libraries are translated ahead** on spare processors, from a list of the places earlier processes needed (`runtime/src/ahead.inc`). Only places are stored, no code. An app learns during its first launches.
- **Values stay in registers** within and between blocks: whole numbers, floating point and vectors (`jit.c`, `jit_fp.inc`, `xren` in `x86_emit.c`).
- **Instructions that took the slow way** have fast forms: fused multiply-add, JavaScript's number conversion, SHA, ordered loads, structure loads, many vector operations (`jit_simd.inc`).
- **Calls between app and macOS** cost a third to a half less; libraries without a list of functions no longer cause a processor fault for each call.
- **Libraries load faster:** signatures are checked by several threads, names in macOS's libraries looked up in tables of our own (`sysimage.c`).

Fixed:
- `FCVTZS` with 31 fraction bits gave a wrong result for large numbers.
- A converted program that had been started by hand through `hao` ran without its rights and thirty times slower afterwards, until macOS forgot the file (`hao_codesig_intel_first`).
- `crashes.log` says so when a program has to run without translated code.

Tests and tools: `vectors.py` (534 instruction forms), `chains.py` (random programs), `signal_vectors.c`, `crowd.c`, `damaged.c`, `no_table.c`, `pictures.js`, `ahead.sh` and others; `scripts/measure/` compares versions in any app,
`scripts/coverage.py` finds missing instructions and tries every block of an app.

The notes speak of kinds of apps now, not of single ones ([docs/KNOWN-FAULTS.md](docs/KNOWN-FAULTS.md), before: APPS.md).

- Existing apps need no new conversion: `scripts/update-app.sh`.

## 3.4 (2026-12-26)

Found with an Electron app: asked to update, it downloaded the version and then seemed to do nothing.

- **A panel in the corner shows at once that the new version is being saved** or downloaded; before, a minute could pass without a sign. If saving fails, it says why.
- **Saving is about twice as fast** (an app of 800 MB: 20 instead of 42 seconds for the packing), for a file 7 % larger.
- **Pressing Update again shows the saved version again,** with "Quit … and Convert", in a panel that goes away after 25 seconds. Before, nothing happened.
- **New versions go to Downloads and nowhere else**. The hidden folder used when macOS refused Downloads is gone; a message says so instead.
- Seen in daily use: new versions of an Electron app and of a browser were caught, saved and converted.

## 3.3 (2026-12-23)

Found with a tool built with Bun, which stopped at start: it asked macOS for the size of a memory page.

- **Apps are told 16 KB pages, as on an ARM Mac** (`runtime/src/pagesize.c`), from every source: `getpagesize`, `sysconf`, `sysctl`, `host_page_size`,
  `vm_page_size` and its kin, the commpage, `TASK_VM_INFO`. What counts in pages (free memory, `mincore`) counts in the same ones; `valloc` starts on one.
- **What an app maps is there in whole 16 KB pages** (`runtime/src/interpose.c`): shared memory, second views, and zeros behind the end of a file.
- **What macOS handed to an app is given back without its neighbours** (`hao_guest_vm_giveback`). Such memory lies on 4 KB pages; the app rounds up to 16 KB.
  Without the last two, the new answer made a browser crash within seconds, though every test passed.
- New test: `tests/page_size.c`. It crashes the version that lacked the last point.

## 3.2 (2026-12-23)

- **Some apps' own installers** have macOS's FileManager exchange the apps, out of reach of 3.1. The protection now hooks the four rename calls for the whole
  process, Apple's code included (`runtime/src/app_move.c`), so it covers every app that exchanges itself in one of these ways.
- `tests/updates.sh`: 5 more checks. With 3.1, the test app was overwritten through FileManager.
- Tried afterwards with a real app of that kind: its own installer was refused, the app stayed converted, and the new version was saved in the Downloads folder.

## 3.1 (2026-12-23)

- **Tauri apps** replace themselves without asking macOS. The converted app would have been overwritten by the ARM-only version. The translator now
  refuses that and saves the new version like the others (`runtime/src/app_update.c`, `hao_trap_rename`).
- `tests/updates.sh`: 13 more checks. They found a gap at once: names relative to an open folder (`renameat`).

## 3.0 (2026-12-23)

Converted apps cannot update themselves, but the new version should at least be at hand.

- **New versions are saved in the Downloads folder** (`converter/AppUpdateSaver.swift`), checked to be newer and from the same maker, once each. A window
  says so and offers "Quit … and Convert".
- **Electron apps** (`runtime/src/app_update.c`): the version Squirrel unpacked and macOS refused is copied before Squirrel deletes it.
- **Apps with Sparkle** (`converter/guard-updates.sh`, `autoupdate.c`): our program takes the place of `Autoupdate` and has the full version downloaded.
- **The converter opens `.zip`, `.dmg` and `.tar.*` files** with one app in them, and asks Gatekeeper when the file is marked as downloaded.
- New test: `tests/updates.sh` (23 checks); `tests/converter.sh` has 8 more.
- Existing apps need no new conversion: `scripts/update-app.sh`.

## 2.9 (2026-12-22)

Found with a large Swift app that crashed while playing sound in pieces: the thread ran out of stack.

- **Long asynchronous loops need no more stack** (`runtime/src/runtime.c`, `expected_async_resume`, `native_async_fn`, `resume_async_tail`). Swift's
  async functions end by jumping to the next one, so a `for await` over elements that are ready never grows the stack. In the translation each jump from
  macOS into the app kept about 2.7 KB; only a jump straight back to the caller's own continuation did not. A worker thread has 512 KB, so about 190
  such steps ended the program. Now every jump of a macOS async function into the app goes on at the same place.
- **The second word of a result survives such a jump** (`runtime/src/bridge_x86_64.S`). It was saved after its register had been used for a check.
- **A thread that runs out of stack leaves a note** (`stack_low`). macOS stops such a program at once, no signal arrives, so `crashes.log` stayed empty. The
  note is written while there are 40 KB left.
- New tests: `async_long.swift` (17 kinds of loops, up to 4000 steps; 9 of them crashed in 2.8, optimised or not), `deep_stack.swift`.
- Existing apps need no new conversion: `scripts/update-app.sh`.

## 2.8 (2026-12-22)

Found with a large SwiftUI app. Two general faults that need each other.

- **An app may have any number of key paths** (`runtime/src/swiftmeta.c`, `dyn_entry`, `dyn_island`). SwiftUI reads values through key paths
  (`@Environment(\.dismiss)`, every property of an observed object). macOS calls the app's getter for each through an entry point made when the key path is
  first used. There was room for 1024; a large app has about 8000. Those past the room took the slow detour for calls to unknown functions. Now there is more
  room whenever it runs out, and entries are found through a table instead of one by one.
- **The detour knows where such a result goes** (`runtime/src/a64_regs.c`, `a64_x8_live_in`). It looks at the function's code for a use of the register that
  holds the result's place. A getter that only calls macOS's own (`dismiss`) never touches it, so the result went to a spare area and SwiftUI read what
  was in its memory before. A call that leaves the program with the register untouched now counts as a use.
- New test: `many-key-paths.sh` (1300 key paths; crashes with 2.7). It also checks that no call takes the detour. Five new cases in
  `runtime/tests/a64/test_imm_cond.c`.
- `tests/run.sh` skipped the Go programs without saying so in macOS's own bash.
- Existing apps need no new conversion: `scripts/update-app.sh`.

## 2.7 (2026-12-22)

Found with a large SwiftUI app. One report, four general faults in how "nothing" is told apart.

- **"Nothing" around an app's own enum is converted** (`runtime/src/swiftvalue/Recipe.c`, `selected_walk`). The translator followed structs, tuples and
  optionals to the word that holds it, and stopped at an enum the app defines itself, like a scroll position `enum { case at(id, offset); case ... }`.
  Its cases without data take the first spare values, the optionals around it the next ones. Up to 64 levels are followed (before: 8).
- **Questions to macOS's plain types are watched too** (`swiftvalue.c`, `watch_tags`). An app's generic type asks `String` or an object reference which spare
  value it holds; that was seen only for optionals and tuples, so the answer was for the Intel form.
- **macOS compares values that are optional twice** (`hao_swift_tolerant_tag`). `==` of an optional asks the type inside it. `CurrentValueSubject<String??>` with
  `removeDuplicates()` crashed. The ready-made types `String?` and `String??` lie in locked memory of macOS's library and had been skipped since 2.6; their
  page is unlocked for the one store, in the app's own process only.
- **Loops over lists of optionals end in unoptimised code** (`swiftcc.c`, `assoc_spelling`, `gc_table`). The result of `IndexingIterator.next()`, and of every other
  function of a generic struct that returns `A.Element`, was never converted: Swift does not resolve that name without its protocol, and the call looked
  ambiguous. A `for` over `[String??]` ran for ever or crashed.
- New tests: `enum_optionals.swift` and `optionals_through.swift` (16 ways through Combine, SwiftUI, tasks, collections), each optimised and not, compared
  with an Intel build.
- Existing apps need no new conversion: `scripts/update-app.sh`.

## 2.6 (2026-12-22)

Found with a very large Swift app (785 MB, one program of 305 MB of code). Four faults, all general.

- **Very large Swift apps start.** The entry points for a program's Swift types were written in one go; more than 8 MB does not fit through the window
  used for writing code. Now in pieces of 64 KB (`runtime/src/swiftmeta.c`).
- **228 more public C functions get their structures right** (`runtime/src/sigdb_public.inc`, made by `scripts/signatures.py` from Apple's headers). The
  table we inherited knows only functions macOS's own programs use. One app calls `mstats()`, whose result was written to address 1.
- **Lists of values that are optional twice no longer crash** (`runtime/src/swiftvalue.c`, "tolerant value witnesses"). This was a known fault since 2.2
  (`[Ref??]`). macOS now copies and releases such values correctly whoever wrote them, also in lists macOS made for the app. All 260 test shapes pass (before: 253).
- The first version of that asked Swift about a type while Swift was still setting up another one, and stopped after four minutes. Now it asks when the
  first value is copied or released. Never released; noted because the trap is easy to fall into again.
- New tests: `many-types.sh`, `struct_results.m`, `optional_ring.swift` (optimised and not), `types_in_setup.swift`.
- Existing apps need no new conversion: `scripts/update-app.sh`.

## 2.5 (2026-12-22)

- **macOS asks for permissions again.** No converted app could ever show "wants to access your Desktop, microphone, ...": macOS refused at once, without a
  question. The file held two parts with two signers, the maker's and ours, and macOS could not say whose app it is. The ARM part now lies outside the
  official table of parts (`converter/seal.py`, `hide_arm`; `runtime/include/hao/fat.h`). Found with a sandboxed app, which said that a file
  on the Desktop "cannot be found". **With the permission given, its settings in a group folder are saved too**; no substitute folder is needed.
- **Video encoders accept a quality** (`runtime/src/videoquality.c`). Encoders on Apple silicon take a quality from 0 to 1, those of an Intel Mac refuse it
  for H.264 and hardware HEVC, and the conversion failed. The translator turns it into a data rate for the picture size and frame rate. A rate the app sets itself wins.
- Existing apps need no new conversion: `scripts/update-app.sh` does both and keeps their permissions.
- New tests: `tests/video_quality.m`, `tests/named.c` (in `tests/converter.sh`). The loader test `test_images` links again (broken since 2.4.2).

## 2.4.3 (2026-12-22)

- **A sandboxed app keeps the exceptions its maker declared** (`hao-embed --sandbox-exceptions`, `com.apple.security.temporary-exception.*`). They were
  dropped because macOS was thought to refuse them in our kind of signature; it honours them (tried with a small program, now a converter test,
  `tests/boxed.c`). Found with an app that declares that it may write anywhere. The converted app may do no more than the original.
- Apps converted before must be converted again to get this; `scripts/update-app.sh` renews only the translator.

## 2.4.2 (2026-12-22)

- **Clearing old translations of generated code is faster** (`runtime/src/jit.c`, `gen_mark`, `gen_drop`). Programs with a JavaScript engine (browsers,
  Electron apps, Node) announce changed code all the time; the translator now knows exactly which addresses have a translation instead of looking up each one.
  One repeated announcement: 1.4 -> 0.2 microseconds in a small program. In Node (V8), making, running and discarding thousands of functions, the step fell from
  484 to about 50 samples of the profile. **The whole run gains little:** 2 to 3 % fewer instructions, about 2 % fewer processor cycles, the same elapsed time within
  the noise. A browser's pages spent 14 to 18 % of their busy start in this step, so more is possible there; not measured yet.
- New test `tests/announce.c`: code rewritten at random and announced in every way must never run in an old version.
- `tests/run.sh` reports a test program that could not be started; it used to show "exit 0".

## 2.4.1 (2026-12-22)

- **The converter works from any folder and under any name.** Converted apps reached its parts through a link into the converter app. After a move the
  link led nowhere, and a converted app could not start an ARM-only tool it had not started before. The parts now lie in the Library
  (`converter/keep-copy.sh`, on the same disk without using space), so the converter can even be deleted.
- **Updates find it** (`converter/where.sh`): the app notes its place each time it is opened; then the usual folders, then Spotlight. It is renewed
  there by its contents only, which needs no administrator, not even in `/Applications/Utilities`. No second converter appears.
- Moved while it is open: the scripts in the Library do the work. Tested with the scripts, not in the window.

## 2.4 (2026-12-22)

- **Helper programs get the permissions given to their app** (`converter/seal.py`). A converted app kept its maker's file list, which no longer fitted the
  converted programs. macOS then did not count a helper to the app: it stayed blocked although Accessibility was on for the app. The converter
  now renews the list and binds the Intel part's signature to it. No check is turned off; a changed file is still noticed.
- A newer translator does not change the app's identity, so permissions stay after `scripts/update-app.sh`.
- Apps converted before 2.4 need `scripts/update-app.sh --seal APP` or a new conversion. macOS then forgets the permissions given to the app, once.
- Not covered: helper programs inside a framework, whose list belongs to an ARM signature that cannot be made again.

## 2.3 (2026-12-22)

Found with an app that starts its tools through shell scripts; for every converted app.

- **ARM tools started by shell scripts run** (`arm_program.h`, `shell_exec.c`, `update-tools.sh`). Apple's own shell refused them with "Bad CPU type in
  executable". Converted apps now start a local copy of the Mac's `bash`, `zsh`, `dash`, `env`, `nice` or `nohup` with a small helper. Apple's programs are
  not touched. This was a known limit since 1.1.
- **Programs are told which ARM instruction sets work** (`hw.optional.arm.FEAT_…`, 30 names in `hostcpu.c`). OpenCV refused to start without
  DotProd. Only sets that `tests/features.c` has checked are named.
- **Libraries whose list of outside functions has no end mark load** (`macho.c`), for example OpenCV's `libzmq`. Apple's loader takes them.
- Checked by hand: an app's own start script, started by a converted program, starts its tool server; `numpy`, `PIL` and
  OpenCV load, and OpenCV writes and reads a video.

## 2.2 (2026-12-22)

Found with a Tauri app (with Node, Python, Go and Bun tools) and with a Chromium browser. All of it is in the translator, converter or
installer, so it applies to every converted app.

- **Converted programs are told "arm64"** (`hostcpu.c`: `uname`, `hw.machine`, `hw.cputype`, `hw.optional.arm64`, `host_info`). Hao gave these answers
  only to apps opened by its own launcher; converted apps heard `x86_64`. An ARM Python therefore fetched Intel packages it cannot load.
  That broke an app's media tools (`numpy`, `PIL`, `cv2`).
- **Swift: absent values in more shapes** (`Recipe.c`, `swiftvalue.c`, `swiftcc.c`). A browser crashed at every start after a sign-in, while decoding
  saved data, then in an endless queue. Now handled: more than two levels of "nothing", generic wrapper structs that ask
  for any of their field's empty values, and calls with several type parameters of which only one matters. New tests: 260 shapes of
  optionals, and decoding through a generic wrapper.
- **Go programs run** (`signals.c`, `macho.c`, `fnslots.c`). Go moves a program to another place from inside a signal handler; the translator now
  first steps to the start of an instruction. Function lists come from the symbol table where the program has no other.
- **Bun programs run**, for example current versions of Claude Code (`interpose.c`, `blocks.c`): the size of `__PAGEZERO`, gaps between the parts of a program.
- **Menu bar icons appear.** The converter puts the translator's start switch into `LSEnvironment` (`launch-info.py`), so the
  process is no longer restarted, which Control Center refused.
- **Tools that converted apps start are updated too** (`update-tools.sh`, run by converter, installer and `scripts/update-app.sh`). Each prepared
  copy kept the translator it was made with.
- `crashes.log` also notes faults, with the place in the app and the registers.
- New: `scripts/update-app.sh APP…` brings closed converted apps up to date. `tests/run.sh` runs side by side (about 45 seconds).

## 2.1 (2026-12-22)

**The installer works like a Mac installer** (`installer/InstallerApp.swift`, SwiftUI; before: an AppleScript with a progress line).

- It comes as a disk image (`dist/….dmg`): open it, double-click the icon. `scripts/make-dmg.sh` makes it; the zip is gone.
- Four steps: Introduction, Components (what is there, what is missing, sizes, free space), Installation, Summary.
- The download of the ARM system libraries shows a bar, the amount, the speed and the time left. The Mac stays awake meanwhile.
- Stop at any time. Completely downloaded files are kept, so the next try is shorter. Try Again after a failure.
- Command Line Tools: Apple's own window shows that download. If it is closed without installing, the installer says so after a minute
  (before: it waited for two hours).
- A lock left by a crash or a power cut no longer blocks every later try.
- Needs 8 GB of free space for the first installation (before: asked for 12).
- New: `tests/installer.sh`, a complete first installation in an empty home folder without downloading anything.
- Xcode is still not installed by it: apps only need Apple's Command Line Tools.

## 2.0 (2026-12-22)

**The converter is a normal Mac app now** (`converter/ConverterApp.swift`, SwiftUI; before: an AppleScript droplet).

- A window: drag an app in, or choose one. Dropping on the icon still works. Several apps are converted one after the other.
- Progress with the current step, and Cancel. A cancelled or failed conversion leaves nothing behind, because the copy is made in a
  folder of our own and moved into place only when it is finished.
- Converted apps are saved in `/Applications`, or on the Desktop where that is not allowed. If the original is in the same folder, the new app
  is called "Name (converted)".
- Afterwards it asks whether to remove the original. Yes moves it to the Trash (never deletes it) and gives the converted app its name.
- An earlier converted copy is replaced and goes to the Trash; not while it is open.
- Clear messages for apps that need no conversion, were converted before, or were changed after signing; the log is one click away.
- Its own icon (`scripts/make-icon.swift`). A picture set in Finder is still kept.
- The installer's self-test leaves no HelloArm app behind.
- New: `tests/converter.sh`.
- Apps converted earlier stay where they are, in `~/Applications/Apple Silicon Apps (converted)`.

## 1.9 (2026-12-22)

Faster start and jumps, found with an Electron app, in every converted app:

- **Lookup of translated code.** Indirect jumps look their target up in a table. Its hash put neighbouring addresses side by side; with
  850,000 blocks a search took 17 steps on average in a model of that table, up to 2,700, and about 30 % of the main thread's time
  in one sample. The new hash takes 2.
- **Fewer switches of code memory.** Each group of translated blocks and each patched jump needs two calls to macOS and a page fault, 15 to 18
  microseconds. The code after a call is now translated together with the call, up to 16 blocks at once (8 before; 24 was not faster), and a jump
  is patched only when it was taken 32 times.
- **Dropping changed code** skips 16 KB at a time where nothing was translated: from 8 % to 1 % of the main thread's time.
- An Electron app, seconds from launch, order 1.8, 1.9, 1.9, 1.8, no profiler:

  | | 1.8 | 1.9 |
  |---|---|---|
  | its own code starts | 10.7, 10.4 | 9.5, 9.9 |
  | menu bar ready | 14.0, 13.9 | 12.3, 12.8 |
  | its helper connected | 19.8, 19.6 | 14.7, 15.3 |
  | its engine ready | 20.5, 20.3 | 18.5, 19.2 |

- A browser, to a fixed line of its log, order 1.9, 1.8, 1.8, 1.9: 18.3 and 18.8 s with 1.9, 20.6 and 21.9 s with 1.8.
- New: `HAO_JIT_MAP` and `scripts/hot-code.py` show which code of an app is hot (docs/DEBUGGING.md).
- `tests/run.sh` compiles side by side: 58 instead of 82 seconds.

## 1.8 (2026-12-22)

- **Crash at the end of an asynchronous sequence of optional objects** (`for await x in publisher.values` where `x` can be empty).
  The last answer, "no more values", is written as 2 on Intel and 1 on Apple silicon. For Combine's
  `AsyncPublisher.Iterator.next()` it was not converted, and the app released an object at address 2. A browser crashed so
  when quitting. Reproduced and fixed in `tests/async_values.swift`, confirmed in the app.
- The same conversion now also finds protocols outside Swift's standard library in two other kinds of calls.
- **Faster start of large Swift apps.** Preparing a key path searched all entry points of the app one by one;
  now a binary search. Reading the call stack no longer searches the list of loaded libraries for every frame.
  In a browser's main thread the two went from 6.2 % to 0.1 % and from 4.3 % to 1.3 % of the start.
- That browser from launch to a fixed line of its log, started in the background, in the order 1.8, 1.7, 1.7, 1.8:
  18.8 and 19.6 s with 1.8, 27.0 and 26.5 s with 1.7. Processor time in the first 44 s fell only from 56 to 53 s. Starts vary: a profiled
  1.7 start earlier that day also took 19 s, a profiled 1.8 start 23 s with another converted app open.
- New tests: `async_values.swift`, `key_paths.swift`.
- `scripts/install-local.sh` skipped a closed app when the calling command mentioned its path. It now looks at running programs only.

## 1.7 (2026-12-22)

Speed. Measured with `tests/zone_speed.m`, nanoseconds per operation in an app with its own memory allocator:

| | 1.6 | 1.7 |
|---|---|---|
| `malloc` + `free` | 21,144 | 430 |
| create and release a string | 15,736 | 980 |
| dictionary with 4 entries | 73,195 | 4,550 |

- **Apps with their own memory allocator** (Chromium and Electron apps): macOS called the allocator's functions through a fault
  each time. It now gets direct entry points. In a browser's graphics process about 40 % of the busy time was spent in those faults.
- **Common C functions** (memory, strings, locks, clocks) are called without searching their arguments for callbacks, in every app:
  `malloc` + `free` without an own allocator went from about 300 to 70 ns.
- Changed JavaScript code is dropped faster (not measured separately).

## 1.6 (2026-12-22)

- **Swift dates work.** System functions with more than 16 arguments on the stack got only the first 16. The best known one
  builds dates from year, month and day (`DateComponents`), so `Calendar.date(from:)` failed always, in every Swift app. In a browser no
  saved tab could be read and the window stayed empty.
- **`crashes.log`**: when an app stops itself or calls a missing system function, the reason and the app's own code locations
  are added to `~/Library/Application Support/Intel-Hao-Xcode27/crashes.log`.
- Correction to 1.4: crash reports do not name the missing function (macOS left the note out in every test on this Mac).
  `crashes.log` does.
- `scripts/install-local.sh` never touches the Xcode 27 runtime.

## 1.5 (2026-12-21)

- **Sandboxed helper processes get the ARM system libraries.** Chromium-based apps (Electron apps, browsers) put
  their helpers into a sandbox before loading their framework; the translator could then no longer open Apple's ARM
  C++ library and silently used the Intel one, whose strings are laid out differently. A browser's helper crashed every
  20 to 40 seconds. The libraries are now opened as soon as a program that imports a sandbox function is loaded.
- A picture given to the converter in Finder survives an update (the 1.4 update removed it).
- Source, build script, tests and notes moved into this repository. `scripts/build.sh` builds both apps from source.

## 1.4 (2026-12-21)

- **Swift number literals in generic code.** Swift code that writes `0.5` in generic code calls a function that Intel
  macOS has only in an 80-bit form. Its absence is the likely cause of a browser's crash after six minutes.
- Swift `Float16`: exponent, significandWidth, init(bitPattern:), infinity, nan, conversion to Double and Float.
- A call to a missing system function writes its name into the crash report (did not work, see 1.6).

## 1.3 (2026-12-21)

- Converted apps go to `Apple Silicon Apps (converted)` (was `Hao Apps`).

## 1.2 (2026-12-21)

- Renamed: Apple Silicon App Converter (was Hao App Converter).
- Converted apps find the converter through one link in Application Support, so it can be renamed or moved.

## 1.1.1 (2026-12-21)

- Installer renamed: Install Apple Silicon Apps on Intel Mac (was Install Hao Apps).

## 1.1 (2026-12-21)

- **Code that an app generates while running** (JavaScript engines, WebAssembly, Wasmtime) is translated, also when
  the app rewrites, moves or frees it. Electron apps run JavaScript at full speed; before, JIT had to be off
  (757 ms instead of 3348 ms in a benchmark).
- Space of discarded generated code is reused, so long sessions do not slow down.
- ARM programs start on 16 KB page boundaries, which V8 checks.
- Apps that install their own memory allocator no longer hang or crash (allocator recursion in the translator).
- `fork` in converted apps works.
- Apple-silicon-only tools that a converted app downloads and starts are prepared automatically on first start.
- Converted apps are self-contained: no launcher wrapper, and they can be moved.

## 1.0 (2026-12-21)

- Drag-and-drop converter and a per-user installer for a clean Mac.
