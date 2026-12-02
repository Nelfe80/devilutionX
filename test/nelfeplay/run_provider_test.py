#!/usr/bin/env python3
"""Compile the real native packet/base/provider sources without game assets.

Requires a configured native Linux build with CMAKE_EXPORT_COMPILE_COMMANDS=ON
and the SDL2 development package. Uses the build's pinned dependency headers.
"""

import argparse
import json
from pathlib import Path
import shlex
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--sanitize", action="store_true")
    parser.add_argument("--loopback", action="store_true", help="Test the single-player snapshot queue instead of native multiplayer")
    parser.add_argument("--output", type=Path, help="Standalone test executable (avoids writing into an active build directory)")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    build = args.build_dir.resolve()
    commands = json.loads((build / "compile_commands.json").read_text())
    entry = next(command for command in commands if command["file"].endswith("/dvlnet/base.cpp"))
    original = shlex.split(entry["command"])
    includes = []
    index = 1
    while index < len(original):
        value = original[index]
        if value in ("-I", "-isystem", "-iquote"):
            includes.extend([value, original[index + 1]])
            index += 2
            continue
        if value.startswith(("-I", "-isystem", "-iquote")):
            includes.append(value)
        index += 1
    output = args.output.resolve() if args.output else build / ("retro_loopback_nelfeplay_test" if args.loopback else "retro_provider_nelfeplay_test")
    standard = next((flag for flag in original if flag.startswith("-std=")), "-std=c++20")
    command = [original[0], standard, "-O1", "-g", "-pthread", "-DFMT_HEADER_ONLY", "-DDEVILUTIONX_LIBRETRO", *includes]
    if args.sanitize:
        command.extend(["-fsanitize=address,undefined", "-fno-omit-frame-pointer"])
    sources = ["Source/dvlnet/retro_netpacket.cpp", "Source/dvlnet/retro_provider.cpp", "Source/dvlnet/base.cpp", "Source/dvlnet/packet.cpp", "Source/utils/str_cat.cpp", "test/nelfeplay/retro_provider_test.cpp"]
    if args.loopback:
        sources = ["Source/dvlnet/loopback.cpp", "Source/utils/str_cat.cpp", "test/nelfeplay/retro_loopback_test.cpp"]
    command.extend(str(root / source) for source in sources)
    bundled_sdl = build / "_deps" / "sdl2-build" / "libSDL2.a"
    if bundled_sdl.is_file():
        command.extend([str(bundled_sdl), "-lm", "-ldl"])
    else:
        command.extend(shlex.split(subprocess.check_output(["pkg-config", "--libs", "sdl2"], text=True)))
    command.extend(["-o", str(output)])
    subprocess.run(command, cwd=entry["directory"], check=True)
    subprocess.run([str(output)], check=True)


if __name__ == "__main__":
    main()
