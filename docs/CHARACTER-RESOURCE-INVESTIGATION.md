# Character resource investigation

Status: **research in progress. No new resource trigger is enabled.** Beowulf Hype
remains the only typed resource provider. This document covers the Phase 0 archive
inventory and the Phase 1 runtime correlation completed so far (Valentine, Squigly).

Every statement is tagged with its source:

- **Code:** read from the game's disassembly or decompile; true of the executable,
  but not observed in a match.
- **Archive:** decoded from authored FOIT data; shows what scripts *do*, not what a
  value *means* to the player.
- **Hypothesis:** an interpretation awaiting controlled runtime evidence. Nothing
  tagged this way may drive a trigger.

Build 26588330 (PE timestamp `6AF3723F`, image size `0x8BD000`) throughout.

## Tools

| Tool | Purpose |
| --- | --- |
| `scripts/investigate-foit-resources.py GAME OUT --all` | Per-character expression inventory: archive identity, every decoded expression with its table path, and a per-table variable summary. Output stays in ignored `build/`. |
| `scripts/read-character-resources.ps1 -Character NAME -Seconds N [-GamePath EXE]` | Read-only runtime sampler (Squigly, BlackDahlia, Valentine; Beowulf as control). Opens the game copy given by `-GamePath` (or `SGPE_GAME_PATH`, or the only running game) with read access only and writes nothing to it. |

Changes from the Beowulf-only collector, each found while running it:

1. Expressions in child-table headers and child tables were attributed to the last
   root animation (the parent's stale loop index). They are now given a table path.
2. Kind-1 variable IDs are **per entity**: Beowulf's chair child writes its own
   `0x64`, which is unrelated to Hype. Summaries are therefore keyed by table.
3. Comparisons keep their comparand in the **third** operand; the right operand is a
   literal zero in every decoded comparison (Black Dahlia 66,602, Squigly 66,048,
   Valentine 53,412). The first collector read constants from the wrong operand.

Consistency check: Beowulf reproduces the first pass exactly (SHA-256 `5302729a…`,
688 root animations, 72,713 expressions). The root animation counts of all 18
characters match those already used by `read-move-context.ps1`.

## Code facts used by this investigation

**Operand resolver `0x48BF30`** (decompile in `research/palette-effects/filia-operand.log`).
For an operand with kind byte `k` and value `v`:

| Kind bits | Result |
| --- | --- |
| `0x02` | global float at `0xC5D9D0 + 4*v[0]` |
| `0x24` | literal float `v` |
| `0x01` | float32 at `context + 4*id`; ids `0x2F`–`0x33` are special-cased |
| `0x04` | integer from `0x48BE70` |
| `0x20` | **flag:** `(dword[context + 0x2C4 + 4*(n/32)] >> (n%32)) & 1`, `n = (int)v`, giving exactly 0.0 or 1.0 |
| none | literal float `v` |

**Context selector `0x48BEC0`** (disassembly, `build/game-disassembly.txt`). `e` is the
evaluating entity.

| Bits | Context |
| --- | --- |
| `0x18` | `[[e+0x2D8]+0x2D8]` |
| `0x90` | `[e+0x2E4]` |
| `0x08` (+`0x40`) | `[e+0x2D4]` (`[[e+0x2D4]+0x2DC]`) |
| `0x10` | `[e+0x2D8]` |
| `0x40` | `[e+0x2DC]` |
| `0x80` | `[e+0x2E0]` |
| otherwise | `e` |

The *roles* of `+0x2D4…+0x2E4` (owner, opponent, partner, helper…) are not
established. The runtime sampler classifies each pointer against the known actors
and entities, so ownership can be decided from data.

**Comparison dispatch `0x48CE00`.** The native node is 48 bytes: left operand at
`+0x00` (kind) / `+0x04` (value), right at `+0x10` / `+0x14`, comparison flag
`+0x18`, next link `+0x1C`, opcode `+0x20`. Decompiled opcodes: `0x10` <,
`0x11` >, `0x12` equal, `0x13` >=, `0x14` <=, `0x15` not-equal, `0x16` ==, `0x17` !=,
`0x18` true. Authored scripts use `0x12` and `0x15` for equal and not-equal. The
decompiled NaN handling of `0x12`/`0x15` is not fail-closed, which matters only for
variable operands; a flag operand cannot be NaN.

**Precedent.** The production Filia Color 30 trigger is a native node with left kind
`0x20`, value `20.0`, opcode `0x15`, against literal 0. That is a live-validated
"flag n is set" shape. Live-verified opcodes are therefore `0x10`, `0x13` and `0x14`
(Hype, moves), plus `0x15` against literal 0 on a flag operand (Filia).

Opcodes outside comparisons (`2`, `3`, `5`, `12`, `30`, `35`, `37`…) are **not**
decoded here. Readings such as "add", "minimum", "divide" and "modulo" below are
hypotheses suggested by operand patterns only.

## Archive identities

| Character | FOIT SHA-256 | Bytes | Root anims | Child tables | Expressions |
| --- | --- | --- | --- | --- | --- |
| Squigly | `a55f7a23ac25ec1b9d776ecb5e4f5db6f04b5d5b3599a08a7cbae53ac99b3dad` | 3,073,336 | 627 | 94 | 78,924 |
| Black Dahlia | `a91af68c3045e8f74d8ce95d292ef29fefc9b5bf1ecf819ceeb585e6697c73e5` | 3,822,076 | 604 | 55 | 94,773 |
| Valentine | `66e0a28e90df946836a95c837789cb00cf53d9e7f9e158ee49709dda6b5a593f` | 2,901,650 | 589 | 70 | 64,807 |
| Beowulf (control) | `5302729ad0f055f1c89008c189f69ce2ce167f508ba77e619a889bbe59540411` | 2,457,242 | 688 | 34 | 72,713 |

The other 14 identities are written to `build/resource-inventory/summary.json`.

## Valentine: loaded vial

**Archive.** All on her root table, with flags resolving on `e` itself (no context bits):

| Move | Flag 23 | Flag 24 | Flag 25 | Other |
| --- | --- | --- | --- | --- |
| `s.SyringeLoad_A` [183] | set 1 | set 0 | set 0 | `[e+0x2E4]:0x63` op2 1, then op12 3 |
| `s.SyringeLoad_B` [184] | 0 | 1 | 0 | same |
| `s.SyringeLoad_C` [185] | 0 | 0 | 1 | same |
| `s.Syringe` [176], `j.Syringe` [182] | copied from flag 23 on `[e+0x2E4]` | same, 24 | same, 25 | own `0x63` := `[e+0x2E4]:0x63`; then `[e+0x2E4]` flags 23–25 and `0x63` set 0 |
| `s.CounterSuper_Poison_A/B/C` [234–236] | 0 | 0 | 0 | |
| `DHC_Out_ClearLoadedPoisons` [533] | 0 | 0 | 0 | own `0x63` = 0 |
| `Operation_End` [247] | one branch per vial | | | sets exactly one of 23/24/25; `[e+0x2E4]:0x63` op2 1, op12 3 |

The three bits are tested in the syringe/shuriken throws, the offscreen idle moves and
`s.CounterSuper_DecisionBranch` [232] (each bit, opcode 0x12, against 1).

**Hypothesis.** Flags 23/24/25 are "vial A/B/C loaded", and at most one is set because
each load clears the other two. Which poison A, B and C name is unknown.
The throw moves the state from `[e+0x2E4]` into the evaluating entity and clears it on
`[e+0x2E4]`. If `[e+0x2E4]` is Valentine's own entity, the throw simply consumes the
vial. If it is another entity, the loaded state may live there. The sampler's pointer
classification settles this before anything else. `0x63` behaves like a capped counter
(op2 1, then op12 3); its meaning is unknown.

**Possible encoding.** "Vial X loaded" maps onto the Filia-validated shape (flag n ≠ 0,
opcode 0x15) with no new opcode. The **opponent's poison status** is out of scope
for this work; `[e+0x2E4]` must not be assumed to be the opponent.

### Runtime evidence (read-only sampler, 2026-12-03)

Traces `valentine-run1..3` (443, 341 and 298 changed samples) stay in ignored
`build/resource-samples/`. In every sample each Valentine owned exactly one entity in
the fighter-entity table, and `[e+0x2D4]` and `[e+0x2E4]` were the entity itself.
The syringe throw's copy-then-clear therefore consumes her **own** state.

| Observation | Flags 23/24/25 | Own `0x63` (entity+0x18C) |
| --- | --- | --- |
| Baseline | 000 | 0 |
| Load A / B / C | 100 / 010 / 001 | +1 per load |
| Further loads | type of the **latest** load only (A then B: 010) | capped at 3 |
| `s.Syringe`, `j.Syringe` throw | 000 | 0 (all vials spent at once) |
| DHC in, into `s.CounterSuper_Poison_A` | kept until the super, then 000 | 2 → 1 → 0 |
| Hit while loaded (standing and air juggle) | unchanged | unchanged |
| Tag out, offscreen idle, normal tag in (`TagIn_NoAttack`) | unchanged | unchanged |
| Two assist calls (`Assist_Called`, `c.MK`) | unchanged | unchanged |
| `s.Operation` super | unchanged | unchanged |
| KO (`Death_Crumple`) and win pose | unchanged | unchanged |
| Mirror, both directions (slot 0 vs slot 3) | independent | independent |

Established for build 26588330: Valentine's loaded vial is a persistent, own-entity
state. Its type is a one-hot kind-0x20 flag (23/24/25 = A/B/C, latest load wins) and
its count is integer `0x63` in 0–3. Values seen are exactly 0/1 for the flags and
integers 0–3 for the count.

**Labels.** The maintainer reported in game: A purple, B green, C orange. Cross-reference
with the stock palettes: `sprites/valentine_<n>p.dds` is a 16×48 texture, one row per
palette band, and the runner's `groups.json` names Valentine's bands. Bands 41
`liquid`, 42 `liquida` and 43 `liquidb` are purple, green and orange respectively in
all 31 stock palettes (exact shades vary). So vial A/B/C correspond to the `liquid`,
`liquida` and `liquidb` bands. Their in-game colour therefore follows the palette;
a custom palette can recolour them, and user-facing labels should name the band or
read the live palette rather than hard-code a colour.

Trace `valentine-run4`: three A vials stayed loaded through `s.FlatLine_Final` and the
round-end `JumpToOffscreen`. The first sample after the change showed new actor
objects with different palette numbers (a fresh match), both Valentines at 000 and
`0x63` = 0: the state does not carry into a fresh match.

Still open: `DHC_Out_ClearLoadedPoisons` (a DHC **out** of a loaded Valentine) has
not been observed, and a next round *within* the same match has not been sampled.

## Squigly: stance charges

**Archive.** The authored stance names are **Whip** and **Dragon**. "Punch" and "kick"
do not appear; which is which must come from the maintainer's in-game check.

| Move family | Flag 15 | Flag 16 | Counter |
| --- | --- | --- | --- |
| `DragonStance_Loop` [222], dragon dashes | set 1 | | own `0x63`: op2 1, op12 `0x65` |
| `WhipStance_Loop` [170], whip dashes | | set 1 | own `0x64`: op2 1, op12 `0x65` |
| `DragonStance_OneInchPunch/RisingDragon/Sing_Lv1/Lv2`, `DogBite_Start` | set 0 | | |
| `WhipStance_Harpoon_Start`, `RapidStab`, `RemoteStab`, `s.RagingDragon` | | set 0 | |
| `WhipStance_Start` [164] | tested | tested | also tests flags 20 and 30 |

Flags 15 and 16 are tested 832 and 817 times across 190 root animations, including
every `AssistStart_*_Lv1/Lv2`. `WhipStance_Loop` sets flag 16 behind a condition that
compares `0x64` with `0x65` and tests flag 16. Root `0x65` is read but has no authored
root write.

**Hypothesis.** Flag 16 = whip charge stored, flag 15 = dragon charge stored, set when
the stance loop's counter reaches its cap and cleared by the stance's charged
special. `0x63`/`0x64` are charge progress, not the charge itself. "Stance active" may
be a separate state (its move range already exists as move triggers). Whether a charge
survives being hit, tag-out and round reset is unknown.

### Runtime evidence (read-only sampler, 2026-12-03)

Trace `squigly-run1` (494 changed samples; Squigly in slot 0 and slot 3, one owned
entity each; only slot 0 charged).

| Observation | Flag 15 | Flag 16 | `0x63` | `0x64` | `0x65` |
| --- | --- | --- | --- | --- | --- |
| Baseline | 0 | 0 | 0 | 0 | 40 |
| Dragon stance held (loop and stance dash) | 0 | | rises about 2–3 per sample | | 40 |
| Dragon stance released early | 0 | | **kept** (27), resumes next entry | | |
| Dragon counter reaches 40 | **1**, then `DragonStance_Lv2Loop` | | 40 | | |
| Whip stance: same pattern | | **1** at 40, `WhipStance_Lv2Loop` | | 0 → 40 | |
| Dragon charged special (`OneInchPunch_Lv2`, `RisingDragon_Lv2`, `DogBite_Low_Lv2`) | 0 | unchanged | 0 | unchanged | |
| Whip charged special (`RapidStab_Lv2`) | unchanged | 0 | unchanged | 0 | |
| Hit while dragon charged, after leaving stance (22.1 s) | kept | | kept | | |
| Hit in dragon stance with charge stored (28.5 s) | **cleared** | | **0** | | |
| Hit during an uncharged loop (26.2 s, progress 5) | 0 | | kept (5) | | |

Established: flag 15 = dragon charge stored, flag 16 = whip charge stored, each on
Squigly's own entity and independent of the other; `0x63`/`0x64` are integer charge
progress 0–40 with `0x65` = 40 as the threshold; progress persists between stance
entries; the charged special clears its own flag and progress only.

User-reported (in game): Dragon is the punch stance and Whip the kick stance. A charge
is consumed by the charged move itself, so being counter-hit out of a charged move
loses it; an ordinary hit while holding a charge does not. This explains the 28.5 s
sample (charge and progress cleared) versus the 22.1 s one (kept). The trace shows
only the hit animation at 28.5 s, so the charged-move start was not captured.

Trace `squigly-run2` (211 samples, same mirror):

| Observation | Result |
| --- | --- |
| Punch charge: tag out, two assist calls (`Assist_Called`, `c.HP`), offscreen idle, tag in | kept (flag 15 = 1, `0x63` = 40) |
| Kick charge stored, then tag out and assist | kept (both charges stored) |
| Player-2 Squigly stores a punch charge while player 1 is idle | slot 3 flag 15 = 1; slot 0 unchanged (second mirror direction) |
| Player 2 tags out and back in with the charge | kept |
| Kick charged special, then punch charged special | each clears only its own flag and progress |
| Player 2 KO'd while charged | flag kept through `Death_Crumple` |
| First sample after the round change | both actors were new objects; the KO'd player 2 read flags 0, progress 0 (player 1 was already charging again, progress 17, no flag) |

The sample cannot tell a next round of the same match from a new match, since both
actors were recreated; either way, stored charges do not carry over.

Squigly's charges are therefore established for build 26588330 in both mirror
directions: flag 15 = punch (Dragon) charge, flag 16 = kick (Whip) charge.

## Black Dahlia: ammunition

**Archive.**

- Her own root `0x63` is split by `s.GunShot_*`, `s.SuperReload*`, `TagIn_Normal_Anim`
  and `Dizzy_End` with op30 against 10 and op5 against 10, 100, 1,000, 10,000,
  100,000 and 1,000,000, and is reassembled from `0x92` (op1 `0x92` → `0x63`).
- `Reload_Catch` [189] and `s.SuperReload_Catch` [238] read the **same ID through
  context `[e+0x2D4]`**, and update `[e+0x2E4]:0xA9` with op2 1 followed by op30 6.
- Child #54 `Handle_Reload` performs the same digit arithmetic on its own variables.
- The cosmetic children #35 (`FX_Ammo_Standard/Buck/Rail/Fire/Ice/Lightning`) and #36
  (shell FX) compare their own `0xA9` with 1–6. They are short-lived FX and are never
  owners.

**Hypothesis.** The magazine is a decimal-digit-packed float: one digit per loaded
round, with a bullet-type code 1–6, possibly with a count above 10^6.
"Next bullet is type X" would then be one digit of a packed number. A single `>=`/`<=`
pair on the whole value cannot isolate a low digit. That would rule out a native-only
predicate, unless runtime shows the "next" round in the most significant position or a
separately stored field. "Ammo count ≥ N" or "gun empty" may still be expressible as
ranges. Runtime values decide.

## Roster survey (archive leads only)

Leads come from the inventory: authored names matched per character, kind-0x20 flags
those moves set, and narrowly written variables. None of these is verified; each needs
its own runtime investigation.

| Character | Lead from data | Notes |
| --- | --- | --- |
| Annie | `s.StarPower` sets flag 14; child `StarPower_Manager`; own `0x63` written 22/100 and read 1,844 times | Possible mode flag. Manager child may hold the timer. |
| Umbrella | Children `Hunger_Manager_Loop`, `Hungern_Stand_Idle_Satiated/Starving`; `HungernRush_Ascend_Empty/Full/Overstuffed` | Hunger seems helper-owned: ownership is the hard case. |
| Ms. Fortune | `s.HK_Headless`, `s.HP_Headless_Assist`; no persistent headless variable found | Headless may be move-scoped only. Likely move triggers, not a resource. |
| Robo-Fortune | `DetMode_Explode_ForReal` sets flags 29 and 30 (tested 988 and 391 times); `c.HK_Until3Heads`; child `Head_*` | Detonation mode as a flag; head count may be helper-owned. |
| Peacock | `s.ItemDrop_FullCharge_*`; child `AveryTracker` | Charge appears move-scoped; Avery/George/Lenny are helpers. |
| Painwheel | `j.Fly` sets flags 33/34 (34 tested 510 times); `s.HatredInstall` sets 24; child `Hatred_Loop/End` | Flight state and Hatred install candidates. |
| Parasoul | `TearToss*` set flag 33 (tested 1,476 times; also common movement) | Egret/tear count unclear. |
| Eliza | `s.ServantSummon_L/M/H`; `Sekhmet_Vampire_Grab*` set flags 11/20 | Servants are helpers. |
| Fukua | `s.ShadowClone_*` set flags 5/17; child `Shadow_Clone_*` | Clones are helpers. |
| Big Band | `BrassKnuckles_*` set flag 11; `Horncrush_Charge_Effect` child; `Taunt_End` sets 25/68 | Possible taunt-boost flag. |
| Marie, Cerebella, Filia, Double | No resource-like authored names found by the survey keywords | Unverified; absence of a name is not absence of a mechanic. |

Recurring flags 0, 5, 12 and 13 appear for most characters in ordinary specials and
normals; they are generic movement or attack state, not resources.

## Runtime correlation plan (Phase 1, not yet run)

Run `read-character-resources.ps1` during one controlled script per resource; the maintainer
performs every in-game action. Each trace is kept in `build/resource-samples/`.

- **Valentine:** idle baseline → load each vial in turn → throw each loaded vial → the
  counter-super consume → DHC clear → reload after use; repeat with a second Valentine
  on the other team; tag out and back; new round and new match.
- **Squigly:** baseline → enter each stance briefly and fully → spend each charged
  special → get hit and blocked while charged → tag out and back → round and match reset;
  mirror on the other team.
- **Black Dahlia:** baseline → each reload button → super reload → fire until empty →
  mixed loads; record which digits change per shot; tag and assist; mirror.

For each resource the evidence must establish: storage (own entity versus a context
entity), value domain, meaning per value, transitions, resets, and counterexamples,
across both mirror directions, before Phase 2 (choosing semantics with the maintainer).

## Black Dahlia runtime evidence

Trace `dahlia-run1` (787 samples, mirror match in training, both Dahlias in slots 0 and 4,
user had already used the loading super on player 1). `0x63` on her own entity is the ammo
state; `[e+0x2D4]` was her own entity in every sample, so the context reads repeat it.

`0x63` is an integer stored as float32, read as `C*1000000 + D6 D5 D4 D3 D2 D1`:

| Part | Meaning in the trace |
| --- | --- |
| `C` (millions digit) | rounds left, 0-6: every shot lowers it by one (`6654321` -> `5165432` -> ... -> `654321`) |
| `D1..D6` | a six-chamber cylinder of type digits; each shot rotates it right by one (the rightmost digit moves to the front) |
| loading super (anim 237) | from `0`, one chamber per step, filled from the right: `1000001`, `2000021`, `3000421`, `4005421`, `5055421`, `6555421` |
| reload (anim 189) | count back to 6; default rounds are digit `1` (`6111111` after the first empty cylinder) |

Largest value seen is 6 655 421, below 2^24, so the float holds it exactly.
`0x92` only pulses powers of ten during the loading super and is not a resource.
Player 2 loaded and emptied independently of player 1 (second mirror direction).

What a native comparison can express (a float against a constant, no arithmetic):
- Rounds left: `C >= n` is `0x63 >= n*1000000`; `C == n` is `>= n*1000000 AND < (n+1)*1000000`.
- Loaded type of a chamber needs `mod 10` and is not expressible; this is the
  packed-field stop condition. Type digit meanings (beyond 1 = default) are unlabelled.

Trace `dahlia-run2` (1412 samples). The maintainer loaded, in order, regular, buckshot, laser,
fire, ice, electric (cylinder `654321`, first load in the rightmost digit), then fired six
shots; they came out in load order. Type digits, user-labelled:
1 = regular, 2 = buckshot, 3 = laser, 4 = fire, 5 = ice, 6 = electric.

- The next round is the rightmost digit of `0x63` (`0x63 mod 10`).
- Every gunshot move writes `0x63 mod 10` (opcode 30) to `0x98` when it starts, before the
  cylinder rotates; across the six shots `0x98` read 1, 2, 3, 4, 5, 6.
- `0x98` then keeps that value: it is the round fired last, not the next round. A reload
  left it at 6, and other moves (animations 106/107) overwrite it with 1-3, so it is
  only meaningful during a gunshot. `0xa8`/`0xb0` are scratch values reused per frame.
- No variable holding the next round between shots was found.

## Enabled providers (schema V8)

Implemented after the evidence above. Offline tests pass. In-game validation passed for every
resource value: each drove its rule's recolor and rule-linked line effects, and Black Dahlia
palettes save and reload (see the color-zero note in PAL-FORMAT). Catalog: `PalleteEditor/Data/CharacterResources.h`.

| Resource | Basis | Encoding |
| --- | --- | --- |
| `valentine/loaded-vial` | flags 23/24/25, one-hot, both mirrors | flag ≠ 0 (Filia shape) |
| `valentine/vial-count` | `0x63` integer 0-3, both mirrors | ≥ v, < v+1 |
| `squigly/punch-charge`, `squigly/kick-charge` | flags 15/16, both mirrors | flag ≠ 0 |
| `black-dahlia/rounds` | `0x63` millions digit, both mirrors | ≥ v·10⁶, < (v+1)·10⁶ |
| `umbrella/hunger` | `0x68` integer 1-4, live Training traces (needs in-game rule check and HUD names) | ≥ v, < v+1 |
| `black-dahlia/next-round` | `0x63 mod 10`, labels from the maintainer's load order | DLL-computed gate |

`black-dahlia/next-round` meets the packed-field stop condition for a native
comparison. At the maintainer's request it is computed instead by the DLL, using the
synchronized evaluator-entry observer already used by shared-phase moves: the gate is
written only when its value changes, into a node the DLL allocated, never into game
state, and the redirect table is not rewritten. The game's own gun display uses
separate per-chamber effect objects (child table 35, `FX_Ammo_*`) that are outside the
fighter-entity table; they were not needed.

Still open: Valentine's `DHC_Out_ClearLoadedPoisons` and the in-match next-round
reset; Black Dahlia's reload behaviour after mixed loads; and the remaining in-game
checks (visible rule and rule-linked line effect per resource, mirrors,
tag and assist, fresh round and match, save/load/Auto-load, palette switch, device
reset, legacy files).

## Umbrella: Hunger and the Hungern shaders (research in progress)

Requested together: a rule condition on Umbrella's Hunger, and a fix for palette
overlays hiding the shaders the game itself puts on Hungern. Nothing is enabled yet.

**Archive leads.** Children `Hunger_Manager_Loop` and `Hungern_Stand_Idle_Satiated/Starving`;
root moves `HungernRush_Ascend_Empty/Full/Overstuffed` and `j.HP_Overstuffed_Loop`. The
names suggest at least empty (starving), full (satiated) and overstuffed states.
The variable or flag that holds Hunger, and whether it lives on her own entity or on a
helper, is unknown (**Hypothesis:** helper-owned, reached through a context pointer).

**Replay leads (2026-12-10, recorded rounds, own entity).** During Hungern Rush
(animations 209–217) var `0x36` went 1.5 → 0.5 → 1.5 and var `0x7A` 0 → −10 → 0 at
each of four events; `0x6F`/`0x70`/`0x71` pulsed 0 → 4 → 0; flag 69 was set for a
while after. Feeding Time only moved the generic super pulses (`0x47`, `0x48`, `0x86`).
`0x36` is the strongest Hunger candidate but is unconfirmed: its 1.5 baseline and the
drop could equally be a move state. The sampler scan starts at `0x30` to include it.

**Live Training traces (2026-12-12, combined test DLL).** `0x36` is not Hunger: it
sits at 1.5 and dips only during Hungern Rush and tag-in. Variable `0x68` on her own
entity is a small integer 1–4 that holds for seconds, steps up on her feeding moves
and drains one step every few seconds (match 4: 3,2,3,4,3,2,…,3,4,3,2,1,3,4). `0x65`
moves in lockstep as a per-level parameter. No helper was reached through her context
pointers. `0x68` is enabled as `umbrella/hunger`, states 1 (emptiest) to 4 (fullest), matching the four Hunger states the maintainer describes;
the in-game names of the states are not matched yet.

Native overlay records of Color 1 without an editor overlay: `umbrella_veins` on band 25
(head `01-01-00-00`) and `umbrella_crack` on band 25 (head `00-01-3F-00`). On Color 2 the
heads read `00-01-01-00` and `00-01-FF-3F`. **Hypothesis:** the game rewrites the record
heads at run time to show the Hunger shader (byte 0 enables, bytes 2–3 intensity),
which the editor's replacement vector does not contain. The maintainer confirmed in
game that a Space palette overlay hides the Ravenous Veins.

**Overlay capture (2026-12-12, Color 1 against Filia, Space palette applied mid-match).**
The Hunger meter is `0x6A` (0–1000); state `0x68` is 4 near 0, 3 from about 223 to 777,
2 from about 778 to 999 and 1 at the 1000 cap, at every one of 16 transitions. The live
vector holds two records, veins then crack (heads `00-01-FF-FF`). The game sets byte 0
to 1 on veins in state 2 and on crack in state 1, and 0 otherwise. When the editor's
overlay was applied, the header moved to a new one-record vector (the Space record), the
game wrote nothing further, and the orphaned native records never changed again: the
game writes through the live vector only.

**Fix.** `OverlayEditor::Apply` now keeps Umbrella's `umbrella_veins` and `umbrella_crack`
native records at the front of the vector it installs, in their native order, with the
enable bytes last written by the game, then adds the palette's own record. Removing the
overlay carries the enable bytes back to the native records before restoring them.
Two-texture overlays are unchanged: their substituted shader picks textures per band.
Training (2026-12-12): the Hunger-state rule followed all four states, and veins and
crack showed with a Space overlay applied. While either was enabled, its texture also
covered the Space bands (single texture binding).

**Bleed fix.** With `overlay-shader/prototype.bin` installed, the DLL now identifies
Umbrella's draw once per installed vector, with the marker procedure of two-texture
overlays (staged vectors leave the Hunger records out so an enabled one cannot mask the
marker), then puts the full vector back. While the game enables veins or crack, the
draw is substituted: the palette texture stays on its bands and the enabled Hunger
texture goes on that record's bands with its native tint. Otherwise the draw is
untouched. The draw is matched by feature texture and palette colors, because the game
binds the enabled Hunger texture's own object. Open: the enable bytes in the restored
vector are the ones copied before staging, until the game next writes them.

Training 2026-12-12 (87788d1): identification never saw her draw and restarted every
7 s, staging a vector without the Hunger records for 6 s each time. The test palette's
Hunger rules recolor half her groups through color links, so the stored colors never
matched. Identification now ignores rows of linked bands, waits until her palette has
been seen in a draw, and stops after four failures.

**Two-texture probe on Umbrella (validation build, state 2, Space on bands 2/3/40).**
All of her draws share one sprite, palette, feature and overlay texture, so Hungern is
not a separate draw. Six lit draws per frame (shader `4f2d54bdda78e7fd`, c29 = 39/255,
the veins tint); nine unlit trail draws (`f2ea7116985d8e29`) are not substituted. The
timed preview (veins captured first, Space second on 2/3/40) replaced 2,117 draws and the
maintainer saw veins on Hungern and Space on her body at the same time, while Hunger
stayed in state 2. The effective Hunger tint is therefore read from c29 of the native
draw on first use instead of the record.

**Code: why a palette overlay hides the Hungern shader.** A palette overlay is installed
by `OverlayEditor::Apply`, which writes a new header over the palette number's native
overlay vector (`[palette+0x14]+12*index`). The new vector holds only the editor's
records, so every native record of that palette, including any Umbrella's palettes
carry for Hungern, stops being read until the overlay is removed. The Chowder
catalog's `umbrella_veins` (Ravenous Veins), `umbrella_crack` and `umbrellawater`
come from Umbrella's palettes, which makes them the likely Hungern records.

**Constraint on any fix.** The character draw binds one Chowder texture for all
records (see MULTIPLE-OVERLAYS: two records on disjoint bands both showed the first
record's texture). Simply keeping the native records next to the editor's would make
the two textures compete for that binding while both are active. The fix depends on
facts the runtime trace must supply first:

1. How many native records Umbrella's palettes carry, their textures and bands, and
   whether they are always present or change with Hunger.
2. Whether the records carry a native condition (bytes `+84..+95` are zeroed by the
   editor's record builder and are recorded raw for this reason).
3. Whether Hungern's bands are separate from her own, so a palette overlay can keep
   off them.

Candidate fixes, chosen after the trace: (a) keep conditional native records and
order them so the Hunger texture wins only while active; (b) keep the native records
and refuse editor bands that overlap Hungern's; (c) if both textures must show at
once, route the Hunger record through the existing two-texture draw substitution.

**Trace procedure.** `scripts/read-character-resources.ps1 -Character Umbrella -Seconds 60`
scans kind-1 variables `0x30`–`0xBF` on her entity and on every non-self context
pointer, records each context's animation and flag words, and records her current
palette's native overlay records. In Training, with no palette overlay applied:
idle baseline; feed Hungern until full, then overstuffed; let Hunger drain to empty
(starving); tag out and in; one run in each mirror direction. A second run with a
palette overlay applied shows what the override removes. Running
`scripts/investigate-foit-resources.py GAME OUT --all` alongside gives the variables
`Hunger_Manager_Loop` writes, to cross-check the scan.
