#!/usr/bin/env python3
"""Validate coordinated four-player checkpoints using fresh real core processes.

This test operates the normal menus with controller/keyboard input. The caller
must provide the game archive. It never writes to engine memory or bypasses a
checkpoint admission check. The packet relay is a minimal frontend, not a
RetroArch lobby or Internet relay implementation.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import time
import traceback

from libretro_four_player import Room, create_game, exercise_movement, game_state


def world_state(room):
    room.command(list(room.connections), {'op': 'telemetry'})
    return {room.state[client]['local_player']: room.state[client]['world'] for client in room.clients}


def drop_starting_item(room):
    """Lift the warrior's spare club and drop it using normal RetroPad actions."""
    before = world_state(room)
    room.press('inventory', [0])
    room.press('primary', [0])
    room.press('spell', [0])
    room.press('inventory', [0])
    room.settle(60)
    after = world_state(room)
    assert all(after[seat]['ground_count'] == before[seat]['ground_count'] + 1 for seat in range(4)), (before, after)
    assert after[0]['inventory'] != before[0]['inventory'], (before, after)
    assert len({state['ground_items'] for state in after.values()}) == 1, after
    room.snapshot('dropped-starting-club')
    return {'before': before, 'after': after}


def pick_up_item(room):
    before = world_state(room)
    room.press('secondary', [0])
    room.settle(90)
    after = world_state(room)
    assert all(after[seat]['ground_count'] == before[seat]['ground_count'] - 1 for seat in range(4)), (before, after)
    assert after[0]['inventory'] != before[0]['inventory'], (before, after)
    room.snapshot('picked-up-club')
    return {'before': before, 'after': after}


def request_checkpoint(room, action):
    expected = {'save': 4, 'resume': 6}[action]
    initial_replies = room.command(list(room.connections), {'op': 'telemetry'})
    old_generations = {}
    for client, state in room.state.items():
        assert state['abi_version'] >= 2, 'The core needs checkpoint telemetry ABI 2 or newer'
        old_generations[client] = state['checkpoint']['completed_generation']
    room.command([0], {'op': 'option', 'key': 'devilutionx_nelfeplay_checkpoint', 'value': 'none'})
    room.settle(4)
    room.command([0], {'op': 'option', 'key': 'devilutionx_nelfeplay_checkpoint', 'value': action})
    room.settle(6)
    last_failure_check = 0.0

    def completed():
        nonlocal last_failure_check
        checkpoints = {client: state['checkpoint'] for client, state in room.state.items()}
        # Rejected is sticky. A valid retry may reach some peers before others;
        # the host reports any fresh group rejection, so do not treat an old
        # guest's sticky status as failure of the new transaction.
        if checkpoints[0]['status'] in (7, 8) and time.monotonic() - last_failure_check > 0.15:
            last_failure_check = time.monotonic()
            messages = room.command(list(room.connections), {'op': 'telemetry'})
            new_notices = messages[0]['messages'][len(initial_replies[0]['messages']):]
            if any(notice.startswith('Checkpoint cancelled:') for notice in new_notices):
                raise AssertionError({'checkpoint_action': action, 'failed': checkpoints, 'messages': messages})
        return all(checkpoints[client]['status'] == expected
                   and checkpoints[client]['completed_generation'] > old_generations[client]
                   for client in room.clients)

    started = time.monotonic()
    room.wait(completed, timeout=150)
    room.settle(12)
    room.snapshot('checkpoint-' + action)
    checkpoints = {client: state['checkpoint'] for client, state in room.state.items()}
    checkpoint_ids = {state['id'] for state in checkpoints.values()}
    assert len(checkpoint_ids) == 1 and next(iter(checkpoint_ids)), checkpoints
    assert len({state['target_tick'] for state in checkpoints.values()}) == 1, checkpoints
    return {'seconds': round(time.monotonic() - started, 3), 'id': next(iter(checkpoint_ids)),
            'peers': checkpoints, 'players': game_state(room), 'world': world_state(room)}


def clean_close(room):
    result = room.close()
    assert not result['forced_terminations'], result
    assert all(code == 0 for code in result['exit_codes'].values()), result
    return result


def local_files(root):
    """Record file identities without bundling or revealing game archive data."""
    return {str(path.relative_to(root)): {'bytes': path.stat().st_size,
                                         'sha256': hashlib.sha256(path.read_bytes()).hexdigest()}
            for path in sorted(root.glob('saves-*/**/*')) if path.is_file()}


