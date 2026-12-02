#!/usr/bin/env python3
"""Package a built core, exact engine assets, notices and reproducibility hashes."""
from __future__ import annotations

import argparse
import hashlib
from pathlib import Path
import re
import shutil


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--platform', required=True, choices=('linux', 'windows'))
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    build, output = args.build_dir.resolve(), args.output.resolve()
    if output.exists() and any(output.iterdir()):
        raise SystemExit('Refusing to mix a new package with existing files: ' + str(output))
    suffix = '.dll' if args.platform == 'windows' else '.so'
    core = build / ('devilutionx_nelfeplay_libretro' + suffix)
    assets = build / 'assets'
    if not core.is_file() or not (assets / 'txtdata' / 'Experience.tsv').is_file():
        raise SystemExit('The core or matching built engine assets are missing')
    for subdir in ('cores', 'info', 'system/devilutionx', 'licenses'):
        (output / subdir).mkdir(parents=True, exist_ok=True)
    shutil.copy2(core, output / 'cores' / core.name)
    info = root / 'Packaging/libretro/devilutionx_nelfeplay_libretro.info'
    shutil.copy2(info, output / 'info' / info.name)
    shutil.copytree(assets, output / 'system/devilutionx/assets')
    for source in (root / 'LICENSE.md', root / 'docs/NELFEPLAY.md', root / 'Packaging/libretro/BUILD.md', root / 'Packaging/libretro/nelfeplay-policy.cfg'):
        shutil.copy2(source, output / source.name)
    for license_path in (root / 'Packaging/resources').glob('LICENSE.*.txt'):
        shutil.copy2(license_path, output / 'licenses' / license_path.name)

    cache = (build / 'CMakeCache.txt').read_text()
    overrides = dict(re.findall(r'^FETCHCONTENT_SOURCE_DIR_([A-Z0-9_]+):\w+=(.+)$', cache, re.M))
    descriptions = ['# Third-party source and license notices', '',
                    'This package is a modified DevilutionX build. Its license is in `LICENSE.md`.',
                    'The engine asset notices and dependency licenses below are retained in `licenses/`.',
                    'The complete core sources and build scripts must accompany redistribution through',
                    'the matching NelfePlay source commit. Third-party source archives are pinned by the',
                    'upstream CMake files; links and checksums below identify those exact sources.', '',
                    '| Dependency | Source archive | Pinned checksum | Included notices |',
                    '| --- | --- | --- | --- |']
    for cmake in sorted((root / '3rdParty').glob('*/CMakeLists.txt')):
        text = cmake.read_text()
        declared = re.search(r'FetchContent_Declare\(\s*([^\s\)]+)', text)
        if not declared:
            continue
        name = declared.group(1)
        src = Path(overrides.get(name.upper(), build / '_deps' / (name.lower() + '-src')))
        if not src.is_dir():
            continue
        urls = re.findall(r'(?m)^\s*URL\s+(https?://[^\s\)]+)', text)
        hashes = re.findall(r'(?m)^\s*URL_HASH\s+([^\s\)]+)', text)
        notices = [p for p in src.iterdir() if p.is_file() and
                   (p.name.upper().startswith(('LICENSE', 'LICENCE', 'COPYING', 'COPYRIGHT')))]
        copied = []
        for path in sorted(notices):
            destination = output / 'licenses' / (name + '-' + path.name)
            shutil.copy2(path, destination)
            copied.append(destination.name)
        if name.lower() == 'lua':
            # Lua keeps its MIT license at the end of lua.h, not in a LICENSE file.
            for path in sorted(src.rglob('lua.h')):
                content = path.read_text(errors='replace')
                start = content.find('Copyright (C)')
                if 'Permission is hereby granted' in content and start >= 0:
                    dest = output / 'licenses' / 'Lua-lua.h-notice.txt'
                    dest.write_text(content[start:] + '\n')
                    copied.append(dest.name)
                    break
        descriptions.append('| ' + name + ' | ' + '<br>'.join(urls or ['See 3rdParty/' + cmake.parent.name])
                            + ' | ' + '; '.join(hashes) + ' | ' + ', '.join(copied) + ' |')
    descriptions += ['', '## Bundled utility source', '',
                     'The source repository also retains the notices embedded in the PKWARE DCL',
                     'implementation (`3rdParty/PKWare`), UTF-8 decoder (`3rdParty/hoehrmann_utf8`),',
                     'and `tl::expected` header (`3rdParty/tl`). These notices must remain in source copies.', '']
    (output / 'THIRD_PARTY.md').write_text('\n'.join(descriptions))
    hashes = []
    for path in sorted(output.rglob('*')):
        if not path.is_file():
            continue
        if path.name.lower() in ('diabdat.mpq', 'spawn.mpq', 'hellfire.mpq', 'hfmonk.mpq', 'hfmusic.mpq', 'hfvoice.mpq'):
            raise SystemExit('Game data must not be included: ' + str(path))
        hashes.append(hashlib.sha256(path.read_bytes()).hexdigest() + '  ' + path.relative_to(output).as_posix())
    (output / 'SHA256SUMS').write_text('\n'.join(hashes) + '\n')
    print(output)


if __name__ == '__main__':
    main()
