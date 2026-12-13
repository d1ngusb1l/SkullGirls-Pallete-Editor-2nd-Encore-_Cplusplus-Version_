# Super-shadow trail effects

Investigation of whether palette effects (overlay texture, hue) can reach the super-shadow trail and the line color. Build 26588330, isolated runner, November 30, 2026.

## How the trail is drawn

The editor's "Display super shadow" option patches `0xA3A8B` (`jnp` after `ucomiss` on the float at character `+0x120`). The game normally skips the afterimage block when that value is zero; the patch draws the trail every frame, which makes it easy to trace.

A renderer trace with the option enabled (`runtime/runner/renderer-trace/`, 144 draws over two frames) shows:

- The trail uses pixel shader `bd9652e9a6b70540` (3,256 bytes): the native **SuperShadow** entry point, not SuperOutline. Its constant table has the palette, feature, Chowder, hue, `gScreenEffectVals` and `gSpriteAlpha` constants, and no lighting, PalFX, `gSuperOutline` or `gLineColor`.
- Each player draws five afterimages per frame, with `gSpriteAlpha` ramping about 0.14 → 0.98, each with an older sprite texture.
- Each player's trail has its **own 16-wide palette texture**, distinct from the main draw's palette. The Shadow 1 and Shadow 2 colors are presumably written there (not verified: the trace does not read texture contents).
- Only s0 (sprite) and s1 (trail palette) are bound. s2 (feature table) and s3 (Chowder) are empty, so the shader's band-redirect, hue and overlay code reads zero and does nothing. `gShaderFeatureColumns` stays at its {0.25, 0.75} default, whereas the main draw uses {0.03125, 0.09375}.
- The main character draws (`4f2d54bdda78e7fd`) had white, zero-strength PalFX colors and `gLineColor` = (0,0,0) at c32. The palette shadow colors do not pass through PalFX constants.

SuperShadow hard-codes lines to black (`_pixelOut.rgb *= 1-blackLevel`). Line effects on the trail require a replacement shader; line effects on the main draw require the replacement lit shader (single `gLineColor` uniform, applied after palette effects).

## Binding experiment

The validation DLL accepts `trail-binding.request.json` in the runner working directory:

```json
{"seconds":20}
```

Optional fields: `texture` (Chowder resource name to bind instead of the copied overlay), `hueDegrees`, `trailPalette` (restrict to one trail palette pointer), and `{"action":"stop"}`. The result is written to `trail-binding-result.json`.

During the window, each SuperShadow trail draw receives its own character's s2 feature texture, s3 overlay texture, their sampler states, and constants c27–c31, c33, c34 from the main draw, mapped to trail registers c4–c8, c9, c10. The native shader is kept. A state block restores everything after each draw. Code: `DllEditor/PalleteEditor/DirectXWrapper/TrailBindingValidation.h`, validation builds only.

Trails are paired to main draws by order: the n-th trail palette first seen in a frame takes the n-th main draw of the previous frame.

### Results

1. **Single shared source** (first version): P1's trail showed the overlay but flickered. Both main draws had a Chowder texture bound, so 713 frames had two candidates and were skipped.
2. **Order pairing:** 1,195 of 1,195 frames paired, 9,180 trail draws modified. P1's trail (palette `ae8e040` ↔ feature `ae8df20`, the overlaid character) showed the overlay steadily for the whole run. P2's trail looked normal, except for one very brief flicker.

This establishes that the native SuperShadow shader renders palette overlays on the trail when it is given the feature table, overlay texture and constants. No shader replacement is needed for overlay or hue on the trail.

The P2 flicker is most likely a frame where draw order changed (for example the front/back layer swapping between players), so order pairing briefly gave P2's trail P1's data. A production version needs a stable pairing: read each character's trail palette texture from native memory, or lock a pairing after consistent frames and reset it on match, palette and device changes.

## Trail as its own effect group

The goal is an effect on the trail only (for example a starfield over every afterimage) while the main sprite keeps its normal look. The request now defaults to `"mode":"trail"`; the inheritance experiment above is `"mode":"mirror"`.

```json
{"mode":"trail","texture":"Space","blend":1,"tintBand":0,"anchor":0,"seconds":30}
```

Trail mode does not read the main draw. For each trail draw it binds a generated 2 × 256 group table whose effect column marks every group for the overlay (blue) and, when requested, hue (green), with no redirects and no lighting override. It also binds the requested Chowder texture (wrap, linear) and sets c4–c10 itself.

- `blend`: 1 replaces the trail color with the texture; 0 multiplies the Shadow 1/Shadow 2 gradient by it.
- `tintBand`: above 0, the texture's red channel is looked up through that row of the trail palette, so the shadow colors recolor the texture.
- `anchor`: 0 keeps the texture fixed in world space; 1 anchors it to the origin set in c8 (currently 0).
- `hueDegrees`, `hueSpeed` (degrees per second): hue-shift the whole trail, optionally animated.

