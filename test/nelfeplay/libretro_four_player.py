#!/usr/bin/env python3
"""Exercise four *real* core processes over an in-memory Netpacket relay.

Uses the original engine, normal menu inputs, game archives supplied by the
caller, and separate local character directories. This is not a RetroArch
lobby/MITM test. It is an executable integration check for the libretro frontend
and native Diablo provider. Screenshots and telemetry are written for review.
"""
from __future__ import annotations

import argparse
import ctypes as C
from collections import Counter, deque
import hashlib
import json
import multiprocessing as MP
from pathlib import Path
import time
import traceback

from libretro_smoke import Frontend, PollFn, SendFn, install_assets

CLIENT_IDS = [0, 7, 222, 50000]
BUTTONS = {'confirm': 0, 'back': 8, 'primary': 8, 'secondary': 9, 'spell': 1,
           'inventory': 13, 'character': 12, 'health': 10, 'mana': 11,
           'down': 5, 'up': 4, 'left': 6, 'right': 7, 'start': 3, 'select': 2, 'automap': 14}


def worker(connection, core: str, content: str, system: str, save: str, output: str,
           client_id: int, core_options: dict[str, str] | None = None):
    frontend = None
    commands = deque()
    root = Path(output)
    root.mkdir(parents=True, exist_ok=True)
    stopping = False
    try:
        frontend = Frontend(Path(core), Path(content), Path(system), Path(save), core_options=core_options)
        if not frontend.load():
            raise RuntimeError('; '.join(frontend.messages))
        if frontend.net is None:
            raise RuntimeError('No Netpacket interface')

        def send(flags, data, length, target):
            frontend.on_main('net_send')
            if data and length:
                connection.send(('packet', target, C.string_at(data, length), flags))

        def receive():
            frontend.on_main('net_poll')
            while connection.poll():
                message = connection.recv()
                if message[0] == 'deliver':
                    _, source, payload = message
                    storage = C.create_string_buffer(payload)
                    frontend.net.receive(storage, len(payload), source)
                else:
                    commands.append(message)

        frontend.packet_send = SendFn(send)
        frontend.packet_poll = PollFn(receive)
        def observe_frame(state):
            checkpoint = state.get('checkpoint', {})
            status = checkpoint.get('status')
            at_release = (status in (4, 6)
                          and checkpoint.get('target_tick', 0) <= checkpoint.get('game_tick', 0)
                          < checkpoint.get('target_tick', 0) + 16)
            if status in (2, 3, 5) or at_release:
                connection.send(('frozen', state))
        frontend.frame_observer = observe_frame
        frontend.net.start(client_id, frontend.packet_send, frontend.packet_poll)
        connection.send(('ready', frontend.net.protocol_version.decode()))
        last_report = time.monotonic()
        while not stopping:
            before = time.monotonic()
            receive()
            if commands:
                request, sequence, action = commands.popleft()
                assert request == 'command', request
                result = None
                op = action['op']
                if op == 'press':
                    frontend.press(BUTTONS[action['button']], action.get('frames', 4))
                elif op == 'chord':
                    frontend.chord([BUTTONS[button] for button in action['buttons']],
                                   action.get('frames', 4), action.get('release_frames', 4))
                elif op == 'type':
                    if action.get('replace'):
                        for _ in range(16):
                            frontend.key(8, frames=1)  # RETROK_BACKSPACE
                    frontend.type_text(action['text'])
                elif op == 'frames':
                    frontend.run(action['frames'])
                elif op == 'option':
                    frontend.set_option(action['key'], action['value'])
                elif op == 'key':
                    frontend.key(action['key'], frames=action.get('frames', 2))
                elif op == 'connected':
                    result = bool(frontend.net.connected(action['client']))
                elif op == 'disconnected':
                    frontend.net.disconnected(action['client'])
                elif op == 'stopnet':
                    frontend.net.stop()
                elif op == 'snapshot':
                    frontend.screenshot(root / (action['name'] + '.png'))
                elif op == 'telemetry':
                    pass
                elif op == 'serialize':
                    payload = frontend.serialize()
                    result = None if payload is None else {
                        'size': len(payload), 'sha256': hashlib.sha256(payload).hexdigest()}
                    if payload is not None:
                        (root / action['name']).write_bytes(payload)
                elif op == 'unserialize':
                    result = frontend.unserialize((root / action['name']).read_bytes())
                elif op == 'journal':
                    (root / action['name']).write_text(json.dumps(frontend.journal, indent=2) + '\n')
                elif op == 'quit':
                    frontend.close()
                    stopping = True
                else:
                    raise RuntimeError('Unknown action ' + op)
                state = frontend.telemetry()
                connection.send(('ack', sequence, {'result': result, 'state': state,
                                                    'messages': frontend.messages,
                                                    'callback_errors': frontend.callback_errors,
                                                    'video_frames': frontend.video_frames,
                                                    'audio_frames': frontend.audio_frames,
                                                    'nonzero_audio_batches': frontend.nonzero_audio_batches}))
            else:
                frontend.run(1, realtime=False)
            if time.monotonic() - last_report > 0.25:
                connection.send(('state', frontend.telemetry()))
                last_report = time.monotonic()
            time.sleep(max(0, 1 / 60 - (time.monotonic() - before)))
    except BaseException:
        error = traceback.format_exc()
        (root / 'error.txt').write_text(error)
        try:
            connection.send(('error', error))
        except (BrokenPipeError, OSError):
            pass
    finally:
        if frontend is not None:
            frontend.close()
        connection.close()


