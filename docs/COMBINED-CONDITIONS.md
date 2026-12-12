# Combined and toggle rule conditions

Two additions to transformation rules (palette schema V9, see PAL-FORMAT.md):

- **Combined conditions.** A rule can require up to four more conditions at the same
  time as its trigger, for example `ATTACK` and Valentine holding 3 vials.
- **Toggles.** A rule can turn on when its start conditions hold and stay on until its
  stop conditions hold, for example from Hype 3 until Hype 0.

Code: `PalleteEditor/Data/RuleConditions.h` (values, validation, JSON, DLL-side
evaluation), `NativeColorLinks.inl` (`CombinedCondition`), `ResourceGateService.h`
(toggle latch), `TransformationControls.inl` (UI, a collapsed "Combined and toggle
conditions" section in each rule).

## Native encoding

Native condition nodes are 48 bytes with the next link at `+0x1C`; the palette
updater evaluates a linked chain as AND. That is already relied on live by Hype
(two comparisons), mapped moves (two comparisons plus an optional context gate) and
Annie's legacy trigger (three comparisons). A combined rule therefore emits, per redirect
record, one chain built from the same per-condition nodes as before:

| Condition | Nodes |
| --- | --- |
| Hype level | variable 0x64 `>=` then `<` (`<=` at level 3) |
| Move range | variable 0x27 `>=` then `<=`, then the context gate for shared phases |
| Resource flag | flag operand `!= 0` (Filia shape) |
| Resource count | variable `>=` then `<` |
| Computed resource | DLL gate `>= 1` |
| Tag | animation tag node (opcode 0x20) |
| Toggle | DLL latch gate `>= 1`, at the head |

The tag node is always last, so nothing depends on the tag opcode following its next
link; this is why a rule may contain at most one tag. Gates are literal nodes with
their next link set to the rest of the chain. A move in `conditions` multiplies the
records by its ranges, as a primary move does. Every record owns its complete graph.
Rules without `conditions`/`toggle` take the unchanged pre-V9 code path.

## Toggle latch

The game's predicates keep no state, so the DLL keeps it. At the appearance evaluator
entry (the observer already used for shared-phase moves and Black Dahlia's next round)
`ResourceGateService` evaluates the start and stop lists from the fighter's own entity,
using the same bounds as the native encodings:

- Hype: variable 0x64; resource counts and the computed digit: their variable; resource
  flags: entity flag words at `+0x2C4`; moves: variable 0x27 against the move's ranges.
- `latched = !stop && (latched || start)`. NaN matches nothing, as natively.
- An unreadable read or invalid fighter identity closes the gate for that evaluation
  and keeps the latch. Writes happen only when the gate value changes. No allocation
  or I/O on this path.
- Resyncing bindings keeps the latch of a gate whose address did not change. Applying
  the palette again (new nodes) starts its toggles off. A new match clears them.
- While a fighter is tagged out its palette is not evaluated, so the latch holds.

Tags (and shared-phase moves) cannot start or stop a toggle: the DLL cannot evaluate
an animation tag itself. Possible follow-up: read the game's own result for a probe
chain after the evaluator runs, which needs a read-only trace of where the updater
caches condition results. A tag can still be added to a toggle rule's `conditions` to
show the toggled colors only during that tag.

The numeric battle-stat conditions (HP, meter, undizzy, combo) being added separately
plug in as one more `Condition` field with a DLL-computed gate; they are DLL-evaluable,
so they will also work as toggle start/stop.

## Offline checks

- `PaletteDocumentTests`: V9 round trip and shape, downgrade and empty-V9 rejection,
  bad providers/fields/tags/characters, repeats, two tags, contradictory values, more
  than four entries, live overrides, tag toggles, identical start/stop, overlap via an
  exclusive extra condition, move ranges in extra conditions, DLL evaluation against
  the native bounds, latch transitions.
- `NativeRuleRuntimeTests`: the ATTACK + vial-count chain layout (tag last), idempotent
  Apply, rejection of contradictory and tag-toggle rules, the toggle gate node, latch
  following start/stop, NaN, unreadable samples, invalid identity, resync, observer
  install/remove and header restoration.

## In-game checks (Training, build 26588330)

December 2026, maintainer-run with a test DLL combining this change with the
parallel condition work: a Beowulf toggle from Hype 3 until Hype 0 recolored the even
groups green with a rule-linked rainbow line effect for the whole span, and a second
rule (same toggle plus `ATTACK`) turned the odd groups magenta only on attacks while
the toggle was on. This covers steps 5 and 7 below and step 4 except the tag out and
back. A second pass passed steps 2 (green only when attacking at 3 vials, not at
0–2) and 3 (including a tag out and back in at Hype 2). Not yet run: step 1, step 6 for
hand-saved files (Autoload of generated V9 test files worked). A third pass confirmed by
eye that a Hype 3 to Hype 0 toggle stayed on through a tag out at Hype 2 and back in,
then released at Hype 0.

Suggested order:

1. Load a V3–V8 palette with rules and Autoload: unchanged behavior.
2. Combined, native only: Valentine rule `ATTACK` + "Loaded vials: 3". Recolor only
   when attacking with 3 vials; not at 0–2 vials; not idle at 3 vials. Mirror match:
   each side independent.
3. Combined with a tag not first: Beowulf `JUMPING` primary + Hype 2 condition. Only
   air states at Hype 2. This confirms the AND chain with the tag node last.
4. Toggle: Beowulf rule, no primary, start Hype 3, stop Hype 0. Turns on at 3, stays
   on while spending down to 1, turns off at 0. Tag out and back while on.
5. Toggle plus tag condition: same toggle plus `ATTACK`. Colors only on attacks while
   the toggle is on.
6. Save, reload, Autoload and palette switch for steps 2 and 4 (toggles start off
   after a reload).
7. Rule-linked line effect on a toggle rule follows the toggle.
