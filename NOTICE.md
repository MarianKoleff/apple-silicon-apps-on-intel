# Third-party parts

Our own parts are under the MIT licence in `LICENSE`. These are not ours:

- `runtime/`: Hao runtime, copyright (c) 2026 lythka, MIT (`runtime/LICENSE`, `runtime/NOTICE.md`). Imported from
  `lythka/hao-runtime` at `d25585f7d4ad1215953fc0ee2fe9876c339e5944` with the Xcode 27 / Tahoe integration of
  Intel-Hao-Xcode27 v0.2.0-beta3.5 (Tarek Wasfy, MIT). The first commit of this repository is that import, unchanged; what differs from it is ours.
- `installer/payload/scripts`, `installer/payload/releases`: from Intel-Hao-Xcode27 (MIT).
- `ipsw` (blacktop, MIT) is bundled into the installer at build time, not stored here.
- Licence texts shipped with the installer: `installer/payload/licenses/`.

Not in this repository and not to be added: Apple software of any kind (the ARM system libraries, Xcode) and any app
that was converted. The installer downloads the libraries from Apple on the user's own Mac.
