# How it works

## The path of an app

1. `Apple Silicon App Converter` (`converter/ConverterApp.swift`) is only the window. It runs `converter/prepare-app.sh` and reads its lines
   (`@P 0.45 text`, `DONE: path`, ...; listed at the top of the script). The script also works alone in Terminal.
   It copies the app and finds every program in it that has ARM code only.
2. `hao-embed` adds a small Intel program (`hao-stub`) to each of them, so macOS can start it, and signs it locally.
   Library validation is off for these copies, because the translator is a separately signed library.
3. The stub loads `HaoRuntime/libhao.dylib` from inside the app. It reads the app's ARM code and translates it to
   Intel code as it runs. The app's own files stay ARM.
4. Calls to macOS go to the normal Intel system libraries. Exception: Apple's C++ library (`libc++`) runs as
   translated ARM code, because strings, functions and class results are laid out differently on the two processors.
   It comes from the ARM system libraries that the installer downloads.


## The installer

`installer/InstallerApp.swift` is only the window. It runs `payload/install.sh` and reads its lines (`@S 3 text`, `@B done total`,
`@D 3 text`, `DONE:`, `FAILED:`; listed at the top of the script). `install.sh --check` looks without changing anything.

| Part | How its progress is known |
|---|---|
| Command Line Tools | `xcode-select --install`; only Apple's window knows how far it is, we see whether that program still runs |
| Converter and runtime | copied in a second |
| ARM system libraries | the size on disk of the growing files, out of the known 5,824,684,092 bytes |
| Test | converts and starts HelloArm in a temporary folder |

The disk image: `scripts/make-dmg.sh`. The look of its window is one file, `installer/dmg/DS_Store`, which Finder wrote
(`make-dmg.sh … layout` makes it again). It holds the name of the disk, so the disk must keep its name.
The apps are signed ad hoc: on another Mac, macOS asks for approval in System Settings > Privacy & Security at the first start.

## Where things are on a Mac

| Path | Content |
|---|---|
| `~/Applications/Apple Silicon App Converter.app`, or any other folder | converter with `kit/` (runtime, `hao-embed`) |
| `/Applications` or `~/Desktop` | converted apps |
| `~/Applications/Apple Silicon Apps (converted)/` | apps converted before 2.0 |
| `~/Library/Logs/HaoApps/convert.log`, `install.log` | the last conversion, the last installation |
| `.../Intel-Hao-Xcode27/work.PID`, `replaced` | the unfinished copy; earlier converted copies until the window moves them to the Trash |
| `<app>/Contents/MacOS/HaoRuntime/` | runtime, plus links `guest-root` (ARM libraries) and `converter` |
| `~/Library/Application Support/Intel-Hao-Xcode27/guest-cache`, `guest-root` | Apple's ARM system libraries |
| `.../Intel-Hao-Xcode27/converter` | copy of the converter's working parts for converted apps (`keep-copy.sh`), renewed on every conversion and installation |
| `.../Intel-Hao-Xcode27/converter-app` | where the converter app was opened last, read by `where.sh` |
| `.../Intel-Hao-Xcode27/updates/` | `log.txt`, and for each app which new version was saved last (delete the `.json` to have it saved again). The new versions themselves go to Downloads only |
| `.../Intel-Hao-Xcode27/ahead/` | for each program and kind of process, which places of its libraries are worth translating ahead; no code. May be deleted at any time |
| `.../Intel-Hao-Xcode27/arm-programs/` | prepared copies of tools that apps downloaded; `log.txt` |

## Build flags

`MACOS_MIN=26.0 ALLOW_SIGNED_GUEST_ROOT_WITH_LV=1 QUARANTINE_UNCERTIFIED_SWIFT_STORAGE=1 XCODE27_SETTINGS_NIL_RING=1
XCODE27_IBTOOL_COMPAT=1`: the ones Intel-Hao-Xcode27 uses for its Tahoe runtime. `scripts/build.sh` sets them.

## What we changed in the translator

All changes are marked `LOCAL`, `LOCAL FIX` or `LOCAL ADDITION` in the source. To see them all, compare with the
first commit: `git diff $(git rev-list --max-parents=0 HEAD) -- runtime`.

