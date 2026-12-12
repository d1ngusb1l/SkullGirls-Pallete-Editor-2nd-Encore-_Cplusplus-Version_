# Local custom textures

An explicit, off-by-default option in the DLL's **Advanced → Custom textures (this PC only)**
section. It lets a player use their own images in place of a palette's built-in **primary or secondary overlay**, **line effect**
texture or **super-shadow trail** texture, on their own PC only.

## Behavior

- Images live in one folder, `custom-textures`, beside `SkullGirls.exe`. The editor creates it when the option is turned on. **Open folder** and
  **Rescan folder** are in the section.
- A choice is made per character, palette number and target (primary overlay, secondary overlay, line or trail). It
  takes effect immediately; there is no Apply step.
- A choice is only drawn when the palette's applied effect already uses a built-in texture. That
  built-in texture is the fallback: it is drawn while the custom image loads, when the image cannot
  be used, and on every other PC.
- For line effects the custom image replaces the built-in texture of the base effect and of every
  rule-linked line effect on that palette.
- Turning the option off clears every choice and unloads every image. **Clear** removes one choice
  and unloads its image when no other choice uses it. **Clear all custom textures** removes every
  choice and keeps the option on.

## Sharing

Nothing about custom textures is written to `.pal` files. Save, Autoload, legacy export and the
file format are unchanged, so a shared palette carries only its built-in texture. Choices are
stored in the local `PaletteEditorDLLConfig.json` under `localTextures`:

```json
"localTextures": {"enabled": true, "bindings": [
  {"character": "Beowulf", "palette": 3, "target": "lines", "texture": "Galaxy"}]}
```

`palette` is 0-based (palette 4 in the UI). Only texture names are stored, never paths. Invalid
entries are dropped when the settings are read. Online palette sharing remains compiled out, and
these effects are drawn by the DLL on the local screen only, so opponents never see them.

## File rules

| Rule | Value |
| --- | --- |
| Formats | PNG (any bit depth; alpha kept), or DDS saved as DXT5/BC3 without the DX10 header. Only the top mip level of a DDS is used. |
| Size | Width and height each a power of two from 4 to 2048. |
| File size | At most 16 MB. |
| Name | The file name without extension: 1–32 letters, digits, `-` or `_`. Names are case-insensitive; two files with the same name (for example `a.png` and `a.dds`) are both skipped. |
| Location | Directly in `custom-textures`. Subfolders are not read; symbolic links and other reparse points are refused. |

Files that break a rule are listed under the folder with the reason.

## Security and performance

- A texture is referenced only by a validated name and opened only after it was found by listing
  the folder, so it cannot point at another folder, a drive or a network path.
- PNG files are decoded by the Windows Imaging Component's PNG decoder only; no other codec is
  reachable. The size is checked before pixels are decoded. DDS headers are checked field by field
  and the pixel data length is verified before copying.
- Listing, decoding and D3D9 texture upload run on worker threads. The render thread never reads a file for this
  feature: the draw path looks up a ready texture. The device uses D3DCREATE_MULTITHREADED for safe worker access.
  Results of a cleared or superseded request are discarded by the worker.
- Images are uploaded once to a managed texture. A device reset releases them; they are reloaded
  from the folder the next time they are drawn, with the built-in texture shown meanwhile.
- No game memory is written for this feature.

Custom pixel shaders were assessed and deferred: a draw can use one replacement shader, which the
overlay, line and trail effects already occupy, and a custom shader would have to match the
native register layout in lit and unlit variants.

## Overlay rendering

The DLL temporarily replaces s3 for a single overlay or s3 and s4 for the existing dual overlay.
The shader, tint, masks and coordinates still come from the applied effect. The original bindings
are restored after the draw. Ambiguous palette ownership falls back to the built-in images.
The standalone editor continues to handle only the built-in names.

## Code and tests

- `DllEditor/PalleteEditor/LocalTextures/LocalTextureFiles.h`: name rules, DDS/PNG decoding,
  folder listing, settings codec.
- `DllEditor/PalleteEditor/LocalTextures/LocalTextures.inl`: worker threads, upload, choices.
- `tests/LocalTextureFilesTests.vcxproj`: offline checks (run by `scripts/build.ps1`).

## In-game checks still needed

In Training, apply Space, then add a second overlay on a different group.
1. Turn the option on, add a PNG and a DXT5 DDS, Rescan, choose one for each overlay and check lines and trail too.
2. Confirm the custom image shows, and the built-in one shows while loading and after Clear.
3. Save the palette, then load it with the option off: the built-in textures show.
4. Turn the option off: images disappear and the choices are gone after turning it back on.
5. Change display mode (device reset): the images come back.
6. Mirror match with the same character on another palette number: only the chosen palette changes.