class Room:
    def __init__(self, args, client_ids=None, saves=None, core_options=None):
        self.args = args
        self.output = args.output.resolve()
        self.output.mkdir(parents=True, exist_ok=True)
        self.run_dir = self.output / ('run-' + str(time.time_ns()))
        self.run_dir.mkdir()
        self.clients = list(client_ids or CLIENT_IDS)
        self.observers = []
        self.saves = Path(saves) if saves else self.run_dir
        self.system = self.run_dir / 'system'
        install_assets(args.assets, self.system)
        self.connections = {}
        self.processes = {}
        self.ready = {}
        self.state = {}
        self.frozen = {}
        self.acks = {}
        self.sequence = 0
        self.packets = Counter()
        self.errors = []
        self.closed = False
        self.shutdown_report = {}
        self.actions = []
        self.context = MP.get_context('spawn')
        for seat, client_id in enumerate(self.clients):
            self.spawn_client(client_id, self.saves / f'saves-{seat}',
                              self.run_dir / f'player-{seat}', core_options)
        self.wait(lambda: len(self.ready) == len(self.clients), 20)
        assert len(set(self.ready.values())) == 1, self.ready
        for client_id in self.clients[1:]:
            reply = self.command([0], {'op': 'connected', 'client': client_id})[0]
            assert reply['result'], 'Host rejected initial peer'

    def spawn_client(self, client_id, save, output, core_options=None):
        if client_id in self.processes:
            raise ValueError(f'Client ID already exists: {client_id}')
        parent, child = self.context.Pipe()
        process = self.context.Process(target=worker, args=(child, str(self.args.core.resolve()),
            str(self.args.content.resolve()), str(self.system), str(save), str(output), client_id, core_options))
        process.start()
        child.close()
        self.connections[client_id] = parent
        self.processes[client_id] = process

    def add_observer(self, client_id, view='player1'):
        """An extra physical endpoint, never one of the four native player seats."""
        self.spawn_client(client_id, self.saves / f'observer-save-{client_id}',
                          self.run_dir / f'observer-{client_id}', {
                              'devilutionx_nelfeplay_session': 'observer',
                              'devilutionx_nelfeplay_view': view,
                          })
        self.wait(lambda: client_id in self.ready, 30)
        assert self.ready[client_id] == self.ready[self.clients[0]], self.ready
        reply = self.command([self.clients[0]], {'op': 'connected', 'client': client_id})[self.clients[0]]
        assert reply['result'], 'Host rejected observer endpoint'
        self.observers.append(client_id)
        return reply

    def pump(self):
        for source, connection in list(self.connections.items()):
            while connection.poll():
                try:
                    message = connection.recv()
                except EOFError:
                    self.connections.pop(source, None)
                    break
                kind = message[0]
                if kind == 'packet':
                    _, target, payload, flags = message
                    assert flags & 1, 'Provider failed to request reliable delivery'
                    targets = list(self.connections) if target == 0xFFFF else [target]
                    for destination in targets:
                        if destination != source and destination in self.connections:
                            self.connections[destination].send(('deliver', source, payload))
                            self.packets[f'{source}->{destination}'] += 1
                elif kind == 'ready':
                    self.ready[source] = message[1]
                elif kind == 'ack':
                    self.acks[(source, message[1])] = message[2]
                    self.state[source] = message[2]['state']
                elif kind == 'state':
                    self.state[source] = message[1]
                elif kind == 'frozen':
                    samples = self.frozen.setdefault(source, [])
                    current = message[1]
                    fields = ('id', 'status', 'game_tick')
                    if samples and all(samples[-1]['checkpoint'][key] == current['checkpoint'][key] for key in fields):
                        samples[-1] = current
                    else:
                        samples.append(current)
                elif kind == 'error':
                    self.errors.append({'client': source, 'error': message[1]})
        if self.errors:
            raise RuntimeError(json.dumps(self.errors, indent=2))

    def wait(self, condition, timeout=20):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            self.pump()
            if condition():
                return
            time.sleep(0.002)
        raise TimeoutError(json.dumps({'state': self.state, 'packets': dict(self.packets), 'ready': self.ready}, indent=2))

    def command(self, players, action, timeout=20):
        self.actions.append({'clients': list(players), 'action': action,
                             'states_before': {p: self.state.get(p) for p in players}})
        self.sequence += 1
        sequence = self.sequence
        for player in players:
            self.connections[player].send(('command', sequence, action))
        self.wait(lambda: all((p, sequence) in self.acks for p in players), timeout)
        result = {p: self.acks.pop((p, sequence)) for p in players}
        for reply in result.values():
            assert not reply['callback_errors'], reply['callback_errors']
        return result

    def snapshot(self, name):
        self.command(list(self.connections), {'op': 'snapshot', 'name': name})
        (self.run_dir / (name + '.json')).write_text(json.dumps(self.state, indent=2))

    def press(self, button, players=None, frames=4):
        self.command(self.clients if players is None else players,
                     {'op': 'press', 'button': button, 'frames': frames})

    def chord(self, buttons, players=None, frames=4, release_frames=4):
        return self.command(self.clients if players is None else players,
                            {'op': 'chord', 'buttons': buttons, 'frames': frames,
                             'release_frames': release_frames})

    def settle(self, frames=30):
        self.command(list(self.connections), {'op': 'frames', 'frames': frames})

    def close(self):
        if self.closed:
            return self.shutdown_report
        self.closed = True
        before = time.monotonic()
        for connection in self.connections.values():
            try:
                self.sequence += 1
                connection.send(('command', self.sequence, {'op': 'quit'}))
            except (BrokenPipeError, OSError):
                pass
        deadline = time.monotonic() + 8
        while time.monotonic() < deadline and any(p.is_alive() for p in self.processes.values()):
            try:
                self.pump()
            except (BrokenPipeError, RuntimeError, OSError):
                pass
            time.sleep(0.01)
        forced = []
        for client_id, process in self.processes.items():
            if process.is_alive():
                forced.append(client_id)
                process.terminate()
            process.join(timeout=3)
        self.shutdown_report = {'seconds': round(time.monotonic() - before, 3),
                                'forced_terminations': forced,
                                'exit_codes': {p: process.exitcode for p, process in self.processes.items()}}
        (self.run_dir / 'frontend-actions.json').write_text(json.dumps(self.actions, indent=2) + '\n')
        return self.shutdown_report


