# Versioned `.pal` format (V1–V11)

V1 retains the existing `.pal` extension and binary prefix. The new reader accepts plain legacy files and files with the optional V1 effect block. Existing readers can read the colors from an extended file, because the added block follows the fields they already read. Saving through an older editor strips the extra block and loses its advanced assignments.

## Legacy prefix

All integers are little-endian. Packed colors are unsigned 32-bit ARGB values; the bytes are unchanged from the original editor.

| Field | Bytes |
| --- | ---: |
| Character identifier, NUL-terminated and padded | 16 |
| Color count, including transparent index zero | 4 |
| Legacy hue increment | 1 |
| Legacy hue interval | 1 |
| Colors 1 through `count - 1` | `4 * (count - 1)` |
| Line color | 4 |
| Super-shadow color 1 | 4 |
| Super-shadow color 2 | 4 |

The prefix omits color zero, which must be fully transparent (alpha 0). Legacy readers treat it as transparent black; the extended block keeps the exact value, because some characters (Black Dahlia: `0x00FFFFFF`) use transparent white. Extended reads compare colors 1 and above with the prefix. The prefix length is `22 + 4 * (count - 1) + 12`. Early community files end after the colors, without the line and super-shadow trailer (`22 + 4 * (count - 1)` bytes). They load as plain legacy colors and keep the live line and super-shadow colors; any other length is rejected. Builds from early December 2025 wrote these files in Windows text mode, which put a `0x0D` before every `0x0A` byte. When a file only decodes after removing those inserted bytes, and the result is an exact colors-only file, the reader accepts the repaired bytes. Legacy import verifies the character, count and complete file contents before writing to the game. A nonzero hue increment with a valid interval is imported as a rainbow assignment across the visible groups. Plain legacy imports remove the palette's transformation rules (and their rule line effects) and preserve its other editor effect assignments, which the file cannot represent.

## Optional V1 effect block

Immediately after the legacy prefix:

| Field | Bytes |
| --- | ---: |
| Marker `SGPEFX1` followed by NUL | 8 |
| UTF-8 JSON payload length | 4 |
| UTF-8 JSON payload | Payload length |

The JSON object has `format: "skullgirls-palette"`, `version: 1`, `character`, `groupSizes`, `colors`, `lineColor`, `superShadowColors`, and `effects`. Its colors and legacy hue fields must agree with the prefix. Unsupported versions, unrecognized suffixes, inconsistent prefixes, truncated files and oversized payloads are rejected. Files are capped at 4 MiB and 4,096 colors.

`groupSizes` contains the native color count of every palette band, including transparent band zero. It is checked against the running character before effects are applied; display labels in `groups.json` are not the identifiers.

`effects` contains these four keys, each either `null` or an object:

| Key | Object fields |
| --- | --- |
| `overlay` | `texture`, `bands`, `lighting` (0–2), `tintBand` |
| `rainbow` | `bands`, `speed` (1–255), `interval` (1–255) |
| `colorLinks` | `links` (source/destination pairs), `shadeMask` (1–255) |
| `transformation` | `links`, `shadeMask`, `previewMode` (0 automatic, 1 normal, 2 transformed), `activationTag`, `legacyTrigger` |

A named transformation has an `activationTag` such as `SUPER` and an empty `legacyTrigger`. The legacy Annie/Filia profiles use an empty tag and their named legacy trigger. Native addresses, allocated buffers, condition pointers, texture handles, cache flags and animation timers are never serialized.

Opacity is saved in the actual color alpha values. Saving captures applied effect assignments, not unapplied controls. `null` restores the target palette's native behavior for that feature by removing an editor override. Built-in game rules that the editor has not overridden remain native to the selected palette slot; V1 does not export arbitrary game-owned condition graphs or transfer character animation assets.

## Loading and saving

Manual loading and auto-loading use the same decoder and runtime validator. Character, group layout, effect ranges, triggers and texture availability are checked before mutation. If applying a validated file fails partway through, the editor attempts to restore the previous live colors and effect headers.

