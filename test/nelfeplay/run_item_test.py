#!/usr/bin/env python3
"""Test the actual native item codec's checkpoint identity mode without assets.

Uses in-memory archive adapters and the real encryption/item serialization code.
No native build dependency files are modified.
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
    entry = next(command for command in entries if command['file'].endswith('/loadsave.cpp'))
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
    executable = build / 'retro_checkpoint_item_test'
    command = [original[0], '-O1', '-g', '-pthread', '-ffunction-sections', '-fdata-sections',
               '-DFMT_HEADER_ONLY', '-DDEVILUTIONX_LIBRETRO', *options]
    if args.sanitize:
        command.extend(['-fsanitize=address,undefined', '-fno-omit-frame-pointer'])
    command.extend(str(root / source) for source in [
        'test/nelfeplay/retro_checkpoint_item_test.cpp', 'Source/codec.cpp',
        'Source/sha.cpp', 'Source/engine.cpp', 'Source/utils/str_cat.cpp'])
    bundled_sdl = build / '_deps/sdl2-build/libSDL2.a'
    if bundled_sdl.is_file():
        command.extend([str(bundled_sdl), '-lm', '-ldl'])
    else:
        command.extend(shlex.split(subprocess.check_output(['pkg-config', '--libs', 'sdl2'], text=True)))
    command.extend(['-Wl,--gc-sections', '-o', str(executable)])
    subprocess.run(command, cwd=entry['directory'], check=True)
    subprocess.run([executable], check=True)


if __name__ == '__main__':
    main()
