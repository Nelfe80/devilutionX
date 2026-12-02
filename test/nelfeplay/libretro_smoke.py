#!/usr/bin/env python3
"""Run the actual NelfePlay core headlessly with user-supplied game data.

This is a minimal libretro frontend, not RetroArch. It validates the core ABI,
AV callbacks, local input, telemetry and lifecycle. It makes no claim about
RetroArch relay/lobby interoperability. Game archives are never distributed.
"""
from __future__ import annotations

import argparse
import ctypes as C
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import threading
import time
import zlib

EnvFn = C.CFUNCTYPE(C.c_bool, C.c_uint, C.c_void_p)
VideoFn = C.CFUNCTYPE(None, C.c_void_p, C.c_uint, C.c_uint, C.c_size_t)
AudioFn = C.CFUNCTYPE(None, C.c_int16, C.c_int16)
AudioBatchFn = C.CFUNCTYPE(C.c_size_t, C.POINTER(C.c_int16), C.c_size_t)
PollFn = C.CFUNCTYPE(None)
InputFn = C.CFUNCTYPE(C.c_int16, C.c_uint, C.c_uint, C.c_uint, C.c_uint)
KeyboardFn = C.CFUNCTYPE(None, C.c_bool, C.c_uint, C.c_uint32, C.c_uint16)
SendFn = C.CFUNCTYPE(None, C.c_int, C.c_void_p, C.c_size_t, C.c_uint16)
NetStartFn = C.CFUNCTYPE(None, C.c_uint16, SendFn, PollFn)
NetReceiveFn = C.CFUNCTYPE(None, C.c_void_p, C.c_size_t, C.c_uint16)
NetConnectFn = C.CFUNCTYPE(C.c_bool, C.c_uint16)
NetDisconnectFn = C.CFUNCTYPE(None, C.c_uint16)


class GameInfo(C.Structure):
    _fields_ = [("path", C.c_char_p), ("data", C.c_void_p), ("size", C.c_size_t), ("meta", C.c_char_p)]


class SystemInfo(C.Structure):
    _fields_ = [("name", C.c_char_p), ("version", C.c_char_p), ("extensions", C.c_char_p),
                ("need_fullpath", C.c_bool), ("block_extract", C.c_bool)]


class Geometry(C.Structure):
    _fields_ = [("base_width", C.c_uint), ("base_height", C.c_uint), ("max_width", C.c_uint),
                ("max_height", C.c_uint), ("aspect", C.c_float)]


class Timing(C.Structure):
    _fields_ = [("fps", C.c_double), ("sample_rate", C.c_double)]


class AVInfo(C.Structure):
    _fields_ = [("geometry", Geometry), ("timing", Timing)]


class Variable(C.Structure):
    _fields_ = [("key", C.c_char_p), ("value", C.c_char_p)]


class Message(C.Structure):
    _fields_ = [("message", C.c_char_p), ("frames", C.c_uint)]


class NetCallbacks(C.Structure):
    _fields_ = [("start", NetStartFn), ("receive", NetReceiveFn), ("stop", PollFn),
                ("poll", PollFn), ("connected", NetConnectFn), ("disconnected", NetDisconnectFn),
                ("protocol_version", C.c_char_p)]


def write_png(path: Path, raw: bytes, width: int, height: int, pitch: int) -> None:
    """Encode a libretro XRGB8888 frame without image-library dependencies."""
    rows = bytearray()
    for y in range(height):
        row = raw[y * pitch:y * pitch + width * 4]
        rgb = bytearray(width * 3)
        rgb[0::3], rgb[1::3], rgb[2::3] = row[2::4], row[1::4], row[0::4]
        rows.append(0)
        rows.extend(rgb)
    def chunk(name: bytes, data: bytes) -> bytes:
        return struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))
    path.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0))
                     + chunk(b'IDAT', zlib.compress(bytes(rows))) + chunk(b'IEND', b''))


