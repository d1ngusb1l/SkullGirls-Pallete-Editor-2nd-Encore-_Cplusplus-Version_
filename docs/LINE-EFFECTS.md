# Line effects

Investigation of effects on character line art beyond a flat line color. Build 26588330. Stacked on the super-shadow trail work (SUPER-SHADOW-TRAIL.md).

## How lines are drawn

Every character palette variant of `TiledSprite_fp.fx` ends with the same blend (PaletteGradient, PaletteGradientAlt, BigCharacters, 8Bit, NoLight):

```hlsl
_pixelOut.a   = max(_pixelOut.a, BlkLitNorm[0].x) * gSpriteAlpha;
_pixelOut.rgb = lerp(_pixelOut.rgb, gLineColor, BlkLitNorm[0].x);
```

- `BlkLitNorm[0].x` is the line amount: the top three bits of the sprite's green channel (0–7 → 0–1), bilinearly blended between texels. It is anti-aliased and also forms the outer outline, which extends past the colored area. The `max` with alpha is what makes outline pixels opaque.
- `gLineColor` (c32 in the lit shader `4f2d54bdda78e7fd`) is one RGB value per draw. It comes from the palette's line color.
- The blend happens after lighting, PalFX tints, hue shift and overlays, so none of those reach the lines.
- The trail shader (SuperShadow) multiplies color by `1 - blackLevel` instead, so its lines are always black and need a separate replacement.

Consequences:

- **Hue rotation of the line color does nothing for black lines.** A rainbow line has to generate its own color rather than rotate the palette's.
- **Lines cannot inherit the group color underneath.** Pure line pixels usually carry no group color: the shader only carries color into blank texels from neighbors with *more* line. "Colored line art" taken from neighboring groups would need a neighborhood search across the 16 × 16 block atlas, which is fragile at block edges.
- **The line amount is available per pixel,** so lines can be thinned or faded (opacity), including the outer outline.

## Replacement shaders

`scripts/build-line-shader.ps1 -Source <TiledSprite_fp.fx> -Fxc <fxc.exe>` takes the tested source (SHA-256 `33C6DC40…`, from the shader inventory) and writes `build/line-shader/`:

| Output | Base | Instruction slots |
| --- | --- | --- |
| `stock.bin` | Unmodified PaletteGradient (layout check) | 540 |
| `lines.bin` | PaletteGradient + line effects | 572 |
| `lines-dual.bin` | Two-texture overlay prototype + line effects | 614 |
| `stock-nolight.bin` | Unmodified PaletteGradientNoLight (layout check) | 350 |
| `lines-nolight.bin` | PaletteGradientNoLight + line effects | 382 |

The script pins every constant and sampler each native program uses to the register observed in the live shader: lit `4f2d54bdda78e7fd` (c0–c34) and unlit `f2ea7116985d8e29` (c0–c15, no lighting). A constant-table comparison confirmed that every output matches its native layout. `lines-dual` drops `gChowderPaletteIndex`, exactly as the shipped overlay prototype does. Line effects add:

| Register | Fields |
| --- | --- |
| c35 `gLineFX` | x texture strength, y rainbow strength, z line opacity (1 = native), w rainbow phase (radians) |
| c36 `gLineFX2` | x rainbow spatial frequency (radians per world unit), y pulse amount, z pulse phase (radians), w texture repeat (world units) |
| s6 `gLineTexture` | Line texture, sampled in world space like overlays |

`LineEffectColor` starts from `gLineColor`, blends the texture by strength × texture alpha, blends a hue-wheel color (phase plus position-dependent offset) by rainbow strength, then scales brightness by `1 + pulse × sin(phase)`. Opacity multiplies the line amount before the native alpha/color blend, so 0 removes lines and the outline.

## Validation probe

Validation builds accept `line-effects.request.json` in the runner working directory (shaders in `line-shader/`):

```json
{"seconds":20,"slot":0,"texture":"Space","textureStrength":1,"rainbow":0,"rainbowSpeed":90,"rainbowScale":0.5,"opacity":1,"pulse":0,"pulseSpeed":1,"textureScale":256}
```

