# What we learned

Notes from building this, 21 December 2026. Facts were seen on the test Mac unless marked as a guess.

## ARM and Intel macOS differ in more than the processor

- **C++ strings.** Apple's ARM `std::string` puts data first and the size byte last; Intel's does the reverse. The two
  C++ libraries cannot be mixed, so apps get Apple's ARM one. If that quietly fails, the result is a crash far away from
  the cause. A crash in native `libc++.1.dylib` called from app code means: the ARM library was not loaded in that process.
- **Swift's largest float** is 64 bits on ARM and 80 bits on Intel. Generic code with a literal such as `0.5` calls a
  function whose very name contains the size.
- **Float16** has no public Swift API on Intel macOS.
- **Page size.** Programs on ARM are laid out for 16 KB pages. Some check it, and many both have it built in and ask for it. Told 4 KB (until 3.2), the two
  halves of one program disagree: Bun's guard pages shifted a block its own memory code then refused. Told 16 KB, three things must follow. Everything
  counted in pages changes with it (free pages × page size is how Node computes free memory). What the app maps must really be there up to the next 16 KB.
  And what it gives back is rounded up to 16 KB, also for memory macOS placed on 4 KB pages: a browser asks for the processors' load, gets 4 KB and gives back 16.
- **Memory given back by mistake** shows up elsewhere, seconds later and never at the same place, one start in two or three. Two good runs prove nothing; repeat,
  several at once. It was found by logging every map and give-back with its caller and listing give-backs of memory the app had not mapped.
- **Class results in C++** come back through another register, and constructors return a value on ARM only.

- **Hardware differs behind the same function.** Encoders on an Intel Mac know fewer settings. "Not supported" (-12900) is a proper answer there, but apps
  made only for Apple silicon do not expect it. A property that can be read is not one the app has set: check defaults first.

## Wrong values without a crash

- The worst faults are silent. Dates failed in every Swift app, and nothing crashed: a browser just showed an empty window. "It starts and
  stays up" is not a test. Look at the window, and compare results with an Intel build.
- Swift passes many arguments: every `Int?` takes two places. `DateComponents(...)` needs 30, 8 in registers.

- Tables made from what macOS's own programs use have holes that only other makers' apps fall into. Make them from Apple's headers (`scripts/signatures.py`).
  It also compares: of 268 functions in both tables, 10 differ, and none of the 10 matters.
- Which imports an app misses can be known before the first start: `dyld_info -imports`, then look each name up with `dlsym`. Weak ones are mostly
  features of newer systems and harmless; only the required ones count (one large app: 220 missing, 3 required).
- Size alone finds faults: 305 MB of code in one program went past a limit nothing had come near.

## Speed

- Measure first: `sample PID 5`, then add up the time by function. `_sigtramp` high in the list means faults that are handled again
  and again; look at who is above it in the call tree.
- One fault costs about 10 microseconds, a direct entry into app code well under one. Any function pointer macOS calls often must
  be given an entry point when the app hands it over, not when it is first called.
- A search that costs 100 ns matters when it is in front of every `malloc` and lock.
- Benchmarks on a Mac in use vary by a third. Repeat them, and look at a line that should not have changed.

- Compare versions by alternating them (A, B, B, A) without a profiler. A single start before and after said the opposite here.
- Look for searches whose cost grows with the size of the app. They do not show in small test programs.
- A cheap hash of addresses with linear search is a trap: code addresses come in runs. Model it with a realistic number of entries.
- Before comparing builds, compare their checksums. One comparison here ran three times the same file.

### Speed, 4.0 (December 2026)

Finding the cause
- **One missing instruction can cost half the time.** `FMADD`, `FJCVTZS`, SHA-256 and a few vector shifts went through the interpreter. Ask the code of whole apps which are missing
  (`scripts/coverage.py`) instead of waiting for one to show up in a profile.