class Frontend:
    """One core instance per process; all frontend callbacks stay on this thread."""
    def __init__(self, core: Path, content: Path, system_dir: Path, save_dir: Path,
                 netplay: bool = True, core_options: dict[str, str] | None = None):
        self.core_path = core.resolve()
        self.content = content.resolve()
        self.system_dir = system_dir.resolve()
        self.save_dir = save_dir.resolve()
        self.system_dir.mkdir(parents=True, exist_ok=True)
        self.save_dir.mkdir(parents=True, exist_ok=True)
        self.system_bytes = str(self.system_dir).encode()
        self.save_bytes = str(self.save_dir).encode()
        self.content_bytes = str(self.content).encode()
        self.options = {b'devilutionx_nelfeplay_mode': b'diablo',
                        b'devilutionx_nelfeplay_netplay': b'enabled' if netplay else b'disabled'}
        self.options.update({key.encode(): value.encode() for key, value in (core_options or {}).items()})
        self.options_changed = False
        self.main_thread = threading.get_ident()
        self.buttons: set[int] = set()
        self.messages: list[str] = []
        self.callback_errors: list[str] = []
        self.shutdown = False
        self.keyboard = None
        self.net = None
        self.video_frames = 0
        self.nonblack_frames = 0
        self.audio_frames = 0
        self.nonzero_audio_batches = 0
        self.last_frame = bytes(640 * 480 * 4)
        self.width, self.height, self.pitch = 640, 480, 2560
        self.input_polls = 0
        self.pixel_format = None
        self.packet_send = None
        self.packet_poll = None
        self.closed = False
        self.journal: list[dict] = []
        self.frame_observer = None
        self.lib = C.CDLL(str(self.core_path))
        # Keep callbacks alive for as long as the native core can call them.
        self.callbacks = [EnvFn(self.environment), VideoFn(self.video), AudioFn(self.audio),
                          AudioBatchFn(self.audio_batch), PollFn(self.input_poll), InputFn(self.input_state)]
        for name, callback in zip(('retro_set_environment', 'retro_set_video_refresh', 'retro_set_audio_sample',
                                  'retro_set_audio_sample_batch', 'retro_set_input_poll', 'retro_set_input_state'), self.callbacks):
            fn = getattr(self.lib, name)
            fn.argtypes = [type(callback)]
            fn(callback)
        self.lib.retro_api_version.restype = C.c_uint
        self.lib.retro_get_system_info.argtypes = [C.POINTER(SystemInfo)]
        self.lib.retro_get_system_av_info.argtypes = [C.POINTER(AVInfo)]
        self.lib.retro_load_game.argtypes = [C.POINTER(GameInfo)]
        self.lib.retro_load_game.restype = C.c_bool
        self.lib.retro_get_memory_data.argtypes = [C.c_uint]
        self.lib.retro_get_memory_data.restype = C.c_void_p
        self.lib.retro_get_memory_size.argtypes = [C.c_uint]
        self.lib.retro_get_memory_size.restype = C.c_size_t
        self.lib.retro_serialize_size.restype = C.c_size_t
        self.lib.retro_serialize.argtypes = [C.c_void_p, C.c_size_t]
        self.lib.retro_serialize.restype = C.c_bool
        self.lib.retro_unserialize.argtypes = [C.c_void_p, C.c_size_t]
        self.lib.retro_unserialize.restype = C.c_bool
        self.lib.retro_init()

    def on_main(self, name: str) -> None:
        if threading.get_ident() != self.main_thread:
            self.callback_errors.append(name + ' invoked outside frontend thread')

    def environment(self, command: int, data: int) -> bool:
        self.on_main('environment')
        if command in (9, 31):
            C.cast(data, C.POINTER(C.c_char_p))[0] = self.system_bytes if command == 9 else self.save_bytes
            return True
        if command == 10:
            self.pixel_format = C.cast(data, C.POINTER(C.c_int))[0]
            return self.pixel_format == 1
        if command == 15:
            variable = C.cast(data, C.POINTER(Variable)).contents
            variable.value = self.options.get(variable.key)
            return variable.value is not None
        if command == 17:
            C.cast(data, C.POINTER(C.c_bool))[0] = self.options_changed
            self.options_changed = False
            return True
        if command == 12:
            self.keyboard = C.cast(C.cast(data, C.POINTER(C.c_void_p))[0], KeyboardFn)
            return True
        if command == 6:
            message = C.cast(data, C.POINTER(Message)).contents
            self.messages.append(message.message.decode(errors='replace'))
            return True
        if command == 7:
            self.shutdown = True
            return True
        if command == 78:
            self.net = NetCallbacks.from_buffer_copy(C.string_at(data, C.sizeof(NetCallbacks)))
            return True
        if command in (11, 16, 18, 36 | 0x10000):
            return True
        return False

    def video(self, data: int, width: int, height: int, pitch: int) -> None:
        self.on_main('video')
        self.video_frames += 1
        if data and data != C.c_void_p(-1).value:
            self.width, self.height, self.pitch = width, height, pitch
            self.last_frame = C.string_at(data, height * pitch)
            if any(self.last_frame):
                self.nonblack_frames += 1

    def audio(self, left: int, right: int) -> None:
        self.on_main('audio')
        self.audio_frames += 1
        self.nonzero_audio_batches += int(bool(left or right))

    def audio_batch(self, data, frames: int) -> int:
        self.on_main('audio_batch')
        self.audio_frames += frames
        if any(C.string_at(data, frames * 4)):
            self.nonzero_audio_batches += 1
        return frames

    def input_poll(self) -> None:
        self.on_main('input_poll')
        self.input_polls += 1

    def input_state(self, port: int, device: int, index: int, button: int) -> int:
        self.on_main('input_state')
        return int(port == 0 and device == 1 and button in self.buttons)

    def load(self, path: Path | None = None) -> bool:
        path_bytes = str(path or self.content).encode()
        info = GameInfo(path_bytes, None, 0, None)
        return bool(self.lib.retro_load_game(C.byref(info)))

    def run(self, frames: int, realtime: bool = True) -> None:
        for _ in range(frames):
            before = time.monotonic()
            self.lib.retro_run()
            if self.frame_observer is not None:
                self.frame_observer(self.telemetry())
            if self.shutdown:
                raise RuntimeError('Core requested shutdown: ' + '; '.join(self.messages))
            if realtime:
                time.sleep(max(0, 1 / 60 - (time.monotonic() - before)))

    def press(self, button: int, frames: int = 4) -> None:
        self.chord([button], frames)

    def chord(self, buttons: list[int], frames: int = 4, release_frames: int = 4) -> None:
        """Use ordinary simultaneous RetroPad inputs, including diagonal movement."""
        self.journal.append({'op': 'buttons', 'frame': self.video_frames,
                             'buttons': buttons, 'frames': frames})
        previous = set(self.buttons)
        self.buttons.update(buttons)
        try:
            self.run(frames)
        finally:
            self.buttons = previous
        self.run(release_frames)

    def serialize(self) -> bytes | None:
        """Capture the full libretro state buffer, or None when capture is unavailable."""
        capacity = self.lib.retro_serialize_size()
        if capacity == 0:
            return None
        if capacity > 256 * 1024 * 1024:
            raise RuntimeError(f'Unexpected serialize capacity: {capacity}')
        buffer = C.create_string_buffer(capacity)
        started = time.monotonic()
        success = bool(self.lib.retro_serialize(buffer, capacity))
        self.journal.append({'op': 'serialize', 'frame': self.video_frames, 'size': capacity,
                             'success': success, 'seconds': time.monotonic() - started})
        return buffer.raw if success else None

    def unserialize(self, payload: bytes) -> bool:
        buffer = C.create_string_buffer(payload) if payload else None
        started = time.monotonic()
        success = bool(self.lib.retro_unserialize(buffer, len(payload)))
        self.journal.append({'op': 'unserialize', 'frame': self.video_frames,
                             'size': len(payload), 'sha256': hashlib.sha256(payload).hexdigest(),
                             'success': success, 'seconds': time.monotonic() - started})
        return success

    def set_option(self, key: str, value: str) -> None:
        self.journal.append({'op': 'option', 'frame': self.video_frames, 'key': key, 'value': value})
        self.options[key.encode()] = value.encode()
        self.options_changed = True

    def type_text(self, text: str) -> None:
        if self.keyboard is None:
            raise RuntimeError('Core did not register a keyboard callback')
        for letter in text:
            self.keyboard(True, ord(letter.lower()), ord(letter), 0)
            self.run(2)
            self.keyboard(False, ord(letter.lower()), 0, 0)
            self.run(2)

    def key(self, key: int, frames: int = 2) -> None:
        if self.keyboard is None:
            raise RuntimeError('Core did not register a keyboard callback')
        self.keyboard(True, key, 0, 0)
        self.run(frames)
        self.keyboard(False, key, 0, 0)
        self.run(frames)

    def screenshot(self, path: Path) -> None:
        write_png(path, self.last_frame, self.width, self.height, self.pitch)

    def memory(self) -> bytes:
        size = self.lib.retro_get_memory_size(2)
        pointer = self.lib.retro_get_memory_data(2)
        return C.string_at(pointer, size) if pointer else b''

    def telemetry(self) -> dict:
        memory = self.memory()
        if len(memory) not in (256, 512) or memory[:4] != b'NPDX':
            return {'valid': False, 'length': len(memory)}
        version, size, flags, local, mask, frame = struct.unpack_from('<HHIIII', memory, 4)
        players = []
        for i in range(4):
            offset = 32 + 56 * i
            players.append({'name': memory[offset:offset+32].split(b'\0')[0].decode(errors='replace'),
                            'active': memory[offset+32], 'level': memory[offset+33],
                            'dungeon': memory[offset+34], 'class': memory[offset+35],
                            'x': struct.unpack_from('<H', memory, offset+36)[0],
                            'y': struct.unpack_from('<H', memory, offset+38)[0],
                            'hp': struct.unpack_from('<I', memory, offset+40)[0],
                            'max_hp': struct.unpack_from('<I', memory, offset+44)[0],
                            'mana': struct.unpack_from('<I', memory, offset+48)[0],
                            'max_mana': struct.unpack_from('<I', memory, offset+52)[0]})
        result = {'valid': (version, size) in ((1, 256), (2, 512), (3, 512)),
                  'abi_version': version, 'flags': flags, 'local_player': local,
                  'active_mask': mask, 'frame': frame, 'players': players}
        if version in (2, 3) and size == 512:
            result['checkpoint'] = {
                'status': struct.unpack_from('<I', memory, 24)[0],
                'target_tick': struct.unpack_from('<I', memory, 28)[0],
                'id': memory[256:289].split(b'\0')[0].decode(errors='replace'),
                'completed_generation': struct.unpack_from('<I', memory, 292)[0],
                'game_tick': struct.unpack_from('<I', memory, 296)[0],
            }
            names = ('inventory', 'ground_count', 'ground_items', 'gold', 'stash_gold',
                     'stash_count', 'stash_items', 'vendors', 'experience', 'quests')
            result['world'] = dict(zip(names, struct.unpack_from('<10I', memory, 300)))
        if version == 3 and size == 512:
            names = ('mode', 'recording', 'playback', 'snapshot_count', 'snapshot_bytes', 'state_generation')
            result['session'] = dict(zip(names, struct.unpack_from('<6I', memory, 340)))
            names = ('active_monsters', 'living_monsters', 'monsters', 'missile_count', 'missiles', 'current_level')
            result['combat'] = dict(zip(names, struct.unpack_from('<6I', memory, 364)))
        return result

    def close(self) -> None:
        if self.closed:
            return
        self.closed = True
        self.lib.retro_unload_game()
        self.lib.retro_deinit()


