# Standalone editor

Keep `PaletteEditor-V1.exe`, `groups.json` and `overlay-textures.json` together in a writable folder. This build targets game build 26588330. Start a match, select the fighter and palette number, and choose a color group.

The standalone window now has the DLL's group search, matching-swatches clipboard, one-step paste undo, and staged Color Studio. Color Studio can adjust a linked ramp or individual swatches; **Apply group** changes the match, **Undo apply** restores it, and saving remains separate. A match transition invalidates the previous editing session. Apply and undo also check that the destination colors still match the edit's starting state.

**Sprite viewer** opens a separate window with searchable animation choices, frame stepping, Original/Edited snapshots, local transformation simulation, group highlighting, zoom and transparent PNG/GIF/APNG export. Exported animations preserve the chosen frame range and authored durations. Animation encoding and local asset preparation run in the background and can be cancelled. The local preview does not simulate custom shader effects or every artwork layer.

Prepare `sprite-preview.bin` from the local game's `data01/characters-foits.gfs` using **Prepare combined sprite asset** in the viewer. An existing compatible combined asset can be placed beside the EXE. The package does not redistribute game artwork.

## Capabilities and boundaries

| Feature | Standalone EXE |
| --- | --- |
| Palette colors, alpha, line and shadow colors, save/load and auto-load | Live editing |
| Group search, clipboard, paste undo and Color Studio | Live editing |
| Sprite preview, asset preparation and PNG/GIF/APNG export | Local preview/export |
| Native opacity, rainbow, color links and named animation tags | Live editing |
| Moves with unambiguous animation ranges | Live native conditions |
| Install supers and own-entity flag/count resources | Live native conditions, including the merged head/chair/head-drone/empowered entries |
| Two overlay textures | Primary texture live; both assignments preserved in `.pal` for the DLL |
| Textured/hue-shifted super-shadow trails and custom line effects | Edit and save under **DLL shader settings (saved only)**; rendering requires the DLL |
| Shared-phase move tracking, Black Dahlia's computed next-round condition, and numeric battle-stat conditions | Require the DLL's synchronized evaluator hook |
| Features in still-unmerged PRs | Excluded from this build |

The EXE and DLL share the document format, native condition compiler, resource catalog, ramp math, sprite decoder and image encoders. The EXE uses Direct3D 11 for its own preview window; the DLL uses the game's Direct3D 9 device.

The remaining differences are at the game boundary. The DLL observes the appearance evaluator immediately before native predicates run, and intercepts rendering to identify fighter/line/trail draws and substitute shaders. An external process does not receive those callbacks or own the game's device. Polling a fighter every few milliseconds would miss intermediate transitions and could write a condition gate after the game freed it. This build therefore does not substitute polling for the synchronized hook.

Full parity for those features would require a game-side companion module or the existing DLL, plus a control channel from the EXE. That would make the EXE a front end to an in-process component. A fully independent EXE retains the boundaries above; it can still author the saved render settings for use with the DLL.

## Runtime cost

The editor keeps an open process handle instead of enumerating every Windows process on every frame. Discovery runs at most twice per second while disconnected. Match polling runs at approximately 30 Hz and batches the actor table and each fighter's identity/palette fields; a six-fighter snapshot takes ten reads. Group edits use one verified write with rollback rather than one remote operation per swatch. Rendering uses the visible window's presentation cadence, and minimized windows keep auto-load alive without drawing the UI.

In a local comparison with release 1.2.1, both editors visible and Training open with no fighter selected, three five-second samples used:

| Build | Editor CPU time per five-second sample |
| --- | --- |
| Release 1.2.1 | 1,844 / 1,984 / 1,813 ms |
| Updated EXE | 578 / 406 / 516 ms |

That is about 73% less CPU time in this resting state, with a larger updated window. It is not a gameplay FPS measurement or a guarantee for every editing/export workload.

## Selecting a game copy

If more than one `Skullgirls.exe` is running, use **File → Select game executable** to select the intended copy. Automatic attachment refuses ambiguous matches. Test scripts can set `SGPE_GAME_PATH` to the exact executable path before launching the editor. No game files are installed or replaced by the EXE package.

## Validation

`scripts/build.ps1` builds the EXE and runs palette compatibility, battle-stat, native runtime, move route/context, entry patch, standalone snapshot, paste history, ramp, preview geometry/focus and PNG/animation export tests. The snapshot tests cover mirror slots, actor/palette object replacement, palette number changes, unreadable memory and root changes during a read. Local combined assets are validated separately with `SpritePreviewAssetTests ASSET_DIRECTORY`.

Training checks of the new workflow cover selecting the live fighter, staged linked-ramp apply/undo, group paste/undo, switching palettes and restoring the original selection, and selecting/stepping the standing sprite animation. PNG and APNG exports were saved through the EXE's Windows dialogs. The exported standing animation contains 15 frames lasting 1.75 seconds; an independent parser checked PNG/APNG checksums, APNG frame sequence and decompressed frame sizes. Saved-only line settings were stored through the UI, saved to a schema 7 palette and checked in its JSON envelope, then removed from the test session. Existing DLL-only features remain explicitly unavailable in the EXE.
