# Skullgirls Palette Editor — DLL release candidate

This version builds on the `dll_version` editor at commit `0b09e4c`, retaining its in-game interface, color wheel, group Copy/Paste, and eyedropper. It shares the advanced effect backend and compatible `.pal` format with the standalone V1 editor. The native effect layouts currently target game build **26588330**.

## Install and use

Close the game before replacing the DLL. Extract **d3d9.dll**, **groups.json**, **overlay-textures.json**, and the **overlay-shader** and **line-shader** folders beside the isolated runner's `SkullGirls.exe`. Keep a backup of any existing `d3d9.dll`. Restart the game after a DLL update. Press **F1** or **Insert** to show or hide the editor.

- The persistent target bar shows team, character, palette number and the active Autoload file. Use the numeric field, Previous/Next, or the retained slider. Palette and Advanced share this target; pending overlay changes offer Apply, Discard or Cancel before switching.
- **Palette** shows searchable named groups with swatches, Color Studio, Effects, Copy and Paste in aligned columns. A different-size paste explicitly offers **Paste matching**. **Undo paste** restores the entire paste in one action, provided those colors have not subsequently changed.
- Assign up to two distinct overlay textures to disjoint groups and click **Apply overlays** in its Effects controls. The nearby status reports Pending, Applied, or an error. Display groups that split a native shader band link to Advanced.
- **Palette** keeps line/shadow colors visible. **Advanced** keeps palette-wide effect settings and native band assignment controls. **Auto-load** manages file assignments.
- **Sprite preview** shows isolated frames for the 18 playable characters. Click **Prepare combined sprite asset**, select `characters-foits.gfs` from the local game's `data01` folder, and the editor generates `sprite-preview.bin` beside the runner (no Python required; **Cancel preparation** stops it and keeps any existing bundle). The combined asset is generated from local game archives and is not included in releases; extracted artwork is never sent or bundled. Search authored animation names (stable move IDs remain visible), then choose an animation and a timeline frame. The selector preserves repeated frames and shows each underlying sprite record and authored duration. Local swatch edits, zoom, highlighting and Original/Edited affect only this pane. Normal body layers 0/1 and art banks 4, 5 and 6 are supported; unsupported animations are reported rather than replaced. Overlays, native lighting, rainbow, redirects, transformations and super visuals are not previewed. See [workspace validation](../docs/DLL-WORKSPACE-VALIDATION.md) for preparation details, limits and verification status.
- **File → Save Palette** saves colors and applied advanced assignments together. **Save palette and auto-load** also assigns the file to the current slot. **Export legacy colors only** produces an exact legacy file.
- **Auto-load** supports enabled assignments, a character/palette number, a file picker, and status messages. It loads once per palette, again after a file update, and again in a new match. For two-overlay assignments, validated base colors load while benched; shader preparation waits for a matching visible draw and retries automatically on tag-in. An offscreen timeout is not a permanent failure, and later manual color edits are retained. Disabling an assignment stops future loading; it does not undo the current palette.

Settings are stored in **PaletteEditorDLLConfig.json** in the game working directory, independently of standalone editor settings. Keep the DLL and standalone editor from editing the same match simultaneously. Since 1.0.1, online palette sending/receiving and editor Steam lobby/chat tools are excluded from the build, including their callbacks and Steam API linkage. They cannot be re-enabled in the UI. Game networking is unchanged; assignments and auto-load operate locally on matching loaded characters.

## Build and validation

Run `scripts/build-dll.ps1` from the repository root with Visual Studio 2022's C++ tools installed. Output is `build/dll/d3d9.dll` plus its required JSON files. Before packaging, generate `build/overlay-shader/prototype.bin` using `scripts/build-overlay-preview.ps1` and the tested game shader source. Also generate `build/line-shader/` with `scripts/build-line-shader.ps1`. `-Package` includes the generated shaders, checked against their tested hashes, in the DLL archive in `dist/`.

`-Validation` enables an opt-in render-thread probe. In the isolated Training runner, create `dll-smoke.request` in the game working directory. The probe writes `dll-smoke-result.json`, verifies combined effect save/load and legacy compatibility, and restores the baseline. Validation builds cannot be packaged. See [remaining work](../docs/DLL-NEXT-STEPS.md) for the test inventory.

### Grouped color editing

Palette uses one grouped-color layout. Bundled `groups.json` loads automatically from beside the DLL; an optional saved custom JSON is used when available. There is no Group Character Parts activation step or workspace toggle. If labels are unavailable, Palette offers a file picker and ungrouped swatches as a fallback.

Each group has its name above one aligned row: swatches, Color Studio, Effects, Copy, Paste. The action columns keep the same horizontal positions for every group. Larger swatch sets wrap inside their own column without moving the buttons. Button widths are measured from their full labels at the current font size; Paste keeps the same width when its label changes. Unequal sizes explicitly offer **Paste matching** (matching swatches). The clipboard summary and one-step Undo paste remain above the list. Line and both shadow colors are on Palette. The slider label sits above a full-width slider.

