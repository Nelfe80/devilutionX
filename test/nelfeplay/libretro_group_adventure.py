#!/usr/bin/env python3
"""Restore a four-player campaign across processes with a real dungeon world.

One player enters and fights in the dungeon; the other three stay in town.
All participation, movement, combat and checkpoint operations use public APIs.
The game archive is supplied by the caller and is not distributed.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import traceback

from libretro_four_player import BUTTONS, Room, create_game, game_state
from libretro_checkpoint import clean_close, request_checkpoint, world_state
from libretro_adventure import room_cathedral, player_state
from libretro_solo_state import find_combat


class Actor:
    def __init__(self, room, client=0):
        self.room, self.client = room, client
    def telemetry(self):
        return self.room.command([self.client], {'op': 'telemetry'})[self.client]['state']
    def press(self, button, frames=4):
        name = {value: key for key, value in BUTTONS.items()}[button]
        self.room.press(name, [self.client], frames)
    def run(self, frames):
        self.room.settle(frames)


def frozen_states(room, checkpoint_id, status):
    result = {}
    for client in room.clients:
        samples = [state for state in room.frozen.get(client, [])
                   if state['checkpoint']['id'] == checkpoint_id and state['checkpoint']['status'] == status
                   and state['checkpoint']['game_tick'] == state['checkpoint']['target_tick']]
        assert samples, {'error': 'No public state observed at the checkpoint barrier',
                         'client': client, 'status': status, 'samples': room.frozen}
        result[samples[-1]['local_player']] = samples[-1]
    return result


def restored_states(room, checkpoint_id):
    result = {}
    for client in room.clients:
        samples = [state for state in room.frozen.get(client, [])
                   if state['checkpoint']['id'] == checkpoint_id and state['checkpoint']['status'] == 6]
        assert samples, {'client': client, 'samples': room.frozen}
        first = samples[0]
        result[first['local_player']] = first
    return result


def resume_fixture(args):
    """Re-use a committed real dungeon checkpoint for the final core regression."""
    source = json.loads(args.resume_from.read_text())
    checkpoint_id = source['save']['id']
    if 'frozen_at_save' in source:
        saved = {int(seat): state for seat, state in source['frozen_at_save'].items()}
    else:
        saved = {}
        for clients in source['barrier_states'].values():
            for samples in clients.values():
                staged = [state for state in samples if state['checkpoint']['id'] == checkpoint_id
                          and state['checkpoint']['status'] == 3]
                if staged:
                    saved[staged[-1]['local_player']] = staged[-1]
    assert set(saved) == {0, 1, 2, 3}, saved
    saves = args.output / 'local-saves'
    shutil.copytree(args.resume_from.parent / 'local-saves', saves)
    room = Room(args, client_ids=[0, 1001, 2002, 3003], saves=saves)
    report = {'status': 'running', 'core_sha256': hashlib.sha256(args.core.read_bytes()).hexdigest(),
              'source_report': str(args.resume_from), 'saved_core_sha256': source['core_sha256'],
              'save': source['save'], 'frozen_at_save': saved}
    try:
        print('Creating a fresh four-process room for the committed dungeon checkpoint...', flush=True)
        create_game(room, existing_heroes=True)
        report['before_resume'] = game_state(room)
        assert all(player['dungeon'] == 0 for player in report['before_resume'])
        report['resume'] = request_checkpoint(room, 'resume')
        assert report['resume']['id'] == checkpoint_id, report['resume']
        actual = restored_states(room, checkpoint_id)
        report['after_restore'] = actual
        for seat in range(4):
            for field in ('players', 'world', 'combat', 'active_mask', 'local_player'):
                assert actual[seat][field] == saved[seat][field], {
                    'seat': seat, 'field': field, 'saved': saved[seat][field], 'restored': actual[seat][field]}
            assert saved[seat]['checkpoint']['game_tick'] <= actual[seat]['checkpoint']['game_tick'] < saved[seat]['checkpoint']['game_tick'] + 16
        report['all_four_player_world_and_monster_states_match'] = True
        before = {client: state['checkpoint']['game_tick'] for client, state in room.state.items()}
        room.settle(90)
        assert all(room.state[client]['checkpoint']['game_tick'] > tick for client, tick in before.items())
        report['all_four_worlds_advance_after_release'] = True
        room.snapshot('restored-dungeon-world')
        report['status'] = 'passed'
    except BaseException:
        report['status'] = 'failed'
        report['error'] = traceback.format_exc()
        report['last_states'] = room.state
        report['barrier_states'] = room.frozen
        raise
    finally:
        report['shutdown'] = room.close()
        (args.output / 'group-adventure-report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('core', 'content', 'assets', 'output'):
        parser.add_argument('--' + key, required=True, type=Path)
    parser.add_argument('--native-saves', type=Path, help='Directory containing saves-0..3 heroes for faster menu setup')
    parser.add_argument('--resume-from', type=Path, help='Re-use a committed dungeon checkpoint from an earlier report')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    if args.resume_from:
        return resume_fixture(args)
    saves = args.output / 'local-saves'
    if args.native_saves:
        saves.mkdir()
        for seat in range(4):
            shutil.copytree(args.native_saves / f'saves-{seat}', saves / f'saves-{seat}')
    rooms = []
    report = {'status': 'running', 'core_sha256': hashlib.sha256(args.core.read_bytes()).hexdigest(),
              'frontend': 'minimal ctypes frontend with reliable in-memory Netpacket relay; not RetroArch',
              'content': args.content.name}
    try:
        room = Room(args, saves=saves)
        rooms.append(room)
        print('Creating four-player party through normal menus...', flush=True)
        create_game(room, existing_heroes=bool(args.native_saves))
        direct = room.command(room.clients, {'op': 'serialize', 'name': 'forbidden-network.state'})
        assert all(reply['result'] is None for reply in direct.values()), direct
        report['direct_network_serialization_rejected'] = True
        report['route'] = room_cathedral(room)
        print('Host entered the dungeon; the three guests remain in town.', flush=True)
        players = game_state(room)
        assert players[0]['dungeon'] == 1 and all(p['dungeon'] == 0 for p in players[1:]), players
        room.snapshot('dungeon-before-group-save')
        report['save'] = request_checkpoint(room, 'save')
        report['frozen_at_save'] = frozen_states(room, report['save']['id'], 3)
        print('Four-player dungeon snapshot committed. Exercising combat...', flush=True)
        actor = Actor(room)
        report['combat_path'] = find_combat(actor)
        baseline_xp = report['save']['world'][0]['experience']
        for _ in range(12):
            actor.press(BUTTONS['primary'], 120)
            after = actor.telemetry()
            if after['world']['experience'] > baseline_xp:
                break
            assert player_state(after)['hp'] > 0, after
        else:
            raise AssertionError({'error': 'No enemy defeated after saving dungeon', 'state': after})
        report['after_combat'] = after
        assert after['combat']['living_monsters'] < report['frozen_at_save'][0]['combat']['living_monsters'], after
        for client in room.clients[1:]:
            room.press('right', [client], 24)
        room.snapshot('changed-dungeon-after-save')
        report['first_shutdown'] = clean_close(room)
        print('Restarting all four processes into a fresh room, then restoring...', flush=True)
        resumed = Room(args, client_ids=[0, 1001, 2002, 3003], saves=saves)
        rooms.append(resumed)
        create_game(resumed, existing_heroes=True)
        report['resume'] = request_checkpoint(resumed, 'resume')
        report['frozen_after_restore'] = restored_states(resumed, report['save']['id'])
        for seat in range(4):
            expected = report['frozen_at_save'][seat]
            actual = report['frozen_after_restore'][seat]
            for field in ('players', 'world', 'combat', 'active_mask', 'local_player'):
                assert actual[field] == expected[field], {'seat': seat, 'field': field,
                                                         'saved': expected[field], 'restored': actual[field]}
            assert expected['checkpoint']['game_tick'] <= actual['checkpoint']['game_tick'] < expected['checkpoint']['game_tick'] + 16
        report['all_four_frozen_worlds_match_exactly'] = True
        before = {client: state['checkpoint']['game_tick'] for client, state in resumed.state.items()}
        resumed.settle(90)
        assert all(resumed.state[client]['checkpoint']['game_tick'] > tick for client, tick in before.items())
        report['all_four_worlds_advance_after_release'] = True
        room_states = resumed.command(resumed.clients, {'op': 'telemetry'})
        report['after_release'] = {client: reply['state'] for client, reply in room_states.items()}
        resumed.snapshot('restored-dungeon-world')
        report['second_shutdown'] = clean_close(resumed)
        report['status'] = 'passed'
        report['limitations'] = ['Uses shareware and the first dungeon; not an entire campaign or Hellfire playthrough.',
                                 'The reliable packet relay is local test code; Internet relay/lobby interoperability is separate.']
    except BaseException:
        report['status'] = 'failed'
        report['error'] = traceback.format_exc()
        report['last_states'] = {str(room.run_dir): room.state for room in rooms}
        report['barrier_states'] = {str(room.run_dir): room.frozen for room in rooms}
        raise
    finally:
        report['cleanup'] = {str(room.run_dir): room.close() for room in rooms}
        (args.output / 'group-adventure-report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2), flush=True)


if __name__ == '__main__':
    main()