- Count processor faults by cause. 2,149 per Electron process came from one thing: its framework has no `LC_FUNCTION_STARTS`, so its functions were not recognised.
- `sample` stops a process for so long that it changes the start of one. A runtime that notes its own threads each millisecond (`profile.inc`) does not.
- A search that is linear in macOS's hundreds of libraries is everywhere: `dladdr`, `dlsym(RTLD_DEFAULT)`, re-exports. Our own tables of the shared cache (`sysimage.c`) answer in a fraction.
- A small benchmark of single calls (`objc_msgSend`, a block, `dispatch_sync`) shows in seconds what an app shows in minutes.

What worked in translated code
- Keep values in registers across instructions **and** across blocks, for whole numbers and for vectors. Memory is still written every time, so a signal or a fault finds it exact.
- Fewer bytes are faster by themselves: short exits, addresses relative to one register, rare paths moved behind the block.
- A 16-byte load right after two 8-byte stores to the same place waits for about 12 cycles. Write whole halves in one move.
- Translate ahead on spare processors, from a list of places that earlier processes needed. **Only places are stored, never code**, so a changed list can waste time but not run anything
  (this is the difference to the next chapter). Too long a list is as bad as none: give each entry a score.

Traps
- **Never let all threads write the same byte.** A mark at each block's start made one start in eight ten times slower, and a tight loop forty times. Read first, write only once (`tests/crowd.c`).
  It had passed every test, because the medians of three runs hid it. It was found only by running real programs often and looking at each time.
- **Tests of single instructions cannot find faults between instructions.** Random chains (`tests/chains.py`) found two in an hour that 534 forms with thousands of operands had not.
- Let the encoder refuse what it cannot prove, and then send every block of whole apps through it (`coverage.py --try`). 134 of 81 million were refused, all half-precision arithmetic.
- Bit 0 of an exit's address is a flag: nothing may be written between the alignment and the jump.
- **macOS keeps one signer per file.** Whoever registers the ARM part of a converted program first makes the Intel part unsigned for as long as the file stays in memory (`hao_codesig_intel_first`).
  A test that starts a converted program through `hao` can do that to an installed app.
- A test that ran 0 rounds also reports 0 errors; print the rounds. A copy that failed leaves the old version to be measured; stop at the first error, and compare checksums.
- Running a Python that belongs to an app writes `__pycache__` into it and breaks its file list. Use `-B`, or a copy.
- In Apple's ARM assembler `;` starts a comment. Use `\n`.
- `flock` belongs to the open file: a file port that outlives the descriptor keeps the lock. Unlock before closing.

Tried and dropped
- Large pages for code: macOS gives them only to memory that stays writable. Not worth giving up W^X.
- Searching for "functions whose address is taken" in the background: the start needs the answer before it is there.
- More than 16 blocks in a group, and patching a jump the first time it is taken.
- Counters that all threads raise to know whether anything changed: the counting cost more than the search it saved.

### Speed and graphics, 4.1 (December 2026)

- **Ask which mode the threads run in.** Renderers and physics set "flush to zero" on their threads. All our fast forms were for the default mode, and no test program had ever left it.
- **Compute first, check the result.** One comparison after the operation replaces several before it. Checks of operands are needed only for flags nobody reads.
- **Right answers can hide a huge slowdown.** A missing mask sent every operation to the interpreter: all tests passed, one simulation took 85 instead of 11 seconds. Time several kinds of work after each change, not only the one you are improving.
- **Count processor cycles, not seconds.** Under full load this Mac falls from 3.8 to 2.4 GHz within a second, and to a third after minutes. The same version differed by 40 % in seconds and by 1 % in cycles (`proc_pid_rusage`, `ri_cycles`).
- **Look at the picture.** A renderer that draws black is fast and reports no error.
- **A test must be able to fail.** Our first test of barriers on the AMD card showed no fault even without any barrier, because each step used the same place as the one before. With places far apart the fault was there every time.
- **What others wrote is a lead, not a fact.** "AMD ignores barriers in concurrent encoders" was the common explanation for wrong results. Measured on macOS 26.7: barriers work; what fails is the order between two concurrent encoders, which Metal
  should keep by itself. So one barrier per encoder is enough and nothing has to run one after the other.
