# Known faults, by kind of app

What was wrong in converted apps so far, so that the next one with the same symptom takes minutes. All fixes are general: nothing in the translator, converter or
installer looks for a certain app. Tried with an Electron app, a Chromium browser with a Swift interface, a Tauri app with Node, Python, Go and Bun tools, a sandboxed
Swift/AppKit app with FFmpeg, and a very large SwiftUI app, all on one Mac (iMac20,2, macOS 26.7.4).

## Apps with a JavaScript engine (Electron, browsers)

| Symptom | Cause | Fixed in |
|---|---|---|
| Stops as soon as JavaScript starts | V8 generates ARM code at run time; the translator handled only files | 1.1 |
| V8 stops itself at start | programs were loaded on 4 KB boundaries, V8 expects 16 KB | 1.1 |
| Hang or crash in the allocator | Chromium brings its own allocator; the translator allocated memory while holding its locks | 1.1 |
| Slower and slower in long sessions | space of discarded generated code was never reused | 1.1 |
| A helper crashes and restarts every 20 to 40 seconds, in `std::filesystem::path` | it enters its sandbox before loading its framework; the ARM C++ library could no longer be opened and the Intel one was used | 1.5 |
| Many helper processes, each slow to start | each translated the same library again | 4.0 |
| Calls from macOS into the app's framework are slow | the framework has no list of its functions, so each went through a processor fault | 4.0 |

## Swift and SwiftUI apps

| Symptom | Cause | Fixed in |
|---|---|---|
| Crash in `trap_unresolved` | a system function Intel macOS lacks; mostly Swift's 64-bit float literal function | 1.4 |
| Empty window, `could not decode Date` in the app's log | functions with more than 16 stack arguments lost the last ones | 1.6 |
| `objc_release` or `swift_retain` of address 1, 2 or 9 | "nothing" in the encoding of the other processor: end of `for await`, `decodeIfPresent` into a generic wrapper, an app's own enum in optionals, `[T??]` | 1.8, 2.2, 2.6, 2.7 |
| A queue or loop that never ends, then a stack overflow | the same, three levels deep, or unoptimised code | 2.2, 2.7 |
| Stops at start: `W^X: a write larger than a slot of the write window` | entry points of more than 8 MB of Swift types, written at once | 2.6 |
| Crash in a C function that returns a structure | no signature for it (`scripts/signatures.py`) | 2.6 |
| `Trying to recursively lock an os_unfair_lock` after minutes | the translator asked Swift about a type while Swift set up another | 2.6 |
| `swift_retain` of an address in macOS's code, copying a SwiftUI action | more key paths than entry points | 2.8 |
| SIGILL without a note, in asynchronous loops | each step kept stack | 2.9 |

## Programs made with Node, Bun, Go or Python

| Symptom | Cause | Fixed in |
|---|---|---|
| A Bun program stops at start | size of `__PAGEZERO`, gaps between parts of a program; from Bun 1.4.6: told 4 KB pages, built for 16 KB | 2.2, 3.3 |
| A Go program hangs | no function list, rewritten function pointers, signal handlers that move the program | 2.2 |
| `ModuleNotFoundError` for a package that `uvx` or `uv` has just installed | the tool is a prepared copy and heard the copy's path, so Python did not see its environment; only when started by its bare name | 4.1.4 |
| Python packages fail to import | Python was told `x86_64` and fetched Intel packages | 2.2 |
| `Bad CPU type in executable` | started through a shell script; Apple's shell cannot start an ARM program | 2.3 |
| `cv2` does not load | a library without an end mark; no answer about DotProd | 2.3 |

## Permissions, sandbox, menu bar

| Symptom | Cause | Fixed in |
|---|---|---|
| No menu bar icon, `mismatched pid version` in the log | the translator restarted the process to set a switch | 2.2 |
| A helper stays blocked although the permission is on | the app's file list named the unconverted helper | 2.4 |
| macOS never asks for a permission | two signers in one file: macOS could not say whose app it is | 2.5 |
| A tool the app starts ends at once: `Library not loaded: ... libhao.dylib`, "blocked by sandbox" | the app locks it in with rules of its own (`sandbox-exec -p`) | 4.0.1 |
| A sandboxed app may do less than before | its maker's sandbox exceptions were dropped | 2.4.3 |
| Video encoding with a quality fails | encoders of an Intel Mac take a data rate | 2.5 |