Live result, November 30, 2026: `{"mode":"trail","texture":"Space","blend":1,"seconds":30}` modified all 18,000 trail draws (9,000 per player trail palette, five afterimages per player per frame) with none skipped. The maintainer saw the Space starfield on the trail.

Variants, 15 seconds each, all trails, about 9,000 trail draws modified per run:

| Request | Observed |
| --- | --- |
| `"texture":"Space","blend":0` | Stars visibly darker than blend 1: multiplied by the Shadow 1/Shadow 2 shading. |
| `"texture":"Space","blend":1,"tintBand":1` | Stars visibly darker than usual: recolored through trail palette row 1. Which row carries the shadow gradient is still unconfirmed. |
| `"hueSpeed":180` (no texture) | Whole trail cycled through hues as expected. |

### Trail palette layout

`{"action":"dump"}` writes `trail-palettes.json`: every main and trail palette texture (16 × 256, managed, A8R8G8B8, readable) plus each slot's name, palette number, line and shadow colors read from game memory. Slots 0–2 are Player 1's team and 3–5 Player 2's.

The trail palette has the same group rows as the main palette. Each row is a **duotone**: the group's brightness mapped onto the Shadow 2 → Shadow 1 gradient (P1 Peacock: red `ff0000` at the dark end to green `00ff0d` at the light end). Alpha is 0x7F (no lighting bit). That is why both shadow colors appear across the trail's light and dark areas. Consequently `tintBand` re-renders a texture as a duotone in the shadow colors over the range that group's row covers; a row with a wide brightness range gives the full gradient.

### Per-player targeting

`"slot": n` restricts the effect to trails whose palette texture contains both of that slot's shadow colors (±3 per channel, either red/blue byte order), rechecked every 500 ms per texture. This is independent of draw order. If two players use identical shadow colors, both trails match.

Live result: P1 Peacock (palette 9) and P2 Peacock (palette 10) with different shadow colors. The dump matched trail `af02f20` to slot 0 and `af03860` to slot 3. `{"mode":"trail","texture":"Space","blend":1,"slot":0,"seconds":20}` modified all 6,120 of P1's trail draws and none of P2's 6,000. The maintainer saw stars on P1's trail only, with no flicker.

A real super with the always-on patch off and palette switches were later verified with the production feature (below); device reset is untested.

## Production feature

The editor exposes this as **Advanced → Super shadow trail** (DllEditor README) and saves it as `effects.superShadow` in schema 6 (PAL-FORMAT.md).

- `PaletteData::SuperShadow` holds texture, blend, tint row, hue angle and hue speed. The anchor is fixed to world space.
- `OverlayEditor::superShadowAssignments` holds applied effects, keyed by the palette's shadow-color pointer entry (`Word(palette+0xc)+4*paletteNumber`). CapturePalette/ApplyPalette read and write it, so Save, Load, Autoload and the standalone editor preserve it. ApplyPalette rolls it back on failure; match teardown clears it.
- `AdvancedPalette::Tick` sends every slot's live shadow colors and effect to `TrailShadowEffects` each frame, so palette switches take effect immediately.
- `DirectXWrapper/TrailShadowEffects.inl` wraps DrawPrimitive. It acts only on the native SuperShadow shader. It matches the bound trail palette to the slot whose two shadow colors it contains (cached 250 ms per texture, reset when slot inputs change). It skips a trail that matches several slots with different effects. It binds the generated group table, the overlay texture and c4–c10 under a state block. GPU resources are released on device reset.

Live verification, December 1, 2026, isolated runner, validation DLL with the feature. The maintainer confirmed each step:

1. Space applied to P1's trail showed stars on P1's trail only; P2's trail and both fighters stayed normal.
2. Multiply, recolor and hue speed each applied as expected.
3. Switching P1's palette away and back removed and restored the effect.
4. Save, remove, then Load restored the effect.
5. With Display super shadow off, a real super showed the effect.

## Open items

- Verified live on the stacked `line-effects` branch, December 2, 2026: a display mode change (device reset) kept the trail effect, and Autoload restored a file's trail effect (see LINE-EFFECTS.md).
- Verify the trail during a real super (not only with the always-on patch), palette switches, device reset and other TiledSprite variants.
- Overlay tinting: palettized Chowder samples the trail palette, so tinted overlays take the shadow colors.
- Line color: replacement shaders for the lit main draw and for SuperShadow.

## Conditional trail experiment (RETAIL-3.7.20)

The DLL now shares one renderer branch between the global preview and automatic
rules. The standalone editor still uses its global preview. At RVA 0xA3A8B the
original parity branch skips history creation when entity variable 0x48 is zero.
The DLL keeps natural draws and additionally admits preview or a matching EBX
fighter entity. Entity ownership uses the match fighter list and actor reference,
as in ReplayLab combat capture. It never writes variable 0x48 or install flags.