All fields except `seconds` are optional. `rainbowSpeed` is degrees per second and `rainbowScale` degrees per world unit. The probe wraps the innermost draw call. It swaps the native lit shader for `lines.bin`, or the two-texture overlay prototype for `lines-dual.bin`, so it composes with two-texture overlays. It sets c35–c36 and s6 and restores the device state afterwards. `slot` restricts it to draws whose palette texture belongs to that slot: at least 90% of non-empty rows must have both endpoint colors among the slot's palette colors, rechecked every 500 ms. The result file `line-effects-result.json` reports modified draw counts, palette ownership, and the identities of **other** character shaders seen with a palette bound (NoLight, BigCharacters, 8Bit and others), which still need their own variants.

Code: `DllEditor/PalleteEditor/DirectXWrapper/LineEffectsValidation.h` (validation builds only).

## Live results

December 1, 2026, isolated runner, offline Training, slot 0 (P1). Each run lasted 12 seconds. Palette ownership resolved both players' palette textures (`b8fd140` → slot 0, `b8fd5e0` → slot 3), and every P2 draw was skipped.

| Request | Lit draws modified | Observed |
| --- | --- | --- |
| `"texture":"Space","textureStrength":1` | 673 | Space texture in P1's lines |
| `"rainbow":1,"rainbowSpeed":180,"rainbowScale":1` | 717 | Rainbow lines cycling and varying across the sprite |
| `"opacity":0.3` | 925 | Lines and outline faded |
| `"rainbow":1,"rainbowSpeed":60,"rainbowScale":0.5,"pulse":0.6,"pulseSpeed":1.5` | 1,221 | Rainbow lines with a brightness pulse |

The maintainer confirmed all four. The device accepted `lines.bin` and `lines-dual.bin`. The two-texture combination (`lines-dual`) was not exercised in these runs: no two-texture overlay was active. It was confirmed live on December 2 (see Status).

During runs 3 and 4 the probe also saw 54 and 125 P1 draws with the **unlit** shader `f2ea7116985d8e29` (PaletteGradientNoLight). Its constant table has no lighting constants and places `gLineColor` at c13. Those draws kept native lines. `lines-nolight.bin` now covers this shader, and the probe maps it automatically (`unlitDrawsModified` in the result). This mapping was confirmed live on December 2: rainbow lines stayed on through unlit frames (see Status).

A pulse scales brightness, so it has no visible effect on pure black lines without texture or rainbow color.

## Status

- Live: lit lines (texture, rainbow, opacity, pulse) with per-player targeting; the editor panel; rule-linked effects with Save/Load.
- Live, December 2, 2026 (user-confirmed): rainbow lines stayed on through specials, supers, throws and assists (unlit frames); two-texture overlays and rainbow lines showed together; a rule with only some shades selected removed lines only while active; trail and line effects survived a display mode change (device reset) without a crash.
- Live, December 2, 2026: Autoload of a V7 file (Beowulf, palette 1) reported "Loaded colors and shader settings." The panels then showed the file's trail effect, base line effect and rule line effect exactly, and the fighter's lines were visibly recolored.

## Compatibility checks

December 2, 2026, branch `line-effects`.

- **Offline corpus:** every `.pal` in the workspace (44 files: 9 legacy, 19 V3, 3 V4, 12 V5, 1 V7) was decoded by the released format code (`origin/master`) and by this branch. 43 produced identical results. The V7 file is rejected by the released code with "Invalid palette version", so it is not silently stripped. All 9 legacy files rebuild byte for byte from their decoded fields. All 35 extended files round-trip. Each also accepted a trail, base line and rule line effect as V7 with an unchanged legacy prefix and unchanged original effects. Colors-only export of every extended file is a plain legacy file with the same colors, line and shadow values. No real V1, V2 or V6 files exist on disk; PaletteDocumentTests covers those versions.
- **In-game smoke** (`dll-smoke.request`, validation build, Beowulf / Big Band / Valentine vs Eliza / Fukua / Annie): passed. It checked the full-effect round trip, legacy export, truncated-file rejection, the V7 trail/line/rule round trip, that a legacy colors-only import keeps the editor effects, and that a V3 import clears them. Of 31 unique real palette files, 19 were applied and matched exactly on the six fighters (V3, V4 Hype rules, V5 move rules and legacy). One synthetic legacy test file was rejected before writing because of a wrong color count. 11 were skipped because their character was not in the match. Every fighter's own palette was restored.
- Not covered: BigCharacters, 8Bit and Alt variants (not seen so far; the probe reports any shader it does not handle), and the trail's hard-coded black lines (a SuperShadow replacement).

