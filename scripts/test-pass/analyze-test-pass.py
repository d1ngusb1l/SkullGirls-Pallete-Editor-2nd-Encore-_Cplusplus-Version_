#!/usr/bin/env python3
"""Summarize a test pass bundle from record-test-pass.ps1.

    python3 scripts/test-pass/analyze-test-pass.py build/test-pass/<time>.zip [--out report.md]

Writes a Markdown report: the F10/F11 verdicts per step, then per step and fighter the
resource leads, i.e. entity flag bits (+0x2C4, bits 0-127) and own variables (ids 0x34-0xB0,
float32 at entity+4*id) that changed, plus helper objects found through context pointers.
Fields that change in most steps of a session (frame timers, positions) are listed once as
noise and left out of the per-step tables. Battle steps are left to analyze-battle-stats.py.
Leads are evidence for a human decision, not conclusions.
"""
import argparse, gzip, io, json, struct, sys, zipfile
from collections import defaultdict
from pathlib import Path

FLAG_OFFSETS = range(0x2C4, 0x2D4, 4)
VAR_RANGE = range(0x34, 0xB1)   # below the flag words (+0x2C4) and context pointers (+0x2D4)
NOISE_SHARE = 0.6


def open_bundle(path):
    """Yields (name, bytes) for every member of a bundle zip or directory."""
    path = Path(path)
    if path.is_dir():
        for item in sorted(path.iterdir()):
            if item.is_file():
                yield item.name, item.read_bytes()
    else:
        with zipfile.ZipFile(path) as archive:
            for name in sorted(archive.namelist()):
                yield name, archive.read(name)


def parse_step(data):
    meta, ticks, markers, verdicts, regions, end = None, [], [], [], [], None
    for line in gzip.GzipFile(fileobj=io.BytesIO(data)).read().decode('utf-8').splitlines():
        if not line.strip():
            continue
        item = json.loads(line)
        kind = item.get('type')
        if kind == 'meta':
            meta = item
        elif kind == 'tick':
            ticks.append((item['ms'], item['changes']))
        elif kind == 'marker':
            markers.append(item['ms'])
        elif kind == 'verdict':
            verdicts.append((item['ms'], item['verdict']))
        elif kind == 'region':
            regions.append(item)
        elif kind == 'end':
            end = item
    return {'meta': meta, 'ticks': ticks, 'markers': markers, 'verdicts': verdicts, 'regions': regions, 'end': end}


