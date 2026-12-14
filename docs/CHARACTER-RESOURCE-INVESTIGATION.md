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
| `scripts/read-character-resources.ps1 -Character NAME -Seconds N [-Scan] [-GamePath EXE]` | Read-only runtime sampler (Squigly, BlackDahlia, Valentine, Annie, Painwheel, MsFortune, RoboFortune, BigBand, Cerebella, Peacock, Parasoul, Eliza, Marie; Beowulf as control). `-Scan` records every own variable `0x34`–`0xB0` instead of the candidate list. Opens the game copy given by `-GamePath` (or `SGPE_GAME_PATH`, or the only running game) with read access only and writes nothing to it. |
| `scripts/find-taunt-leads.py INVENTORY [character ...]` | Offline: from the inventory above, every flag and own variable that a taunt animation (or taunt child table) writes, with the other moves that read or clear it. Prints a short report and writes `taunt-leads.json` beside the inventory. |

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

## Air dash remaining

The roster scan with `scripts/investigate-foit-resources.py` against the
ReplayLab runner archives found root kind-1 variable `0x7D` (fighter + `0x1F4`)
written by both `AirDash_ForReal` and `AirBackdash_ForReal` for Filia,
Peacock, Ms. Fortune, Valentine, Eliza, Robo-Fortune and Annie. Valentine
also spends it in `AirDash_FromGroundBackDash`. Jump starts refresh the
counter. Several other fighters initialize the slot to one without those
dash writes, so the initial value alone cannot establish support.

Robo-Fortune requires Det Mode (flag 29) for either state. Outside
Det Mode her ordinary double jump does not qualify as an air dash.

Resources → Air dash remaining reads zero as Spent and one as Unspent.
The rule follows the counter through animation changes and any special
move resets. It ignores the air jump counter (`0x7C`) and dash lockout
(`0x80`). See the Training observations below.

## Double jump remaining

Resources → Double jump remaining reads the fighter's kind-1 slot
`0x7C` (+`0x1F0`). Zero means Spent and one means Unspent. This tracks
the resource through animation changes. A move that consumes or restores
the resource can also change the condition.

The ReplayLab runner archive scan found `DoubleJump_ForReal` writes and
an initial count of one for Cerebella, Peacock, Ms. Fortune, Valentine,
Double, Squigly, Big Band, Fukua, Robo-Fortune and Marie. Some other
fighters retain the script with a zero initial count. Umbrella and
Black Dahlia have a nonzero initial count but lack that spend path.
Robo-Fortune requires Det Mode flag 29 clear for both states.

### Training observations, 2026-12-13

In the isolated runner, palettes 1 and 2 used alternate groups for jump
(green unspent, magenta spent) and dash (cyan unspent, red spent).
Peacock had 84 redirects per palette. The read-only trace saw all four
counter pairs. Animations 108 and 113 spent dash alone, 68 spent jump
alone, and fresh jump starts restored both. The tester confirmed the
colors followed the air actions.

The first Robo-Fortune run showed the correct counters but zero redirects.
Checking the current mode as a prerequisite for loading prevented the
two resources from coexisting. The corrected provider validates the
sample even when inactive and leaves the mode check to the condition.
Both palettes then had 108 redirects each, 27 per predicate. Reading the
installed nodes confirmed flag 29 equal to zero before both jump bounds
and unequal to zero before both dash bounds.

On the same installed table, animation 71 spent jump, 195 set flag 29,
63 refreshed both counters, 101 and 99 spent dash on separate jumps,
199 cleared flag 29, and 71 and 72 spent jump again. The mirror stayed
outside Det Mode. The tester confirmed the corrected Robo-Fortune
colors through the mode changes. Other fighters retain archive and
automated test coverage only.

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
| `umbrella/hunger` | `0x68` integer 1-4, live Training traces; rule, save, reload and Auto-load checked in game (state names pending) | ≥ v, < v+1 |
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

## Install supers

Requested: a rule that is active while a character's install super lasts. Installs
outlive their activation move, so whole-move triggers cannot express them; they need a
persistent state, like the resources above.