## Rule-linked line effects

A line effect can follow a transformation rule's activation. Re-implementing every trigger type in the editor is unnecessary, because the game already evaluates the conditions and writes the result to the fighter's **group-data texture** (s2, 16 × 256). The validation build's `feature-watch.request.json` (`{"seconds":30,"slot":0}`) records every row change in the fighter's palette (s1) and group-data (s2) textures.

Live, December 1, 2026: P1 had an ATTACK rule linking groups 1, 12 and 15 to group 2 with all shades. During a 30-second watch of idle and attack cycles, only s2 rows 1, 12 and 15 changed, together, 33 times on and 33 times off. Active rows held `00ff0200` in each even column (red 255 = redirect, green 2 = destination); inactive rows held zero. The palette texture never changed.

So a rule is active for a fighter when its source group's row has red ≥ 128 and green = destination at column `2 × shade` for one of its selected shades. This follows the game's own evaluation for tags, moves, Hype levels, legacy triggers and forced preview. Disabled rules and forced-normal rules have no records and never match.

Production check, December 1, 2026: P1 had an ATTACK rule with a rule line effect (rainbow 100%) and a base effect (opacity 40%). Idle showed faded lines, and attacks switched to rainbow lines in step with the rule's color change. Save, remove both, then Load restored both. The maintainer confirmed every step.

Limits: detection uses the rule's first link. A static color link with the same source, destination and shade would read as active. Partial shade masks rely on the observed column layout; a rule with only some shades selected was confirmed live on December 2 (see Status).

## Production feature

**Advanced → Line effects** (DllEditor README) saves as `effects.lineEffects` in schema 7 (PAL-FORMAT.md). The design follows the super-shadow trail feature:

- `PaletteData::LineEffects` stores integer percentages and rates (see PAL-FORMAT). The texture repeat is fixed at 256 world units, the same as overlays.
- `OverlayEditor::lineEffectAssignments` holds applied effects, keyed by the palette's line-color entry (`Word(palette+0x38)+4*paletteNumber`). CapturePalette/ApplyPalette read and write it, so Save, Load, Autoload and the standalone editor preserve it. ApplyPalette rolls it back on failure; match teardown clears it.
- `AdvancedPalette::Tick` sends every slot's palette colors and effect to `LineEffects` each frame. It rebuilds a slot's color set only when the colors change. For palettes with rule effects, it also sends each enabled rule's first link, shade mask and effect, refreshed every 250 ms.
- `OverlayEditor::ruleLineAssignments` holds rule effects by rule ID under the same key, and CapturePalette/ApplyPalette carry them on `Transformation::lineEffects`.
- The renderer reads the owning fighter's group-data rows once per frame and uses the first active rule's effect, otherwise the base effect.
- `DirectXWrapper/LineEffects.inl` wraps the innermost DrawPrimitive. It recognizes the native lit, two-texture prototype and native unlit shaders by identity. It matches the bound palette texture to a slot with the probe's endpoint rule and skips a texture claimed by several slots with different effects. It swaps in the matching `line-shader/*.bin` and sets c35–c36 and s6 under a state block. Missing or rejected shader files are reported in the panel. GPU resources are released on device reset.
- Packaging: `build-dll.ps1 -Package/-RequireOverlayShader` and `prepare-release.ps1` copy `line-shader/` and check each file against its tested SHA-256.