**Sprite preview window** opens the independent movable/resizable frame viewer. It follows the selected group and keeps its local colors and animation/frame state separate from the editor. The editor supports narrow side panels, with a minimum width of 420 pixels. Palette-wide shader settings remain in Advanced; assignment management remains in Auto-load.

### Color Studio

Group rows use fixed columns and fixed-size actions, including unequal-size Paste. The clipboard summary reserves its own line before copying, so the table stays in place.

Open **Color Studio** from a group. Before/After strips show the native swatch order; select a swatch in After or on the hue/saturation wheel. **Link whole group** rotates all hues and adjusts saturation together when dragging the wheel. Each color retains its own brightness and alpha. Whole-group Hue, Saturation, and Brightness sliders also work on the staged ramp. Brightness and saturation approach their endpoints proportionally rather than clipping additive offsets; hue-only adjustments preserve the existing shading values. The ramp is not sorted or automatically assigned highlight/shadow roles.

The selected-swatch panel always shows RGBA values and an editable hex field immediately underneath and a saturation/value picker. Wheel linkage applies to wheel dragging; numeric/picker editing intentionally changes only the selected swatch. Reset draft restores Before. Apply group writes the whole ramp to the match; Undo apply restores that application while the live group still matches it. Saving a .pal remains a separate action. Until Apply, edits change only the Before/After swatches and wheel, not the match or the sprite pane. Cancel / close or the title-bar X discards the staged draft.

If live colors change elsewhere, Apply is blocked until Reload match. A staged group remains tied to its original target when changing targets; return to it or cancel. Finish/cancel the current draft before opening another group. Match teardown clears the studio. Undo apply is available for the current open group session and is blocked while a new draft is pending.

The detached sprite preview follows the selected target/group across editor tabs and keeps its animation/frame and local-color state independent of the editor layout. Highlighting preserves selected sprite pixels exactly and dims other sprite regions, leaving the neutral background unchanged. No highlight tint is added.

### Super shadow trail

**Advanced → Super shadow trail** puts an effect on the super-shadow afterimages only; the fighter itself keeps its normal look. Choose a trail texture (or none for a hue-only effect), whether the texture keeps its own colors or is multiplied with the Shadow 1/Shadow 2 shading, optionally recolor the texture through a shadow-color row, and set a hue shift and cycle speed. **Apply trail effect** applies it to the selected character's current palette; **Remove trail effect** clears it. To preview outside a super, enable **Display super shadow**.

For a conditional trail, leave **Display super shadow** off. In **Transformation rules**, add a rule, choose a trigger, check **Show super shadow trail while active (DLL)**, and click **Apply rules**. You can leave the color links empty. Native super trails still appear. The preview checkbox overrides all rules for both players.

For Annie, choose **Resources** and **Star Power** to show a trail while Star Power is active. For a rainbow trail, open **Super shadow trail**, click **Rainbow trail preset**, then **Apply trail effect**. Choose saturated shadow colors. The preset rotates the hue at 120 degrees per second and spreads it across the fading afterimages. This is a trail effect, not Annie's own Star Power look: the game draws Star Power as a color-cycling outline around her (see docs/SUPER-SHADOW-TRAIL.md). Styling applies to every trail on this palette, including natural supers. You can use the same styling with another fighter's triggers.

For Annie's actual Star Power look on any fighter, check **Show Star Power outline while active (DLL)** on a rule instead. While the rule holds, the DLL draws the game's own color-cycling Star Power outline around that fighter. The rule needs no color links.

Conditional and rainbow trails use schema 13. The original effect is saved in the `.pal` (schema 6) and restored by Load and Auto-load. Each trail is matched to its fighter by that fighter's two shadow colors, so give the two players different shadow colors if they use different trail effects; when two fighters share both colors and want different effects, neither trail is changed. The effect is drawn by the editor DLL. The standalone editor keeps it through Load and Save but cannot show it.

### Line effects

**Advanced → Line effects** changes the fighter's line art: blend a built-in texture into the lines, color them with a cycling rainbow (speed and how much the hue varies across the fighter), fade or remove the lines and outline (**Line opacity**), and add a brightness pulse. Pure black lines only pulse when a texture or rainbow color is present. **Apply line effects** applies them to the selected character's current palette; **Remove line effects** clears them. **Applies** chooses the target: **Always** (the base effect) or a transformation rule. A rule's line effect is drawn while the game has that rule active (its tag, move, Hype level or forced preview) and replaces the base effect; the first active rule in the list wins.

Line effects are saved in the `.pal` (schema 7) and restored by Load and Auto-load. They need the `line-shader` folder installed beside the DLL; the panel names any missing or rejected shader file. Each fighter is matched by its palette colors, so two fighters on identical palettes share one setting. They cover the lit and unlit fighter shaders, including two-texture overlays. Other shader variants and the super-shadow trail keep normal lines.

### Original-mod Autoload compatibility

