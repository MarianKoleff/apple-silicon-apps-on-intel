# Apple Silicon Apps on Intel Mac

More and more Mac apps are published for Apple silicon only, and Intel Macs that are still fast cannot open them. This project makes them run:
drag such an app into the converter's window, and it makes a copy that starts like any other app. The original is not changed.

**What it tries to achieve**

- Any Apple-silicon-only app on an Intel Mac, without a list of supported apps: every fix is general and helps the next app, too.
- No change to macOS: no kernel extension, SIP stays on, no administrator rights for converting.
- Fast enough for daily work, and easy enough for people who never open Terminal.

**What it is based on**

- [Hao](https://github.com/lythka/hao-runtime) by lythka (MIT): the translator that turns ARM code into Intel code while an app runs, the way Rosetta does it in the other direction.
- [Intel-Hao-Xcode27](https://github.com/tarekwasfy01/Intel-Hao-Xcode27---Xcode-27-on-Intel-MacOS-26) by Tarek Wasfy (MIT): showed Hao running Xcode 27 on Intel Macs, and is where this work started.
- For graphics on AMD cards, the findings of [llama.cpp](https://github.com/ggml-org/llama.cpp) (the ggml authors), [iRon-Llama](https://github.com/Basten7/iRon-Llama-RC1) (Basten7), [ToshLLM](https://github.com/engeldlgado/toshllm) (Engelbert Delgado, with Chris Hafey) and [DigUp](https://github.com/ARahim3/DigUp) (Abdur Rahim). Their knowledge, not their code: [NOTICE.md](NOTICE.md) says what came from whom.
- Ours: the converter and installer, and about 8,000 lines in the translator for ordinary apps: code generated at run time (JavaScript engines), Swift, sandboxed apps, helper tools, updates, and speed.

It is developed with Claude Code. **To continue with it, open this folder in Claude Code: [CLAUDE.md](CLAUDE.md) is the briefing** and is read automatically. It is just as useful for people.

## Status

Works in daily use on one Mac: iMac20,2 (Core i9-10910), macOS 26.7.4 (25G429), with an Electron app, a Chromium browser, a Tauri app, a sandboxed video converter a very large SwiftUI app and a 3D app.
On a second Mac (a 15-inch MacBook Pro from 2016, macOS 26.7.3 (25G342) through OpenCore Legacy Patcher) 4.1.1 is installed and the small test app of the installer runs; **bigger apps are not yet tried there.** Reports are welcome. What still does not work: [docs/KNOWN-FAULTS.md](docs/KNOWN-FAULTS.md), "Limits". Changes: [CHANGELOG.md](CHANGELOG.md).

Good to know before you convert an app:

- The copy is signed on your Mac, not by its maker, and its protection against loading foreign libraries is relaxed so that the translator can load. macOS asks for its permissions again. Convert only apps you trust.
- What depends on the maker's signature (iCloud, push messages, passkeys) can be missing. Copies cannot update themselves; new versions are saved in Downloads for converting.
- Converted copies are for your own use on your own Mac; the app's licence still applies. Do not pass them on.

## Install

1. Download the disk image from [Releases](https://github.com/MarianKoleff/apple-silicon-apps-on-intel/releases/latest), open it and start the installer. It needs an Intel Mac with macOS 26 and about 10 GB of free space.
2. The installer is not signed with a paid Apple developer account, so macOS stops it the first time. If you trust this project, allow it in System Settings > Privacy & Security > Open Anyway. Otherwise build it yourself, see below.
3. It installs Apple's Command Line Tools if they are missing, downloads Apple's ARM system libraries (5.8 GB) and puts the converter into your Applications folder.
4. Open **Apple Silicon App Converter** and drag an app into it.

## Parts

| Part | What it does |
|---|---|
| **Install Apple Silicon Apps on Intel Mac** | A disk image with an installer, run once per Mac: installs the converter and downloads Apple's ARM system libraries (5.8 GB, from Apple), with progress |
| **Apple Silicon App Converter** | A window app: converts an app into `/Applications`, or onto the Desktop where that is not allowed |
| `runtime/` | The translator |

## Build

On an Intel Mac with macOS 26 and Apple's Command Line Tools:

```bash
scripts/get-ipsw.sh    # once: a pinned, checksummed helper that fetches Apple's libraries
scripts/build.sh       # both apps and the disk image, in dist/
```

Open the disk image in `dist/` and run the installer. Then the tests can run, too: `tests/run.sh`, `tests/converter.sh`, `tests/updates.sh`, `tests/installer.sh`.

## Documentation

- **[CLAUDE.md](CLAUDE.md): the briefing.** How to work on this, the rules, the map of the code
- [docs/CONTINUE.md](docs/CONTINUE.md): state and open points
- [docs/HOW-IT-WORKS.md](docs/HOW-IT-WORKS.md): the parts, and what we changed in the translator and why
- [docs/LEARNINGS.md](docs/LEARNINGS.md): what we found out, including dead ends and traps
- [docs/KNOWN-FAULTS.md](docs/KNOWN-FAULTS.md): symptoms, causes and fixes by kind of app; limits
- [docs/PERFORMANCE.md](docs/PERFORMANCE.md): how to measure and what was gained
- [docs/DEBUGGING.md](docs/DEBUGGING.md): how to find out why a converted app fails
- [docs/XCODE-27.md](docs/XCODE-27.md): Xcode 27.2 on the same Mac

## Licence

MIT ([LICENSE](LICENSE)); third-party parts keep their own terms ([NOTICE.md](NOTICE.md)). No Apple software is included. Not affiliated with Apple, or with the makers of any app.