- **Main memory is far away from a graphics card** (Radeon Pro 5700 XT): 3.7 GB/s in a row and 33 million reads/s here and there, against 31 GB/s and 1,150 million in its own memory; copying there: 9.6 GB/s. Apps that ask `hasUnifiedMemory` keep their data on
  the card by themselves. Since 4.1.1 the others get it from us, see below.
- **A program from the internet is held back when it is started, not when it is copied.** A disk image we make here has no mark, so our own tests never saw it. Tests of an installer must set the mark themselves.
  Ours then caught the first repair: `ditto --noqtn` keeps the mark on macOS 26, `cp` too; only `xattr -d` removes it.

### Card memory, 4.1.1 (December 2026)

- **Look for the real app before you build.** The copies work and reach all a card can give, but every large app we have asks for `hasUnifiedMemory` and does it by itself (search its programs for that name: a minute). We searched last, not first.
- **Test on the smallest hardware, not the largest.** On 16 GB everything was fast; on 2 GB the first rule gave nothing, because copies nobody read any more kept the space. A pretended limit (`hao_metal_copies_card`) shows this on any card.
- **Where all are read in turn and not all fit, those that are there must stay.** "The longest unused goes" alone would copy everything again for each picture. A copy only goes for a buffer that was read three times while it was not read once.
- **"Barriers work" was only half true** (4.1): we had tested barriers between encoders. Inside one, a barrier for buffers alone fails on the Radeon Pro 5700 XT and holds on the Radeon Pro 450. It showed as a rare fault in the random test, also with 4.1:
  a fault that stays when you take your change away is not yours, and worth more than the one you were looking for.
- **Memory of the card has to be watched as well** (`currentAllocatedSize` every 100 command buffers). A leak of 200 MB per picture passed all tests on a card with 16 GB. Empty pictures in a heavy scene were its only sign, and looked like a limit of the card.
- **Ask the object, not the documentation:** reflection says "reads" for a shader that casts const away; `heapTextureSizeAndAlign` is not for every texture; a forked child gets none of Metal's buffers.
- **Our own calls go through our own hooks.** Allocating or copying inside the hook came back into it and waited for its own lock.

### Calls into macOS, 4.1.3 (December 2026)

- **Measure a whole program before you make a part of it fast.** Calls into macOS became two to three times faster, and an interface, a browser engine and JSON hardly noticed. The table of single costs looked like the answer; it was only an answer.
- **A shortcut may decide less, never something else.** `retain` goes straight to macOS only if the object is no block (its first word says so); everything else takes the old way. The question costs a nanosecond, the full search cost forty.
- **Do not remember methods ourselves.** macOS changes classes behind our back (key-value observing, categories), so `class_getMethodImplementation` is asked every time; it takes 3 ns.
- **Numbers that look like addresses are not rare.** Two 32-bit numbers in one register give a new "page" for every value, so remembering pages never helped. Remember the empty stretch around it, as long as nothing was mapped since (`gap_ask`).
- **A quick check that says "don't know" must pass on what it learned.** Ours met the fault, forgot it, and the full check met it again.
- **Not every object is an address.** Swift marks objects in the top bits (a fixed string has bit 63). Our quick look at "the object's first word" crashed on them, and 77 tests passed all the same; reading the change once more found it. The test for
  it (`marked` in `tests/messages.m`) calls the runtime's helpers as Swift for macOS 13 and later does.
- A fault costs about 2 us on this iMac, not the 10 to 20 our notes said (that was under Rosetta). Measure before you count on a gain.

- **The "executable" mark says nothing about a file.** An app had it on 1,035 files, 11 of them programs. Look at the first four bytes before starting a tool for a file. And a step that can be long on a slow Mac must show movement: somebody took this one for a hang.
- **An app that is ended without a crash report: look for who ended it.** `log show` for the ten seconds around it, with `syspolicyd`, `CoreServicesUIAgent` and `amfid`. An installer that did not open on a patched Mac looked like a broken
  signature or our own fault; the log named a password question that this Mac cannot ask.

