# Qualification P0 (2026-12-15)
The native-load CI job downloads the matching artifact onto an actual Linux or Windows runner, loads the core with ctypes and checks exports, ABI, AV information, default off option, rejection of missing/corrupt content and teardown in separate subprocesses. No copyrighted game data are fetched. The bridge-test-double job exercises the real SDL dynamic loader and C++ bridge against synthetic ABI implementations (valid and deliberately wrong). Linux local bridge test passed with system SDL2; this is not the Rust engine or RetroArch.

## Still required on the two laboratory machines
Keep the existing core and settings untouched. Use a separate RetroArch installation or isolated system/save directories and a trusted core artifact of the exact PR head. Use the local legally supplied archives, matching bundled engine assets, installed ABI 1 library and a validated immutable scene pack. See NELFEENGINE_ABI_PROBE.md.
- [ ] Startup, classic with probe off, menu/input/video/audio.
- [ ] Havre, probe on with correct package: exact verified message and no change of native frame path.
- [ ] Fresh process for each variant: missing library, wrong ABI, invalid manifest or selector, fallback warning and playable native path.
- [ ] Save / quit / relaunch, classic vs probe equivalence, no writes to primary saves.
- [ ] Netplay/replay/observer and coordinated checkpoint with probe off. Compare existing regression tests and 2–4-player sessions.
- [ ] HD2D laboratory build separate from this PR: calibrated position, presentation-only sample, paired screenshots, P95/P99, visual and performance review.
- [ ] Confirm desktop and platform CI failures against base; fix separable pre-existing tooling and formatting outside this integration PR.
Do not merge or deploy before these tests. A native-load PASS cannot prove game content load, Rust package inside the core, actual RetroArch, HD GPU output, netplay or save compatibility. Record logs and artifact hashes locally, not proprietary saves or game resources in Git.