Saves use a temporary file beside the destination, flush its contents, and replace the destination with a single filesystem move. A failed write/replacement leaves the previous destination intact. **Export legacy colors only** deliberately omits the V1 block for tools that require an exact legacy file length.

## Compatibility changes

Do not change the legacy prefix. Any incompatible extension change needs a new marker or schema version and explicit migration tests. Run `tests/PaletteDocumentTests.vcxproj` and the opt-in runner `/persistence-smoke` test for changes to this format or its runtime application.


## V3 transformation rule collection

New saves use JSON schema version **3**, retaining the exact legacy prefix and
`SGPEFX1` envelope. The envelope identifies the extension family; the JSON version
identifies its schema. Readers accept V1, V2 and V3; unknown versions fail explicitly.
V2 requires two overlays. V3 supports either zero, one or two overlays, using the
existing `overlay` and optional `secondOverlay` objects and disjoint overlay bands.

V3 replaces `effects.transformation` with `effects.transformations`, an array of
at most 32 rules. A V3 file containing the old single-rule key is rejected; V1/V2
files containing the collection key are rejected to prevent a lossy downgrade.
Every rule has:

| Field | Meaning |
| --- | --- |
| `id` | Unique stable ASCII identifier, 1–64 bytes (`A-Z`, `a-z`, digits, `_`, `-`). |
| `name` | User name, 1–96 bytes, no control characters. |
| `enabled` | Boolean. Disabled rules remain configured and reserve their shades. |
| `links` | Nonempty native source/destination band pairs. |
| `shadeMask` | Nonzero 8-bit mask shared by this rule's links. |
| `activationTag`, `legacyTrigger` | Same allowlisted predicate as V1; unknown or ambiguous predicates are rejected. |
| `previewMode` | Compatibility **live** mode: 0 automatic, 1 forced normal, 2 forced transformed. This is not isolated-viewer simulation. |

A V1/V2 transformation migrates to exactly one enabled rule with ID `legacy`,
name `Imported transformation`, and identical links, mask, predicate and live mode.
An absent transformation becomes an empty collection. Existing forced modes remain
visible in the UI with an explicit action to switch to automatic activation.
New UI rules start automatic. Save/Load and Autoload use the same codec and validator.
Original-mod Autoload settings retain their existing JSON assignment/import format;
the referenced palette file uses this versioned codec.

Two rules may share a source only when their shader shade masks are disjoint.
Conflicts are rejected before native allocation or mutation, including disabled
rules. There are no priorities or ties. Native records are retained first; static
links replace their selected source shades only; active rules override the static
or native baseline for their selected shades. Destinations borrow their original
palette ramps in one hop: `A -> B`, `B -> C` does not redirect A recursively to C.
The native precedence evidence and limits are recorded in MULTIPLE-TRANSFORMATIONS.md.

No runtime pointer, condition graph, actor sample, allocation or viewer override is
serialized. `Export legacy colors only` explicitly discards all effect configuration.
Opening a V3 palette in an older editor is unsupported and may strip its extension;
there is no editor-provided silent downgrade.


## V4 Beowulf Hype predicates

A document containing Hype rules is saved as schema **4**. Documents using only
legacy/animation predicates continue to save as V3. V4 preserves the same prefix,
envelope, overlays and collection metadata. It adds this typed object to a rule:

```json
"predicate": {"provider": "beowulf-hype", "level": 2}
```

The provider is allowlisted to Beowulf; `level` is an integer 0–3. It cannot combine
with `activationTag`, `legacyTrigger` or non-automatic `previewMode`. Unknown
providers, additional provider fields/arbitrary offsets, unsupported characters,
out-of-range levels and V1/V2/V3 files carrying predicates are rejected. Resource
rules cannot be exported through legacy transformation presets; use a V4 .pal save.

Completed-level intervals are [0,1), [1,2), [2,3), and exactly 3. Fractional resource
progress stays in the lower level. Negative, nonfinite and above-3 values activate
no level. This follows resource amount, not a persistent effect after spending.

Different automatic Hype levels may overlap the same source/shades because their
native predicates are mutually exclusive. Duplicate levels, animation/resource
mixtures and all other overlapping rules remain rejected, including disabled
rules. Static/native baseline behavior and one-hop destinations are unchanged.

