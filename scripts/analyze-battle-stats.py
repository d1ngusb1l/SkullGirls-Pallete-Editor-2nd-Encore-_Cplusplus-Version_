#!/usr/bin/env python3
"""Rank memory fields that behave like health, meter, undizzy and combo count.

Input: one or more captures from scripts/capture-battle-stats.ps1 (.jsonl.gz). Output: for each
stat, the best candidate fields with the evidence behind each score. Candidates are evidence for
a human decision; nothing here edits BattleStatLayout in PalleteEditor/Data/BattleStats.h.

    python3 scripts/analyze-battle-stats.py build/battle-stat-captures/attack-*.jsonl.gz [--top 8]

Every dword is read both as int32 and float32. Shapes looked for (see
docs/BATTLE-STAT-INVESTIGATION.md):
  combo    whole numbers 0..~200 that climb 0,1,2,3... one step at a time and drop back to 0
  hp       an actor field that starts at a constant sibling field (the maximum), only falls
           while a combo is running and jumps back up to that maximum (training refill)
  meter    non-negative, rises in many small steps while hits land, falls in big steps (supers)
  undizzy  rises while a combo is running, then decays toward 0 in many small steps afterwards
  point    (tag captures) a root field holding 0, 1 or 2 that changes only on tag-ins
"""
import argparse, bisect, gzip, json, math, struct, sys
from collections import defaultdict


def load(path):
    meta, ticks, markers = None, [], []
    opener = gzip.open if path.endswith('.gz') else open
    with opener(path, 'rt', encoding='utf-8') as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            item = json.loads(line)
            kind = item.get('type')
            if kind == 'meta':
                meta = item
            elif kind == 'tick':
                ticks.append((item['ms'], item['changes']))
            elif kind == 'marker':
                markers.append(item['ms'])
    if meta is None:
        raise SystemExit(f'{path}: no capture header')
    return meta, ticks, markers


def series(ticks):
    """Field -> list of (ms, raw uint32), each field starting from its first-tick value."""
    values = defaultdict(list)
    for ms, changes in ticks:
        for key, raw in changes.items():
            values[key].append((ms, int(raw, 16)))
    return values


def as_int(raw):
    return struct.unpack('<i', struct.pack('<I', raw))[0]


def as_float(raw):
    return struct.unpack('<f', struct.pack('<I', raw))[0]


def interpretations(points):
    """Plausible readings only: int32 of modest size, or finite floats that are not denormal junk."""
    ints = [(ms, float(as_int(raw))) for ms, raw in points]
    if all(abs(v) < 1e7 for _, v in ints):
        yield 'int', ints
    floats = [(ms, as_float(raw)) for ms, raw in points]
    if all(math.isfinite(v) and (v == 0 or 1e-4 <= abs(v) < 1e9) for _, v in floats):
        yield 'float', floats


def steps(points):
    return [(points[i][0], points[i][1] - points[i - 1][1]) for i in range(1, len(points))]


def matched(times, events, slack=70):
    """Pairs each time with a distinct event within `slack` ms (about two capture ticks).
    One-to-one, so a field that moves several times per hit cannot claim every hit."""
    used, count = set(), 0
    for ms in times:
        i = bisect.bisect_left(events, ms - slack)
        while i < len(events) and events[i] <= ms + slack:
            if i not in used:
                used.add(i)
                count += 1
                break
            i += 1
    return count


def hp_score(points, siblings):
    vals = [v for _, v in points]
    if len(vals) < 3 or min(vals) < 0:
        return 0, ''
    top = vals[0]
    if top <= 0 or top < max(vals):
        return 0, ''
    falls = [ms for ms, d in steps(points) if d < 0]
    rises = [ms for ms, d in steps(points) if d > 0]
    if len(falls) < 2:
        return 0, ''
    refills = sum(1 for i in range(1, len(vals)) if vals[i] == top and vals[i - 1] < top)
    maximum = [name for name, value in siblings if value == top]
    score = len(falls) + 6 * refills + (15 if maximum else 0) - 3 * max(0, len(rises) - refills)
    return score, (f'start {top:g}, {len(falls)} falls, {refills} refills to start'
                   + (f', constant sibling equal to start: {", ".join(maximum[:3])}' if maximum else ''))


def combo_score(points, hits):
    vals = [v for _, v in points]
    if len(vals) < 4 or min(vals) < 0 or max(vals) > 400 or any(v != int(v) for v in vals):
        return 0, ''
    ups = [ms for ms, d in steps(points) if d == 1]
    others = [ms for ms, d in steps(points) if d > 1]
    resets = sum(1 for i in range(1, len(vals)) if vals[i] == 0 and vals[i - 1] > 0)
    if len(ups) < 3 or resets < 1:
        return 0, ''
    paired = matched(ups, hits)
    score = 4 * paired - 3 * (len(ups) - paired) - 3 * len(others) + 2 * resets
    return score, f'{len(ups)} +1 steps ({paired} at hits), {len(others)} jumps, {resets} returns to 0, max {max(vals):g}'