## Graphics (Intel Macs with an AMD card)

| Symptom | Cause | Fixed in |
|---|---|---|
| A 3D view or rendered picture is black, no error anywhere | a shader reads the target it draws into; macOS compiles that for an AMD card, but the value is always 0 | 4.1 |
| Computing on the graphics card gives wrong or changing numbers | AMD's driver drops the order between concurrent compute encoders | 4.1 |
| The same, inside one encoder with barriers | a barrier for buffers alone does not hold on some AMD cards | 4.1.1 |
| Long animations fail or pictures come out empty; the card's memory only grows | each layer of a target a shader reads was kept for ever (new in 4.1) | 4.1.1 |
| Drawing or computing is many times slower than the card could do | the app keeps its data in shared buffers, which a card reads over the bus | 4.1.1 |
| A thread stands still for ever, no crash | it had blocked the signals for processor faults and met one | 4.1.1 |

## Installer

| Symptom | Cause | Fixed in |
|---|---|---|
| "Working" for ever in part 3, with the installer from a downloaded image | macOS held back the download helper inside the image and waited for an answer | 4.1 |
| "Open Anyway" does nothing: the installer is ended after a few seconds, no window, no crash report | not ours: macOS wants an administrator's password there, and on a patched Mac with a T1 chip (2016/2017, OpenCore Legacy Patcher) the question fails at once. The log says `DeviceAdminAuthentication is not supported on this machine`. It concerns every app that needs "Open Anyway" | repair the T1 support in the patcher, or start `Contents/Resources/payload/install.sh` of the installer in Terminal: the same installation |

## Speed

| Symptom | Cause | Fixed in |
|---|---|---|
| One start in eight is ten times slower at everything threads do together | our own marks: a byte that all threads wrote | never released; `tests/crowd.c` |
| Rendering or simulating is far slower than the rest of the app | the threads use "flush to zero"; vector instructions then had no fast form | 4.1 |
| One program runs thirty times slower, for as long as macOS remembers its file; `crashes.log` says "runs many times slower" | the ARM part's signature was registered before the Intel part's. An app does not do that by itself; `hao PROGRAM` by hand did | 4.0 |

Repair for the last one, if it ever shows again: give the file a new entry with the same content (`cp -cp F F.new && mv -f F.new F`), or restart the Mac.

## Limits

- **Path tracing on an AMD card:** its maker dropped these cards, and AMD's compiler in macOS needs more than 15 minutes and 34 GB of memory for one of the large programs. It stays on the processor. See LEARNINGS.md, "Dead ends".
- Graphics: shaders compiled ahead (`.metallib`) that read their target are not repaired, only those an app compiles from source. Tried on two cards (Radeon Pro 5700 XT, Radeon Pro 450).
- Graphics: an app that keeps its data in shared buffers *and* uses indirect command buffers, residency sets, Metal 4, ray tracing or buffer addresses gets no copies on the card, so it stays slow there.
- An ARM-only tool started by one of Apple's or another maker's Intel programs fails, unless that program is a shell, `env`, `nice` or `nohup` (from 2.3).
  Examples: `xargs`, `make`, an Intel Python; also `system()` and `popen()` inside the app.
- Tools locked in with rules from a file or by name (`sandbox-exec -f`, `-n`) are not helped yet, only with rules given as text (`-p`). Inside such a lock an ARM-only tool must be started directly, not by another tool.
- Converted apps cannot replace themselves by a new version; it has ARM code only. The new version is saved in Downloads instead (HOW-IT-WORKS, "Updates of converted apps").
  Tried in real apps with Squirrel.Mac, Sparkle and Google's own installer, and with small apps for Tauri. An app whose Sparkle feed is only set in code cannot be served.
- Converted copies are signed locally. What is tied to the developer's signature (iCloud, push messages, passkeys, shared keychain items) can be missing.
- After an update of the translator macOS may ask once more whether an app may read data of other apps. Until that is answered the app shows no window.
- Swift code that uses `Float16` generically may crash: Intel macOS lacks those functions. Not seen in an app yet.
- "Nothing" three levels deep read by macOS itself (`==` on `T???`): the word 2 means two things there. Not seen in an app yet.
- Integer division takes about 26 clock cycles on Intel processors of this age and about 8 on Apple's. Code that divides all the time (a ProRes encoder) stays slow.
- Apple's hardware video encoder timed out (-12903) on this Mac in a native Intel test too.
