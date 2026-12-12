# Combined in-game test pass

## Slim pass (use this)

Replays do the capturing, and Training is only for what needs eyes. This branch's DLL
contains #19–#24, so one build covers every check.

1. **Captures from replays, unattended.** Start the logger, then play the chosen replay
   rounds (for example with ReplayLab's `rlrun`, or from the replay menu). It writes one
   file per match into `build/test-pass/log-<time>/`, re-attaches when the game restarts,
   and stops when `build/test-pass/control/stop` exists. Before each round, write its name
   to `build/test-pass/control/label.txt` so the file is labeled.

       powershell -ExecutionPolicy Bypass -File scripts/test-pass/log-matches.ps1 -GamePath "<SkullGirls.exe>"

   Replays need the game started with `-enablereplays`. Replay fighters keep their recorded
   palette numbers, so Autoload test palettes don't apply there; the logger reads memory only.
2. **Training checks, about 5 minutes.** With the game closed, run
   `install-test-autoload.ps1 -GameDir "<game folder>" -Training`. Start Training with the
   test characters on palettes 1 and 2, then run `write-training-pals.ps1`. The plan's
   `training` list sets the recipes: Beowulf Hype levels (palette 1) and Hype toggle
   (palette 2); Annie Star Power, Painwheel Hatred Install, Robo-Fortune Det Mode (palette 1);
   and five battle-stat rules on palette 2 of Annie, Painwheel and Robo-Fortune, each
   recoloring a fifth of the fighter (red: own health <= 50 %, green: team meter >= 1 bar,
   yellow: combo on opponent >= 5 hits, cyan: undizzy on opponent >= 100, magenta: opponent
   health <= 50 %).
3. Afterwards, run `install-test-autoload.ps1 -GameDir "<game folder>" -Restore`.

`analyze-test-pass.py` reads the logger's files like step files.

## Original guided pass

The step-by-step run below is kept for reference.

One guided run that does every in-game check and capture the open work needs, and
produces one zip to share. It covers:

| PR | What the pass does |
| --- | --- |
| #19 install supers | Star Power / Hatred Install recolor only while installed, ends on timer, deactivate and tag out, mirror independence. Captures Robo-Fortune's Lvl 3 Det Mode. |
| #20 Umbrella Hunger | Captures full → overstuffed → starving and tag out/in, in both mirror directions, then again with a palette shader. Records her palette's native overlay records. |
| #21 resources | Scans Ms. Fortune head off/on, Beowulf chair throw/pickup/recall, Robo-Fortune heads 1–3, Black Dahlia empower, each with a player-2-only repeat. |
| #22 combined + toggle conditions | All seven Training checks from `docs/COMBINED-CONDITIONS.md` (V3–V8 palettes unchanged, Valentine attack + 3 vials, Beowulf jumping + Hype 2, Hype 3 → 0 toggle, toggle + attack, reload, line effect on a toggle). |
| #23 lingering taunts | The six-phase captures for Robo-Fortune and Big Band, plus the offline archive lead run. |
| #24 battle stats | The attack, defend and tag captures, plus the ranking. |
| Parasoul tears (no PR yet) | Session D captures tear placement 1–3 and detonation, with a player-2 repeat, so that work has evidence ready. |

Still pending (no probe or build yet): independent group colors (spare-row redirect probe),
battle-stat rule checks once their memory locations are found, Parasoul tear rule checks, and threads that have not
landed. Their steps get added to `test-pass-plan.json` when they exist.

## What you do

About an hour in total. You can stop after any session and continue later with `-Session`.

1. **Build** this branch's DLL (`scripts/build-dll.ps1`) and install it in the game as usual
   (`DllEditor/README.md`). It already contains #19–#23.
2. **Game closed**, once:

       powershell -ExecutionPolicy Bypass -File scripts/test-pass/install-test-autoload.ps1 -GameDir "<folder with SkullGirls.exe>"

   This points Autoload at the test palettes for Annie, Painwheel, Beowulf, Valentine and
   Umbrella on their first two colors. Your settings are backed up.
3. **Start the game**, go to Training with the session A teams (Annie, Painwheel,
   Robo-Fortune on both sides; player 1 first color, player 2 second color). Then, from the
   repository folder:

       powershell -ExecutionPolicy Bypass -File scripts/test-pass/record-test-pass.ps1

4. **Play through the prompts.** The window (and a voice) tells you each step. Stay in the game:

   | Key | |
   | --- | --- |
   | F8 | step done, next |
   | F7 | redo this step |
   | F9 | marker (when a step asks for one) |
   | F10 / F11 | it looked right / wrong (checks with a test palette) |

   Test palettes swap in by themselves at each step, and each test turns the fighter one
   solid, obvious color while the condition holds. When a new session starts, go back to
   character select and pick its teams; the recorder waits for the match.
5. **Game closed** again, put your Autoload settings back:

       powershell -ExecutionPolicy Bypass -File scripts/test-pass/install-test-autoload.ps1 -GameDir "<folder>" -Restore

6. **Share** the zip the recorder printed (`build/test-pass/<time>.zip`).

Session R (install-super retest after the #19 fix) runs only on request: rerun the Autoload install with the game closed (it adds Robo-Fortune), then `-Session R`.

Options: `-Quick` runs only the essential steps (marked `core` in the plan: one capture per state, no player-2 repeats of scans, one battle capture pair), `-Session B` runs one session, `-From B3` starts at a step, `-NoSpeech` mutes the
voice, `-NoOffline` skips the Python extras. Python is optional; with it the zip also holds
`report.md`, the taunt archive leads and the battle-stat ranking.

## What it records

Read-only on the game (`PROCESS_VM_READ` only). About 30 times a second it stores the changed
dwords of the match root, every fighter actor and entity, the heap blocks the root points at,
and any helper object a fighter's context pointers reach (Hungern, head drones, the chair).
Each step is its own file in the format of `capture-battle-stats.ps1`, so
`analyze-battle-stats.py` reads the battle steps directly. Each file's header also holds the
fighters' live palettes and native overlay records.

`analyze-test-pass.py <zip>` lists the F10/F11 verdicts, then for each step and fighter the
flag bits and own variables that changed, with fields that change in most steps (timers)
filtered out as noise.

## Files

| File | |
| --- | --- |
| `test-pass-plan.json` | Sessions, steps, prompts and test palette recipes. Add new probes here. |
| `record-test-pass.ps1` | The guided recorder. |
| `TestPassRecorder.cs` | Recorder core (compiled at run time; memory access is injectable for tests). |
| `TestPassPal.ps1` | Builds test `.pal` files from a fighter's live palette and a recipe. |
| `install-test-autoload.ps1` | Adds or removes the Autoload rows (game closed). |
| `analyze-test-pass.py` | Bundle report. |

Tests: `tests/TestPassRecorderTests.ps1` (recorder against a simulated game, palette writer,
plan consistency; `-PalOut DIR` writes the test palettes), `tests/TestPassPalDecode.vcxproj`
(`TestPassPalDecode.exe DIR` decodes those with the editor's codec), `tests/TestPassAnalysisTests.py`.

## Adding a probe

Add a step to a session in `test-pass-plan.json` (`id`, `say`, `do`, `covers`, optional
`pals`, `reapply`, `battle`). A rule check needs a recipe: `character`, and `rules` with
`color` (RRGGBB), an optional `tag`, `predicate`, `conditions`, `toggle`, `lineEffects` and
`sources` (`all`, `even`, `odd`), or an `overlay`. Recipes use the `.pal` JSON shapes from
`docs/PAL-FORMAT.md`; run the tests to check the result decodes.

## Peacock Item Drop charge level (capture)

Item Drop (214P) puts a shadow on the ground; the item drops where it is when the punch
button is released. Per Mizuumi the level rises while held, shown by exclamation points
on the shadow: level 1 up to about 81 frames after the summon, level 2 from 82, level 3
from 206 (about 1.4 s and 3.4 s). A hit on Peacock removes the shadow without a drop;
blocking keeps it. Since the shadow shows the level, the level may live on the shadow
helper rather than on Peacock; a charge timer on Peacock is the other likely shape.

1. Start the logger with `-IntervalMs 10`, then Training with Peacock on point against a
   standing dummy.
2. Leave about 2 s between each of these: 214LP released at once (level 1); 214LP held
   about 2 s (level 2, one "!"); 214LP held about 5 s (level 3); 214MP held about 5 s;
   214LP held about 5 s while walking, then released; 214LP held while the dummy hits her
   (charge lost) and while she blocks (charge kept). After each drop wait until the item
   flashes, or the next 214P won't come out.
3. Leave Training, then create `build/test-pass/control/stop`.

If the logger finds no level field on Peacock or a context helper, run
`find-owned-objects.ps1` (Parasoul tear branch) during a level 3 hold to locate the shadow.

Then rank the fields that behave like a charge level:

    python3 scripts/test-pass/find-charge-fields.py build/test-pass/log-<time>/match-001.jsonl.gz Peacock