The original DLL stored `AutoLoadPals` in `Documents/Skullgirls/PalEditConfig.json`. The DLL now imports those assignments automatically, including on an existing installation of this fork. It also recognizes a local `PaletteEditorConfig.json`. Legacy `CharName`, zero-based `PalNumber`, and `PathToPal` are preserved; absent `Enabled` means enabled. Current DLL assignments, including disabled entries, win character/palette conflicts. Existing relative palette files beside a legacy JSON are resolved there.

Legacy sources are never rewritten. The existing DLL settings are backed up as `PaletteEditorDLLConfig.json.before-legacy-import.bak` before a migration save. Successful source imports are marked in the DLL settings so deleting an imported assignment does not resurrect it later. Malformed legacy rows are skipped and remain eligible after repair. An unreadable current DLL settings file is left untouched and saves are disabled for that session. Import status appears in Auto-load.

### Export a transparent sprite frame

In the separate Sprite preview window, select an animation/frame and choose Original or Edited colors. **Export PNG** opens a save dialog with a character/move/frame filename. The export captures the selected frame at native pixel dimensions with straight alpha transparency. It excludes the neutral canvas, zoom, selected-group highlighting and effects the viewer does not render. Partial transparency and supported layer overlap are preserved. Changing the match or frame after opening the dialog does not alter the captured pixels. Export does not apply live colors or save a .pal file. Windows' built-in PNG codec is used; no extra image library is required.

The local setup flow needs only the local game's data01 archives; preparation runs inside the DLL. A fresh missing-asset screen opens the preparation controls. Select characters-foits.gfs with Prepare combined sprite asset and wait for completion; all assets stay local. Existing generated bundles may be backed up before a setup test; no game archives need removal.

### Export a transparent animation

Choose an animation in Sprite preview, then **Export animation**. Pick APNG or GIF and set **Plays** (0 loops forever; 1 plays once). The export options offer inclusive Start/End frame numbers and a two-handle range slider. Drag either endpoint or enter exact numbers; Whole animation restores the full range. The selected range keeps repeated frames and their original durations, using Original/Edited colors. A single-frame range is allowed. Frames share an origin-aligned canvas based on that animation's poses, so changing frame bounds does not make the fighter jump. Native pixel resolution is used; zoom/highlighting/background and unsupported effects are excluded.

APNG keeps full RGBA and 60 Hz timeline delays. Preparation resolves one-based sprite references and omits unconditional same-tick advance records. Conditional gameplay script branches are not emulated, so move playback still needs visual comparison with the game. Older SGPOSE5 bundles must be regenerated through the setup UI; SGPOSE6 prevents reusing their incorrect indices/timing. GIF uses a shared palette of up to 255 visible colors plus a transparent entry, no dithering, and a 128/255 alpha cutoff. GIF delays are rounded cumulatively to 10 ms units to avoid long-term drift; some viewers impose their own minimum delays. These format tradeoffs follow the [PNG/APNG specification](https://www.w3.org/TR/png-3/) and [GIF89a specification](https://www.w3.org/Graphics/GIF/spec-gif89a.txt).

After choosing a destination, export runs in the background with progress and Cancel. The worker owns a snapshot and does not access the live fighter, D3D device or editable preview globals. Match/frame/color changes cannot alter an export already captured. Output replaces the destination atomically only after encoding succeeds. Limits: 2,000 timeline entries, 2,048 pixels per canvas side, 64 MiB captured source/decoded-frame limits and 128 MiB encoded output. Oversized animations report an error rather than blocking the editor or producing a partial file.


Transformation rules are independently named, enabled and triggered in Effects or
Advanced. Stage links/shades and Apply rules; overlapping native source shades are
rejected. **Set colors instead** gives a rule's group its own colors (edit each color,
recolor them from one color, or reset to the current colors) rather than borrowing
another group; it is saved as V11 and painted by the DLL into an unused palette row.
See [independent group colors](../docs/INDEPENDENT-GROUP-COLORS.md). Saves use palette schema V3 and import V1/V2. The isolated viewer can
manually simulate enabled full-band rules without changing gameplay or saved files;
partial masks and other shader effects remain unpreviewed. Beowulf completed Hype levels 0–3 have an allowlisted native provider for build
26588330, based on controlled resource/mirror observations; V4 saves preserve these
predicates. Valentine (loaded vial, vial count), Squigly (punch and kick charges) and Black
Dahlia (rounds left, next round in chamber) have character-resource triggers under
**Trigger type → Resources**; V8 saves preserve them. Black Dahlia's next round is
computed by the DLL each time the game evaluates her palette. Annie (Star Power), Painwheel (Hatred Install) and Robo-Fortune (Lvl 3 Det Mode) have install-super triggers. Native appearance validation status is recorded in the resource report. See
[rule validation](../docs/MULTIPLE-TRANSFORMATIONS.md) and
[resource evidence](../docs/BEOWULF-RESOURCE-INVESTIGATION.md).
