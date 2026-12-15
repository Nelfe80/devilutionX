#!/usr/bin/env python3
"""Native libretro binary loading preflight; NOT a RetroArch gameplay test.

Run without game archives, saves, or frontend installation. Each case is isolated
by subprocess to verify unload/process exit and prevent a crash masking a case.
"""
from __future__ import annotations
import argparse
import ctypes as C
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from libretro_smoke import Frontend, SystemInfo, AVInfo, GameInfo, check_exports


class Loader(Frontend):
    def __init__(self, *args, **kwargs):
        self.registered = {}
        self.no_game = None
        super().__init__(*args, **kwargs)

    def environment(self, command, data):
        if command == 16:  # SET_VARIABLES
            from libretro_smoke import Variable
            variables = C.cast(data, C.POINTER(Variable))
            for i in range(128):
                if not variables[i].key:
                    return True
                self.registered[variables[i].key.decode()] = variables[i].value.decode()
            raise AssertionError('unterminated core options')
        if command == 18:  # SET_SUPPORT_NO_GAME
            self.no_game = C.cast(data, C.POINTER(C.c_bool))[0]
            return True
        return super().environment(command, data)


def run_case(core, mode, probe):
    with tempfile.TemporaryDirectory(prefix='nelfe-loader-') as tmp:
        out = Path(tmp)
        content = out/'missing'/'DIABDAT.MPQ'
        f = Loader(core, content, out/'system', out/'save', netplay=False,
                   core_options={'devilutionx_nelfeplay_mode': mode,
                                 'devilutionx_nelfeplay_environment_probe': probe})
        try:
            info, av = SystemInfo(), AVInfo()
            assert f.lib.retro_api_version() == 1
            f.lib.retro_get_system_info(C.byref(info))
            f.lib.retro_get_system_av_info(C.byref(av))
            assert info.need_fullpath and b'mpq' in info.extensions.lower()
            assert av.geometry.base_width > 0 and av.geometry.base_height > 0
            assert av.timing.fps == 60 and av.timing.sample_rate == 44100
            assert f.no_game is False
            opt = f.registered['devilutionx_nelfeplay_environment_probe']
            assert opt.split(';', 1)[1].strip() == 'off|on', opt
            assert not f.lib.retro_load_game(None), 'NULL content accepted'
            assert not f.load(), 'missing archive accepted'
            fake = out/'spawn.mpq'
            fake.write_bytes(b'MPQ\x1a'+bytes(124))
            assert not f.load(fake), 'corrupt archive accepted'
            f.run(2, realtime=False)
            assert f.video_frames == f.audio_frames == 0
            assert not f.lib.retro_serialize(None, 0)
            assert not f.lib.retro_unserialize(None, 0)
            assert not f.callback_errors and not f.shutdown, f.callback_errors
        finally:
            f.close()
        assert not any(p.is_file() for p in (out/'save').rglob('*')), 'unexpected save data'
        print(json.dumps({'mode': mode, 'probe_option': probe, 'status': 'PASS',
                          'name': info.name.decode(), 'version': info.version.decode(),
                          'scope': 'native load, ABI, options, invalid content, teardown; no gameplay'}))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--core', type=Path, required=True)
    p.add_argument('--case', nargs=2, choices=None)
    a = p.parse_args()
    core = a.core.resolve(strict=True)
    if a.case:
        run_case(core, *a.case)
        return
    check_exports(core)
    for mode, probe in [('diablo', 'off'), ('haven', 'off'), ('haven', 'on')]:
        subprocess.run([sys.executable, str(Path(__file__).resolve()), '--core', str(core),
                        '--case', mode, probe], check=True, timeout=60)


if __name__ == '__main__':
    main()
