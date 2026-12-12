#!/usr/bin/env python3
"""Checks scripts/test-pass/analyze-test-pass.py on a synthetic bundle: a frame timer that
changes in every step is reported as noise, a flag set by player 2's fighter and a helper's
animation are reported for the right step and slot, and verdicts use the latest take."""
import gzip, importlib.util, io, json, struct, sys, tempfile, zipfile
from pathlib import Path

spec = importlib.util.spec_from_file_location('analyze', Path(__file__).parent.parent / 'scripts/test-pass/analyze-test-pass.py')
analyze = importlib.util.module_from_spec(spec)
spec.loader.exec_module(analyze)


def step_file(step_id, take, events):
    meta = {'type': 'meta', 'root': '01000000', 'step': {'id': step_id, 'session': 'A', 'take': take, 'part': 1, 'covers': ['#19'], 'battle': False},
            'fighters': [{'slot': s, 'actor': '0', 'entity': '0', 'character': c} for s, c in [(0, 'Annie'), (3, 'Annie')]],
            'palettes': [], 'pointers': [], 'regions': []}
    lines = [meta] + events
    buffer = io.BytesIO()
    with gzip.GzipFile(fileobj=buffer, mode='wb') as f:
        f.write('\n'.join(json.dumps(x) for x in lines).encode())
    return buffer.getvalue()


def tick(ms, changes):
    return {'type': 'tick', 'ms': ms, 'changes': changes}


def f32(value):
    return format(struct.unpack('<I', struct.pack('<f', value))[0], '08X')


def main():
    files = {}
    for n, step_id in enumerate(['A1-baseline', 'A2-star-power', 'A3-other', 'A4-star-power-p2']):
        events = [tick(0, {'entity0:D0': f32(0), 'entity3:2C4': '00000000', 'entity3:D4': f32(1)})]
        for i in range(1, 5):   # timer 0x34 moves everywhere
            events.append(tick(33 * i, {'entity0:D0': f32(i)}))
        if step_id == 'A4-star-power-p2':
            events.append(tick(500, {'entity3:2C4': '00004000', 'entity3:D4': f32(2)}))
            events.append({'type': 'region', 'ms': 520, 'name': 'obj05000000', 'size': 1024, 'owner': 'entity3', 'field': '0x2D8'})
            events.append(tick(600, {'obj05000000:9C': f32(10)}))
            events.append(tick(700, {'obj05000000:9C': f32(11)}))
            events.append({'type': 'verdict', 'ms': 800, 'verdict': 'pass'})
        if step_id == 'A2-star-power':
            events.append({'type': 'verdict', 'ms': 800, 'verdict': 'fail'})
        files[f'{n + 1:02d}-{step_id}.jsonl.gz'] = step_file(step_id, 1, events)
    files['02-A2-star-power-take2.jsonl.gz'] = step_file('A2-star-power', 2, [tick(0, {}), {'type': 'verdict', 'ms': 100, 'verdict': 'pass'}])
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp) / 'bundle.zip'
        with zipfile.ZipFile(path, 'w') as z:
            for name, data in files.items():
                z.writestr(name, data)
            z.writestr('session.json', json.dumps({'utc': 'x', 'gameBuild': 26588330, 'palettes': []}))
        text = analyze.report(*analyze.analyze(path))
    failures = []
    def check(condition, message):
        if not condition:
            failures.append(message)
    check('Noise (changes in most steps): var 0x34' in text, 'timer not reported as noise')
    check('| A2-star-power (take 2) | #19 | pass |' in text, 'latest take verdict not used')
    check('| A4-star-power-p2 | #19 | pass | 0 |' in text, 'player 2 verdict missing')
    a4 = text.split('**A4-star-power-p2**')[1].split('**')[0]
    check('slot 3 Annie (team 2): flag 14 set at 0.5s' in a4, 'player 2 flag lead missing')
    check('var 0x35: 1 -> 2 (1 changes)' in a4, 'variable change missing')
    check('animation: 10 -> 11 (1 changes) (helper obj05000000)' in a4, 'helper animation missing')
    check('slot 0' not in a4, 'noise leaked into player 1')
    if failures:
        print(text)
        print('\n'.join('FAIL: ' + f for f in failures))
        sys.exit(1)
    print('Test pass analysis checks passed.')


if __name__ == '__main__':
    main()
