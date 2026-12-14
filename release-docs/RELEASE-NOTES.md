# Skullgirls Palette Editor V1 — 1.3.0

## Build rules with When and Then

Start from a common event or a character state. Search for conditions, combine them, or use a toggle to keep a change active. The rule list shows which rules are on and what they change. Duplicate a rule to try a variation. The in-game editor defaults to mouse controls. To use the keyboard, turn on **Options > Controls > Keyboard navigation in the editor**. (#22, #37)

### Toggle rules

- Both **Turn on when** and **Turn off when** now include animation tags, moves with shared phases and battle stats. Each list accepts up to four conditions. If both lists match, Off wins.
- **Apply rules** stays disabled until both lists have a condition. Invalid rules show an error and leave the editor visible so you can correct them.
- Palettes using the new toggle conditions or combined battle stats require version 1.3.0 or later (palette schema V15). Other palettes keep their previous format.

## Choose what activates a rule

- React to Annie’s Star Power, Painwheel’s Hatred Install or Robo-Fortune’s Det Mode. Check head, chair, head-drone and empowered states. (#19, #21)
- Use Umbrella’s Hunger state while keeping Hungern’s native shaders. Check Parasoul’s tear count or detonation and Peacock’s Item Drop charge level. (#20, #26, #27)
- Set thresholds for health, meter, undizzy and combo stats, or check remaining air dashes and double jumps. (#24, #34)
- Keep effects active while a taunt buff lasts for Peacock, Big Band, Robo-Fortune, Squigly, Cerebella, Parasoul, Eliza or Marie. (#23, #36)

## Choose what changes

- **Set colors** gives a group its own colors while a rule is active. Edit the ramp in Color Studio and choose Off, Primary or Secondary on the group’s Shader row. (#29, #31, #33)
- In the DLL, replace overlay, line and trail textures with local PNG or DXT5 DDS images. Keep the .pal.textures.json companion beside the .pal to retain your choices. The .pal alone uses built-in textures. (#30)
- Trigger a super shadow trail or a native Star Power outline without changing any colors. The **Rainbow trail preset** colors afterimages. The outline cycles around the fighter, with **No offset** available. On Annie it follows Star Power and flickers near the end. (#35, #38)
- Annie’s Star Power rules and outline now stay on through a Star Cancel instead of switching off for the rest of the install.

## Smoother in-game editing

- The Advanced tab groups its controls by task. Loading and saving presets in the DLL no longer pauses the game while files are read or written. (#39)
- The DLL does less work each frame when no effect is active and reuses buffers instead of allocating them. Line shaders and built-in textures load in the background, so the first use of an effect can show the native look for a moment. (#41)
- **Legacy only** (Options > Palette mode, off by default, needs a restart) keeps color editing, line and shadow colors, Color Studio and Autoload and turns off every advanced effect. Advanced settings stay saved in your files. (#41)

## Compatibility and known limitations

- Open December 2025 colors-only .pal files, including ones saved without line or shadow colors and ones written in text mode. (#42)
- Load palettes saved before a character gained colors, such as 225-color Annie files from before she had 239. The file's colors fill the matching groups and the newer groups keep their current colors.
- Keep a backup before editing older palettes. Use the current editor for palettes with new rule actions. Colors-only saves omit advanced effects.
- Umbrella’s veins and cracks can bleed onto overlay bands in Hunger states 1 and 2.
- If two fighters share both shadow colors but use different trail effects, neither trail gets styled. Change one shadow color on one fighter to distinguish them.

---

# Skullgirls Palette Editor V1 — 1.2.1

## Highlights

1.2.1 is a performance update for the in-game DLL. There are no new features and no file format changes.

- **No more fixed per-frame delay.** The DLL waited 10 ms on the game's render thread every frame, in menus too. That wait is gone, which removes at least 10 ms of render-thread time from every frame.
- **Auto-load no longer re-reads files.** Palette files waiting to be auto-loaded are read once and cached until they change on disk, instead of being re-read and re-parsed four times a second.
- **Cheaper effect drawing.** Trail, line and overlay effects save and restore only the render states they change, instead of the full device state on every draw.
- **Less work per character draw.** The overlay shader check is cached per shader instead of hashing the shader on every draw, and each player's actor and palette are read from game memory once per frame and shared between effects.

The standalone EXE is rebuilt with the new version number and is otherwise unchanged.

## Downloads

| File | Purpose |
| --- | --- |
| `PaletteEditor-DLL-1.2.1-win32.zip` | In-game DLL, required JSON files, overlay and line shaders, and instructions. Recommended. |
| `PaletteEditor-EXE-1.2.1-win32.zip` | Standalone EXE, required JSON files and instructions |
| `PaletteEditor-1.2.1-source.zip` / `.tar.gz` | Complete tracked source at the manifest's commit |
| `d3d9.dll` | Raw DLL. Also download both required JSON files; line effects need the `line-shader` folder from the ZIP. |
| `SkullGirls.Pallete.Editor.2nd.Encore.exe` | Raw standalone EXE; keep outside the game directory with both required JSON files |
| `groups.json`, `overlay-textures.json` | Required data files for both variants |
| `3.7.14.json` | Character labels under the historical release filename; same contents as `groups.json` |
| `SHA256SUMS.txt`, `release-manifest.json` | Asset integrity checks, exact source commit, architecture and build status |

Both binaries are Windows x86 Release builds and require the Microsoft Visual C++ x86 runtime. Advanced effects target game build **26588330**.

## File format and compatibility

1.2.1 reads and writes the same `.pal` files as 1.2.0 (schemas V3–V8). Palettes move freely between 1.2.0 and 1.2.1 in both directions.

| Schema | Used when the palette has |
| --- | --- |
| V6 | a super-shadow trail effect |
| V7 | line effects (base or rule-linked) |
| V8 | a character-resource rule |

Palettes without these features keep their earlier V3–V5 versions. 1.2.1 reads every earlier version.

**Editor 1.1.1 and earlier reject the effect block of V6–V8 files.** To share such a palette with someone on an older editor, use **Export legacy colors only**. That export drops all advanced effects. Pre-V1 editors read only the colors, as before, and strip the effect block if they re-save.

Trail and line effects are drawn by the DLL and never written to game memory. The standalone EXE validates, keeps and saves them, but cannot display them. Sampled resource values, gate addresses and simulated preview values are never saved. Resource triggers are restricted to build 26588330 and check actor ownership before Apply.

Details: `PAL-FORMAT.md`.

## Installation

Use the ZIP packages and read their README. Close the game before replacing a DLL. Back up an existing `d3d9.dll`, then extract **everything** in the DLL package beside `SkullGirls.exe`, including the `overlay-shader` and `line-shader` folders. Extract the EXE package outside the game directory. Do not run both variants against the same match.

Online palette sending/receiving and the editor's Steam lobby/chat tools remain compiled out, as since 1.0.1. The game's own online play is unchanged.

## Validation

- Both variants are rebuilt from the exact source commit recorded in the manifest, and the source tree must be clean when packaging.
- The DLL build verifies that palette networking and lobby tools are not compiled in, there are no Steam API imports and the legacy protocol markers are absent. It also checks the line-shader hashes against the tested builds.
- Native test suites cover the palette format (including V6–V8 encode/reject rules and transparent color 0), resource encodings and gates, native rule runtime and rollback, and native sprite preparation.
- In-game checks for 1.2.1 (pending): frame rate in menus and matches with the DLL installed; trail, line and overlay effects drawn correctly with no leftover render state on other sprites; auto-load picking up a palette file after it is edited on disk.
- In-game checks for the 1.2.0 features are listed under 1.2.0 below.
- Known limits and open items:
  - Which trail palette row carries the shadow gradient (`tintBand`) is unconfirmed.
  - Rule-linked line effects detect a rule by its first color link, so a static link with the same source, destination and shade reads as active.
  - A DHC out of a loaded Valentine (`DHC_Out_ClearLoadedPoisons`) has not been observed.
  - Several earlier DLL UI checks recorded in `docs/DLL-WORKSPACE-VALIDATION.md` are still pending.

The release-preparation script checks package membership, binary architecture and version, clean manifests, checksums and source archive exclusions. It does not automate gameplay or UI checks, and the manifest records `runtimeSignoffComplete: false`. No tag or GitHub release is created by the packaging script.

---

# Changes in 1.2.0

## Highlights since 1.1.1

- **Super-shadow trail effects.** Give a character's super afterimages one of the 12 built-in textures, a static hue shift or an animated hue cycle. They can optionally be recolored through a palette row.
- **Line effects.** Change a character's outlines with a texture, rainbow color, opacity (including removing lines) and brightness pulse. A line effect can also be linked to a transformation rule, so it is drawn only while that rule is active.
- **Character-resource triggers.** Transformation rules, and the line effects linked to them, can now follow:
  - Valentine: loaded vial (A/B/C) and vial count (0–3)
  - Squigly: stored punch charge and stored kick charge
  - Black Dahlia: rounds remaining (0–6) and the type of the next round (regular, buckshot, laser, fire, ice, electric)
- **Black Dahlia palettes save again.** Her color 0 is transparent white, which earlier builds rejected on every save. Any fully transparent color 0 is now accepted and kept exactly.
- **Python is no longer required.** The DLL builds the sprite-preview asset itself. `prepare-dll-preview.py` is no longer shipped.

## Changes

### DLL
- New Advanced controls for super-shadow trail effects and line effects, and a line-effect section on each transformation rule. The first active rule in list order replaces the palette's base line effect.
- Three line shaders (`line-shader/lines.bin`, `lines-dual.bin`, `lines-nolight.bin`) cover the native lit shader, the two-texture overlay shader and the unlit shader used during specials, supers, throws and assists. Missing or rejected shader files are reported in the panel.
- Resource-trigger selectors on transformation rules, with a local simulation for previewing each value.
- Sprite preview preparation is native: select `characters-foits.gfs` and the editor builds `sprite-preview.bin`.
- Trail and line panels no longer share ImGui IDs.

### Both variants
- Character-resource rules are applied through native predicates. Valentine's and Squigly's resources and Black Dahlia's rounds remaining also work in the EXE. Black Dahlia's **next round** needs the in-game DLL, because the DLL computes it each frame.
- The Black Dahlia color-0 save fix.

## Compatibility

1.2.0 added `.pal` schemas V6 (trail effects), V7 (line effects) and V8 (character-resource rules); see the compatibility section above.

## In-game checks recorded for 1.2.0

- Trail effects: texture, blend and tint modes; each player's trail matched to their own effect; Autoload restoring a file's trail effect.
- Line effects: rainbow lines through specials, supers, throws and assists (unlit frames); line effects combined with two-texture overlays; rule-linked lines with a partial shade selection; survival of a display-mode change.
- Resource triggers: every value for Valentine, Squigly and Black Dahlia, using test palettes.
- V6/V7 persistence and real palette files through the in-game smoke test.
- Autoload and palette compatibility.
