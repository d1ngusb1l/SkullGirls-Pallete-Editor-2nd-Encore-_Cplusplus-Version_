#!/usr/bin/env python3
"""Find resource leads in log-matches.ps1 files by lining them up with a move's animations.

    python3 scripts/test-pass/analyze-replay-logs.py build/test-pass/log-<time> [--out leads.md]

Each match file's label (label.txt when the match started) is matched against PROBES below
by round name. For the probe's character, the times its animation (entity+0x9C, float)
enters the probe's animation range are the events. For that fighter's entity flag bits
(+0x2C4..+0x2D0), own variables (ids 0x34-0xB0) and the helper objects it owns, the report
lists the fields that change near an event (from 0.25 s before to WINDOW s after) more
than elsewhere, with their values before and after. Leads are evidence for a human
decision, not conclusions.
"""
import argparse, gzip, json, re, struct, sys
from collections import defaultdict
from pathlib import Path

# round name -> (character, first animation, last animation, what happens)
PROBES = {
    'round_0012': ('MsFortune', 157, 166, 'head bowl / recall'),
    'round_0001': ('MsFortune', 167, 167, 'head spike'),
    'round_0980': ('Beowulf', 184, 190, 'chair pickup / recall'),
    'round_0446': ('Beowulf', 191, 198, 'chair toss'),
    'round_0066': ('Umbrella', 209, 217, 'Hungern Rush'),
    'round_0236': ('Umbrella', 249, 251, 'Feeding Time'),
    'round_0194': ('BlackDahlia', 205, 208, 'empower'),
    'round_0196': ('BlackDahlia', 182, 189, 'reload'),
    'round_0335': ('Parasoul', 186, 209, 'tear toss'),
    'round_0342': ('Parasoul', 185, 185, 'Napalm Pillar'),
    'round_0044': ('RoboFortune', 195, 197, 'Det Mode'),
}
WINDOW = 3.0
FLAG_OFFSETS = range(0x2C4, 0x2D4, 4)
VARS = range(0x34, 0xB1)


def norm(name):
    return re.sub(r'[^a-z]', '', (name or '').lower())


def as_float(word):
    return struct.unpack('<f', struct.pack('<I', word))[0]


def load(path):
    meta, ticks, regions = None, [], []
    with gzip.open(path, 'rt', encoding='utf-8') as f:
        for line in f:
            if not line.strip():
                continue
            item = json.loads(line)
            kind = item.get('type')
            if kind == 'meta':
                meta = item
            elif kind == 'tick':
                ticks.append((item['ms'] / 1000.0, item['changes']))
            elif kind == 'region':
                regions.append(item)
    return meta, ticks, regions


def series(ticks, region, offset):
    """[(time, word)] of one field, starting with its first sample."""
    key = '%s:%X' % (region, offset)
    out = []
    for t, changes in ticks:
        if key in changes:
            out.append((t, int(changes[key], 16)))
    return out


def fields_of(region, owner_is_entity):
    for word in FLAG_OFFSETS if owner_is_entity else ():
        yield ('flag', word)
    for var in VARS if owner_is_entity else range(0, 0x100):
        yield ('var', var)


def analyze(path, out):
    meta, ticks, regions = load(path)
    if not meta or not ticks:
        out.append('- %s: empty' % path.name)
        return
    step = meta.get('step') or {}
    label = step.get('label', '')
    match = re.search(r'round_\d{4}', label)
    probe = PROBES.get(match.group(0)) if match else None
    out.append('\n## %s: %s' % (path.name, label or '(no label)'))
    fighters = ', '.join('%d %s' % (f['slot'], f['character']) for f in meta['fighters'] if f['character'])
    out.append('Fighters: %s. %d samples over %.0f s.' % (fighters, len(ticks), ticks[-1][0]))
    if not probe:
        out.append('No probe for this label.')
        return
    character, first, last, what = probe
    slots = [f['slot'] for f in meta['fighters'] if f['character'] and (norm(character) in norm(f['character']) or norm(f['character']) in norm(character))]
    if not slots:
        out.append('%s is not in this match.' % character)
        return
    duration = max(ticks[-1][0], 1.0)
    for slot in slots:
        entity = 'entity%d' % slot
        anim = [(t, as_float(w)) for t, w in series(ticks, entity, 0x9C)]
        events, inside = [], False
        for t, value in anim:
            now = first <= value <= last
            if now and not inside:
                events.append(t)
            inside = now
        out.append('\n### Slot %d %s, %s (animations %d-%d): %d event(s) at %s' % (
            slot, character, what, first, last, len(events), ', '.join('%.1f s' % t for t in events[:12]) or '-'))
        if not events:
            continue
        def near(t):
            return any(e - 0.25 <= t <= e + WINDOW for e in events)
        window_share = min(1.0, len(events) * (WINDOW + 0.25) / duration)
        owned = [entity] + [r['name'] for r in regions if r.get('owner') == entity]
        rows = []
        for region in owned:
            is_entity = region == entity
            for kind, field in fields_of(region, is_entity):
                offset = field if kind == 'flag' else 4 * field
                points = series(ticks, region, offset)
                if len(points) < 2:
                    continue
                if kind == 'flag':
                    for bit in range(32):
                        changes = [(t, (w >> bit) & 1) for (t, w), (_, p) in zip(points[1:], points) if ((w ^ p) >> bit) & 1]
                        if not changes:
                            continue
                        hits = sum(1 for t, _ in changes if near(t))
                        share = hits / len(changes)
                        if hits and share > max(0.5, 2 * window_share):
                            number = (offset - 0x2C4) * 8 + bit
                            seq = ' '.join('%.1f:%d' % c for c in changes[:8])
                            rows.append((share, hits, '%s flag %d' % (region, number), '%d of %d changes near events; %s' % (hits, len(changes), seq)))
                else:
                    changes = points[1:]
                    hits = sum(1 for t, _ in changes if near(t))
                    if not hits:
                        continue
                    share = hits / len(changes)
                    if share > max(0.5, 2 * window_share) and len(changes) <= 400:
                        values = []
                        for t, w in [points[0]] + changes:
                            v = as_float(w)
                            text = ('%g' % v) if abs(v) < 1e7 and v == v else '0x%08X' % w
                            if not values or values[-1][1] != text:
                                values.append((t, text))
                        seq = ' '.join('%.1f:%s' % v for v in values[:10])
                        rows.append((share, hits, '%s var 0x%X' % (region, field), '%d of %d changes near events; %s' % (hits, len(changes), seq)))
        rows.sort(key=lambda r: (-r[0], -r[1]))
        if not rows:
            out.append('No field changes mostly near the events.')
        for share, hits, name, text in rows[:20]:
            out.append('- **%s** (%.0f%%): %s' % (name, 100 * share, text))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('folder')
    parser.add_argument('--out')
    args = parser.parse_args()
    out = ['# Replay resource leads']
    for path in sorted(Path(args.folder).glob('match-*.jsonl.gz')):
        try:
            analyze(path, out)
        except Exception as error:   # one bad file must not hide the rest
            out.append('- %s: could not read (%s)' % (path.name, error))
    text = '\n'.join(out) + '\n'
    if args.out:
        Path(args.out).write_text(text, encoding='utf-8')
    sys.stdout.write(text)


if __name__ == '__main__':
    main()
