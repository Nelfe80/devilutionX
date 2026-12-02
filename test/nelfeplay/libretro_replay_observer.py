#!/usr/bin/env python3
"""Real core recording/replay and extra-endpoint observer integration.

Records a native four-player game from the host's world view, observes a guest
through the host, then plays the recording in a fresh process with no network.
All game actions use the public libretro frontend. No engine state is injected.
The packet relay is a minimal frontend, not a RetroArch lobby test.
"""
from __future__ import annotations

import argparse
import ctypes
import faulthandler
import hashlib
import json
import multiprocessing as MP
import os
from pathlib import Path
import shutil
import struct
import time
import traceback
import zlib

from libretro_four_player import Room, create_game, game_state
from libretro_smoke import Frontend, install_assets


def saves(root):
    return {str(path.relative_to(root)): hashlib.sha256(path.read_bytes()).hexdigest()
            for path in sorted(root.rglob('*')) if path.is_file() and path.suffix in ('.sv', '.hsv')}


def copy_saves(source, destination):
    for path in source.rglob('*'):
        if path.is_file() and path.suffix in ('.sv', '.hsv') and 'checkpoints' not in path.relative_to(source).parts:
            target = destination / path.relative_to(source)
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(path, target)


def fingerprint(state):
    return {'players': state['players'], 'world': state['world'],
            'combat': state['combat'], 'local_player': state['local_player'],
            'active_mask': state['active_mask']}


def inspect_recording(path):
    data = path.read_bytes()
    assert data[:8] == b'NDXREPL1' and len(data) >= 88, 'Missing native world recording header'
    assert zlib.crc32(data[:84]) == struct.unpack_from('<I', data, 84)[0]
    cursor, count, raw_bytes, compressed_bytes, keyframes = 88, 0, 0, 0, 0
    last_time, ticks, initial_audio = 0, [], False
    previous = b''
    engine_frames, visual_frames, audio_frames = 0, 0, 0
    while cursor < len(data):
        size = struct.unpack_from('<I', data, cursor)[0]
        cursor += 4
        encoded = data[cursor:cursor + size]
        assert len(encoded) == size and encoded[:4] == b'NDXF' and size >= 44
        assert zlib.crc32(encoded[:40]) == struct.unpack_from('<I', encoded, 40)[0]
        sequence, tick, elapsed, raw, compressed = struct.unpack_from('<QIIII', encoded, 8)
        assert sequence == count + 1 and elapsed >= last_time and compressed == size - 44
        if encoded[5] == 1:
            keyframes += 1
        world = zlib.decompress(encoded[44:])
        if not encoded[5]:
            assert len(previous) == len(world)
            assert zlib.crc32(previous) == struct.unpack_from('<I', encoded, 36)[0]
            world = bytes(a ^ b for a, b in zip(world, previous))
        assert len(world) == raw and world[:4] == b'NPWF', 'Recording is not a world/audio envelope'
        assert zlib.crc32(world) == struct.unpack_from('<I', encoded, 32)[0]
        previous = world
        version, engine_size, padded, samples, rate = struct.unpack_from('<5I', world, 4)
        assert version in (1, 2) and rate == 44100
        kind, visual_size = struct.unpack_from('<2I', world, 24) if version == 2 else (0, 0)
        if kind == 0:
            assert engine_size > 10000 and padded >= engine_size and visual_size == 0
            engine_frames += 1
        else:
            assert kind == 1 and engine_size == padded == 0 and visual_size == 640 * 480 * 4
            visual_frames += 1
        pcm_offset = (32 if version == 2 else 24) + padded + visual_size
        audible = any(world[pcm_offset:pcm_offset + samples * 2])
        audio_frames += audible
        if count == 0:
            initial_audio = audible
        raw_bytes += raw
        compressed_bytes += compressed
        ticks.append(tick)
        count += 1
        last_time = elapsed
        cursor += size
    assert cursor == len(data) and count >= 5 and keyframes >= 1
    return {'frames': count, 'bytes': len(data), 'uncompressed_bytes': raw_bytes,
            'compression_ratio': round(len(data) / raw_bytes, 6), 'duration_ms': last_time,
            'first_tick': ticks[0], 'last_tick': ticks[-1], 'keyframes': keyframes,
            'engine_frames': engine_frames, 'visual_frames': visual_frames, 'audible_frames': audio_frames,
            'initial_audio_nonzero': initial_audio,
            'sha256': hashlib.sha256(data).hexdigest()}


