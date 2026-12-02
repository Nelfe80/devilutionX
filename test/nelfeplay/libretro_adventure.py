#!/usr/bin/env python3
"""Normal-input navigation shared by the solo and network adventure checks.

The fixed town layout makes the cathedral accessible without debug commands,
engine-memory writes or a prepared savestate. The dungeon layout remains random;
combat checks must establish their own evidence after entry.
"""
from __future__ import annotations

from libretro_four_player import BUTTONS


def player_state(state):
    assert state.get('valid'), state
    return state['players'][state['local_player']]


def create_solo_game(frontend, name='NelfeSolo'):
    frontend.run(120)
    frontend.press(BUTTONS['confirm'])  # Single Player
    frontend.press(BUTTONS['confirm'])  # Warrior
    for _ in range(16):
        frontend.key(8, frames=1)
    frontend.type_text(name)
    frontend.press(BUTTONS['confirm'])  # Name
    frontend.press(BUTTONS['confirm'])  # Normal difficulty
    for _ in range(20):
        frontend.run(30)
        state = frontend.telemetry()
        if state.get('flags', 0) & 1 and state.get('checkpoint', {}).get('game_tick', 0) > 0:
            frontend.run(30)
            state = frontend.telemetry()
            assert not state['flags'] & 2, state
            assert state['active_mask'] == 1, state
            assert player_state(state)['name'] == name, state
            return state
    raise AssertionError({'error': 'Solo game did not start', 'state': frontend.telemetry(),
                          'messages': frontend.messages})


def cathedral_route(state, chord, settle):
    """Follow the established town route with ordinary RetroPad button holds.

    Callables make the same route usable with a local frontend or one player
    in a Room; state always returns that character's local telemetry.
    """
    player = player_state(state())
    assert player['dungeon'] == 0, player
    assert abs(player['x'] - 75) <= 2 and abs(player['y'] - 68) <= 2, player
    route = [
        (('right',), 120),
        (('up',), 240),
        (('left',), 240),
        (('up',), 300),
        (('left',), 120),
        (('up',), 360),
        (('up', 'right'), 180),
        (('up',), 480),
        (('up', 'left'), 150),
        (('up',), 180),
        (('up', 'right'), 280),
        (('right',), 24),
    ]
    evidence = []
    for buttons, frames in route:
        chord(list(buttons), frames)
        current = state()
        player = player_state(current)
        evidence.append({'buttons': buttons, 'frames': frames,
                         'position': [player['x'], player['y']], 'dungeon': player['dungeon']})
        if player['dungeon'] == 1:
            return evidence
    player = player_state(state())
    if not (22 <= player['x'] <= 27 and 28 <= player['y'] <= 32):
        raise AssertionError({'error': 'Town navigation did not reach cathedral entrance',
                              'route': evidence, 'state': state()})
    settle(45)  # Finish the last walk animation before selecting the stairs.
    chord(['secondary'], 4)  # Normal contextual interaction with the stairs.
    loaded_tick = None
    for _ in range(20):
        settle(30)
        current = state()
        # A player's destination level changes before the loading screen has
        # populated the actual scene. Wait for the loaded level and monsters.
        loaded = current.get('combat', {}).get('current_level', 1) == 1
        populated = current.get('combat', {}).get('active_monsters', 1) > 0
        if player_state(current)['dungeon'] == 1 and current['flags'] & 1 and loaded and populated:
            if loaded_tick is None:
                loaded_tick = current['checkpoint']['game_tick']
                continue
            if current['checkpoint']['game_tick'] <= loaded_tick:
                continue
            settle(12)
            current = state()
            evidence.append({'op': 'entered_cathedral', 'state': current})
            return evidence
    raise AssertionError({'error': 'Cathedral transition did not complete', 'state': state(), 'route': evidence})


def solo_cathedral(frontend):
    return cathedral_route(frontend.telemetry,
        lambda buttons, frames: frontend.chord([BUTTONS[b] for b in buttons], frames), frontend.run)


def room_cathedral(room, client=0):
    def state():
        return room.command([client], {'op': 'telemetry'})[client]['state']
    return cathedral_route(state,
        lambda buttons, frames: room.chord(buttons, [client], frames), room.settle)
