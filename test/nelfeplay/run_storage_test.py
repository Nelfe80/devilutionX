#!/usr/bin/env python3
"""Compile pure checkpoint/content tests and compare SHA-256 with hashlib."""
from __future__ import annotations

import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cxx', default='g++')
    parser.add_argument('--content', type=Path, help='Optional original/shareware MPQ to preflight')
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    repo = Path(__file__).resolve().parents[2]
    with tempfile.TemporaryDirectory(prefix='nelfeplay-storage-test-') as name:
        temporary = Path(name)
        executable = temporary / 'storage-test'
        command = [args.cxx, '-std=c++17', '-Wall', '-Wextra', '-Werror', '-pedantic', '-pthread',
                   '-I' + str(repo / 'Source'), str(repo / 'Source/platform/libretro/retro_checkpoint_store.cpp'),
                   str(repo / 'Source/platform/libretro/retro_content.cpp'),
                   str(repo / 'test/nelfeplay/retro_checkpoint_store_test.cpp'), '-o', str(executable)]
        if args.sanitize:
            command[1:1] = ['-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-g']
        subprocess.run(command, check=True)
        subprocess.run([executable, temporary / 'files'], check=True)
        lengths = [0, 1, 2, 7, 31, 32, 55, 56, 57, 63, 64, 65, 119, 120, 127, 128, 129,
                   255, 256, 511, 512, 1024, 65535, 65536, 65537, 131071, 131072, 1000001]
        fixture = temporary / 'hash-fixture'
        for length in lengths:
            data = bytes((i * 197 + 31) & 255 for i in range(length))
            fixture.write_bytes(data)
            expected = hashlib.sha256(data).hexdigest()
            actual = subprocess.check_output([executable, '--hash', fixture], text=True).split()
            assert actual == [expected, expected], (length, expected, actual)
        print(f'PASS: {len(lengths)} SHA-256 padding, streaming, and binary fixtures match Python hashlib', flush=True)
        if args.content:
            subprocess.run([executable, '--content', args.content], check=True)


if __name__ == '__main__':
    main()