The native provider is restricted to researched build 26588330, with actor-bound
availability validation before Apply. Sampled amounts, entity pointers and local
viewer Hype simulation are never serialized. Viewer simulation uses one local
level selector so two mutually exclusive levels cannot be forced on together.

## V5 character-move predicates

A document containing a mapped move saves as schema **5**; tag-only and Hype-only
documents retain their V3/V4 versions. V1–V4 remain readable. The binary prefix,
effects envelope, overlays, rule metadata and original Autoload settings are unchanged.

```json
"predicate": {"provider": "character-move", "move": "beowulf/chair-toss"}
```

The allowlist now contains 570 authored-data mappings across 18 characters, with
each move restricted to its character and researched game build 26588330. The
original `beowulf/chair-toss` (all strengths, states 191–198) and
`beowulf/organic-arm` (Gigantic Arm, states 234–236) IDs are preserved and passed
user gameplay checks. Roster additions await runtime validation; 15 shared-phase
families remain excluded. Runtime IDs/ranges and per-character table counts come from the compiled catalogue, not the
palette file. Unknown IDs, wrong characters, arbitrary state/offset fields, mixed
predicates, forced modes and downgrade to V1–V4 reject. Legacy transformation
presets cannot carry move predicates; use a .pal save or explicit colors-only export.

Mapped moves may share source/shades only when their compiled state sets are
disjoint. Duplicate/overlapping moves, move/Hype and move/general-tag overlaps
reject, including disabled rules. Every range gets a native animation predicate;
range records compose through the same single table owner. No resource writes,
move forcing or per-frame redirect-table rebuilds are added.

The isolated viewer uses one manual local move selector. It never follows the
displayed pose or reads the live animation, and its choice is never serialized.

## V6 super-shadow trail effect

A document with a super-shadow trail effect saves as schema **6**; documents
without one keep their V3/V4/V5 versions. V1–V5 remain readable. The binary
prefix (including the Shadow 1/Shadow 2 colors), envelope and all other effects
are unchanged. The effect lives in `effects.superShadow`:

```json
"superShadow": {"texture": "Space", "blend": 1, "tintBand": 0, "hueDegrees": 0, "hueSpeed": 0}
```

| Field | Meaning |
| --- | --- |
| `texture` | One of the 12 built-in overlay resources, or `null` for a hue-only effect. |
| `blend` | 1: the texture's own colors; 0: multiplied by the trail's shadow-color shading. |
| `tintBand` | 0 off; otherwise a present group whose trail palette row recolors the texture. Requires a texture. |
| `hueDegrees` | Static hue shift, 0–359. |
| `hueSpeed` | Animated hue in degrees per second, −720–720. |

All five fields are required, no others are allowed, and an effect must have a
texture or a nonzero hue. V1–V5 files carrying `superShadow` and V6 files without
it are rejected. **Export legacy colors only** drops the effect.

The effect applies only to the afterimages drawn by the game's SuperShadow
shader; it is rendered by the DLL and never written to game memory. Runtime
ownership (matching a trail to a fighter by its shadow colors) is not serialized.
Evidence and limits: SUPER-SHADOW-TRAIL.md.

## V7 line effects

A document with line effects saves as schema **7** (whether or not it also has a
super-shadow trail effect); documents without line effects keep V3–V6. V1–V6
remain readable. The binary prefix, including the plain line color, is
unchanged. The effect lives in `effects.lineEffects`:

```json
"lineEffects": {"texture": "Space", "textureStrength": 80, "rainbow": 0, "rainbowSpeed": 90,
                "rainbowSpread": 50, "opacity": 100, "pulse": 0, "pulseRate": 10}
```

| Field | Meaning |
| --- | --- |
| `texture` | One of the 12 built-in overlay resources, or `null`. |
| `textureStrength` | 1–100 % with a texture, 0 without one. |
| `rainbow` | 0–100 %: blend toward a hue-wheel line color. |
| `rainbowSpeed` | −720–720 degrees per second. |
| `rainbowSpread` | 0–200 hundredths of a degree per world unit (0 = uniform color). |
| `opacity` | 0–100 % of the native line amount; 0 removes lines and the outline. |
| `pulse` | 0–100 % brightness pulse. |
| `pulseRate` | 1–100 tenths of a hertz. |

