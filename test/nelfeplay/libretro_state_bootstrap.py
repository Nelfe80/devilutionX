#!/usr/bin/env python3
"""Load a real solo libretro state into a fresh process at the title/menu."""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import traceback

from libretro_smoke import Frontend, install_assets
from libretro_solo_state import projection


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('core', 'content', 'assets', 'state', 'output'):
        parser.add_argument('--' + key, required=True, type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    install_assets(args.assets, args.output / 'system')
    expected = json.loads(args.state.with_suffix('.state.json').read_text())
    payload = args.state.read_bytes()
    report = {'status': 'running', 'core_sha256': hashlib.sha256(args.core.read_bytes()).hexdigest(),
              'state_sha256': hashlib.sha256(payload).hexdigest(), 'fresh_save_directory': True}
    frontend = Frontend(args.core, args.content, args.output / 'system', args.output / 'saves', netplay=False)
    try:
        assert frontend.load(), frontend.messages
        assert not frontend.unserialize(payload), 'A state was accepted before engine initialization'
        frontend.run(120)
        menu = frontend.telemetry()
        assert not menu['flags'] & 1, menu
        assert not any((args.output / 'saves').rglob('*.sv')), 'Test starts with an existing hero'
        assert frontend.unserialize(payload), {'messages': frontend.messages, 'state': frontend.telemetry()}
        actual = frontend.telemetry()
        assert projection(actual) == projection(expected['state']), {'expected': expected['state'], 'actual': actual}
        frontend.screenshot(args.output / 'restored-from-menu.png')
        report['restored'] = actual
        frontend.run(30)
        report['after_running'] = frontend.telemetry()
        assert report['after_running']['checkpoint']['game_tick'] > actual['checkpoint']['game_tick']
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
        (args.output / 'bootstrap-report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2), flush=True)


if __name__ == '__main__':
    main()
