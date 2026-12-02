#!/usr/bin/env python3
"""Exercise real solo libretro states, reverse restore order and dungeon combat.

The reverse restore sequence follows the public libretro API used for rewind.
It is not a RetroArch application test and is never run with Netpacket active.
Game data is supplied by the caller and is not included in the repository.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import traceback

from libretro_smoke import Frontend, install_assets
from libretro_four_player import BUTTONS
from libretro_adventure import create_solo_game, player_state, solo_cathedral


def projection(state):
    result = {'players': state['players'], 'world': state['world'],
              'active_mask': state['active_mask'], 'local_player': state['local_player'],
              'game_tick': state['checkpoint']['game_tick']}
    if 'combat' in state:
        result['combat'] = state['combat']
    return result


def capture(frontend):
    payload = frontend.serialize()
    if payload is None:
        frontend.run(1)  # Deliver the core's queued diagnostic to the frontend.
    assert payload is not None, {'error': 'State capture failed in an active solo game',
                                 'state': frontend.telemetry(), 'messages': frontend.messages}
    return {'data': payload, 'state': frontend.telemetry(),
            'sha256': hashlib.sha256(payload).hexdigest(), 'size': len(payload)}


def restore(frontend, captured):
    frontend.buttons.clear()
    assert frontend.unserialize(captured['data']), frontend.messages
    actual = frontend.telemetry()
    assert projection(actual) == projection(captured['state']), {
        'error': 'Restored state differs at the public API boundary',
        'saved': captured['state'], 'actual': actual}
    return actual


def public_capture(captured):
    return {key: value for key, value in captured.items() if key != 'data'}


def persist_capture(output, name, captured):
    # These private runtime fixtures contain game state. Final packages include
    # only JSON reports and screenshots, never these caller-data-derived states.
    (output / (name + '.state')).write_bytes(captured['data'])
    (output / (name + '.state.json')).write_text(json.dumps(public_capture(captured), indent=2) + '\n')


def move_once(frontend):
    before = player_state(frontend.telemetry())
    for direction in ('right', 'down', 'left', 'up'):
        frontend.press(BUTTONS[direction], 30)
        frontend.run(15)
        after = player_state(frontend.telemetry())
        if (after['x'], after['y']) != (before['x'], before['y']):
            return {'direction': direction, 'before': before, 'after': after}
    raise AssertionError('No movement in any direction')


def invalid_state_checks(frontend, captured):
    before = projection(frontend.telemetry())
    damaged = bytearray(captured['data'])
    damaged[0] ^= 0x80
    for payload in (b'', captured['data'][:31], bytes(damaged)):
        assert not frontend.unserialize(payload), 'Invalid state was accepted'
        assert projection(frontend.telemetry()) == before, 'Rejected state changed the live engine'
    return {'cases': 3, 'all_rejected': True, 'live_state_unchanged': True}


def rewind_sequence(frontend, count=6):
    """Capture advancing gameplay, then restore each prior state in reverse order."""
    timeline = []
    for index in range(count):
        frontend.chord([BUTTONS['left' if index % 2 == 0 else 'right']], 12, 0)
        timeline.append(capture(frontend))
        frontend.run(6)
    restored = []
    for entry in reversed(timeline):
        restored.append(restore(frontend, entry)['checkpoint']['game_tick'])
    assert len(set(restored)) > 1, restored
    assert restored == sorted(restored, reverse=True), restored
    return {'capture_count': count, 'restored_ticks': restored,
            'all_public_states_match': True, 'scope': 'solo libretro rewind call sequence, not RetroArch UI'}


def find_combat(frontend, limit=20):
    initial = frontend.telemetry()
    start_hp = player_state(initial)['hp']
    start_experience = initial['world']['experience']
    path = []
    for attempt in range(limit):
        # Random maps can block an avenue; rotate ordinary directions and let
        # the controller's normal auto-target select any visible enemy.
        direction = ('left', 'down', 'left', 'up', 'right', 'down', 'right', 'up')[attempt % 8]
        frontend.press(BUTTONS[direction], 120)
        current = frontend.telemetry()
        player = player_state(current)
        path.append({'direction': direction, 'player': player,
                     'experience': current['world']['experience']})
        assert player['hp'] > 0, {'error': 'Hero died while locating combat', 'path': path}
        if player['hp'] < start_hp or current['world']['experience'] > start_experience:
            return path
        frontend.press(BUTTONS['primary'], 120)
        current = frontend.telemetry()
        if player_state(current)['hp'] < start_hp or current['world']['experience'] > start_experience:
            return path
    raise AssertionError({'error': 'No combat evidence within the bounded exploration', 'path': path})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--core', required=True, type=Path)
    parser.add_argument('--content', required=True, type=Path)
    parser.add_argument('--assets', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--native-saves', type=Path,
                        help='Optional existing native save directory for a fast diagnostic; reported explicitly')
    parser.add_argument('--capture-only', action='store_true', help='Stop after first real capture/validation round trip')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    system, saves = args.output / 'system', args.output / 'saves'
    install_assets(args.assets, system)
    if args.native_saves:
        shutil.copytree(args.native_saves, saves)
    frontend = Frontend(args.core, args.content, system, saves, netplay=False)
    report = {'status': 'running', 'core_sha256': hashlib.sha256(args.core.read_bytes()).hexdigest(),
              'content': args.content.name, 'native_save_source': str(args.native_saves) if args.native_saves else None,
              'frontend': 'minimal ctypes frontend; public solo libretro state API; no Netpacket session'}
    try:
        assert frontend.load(), frontend.messages
        if args.native_saves:
            frontend.run(120)
            for _ in range(3):
                frontend.press(BUTTONS['confirm'])
            frontend.run(120)
            assert frontend.telemetry()['flags'] & 1, frontend.telemetry()
        else:
            create_solo_game(frontend)
        first = capture(frontend)
        persist_capture(args.output, 'first', first)
        print('Captured the first active solo world.', flush=True)
        report['first_capture'] = public_capture(first)
        restore(frontend, first)
        report['first_round_trip'] = True
        if not args.capture_only:
            report['invalid_states'] = invalid_state_checks(frontend, first)
            report['move_before_restore'] = move_once(frontend)
            restore(frontend, first)
            report['rewind'] = rewind_sequence(frontend)
            print('Invalid states and repeated reverse restores passed.', flush=True)
            restore(frontend, first)
            if player_state(first['state'])['dungeon'] == 0:
                report['cathedral_route'] = solo_cathedral(frontend)
            frontend.screenshot(args.output / 'dungeon-before-state.png')
            dungeon = capture(frontend)
            persist_capture(args.output, 'dungeon', dungeon)
            print('Captured the dungeon world after a normal level transition.', flush=True)
            report['dungeon_capture'] = public_capture(dungeon)
            restore(frontend, first)
            restore(frontend, dungeon)
            report['cross_level_round_trip'] = player_state(first['state'])['dungeon'] != player_state(dungeon['state'])['dungeon']
            report['combat_path'] = find_combat(frontend)
            combat = capture(frontend)
            persist_capture(args.output, 'combat', combat)
            print('Captured an active combat state.', flush=True)
            report['combat_capture'] = public_capture(combat)
            frontend.screenshot(args.output / 'combat-before-state.png')
            for _ in range(8):
                frontend.press(BUTTONS['primary'], 120)
                current = frontend.telemetry()
                if current['world']['experience'] > combat['state']['world']['experience']:
                    break
                assert player_state(current)['hp'] > 0, current
            else:
                raise AssertionError({'error': 'No enemy was defeated after the combat snapshot', 'state': current})
            report['after_enemy_defeated'] = current
            frontend.screenshot(args.output / 'combat-after-kill.png')
            restore(frontend, combat)
            print('Restored the pre-kill combat state.', flush=True)
            report['combat_restored_exactly'] = True
            frontend.screenshot(args.output / 'combat-restored.png')
            frontend.run(30)
            assert frontend.telemetry()['checkpoint']['game_tick'] > combat['state']['checkpoint']['game_tick']
            report['restored_game_advances'] = True
        assert not frontend.callback_errors, frontend.callback_errors
        report['status'] = 'passed'
    except BaseException:
        report['status'] = 'failed'
        report['error'] = traceback.format_exc()
        report['last_state'] = frontend.telemetry()
        report['messages'] = frontend.messages
        frontend.screenshot(args.output / 'failure.png')
        raise
    finally:
        report['frontend_journal'] = frontend.journal
        frontend.close()
        (args.output / 'solo-state-report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps({key: value for key, value in report.items() if key != 'frontend_journal'}, indent=2), flush=True)


if __name__ == '__main__':
    main()
