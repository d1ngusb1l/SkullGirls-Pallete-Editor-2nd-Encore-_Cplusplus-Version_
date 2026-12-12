#!/usr/bin/env python3
"""Synthetic capture check for scripts/analyze-battle-stats.py: the planted fields must rank first
among realistic distractors (frame counters, timers, positions, animation ids)."""
import gzip, json, os, random, struct, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def f32(value):
    return format(struct.unpack('<I', struct.pack('<f', value))[0], '08X')


def i32(value):
    return format(value & 0xffffffff, '08X')


def build(path):
    rng = random.Random(7)
    lines = [{'type': 'meta', 'gameBuild': 26588330, 'root': '05000000',
              'fighters': [{'slot': s, 'actor': '0A%06X' % s if s in (0, 3) else '00000000', 'entity': '00000000',
                            'character': 'Filia' if s == 0 else 'Cerebella' if s == 3 else ''} for s in range(6)],
              'pointers': [], 'regions': []}]
    hp, maxhp, combo, meter, undizzy, frame, anim = 1000.0, 1000.0, 0, 0, 0.0, 0, 0
    first = {'root:400': i32(0), 'root:300': i32(0), 'root:410': f32(0), 'actor3:100': f32(hp), 'actor3:104': f32(maxhp),
             'root:10': i32(0), 'actor0:9C': f32(0), 'actor0:20': f32(0), 'actor3:20': f32(0), 'root:20': f32(99)}
    lines.append({'type': 'tick', 'ms': 0, 'changes': first})
    ms = 0
    # Three combos of 8, 12 and 5 hits, a refill after each, a super after the second.
    plan = [8, 12, 5]
    for index, hits in enumerate(plan):
        for _ in range(20):  # idle
            ms += 33; frame += 1
            changes = {'root:10': i32(frame), 'actor0:20': f32(rng.uniform(-200, 200))}
            if undizzy > 0:
                undizzy = max(0.0, undizzy - 4); changes['root:410'] = f32(undizzy)
            lines.append({'type': 'tick', 'ms': ms, 'changes': changes})
        for hit in range(hits):
            for sub in range(4):
                ms += 33; frame += 1; anim = (anim + 1) % 7
                changes = {'root:10': i32(frame), 'actor0:9C': f32(anim), 'actor3:20': f32(rng.uniform(-200, 200))}
                if sub == 0:
                    combo += 1; hp -= 25 + hit; meter += 37; undizzy += 6
                    changes.update({'root:400': i32(combo), 'actor3:100': f32(hp), 'root:300': i32(meter), 'root:410': f32(undizzy)})
                lines.append({'type': 'tick', 'ms': ms, 'changes': changes})
        ms += 33; combo = 0
        lines.append({'type': 'tick', 'ms': ms, 'changes': {'root:400': i32(combo)}})
        if index == 1:
            ms += 33; meter -= 700
            lines.append({'type': 'tick', 'ms': ms, 'changes': {'root:300': i32(meter)}})
        for _ in range(40):  # undizzy decay, then refill
            ms += 33; frame += 1
            changes = {'root:10': i32(frame), 'root:20': f32(99 - ms / 1000)}
            if undizzy > 0:
                undizzy = max(0.0, undizzy - 4); changes['root:410'] = f32(undizzy)
            lines.append({'type': 'tick', 'ms': ms, 'changes': changes})
        ms += 33; hp = maxhp
        lines.append({'type': 'tick', 'ms': ms, 'changes': {'actor3:100': f32(hp)}})
    lines.append({'type': 'end', 'ms': ms, 'ticks': len(lines) - 1, 'markers': 0, 'reason': 'Completed'})
    with gzip.open(path, 'wt', encoding='utf-8') as f:
        for line in lines:
            f.write(json.dumps(line) + '\n')


def main():
    with tempfile.TemporaryDirectory() as folder:
        path = os.path.join(folder, 'synthetic.jsonl.gz')
        build(path)
        out = subprocess.run([sys.executable, '-I', os.path.join(ROOT, 'scripts', 'analyze-battle-stats.py'), path, '--json'],
                             check=True, capture_output=True, text=True).stdout
        stats = json.loads(out)[0]['stats']
        expected = {'combo': 'root:400', 'hp': 'actor3:100', 'meter': 'root:300', 'undizzy': 'root:410'}
        failures = [f'{stat}: expected {field}, got {stats[stat][0]["field"] if stats[stat] else None}'
                    for stat, field in expected.items() if not stats[stat] or stats[stat][0]['field'] != field]
        if failures:
            print('FAILED: ' + '; '.join(failures))
            print(json.dumps(stats, indent=1))
            return 1
        print('Battle stat analysis ranks every planted field first.')
        return 0


if __name__ == '__main__':
    sys.exit(main())
