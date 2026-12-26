# Third-party parts

Our own parts are under the MIT licence in `LICENSE`. These are not ours:

- `runtime/`: Hao runtime, copyright (c) 2026 lythka, MIT (`runtime/LICENSE`, `runtime/NOTICE.md`). Imported from
  `lythka/hao-runtime` at `d25585f7d4ad1215953fc0ee2fe9876c339e5944` with the Xcode 27 / Tahoe integration of
  Intel-Hao-Xcode27 v0.2.0-beta3.5 (Tarek Wasfy, MIT). The first commit of this repository is that import, unchanged; what differs from it is ours.
- `installer/payload/scripts`, `installer/payload/releases`: from Intel-Hao-Xcode27 (MIT).
- `ipsw` (blacktop, MIT) is bundled into the installer at build time, not stored here.
- Licence texts shipped with the installer: `installer/payload/licenses/`.

## Graphics on AMD cards: whose knowledge it is

`runtime/src/metal.m` and `metal_copies.m` make Metal programs written for Apple's graphics processors give right results on AMD cards. The files were
written for this project and hold **no code** of the projects below (ToshLLM's is GPL-3.0-or-later, this repository is MIT). What they
build on was found and published by them, and without their work we would not have known where to look:

- [llama.cpp](https://github.com/ggml-org/llama.cpp), the ggml authors (MIT): the Metal engine that all the others work on, with the
  switch that turns concurrent dispatch off.
- [iRon-Llama](https://github.com/Basten7/iRon-Llama-RC1) by Basten7: Metal on AMD cards in Intel Macs; that concurrent dispatches give
  changing results on these cards, and that data belongs into the card's own memory (private copies).
- [ToshLLM](https://github.com/engeldlgado/toshllm), copyright (c) 2026 Engelbert Delgado (GPL-3.0-or-later): AMD kernels for
  llama.cpp, wave widths, group functions that work although the card does not report them, limits of the driver. ToshLLM itself
  thanks llama.cpp, Basten7 and [Chris Hafey](https://github.com/chafey) (multi-GPU Mac Pros, engine contributions).
- [DigUp](https://github.com/ARahim3/DigUp), copyright (c) 2026 Abdur Rahim (MIT): the app in which we first used ToshLLM's patches on
  this kind of Mac and measured what serial dispatch repairs. DigUp itself is built on llama.cpp and Google DeepMind's EmbeddingGemma.

If code of one of them is ever taken over, its licence comes with it: GPL-3.0 code cannot go into this MIT repository.

Not in this repository and not to be added: Apple software of any kind (the ARM system libraries, Xcode) and any app
that was converted. The installer downloads the libraries from Apple on the user's own Mac.