def replay_worker(connection, core, content, system, save, output, frame_count, expected):
    frontend = None
    try:
        root = Path(output)
        root.mkdir(parents=True, exist_ok=True)
        faulthandler.enable()
        native_trace = os.environ.get('NELFEPLAY_NATIVE_TRACE')
        if native_trace:
            ctypes.CDLL(native_trace).install_native_trace()
        before = saves(Path(save))
        frontend = Frontend(Path(core), Path(content), Path(system), Path(save), netplay=False,
                            core_options={'devilutionx_nelfeplay_session': 'replay'})
        assert frontend.load(), frontend.messages
        started = time.monotonic()
        deadline = started + 180
        seen = []
        while time.monotonic() < deadline:
            frontend.run(1)
            state = frontend.telemetry()
            session = state.get('session', {})
            if session.get('snapshot_count') and (not seen or seen[-1]['tick'] != state['checkpoint']['game_tick']):
                seen.append({'tick': state['checkpoint']['game_tick'], 'players': state['players']})
            if session.get('playback') == 4:
                raise AssertionError({'state': state, 'messages': frontend.messages})
            if session.get('playback') == 3 and session.get('snapshot_count', 0) >= frame_count:
                break
        else:
            raise TimeoutError({'state': frontend.telemetry(), 'messages': frontend.messages})
        state = frontend.telemetry()
        assert state['session']['mode'] == 1 and state['session']['snapshot_count'] == frame_count, state
        assert fingerprint(state) == expected, {'expected': expected, 'replayed': fingerprint(state)}
        frontend.screenshot(root / 'fresh-replay-final.png')
        before_input = fingerprint(state)
        frontend.press(7, frames=60)
        frontend.press(13, frames=4)
        frontend.key(ord('x'), frames=3)
        frontend.run(30)
        assert fingerprint(frontend.telemetry()) == before_input, 'Read-only replay accepted game actions'
        assert frontend.serialize() is None, 'Read-only replay allowed saving a new game state'
        assert frontend.nonzero_audio_batches > 0, 'Replayed audio remained silent'
        result = {'state': state, 'seconds': round(time.monotonic() - started, 3),
                  'played_frames': len(seen), 'audio_frames': frontend.audio_frames,
                  'nonzero_audio_batches': frontend.nonzero_audio_batches,
                  'messages': frontend.messages, 'callback_errors': frontend.callback_errors,
                  'input_ignored': True, 'new_savestate_refused': True, 'seen': seen}
        frontend.close()
        assert saves(Path(save)) == before, 'Replay modified a hero or stash file'
        result['native_files_unchanged'] = True
        connection.send(('passed', result))
    except BaseException:
        connection.send(('error', traceback.format_exc()))
    finally:
        if frontend is not None:
            frontend.close()
        connection.close()


