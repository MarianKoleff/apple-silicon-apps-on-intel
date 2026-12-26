# Finding out why a converted app fails

1. **Start it with its error output in a file.** Use the path of the converted app:

   ```bash
   open --stderr /tmp/app.err "/Applications/NAME.app"
   ```

2. **Look for these lines:**

   | Line | Meaning |
   |---|---|
   | `hao: unresolved import NAME` | Intel macOS does not have NAME. Harmless until it is used |
   | `hao: call to unresolved import NAME` | it was used: this is the crash |
   | `host fault ... [function] guest pc=... (library+offset)` | crash in native code, called from that place in the app |
   | `Swift value survey: not certified` | report only |

3. **Read `~/Library/Application Support/Intel-Hao-Xcode27/crashes.log`** (from 1.6 on): why the app stopped, and where in its own
   code. Crash reports in `~/Library/Logs/DiagnosticReports` show only the native part.

   **If the app runs but behaves strangely, read what the app itself logs.** This found the cause of a browser's empty window at once:

   ```bash
   /usr/bin/log show --last 5m --info --style compact --predicate 'subsystem BEGINSWITH "com.example.app"'
   ```

   Write `/usr/bin/log`: in zsh, `log` alone is a different command and prints nothing.

4. **Check that a process has the ARM system libraries.** The count must not be 0:

   ```bash
   vmmap PID | grep -c dyld_shared_cache_arm64e
   ```

   From 2.2 on `crashes.log` also has faults with registers `x0` to `x30`. A small number in a register that should hold an object (1, 2, 4) is a
   Swift "nothing" in the wrong encoding.

5. **Tools that an app starts:** `~/Library/Application Support/Intel-Hao-Xcode27/arm-programs/log.txt`.

6. **Reduce it** to a small ARM program, prepare it as `tests/run.sh` does, and compare with an Intel build of the same
   source. Add it to `tests/`.

7. **A tool that installs or downloads:** run its steps by hand in a folder of your own, with `UV_OFFLINE=1` or similar and a copy of its cache.

8. **Conversions of Swift values:** `HAO_BRIDGE_CHECK=1 build/kit/bin/hao PROGRAM` prints them for a test program. Signed apps with entitlements ignore it.

9. **One shape of optional:** `build/kit/bin/hao missing_values N` (`tests/missing_values.swift`).

## Trying a changed runtime in an app

`scripts/update-app.sh "/Applications/NAME.app"` does the following for closed apps, and updates the tools they start. By hand:

Quit the app, build with `scripts/build.sh kit`, then replace the library as a new file:

```bash
R="/Applications/NAME.app/Contents/MacOS/HaoRuntime"
cp build/kit/bin/libhao.dylib "$R/.new" && mv -f "$R/.new" "$R/libhao.dylib"
```

## Finding out why an app is slow

1. `sample PID 5 -mayDie -file s.1` during the slow part. Waiting inside `mach_msg2_trap` is not always idle: below `hao_wx_begin` it is work.
2. For the app's own code (`???` in the sample) start it with `--env HAO_JIT_MAP=/tmp/map` and run
   `scripts/hot-code.py /tmp/map.PID s.1`. The first line of the map has counters (blocks, writes to code memory).
   Library `?` is the translator's own stubs, for example the table search.
   Never time a start with `HAO_JIT_MAP` on: writing the map costs seconds, and more the more blocks there are.
3. Signed apps with entitlements (browsers, Electron apps) ignore every `HAO_...` switch on purpose. For a measurement build a copy of this folder
   outside the repository with the `hao_env_tier()` test in `jit_map_start` removed. Do not ship it.

Tools for measuring, comparing and checking: [PERFORMANCE.md](PERFORMANCE.md). `HAO_NX_STATS=1` prints how many calls into the app went through a processor fault, `HAO_NO_AHEAD=1` turns the
lists of blocks off, `HAO_AHEAD=FOLDER` keeps them elsewhere (all three only for programs without entitlements). "runs many times slower" in `crashes.log`: see KNOWN-FAULTS.md, Speed.

## Before a release

1. `scripts/build.sh`, then `tests/run.sh`
2. Raise `VERSION`, write `CHANGELOG.md`, update `docs/APPS.md`
3. `tests/converter.sh` and `tests/installer.sh`; look at both windows (`tests/installer.sh window`), open the disk image and convert `HelloArm` and one real app
4. Start the converted apps and watch them for longer than the last known crash took

5. A message in an app that something "ran into a problem" may be a timeout on a busy Mac: try again before looking for a fault

## A Chromium app without a window

A copy of a browser, in a home folder of its own, under load and without disturbing anyone. Not for Electron apps: many ignore these switches, stay running and take over
the links of the real app; use `scripts/measure/electron_bench.py` for those.

    env -i HOME=$H CFFIXED_USER_HOME=$H PATH=/usr/bin:/bin TMPDIR=$TMPDIR USER=$USER COPY.app/Contents/MacOS/PROGRAM --headless=new \
        --use-mock-keychain --no-first-run --user-data-dir=$H/p --remote-debugging-port=9347 about:blank

`http://127.0.0.1:9347/json` lists its pages about 20 seconds later; `tests/cdp_eval.py` sends `tests/electron_stress.js` to one of them (take any entry of
type `page`: a welcome page may replace the first). The copy also looks for updates, and what it finds goes to the real Downloads folder. Start three side by side, twice: a fault in memory handling showed in one start of two or three.
