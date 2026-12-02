# Building the NelfePlay libretro core

The engine, its SDL backend and the packet provider are compiled into one core.
The Windows build uses MinGW-w64 POSIX x64 and the MSVCRT runtime. SDL2,
libstdc++, libgcc and winpthreads are linked statically so the core does not
require a separate SDL2.dll or MinGW runtime DLLs in RetroArch.

## Linux

On Ubuntu 24.04 or a recent Debian system, install CMake, Ninja, a C++20
compiler, zlib development files, gettext and smpq. Then run:

```sh
bash Packaging/libretro/build-core.sh linux build-nelfeplay-linux
```

The output is `build-nelfeplay-linux/devilutionx_nelfeplay_libretro.so`.

## Windows x64 from Linux

Install `gcc-mingw-w64-x86-64-posix`, `g++-mingw-w64-x86-64-posix` and
`libz-mingw-w64-dev` in addition to the tools above, then run:

```sh
bash Packaging/libretro/build-core.sh windows build-nelfeplay-windows
```

For a locally extracted toolchain, set `NELFEPLAY_MINGW_PREFIX` to its `usr`
directory. `CMAKE` selects the CMake executable and `JOBS` controls build
parallelism. Additional CMake options can follow the build directory.

The output is `build-nelfeplay-windows/devilutionx_nelfeplay_libretro.dll`.
Use `x86_64-w64-mingw32-objdump -p` to inspect the DLL imports. There should be
no SDL2, libstdc++, libgcc or winpthread runtime DLL dependency.

## Packaging

Create a fresh package directory with the matching assets and dependency notices:

```sh
python3 Packaging/libretro/package-core.py --build-dir build-nelfeplay-windows --output package-windows --platform windows
```

The output contains `cores/`, `info/`, `system/devilutionx/assets/`, the original
engine and dependency notices, pinned third-party source links and SHA-256
checksums. `DIABDAT.MPQ`, Hellfire and shareware game archives are excluded.

## Engine resources and game data

The build copies the matching engine resources to the build's `assets/`
directory. Copy that entire directory to RetroArch's
`system/devilutionx/assets/` directory. The core expects this unpacked assets
tree; keep it matched to the core version. When smpq is installed, the upstream
asset target also generates `devilutionx.mpq`, but that MPQ alone does not
replace the unpacked resources required by this libretro integration.

The generated assets do not include Diablo. Each installation supplies its own
`DIABDAT.MPQ`, or the official shareware `spawn.mpq` for limited tests. Do not
add these game archives to the repository or CI artifacts.

## CI

The `NelfePlay libretro cores` workflow builds Linux and Windows cores on
pushes to `nelfeplay-netplay`, pull requests to that branch, or manual dispatch.
It packages the core, `.info` file, engine assets, licenses, integration guide and
source commit. The workflow does not claim that a successful compile validates
a four-player game; runtime and multiplayer checks are documented separately.

## Headless integration checks

The transport and native provider tests need no game files:

```sh
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -pthread -ISource Source/dvlnet/retro_netpacket.cpp test/nelfeplay/retro_netpacket_test.cpp -o build-nelfeplay-linux/retro_netpacket_test
build-nelfeplay-linux/retro_netpacket_test
python3 test/nelfeplay/run_provider_test.py --build-dir build-nelfeplay-linux
python3 test/nelfeplay/run_storage_test.py
```

The real-core smoke harness needs an original game archive or official shareware:

```sh
python3 test/nelfeplay/libretro_smoke.py --core build-nelfeplay-linux/devilutionx_nelfeplay_libretro.so --content /path/to/spawn.mpq --assets build-nelfeplay-linux/assets --output smoke-results
```

It checks the exported API, actual video/audio callbacks, local input, telemetry,
missing-file rejection and clean unload. It is a minimal frontend, so it does
not replace an end-to-end RetroArch room/relay test.

The four-process harness runs the actual game engine in four isolated cores,
with independent save directories and a reliable packet relay:

```sh
python3 test/nelfeplay/libretro_four_player.py --core build-nelfeplay-linux/devilutionx_nelfeplay_libretro.so --content /path/to/spawn.mpq --assets build-nelfeplay-linux/assets --output four-player-results
```

It creates four named warriors through the normal menus, maps the sparse
frontend IDs `0`, `7`, `222` and `50000` onto Diablo's four player slots, joins
one shared game, and moves each hero independently. It asserts that every
engine sees the same four characters and positions, that only the locally
controlled character moves, and that all processes unload without a forced
termination. JSON reports and actual game screenshots are written under the
output directory. No state is injected into the game engine. A custom menu
diagnostic sequence can be provided with `--steps actions.json`.

For a core containing the coordinated checkpoint implementation, run:

```sh
python3 test/nelfeplay/libretro_checkpoint.py --core build-nelfeplay-linux/devilutionx_nelfeplay_libretro.so --content /path/to/spawn.mpq --assets build-nelfeplay-linux/assets --output checkpoint-results
```

This scenario saves the four named participants in town after independent
movement and after dropping a starting club. It picks up the club, changes the
players' positions, closes all four processes, and starts a new room with
different transport endpoint IDs. It reloads the same local heroes and requests
a coordinated resume. The test compares character state and inventory, ground
items, gold, stash, vendor stock, experience and quest fingerprints with the
saved values. It then picks up the restored club again and verifies that
synchronized ticks and independent movement continue after the restore barrier.
Native remote movement must converge exactly within three seconds with no
further input.

Add `--test-rejection` to corrupt one guest's saved delta before the resume,
require a complete group rejection without changing the live game or latest
markers, repair the test file and retry successfully. The storage unit suite
separately checks manifest bounds, SHA-256 against Python's `hashlib`, bundle
corruption detection and atomic marker replacement. These tests cover a town
checkpoint, not a complete dungeon campaign or an Internet relay.

## Dependency isolation

SDL uses its software/dummy video backend inside the core. Physical display and
audio backends are unnecessary. The virtual joystick remains enabled for
RetroPad input. SDL 2.28.5 requires XInput or DirectInput to compile its Windows
RAWINPUT code, even when only a virtual controller is used; the Windows build
keeps XInput compiled and disables Direct3D, OpenGL and WASAPI.

The libretro target exports only the libretro API. The engine is not exposed as
a second SDL runtime to the hosting frontend. See `docs/NELFEPLAY.md` for the
network transport, gameplay and lifecycle limitations.