def field_kind(region, offset):
    """('flag', word) / ('var', id) / None for an entity or helper field."""
    if not (region.startswith('entity') or region.startswith('obj')):
        return None
    if offset in FLAG_OFFSETS:
        return ('flag', (offset - 0x2C4) // 4)
    if offset == 0x9C:
        return ('var', 'animation')
    if offset % 4 == 0 and offset // 4 in VAR_RANGE:
        return ('var', offset // 4)
    return None


def as_float(raw):
    value = struct.unpack('<f', struct.pack('<I', raw))[0]
    return value if value == value and abs(value) < 1e12 else None


def changes(step):
    """region:offset -> list of (ms, raw), skipping each field's first-tick baseline value."""
    series = defaultdict(list)
    for ms, fields in step['ticks']:
        for key, raw in fields.items():
            series[key].append((ms, int(raw, 16)))
    return {key: points for key, points in series.items() if len(points) > 1}


def describe_flag(word, points):
    events = []
    for (_, before), (ms, after) in zip(points, points[1:]):
        for bit in range(32):
            mask = 1 << bit
            if (before ^ after) & mask:
                events.append((32 * word + bit, 'set' if after & mask else 'clear', ms))
    return events


def owner_slot(region, regions):
    if region.startswith('entity'):
        return int(region[6:])
    for item in regions:
        if item['name'] == region:
            return int(item['owner'][6:])
    return None


def analyze(bundle):
    steps, session = [], None
    for name, data in open_bundle(bundle):
        if name.endswith('.jsonl.gz'):
            step = parse_step(data)
            if step['meta']:
                step['file'] = name
                steps.append(step)
        elif name == 'session.json':
            session = json.loads(data.decode('utf-8'))
    def order(step):
        prefix = step['file'].split('-')[0]
        meta = step['meta']['step']
        return (int(prefix) if prefix.isdigit() else 0, meta.get('take', 1), meta.get('part', 1))
    steps.sort(key=order)
    return steps, session


def report(steps, session):
    out = ['# Test pass report', '']
    if session:
        out.append(f"Recorded {session.get('utc', '?')}, game build {session.get('gameBuild')}. Files: {len(steps)}.")
        out.append('')
    # Verdicts: the last F10/F11 of a step's latest take counts.
    out += ['## Verdicts (F10 right / F11 wrong)', '', '| Step | Covers | Verdict | Markers |', '| --- | --- | --- | --- |']
    latest = {}
    for step in steps:
        meta = step['meta']['step']
        latest.setdefault(meta['id'], []).append(step)
    for step_id, takes in latest.items():
        take = max(t['meta']['step'].get('take', 1) for t in takes)
        parts = [t for t in takes if t['meta']['step'].get('take', 1) == take]
        verdicts = [v for t in parts for v in t['verdicts']]
        verdict = verdicts[-1][1] if verdicts else '(none)'
        covers = ', '.join(parts[0]['meta']['step'].get('covers', []))
        markers = sum(len(t['markers']) for t in parts)
        note = f' (take {take})' if take > 1 else ''
        out.append(f'| {step_id}{note} | {covers} | {verdict} | {markers} |')
    out.append('')
    # Noise per session: fields changing in most of its steps.
    by_session = defaultdict(list)
    for step in steps:
        if not step['meta']['step'].get('battle'):
            by_session[step['meta']['step'].get('session', '?')].append(step)
    out += ['## Resource leads', '',
            'Per step and fighter: flag bits that were set or cleared and own variables that changed, '
            'excluding fields that change in most steps of the session (listed as noise). '
            'Helpers are objects reached through the fighter entity\'s context pointers.', '']
    for session_id, items in by_session.items():
        counts = defaultdict(int)
        moved = [set(changes(step)) for step in items]
        for keys in moved:
            for key in keys:
                region, offset = key.split(':')
                kind = field_kind(region if region.startswith('entity') else 'obj', int(offset, 16))
                if kind:
                    counts[(region if region.startswith('entity') else 'obj', kind)] += 1
        noise = {key for key, n in counts.items() if len(items) >= 3 and n >= NOISE_SHARE * len(items)}
        out.append(f'### Session {session_id}')
        if noise:
            listed = sorted({(f'var {k[1][1]:#x}' if isinstance(k[1][1], int) else k[1][1]) if k[1][0] == 'var' else f'flag word {k[1][1]}' for k in noise})
            out.append('Noise (changes in most steps): ' + ', '.join(listed))
        out.append('')
        for step, keys in zip(items, moved):
            meta = step['meta']
            fighters = {f['slot']: f['character'] for f in meta['fighters'] if f['character']}
            series = changes(step)
            per_slot = defaultdict(list)
            for key in sorted(keys):
                region, offset = key.split(':')
                offset = int(offset, 16)
                kind = field_kind(region, offset)
                if not kind:
                    continue
                generic = (region if region.startswith('entity') else 'obj', kind)
                if generic in noise:
                    continue
                slot = owner_slot(region, step['regions'])
                where = '' if region.startswith('entity') else f' (helper {region})'
                points = series[key]
                if kind[0] == 'flag':
                    for bit, action, ms in describe_flag(kind[1], points)[:8]:
                        per_slot[slot].append(f'flag {bit} {action} at {ms / 1000:.1f}s{where}')
                else:
                    values = [as_float(raw) for _, raw in points]
                    shown = [f'{v:g}' if v is not None else '?' for v in values]
                    distinct = list(dict.fromkeys(shown))
                    summary = ' -> '.join(distinct[:6]) + (' ...' if len(distinct) > 6 else '')
                    name = kind[1] if isinstance(kind[1], str) else f'var {kind[1]:#x}'
                    per_slot[slot].append(f'{name}: {summary} ({len(points) - 1} changes){where}')
            step_meta = meta['step']
            head = f"**{step_meta['id']}**" + (f" take {step_meta['take']}" if step_meta.get('take', 1) > 1 else '') + \
                (f" part {step_meta['part']}" if step_meta.get('part', 1) > 1 else '')
            marks = ', '.join(f'{ms / 1000:.1f}s' for ms in step['markers'])
            out.append(head + (f' (markers {marks})' if marks else ''))
            if not per_slot:
                out.append('- no flag or variable changes beyond noise')
            for slot in sorted(per_slot, key=lambda s: -1 if s is None else s):
                label = f"slot {slot} {fighters.get(slot, '?')} (team {1 if slot is not None and slot < 3 else 2})" if slot is not None else 'unowned'
                lines = per_slot[slot]
                out.append(f'- {label}: ' + '; '.join(lines[:24]) + (f'; ... {len(lines) - 24} more' if len(lines) > 24 else ''))
            out.append('')
    # Native overlay records (Umbrella's Hungern shaders) as seen at each step start.
    overlay_lines = []
    for step in steps:
        for palette in step['meta'].get('palettes', []):
            if palette.get('character') == 'Umbrella':
                overlay_lines.append(f"- {step['meta']['step']['id']} slot {palette['slot']} palette {palette['paletteIndex']}: "
                                     + json.dumps(palette.get('overlays')))
    if overlay_lines:
        out += ['## Umbrella native overlay records', ''] + overlay_lines + ['']
    if session and session.get('palettes'):
        out += ['## Test palettes written', '']
        for entry in session['palettes']:
            out.append(f"- {entry['step']}: {entry['character']} palette {entry['palette']} -> {entry['recipe'] or 'neutral'} (schema {entry['version']})")
        out.append('')
    return '\n'.join(out)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('bundle')
    parser.add_argument('--out')
    args = parser.parse_args()
    steps, session = analyze(args.bundle)
    if not steps:
        sys.exit(f'{args.bundle}: no step files')
    text = report(steps, session)
    if args.out:
        Path(args.out).write_text(text, encoding='utf-8')
    else:
        print(text)


if __name__ == '__main__':
    main()