## Keeping translations between starts (tried on 2026-12-22, branch `keep-translations`)

- It works technically: a list of the blocks that ran, in order, gives a cache of 150 MB for Electron in 4 seconds. The whole library would be
  about 1 GB.
- The gain is small: an estimated half to one second of an Electron app's start, from profiles. The first timing said more, but it ran with `HAO_JIT_MAP`, whose cost
  depends on the number of blocks. The comparison of 8, 16 and 24 blocks per group in 1.9 had the same flaw; it only shows no large difference.
- It collides with a protection we keep. Chromium-based apps require library validation. For such programs hao checks the signature of every ARM
  library and takes no cache that the user's own programs could write (`guest_sig.c`, `hao_aot_system_only`). A cache in the home folder would let
  any program run code inside the app, with its camera and microphone rights. An early prototype skipped this check in local tests; it was
  never released.
- The clean way is a cache made and owned by root (`HAO_AOT_SYS_DIR`), which needs an administrator password and a privileged helper.
- `disable-library-validation` in a converted app's signature is only there to load libhao; the maker's own setting still applies afterwards.

## The window apps

- Do not edit a test app's `Info.plist`: the signature covers it and `hao-embed` refuses the app, as it should.
- A shell script stops at once only when its long commands run in the background with `wait`; a trap waits for a foreground command.
- `~/.Trash` is closed to scripts. `NSWorkspace.recycle` and `FileManager.trashItem` work from the app.
- `ditto --clone` copies within a disk in seconds; across disks it falls back to a normal copy.
- Output of a script inside our script can contain lines that look like ours: the converter's `DONE:` made a failed installer test look
  like a success. Such output is indented now.
- Finder saves a window's size in `.DS_Store` only after the window was closed and opened again.
- A command-line program can look at `ps -o comm=` for Apple's Command Line Tools window; `xcode-select --install` returns at once.
- Converting from a test build puts that build's parts into the shared `converter` folder in the Library. `scripts/install-local.sh` sets it right.

## Swift values

- "Nothing" inside an optional is not always 0. For an optional of an optional object the outer "nothing" is 1 on Apple silicon and 2
  on Intel. A crash at address 0x2 (or 0xa, 0x12: 2 plus a field) in `objc_release`, `objc_retain` or `swift_release` means such
  a value crossed unconverted.
- In general "nothing" number k is the word k on ARM and 2k on Intel. From the third level on, the word 2 means different things in the two,
  so only who wrote it decides.
- A struct made by a system library whose layout may change (`URL`) keeps the Intel form even in the app's memory; only native code reads it.
- The app's own generic structs ask their field for *any* of its empty values, not only for the first one.
- A crash at address 0x8 or 0x9 in `swift_retain` or `swift_release` is the other direction: the app's own "nothing" (1) read by macOS. Solved in 2.6 for
  values that are only copied or released, in 2.7 also for `==` and other questions macOS asks the type inside. From the third level on it still depends on the conversion at the call.
- An empty value owns nothing: copying it is copying bytes, releasing it is doing nothing. Seen that way, no conversion was needed at all.
- Never ask Swift about the fields of a type at the moment the app gets hold of that type: Swift may be setting up another type on the same thread, and
  the two wait for each other. What a type's own table says (size, flags, number of spare values) may be read at any time.
- The number of spare values tells how often a pointer is optional: 0x7fffffff for the pointer, one less for each `?`.
- An app's own enum with one case that holds data uses the first spare values for its other cases; the optionals around it start after those.
- Who answers "is this nothing?" is the type *inside* the optional. A generic type of the app passes the question on to its field, down to `String`.
- Do not ask an optional how it writes "nothing" while answering that question for it: it asks back, without end. Ask the inner type's own function.
- A function that converts nothing says nothing. `IndexingIterator.next()` was listed as handled and never was. Print the raw words of a value before and
  after each call (ten lines of Swift); a result that is right may be right by luck of the type.
