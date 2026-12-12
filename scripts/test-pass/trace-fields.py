#!/usr/bin/env python3
"""Print the timeline of chosen fields of one character in a log-matches.ps1 / step file.

    python3 scripts/test-pass/trace-fields.py match-003.jsonl.gz Umbrella var:0x36 flag:69
    python3 scripts/test-pass/trace-fields.py match-003.jsonl.gz MsFortune flag:20 var:0x8B --helpers var:0xFD

Fields: flag:N (bit N counted from entity+0x2C4 bit 0), var:0xNN (float at entity+4*id),
word:0xOFF (raw u32 at that entity offset). --helpers adds the same fields of every helper
object the fighter owns. Each line is one change: time, the fields that changed and the
fighter's animation (entity+0x9C). The first line shows the starting values. The fighter's
team order (root+0x19C, member 0 = point) is traced too, so tags show up.
"""
import argparse, gzip, json, re, struct


def norm(name):
    return re.sub(r'[^a-z]', '', (name or '').lower())


def f32(word):
    value = struct.unpack('<f', struct.pack('<I', word))[0]
    return ('%g' % value) if value == value and abs(value) < 1e9 else '0x%08X' % word


def parse_field(text):
    kind, _, number = text.partition(':')
    number = int(number, 0)
    if kind == 'flag':
        return text, 0x2C4 + 4 * (number // 32), number % 32
    if kind == 'var':
        return text, 4 * number, None
    if kind == 'word':
        return text, number, -1
    raise SystemExit('Unknown field ' + text)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('file')
    parser.add_argument('character')
    parser.add_argument('fields', nargs='+')
    parser.add_argument('--helpers', nargs='*', default=[])
    args = parser.parse_args()
    meta, ticks, regions = None, [], []
    with gzip.open(args.file, 'rt', encoding='utf-8') as f:
        for line in f:
            if not line.strip():
                continue
            item = json.loads(line)
            if item.get('type') == 'meta':
                meta = item
            elif item.get('type') == 'tick':
                ticks.append(item)
            elif item.get('type') == 'region':
                regions.append(item)
    want = norm(args.character)
    slots = [f['slot'] for f in meta['fighters'] if f['character'] and (want in norm(f['character']) or norm(f['character']) in want)]
    print('Label: %s. Fighters: %s' % ((meta.get('step') or {}).get('label', ''), ', '.join('%d %s' % (f['slot'], f['character']) for f in meta['fighters'] if f['character'])))
    fields = [parse_field(t) for t in args.fields]
    helper_fields = [parse_field(t) for t in args.helpers]
    for slot in slots:
        entity = 'entity%d' % slot
        print('\n== slot %d (%s)' % (slot, entity))
        watched = [(entity, name, offset, bit) for name, offset, bit in fields]
        # Team order (ReplayLab's leaders, root+0x19C int[3] per side; member 0 = point): shows tags.
        side = 0 if slot < 3 else 1
        watched += [('root', 'team-order%d' % m, 0x19C + 4 * (side * 3 + m), -1) for m in range(3)]
        state, last_text = {}, {}
        for tick in ticks:
            changes = tick['changes']
            for region in regions:
                if region.get('owner') == entity and region['ms'] <= tick['ms']:
                    for name, offset, bit in helper_fields:
                        key = (region['name'], name, offset, bit)
                        if key not in watched:
                            watched.append(key)
            for key, value in changes.items():
                state[key] = int(value, 16)
            out = []
            for region, name, offset, bit in watched:
                word = state.get('%s:%X' % (region, offset))
                if word is None:
                    continue
                text = str((word >> bit) & 1) if bit is not None and bit >= 0 else ('0x%08X' % word if bit == -1 else f32(word))
                label = name if region == entity else '%s %s' % (region, name)
                if last_text.get(label) != text:
                    if label in last_text or tick is ticks[0]:
                        out.append('%s=%s' % (label, text))
                    last_text[label] = text
            if out:
                anim = state.get('%s:9C' % entity)
                print('%7.2f s  %s   (anim %s)' % (tick['ms'] / 1000.0, '  '.join(out), f32(anim) if anim is not None else '?'))


if __name__ == '__main__':
    main()
