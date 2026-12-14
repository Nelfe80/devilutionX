# NelfeEngine ABI 1 — optional integration probe

Target: the Havre integration branch. Draft, not a graphics backend or a replacement for DevilutionX. The ABI header is an exact snapshot of [NelfeEngine 4f771d8](https://github.com/Nelfe80/NelfeEngine/blob/4f771d8f699b5ccb4ddb28c38e99581304154b7d/include/nelfe_engine.h). The Rust runtime is independently built; the core does not link to Rust or download packages.

## Install on a laboratory machine

Build Engine with `cargo build --release` in the NelfeEngine checkout at 4f771d8f699b5ccb4ddb28c38e99581304154b7d. Copy target/release/nelfe_engine.dll (Windows), libnelfe_engine.so (Linux) or libnelfe_engine.dylib (macOS, unqualified) to the RetroArch system directory under devilutionx/nelfeengine/. Only use operator-installed trusted binaries; this is not a signature verifier. Create a pack using Studio init-demo + compile or Engine fixture. Copy the complete verified package as devilutionx/nelfeengine/pack/. Keep it immutable during a session.

Use the Havre mode, opt in to NelfeEngine package probe in core options, then restart RetroArch. The probe checks ABI=1, resolves functions, opens a package and reads the initial tick. Expected log: NelfeEngine ABI 1: package verified (probe only). A missing or incompatible library/package must leave normal presentation functional. With off (default), no load is attempted. No changes to saves, replay/netplay, audio, input, gameplay or frame rendering. No weather or minute step is called by the core yet.

## Next integration
- Use the existing DiabloQuestsHD presentation adapter, on its actual laboratory build, to translate calibrated scene positions and weather into the bridge. Do not copy raw tile positions to metres without calibration.
- All bridge calls on frontend owner thread, outside StateMutex and audio callback; perform expensive load outside steady-state render. Publish immutable data to presentation. Never modify gameplay or visibility.
- Host supplies canonical clock; no clock or network read from the Rust engine. Do not advance by frame count or wall-clock in replays. Preserve fallback and separate environment checkpoint.
- After validation: pass sample results to current shader using existing uniforms where compatible, compare against baseline, instrument P95/P99. Then consider the renderer changes independently.
- Verify build with current libretro toolchain and SDL, opt-in on/off and missing DLL, bad ABI, invalid package, load/unload, classic gameplay and hot netplay. This PR has no actual RetroArch or GPU qualification yet.

See [Engine ABI guide](https://github.com/Nelfe80/NelfeEngine/blob/4f771d8f699b5ccb4ddb28c38e99581304154b7d/docs/ABI_V1.md), [Studio Control Center](https://github.com/Nelfe80/NelfeStudio/blob/main/docs/CONTROL_CENTER.md), and DiabloQuestsHD docs. The dashboard remains offline and is not a runtime dependency.

## Versioned delivery selection

The optional probe also accepts the local selector created by [NelfeStudio runtime_install](https://github.com/Nelfe80/NelfeStudio/blob/5f18e264082d8df124f3f3265cb8d520ce74627e/docs/RUNTIME_INSTALL.md). It reads active-pack.txt once at open; the pointer contains only a 32-character lowercase hex delivery ID. The chosen package is packs/ID/payload under the same runtime directory. A missing pointer permits the legacy pack/ folder; an invalid pointer disables the probe rather than choosing an unrequested version. The package is independently checked by the Rust loader. The pointer is a selection for the next game session, not a hot reload. The dedicated C++ selector smoke test validates the path logic; it is not a full core build or an in-game test.