- Swift resolves `A.Element` in a type name only with its protocol: `7ElementSTQz`, never `7ElementQz`, though function symbols have the short form.
- `String?` and `String??` exist ready made in macOS's own library, in memory locked after loading. Tests with own types do not meet them.
- Optimised and unoptimised builds fail in **different** places: of the 20 new cases, 2 crashed only unoptimised and 5 only optimised.
- Test Swift code **unoptimised too** (`-Onone`). Optimised, the compiler builds macOS's list functions into the app, and the fault did not show; some apps call the real ones.
- Test shapes, not cases: a list of 260 generated types found in seconds what an app showed one crash at a time.
- Find it by reading the app's code before the crash: the stack slot compared with `#0x1`, and the system function that filled it.
  Then write ten lines of Swift that call the same function; far quicker than testing in the app.
- Swift symbol names of a protocol: `$s7Combine9PublisherMp` and `...TL` without `P`, but `$s6Output7Combine9PublisherPTl` with it. Protocols of the
  standard library (`ScI`) never have it, so tests with those alone do not show the difference.

- A value that holds an address inside a library's *code* (here the return address in `__chkstk_darwin`) is what a stack slot held before: the function that
  should have filled it wrote elsewhere or not at all. Look for who fills it, not for a wrong encoding.
- The registers in a crash report can name the type: a value's copy function keeps the type's metadata in a saved register (`r15` here, its table in `r12`).
  The metadata's description gives the name (`DismissAction`).
- Every fixed-size table in the translator is a limit some large app reaches, minutes after its start. `--stats` counts what did not fit (`island_full`).

## Threads and their stacks

- **SIGILL in the crash report, `EXC_BAD_ACCESS` beside it, `pc` 0 and nothing in `crashes.log`: the thread had no stack left.** macOS cannot deliver a
  signal to it and kills the program. The `pc` of 0 is no call to address 0; we followed that for a while. Look for many repetitions in the report's stack.
- To see such a moment, take the exception before it becomes a signal: a small library with a thread that owns the task's exception port
  (`task_set_exception_ports`, `EXC_MASK_BAD_ACCESS`), writes registers and stack, and passes the exception on. The hardened runtime ignores
  `DYLD_INSERT_LIBRARIES`, so a copy of `libhao.dylib` has to load it. Take both out of the app afterwards.
- Swift's worker threads have 512 KB, not 8 MB. Anything the translator leaves on the stack per call counts sixteen times as much there.
- Test asynchronous code with elements that are **ready at once**, thousands of them. With real waiting each step starts on an empty stack and all is well.

## Generated code

- `MAP_JIT` with write protection switched per thread is only one of the ways. V8, Wasmtime and others also use
  `mprotect`, remapping and double mapping. All of them have to be watched.
- Apps announce changed code with `sys_icache_invalidate` or the `IC IVAU` instruction. Dropping translations there is
  correct and enough.
- Linking translated blocks directly to each other makes safe removal very hard. Not linking those of generated code
  costs little.
- Reusing space needs proof that no thread is still inside. Reading registers and stack of every stopped thread, and
  treating anything that looks like an address as one, is slow but safe. The first version found the area's own bounds on
  its own stack and never freed anything.

## Processes

- **A program asks where it is, and lives by the answer.** Our copy of a tool answered with the copy's folder. Same file, same content, all neighbours linked, and still wrong: Python finds its environment by the *link* it was started through. A
  working case (full path given) hid it for weeks, because Python prefers `argv[0]` if that has a slash. Test every start three ways: full path, bare name through `PATH`, from a shell.
- Chromium helpers call the sandbox first and load their large framework afterwards. Anything the translator needs from
  outside the app must be open before.