All eight fields are required and no others are allowed. An effect that changes
nothing (no texture, no rainbow, 100 % opacity, no pulse) is rejected.

A transformation rule may also carry a `lineEffects` object with the same eight
fields. It is drawn while that rule is active and replaces the base effect; the
first active rule in list order wins. A V7 document needs a base effect or at least
one rule effect. V1–V6 files carrying either and V7 files with neither are
rejected. **Export legacy
colors only** drops the effect. It is drawn by the DLL's line shaders and never
written to game memory. Evidence and limits: LINE-EFFECTS.md.

## V8 character-resource predicates

A document containing a character-resource rule saves as schema **8**; documents
without one keep V3–V7, and a V8 document without one is rejected. A rule carries:

```json
"predicate": {"provider": "character-resource", "resource": "black-dahlia/next-round", "value": 2}
```

`resource` must be one of the allowlisted IDs below, for the document's character,
and `value` must be in its domain. Additional fields (variables, offsets), unknown
resources, other characters, V1–V7 files carrying the provider, and mixtures with
`activationTag`, `legacyTrigger`, a non-automatic `previewMode`, Hype or a move are
rejected. Legacy transformation presets cannot carry the predicate.

| `resource` | Character | `value` | Native encoding |
| --- | --- | --- | --- |
| `valentine/loaded-vial` | Valentine | 1 A (purple), 2 B (green), 3 C (orange) | entity flag 22+value ≠ 0 |
| `valentine/vial-count` | Valentine | 0–3 | variable 0x63 ≥ v and < v+1 |
| `squigly/punch-charge` | Squigly | 1 stored | entity flag 15 ≠ 0 |
| `squigly/kick-charge` | Squigly | 1 stored | entity flag 16 ≠ 0 |
| `black-dahlia/rounds` | BlackDahlia | 0–6 | variable 0x63 ≥ v·10⁶ and < (v+1)·10⁶ |
| `umbrella/hunger` | Umbrella | 1–4 (1 emptiest, 4 fullest) | variable 0x68 ≥ v and < v+1 |
| `black-dahlia/next-round` | BlackDahlia | 1 regular, 2 buckshot, 3 laser, 4 fire, 5 ice, 6 electric | DLL-computed gate ≥ 1 |

Different values of the same resource are mutually exclusive, so their rules may
overlap on the same source and shades. Different resources, and resource rules mixed
with tags, moves or Hype, are rejected on overlap, including disabled rules.

Flag predicates use the shape of the live-validated Filia Color 30 trigger (kind 0x20,
opcode 0x15). Counts use the ≥/< pair validated by Beowulf Hype, so NaN and negative
samples match nothing. `black-dahlia/next-round` is the last digit of Black Dahlia's
packed ammo value, which a native comparison cannot isolate. The DLL computes it at the
appearance evaluator entry, as for shared-phase moves, and writes 1 or 0 into a gate
node it owns; the native predicate reads that gate. An empty cylinder or an invalid
sample closes every gate. It requires the synchronized DLL host.

The provider is restricted to build 26588330 and checks actor ownership before Apply.
Sampled values, gate addresses and local viewer simulation are never serialized.
Evidence: CHARACTER-RESOURCE-INVESTIGATION.md.

## V9 combined and toggle conditions

A document with a rule that carries `conditions` or `toggle` saves as schema **9**;
other documents keep V3–V8, and a V9 document without one is rejected. V1–V8 remain
readable and their rules are unchanged. A rule's existing trigger (`activationTag` or
`predicate`) is its primary condition and may be left empty when the rule has
`conditions` or `toggle`.

```json
"conditions": [{"provider": "character-resource", "resource": "valentine/vial-count", "value": 3}],
"toggle": {"start": [{"provider": "beowulf-hype", "level": 3}],
           "stop":  [{"provider": "beowulf-hype", "level": 0}]}
```