def install_assets(assets: Path, system: Path) -> None:
    """Prefer a link locally; copying also works for an ordinary Windows account."""
    target = system / 'devilutionx' / 'assets'
    target.parent.mkdir(parents=True, exist_ok=True)
    if target.exists():
        return
    try:
        target.symlink_to(assets.resolve(), target_is_directory=True)
    except OSError:
        shutil.copytree(assets.resolve(), target)


def pe_exports(core: Path) -> set[str]:
    """Read PE export names without needing binutils on the Windows test machine."""
    data = core.read_bytes()
    pe = struct.unpack_from('<I', data, 0x3c)[0]
    if data[pe:pe+4] != b'PE\0\0':
        raise ValueError('Not a PE binary')
    sections, optional_size = struct.unpack_from('<H12xH', data, pe+6)
    optional = pe+24
    magic = struct.unpack_from('<H', data, optional)[0]
    directory = optional + (112 if magic == 0x20b else 96)
    export_rva = struct.unpack_from('<I', data, directory)[0]
    table = optional + optional_size
    def offset(rva):
        for i in range(sections):
            size, address, raw_size, raw = struct.unpack_from('<4I', data, table+40*i+8)
            if address <= rva < address+max(size, raw_size):
                return raw+rva-address
        raise ValueError(f'Unmapped PE RVA: {rva}')
    export = offset(export_rva)
    name_count = struct.unpack_from('<I', data, export+24)[0]
    names = offset(struct.unpack_from('<I', data, export+32)[0])
    result = set()
    for i in range(name_count):
        name = offset(struct.unpack_from('<I', data, names+4*i)[0])
        result.add(data[name:data.index(b'\0', name)].decode('ascii'))
    return result


