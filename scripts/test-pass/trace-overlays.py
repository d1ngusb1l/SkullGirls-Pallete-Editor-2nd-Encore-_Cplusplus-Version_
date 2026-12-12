#!/usr/bin/env python3
"""Timeline of a fighter's overlay header and records in a log-matches.ps1 file.

    python3 scripts/test-pass/trace-overlays.py match-001.jsonl.gz Umbrella [--var 0x68]

Needs a log recorded with overlay tracking (log-matches.ps1 turns it on). Prints a line
whenever something changes: each header region the fighter used ("ovh<slot>@<address>":
begin/end of its record list), the records the live header points to, bytes 0-3 and
84-95 of every record ever seen for that fighter (also after the header moved away), and
the chosen own variables (float at entity+4*id). Also prints the fighter's team order
(root+0x19C, member 0 = point) so tags show up.
"""
import argparse, gzip, json, re, struct


def norm(name):
    return re.sub(r'[^a-z]', '', (name or '').lower())


def f32(word):
    value = struct.unpack('<f', struct.pack('<I', word))[0]
    return ('%g' % value) if value == value and abs(value) < 1e9 else '0x%08X' % word


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('file')
    parser.add_argument('character')
    parser.add_argument('--var', action='append', default=[])
    args = parser.parse_args()
    variables = [int(v, 0) for v in (args.var or ['0x68'])]
    meta, events = None, []
    with gzip.open(args.file, 'rt', encoding='utf-8') as f:
        for line in f:
            if line.strip():
                item = json.loads(line)
                if item.get('type') == 'meta':
                    meta = item
                else:
                    events.append(item)
    want = norm(args.character)
    slots = [f['slot'] for f in meta['fighters'] if f['character'] and (want in norm(f['character']) or norm(f['character']) in want)]
    print('Label: %s. Fighters: %s' % ((meta.get('step') or {}).get('label', ''), ', '.join('%d %s' % (f['slot'], f['character']) for f in meta['fighters'] if f['character'])))
    for slot in slots:
        print('\n== slot %d' % slot)
        words = {}
        headers, records = [], []          # region names, in the order they appeared
        last = None
        for item in events:
            if item.get('type') == 'region' and item.get('owner') == 'slot%d' % slot:
                (headers if item.get('field') == 'overlay-header' else records).append(item['name'])
                continue
            if item.get('type') != 'tick':
                continue
            for key, value in item['changes'].items():
                words[key] = int(value, 16)
            parts = []
            live = None
            for h in headers:
                begin, end = words.get(h + ':0'), words.get(h + ':4')
                if begin is None:
                    continue
                parts.append('%s=[%08X..%08X)' % (h, begin, end or 0))
                live = (begin, end)
            if live:
                inside = ['ovr%08X' % a for a in range(live[0], live[1] or live[0], 120)]
                parts.append('live=' + ','.join(inside))
            for r in records:
                if r + ':0' not in words:
                    continue
                head = struct.pack('<I', words[r + ':0'])
                tail = b''.join(struct.pack('<I', words.get('%s:%X' % (r, o), 0)) for o in (84, 88, 92))
                parts.append('%s head %s tail %s' % (r, head.hex('-').upper(), tail.hex('-').upper()))
            entity = 'entity%d' % slot
            for v in variables:
                if '%s:%X' % (entity, 4 * v) in words:
                    parts.append('var 0x%X=%s' % (v, f32(words['%s:%X' % (entity, 4 * v)])))
            side = 0 if slot < 3 else 1
            order = [words.get('root:%X' % (0x19C + 4 * (side * 3 + m))) for m in range(3)]
            parts.append('order=%s' % '/'.join('?' if o is None else str(o) for o in order))
            text = '  '.join(parts)
            if text != last:
                print('%7.2f s  %s' % (item['ms'] / 1000.0, text))
                last = text


if __name__ == '__main__':
    main()