### Code generated at run time (`macho.c`, `jit.c`, `interpose.c`, `syscall.c`, `leaf.c`, `a64_interp.c`)
Upstream translates loaded files only. Now every range the app makes executable (`mmap`, `MAP_JIT`, `mprotect`,
`mach_vm_*`, raw system calls, remapping) becomes a code-only image (`hao_gen_set`, `hao_gen_clear`). The real pages
never become executable. Changed code is noticed through `sys_icache_invalidate`, the `IC IVAU` instruction, a new
`mprotect` or `munmap`; its translations are dropped (`hao_jit_drop`). Blocks of generated code are never linked
directly to others, so that dropping them is safe.

### Reusing space (`jit.c`, `machthread.c`)
Generated code has four areas of its own, used in turn. Before one is reused, its entries are dropped and every
thread is stopped briefly to check that neither its registers nor its stack point into it (`gen_turn`, `gen_busy`).
If one might, that area is left alone and the next is tried. No lock is taken while a thread is stopped.

### 16 KB alignment (`macho.c`, `reserve_guest`)
ARM Macs load programs on 16 KB boundaries, Intel ones on 4 KB. V8 checks this and stops itself otherwise.

### 16 KB pages (`pagesize.c`, `interpose.c`, 3.3)
An app that is told of an ARM processor is told 16 KB pages too, whichever way it asks; macOS and the translator go on with 4 KB. Every range the app
makes from 16 KB is valid for 4 KB as well, so most calls need no change. Three do:
- Numbers of pages are divided by 4 (`sysctl`, `host_statistics`, `sysconf`), and `mincore` gives one byte for four pages.
- A mapping macOS places for the app covers whole 16 KB pages: the space is taken first, then the object is mapped over its beginning.
- `munmap` and `vm_deallocate`: the translator keeps a list of what the app mapped itself (`hao_guest_vm_placed`). For anything else, whose length may
  have been rounded up, the last 12 KB are left alone. At worst they stay mapped: with messages whose size is an exact multiple of 16 KB.

Not covered: another program's memory read in 16 KB steps (crash reports of apps), and code that calls the kernel directly without macOS's libraries.

### Apps with their own allocator (`runtime.c`, `bridge.c`)
Chromium replaces the system allocator. The translator must not allocate memory or call `dlsym` while the app is
inside it, since locks are held. Zone functions are known in a table, and symbols are found by reading the libraries'
export tables directly (`hao_native_address`).

### `fork` (`runtime.c`, `objc.c`, `jit.c`)
Locks and tables are put right in the child process.

### Tools an app starts (`process_identity.c`, `converter/prepare-program.sh`)
`execve`, `posix_spawn` and `#!` scripts that name an ARM-only program get a prepared copy, made once and kept.
Programs with a quarantine mark or an invalid signature are refused. The original is never changed.

### Shell scripts that start ARM tools (`arm_program.h`, `shell_exec.c`, `converter/update-tools.sh`, 2.3)

Apple's shells refuse ARM-only programs. A converted app that starts `bash`, `zsh`, `dash`, `env`, `nice` or `nohup` gets a copy of it, signed on this Mac, with
`libhao_shell.dylib` loaded. That library swaps an ARM-only program for its prepared copy at every exec. Apple's own files are not touched.

### Tools locked in by the app's own rules (`arm_program.h`, `arm_sandbox`, 4.0.1)
An app that starts `/usr/bin/sandbox-exec -p RULES PROGRAM` gets lines added after its own rules: `file-read*` for the `HaoRuntime` folder of the app (or of the prepared copy), `guest-root` and `guest-cache`. In these rules the
last match counts, so this also holds where the app denied the whole Library folder. The real paths are used, quoted; if one does not fit, the rules stay as they were. The lock is not opened for anything the app or its user owns.

### Start setting and file list of the converted app (`converter/launch-info.py`, `converter/seal.py`, 2.2 and 2.4)

`launch-info.py` puts the translator's switch into `LSEnvironment`, so that the process does not restart itself. `seal.py` renews
`_CodeSignature/CodeResources` for the converted programs and binds the Intel part's signature to it, inner apps first. Otherwise macOS does not count
helper programs to the app. `HaoRuntime` is left out of the list, so that a newer translator keeps the app's identity and its permissions.

**The hidden ARM part (2.5).** Before macOS asks for a permission it writes down who asks, as a rule all parts of the main program must fulfil. The maker's
ARM part and our Intel part have different signers, no rule fits both (`SecCodeCopyDesignatedRequirement`: -67045), and `tccd` refuses without a question.
So `hide_arm` changes the table at the start of the file: it names one part, the Intel one, then come 20 empty bytes, then the entry of the ARM part. The
empty entry is needed, because Apple's readers also look directly behind the table. The rule is now the fingerprint of the Intel part: strict, and no
claim to be the maker's app. The ARM part and its signature stay unchanged; `hao_fat_count` finds it, and `guest_sig.c` asks macOS about it by its
place in the file. The signed Intel part does not change, so permissions already given stay.

