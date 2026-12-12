# Independent group colors ("Set colors")

A transformation rule can give a group its own colors while the rule is active,
instead of borrowing another group's colors through a link. Saved as `fills` in
palette schema 11 (see PAL-FORMAT.md).

## How it works

Links are native redirect records: "for these shades of band S, draw band D's
palette row instead". The game evaluates each record's condition every frame and
writes the result into the fighter's group-data texture (s2); the shader then samples
row D of the palette texture (s1). A redirect can only point at a row that already
holds colors.

The palette texture is always 16 x 256 (one gradient row per band), but a character
uses only its band count, typically 20 to 40 rows. Rows past the band count are never
referenced by sprite pixels. A fill uses one of them:

1. `PaletteData::AssignFillRows` gives every fill a spare row, from 255 downward, in
   rule order. Disabled rules keep their rows, so enabling a rule never moves another
   fill. Apply fails if a palette has more fills than spare rows.
2. `BuildRedirectPlan` installs the fill as an ordinary redirect "band -> spare row"
   with the rule's shades and condition graph. Triggers, shades, conflicts and
   one-hop semantics are exactly those of links.
3. The DLL (`DirectXWrapper/ColorFills.inl`) keeps each spare row painted with the
   fill's gradient in the owning fighter's palette texture, copying the alpha (opacity
   and lighting flag) of the group's own row.

Line effects linked to a fill-only rule detect it by its first fill's spare row.
The sprite viewer simulates fills as extra bands after the real ones.

## Performance

- Without fills the draw hook exits immediately. With fills, slot data and
  texture identities use fixed storage. The render hook performs no file I/O.
- Palette switches and assignment changes invalidate cached inputs. The DLL
  checks live colors and managed texture contents every 100 ms because the
  game can rebuild a texture in place. A rebuild may briefly show through
  until the next check. Only changed palette inputs rebuild gradients.
- Texture ownership requires a match on at least 90% of nonempty band rows.
  A write lock is taken only for a missing or stale fill. The spare row
  inherits the source group's alpha and lighting bits.

## Compatibility

- Files without fills save exactly as before (same schema versions, no `fills` key).
- Older editors reject V11 files with "Invalid palette version" instead of silently
  dropping the fills. Use **Export legacy colors only** to share base colors
  with those builds. This separate export omits effects.
- The native table keeps its original records first; fills only add records.
- The standalone EXE edits, saves and loads fills but does not install their
  records: it cannot paint the spare rows, and a redirect to an unpainted row would
  draw that row's leftover contents.
- Line-effect palette ownership skips painted spare rows, so a fill does not make the
  fighter's palette texture unrecognizable to line effects.

## Limits

- The super-shadow trail binds its own group table without redirects, so fills do
  not show on trail afterimages (the same as links).
- Fill colors change RGB only; the group keeps its own alpha.

## Verification

On December 12, 2026, the Win32 validation build from #29 loaded a V11 palette
in offline Training. P1 Parasoul on palette 1 had a bright green ATTACK fill
on hair (band 2). The player saw green only during attacks. The texture watch
recorded s1 row 255 as `7f00ff00` and repeated s2 row 2 transitions between
`00000000` and `00ffff00`. This confirms the native updater accepts row 255
beyond Parasoul's 47 bands.

After that check the renderer changed to fixed storage and periodic validation.
Run `g++ -std=c++20 tests/ColorFillTextureTests.cpp -o build/fill-test.exe`
and run the resulting binary to test the draw hook with padded rows, unchanged
frames, a texture rebuild, device reset, alpha changes and an ownership mismatch.

## Remaining in-game checks

- Repeat the attack check with the optimized build and change a color while
  the rule is active. Check for visible delay after a texture rebuild.
- Check partial shades, save/load, tag-out and return, mirror matches,
  a new match and a display-mode change.
- Check line effects linked to a fill-only rule.