def play_in_new_process(args, replay, count, expected, source_saves):
    output = args.output / 'fresh-replay'
    system, save = output / 'system', output / 'saves'
    install_assets(args.assets, system)
    copy_saves(source_saves, save)
    target = save / 'devilutionx-nelfeplay' / 'diablo' / 'replays' / 'latest.npr'
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(replay, target)
    context = MP.get_context('spawn')
    parent, child = context.Pipe()
    process = context.Process(target=replay_worker, args=(child, str(args.core.resolve()),
        str(args.content.resolve()), str(system.resolve()), str(save.resolve()), str(output.resolve()), count, expected))
    process.start()
    child.close()
    try:
        if not parent.poll(210):
            raise TimeoutError('Fresh replay process did not finish')
        try:
            status, result = parent.recv()
        except EOFError:
            process.join(timeout=3)
            raise RuntimeError(f'Replay child terminated before reporting: exit={process.exitcode}')
        process.join(timeout=10)
        assert status == 'passed', result
        assert process.exitcode == 0, process.exitcode
        return result
    finally:
        if process.is_alive():
            process.terminate()
            process.join(timeout=3)
        parent.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--core', required=True, type=Path)
    parser.add_argument('--content', required=True, type=Path)
    parser.add_argument('--assets', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--heroes', type=Path, help='Copy compatible saves-0..3, preserving the original evidence')
    parser.add_argument('--replay-report', type=Path, help='Replay-only: existing report with expected_final_world')
    parser.add_argument('--recording', type=Path, help='Replay-only: an existing latest.npr')
    args = parser.parse_args()
    args.output = args.output.resolve()
    args.output.mkdir(parents=True, exist_ok=True)
    if args.replay_report:
        old = json.loads(args.replay_report.read_text())
        metadata = inspect_recording(args.recording)
        result = play_in_new_process(args, args.recording, metadata['frames'],
                                     old['recording']['expected_final_world'], args.heroes)
        report = {'status': 'passed', 'recording': metadata, 'fresh_replay': result}
        (args.output / 'fresh-replay-report.json').write_text(json.dumps(report, indent=2) + '\n')
        print(json.dumps({'status': 'passed', 'recording': metadata}, indent=2), flush=True)
        return
    copied = None
    if args.heroes:
        copied = args.output / 'actor-saves'
        for seat in range(4):
            copy_saves(args.heroes / f'saves-{seat}', copied / f'saves-{seat}')
    report = {'core_sha256': hashlib.sha256(args.core.read_bytes()).hexdigest(),
              'frontend': 'ctypes, fresh processes, reliable in-memory Netpacket relay; not a RetroArch Internet lobby'}
    room = None
    try:
        room = Room(args, saves=copied)
        create_game(room, existing_heroes=bool(copied))
        print('Four native actors joined; enabling host world recording.', flush=True)
        room.command([0], {'op': 'option', 'key': 'devilutionx_nelfeplay_recording', 'value': 'on'})
        room.settle(90)
        replies = room.command([0], {'op': 'telemetry'})
        assert replies[0]['state']['session']['recording'] == 1, replies[0]
        room.chord(['select', 'start'], [0])
        room.settle(24)
        room.press('back', [0])
        room.settle(30)
        before = game_state(room)
        room.press('right', [0], frames=18)
        room.press('down', [7], frames=18)
        room.settle(90)
        after = game_state(room)
        assert any((before[i]['x'], before[i]['y']) != (after[i]['x'], after[i]['y']) for i in (0, 1)), (before, after)
        room.settle(30)
        room.command([0], {'op': 'option', 'key': 'devilutionx_nelfeplay_recording', 'value': 'off'})
        room.settle(12)
        source = room.command([0], {'op': 'telemetry'})[0]['state']
        assert source['session']['recording'] == 2, source
        expected = fingerprint(source)
        recordings = list((room.saves / 'saves-0').rglob('latest.npr'))
        assert len(recordings) == 1, recordings
        recording = recordings[0]
        report['recording'] = inspect_recording(recording)
        report['recording']['expected_final_world'] = expected
        print('Recording closed; adding fifth endpoint as observer of player2.', flush=True)
        observer = 65534
        observer_saves = room.saves / f'observer-save-{observer}'
        copy_saves(room.saves / 'saves-1', observer_saves)
        observer_files = saves(observer_saves)
        room.add_observer(observer, view='player2')
        room.wait(lambda: room.state.get(observer, {}).get('session', {}).get('snapshot_count', 0) >= 3, 90)
        room.settle(12)
        replies = room.command([7, observer], {'op': 'telemetry'})
        observed = replies[observer]['state']
        assert observed['session']['mode'] == 2 and observed['local_player'] == 1, observed
        assert fingerprint(observed) == fingerprint(replies[7]['state']), replies
        observer_audio_before = replies[observer]['nonzero_audio_batches']
        room.press('right', [7], frames=24)
        room.settle(90)
        room.wait(lambda: fingerprint(room.state[observer]) == fingerprint(room.state[7]), 20)
        party_before = game_state(room)
        room.press('right', [observer], frames=60)
        room.press('inventory', [observer])
        room.press('primary', [observer])
        room.settle(30)
        party_after = game_state(room)
        assert party_after == party_before, 'Observer input changed a native actor'
        save_attempt = room.command([observer], {'op': 'serialize', 'name': 'forbidden-state.bin'})[observer]
        assert save_attempt['result'] is None, save_attempt
        replies = room.command([7, observer], {'op': 'telemetry'})
        assert replies[observer]['nonzero_audio_batches'] > observer_audio_before, replies[observer]
        assert fingerprint(replies[observer]['state']) == fingerprint(replies[7]['state']), replies
        room.snapshot('observer-player2')
        report['observer'] = {'endpoint': observer, 'native_actor_mask': 15,
                              'source': replies[7], 'observer': replies[observer],
                              'input_ignored': True, 'new_savestate_refused': True,
                              'source_world_matches': True}
        report['packets'] = dict(room.packets)
        report['shutdown'] = room.close()
        assert not report['shutdown']['forced_terminations'], report['shutdown']
        assert all(code == 0 for code in report['shutdown']['exit_codes'].values()), report['shutdown']
        assert saves(observer_saves) == observer_files, 'Observer modified a hero or stash file'
        report['observer']['native_files_unchanged'] = True
        print('Observer and four actors closed; replaying in a fresh offline process.', flush=True)
        report['fresh_replay'] = play_in_new_process(args, recording, report['recording']['frames'], expected,
                                                    room.saves / 'saves-0')
        report['status'] = 'passed'
        report['limits'] = ['Records one player world view with visible replicas, not four resimulated engines.',
                            'Observer follows a selected player view; no free camera or four-view mosaic.',
                            'Real frontend integration, not native Windows or public RetroArch lobby validation.']
    except BaseException:
        report['status'] = 'failed'
        report['error'] = traceback.format_exc()
        if room is not None:
            report['states'] = room.state
            report['actions_path'] = str(room.run_dir / 'frontend-actions.json')
        raise
    finally:
        if room is not None:
            report['shutdown'] = room.close()
        (args.output / 'replay-observer-report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps({key: report[key] for key in ('status', 'recording', 'packets')}, indent=2), flush=True)


if __name__ == '__main__':
    main()