- Converted apps must contain everything. A launcher around the app broke helpers, single-instance checks and Dock icons.
- Children after `fork` inherit locks held by threads that no longer exist.
- Never let converted apps depend on where another app is. Paths built from its name broke with every rename, a link to it broke when it was moved
  (22 December). What they need lies in the Library.
- `/Applications/Utilities` belongs to the system: nothing can be put in or taken out without an administrator, but the contents of an app of the
  user's own in it can be changed.

- A tool chooses its downloads by what it is told about the processor. One wrong answer (`uname`) shows up much later as a package that does
  not load, or as a compiler that is missing. Look at the file names in the tool's cache: `x86_64` there is the clue.
- macOS loads no helper library into its own programs, but does into a copy of them signed on this Mac. The helper removes the variable that
  loaded it, so nothing else inherits it.
- An app that runs is not an app that is tested: one button that starts a tool server needed five separate fixes, each hidden behind the one before.
  Run the app's own script with the same handshake; that shows them all in minutes.
- Before calling an app slow or a tool broken, read the app's own record of it. Most of a 93-second request was spent waiting for a server; a "failed" step was a made-up
  number the tool refused.
- **A permission that is on but has no effect:** record `log stream --level debug --predicate 'process == "tccd"'` during one try. `AUTHREQ_SUBJECT` with
  a path instead of the app's bundle id, after `validation of accessing executable … -67054`, means the app's file list is wrong, not the permission.
  `codesign --verify` calls our list "obsolete (custom omit rules)"; macOS's own check (`tests/sealed.c`) accepts it.
- `/usr/bin/uname` started by an app is Apple's Intel program and still says `x86_64`. Shell scripts that choose by it can go wrong.
- Every exec raises the process's version. macOS services that got the first version refuse the second.
- Go: a function pointer in data is also an identity. Go starts threads with all signals blocked, so nothing may depend on a fault there.
- Signals can arrive in the middle of a translated instruction. A handler that moves the program must wait for the next boundary.

- **An app's lock can shut out the translator.** Rules for `sandbox-exec` name the folders a tool needs on an ARM Mac. The crash report says it plainly ("file system sandbox blocked open()"), while the app only says that
  its tool failed. Let a real session of the app's agent run its tools before calling an app done; opening the app does not show it.
- An app with an AI agent may mark every file that is new in the user's temporary folder as downloaded, also files of others. Tests that ran there at that moment were refused by Gatekeeper ("library load disallowed by system
  policy", a warning on the screen). Run the tests with `TMPDIR` set to a folder of your own while such an app works; do not take the mark off to get past it.
- `realpath` and `getcwd` fail in a process that may only see its own folder, although the file can be opened. Use `hao_realpath`. A tool that starts is not a tool that works: the libraries it loads later were the second fault.
- **Refused without a question:** look for "Failed to get code requirements" in `tccd`'s log. macOS could not name the app, so it never asked
  (all converted apps before 2.5). `tests/named.c` shows the name. A permission switched on by hand hid this for a while.
- **Do not trust an app's error text.** One shows "The file cannot be found, make sure you haven't moved it" for every "Operation not permitted" and
  every failed helper. Two different faults had the same window. Ask the system log and the helper program (its arguments and exit code) instead.
- Helpers with the `inherit` sandbox permission die when started from a terminal; they need a sandboxed parent.
- Apple's readers of multi-part files find an ARM entry right behind the official table, too. One empty entry in between stops that.

**Updaters (3.0).** Sparkle's `Autoupdate` accepts messages only from a program signed by its own team, when it is signed by a team itself (2.9.4 and 2.10.1: "Received message
forbidden due to code signing requirement"). So a converted app was never replaced by an ARM-only version, as we had feared; its updates just failed. Found by running the real
framework in a small ARM app with a feed on 127.0.0.1, which takes a minute and no real app. launchd ends what a job leaves in its process group: go on with `POSIX_SPAWN_SETSID`.
macOS cannot confirm the signature of a converted app's ARM part any more (-67030), because `launch-info.py` adds a setting to the Info.plist it covers; the team can still be read.