def reject_corrupt_guest_bundle(room, checkpoint_id):
    candidates = list(room.saves.glob(f'saves-3/**/{checkpoint_id}/seat-3/engine.bin'))
    assert len(candidates) == 1, candidates
    path = candidates[0]
    original = path.read_bytes()
    assert original, path
    before_players = game_state(room)
    before_world = world_state(room)
    before_generations = {client: state['checkpoint']['completed_generation']
                          for client, state in room.state.items()}
    markers = {p: p.read_bytes() for p in room.saves.glob('saves-*/**/latest-seat-*')
               if p.is_file() and len(p.name) == len('latest-seat-0')}
    corrupted = bytearray(original)
    corrupted[-1] ^= 0x80
    path.write_bytes(corrupted)
    rejected = False
    try:
        try:
            request_checkpoint(room, 'resume')
        except AssertionError:
            rejected = True
        assert rejected, 'A guest with a corrupted checkpoint was allowed to restore'
        room.wait(lambda: all(state['checkpoint']['status'] == 7 for state in room.state.values()), timeout=20)
        room.settle(30)
        assert game_state(room) == before_players, 'Rejected restore changed live players'
        assert world_state(room) == before_world, 'Rejected restore changed live inventory/world state'
        assert all(state['checkpoint']['completed_generation'] == before_generations[client]
                   for client, state in room.state.items()), room.state
        assert all(p.read_bytes() == contents for p, contents in markers.items()), 'Rejected restore changed latest marker'
        room.snapshot('rejected-corrupt-guest-checkpoint')
        return {'rejected_by_every_peer': True, 'generations_unchanged': True,
                'live_player_and_world_state_unchanged': True, 'latest_markers_unchanged': True}
    finally:
        path.write_bytes(original)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--core', required=True, type=Path)
    parser.add_argument('--content', required=True, type=Path)
    parser.add_argument('--assets', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--test-rejection', action='store_true',
                        help='Corrupt one guest bundle, prove a clean group rejection, then repair and resume')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    report = {'status': 'running', 'core_sha256': hashlib.sha256(args.core.read_bytes()).hexdigest(),
              'frontend': 'minimal ctypes frontend with reliable in-memory relay, not RetroArch',
              'content': args.content.name}
    rooms = []
    try:
        initial = Room(args)
        rooms.append(initial)
        print('Creating the initial four-player game through normal menus...', flush=True)
        create_game(initial)
        report['initial_movements'] = exercise_movement(initial)
        report['drop_before_save'] = drop_starting_item(initial)
        print('Requesting a coordinated group checkpoint...', flush=True)
        report['save'] = request_checkpoint(initial, 'save')
        report['files_after_save'] = local_files(initial.saves)
        report['pickup_after_save'] = pick_up_item(initial)
        report['changes_after_save'] = exercise_movement(initial)
        assert game_state(initial) != report['save']['players'], 'The test must change state after saving'
        report['first_shutdown'] = clean_close(initial)
        report['initial_screenshots'] = str(initial.run_dir)
        print('Restarting four processes with new endpoint IDs and the same heroes...', flush=True)

        # A new frontend room has new transport endpoint IDs. Stable seat order
        # and the same local heroes identify the original campaign participants.
        resumed = Room(args, client_ids=[0, 1024, 23, 65534], saves=initial.saves)
        rooms.append(resumed)
        create_game(resumed, existing_heroes=True)
        report['before_resume'] = game_state(resumed)
        if args.test_rejection:
            print('Checking that one corrupted guest bundle aborts the complete restore...', flush=True)
            report['corrupt_bundle_rejection'] = reject_corrupt_guest_bundle(resumed, report['save']['id'])
        print('Requesting coordinated resume and comparing the saved state...', flush=True)
        report['resume'] = request_checkpoint(resumed, 'resume')
        assert report['resume']['id'] == report['save']['id'], (report['save'], report['resume'])
        assert report['resume']['players'] == report['save']['players'], (report['save'], report['resume'])
        assert report['resume']['world'] == report['save']['world'], (report['save']['world'], report['resume']['world'])
        report['restored_player_state_matches'] = True
        report['restored_inventory_ground_stash_vendors_quests_match'] = True
        saved_tick = report['save']['peers'][0]['target_tick']
        assert all(saved_tick <= state['game_tick'] < saved_tick + 100
                   for state in report['resume']['peers'].values()), (saved_tick, report['resume']['peers'])

        # Successful status alone is insufficient: every restored participant
        # must leave the freeze barrier and execute synchronized game turns.
        before_ticks = {client: state['checkpoint']['game_tick'] for client, state in resumed.state.items()}
        resumed.settle(90)
        report['ticks_after_release'] = {client: state['checkpoint']['game_tick']
                                         for client, state in resumed.state.items()}
        assert all(report['ticks_after_release'][client] > tick
                   for client, tick in before_ticks.items()), (before_ticks, report['ticks_after_release'])
        report['pickup_after_resume'] = pick_up_item(resumed)
        report['post_resume_movements'] = exercise_movement(resumed)
        print('All four restored peers can advance and move again.', flush=True)
        report['second_shutdown'] = clean_close(resumed)
        report['resumed_screenshots'] = str(resumed.run_dir)
        report['files_after_resume'] = local_files(initial.saves)
        report['status'] = 'passed'
        report['limitations'] = [
            'Uses the official shareware or the caller-provided archive, not a full campaign playthrough.',
            'Verifies coordinated town checkpoint and process restart, not arbitrary combat savestates.',
            'Does not validate RetroArch lobby, Internet relay, Windows runtime, or a full dungeon progression.',
        ]
    except BaseException:
        report['status'] = 'failed'
        report['error'] = traceback.format_exc()
        report['last_states'] = {str(room.run_dir): room.state for room in rooms}
        raise
    finally:
        report['cleanup'] = {str(room.run_dir): room.close() for room in rooms}
        (args.output / 'checkpoint-report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2), flush=True)


if __name__ == '__main__':
    main()
