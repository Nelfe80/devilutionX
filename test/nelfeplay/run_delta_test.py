#!/usr/bin/env python3
"""Compile and test the actual multiplayer checkpoint delta codec, without assets.

Uses headers and defines from a configured native Linux build; all unrelated
engine functions are discarded by the linker. The project is C++20.
"""

import argparse
import json
from pathlib import Path
import shlex
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    build = args.build_dir.resolve()
    entries = json.loads((build / 'compile_commands.json').read_text())
    entry = next(command for command in entries if command['file'].endswith('/msg.cpp'))
    original = shlex.split(entry['command'])
    options = []
    index = 1
    while index < len(original):
        value = original[index]
        if value in ('-I', '-isystem', '-iquote', '-include'):
            options.extend([value, original[index + 1]])
            index += 2
            continue
        if value.startswith(('-I', '-isystem', '-iquote', '-D', '-std=')):
            options.append(value)
        index += 1
    executable = build / 'retro_checkpoint_delta_test'
    command = [original[0], '-O1', '-g', '-pthread', '-ffunction-sections', '-fdata-sections',
               '-DFMT_HEADER_ONLY', '-DDEVILUTIONX_LIBRETRO', *options]
    if args.sanitize:
        command.extend(['-fsanitize=address,undefined', '-fno-omit-frame-pointer'])
    command.extend([str(root / 'test/nelfeplay/retro_checkpoint_delta_test.cpp'),
                    '-Wl,--gc-sections', '-o', str(executable)])
    subprocess.run(command, cwd=entry['directory'], check=True)
    subprocess.run([executable], check=True)


if __name__ == '__main__':
    main()