**Find an updater** by the text in the main program first (`strings` once into a file, then search that; patterns with wildcards on both sides over 300 MB never end). Neither "Omaha" nor
"Tauri" tells how the exchange is done: look for the messages around it, and try the call (`replaceItemAt` is `renamex_np`) with a small interposing library. Calls made inside Apple's
frameworks do not pass the translator's traps; only `__interpose` in `libhao_identity` sees them. `libhao` must not have thread-local variables.

**Try an update with an older version of the real app** (3.2). Google hands out older versions when the request has `"targetversionprefix":"X.Y.Z."` and
`"rollback_allowed":true`. Files from a `.crx3` have no permission bits; set them on every program before converting. Run the copy in a home folder of its own: `HOME` and
`CFFIXED_USER_HOME`, from its program file or with `open -n --env`. What such a home does not separate, and what it lacks:
- Preferences go through `cfprefsd` into the real ones. Export the app's domains before (`defaults export`), import them after, and delete keys that are new: `import` only adds.
- There is no login keychain, and macOS asks on the screen for one. Make one with a password under another name in that home first (`security create-keychain` with `HOME` set).
- Our support folder is empty there: copy `guest-cache`, `guest-root` and `shells` (`cp -Rc`).
- An app's window may stay empty in such a home, whatever the version. When a test copy fails, look at the same version in the normal place before suspecting the translator.
- `sfltool dumpbtm` asks for an administrator's password on the screen. Do not use it to look for helpers.

## Working on a Mac

- **Replace a library as a new file** (copy beside it, then `mv`). Writing into the old file ends every later start with
  "Code Signature Invalid".
- **Sign outside iCloud folders.** iCloud adds file attributes that `codesign` rejects. Folders ending in `.nosync` stay
  out of iCloud.
- **`xattr -cr` also removes a custom Finder icon** (the resource fork of the hidden `Icon\r` file and the folder's
  FinderInfo). Clean new builds only, and copy the icon back after signing.
- `hao-embed --bundle-runtime` copies the kit's runtime. Copy a newer test build in afterwards, not before.
- Raise the version number in every build. Finder's dates are misleading, since copying keeps them.
- Hidden test copies of an app still register its links and sign-in pages. The user's clicks can land in them.
  Unregister copies (`lsregister -u`) and quit them.
- Unsigned or locally signed downloads are blocked by Gatekeeper on another Mac at the first start.

## Method

- **Compare three ways:** native Intel build, translated without the fix, translated with it. The second one proves that
  the test shows the problem.
- **Reduce first.** Two crashes of a browser became programs of a few lines (`tests/float_literal.swift`, `tests/sandbox_*`).
  They run in a second; the app needs minutes.
- **Make failures name themselves, and check that they do.** We believed for a while that crash reports carried the name of a missing
  function. They did not; a note file of our own does.
- **Fix the class, not the app.** No fix here looks for a certain app.
- In trap handlers the vector registers are raw bits (`v[0].d[0]` is an integer). Assigning them to a `double` converts
  the number; copy the bytes instead.

## Dead ends

- Turning JavaScript's compiler off (`--jitless`): worked, but four to five times slower in our benchmark, and
  WebAssembly was missing.
- `NullMoth`'s ahead-of-time translator (part of Intel-Hao-Xcode27): makes separate Intel programs, not a cache Hao can
  use. Do not mix them.
- `lythka/hao` puts a whole macOS 27 on one 2012 MacBook Pro model. It is no route for other Macs.
- **Path tracing on an AMD card** by showing the app the card as one of Apple's. The whole source compiles in 13 s, small programs in a moment, the middle ones in 35 to 135 s. The largest was not done after 15 minutes, and the
  compilers held 68 GB together (34 the largest). Real function calls instead of copies (`noinline` everywhere) change nothing: 36 and 38 s against 35. The compiler is part of macOS; stopped there, never saw a picture.
- Generating Hao's system tables for our own macOS build: the generator is not public. The runtime falls back for rows
  that do not match, which has been enough so far.