The palette updater at RVA 0x87A60 evaluates the condition at record +12 before
checking colors. At 0x87BBD it caches the result at +9 when entity variable
0x19 equals 1, otherwise +10. A zero-shade record per enabled trail range
uses that cache and the usual condition compiler. Each render tick checks the
live table header, actor, slot, palette and unique entity. Any active range
enables emission. Expect a possible frame of latency plus native history fade.
Different styles still require distinguishable shadow colors.

### Annie

The local FOIT dump in research/palette-effects/annie-animation-data.json shows
s.StarPower setting 0x47 and 0x48 to 1 and then clearing both. The separate
SUPER_StarPower_Manager sets and clears flag 25, the existing annie/star-power
resource. SUPER_StarPower_FX contains writes to 0x9A through 0x9D. The presence
of a krainbow texture on palette 18 does not establish its use during the install.
No single native rainbow switch has been verified.

The preset uses the SuperShadow shader's gSpriteAlpha, with the observed 0.14
through 0.98 range mapped to 288 degrees across five draws. It adds the normal
hue cycle. Local compilation of TiledSprite_fp.fx places alpha in c2 and hue in
c9/c10. The DLL resolves alpha from the recognized shader's constant table.
The local shader build differs in size from the captured game shader.

Offline checks cover schema, redirect masks and the x86 decision across all
64 fighter masks, preview states, native outcomes and a nonfighter. Live checks
remain for the cache timing, identical-palette mirror matches, tag switches,
natural supers, and the visual match to Annie in Training.

### Capturing native Star Power

In a validation build only, create an empty `annie-star-power.probe` beside
the offline runner executable before starting it. Use Training with Annie
in the first P1 slot and no editor effects on her palette. Keep Display
super shadow off and use a different character for P2. Idle for three
seconds, activate Star Power, then move, jump and attack from seconds
3 through 9. Deactivate and wait three more seconds.

After the first match frames the recorder watches P1 flag 25. It arms
two-frame draw traces at baseline, activation, three points during the
install, release, and after recovery. Timing uses rendered frames. Each
JSON in `annie-probe/<session>/` has a pre-capture fighter sample, shader
constants, draw geometry, texture identities and sampled gradient rows
for managed 16x256 stage-one palettes. Each file caps draws at 512. These
traces sample device state after draw wrappers restore it. Use an unstyled
palette for native identification. A custom palette is a separate visual
comparison. Keep captures local.

The marker stays enabled across launches and can capture any supported
match with Annie in slot zero. Remove the marker before the next launch
to disable it. This diagnostic is for offline use only.

### Native Star Power result (2026-12-13)

Seven two-frame captures from P1 Annie palette 1, no custom autoload.
All eight frames sampled with flag 25 set drew SuperOutline
(`8c95b44c6347e0ca`) immediately before the fighter. Each pair shared the
sprite texture, palette hash and primitive count. No SuperOutline draws
appeared at baseline, release or recovery. SuperShadow drew 10 times at
activation and 8 at release, zero during sustain, motion and late samples.
The native trail variable was zero in those three active samples.

TiledSprite_fp.fx SuperOutline uses PaletteGradientNoLight for alpha and
interpolates gPaletteFXColor1Pct.rgb to gPaletteFXColor3Pct.rgb using
gSuperOutline.z. Observed endpoints include #FF6F7A to #FFBC6F,
#6FFF85 to #63D3FF and #FF9BFF to #FF6F7A. TiledSprite_vp.fx uses
VPAtlasBlock. The draw offset and full cycle still need measurement.
Treat this as a separate effect from the hue-spread preset. The samples
establish correlation with flag 25, not that writing it is safe or necessary.

### Star Power outline rule (schema 14)

A rule can check **Show Star Power outline while active (DLL)**. The rule's predicate is read
like a trail rule (zero-shade record, cache byte by var 0x19). For each active fighter,
`DirectXWrapper/StarOutline.inl` draws the fighter's own geometry with the game's SuperOutline
shader before its normal draw, shifted behind and above it, and restores the
pixel shader, its six constants and gModelToWorld. The shader object is captured when the game
creates it, so nothing is loaded from disk. Colours cycle through seven stops at about 1.44
stops per second; five match the captures above, yellow and blue are estimates.

Checked in Training: the shader exists before Star Power is used, mirrors, tag, round and
display mode changes. Identical-palette mirrors (a palette texture
that matches several fighters is outlined only when all of them are active).

Native transform (capture 2026-12-13, vertex constants): the SuperOutline pass reuses the
fighter's gModelToWorld (translation in register 3) moved by (-14,+7) world units at timer 100,
(-13,+6) at 81, (-12,+6) at 77 and (-9,+4..+2) at 42 for unmirrored P1. There is no scale. The
rule version uses 4 + 10 x (1 - t/12 s) back and half that up, with t = time since the rule
turned on, flipped in x when gMirrored is set.
On Annie while flag 25 is set, the outline uses her Star Power timer (var 0x63) for the offset and
blinks at about 15 Hz below timer 15, so it stays in step with the native pass. The flicker
threshold and rate are estimates from Training, not captured values. "No offset" (outlineStatic)
draws the plain eight-direction ring.