| Character | Install | Archive lead | Catalog entry |
| --- | --- | --- | --- |
| Annie | Star Power | `s.StarPower` sets flag 14; `s.StarPowerDeactivate`/`j.StarPowerDeactivate` exist; child `StarPower_Manager` | `annie/star-power`, own `0x8F` = 64 (flag 25 is cleared by `s/j.StarCancel` mid-install) |
| Painwheel | Hatred Install | `s.HatredInstall` sets flag 24; child `Hatred_Loop/End` | `painwheel/hatred-install`, flag 25 ≠ 0 (runtime, below) |
| Robo-Fortune | Lvl 3 Det Mode | `DetMode_Explode_ForReal` sets flags 29/30 (value not decoded); `s.DetMode_Recharge_L/M/H` | `robofortune/det-mode`, flag 29 ≠ 0 (runtime, below) |

**Hypothesis.** The activation move sets the flag on the fighter's own entity and it
stays set until the install ends (timer, deactivate move, or being hit out of it). Flags
0, 5, 12 and 13 are generic for most characters, so a candidate must be shown
not to toggle during ordinary moves. The entries ship
in a draft change so that the in-game readout (Transformation rules shows
"Star Power: Available: … is Active/none") can be used as a second check.

### Annie runtime evidence (test-pass recorder, 2026-12-10)

Steps A2/A3, Annie's own entity, per-tick deltas at about 30 Hz.

| Observation | Flag 14 | Flag 25 | `0x63` |
| --- | --- | --- | --- |
| Baseline | 0 | 0 | 0 |
| `s.StarPower` (animation 237) starts | 1, clears about 2.5 s later | 0 | 0 |
| About 1.4 s after activation | | 1 (one tick after `0x63`) | 100 |
| During the install | 0 | 1 | counts down about 2.86/s (about 35 s) |
| `s.StarPowerDeactivate` (animation 238) | | 0 on the same tick `0x63` reaches 0 | 0 |
| Player-2 Annie (slot 3), idle | unchanged | unchanged | unchanged |
| Step A4: player-2 Annie activates, timer runs out | on 20.4–22.8 s | on 21.9–57.9 s (about 36 s) | 100 at 21.9 s, 0 at 57.9 s |
| Step A4: player-1 Annie, idle after an earlier install | **stuck on** for the whole step | 0 | 0 |

Flag 14 starts with the activation move and can stay set after the install ends, so it
is not usable; the install is flag 25, with `0x63` as its timer, in both mirror directions.
Bit 26 of the same word toggles every frame and is unrelated. Also held through the
install: `0x8F` = 64, `0x9A`/`0x9B`/`0x9C` = 253/143/61 (likely a tint colour), `0xAC` = 1.
Not yet captured: tag out during the install.

### Painwheel runtime evidence (test-pass recorder step A5)

Player-1 Painwheel, two installs, each starting with animation 231.

- Flag 24 (the archive lead) was never set.
- Flag 25 was on 13.3–27.1 s and 34.6–51.3 s, one span per install. During the second
  install the maintainer tagged out and back in; flag 25 held until the install ended.
- Own `0x8F` goes 0 → 64 at activation and back to 0 at each end, exactly as for Annie
  in step A4. Flag 25 with `0x8F` = 64 looks like a shared "install active" marker.
- `0x4C` is nonzero only during installs but not constant; `0x63` is unrelated here.
  Flag 78 was on 25.9–27.1 s, just before the first end (likely the end animation).
- Step A6 (player-2 Painwheel only, slot 4) matches: flag 25 on 8.2–21.9 s and 27.2–39.9 s,
  animation 231 at each start, `0x8F` 0 → 64 → 0; player 1's Painwheel unchanged.

### Robo-Fortune runtime evidence (test-pass recorder, end of A6 and A7)

Player-1 Robo-Fortune (slot 2).

- Det Mode starts during animation 195: flag 29 sets, own `0x8F` 0 → 64, `0x4C` 0 → 2,
  `0x4B` 0 → 2.02.
- It stays on through the start of A7 (flag 29, `0x8F` = 64, `0x6A` = 4). Flag 30 sets at
  1.7 s; at 1.8 s flags 29 and 30 clear together and `0x8F` returns to 0. Animations
  199 → 200 → 201 (1.8–3.8 s) are the explosion.
- After it: `0x3B` 0 → 2 → 3, `0x3E` 1 → 2, `0xB0` 15225 → 360 → 0, `0x6A` 3 → 2.
- Player-2 Robo-Fortune (slot 5) unchanged.

Det Mode is flag 29 for its whole duration; flag 30 is a one-tick detonation marker, and
flag 25 is not involved. `0x8F` = 64 is common to all three installs. Not captured: Det
Mode ending without a detonation, a tag out during it, and the player-2 direction.

### In-game validation (2026-12-12)

