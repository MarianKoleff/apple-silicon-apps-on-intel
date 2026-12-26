# Xcode 27.2 on the same Mac

This work began with [Intel-Hao-Xcode27](https://github.com/tarekwasfy01/Intel-Hao-Xcode27---Xcode-27-on-Intel-MacOS-26),
which runs Xcode 27 on Intel Macs with the same translator. Converting ordinary apps does not need any of this.

**Xcode 27 is no longer installed here** (since 22 December 2026). Its installer used the folder `~/Library/Application Support/Intel-Hao-Xcode27`.
The converter keeps using that folder: `guest-cache`, `guest-root`, `hao-cli`, `arm-programs`, `shells` and `converter` must stay. The rest of this page is history.

- The published installer (v0.2.0-beta3.5) stops at `host-validation` on macOS build 25G429, because its runtime is
  pinned to 25G424. Reported as issue 4 there.
- Our checks found no difference that matters: skeletons made on 25G429 are byte-identical to the 305 shipped ones, and
  the ABI table check gives the same result on both builds.
- Xcode 27.2 was installed with a local build of that installer. Changes: target build 25G429; stubs without
  `--keep-library-validation`, because macOS refused to load the locally signed `libhao.dylib` ("different Team IDs"); a
  root-owned output folder for the Swift plug-in server; missing CoreSimulator profiles are tolerated on a Mac that never
  had Xcode.
- Working: Xcode opens, `xcodebuild -showsdks` lists the 27.2 SDKs, and the ARM `clang`, `ld` and `swift-frontend`
  compiled C, Objective-C and Swift programs that ran correctly. Not tried: building a project in Xcode, simulators.
- The ARM system libraries come from macOS 26.6.2 (25G83) for Mac14,8, about 5.5 GB.
- Those changes are kept as a patch against that repository at commit `67615c6` (v0.2.0-beta3.5): `docs/patches/xcode-installer-25G429.patch`.