def game_state(room, mask=15):
    room.command(list(room.connections), {'op': 'telemetry'})
    states = {p: room.state[p] for p in room.clients}
    assert len(states) == 4, states
    assert all(state.get('valid') and state.get('active_mask') == mask
               and state.get('flags', 0) & 3 == 3 for state in states.values()), states
    assert {state['local_player'] for state in states.values()} == {0, 1, 2, 3}, states
    # Native Diablo predicts remote movement. Sampling four independently
    # advancing engines can catch one observer between its last two walk ticks.
    # Inputs are released here: require exact convergence within a bounded time.
    deadline = time.monotonic() + 3
    players = states[0]['players']
    while any(state['players'] != players for state in states.values()) and time.monotonic() < deadline:
        room.settle(6)
        states = {p: room.state[p] for p in room.clients}
        players = states[0]['players']
    assert all(state['players'] == players for state in states.values()), states
    assert all(state.get('active_mask') == mask and state.get('flags', 0) & 3 == 3
               for state in states.values()), states
    return players


def create_game(room, existing_heroes=False):
    """Use ordinary controller/keyboard input; never inject game-engine state."""
    room.settle(120)
    room.snapshot('01-main-menu')
    room.press('down')
    room.press('confirm')  # Multiplayer
    room.press('confirm')  # NelfePlay provider
    if existing_heroes:
        room.press('confirm')  # Select the existing locally saved hero
    else:
        room.press('confirm')  # Warrior class (works with official shareware)
        for seat, client_id in enumerate(room.clients):
            room.command([client_id], {'op': 'type', 'replace': True, 'text': f'NelfeTest{seat+1}'})
        room.snapshot('02-hero-names')
        room.press('confirm')
    room.snapshot('03-room-actions')
    for _ in range(3):
        room.press('confirm', [0])  # Create, Normal difficulty, Normal speed
    room.settle(120)
    for client_id in room.clients[1:]:
        room.press('confirm', [client_id])
        room.settle(120)
    room.settle(60)
    room.snapshot('04-four-players')
    players = game_state(room)
    assert [p['name'] for p in players] == [f'NelfeTest{i+1}' for i in range(4)], players
    return players