Each entry has the shape of a `predicate` object (`beowulf-hype`, `character-move`,
`character-resource`) or `{"provider": "animation-tag", "tag": "ATTACK"}`, and the
same allowlists apply.

| Field | Meaning |
| --- | --- |
| `conditions` | 1–4 entries that must all hold together with the primary trigger. |
| `toggle.start` | 1–4 entries; when all hold, the rule turns on and stays on. |
| `toggle.stop` | 1–4 entries; when all hold, the rule turns off. Stop wins when both hold. |

A rule is active when its toggle is on (if it has one), its primary trigger holds and
every entry of `conditions` holds. Within one rule (primary plus `conditions`, and each
toggle list separately) at most one move, at most one tag and one value per resource
or Hype are allowed, and no entry may repeat. In versions 9–14, toggles accept Hype, character
resources and moves without shared phases. See V15 for extended conditions. A combined rule
cannot use `legacyTrigger` or a non-automatic `previewMode`. Unknown providers, extra
fields, other characters' entries and V1–V8 files carrying either key are rejected.
Legacy transformation presets cannot carry them.

Two rules may share a source and shades when any entry of one rule's set (primary plus
`conditions`) is mutually exclusive with any entry of the other's, using the existing
Hype, move and resource exclusivity. Toggle state never counts as exclusive.

Natively, a combined rule is one comparison chain per record (the game ANDs linked
comparisons). A toggle adds a DLL-owned gate at the head of the chain; the DLL
evaluates start/stop at the appearance evaluator entry and writes 1 or 0 only when the
latch changes. Latch state, gate addresses and samples are never serialized; a
re-applied palette starts with its toggles off. Toggles require the synchronized DLL
host. Details and checks: COMBINED-CONDITIONS.md.

## V10 battle-stat conditions

A document containing a battle-stat rule saves as schema **10**; documents without
one keep their earlier versions, and a V10 document without one is rejected. A V10
document may also hold combined and toggle rules (V9), but a battle-stat rule itself
requires V15 to carry `conditions` or `toggle`. A rule carries:

```json
"predicate": {"provider": "battle-stat", "stat": "hp", "subject": "self", "compare": "<=", "value": 30}
```