Training, build 26588330, DLL built from a branch containing these entries. Each rule
recolored for the whole install: Star Power until its timer ran out, Hatred Install for its
full duration, and Det Mode until it ended without a detonation.

**Sampler runs** (`read-character-resources.ps1` now accepts `Annie`, `Painwheel` and
`RoboFortune`; flag words cover bits 0–127):

1. Idle baseline, then normals and specials without the install: candidate bit stays 0.
2. Activate the install: the bit goes to 1 when the install starts.
3. Keep acting (normals, specials, getting hit, blocking) during the install: bit stays 1.
4. End it each available way (timer runs out; Annie's deactivate; KO; tag out if allowed):
   the bit returns to 0 at the end and not earlier.
5. Mirror match, player 2 activates alone: only that fighter's bit changes.

Keep an entry only while runs 1–5 match; otherwise correct the
bit in `PalleteEditor/Data/CharacterResources.h` from the trace.
## Requested states without archive leads (awaiting captures)

Requested: rules for Ms. Fortune headless, Beowulf without his chair, Robo-Fortune's head
drone count and Black Dahlia's empower. The move catalog only shows move-scoped names
(`s.HK_Headless`, `c.HK_NoChair`/`s.Pick_Up_Chair`/`s.Chair_Recall`, `c.HK_Until3Heads`,
`s.Empower`/`Empower_Success`/`s.HP_Empowered`); the persistent state behind each is not
decoded from the archive. Headless and chairless now have candidate entries from replay
correlation (below); empower and head drones have none.

| Request | Leads | Ownership risk |
| --- | --- | --- |
| Ms. Fortune headless | `s.HK_Headless`, `c.HP_Headless_Assist`; the survey found no persistent variable | The head is a helper; the fighter may still keep a flag |
| Beowulf chairless | `c.HK_NoChair*`, `j.HP_NoChair*`, `s.ChairToss_*`, `s.Chair_Recall*`, `s.Pick_Up_Chair*` | The chair is a child entity with its own variables (its `0x64` is not Hype) |
| Robo-Fortune head drones | `c.HK_Until3Heads*`; child `Head_*` | Heads are helpers; the cap of 3 suggests a counter on the fighter |
| Black Dahlia empower | `s.Empower`, `Empower_Success`, `s.HP/c.HP_Empowered`, `s.ThrowEmpowered` | Choosing the empowered variant suggests a fighter flag or variable |

**Sampler runs** (`read-character-resources.ps1 -Scan`, flag words bits 0–127 and own
variables `0x34`–`0xB0`), each 20–40 seconds in Training, mirror match:

1. Ms. Fortune: idle, lose the head (`s.HK_Headless` throw), act headless, pick it back up;
   then player 2 alone.
2. Beowulf: idle with chair, throw the chair, act chairless, pick it up; throw again, recall;
   then player 2 alone.
3. Robo-Fortune: idle, place heads one at a time up to 3, let them detonate or expire;
   then player 2 alone.
4. Black Dahlia: idle, empower, use an empowered move, empower again and wait; then player 2.

**Replayed-round leads** (combined test pass, replay log correlation, Dec 2026). These are
correlations, not controlled captures:

| Request | Lead | Alignment | Catalog |
| --- | --- | --- | --- |
| Ms. Fortune headless | flag 20 sets and `0x8B` goes 0 → 1 at the head spike (anim 167) | 100% at the spike; pick-up/recall never occurred in the logs | `ms-fortune/headless`, flag 20 ≠ 0 (candidate) |
| Beowulf chairless | flag 21 sets at each toss (191–198), clears at recall | 78%; `0x8B` toggles -1/0 around pick-ups (56%) | `beowulf/chairless`, flag 21 ≠ 0 (candidate) |
| Black Dahlia empower | during 205–208: `0x6F` 0 → 1 → 2 → 0, `0x72` → 3, flag 21 on about 1.3 s | See live traces below | see below |
| Robo-Fortune heads | none | | see live traces below |

`0x47`/`0x48` pulse during every super for every character and `0x86` latches after the
first super: these are generic, not resources. The scan captures above must still show
flag 20 and flag 21 clearing at the pick-up/recall and staying put through hits, tags and
assists before the candidates are promoted.

**Live Training traces** (combined test DLL, Dec 12 2026):

| Request | Finding | Catalog |
| --- | --- | --- |
| Robo-Fortune heads | `0x6A` = heads available: starts at 4, -1 per Launch Headrone (anim 125), refills over time; 20 of 24 changes at launches. Flag 23 pulses per launch; flag 32 holds about 10 s after launches | `robo-fortune/heads`, Count `0x6A` 0–4 (candidate) |
| Ms. Fortune headless | flag 20 sets at head-off (anim 467) and clears on tag-in (anim 466); toggles briefly during anims 160/163/164. `0x8B` is a 0.6 s pulse | kept as candidate; may mean "head away" rather than headless |
| Beowulf chairless | flag 21 sets about 2.5 s after a toss and clears on anim 197 (recall); `0x8B` also flips around unrelated anims | kept as candidate |
| Black Dahlia empower | flag 21 sets at Empower (anim 207) and stays to the end of the trace; `0x6F`/`0x72` are move scratch | `black-dahlia/empowered`, flag 21 ≠ 0 (candidate) |

**In-game rule checks (Dec 12 2026):** `robo-fortune/heads` and `black-dahlia/empowered`
pass. `ms-fortune/headless` on flag 20 **failed**: the flag is 0 only during the recall
(anims 160–162) and at tag-in, and 1 with the head both off and on. A 10 ms trace of six
throws shows `0x8B` = 1 from the throw (anim 164) to the reattach (anim 163) and 0 otherwise
(`0x6C` -60/44 and `0xB0` 4/1 flip at the same points); the entry now reads `0x8B` as a
0/1 count, awaiting a recheck. `beowulf/chairless` on flag 21 failed (turns on after the
throw but does not follow the chair): it sets on a later move and clears at the next
throw. The Beowulf trace (12 throws, two fighters) shows own `0x8B` = -1 from the throw
frame until the catch (anim 185) or the end of a recall (anim 21 after 188), 0 otherwise.
The entry now reads `0x8B` with scale -1 (value 1 = sample -1), awaiting a recheck. Ms.
Fortune uses the same variable with the opposite sign, so it is likely a shared
"item away" slot.

**Recheck (Dec 12 2026): both pass.** Ms. Fortune `0x8B` = 1 at the throw (anims 164, 167,
once 345) and 0 at the reattach, which is anim **161** every time (not 163). It holds through
a tag out and back in, and once went to 1 at tag-in (anim 467) and stayed. Beowulf `0x8B` =
-1 at the throw (anim 197) and 0 at the catch (185) or after a recall (188), on both slots.
All four requested states are now validated in game.

Still to observe: when Dahlia's flag 21 clears, whether Ms. Fortune's flag 20 clears on
a head pick-up, and a 0-heads reading for Robo-Fortune.

A candidate is a flag bit or integer variable that changes exactly at those moments and
nowhere else. If a state lives only on a helper outside the six-slot table, the sampler
cannot see it and the request stops at the ownership condition, as Umbrella's Hunger did.

## Parasoul: tears (Misc section)

**Replay-log leads** (combined test pass, `scripts/test-pass/analyze-replay-logs.py`;
entity = `root+0x1D4+4*slot`, variable = float at `entity+4*id`): Tear Toss
(animations 186-209) moved Parasoul's own kind-1 `0x63` and `0x64` 0 → 1; Napalm
Pillar (Quake, 183-185) flipped `0xFD`/`0xFE` on tear helpers reached through the
context pointers `+0x2D4…+0x2E4`. `0x47`/`0x48` and `0x86` are generic super markers.

**Live Training capture** (one match, Parasoul in slot 1, 30+ tears tossed, some left to
expire, the rest detonated with Napalm Pillar):

- `0x63` rises by one per tear tossed and **never drops**, on expiry or detonation
  (1 → 31 in 27 s, later 32 → 37). It is a running toss counter, not tears on screen.
  Whether it resets per round is unknown.
- `0x64` cycles 1 … 6 and wraps to 0 when `0x63` is a multiple of 7: a tear slot
  index (ring of 7), not a count.
- `0x8E` pulses (78, 48, 140, −25) around animations 132, 136 and 476; unrelated.
- The helpers' `0xFD`/`0xFE` did not change through any context pointer in this match.

**Conclusion.** No variable on Parasoul's entity holds the number of tears on screen,
so no native predicate can express it.

**Enabled (Misc trigger type):**

| Condition | Basis | Encoding |
| --- | --- | --- |
| Tears on screen 0-5 (`parasoul/tears-on-screen`) | live tear count from the entity pool | DLL-computed gate (`ComputedHelperCount`) |
| Tear detonation (Napalm Pillar) | `parasoul/quake` move | whole-move predicate |

Tears set off another way (for example by a Tear Shot) are not covered.

The "Misc" trigger type is a display group: misc resources (`misc=true` in
`CharacterResources.h`) save as ordinary `character-resource` predicates and
move-backed entries (`MiscConditions.h`) as `character-move` predicates, so files stay
readable by 1.2.x.

**Sampler:** `read-character-resources.ps1 -Character Parasoul` reads own `0x63`,
`0x64`, `0x8E` and `0xFD`/`0xFE` through every context pointer.

**Next for a tear count:** find where live tear helpers are listed (for example a
per-owner helper list, or a global object list filtered by owner `+0x330` and the
tear animation), then count them at the evaluator entry and write a gate.
`scripts/find-owned-objects.ps1 -Character Parasoul -Seconds 60` is the first step: a
read-only scan of committed memory for objects whose first dword points into the game
image (a vtable) and whose `+0x330` holds Parasoul's actor, grouped by vtable, with
each object's animation. A group whose count follows the tears on screen is the tear
helper class.

**Helper search results (unattended replays of rounds 0335, 0342 and 0220):**

- The default scan (image vtable, `+0x330` = actor) found nothing for Parasoul.
- The helpers reached through `entity+0x2E0` that flipped `0xFD`/`0xFE` sit at
  multiples of `0x3EC` in one pool shared with Peacock's items. Their first dword is 0,
  and their `+0x330` never holds any actor: it retargets every 1-3 s to shared pointers.
  So `+0x330` is not an owner field on these helpers.
- `-AnyHeader` scans of round 0220 (11 tosses, a Trigger, a Pillar) show 1-3 objects
  with animation 1 or 2 near Parasoul's entity after her first toss. They stay to the
  end of the round and do not drop when tears expire or detonate. Bursts of 9-25
  animation-0 objects about every 11 s do not line up with her moves.

No candidate tracks the tears on screen. The next step would be static: find the code
that spawns and retires a Tear Toss helper and read where it records the owner or a
live count.

**FOIT tear tables** (`investigate-foit-resources.py parasoul`): #33 tossed tear,
#34 settable tear (SpawnBranch, Air/GroundSet, PreIgnite, Ignite, Dissolve), #32 Tear
Shot, #25 explode/expire, #66/#67 flames. #34's StartState writes through `[e+0x2D4]`
(the owner's fighter entity): owner `0x63 += 1`, own `0x7C = owner 0x63 + 2`, owner
`0x64 = (0x64 + 1) mod 7`, own `0x86` = that ring slot. Air/GroundSet compare the owner's
`0x63` with their own `0x7C`: the oldest tear retires as newer ones are spawned. The game
keeps no live count.

**Live tears** (owner scan, replay of round 0220): tears live in the entity pool, a run of
40 slots of `0x3EC` whose first six slots are the fighters. Each live tear has `+0x2D4`
= Parasoul's entity, `0x7C` = her `0x63` + 2 at spawn and `0x86` = (that − 1) mod 7.
At most three were live together, each for 2-4 s, and the count fell to 0 after her
Trigger and Pillar. Retired tears leave the pool; identical frozen copies outside it
(probably rollback snapshots) are never read.

**Counting** (`PalleteEditor/Data/HelperCount.h`, `CountOwnedHelpers`): at the evaluator
entry the DLL takes the lowest of the six fighter entities as the pool base, checks every
fighter sits on the `0x3EC` stride inside 40 slots, and counts slots whose `+0x2D4` is
the owner and whose `0x7C`/`0x86` agree with the owner's current `0x63` within the
7-slot ring. Anything outside that layout reports unavailable and closes the gates. The
walk is 40 slots of three reads, only for fighters with a tear-count rule.

A tossed tear counts once it lands (table #34); tears in flight (#33) are not counted.

**Dormant tears** (Training probe, 20 ms ticks): a tear that has gone off is not wiped.
It stays in its slot about 20 s, owned and with `0x7C`/`0x86` intact, until the pool reuses
the slot, so the first build kept counting it. At ignition `+0x9C` goes 6 → 8 (AirIgnite)
and `+0x298` goes 1 → 0; 0.33 s later its per-frame counter (`+0x33C`) and position freeze.
A second probe found another end: when Parasoul is hit, her tears vanish by going to
animation 7 with `+0x298` still 1, then sit dormant until reused. A slot now counts
only while `+0x298` is nonzero and the animation is in a whitelist of live states
(2-6 and 9-12: set and pre-ignite on both paths; 5 is inferred), so an unseen end path
drops the count early rather than leaving it stale. Training (Dec 12) passed tosses,
expiry, ground tears, Trigger and Pillar; the hit case is in the next check.

**In-game checks:** the Tears on screen readout and a rule per value while tossing 1, 2
and 3 tears, letting them expire, Trigger, Pillar and Tear Shot; mirror Parasoul; tag;
new round. Confirm the pool base and size hold in Training and online-style matches.

## Peacock: Item Drop charge level

Item Drop (Shadow of Impending Doom, 214P) puts a shadow on the ground; the item falls
when the punch button is released. Mizuumi: the level rises while held (one "!" per level
on the shadow), level 3 at most; a hit on Peacock removes the shadow without a drop.

**What did not work.** 572 ReplayLab captures with Peacock hold 4,387 Item Drops, all
L/M/H (170-172) → `_Normal` (173) → `_ForReal` (178); the `_FullCharge` animations
(174-177) never run, since they belong to the two-punch custom assist that charges to
level 3. A 10 ms Training capture of holds of about 0, 2 and 5 s found no level on
Peacock's own entity or on helpers reached through her context pointers.

**Pool probe** (Training, Dec 12 2026, 10 ms; holds: tap, ~2 s, ~5 s LP, ~5 s MP). About 9
frames into each summon, three pool slots get `+0x2D4` = Peacock's entity:

| Object | Behaviour |
| --- | --- |
| Marker | anim 0; own `0xB0` 0 → 1 after 10 frames |
| Charge object | anim 1 with own `0x96` = 1 for the whole hold; on release anim 4, `0x96` → 0 |
| Falling item | spawns on release; anims 10/11 (level 1), 19-21 (level 2), 46-49 (level 3) |

Charge object, frames after the summon starts: own `0xAC` = stored level, 0 → 1 at about
77 and 1 → 2 at about 181; a full charge releases itself at about 211. Own `0xB0` ramps
0 → 1.004 over the hold; `0xAE` counts 10 → 0 after each level-up. Slots are never
cleared: all three stay owned and unchanged until the pool reuses them, so only a slot
still in anim 1 with `0x96` = 1 is the held item.

**Enabled:** `peacock/item-drop-level` (Not holding, Level 1-3), `ComputedHelperCount`
with a held-charge reader (`HelperCount.h`, `PeacockItemCharge`): the DLL walks the pool
for Peacock's holding charge object and reports stored level + 1, or 0. Training check
(Dec 12 2026, Peacock mirror, one color per value): tap, ~2 s and ~5 s holds stepped
through the levels and returned to Not holding at the drop; a hit during a hold returned
to Not holding; the dummy Peacock stayed independent. The two-punch assist is unchecked.

**Tool:** `scripts/find-charge-fields.py MATCH CHARACTER` ranks level, timer and flag
candidates in a `log-matches.ps1` match file.

## Lingering taunt effects (awaiting archive leads and captures)

Requested: a rule that is active while a character's taunt effect lasts after the taunt
animation ends, not only during the taunt (the whole-move Taunt trigger already covers the
animation). Known lingering effects in 2nd Encore (community documentation, not verified
here):

| Character | Effect after a completed taunt | Expected end |
| --- | --- | --- |
| Big Band | Extra hits on Level 1 Blockbusters | Next Level 1 Blockbuster |
| Robo-Fortune | Headrone Salvo fires twice the missiles | Next Headrone Salvo |
| Squigly | Shun Goku Satsu becomes available | Use of the super (to check) |
| Cerebella | Higher cat chance on the next Lock n' Load | Next Lock n' Load |
| Peacock | Next full Shadow of Impending Doom drops a Tenrai Ha | Next full Lvl 3 item |
| Parasoul | Next Egret Call line changes | Next Egret Call |
| Eliza | Lets her DHC into Bite (maintainer; the community page says Sekhmet boost / Lady of Slaughter heal) | Next DHC into Bite |
| Marie | Changes her bunny (maintainer, Dec 2026) | To check |

Not lingering, so out of scope: Annie (counter stance during the taunt), Ms. Fortune and
Valentine (heal on completion), Double and Fukua (give the opponent meter), Filia and
Painwheel (a hit). Beowulf's taunt raises Hype, which already has a resource trigger.
Marie's taunt changes her bunny (maintainer). Black Dahlia and Umbrella are not covered by
the source; the archive step below checks them too.

**Archive leads** (`find-taunt-leads.py`, run on the maintainer's copy of build 26588330,
Dec 2026). "Other tables" counts reads of the same ID from a child table or another context.

| Character | Written by the taunt | Read elsewhere | Assessment |
| --- | --- | --- | --- |
| Peacock | own `0x63` = 1/0 in `s.Taunt` | `s.ItemDrop_ForReal` (root, kind 0x91) and one child state | Strong: the taunt writes it, the dropped item reads it. **Entry added; passed in Training.** |
| Big Band | flags 68 and 25 in `Taunt_End` | `s.Horncrush`, `j.Timpani(_End)` | Flag 25 confirmed by the scan below; flag 68 never set. |
| Cerebella | flag 25 in `s.Taunt` | 2 root reads, 1 write | Possible. |
| Robo-Fortune | flag 20 in `s.Taunt` | no root reader; two child states | Flag 20 confirmed by the scan below. |
| Parasoul | flags 21 and 30 in `s.Taunt` | 21: `j.MK_Float(_Loop)`; 30: one intro child | Not the Egret Call effect. |
| Squigly | flag 30 in `s.Taunt` | 756 reads | Generic state. |
| Eliza | flag 23, `0xA9` in `s.Taunt` | 218 / 115 reads | Generic state. |
| Marie | flag 16 in `Taunt_End`; own `0x9A`–`0x9D` in `s.Taunt` | none in root | Bunny buff per the maintainer; capture decides. |
| Black Dahlia, Umbrella | taunt-only writes | none | No known lingering effect; dropped. |

IDs `0x38`, `0x3A`–`0x3D`, `0x84`, `0x85`, `0x9E`–`0xA0`, `0xA8` and `0xAA` appear in nearly
every taunt and are generic.

The Peacock entry `peacock/taunt-tenrai-ha` (own `0x63`, Count, 0 = Not ready, 1 = Ready)
passed in Training (2026-12-12, combined test pass, P1 on palette 1): off at idle; stays
off when the taunt is interrupted by a hit; on after a completed taunt; held through
normals, specials, blocking and hits; off once the fully charged item drops. The readout
shows "Taunt buff (Tenrai Ha): Ready/Not ready". Not yet run: player 2 alone in a mirror.

**Big Band runtime evidence** (`-Scan`, Training mirror, 2026-12-12). Root flag 25 is the
buff: after a completed taunt (`s.Taunt` 200 → `Taunt_Loop` 201 → `Taunt_End` 202) it goes
0 → 1 when he returns to stand, holds through normals, jumps and blocking, and goes 1 → 0
exactly when `Horncrush_TubaTubaTuba` (207) starts. Player 2's own flag 25 rose on its own
taunt and held through hits while player 1's did not move. Flag 68 never appeared. Own `0x98`
is noisy and `0x85` moves only at the end of Horncrush. Entry `bigband/taunt-blockbuster`
(flag 25) added; the rule passed in Training on 2026-12-13 (idle, taunt hit out, completed
taunt, normals and block, Level 1 Blockbuster, player 2 alone).

**Robo-Fortune runtime evidence** (`-Scan`, Training, 2026-12-12). Root flag 20 is the buff:
0 at idle and walking; stayed 0 through two taunts hit out (`s.Taunt` 212 → hit 234–237); set
after a completed taunt; held through normals; cleared when Headrone Salvo (175) starts, and a
second Salvo ran with it at 0. Own `0x6A` (head count) and flag 23 cycle with the heads and are
not the buff. Entry `robofortune/taunt-salvo` (flag 20) added; the rule passed in Training on 2026-12-13,
including player 2 alone.

**Hypothesis.** A completed taunt sets a flag (or variable) on the fighter's own entity;
the move it changes reads it and clears it. If so, each effect becomes a one-value Flag
entry in `PalleteEditor/Data/CharacterResources.h` (like the install supers), with no new
runtime code. An effect stored on a helper, or only as a counter the fighter never
clears, stops at the ownership or meaning check instead.

**Step 1, offline archive leads** (no game process needed):

```
python scripts/investigate-foit-resources.py GAME build/foit-inventory bigband robofortune squigly cerebella peacock parasoul eliza marie blackdahlia umbrella
python scripts/find-taunt-leads.py build/foit-inventory
```

A good lead is written at the end of the taunt and read by only a few other moves,
including the one the effect changes (for example Headrone Salvo for Robo-Fortune).

**Step 2, sampler runs** (Training, mirror match, 30–40 s each;
`read-character-resources.ps1 -Character NAME -Seconds 40 -Scan`):

1. Idle baseline; a few normals and specials: the candidate stays unchanged.
2. Interrupt a taunt by getting hit (if possible): the candidate stays unchanged.
3. Complete the taunt: the candidate changes when the taunt completes.
4. Act normally, block and get hit: it keeps its value.
5. Use the move the effect changes: it returns to baseline (or record that it does not).
6. Player 2 alone repeats step 3: only that fighter's candidate changes.

Promote a candidate only once runs 1–6 match. Still to check afterwards: tag out and back,
round and match reset.

**Remaining five from game data, no capture** (2026-12-13). The move scripts were read with
the state behavior catalog of the version-9 reader (per state: its script, tick condition
and each transition's condition expressions), joined with the expression inventory above.
A taunt buff shows as a flag the taunt sets that the buffed move tests and then clears. The
same search finds Big Band's runtime-confirmed flag 25 (tested on
`Horncrush_EndBranch → Horncrush_TubaTubaTuba`), which validates it.

| Character | Set by | Tested / cleared by | Entry |
| --- | --- | --- | --- |
| Squigly | flag 30 in `s.Taunt` | every neutral state's transition to `s.RagingDragon` requires flag 30 (opcode 0x15, != 0); `s.RagingDragon` writes it | `squigly/taunt-raging-dragon` |
| Cerebella | flag 25 in `s.Taunt` | `RushPunch_Loop` compares (0x12, 0x15) and writes it | `cerebella/taunt-cat` |
| Eliza | flag 23 in `s.Taunt` | ~55 neutral states' transitions to `s.SekhVampireSuper_From_Eliza` (the DHC into Bite) require it; that state writes it. Own `0xA9` (also set by the taunt) is read by `Sek_SuperLunge` parts 1–3 | `eliza/taunt-buff` |
| Marie | flag 16 in `s.Taunt_End` and `s.Taunt_TurnaroundVersion_End` | `DustBunnyToss_ForReal` copies it through `[e+0x2E4]` into own `0x7C` (op 14 with 3) and clears it; child `Soot_B` tests its own flag 16 | `marie/taunt-bunny` |
| Parasoul | flag 30 in `s.Taunt` (and flag 21 on `[[e+0x2D8]+0x2D8]`) | only child state `IntroChopperImposter_LadderLeave`, through `[e+0x2D4]`, compares and clears flag 30; in game it clears when Egret Call ends | `parasoul/taunt-egret` |

All five passed in Training on 2026-12-13: off at idle; off after a taunt hit out; on after a
completed taunt; held through normals; off when the buffed move is used; player 2 alone.
Parasoul's turned off when Egret Call ended. Eliza's buff is the DHC into Bite (maintainer),
not Lady of Slaughter as the community page says.

## Umbrella: Hunger and the Hungern shaders

Requested together: a rule condition on Umbrella's Hunger, and a fix for palette
overlays hiding the shaders the game itself puts on Hungern. Both are enabled; see below.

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

**Bleed: known limitation.** A DLL-side fix was tried and removed. It identified
Umbrella's draw with the two-texture marker procedure and substituted the two-texture
shader only while the game enabled a Hunger record. In Training it never fixed the
bleed: first identification never matched her draw (the test palette's Hunger rules
recolor half her groups) and restarted every 7 s, and after matching was relaxed the
Space bands still showed veins in states 1 and 2 (2026-12-12, Umbrella mirror match).
The removed code is in this branch's history.
**Two-texture probe on Umbrella (validation build, state 2, Space on bands 2/3/40).**
All of her draws share one sprite, palette, feature and overlay texture, so Hungern is
not a separate draw. Six lit draws per frame (shader `4f2d54bdda78e7fd`, c29 = 39/255,
the veins tint); nine unlit trail draws (`f2ea7116985d8e29`). The timed preview (veins
captured first, Space second on 2/3/40) replaced 2,117 draws and the maintainer saw
veins on Hungern and Space on her body at the same time while Hunger stayed in state 2.
A per-band two-texture draw can therefore show both; what failed was driving it
automatically. Starting points for later work: identify the draw without staging
marker vectors (e.g. by her feature texture, which was stable in the trace), handle
mirror matches, and take the Hunger tint from c29 (39/255 for veins, not the record).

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
