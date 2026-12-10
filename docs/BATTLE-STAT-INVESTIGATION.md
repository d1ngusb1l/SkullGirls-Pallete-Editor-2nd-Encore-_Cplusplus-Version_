# Battle-stat investigation

Status: **conditions implemented, memory locations not yet found.** Health, meter,
undizzy and combo count can be authored as rule conditions and saved (schema 10, see
PAL-FORMAT.md), and the DLL can gate rules on them, but every entry of
`BattleStatLayout` in `PalleteEditor/Data/BattleStats.h` is `located=false`. Until a
stat is located from capture evidence, the editor says so and Apply refuses its rules.
Nothing reads an unverified address.

Build 26588330 (PE timestamp `6AF3723F`, image size `0x8BD000`) throughout.

## What is needed per stat

| Stat | Where it is expected | Fill in |
| --- | --- | --- |
| `hp` | a field of each fighter actor (`root+0x5E8+4*slot`), with a sibling field holding the maximum | `offset`, `maxOffset`, float or int |
| `meter` | team-wide; root or a team block the root points to | `offset`, `teamStride`, float or int, `rawPerUnit` (raw per tenth of a bar) |
| `undizzy` | team-wide (built on the team being comboed) | `offset`, `teamStride`, float or int |
| `combo` | team-wide (the team landing the combo) | `offset`, `teamStride`, float or int |
| opponent `hp` | which team member is on point | `pointSlotOffset` |

These are expectations, not evidence. A stat that turns out to live behind a pointer
(a team block) needs a new `Base` in `BattleStatField` and a matching read in
`ReadBattleStat`, with a test.

## Tools

| Tool | Purpose |
| --- | --- |
| `scripts/capture-battle-stats.ps1 -Label NAME -Seconds N [-GamePath EXE]` | Read-only. About 30 times a second it records every changed dword of the match root (0x2000 bytes), each fighter actor and entity (0x1000 bytes each) and up to 96 heap blocks the root points at (0x400 bytes each). F9 drops a numbered marker. Writes gzip'd JSON lines to ignored `build/battle-stat-captures/`. |
| `scripts/analyze-battle-stats.py CAPTURE...` | Ranks fields that behave like each stat. Health is found first (falls from a constant maximum, refills to it); its falls are the hit times; combo, meter and undizzy candidates must move one-to-one with those hits. `tests/BattleStatAnalysisTests.py` checks it on a synthetic capture with frame counters, timers, positions and animation ids as distractors. |

## Capture protocol

Training mode, your character as player 1 against the dummy. Leave health refill on
and set meter to start empty (not infinite). Start the capture from a PowerShell window
at the repository root, then switch to the game.

1. **attack** (60 s): wait two seconds, then land three separate combos of 8 or more
   hits. Between combos wait until the dummy's health has refilled and the undizzy bar
   is empty. After the second combo spend one super if you have a bar. Press F9 right
   after each combo ends.

       powershell -ExecutionPolicy Bypass -File scripts/capture-battle-stats.ps1 -Label attack -Seconds 60

2. **defend** (60 s): record a dummy combo on yourself and play it back three times
   (Training's dummy record and playback). This shows the second team's copy of each
   team field, which gives `teamStride`.
3. **tag** (45 s, only with a team of two or three): tag in a different character
   three times. This shows the point-slot field needed for opponent health.

Run the analyzer on each file and keep the output with the capture:

    python3 scripts/analyze-battle-stats.py build/battle-stat-captures/attack-*.jsonl.gz

A candidate is accepted only when the same field and type rank first in two captures of
different characters, its values match what the HUD showed (for example the combo
counter's final count), and the defend capture shows the second team at a fixed stride.

## Results

None yet.