def meter_score(points, hits):
    vals = [v for _, v in points]
    if len(vals) < 4 or min(vals) < 0:
        return 0, ''
    up = [(ms, d) for ms, d in steps(points) if d > 0]
    down = [(ms, d) for ms, d in steps(points) if d < 0]
    if len(up) < 3:
        return 0, ''
    typical = sorted(d for _, d in up)[len(up) // 2]
    big_down = sum(1 for _, d in down if -d >= 10 * typical)
    small_down = len(down) - big_down
    paired = matched([ms for ms, _ in up], hits)
    score = 4 * paired - 3 * (len(up) - paired) + 8 * big_down - 3 * small_down
    return score, f'{len(up)} rises ({paired} at hits, median {typical:g}), {big_down} large drops, {small_down} small drops, max {max(vals):g}'


def undizzy_score(points, hits):
    vals = [v for _, v in points]
    if len(vals) < 6 or min(vals) < 0 or max(vals) > 5000:
        return 0, ''
    up = [ms for ms, d in steps(points) if d > 0]
    down = [ms for ms, d in steps(points) if d < 0]
    if len(up) < 2 or len(down) < 5:
        return 0, ''
    up_hits = matched(up, hits)
    down_free = len(down) - matched(down, hits)
    reaches_zero = sum(1 for i in range(1, len(vals)) if vals[i] == 0 and vals[i - 1] > 0)
    score = 4 * up_hits - 3 * (len(up) - up_hits) + down_free + 5 * reaches_zero
    return score, f'{len(up)} rises ({up_hits} at hits), {len(down)} falls ({down_free} between hits), {reaches_zero} decays to 0, max {max(vals):g}'


def point_score(points):
    """Tag captures: which team member is on point, a whole number 0-2 that changes rarely."""
    vals = [v for _, v in points]
    if any(v not in (0, 1, 2) for v in vals) or len(set(vals)) < 2 or len(vals) > 40:
        return 0, ''
    return 20 - len(vals) + 5 * len(set(vals)), f'values {sorted(set(int(v) for v in vals))}, {len(vals) - 1} changes'


def ranked(items, top):
    """Best interpretation per field, best fields first."""
    best = {}
    for score, key, kind, why in items:
        if score > 0 and (key not in best or score > best[key][0]):
            best[key] = (score, key, kind, why)
    ordered = sorted(best.values(), key=lambda c: -c[0])[:top]
    return [dict(score=s, field=k, type=t, evidence=w) for s, k, t, w in ordered]


def analyse(path, top):
    meta, ticks, markers = load(path)
    fields = series(ticks)
    first = {key: points[0][1] for key, points in fields.items()}
    report = {'capture': path, 'fighters': meta.get('fighters'), 'ticks': len(ticks), 'markers': markers, 'stats': {}}

    # 1. Health has the most distinctive shape (falls from a constant maximum, refills to it).
    hp = []
    for key, points in fields.items():
        region = key.split(':')[0]
        if not (region.startswith('actor') or region.startswith('entity')):
            continue
        for kind, pts in interpretations(points):
            constant = [(k, (float(as_int(first[k])) if kind == 'int' else as_float(first[k])))
                        for k in fields if k.split(':')[0] == region and len(fields[k]) == 1]
            score, why = hp_score(pts, constant)
            hp.append((score, key, kind, why))
    report['stats']['hp'] = ranked(hp, top)

    # 2. Hits = moments health fell on any strong health candidate; the rest must move with them.
    hits = []
    for candidate in report['stats']['hp'][:3]:
        pts = next(p for k, p in interpretations(fields[candidate['field']]) if k == candidate['type'])
        hits += [ms for ms, d in steps(pts) if d < 0]
    hits.sort()
    report['hits'] = len(hits)
    combo, meter, undizzy = [], [], []
    for key, points in fields.items():
        for kind, pts in interpretations(points):
            combo.append((*combo_score(pts, hits)[:1], key, kind, combo_score(pts, hits)[1]))
            meter.append((*meter_score(pts, hits)[:1], key, kind, meter_score(pts, hits)[1]))
            undizzy.append((*undizzy_score(pts, hits)[:1], key, kind, undizzy_score(pts, hits)[1]))
    report['stats']['combo'] = ranked(combo, top)
    # A field explains one stat: the leading combo field is not also offered as meter or undizzy.
    claimed = {c['field'] for c in report['stats']['combo'][:1]} | {c['field'] for c in report['stats']['hp'][:1]}
    report['stats']['meter'] = ranked([c for c in meter if c[1] not in claimed], top)
    report['stats']['undizzy'] = ranked([c for c in undizzy if c[1] not in claimed], top)
    point = []
    for key, points in fields.items():
        if key.split(':')[0] in ('root',) or key.startswith('ptr'):
            for kind, pts in interpretations(points):
                if kind == 'int':
                    point.append((*point_score(pts)[:1], key, kind, point_score(pts)[1]))
    report['stats']['point'] = ranked(point, top)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('captures', nargs='+')
    parser.add_argument('--top', type=int, default=8)
    parser.add_argument('--json', action='store_true', help='print the full report as JSON')
    args = parser.parse_args()
    reports = [analyse(path, args.top) for path in args.captures]
    if args.json:
        json.dump(reports, sys.stdout, indent=2)
        print()
        return
    for report in reports:
        print(f"== {report['capture']}: {report['ticks']} ticks, {report['hits']} hits seen, {len(report['markers'])} markers")
        for fighter in report['fighters'] or []:
            if fighter['actor'] != '00000000':
                print(f"   slot {fighter['slot']}: {fighter['character']}")
        for stat in ('combo', 'hp', 'meter', 'undizzy', 'point'):
            print(f'  {stat}:')
            for c in report['stats'][stat] or [{'score': 0, 'field': '(none)', 'type': '', 'evidence': ''}]:
                print(f"    {c['score']:>5}  {c['field']:<18} {c['type']:<5} {c['evidence']}")


if __name__ == '__main__':
    main()
