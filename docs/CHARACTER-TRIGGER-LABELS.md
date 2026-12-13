# Character trigger labels and resource providers

Existing local animation metadata contains useful authored names. These are
search candidates for move-based rules, not verified persistent resource states.
The names below were found in the generated preview metadata from the local game
archives; no new memory scan is needed to find these labels.

| Character | Example authored labels | Possible search use |
| --- | --- | --- |
| Annie | `s.StarPower`, `s.StarPowerDeactivate`, `j.StarPowerDeactivate` | Activation/deactivation moves |
| Umbrella | `j.HP_Overstuffed_Loop`, `HungernRush_Ascend_Empty`, `HungernRush_Ascend_Full`, `HungernRush_Ascend_Overstuffed` | Hunger-specific move variants |
| Black Dahlia | `s.Reload_LP`, `s.Reload_MP`, `s.Reload_HP`, `s.SuperReload`, `Reload_Catch` | Reload animations |
| Squigly | `DragonStance_Lv2Loop` | Stance/charge animation variants |
| Valentine | `DHC_Out_ClearLoadedPoisons`, `s.CounterSuper_Poison_A`, `s.CounterSuper_Poison_B`, `s.CounterSuper_Poison_C` | Poison-related move variants |
| Ms. Fortune | `s.HK_Headless`, `s.HP_Headless_Assist` | Headless move variants |
| Robo-Fortune | `s.DetMode_Recharge_L`, `s.DetMode_Recharge_M`, `s.DetMode_Recharge_H` | Detonation-mode move variants |
| Peacock | `s.ItemDrop_FullCharge_L`, `s.ItemDrop_FullCharge_M`, `s.ItemDrop_FullCharge_H` | Charged item-drop animations |

An animation name is not necessarily an activation tag accepted by the native
palette predicate. Inspect its authored expression/tag references before exposing
it as a live trigger. A move animation also does not establish how long a mode,
charge, ammunition count or poison remains active after that move ends.

Resource variables are commonly numeric script IDs rather than semantic labels.
For a new persistent resource, inspect authored reads/writes, resolve the native
operand type and owner, then correlate controlled gains/spends and a mirror match.
Repeat that investigation once per distinct resource, not once per palette rule.
Keep unsupported resources unavailable until the ownership and semantics are proven.

Valentine, Squigly and Black Dahlia have character-resource triggers (palette schema
V8), from read-only runtime correlation in both mirror directions; see
[Character resource investigation](CHARACTER-RESOURCE-INVESTIGATION.md).

| Trigger | Values |
| --- | --- |
| Valentine: Loaded vial | Vial A (purple), Vial B (green), Vial C (orange) |
| Valentine: Loaded vials | No vials, 1, 2, 3 |
| Squigly: Punch (Dragon) charge | Stored |
| Squigly: Kick (Whip) charge | Stored |
| Black Dahlia: Rounds left | Empty, 1–6 rounds |
| Black Dahlia: Next round in chamber | Regular, Buckshot, Laser, Fire, Ice, Electric |
| Annie: Star Power | Active |
| Painwheel: Hatred Install | Active |
| Robo-Fortune: Det Mode (Lvl 3) | Active |
| Ms. Fortune: Head | Attached, Off (headless) |
| Beowulf: Chair | Held, Away (chairless) |
| Robo-Fortune: Heads available | No heads, 1–4 heads |
| Black Dahlia: Empowered | Empowered |
| Peacock: Item Drop charge | Not holding, Level 1–3 (DLL host only) |
| Peacock: Taunt buff (Tenrai Ha) | Not ready, Ready |
| Big Band: Taunt buff (Lvl 1 Blockbusters) | Ready |
| Robo-Fortune: Taunt buff (Headrone Salvo) | Ready |
| Squigly: Taunt buff (Shun Goku Satsu) (candidate) | Ready |
| Cerebella: Taunt buff (cat chance) (candidate) | Ready |
| Parasoul: Taunt buff (Egret line) (candidate) | Ready |
| Eliza: Taunt buff (Lady of Slaughter) (candidate) | Ready |
| Marie: Taunt buff (Dust Bunny) (candidate) | Ready |

Star Power and Hatred Install follow the recorded install flag (flag 25), and Det Mode
follows flag 29. See
"Install supers" in the investigation. Peacock's taunt buff was checked in Training; see
"Lingering taunt effects".

The **Misc** trigger type groups conditions that are not meters or plain move picks.
See the Parasoul section of the resource investigation.

| Misc trigger | Values |
| --- | --- |
| Parasoul: Tears on screen | No tears, 1–5 tears (DLL host only) |
| Parasoul: Tear detonation (Napalm Pillar) | Active during Napalm Pillar |

"Next round in chamber" is computed by the DLL and needs the synchronized DLL host.
Each trigger was validated in game (build 26588330) with a test palette per character: every
value drove its linked recolor, and rule-linked line effects followed their rules.

Beowulf Hype is the first typed amount provider here: completed levels 0, 1, 2 and
3 can be reused by arbitrary rules. Its validation is documented in
[the investigation](BEOWULF-RESOURCE-INVESTIGATION.md). The character resources above
reuse its provider pattern.

Whole-move selection is now a separate implementation track. Its local roster
catalogue, explicit phase membership and remaining runtime/UI work are described
in [Whole-move triggers](WHOLE-MOVE-TRIGGERS.md).
