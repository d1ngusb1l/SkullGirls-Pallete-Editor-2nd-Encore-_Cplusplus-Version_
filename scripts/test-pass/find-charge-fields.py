#!/usr/bin/env python3
"""Rank memory fields that behave like a charge level in a log-matches.ps1 match file.

    python3 scripts/test-pass/find-charge-fields.py match-001.jsonl.gz Peacock [--top 12]

Made for Peacock's Item Drop (hold the punch button: level 1 -> 2 -> 3, released at any
level, lost when she is hit), but works for any held charge. It reads every recorded
region: the fighter's entity, actor, the match root, root pointers and the helper objects
reached through context pointers. Each 4-byte field is read both as a float (kind-1 game
variables are floats) and as an integer, and as single flag bits for the entity's flag
words (entity+0x2C4.., bit 0 = flag 0).

Two kinds of candidates are printed, each with a short timeline:

* level: takes only a few small whole values (2 to 5 of them, 0..10), steps up by one while
  held and drops back to its resting value. A field whose episodes peak at three different
  levels (a level 1, 2 and 3 release) ranks highest.
* timer: counts up tick after tick and returns to its resting value a few times; the level
  may be derived from it with thresholds.

The fighter's animation (entity+0x9C) is listed per change so the Item Drop animations can
be matched by number.
"""
import argparse, collections, gzip, json, re, struct

FLAG_BASE = 0x2C4


def norm(name):
    return re.sub(r'[^a-z]', '', (name or '').lower())


def as_float(word):
    value = struct.unpack('<f', struct.pack('<I', word))[0]
    return value if value == value and abs(value) < 1e9 else None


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
                ticks.append(item)
            elif kind == 'region':
                regions.append(item)
    if meta is None:
        raise SystemExit('No meta line: not a log-matches.ps1 / step file.')
    return meta, ticks, regions


def series(ticks):
    """Per field key: list of (ms, word) at each change, starting with the first value."""
    out = collections.defaultdict(list)
    for tick in ticks:
        for key, value in tick['changes'].items():
            out[key].append((tick['ms'], int(value, 16)))
    return out


def level_values(points, decode, top=10):
    values = []
    for ms, word in points:
        v = decode(word)
        if v is None or v != int(v) or not 0 <= v <= top:
            return None
        values.append((ms, int(v)))
    return values


def score_level(values):
    distinct = sorted({v for _, v in values})
    if not 2 <= len(distinct) <= 5 or not 4 <= len(values) <= 400:
        return None
    rest = collections.Counter(v for _, v in values).most_common(1)[0][0]
    episodes, current, steps_ok, steps = [], None, 0, 0
    for (_, prev), (_, v) in zip(values, values[1:]):
        if v != rest:
            if current is None:
                current = [v]
            else:
                steps += 1
                steps_ok += v == current[-1] + 1
                current.append(v)
        elif current is not None:
            episodes.append(current)
            current = None
    if current is not None:
        episodes.append(current)
    if not episodes:
        return None
    peaks = [max(e) for e in episodes]
    score = len(set(peaks)) * 10 + (steps_ok / steps * 10 if steps else 5) - max(0, len(episodes) - 12)
    if rest == 0 and min(distinct) == 0 and max(distinct) == 3:
        score += 8
    return score, rest, peaks


def score_timer(values):
    if len(values) < 20:
        return None
    rest = values[0][1]
    ups = sum(1 for (_, a), (_, b) in zip(values, values[1:]) if b > a)
    resets = sum(1 for (_, a), (_, b) in zip(values, values[1:]) if b == rest and a != rest)
    if not 2 <= resets <= 20 or ups < 0.8 * (len(values) - 1 - resets):
        return None
    return resets, max(v for _, v in values)


