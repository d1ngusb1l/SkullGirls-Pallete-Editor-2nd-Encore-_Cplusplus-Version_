# Battle-stat investigation

Status: **located and checked in game** (Training, Painwheel, 2026-12-12). All four stats are read from offsets that
the ReplayLab mod (a separate in-game analysis mod for the same build) reads every tick
in `CombatCapture.h::ReadFrame` and has validated against hundreds of replays (health
crossing zero at every native KO, undizzy +15/+20/+30 per light/medium/heavy hit
confirmed in game by the user, meter mirrored from the native HUD routine). No capture
was needed. `BattleStatLayout` in `PalleteEditor/Data/BattleStats.h` holds them.

Build 26588330 (PE timestamp `6AF3723F`, image size `0x8BD000`) throughout.

## Layout

`root = *(image+0x85EA4C)`, read only while `root+0x168 == 4` (a match). Fighter
entity `e = *(root+0x1D4+4*slot)`, slots 0-2 team one, 3-5 team two; the same slot
indexes the actor table at `root+0x5E8`, and `*(e+0x2E8)` is that actor.

| Stat | Read | Notes |
| --- | --- | --- |
| health | float `e+0x100` / float `*(e+0x2E8)+0x100` | Percent of maximum. Below zero after a KO (read as 0 %). |
| meter | float `e+0x108`, 100 per bar | Per fighter, 0-500; briefly overshoots to about 507 at five bars (capped). Team meter is the highest on the team, as the native HUD (0x633850) shows. |
| undizzy | float `e+0x98` | +15/+20/+30 per light/medium/heavy hit, decays out of combo, copied to the incoming fighter, pushed negative by a counter hit (read as 0). |
| combo | int `e+0x36C` | Hits received in the current chain, on the fighter being hit. ReplayLab ends a chain when byte `e+0x33D` (chain generation) changes or the count drops. |
| point | int `root+0x19C+4*(team*3+member)` | Tag order; member 0 is the point fighter, as a global slot (team*3 to team*3+2). |

Subjects: health and undizzy read the palette's own fighter (`self`) or the opposing
point (`opponent`); meter reads the own or opposing team; combo reads the opposing point
(`self`: the combo this team is landing) or the own fighter (`opponent`: the combo
landing on it). Any unreadable, non-finite or impossible value closes the rule's gate.

## In-game check

Training with a five-rule recipe: own health <= 50 %, team meter >= 1 bar, combo on
the opponent >= 5, undizzy on the opponent >= 100, and opponent health <= 50 % across a
tag-in. Every rule turned on and off as expected. The combo rule turns off when the
combo ends, so `e+0x36C` returns to 0 and is not held until the next chain.

Still unchecked: whether a tagged-out or KO'd fighter keeps a stale meter value in the
`root+0x1D4` table (this would only affect the team meter maximum).

## Fallback tools

If a value turns out wrong in game, these locate it from scratch.

## Tools

| Tool | Purpose |
| --- | --- |
| `scripts/capture-battle-stats.ps1 -Label NAME -Seconds N [-GamePath EXE]` | Read-only. About 30 times a second it records every changed dword of the match root (0x2000 bytes), each fighter actor and entity (0x1000 bytes each) and up to 96 heap blocks the root points at (0x400 bytes each). F9 drops a numbered marker. Writes gzip'd JSON lines to ignored `build/battle-stat-captures/`. |
| `scripts/analyze-battle-stats.py CAPTURE...` | Ranks fields that behave like each stat. Health is found first (falls from a constant maximum, refills to it); its falls are the hit times; combo, meter and undizzy candidates must move one-to-one with those hits. `tests/BattleStatAnalysisTests.py` checks it on a synthetic capture with frame counters, timers, positions and animation ids as distractors. |

## Capture protocol (fallback only)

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