### Swift number literals and Float16 (`swift.c`, `hao_swift_core_import`)
The largest built-in float is 64 bits on ARM and 80 bits on Intel. Generic Swift code asks for literals through
`_ExpressibleByBuiltinFloatLiteral` (`...Bf64__tcfCTj`), which Intel's `libswiftCore` has only as `...Bf80_...`. We
supply it: an app type's own implementation is called directly, a system type's through the 80-bit function.
Intel has almost no `Float16` functions, so the simple ones are done by the translator itself.

### Sandboxed helpers (`runtime.c`, `open_cache_before_sandbox`)
A program that imports `sandbox_init...` or `sandbox_apply...` gets the ARM system libraries opened while it loads,
because it cannot open them once it is inside the sandbox.

### Sandboxed apps (`hao-embed`, `stub_entitlements`)
The converted app gets the original's public permissions, the sandbox and, since 2.4.3, its temporary exceptions; private ones and those tied to the maker's
identity are left out, macOS would refuse to start it. **App group folders** (`~/Library/Group Containers/...`) are tied to the maker's signature
(`containermanagerd`: "REJECTED. Requestor's signature does not allow it..."). Since 2.5 macOS asks the user instead ("wants to access data from other
apps"); allowed once, a sandboxed app saves its settings there. Before, or if the user refuses, they fail with "Couldn't write values for keys". A test started
from a terminal does not show this: there the group folder was open.

### Updates of converted apps (`app_update.c`, `converter/AppUpdateSaver.swift`, `autoupdate.c`, `app_move.c`, `guard-updates.sh`, 3.0 to 3.2)
**Squirrel.Mac** unpacks the new version and asks macOS whether it was signed as the running app is (`SecStaticCodeCheckValidityWithErrors` with a requirement). The
answer is no, as the converted app is signed on this Mac, and Squirrel deletes it. The translator does not change the answer, but clones the unpacked app first
(same bundle identifier, another build) and hands it to `App Update Saver`.
**Sparkle** leaves the installation to its program `Autoupdate`. The converter puts ours in its place; it starts the saver, which reads the feed in the app's Info.plist and
downloads the full version. What Sparkle itself downloaded is often a patch, and that fits the original only.
**Apps that exchange themselves** ask nobody. Tauri checks the maker's key, unpacks into a temporary folder of another name and calls `renamex_np(RENAME_SWAP)`; when that
fails, it moves itself away and the new one in. Google's own installer (`OmahaDirectInstaller`) checks its signature and calls `FileManager.replaceItemAt`,
which ends in `renamex_np` inside Foundation; it can do so unseen while the app is hidden. A converted app would be gone. `app_move.c` in `libhao_identity` therefore hooks `rename`,
`renamex_np`, `renameat` and `renameatx_np` for the whole process, Apple's own code included, and shows them to `app_update.c`: a call that would put a version without
`HaoRuntime` in the place of the running app fails with EBUSY, an app that has moved away comes back first, and the new version goes to the saver. EBUSY and not EPERM, as
both ask for an administrator's password after a permission error and exchange the apps as root.
**The saver** keeps only a newer version from the same maker: Sparkle's by the maker's EdDSA key, the others' by a valid Apple signature with the same team. The file is
marked as downloaded, so that the converter asks Gatekeeper about it. An older file saved before goes to the Trash. The converter opens `.zip`, `.dmg` and `.tar` files itself.
It shows its work in a panel in the corner (`Corner`, 3.4). A version saved before is not saved again: the panel then only reminds of it for 25 seconds, as some apps try at every start.
The saver starts when the app has unpacked and checked the new version, for an app of 800 MB 14 seconds or more after the download. Quit before that and nothing is saved; ask for the update again.

### Quality of video encoders (`videoquality.c`, 2.5)
`VTSessionSetProperty(..., kVTCompressionPropertyKey_Quality, ...)` gives -12900 (not supported) with an Intel Mac's H.264 encoders and its hardware HEVC
encoder. The translator then sets `AverageBitRate`: `0.04 * e^(5.15 * (quality - 0.4))` bits per pixel and frame, less for large pictures, 1.6 times as much
for H.264. The formula is our estimate, not measured against an Apple silicon Mac. `VTSessionSetProperties` reports success and silently drops the
quality, so it is handled too. ProRes takes neither and still refuses. An encoder has a rate of its own from the start (HEVC, 720p: 3.1 Mbit/s), so the
translator remembers which rates the app has set.

### Functions with many arguments (`swiftcc.c`, `hao_swift_sitepack`)
Arguments that do not fit into registers are copied from the ARM stack to the Intel one. Without a known layout 16 words were
copied, always. The number the system function really reads is known from its code, and is used when it is larger (up to 64).
The opposite direction, macOS calling app code, still copies 14 words when there is no signature (`CB_STACK_COPY`).

### Results that may be empty (`swiftcc.c`, `genres_context_assoc`, `proto_symbol`)

Swift writes "nothing" of an optional inside an optional as 1 on Apple silicon and 2 on Intel. Results of macOS functions are
converted when the translator can work out their type. New in 1.8: asynchronous methods of a generic type whose result is an associated
type of its parameter, like Combine's `AsyncPublisher.Iterator.next() async -> A.Output?`. The type is read from the object's own
type description. Protocols outside the standard library have two spellings in symbol names; both are tried.
Since 2.7 also functions of generic structs that return `A.Element` (`IndexingIterator.next()`): `assoc_spelling` finds the protocol that declares the name, as
Swift needs it, and `gc_table` tells whether a register holds a witness table, so the call is no longer ambiguous.

An app's own enum with one case that holds data is followed like an optional (`selected_walk`, 2.7).

### Values that are optional twice (`swiftvalue.c`, tolerant value witnesses, 2.6)

macOS copies and releases the elements of a list through a small table of functions each Swift type has. An optional of an optional gets a table of
ours as soon as the app gets hold of the type, or of a type that contains it (`type_makers`, `tolerate`). Our functions know the app's "nothing", copy it as bytes
and release nothing; anything else goes to the original functions. No stored value changes. Where in the value the "nothing" lies is looked up at the first
value, not earlier (`tolerant_look`; the reason is in LEARNINGS.md).

Since 2.7 the type inside such an optional gets a table of ours as well, with one function changed: "which spare value is this?" (`hao_swift_tolerant_tag`).
macOS's `==` asks it. An odd word below 2048 can only be the app's and is turned; an even one is read as Intel's. The app's own calls of these functions are
watched for every type it gets hold of (`watch_tags`) and answered in the ARM form (`field_tag`).

### Structures given to and returned by C functions (`interpose.c`, `sigdb`, 2.6)

Apple silicon and Intel pass structures differently. Each such function needs an entry with its types: `sigdb_gen.inc` and others come with the
translator, `sigdb_public.inc` is made by `scripts/signatures.py` from the headers of the Command Line Tools (under a minute). Run it again for a new SDK.

### Entry points of key paths (`swiftmeta.c`, `dyn_entry`) and call stacks (`unwind.c`, `bt_hao_owned`)

macOS calls an app's getters and setters through entry points made while loading. They are sorted by address and found with a
binary search. Key paths show up only when they are used, so their entries are made then, in a further piece of memory whenever the last one is full
(`dyn_island`, since 2.8). Without an entry the call arrives as a fault: slow, and `callback_any` has to guess from the function's code whether `x8` holds the
place of the result (`a64_x8_live_in`). When reading a call stack, addresses in Apple's shared library cache are recognised by their range alone.

### Swift's async functions (`runtime.c`, `resume_async_tail`, since 2.9 for all of them)

They never return; each ends with a jump to the next (`swifttailcc`), often from the app to macOS and back. A call from macOS into the app normally gets
its own run of the translator, about 2.7 KB of native stack. When the app itself had jumped (its `sp` and `lr` are those of its entry) to an async
function of macOS and that one jumps on into the app (same `rbp`), nothing of either is left on the stack, so the current run simply goes on at the new
place. `native_async_fn` recognises macOS's async functions by their first instruction (`bts $60, %rbp`), by the record their library exports (`Tu`), or, for
the waiting functions of the Swift runtime, by name.

### `crashes.log` (`runtime.c`, `crash_note`)
An app started from the Finder has no visible error output, and a crash report shows only the translator's own frames. The
reason and the app's code locations go to `~/Library/Application Support/Intel-Hao-Xcode27/crashes.log`: at most 20 notes per
process, and the file starts anew at 1 MB. Sandboxed helpers cannot write it. A thread without stack cannot take a signal, so `stack_low` writes its note
while 40 KB are left (threads with at least 256 KB).

### Memory allocators of apps (`runtime.c`, `zone_slot`)
Chromium registers its own allocator as the system default, so every allocation of any macOS code calls into the app. As a bare
ARM address each such call faults, and the signal handler then starts the translator: about 10 microseconds. When the app
registers the allocator, the functions in its table are replaced by direct entry points (thunks). A table in read-only memory
keeps the slow way. `callback_zone` runs them without the questions about Swift that other callbacks need.

### Plain C functions (`bridge.c`, `plain_c`)
Before a call into macOS, all argument registers and part of the stack are searched for app functions and blocks, because macOS
could call them later. For a fixed list of functions that take only data this is skipped (`hao_plan.raw`). Rules for adding one are
at the list: at most six integer or pointer arguments, one integer or pointer result, no callback, no `bool` result, not variadic.

### Dropping changed code (`jit.c`, `gen_mark`, `gen_drop`, `hao_jit_drop`)
JavaScript engines announce every piece of code they write or give up, often again and again. Since 2.4.2 the translator keeps, for each 16 KB of
generated code, one bit per instruction: set while a translation begins there that is not dropped yet. An announcement looks only at set bits, and
clears them, so announcing the same code again costs almost nothing. The memory (528 bytes for 16 KB of code) comes from `mmap` and is kept.

The older way (filters `had_block`, `had_block16k`, then a lookup of every instruction in every table) remains for a range that was not generated code
until now (`known` is false: it may have held a library's code, which has no bits) and if memory for the bits runs out.
A block is marked before it is published. Whoever adds a new way to publish translations of generated code must call `gen_mark` too, or old code
keeps running: `tests/announce.c` finds that (checked by leaving out one mark in 97: 27 outdated calls).

### Table of translated blocks (`jit.c`, `thash`, `probe_stub`)

The hash exists twice, in C and as machine code in the probe stub. Change both together.

### Groups of blocks and patched jumps (`jit.c`, `translate`, `burst_emit`, `chain_exit`)

Code memory is never writable where it runs; each write opens a short-lived second view at a random address. That protection stays as it
was. 1.9 only writes less often: larger groups, the code after a call included, and jumps patched after 32 uses (`CHAIN_AFTER`).

## Speed (4.0)

How to measure: [PERFORMANCE.md](PERFORMANCE.md). In the order in which they matter to an app that starts.

### Translating ahead (`ahead.inc`)
A browser starts a process for each page, and each translated the same tens of thousands of blocks. Now a process notes which blocks of its libraries ran: offsets with a score of 0 to 3, in one
file for each program and kind of process, never translated code. The next one translates these on up to four spare threads while its libraries are still being bound. What it translates is the library whose
signature this process has just checked; a wrong or changed list can only cost time. The first six processes of a kind and then one in eight mark what ran, with a byte per block that is written once.
`update-tools.sh` deletes lists not used for 90 days.

### Values in registers (`jit.c`, `jit_fp.inc`, `x86_emit.c`)
- **Whole numbers:** ARM registers stay in Intel registers within a block, and a block hands them to the next (a second entry behind the loads). Loops keep them all the time.
- **Runs:** a block goes on past a conditional branch that is rarely taken; the way out is behind the block.
- **Vectors:** the numbers of the `xmm` registers given to the encoders are only names (`xren`). The emitter chooses the real register and remembers which hold a whole ARM register or a constant. A load of
  something that is there is left out, a copy costs nothing until one of the two is changed. From the first jump inside an instruction the names are fixed; where paths meet, only what is true on all of
  them is kept, and `x_back` restores what the start of a loop expects. `ren_backward` refuses a jump back that was not prepared.
- **Memory is always written.** So a fault, another thread or a debugger finds the ARM registers exact. If a signal handler changes a register, `hao_jit_locate_vregs` tells which Intel register holds a copy of it.

### Instructions (`jit.c`, `jit_simd.inc`)
Fused multiply-add in every rounding mode (the processor's own where it has one), JavaScript's conversion to integers, SHA-1 and SHA-256, CRC, ordered loads and stores, structure loads, saturating and
widening vector operations. What is still missing goes to the interpreter and shows in `scripts/coverage.py`.

### Floating point as ARM does it (`jit_vf.inc`, 4.1)
ARM and Intel agree on nearly every result, but not on NaNs, on numbers at the edge of the smallest ones when "flush to zero" is on, and on flags. The Intel instruction runs first; one comparison of the result asks whether it
can be one of the doubtful ones. Only then a part behind the block works it out: a NaN natively, the rest in the interpreter. Constants for the checks of single numbers come from memory (`hao_cpu.fpk`), those for vectors from
registers. The exact flags for flushed operands (`FPSR.IDC`) cost a check of every operand, so they are kept only from the moment a thread first reads or sets the flags (`fpsr_used`). Known deviation: that first look can miss an earlier `IDC`.

### Calls between the app and macOS (`bridge.c`, `callbacks.c`, `fnslots.c`, `objc.c`)
Each place in the app that calls macOS remembers what it found out about the function. Arguments are searched for callbacks only where the function can take one. Callbacks without structures or many arguments have a short
way in. Functions of libraries without a list of functions (`LC_FUNCTION_STARTS`) are recognised by how they begin and by who calls them.

### Loading (`libval.c`, `sysimage.c`, `parallel.c`, `swiftmeta.c`)
Signatures of libraries are checked as before, every page, now eight pages at a time and on several threads (`tests/damaged.c`: one changed bit is found). Names and addresses in macOS's own libraries come from
tables made once per process. Swift's type tables are sorted by number instead of by comparison.

### Graphics processors that are not Apple's (`metal_gate.c`, `metal.m`, 4.1)
The functions that hand an app a graphics processor go through `metal_gate.c`. If it is not one of Apple's, `libhao_metal.dylib` is loaded (it brings Foundation and Metal, so not every tool should have it) and replaces some methods
of the driver's classes, once per class:
- **Libraries from source:** a fragment parameter or structure member with `[[color(n)]]` becomes a texture (slot 127 - n) read at the pixel's place. Only functions that do this are changed. Their pipelines get the targets of the render pass
  bound, and each draw waits for the one before (`MTLBarrierScopeRenderTargets`).
- **Concurrent compute encoders** start with a barrier for buffers and textures, and every barrier inside them names both: one for buffers alone does not hold on some AMD cards.
- **Memoryless textures** become private ones; targets made after such a library may be read by shaders.
An app that never does this pays for one test of a counter per draw. `tests/metal.m` shows each fault natively and its repair.

### Copies in the card's own memory (`metal_copies.m`, `metal_writes.c`, 4.1.1)
A card reads a shared buffer over the bus. A shared buffer of 64 KB or more that shaders only read is therefore copied to the card, and the shaders are given the copy. The rule: **the app's own buffer is always current, only a copy can be out of
date, and whatever is not understood uses the app's buffer.**
- **When:** after several command buffers read it without a change. Its pages are made read-only, then the copy is made. Each change doubles the number of reads before the next try (up to 1024), so buffers that change all the time cost nothing.
- **The program writes:** the first write faults, `hao_on_fault` asks `hao_metal_fault`, the pages are free again and the copy is out of use. **macOS writes** (`read`, `recv`, `vm_copy`): that would fail instead of faulting, so those calls
  announce themselves before (`metal_writes.c`, in `libhao_identity`).
- **The card writes:** macOS tells for each pipeline which buffers it writes (reflection). Unknown pipelines count as writing. Buffers reached another way (argument buffers, `gpuAddress`, texture views) get no copy; programs that use indirect
  command buffers, residency sets, Metal 4 queues, ray tracing structures or wait for shared events get none at all.
- **Between encoding and commit** an app may still change a buffer. At commit every copy used is checked, and one that is out of date is filled again directly ahead of the command buffer, in the app's own queue.
- **Memory:** a quarter of the card, at least 512 MB, stays free over all programs (the driver's `vramFreeBytes`); copies take half the card at most, go when the app allocates something large, and the longest unused go first for a new one.
- **Not seen:** a shader that is given `device const T *`, casts the const away and writes; macOS itself reports that it reads.
`tests/metal_copies.m` compares random programs with a model; `scripts/measure/card_memory.m` measures (`best`: with everything on the card by hand).

### Two signatures in one file (`libval.c`, `hao_codesig_intel_first`)
macOS keeps the signatures of a file in memory and accepts only one signer. Before the translator registers an ARM part, it registers the Intel part of the same file; else that one would be refused later and the
program would run without its rights and without translated code. If this happens for any other reason, `crashes.log` says that the program "runs many times slower".