| Field | Meaning |
| --- | --- |
| `stat` | `hp`, `meter`, `undizzy` or `combo`. |
| `subject` | `self` (this fighter; its team for `meter`) or `opponent` (the other team's point fighter; its team for `meter`). |
| `compare` | `>=`, `<=`, `>`, `<`, `==` or `!=`. |
| `value` | Whole number in the stat's unit, below. |

| `stat` | Unit of `value` | Range | `self` / `opponent` |
| --- | --- | --- | --- |
| `hp` | percent of maximum health | 0–100 | own health / opposing point fighter's health |
| `meter` | tenths of a bar (25 = 2.5 bars) | 0–50 | own team meter / opposing team meter |
| `undizzy` | undizzy points | 0–999 | undizzy on own fighter / on opposing point fighter |
| `combo` | hits | 0–999 | combo landed on opposing point / combo landed on own fighter |

All five fields are required and no others are allowed. Unknown stats, subjects or
comparisons, out-of-range or fractional values, comparisons that can never hold or
always hold (`< 0`, `>= 0`, `hp > 100`, `meter <= 50`), V1–V9 files carrying the
provider, and mixtures with `activationTag`, `legacyTrigger`, a non-automatic
`previewMode`, Hype, a move or a character resource are rejected. Legacy
transformation presets cannot carry the predicate.

Two conditions on the same stat and subject that no value can satisfy together (for
example `hp >= 50` and `hp < 50`) are mutually exclusive, so their rules may overlap on
the same source and shades. Any other overlap is rejected, including disabled rules.

At runtime the DLL reads the stat at the appearance evaluator entry and writes 1 or 0
into a gate node it owns, as for Black Dahlia's next round; an unreadable or
out-of-range sample closes the gate. It requires the synchronized DLL host and build
26588330. A stat is offered for live rules only while its memory location is marked
verified (`BattleStatLayout` in `Data/BattleStats.h`); otherwise Apply refuses it and
files carrying it still load and save. Sampled values and gate addresses are never
serialized. Evidence: BATTLE-STAT-INVESTIGATION.md.

## V11 color fills ("Set colors")

A document containing a rule with a color fill saves as schema **11**; documents
without one keep their earlier versions, and a V11 document without one is rejected.
A fill gives a group its own colors while the rule is active, instead of borrowing
another group's colors through a link. A rule may have links, fills or both:

```json
"links": [],
"fills": [{"band": 3, "colors": [4278194256, 4278198384]}]
```

| Field | Meaning |
| --- | --- |
| `band` | Present, nontransparent native group (1–255). |
| `colors` | One unsigned 32-bit color per palette entry of that group, in palette order and in the same format as `colors`. |

`fills` is optional and only allowed in V11. With fills, `links` may be an empty
array; a rule with neither is rejected. A group cannot both borrow and set colors in
one rule, a group appears once per rule, and the color count must match the group's
`groupSizes` entry. Fills reserve their group's shades exactly like links, so a fill
and a link (or two fills) on the same group in different rules follow the same
overlap rules as links. Legacy transformation presets cannot carry fills, and a
colors-only export drops them with the rest of the effect block.

At runtime each fill is a native redirect from its group to a spare row of the
fighter's palette texture: rows from 255 downward, one per fill in rule order
(disabled rules included, so enabling a rule never moves another fill), past the
palette's band count. The DLL paints the fill's gradient into that row, keeping the
group's own alpha and lighting flag. The rule's trigger and shades are evaluated by
the game, as for links. The standalone EXE saves, loads and edits fills but does not
install them, since it cannot paint the spare rows. See
[INDEPENDENT-GROUP-COLORS.md](INDEPENDENT-GROUP-COLORS.md).

## Local custom textures

Custom choices are saved separately in optional `.pal.textures.json` companions (see CUSTOM-TEXTURES.md). A palette that shows a custom
image on its author's PC saves its built-in `texture` name unchanged, which is what every other
reader draws. No schema version, field or envelope changes.

## V13 conditional and rainbow trails

A transformation can carry `"trail": true` alongside links or fills, or alone with
`"links": []`. The existing predicate, preview and enabled fields still apply.
The optional `effects.superShadow.rainbowTrail` boolean spreads hue by afterimage
opacity and can be the only styling effect. Both fields default to false.
Saving omits false fields and uses the lowest applicable previous schema when
neither feature is enabled. The legacy color prefix is unchanged.

## V14 Star Power outline rules

A transformation can carry `"outline": true`, alone (with `"links": []`) or with any other
action. While the rule holds, the DLL draws the game's SuperOutline pass (Annie's colour-cycling
Star Power outline) around that fighter. Older schemas reject the field. Saving omits it when false.
Optional `"outlineStatic": true` (only with `"outline": true`) draws a plain ring around the
fighter instead of the native copy that drifts behind and above it.

## V15 extended conditions

A palette uses V15 when a toggle starts or stops on an animation tag, a shared-phase
move or a battle stat, or when a primary battle stat is combined with another condition
or a toggle. Other palettes keep the lowest applicable earlier version. Older editors
cannot load V15. Back up palettes before editing.

Each start and stop list accepts one to four conditions. All entries in a list
must match. Stop wins on simultaneous matches. The optional **Only while** row
limits the visible effect without resetting the latch. A missing sample closes
the effect for that evaluation and preserves the previous latch.

For example, Filia can turn on a hair color during an air dash and keep it
until her air dash refreshes. A separate **While these hold** rule with
**Air dash** and **Super shadow trail** limits afterimages to the dash itself.

```json
{
  "toggle": {
    "start": [{"provider":"animation-tag","tag":"AIRDASH"}],
    "stop": [{"provider":"character-resource","resource":"filia/air-dash","value":1}]
  }
}
```

Battle stats in either list use the same five fields as a V10 predicate.
Shared phases use the DLL's move tracker. Tag tests use build 26588330's
authored animation membership, generated with `scripts/build-toggle-tags.py`
from the metadata output of `scripts/prepare-move-catalog.py`. No external
catalog is required. Toggle evaluation requires the in-game DLL.