def describe(values, anim_at, limit=40):
    parts = []
    for ms, v in values[:limit]:
        v_text = ('%g' % v) if isinstance(v, float) else str(v)
        parts.append('%.2fs=%s(a%s)' % (ms / 1000.0, v_text, anim_at(ms)))
    more = '' if len(values) <= limit else ' ... %d more' % (len(values) - limit)
    return '  '.join(parts) + more


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('file')
    parser.add_argument('character')
    parser.add_argument('--top', type=int, default=12)
    args = parser.parse_args()
    meta, ticks, regions = load(args.file)
    want = norm(args.character)
    slots = [f['slot'] for f in meta['fighters'] if f['character'] and (want in norm(f['character']) or norm(f['character']) in want)]
    if not slots:
        raise SystemExit('%s is not in this match: %s' % (args.character, ', '.join(f['character'] for f in meta['fighters'] if f['character'])))
    data = series(ticks)
    for slot in slots:
        entity = 'entity%d' % slot
        anims = data.get('%s:9C' % entity, [])

        def anim_at(ms):
            found = '?'
            for t, word in anims:
                if t > ms:
                    break
                v = as_float(word)
                found = ('%g' % v) if v is not None else '%X' % word
            return found

        owned = {r['name'] for r in regions if r.get('owner') == entity}
        print('== slot %d %s (%s), %d ticks, %d helper object(s)' % (slot, args.character, entity, len(ticks), len(owned)))
        print('Animations (number: seconds on screen):')
        spans = collections.Counter()
        for (t0, w), (t1, _) in zip(anims, anims[1:] + [(ticks[-1]['ms'] if ticks else 0, 0)]):
            v = as_float(w)
            spans['%g' % v if v is not None else '%X' % w] += (t1 - t0) / 1000.0
        print('  ' + '  '.join('%s:%.1f' % (k, s) for k, s in sorted(spans.items(), key=lambda kv: -kv[1])[:30]))

        levels, timers = [], []
        for key, points in data.items():
            region, _, offset = key.partition(':')
            if region != entity and region not in owned and not region.startswith(('actor%d' % slot)):
                continue
            off = int(offset, 16)
            label = key if region != entity else '%s (var 0x%X)' % (key, off // 4) if off % 4 == 0 and off < FLAG_BASE else key
            for kind, decode in (('float', as_float), ('int', lambda w: w if w < 0x80000000 else None)):
                values = level_values(points, decode)
                s = score_level(values) if values else None
                if s:
                    levels.append((s[0], label, kind, s[1], s[2], values))
                values = level_values(points, decode, 100000)
                t = score_timer(values) if values else None
                if t:
                    timers.append((t[0], label, kind, t[1], values))
            if region == entity and FLAG_BASE <= off < FLAG_BASE + 16:
                for bit in range(32):
                    bits = [(ms, (w >> bit) & 1) for ms, w in points]
                    bits = [p for i, p in enumerate(bits) if i == 0 or p[1] != bits[i - 1][1]]
                    if 4 <= len(bits) <= 200:
                        flag = (off - FLAG_BASE) * 8 + bit
                        levels.append((len(bits) / 100.0, '%s flag %d' % (entity, flag), 'flag', bits[0][1], [], bits))
        levels.sort(key=lambda x: -x[0])
        print('\nLevel candidates (score, field, read as, resting value, peak level per episode):')
        for score, label, kind, rest, peaks, values in [l for l in levels if l[2] != 'flag'][:args.top]:
            print('  %.1f  %s  %s  rest=%s  peaks=%s' % (score, label, kind, rest, peaks))
            print('      ' + describe(values, anim_at))
        flags = [l for l in levels if l[2] == 'flag']
        print('\nFlags that change (field, changes):')
        for _, label, _, _, _, values in sorted(flags, key=lambda x: len(x[5]))[:args.top]:
            print('  %s  %d changes: %s' % (label, len(values) - 1, describe(values, anim_at, 16)))
        timers.sort(key=lambda x: (x[0], -x[3]))
        print('\nTimer candidates (resets, field, read as, highest value):')
        for resets, label, kind, top, values in timers[:args.top]:
            print('  %d  %s  %s  max=%g' % (resets, label, kind, top))
            print('      ' + describe([v for i, v in enumerate(values) if i == 0 or values[i - 1][1] > v[1] or v[1] == values[0][1] or i == len(values) - 1 or values[i + 1][1] < v[1]], anim_at, 24))


if __name__ == '__main__':
    main()
