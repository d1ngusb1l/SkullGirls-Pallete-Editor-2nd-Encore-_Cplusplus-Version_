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

- No applied palette has a fill: one integer comparison per frame in
  `AdvancedPalette::PushColorFills` and one boolean test per draw.
- With fills: the owning slot's colors are read once per frame (as line effects do)
  and its rows rebuilt only when its colors, palette or rules change. Per draw: one
  `GetTexture(1)` and a map lookup. Per palette texture and frame: one read-only lock
  to compare the painted rows. A write lock happens only when a row is missing or
  stale (first use, a game rebuild of the texture, a color or opacity edit).
- Texture ownership (which slot a palette texture belongs to) is rechecked every
  250 ms against the slot's expected band rows, 90% of rows required, as line effects.

## Compatibility

- Files without fills save exactly as before (same schema versions, no `fills` key).
- Older editors reject V11 files with "Invalid palette version" instead of silently
  dropping the fills.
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

## In-game checks still required

These are code-based conclusions for build 26588330; nothing here has been run in a
match yet.

1. The native palette updater must accept a redirect destination past the band count
   without reading that band's color data. Check: apply a fill rule (for example
   ATTACK, hair set to green), attack in Training, and confirm the hair turns green
   only while attacking, with no crash. A `feature-watch` run should show the hair
   row with green channel 255 while active.
2. Spare rows must survive or be repainted after the game rebuilds the palette
   texture: change a color in the editor while the rule is active and confirm the
   fill stays.
3. Partial shades, Save/Load/Auto-load of a V11 file, tag-out and return, mirror
   matches (two fighters on one palette), a new match and a display-mode change.
4. Line effects linked to a fill-only rule switch with the fill.