def exercise_movement(room):
    movements = []
    for seat, client_id in enumerate(room.clients):
        before = game_state(room)
        for direction in ('right', 'down', 'left', 'up'):
            room.press(direction, [client_id], frames=18)
            room.settle(45)
            after = game_state(room)
            # Obstacles can block one direction at a randomly selected town tile.
            if (after[seat]['x'], after[seat]['y']) != (before[seat]['x'], before[seat]['y']):
                break
        else:
            raise AssertionError(f'Player {seat} did not move in any direction')
        assert all(after[i] == before[i] for i in range(4) if i != seat), (seat, before, after)
        movements.append({'client': client_id, 'slot': seat, 'direction': direction,
                          'before': [before[seat]['x'], before[seat]['y']],
                          'after': [after[seat]['x'], after[seat]['y']],
                          'all_observers_agree': True})
        room.snapshot(f'05-moved-player-{seat+1}')
    return movements


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--core', required=True, type=Path)
    parser.add_argument('--content', required=True, type=Path)
    parser.add_argument('--assets', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--steps', type=Path, help='JSON menu actions for diagnostic runs')
    args = parser.parse_args()
    room = Room(args)
    try:
        movements = []
        if args.steps:
            room.settle(120)
            room.snapshot('01-main-menu')
            for index, step in enumerate(json.loads(args.steps.read_text()), 2):
                players = [CLIENT_IDS[i] for i in step.get('players', range(4))]
                if step['op'] == 'type_names':
                    for seat, player in enumerate(CLIENT_IDS):
                        room.command([player], {'op': 'type', 'replace': True, 'text': f'NelfeTest{seat+1}'})
                else:
                    room.command(players, {k: v for k, v in step.items() if k != 'players'})
                room.settle(15)
                room.snapshot(f'{index:02d}-{step["op"]}')
        else:
            create_game(room)
            movements = exercise_movement(room)
        statistics = room.command(list(room.connections), {'op': 'telemetry'})
        states = dict(room.state)
        report = {'frontend': 'minimal ctypes frontend with reliable in-memory packet relay, not RetroArch',
                  'core_sha256': hashlib.sha256(args.core.read_bytes()).hexdigest(),
                  'content': args.content.name, 'protocol': room.ready, 'states': states,
                  'packets': dict(room.packets), 'screenshots': str(room.run_dir),
                  'movements': movements, 'statistics': statistics,
                  'all_four_in_game': all(s.get('active_mask') == 15 and s.get('flags', 0) & 3 == 3
                                          for s in states.values()) and len(states) == 4}
        report['shutdown'] = room.close()
        assert not report['shutdown']['forced_terminations'], report['shutdown']
        assert all(code == 0 for code in report['shutdown']['exit_codes'].values()), report['shutdown']
        report['status'] = 'passed' if report['all_four_in_game'] else 'diagnostic'
        (room.output / 'four-player-report.json').write_text(json.dumps(report, indent=2) + '\n')
        print(json.dumps(report, indent=2), flush=True)
    finally:
        room.close()


if __name__ == '__main__':
    main()