def check_exports(core: Path) -> list[str]:
    expected = {'retro_'+name for name in (
        'set_environment set_video_refresh set_audio_sample set_audio_sample_batch set_input_poll '
        'set_input_state init deinit api_version get_system_info get_system_av_info '
        'set_controller_port_device reset run serialize_size serialize unserialize cheat_reset '
        'cheat_set load_game load_game_special unload_game get_region get_memory_data get_memory_size').split()}
    if core.read_bytes()[:2] == b'MZ':
        actual = pe_exports(core)
    else:
        result = subprocess.run(['nm', '-D', '--defined-only', str(core)], check=True, text=True, capture_output=True)
        actual = {line.split()[-1].split('@@')[0] for line in result.stdout.splitlines() if line.split()}
    assert actual == expected, {'missing_exports': sorted(expected - actual), 'extra_exports': sorted(actual - expected)}
    return sorted(actual)


def smoke(args) -> dict:
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    system = out / 'system'
    install_assets(args.assets, system)
    exports = check_exports(args.core)
    frontend = Frontend(args.core, args.content, system, out / 'saves')
    try:
        assert frontend.lib.retro_api_version() == 1
        assert not frontend.load(out / 'missing' / 'DIABDAT.MPQ'), 'Missing content accepted'
        corrupt = out / 'corrupt' / 'spawn.mpq'
        corrupt.parent.mkdir(parents=True, exist_ok=True)
        corrupt.write_bytes(b'MPQ\x1a' + bytes(124))
        assert not frontend.load(corrupt), 'Zero-table MPQ that crashes libmpq was accepted'
        assert frontend.load(), frontend.messages
        assert frontend.net is not None and frontend.net.protocol_version, 'Netpacket interface not registered'
        serialize_capacity = frontend.lib.retro_serialize_size()
        assert not frontend.lib.retro_serialize(None, 0)
        assert not frontend.lib.retro_unserialize(None, 0)
        frontend.run(args.frames)
        frontend.screenshot(out / '01-menu.png')
        before = hashlib.sha256(frontend.last_frame).hexdigest()
        frontend.press(5)  # RetroPad down
        frontend.screenshot(out / '02-down.png')
        down = hashlib.sha256(frontend.last_frame).hexdigest()
        frontend.press(4)  # RetroPad up
        frontend.press(0)  # RetroPad B / confirm
        frontend.run(30)
        frontend.screenshot(out / '03-confirm.png')
        confirmed = hashlib.sha256(frontend.last_frame).hexdigest()
        assert before != down != confirmed, 'Controller interaction did not change presented frames'
        assert frontend.nonblack_frames > 0, 'No visible frame delivered'
        assert frontend.nonzero_audio_batches > 0, 'Audio stayed silent'
        assert frontend.pixel_format == 1
        assert frontend.video_frames == frontend.input_polls
        assert frontend.audio_frames == frontend.video_frames * 735
        telemetry = frontend.telemetry()
        assert telemetry['valid'] and telemetry['frame'] > 0, telemetry
        assert not frontend.callback_errors, frontend.callback_errors
        info, av = SystemInfo(), AVInfo()
        frontend.lib.retro_get_system_info(C.byref(info))
        frontend.lib.retro_get_system_av_info(C.byref(av))
        assert (av.geometry.base_width, av.geometry.base_height) == (640, 480)
        assert (av.timing.fps, av.timing.sample_rate) == (60, 44100)
        started = time.monotonic()
        frontend.lib.retro_unload_game()
        unload_seconds = time.monotonic() - started
        assert unload_seconds < 3, 'Slow or stalled unload'
        assert not frontend.load(), 'Unsupported in-process engine reload was accepted'
        return {'status': 'passed', 'frontend': 'minimal ctypes frontend (not RetroArch)',
                'content': args.content.name, 'core_sha256': hashlib.sha256(args.core.read_bytes()).hexdigest(),
                'core_name': info.name.decode(), 'core_version': info.version.decode(),
                'exports': len(exports), 'video_frames': frontend.video_frames,
                'serialize_capacity': serialize_capacity, 'runtime_platform': os.name,
                'nonblack_frames': frontend.nonblack_frames, 'audio_frames': frontend.audio_frames,
                'nonzero_audio_batches': frontend.nonzero_audio_batches,
                'unload_seconds': round(unload_seconds, 4),
                'frame_hashes': {'menu': before, 'down': down, 'confirm': confirmed},
                'telemetry': telemetry, 'messages': frontend.messages,
                'limitations': ['Frame changes plus screenshots require visual review to prove menu selection.',
                                'No RetroArch lobby, relay or multiplayer game test in this smoke check.',
                                'The runtime_platform field identifies the executing Python ABI; Wine is not native Windows.']}
    finally:
        frontend.close()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--core', type=Path, required=True)
    parser.add_argument('--content', type=Path, required=True)
    parser.add_argument('--assets', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--frames', type=int, default=120)
    args = parser.parse_args()
    report = smoke(args)
    (args.output / 'smoke-report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
