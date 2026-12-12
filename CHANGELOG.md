# Gunslinger — Version Log

Tracks releases and post-release bugfix intake. Newest first.

## v4.1.1 (2026-12-12) — DLL-only hotfix

- **Fixed:** crash on loading a save (stack overflow, `0xC00000FD`, in the `MagicTarget::AddTarget` hook) reported by two users on v4.1.0. The MT/CH "slot guard" re-asserted our vtable hooks on the first player update; when another plugin had wrapped the same slot (chaining to our hook) this created a call cycle. The slot guard is removed entirely.
- **Hardening:** the `AddTarget` and `HandleHealthDamage` hooks drop the call and log once if re-entered more than 8 deep on one thread, so a hook cycle with another plugin can no longer overflow the stack.
- **Log:** startup line now reports the real version.
- No ESP or asset changes; drop `Gunslinger.dll` over v4.1.0.

## v4.1.0 (2026-12-10)

- **New:** Reconifex (coil-caged siege rifle, hold-bash fire-mode switch: automatic repeater / single gold slug x3). Sold by high-level blacksmiths from level 20 (no forge recipe). Auto mode uses the Gatling Gun shot sound.
- **Retextures:** Karris, Winter's Woe, Reconifex, Rosemary get orientation-compensated albedo (baked top-lighting lifted on undersides) on top of the v4.0 tone curve. Ordan reverted to its v4.0.1 mesh and textures. Rosemary mesh rolled 180 degrees about the bore and re-seated so the hand holds the grip.
- **Autoloader sound:** one fixed positioned shot-sound path (`[AutoLoader] iSoundVariant`, default 1) instead of cycling variants per shot (alternate shots were silent); feed timer carries frame overshoot so Gatling/Reconifex hold their designed rate.
- **Skill:** XP `improveMult` 0.07 (about 1,300 shots to level 40, 4,500 to 60, 15,000 to 90). Level global is now a Short so Custom Skills Framework shows the engine "Requires N" line; hand-typed requirement text removed from perk descriptions.
- **Perks:** AoE perks (No Witnesses, Shockwave, Crater) now fire on killing blows; shotgun post-effects run once per shot instead of once per pellet; Overwatch knockdown no longer lost to higher tiers; Steady Breath III no longer consumes the stand-still window; Kit II gates the shock-round explosion; No Witnesses fear spell no longer spreads from each target.
- **Effects:** Rosemary Sedate/Frenzy effects delivery matched to their spells; Hushlock/Shadowmark projectiles set to Silent; Silver-Blood description matches the kill-only gold payout.
- **Distribution:** Explosive Rifle Bullets, Explosive Shotgun Shells and Explosive Canisters added to dungeon loot and blacksmith ammo shelves.

## Unreleased — SKSE fix rounds after v4.0.1 (2026-12-09, live retest pending)

Deployed ESP `1009` records (SHA-256 prefix `A314BF04EA1F`); `esp-src/` is now tracked in this repo and reconciled to the deployed ESP (live projectile speeds 5400–6500 are intentional — do not rebuild from stale values).

- **Perk/weapon effects:** Gilded mark+stagger split-deferred casts; instant-enchant per-pellet scaling in the MagicTarget hook; stagger conditions removed from `AF4`/`B81`; Maw glob damage ×⅓ at the Character hook (see CH note below); Overwatch/Steady stationary-window consumption; Quickdraw draw-only; Lucky once-per-counted-hit; Shockwave II 300u; Bell III honours `bellRange`; independent Duelist/Akimbo marks; Coup de Grace III kill-spread; Hunt/Tonal windows; Borebreaker full-stamina block-break; Chainbound 0.35s window; Kit II/III tier gating; AutoLoader fire-node parity; deferred pellets re-derive spread centre from current aim when crosshair correction is OFF.
- **Stealth fixes (verified live):** `RequestDetectionLevel` argument direction corrected (`victim->RequestDetectionLevel(player)`) plus a pre-hit detection cache, so Hushlock/Sithis/Shadowmark/Cold Bore bonuses can actually fire.
- **Character hook diagnostic (open):** the `HandleHealthDamage` (slot `0x104`) thunk installs correctly and fires for NPC attackers, but produced **zero** player-attacker entries in the diagnostic session despite confirmed player crossbow hits — player `ArrowProjectile` damage appears to bypass `HandleHealthDamage`. Family B scaling may need a ProcessImpacts-side hook. `[Perks] CH player-entry` gate logging (cap 25) is in this build to confirm on next launch.
- **Maw safety mitigations (poison freeze x3, unproven):** extra globs use no-pool projectile variants (pool placements ~24/s → ~8/s); hazards Limit 4 / Lifetime 4 / Interval 2; `MGEFV4AlchArmorMelt 000C16` removed from poison pool spell `000C17`. Next step if it recurs: strip PlacedObject pools entirely. Crash signature is heap corruption `0xC0000374`.
- **Aiming (known open, Phase 3 designed, not implemented):** live config `bCrosshairAimCorrection=false` (ON-mode raycast is latent); 1P crossbow spawn offset has no convergence for deferred pellets (`autoAim=false`); 3P pitch gap is TDM-lock geometry. Plan: `Unk_A0` convergence for Arrow primaries, mirror into deferred extras, delete ON-mode machinery.
- **Diag probe:** rebuilt as DLL-granted Ability (`000C4A`/`000C4B`); deferred grant retry in first PlayerUpdates (PostLoadGame grant misses).
- **Post-audit easy fixes + thread probes (2026-12-09, built/deployed, live retest pending; DLL SHA-256 `8BB6901E…78E2` (supersedes `F9DD61BB…EF3`, whose ProcessImpacts probe crashed on `BSSimpleList::front()` of empty impact lists — now empty()-guarded)):** Coup de Grace III task now queued even on synchronous kills; auto-loader stop paths clear `autoActive` + held-right (fixes 60 Hz `attackStop` spam on mag-empty/overheat/dry-fire); Ballistics diagnostics no longer touch camera/screen APIs on job threads (impact projection and aimdiag deferred to main-thread tasks; aimdiag now logs sign-corrected `postPitchUp`/`pitchGap`); desired-trajectory entries erased on spawn and on impact-log consume (recycled-FormID hijack fix); write-only pellet/mismatch registries deleted; Tonal hit-tier window aligned to the 1.5 s launch window. Passthrough `[Probe]` hooks log thread IDs at `ProcessImpacts` (Arrow/Missile, slot `0xAC`), MagicTarget entries, and animation events to settle thread-affinity questions before the Family B hook redesign.
- **Live probe results + follow-up fixes (2026-12-09 late, DLL SHA-256 `CCFA596B…00BA`):** ProcessImpacts runs on rotating BSJobs job threads, called every tick per projectile (probe hooks now removed, data captured). CH hook *does* fire for player hits on creatures — Family B scaling was blocked by a sign bug (`a_damage > 0` gate vs vanilla's negative damage), now flipped around the scaling block. MagicTarget thunk fired twice at load then never again all session (incl. vanilla spells, all victim types) — treated as a post-DataLoaded slot overwrite by another plugin: new slot guard re-checks MT/CH slots at load checkpoints, logs the owning module, and re-asserts chained. AnimEvent sink registration now retried with the grant retries (was dead after save-load). Retest pending: MT probe entry on a Flintlock hit + slot-guard log line.
- **Continuous MT slot guard (2026-12-09 late, DLL SHA-256 `C9B4F5BF…D80A`):** checkpoint-only guard found slots intact at ~30 s while MT stayed silent on all projectile hits (AnimEvent + CH sign fixes verified live same night; `[Perks] CH gate passed (first)` observed). Guard now checks every PlayerUpdate and at every Gunslinger launch, re-asserts chained on every detection (warn-capped per slot), and logs intact state at ~30 s. Retest pending: `[Probe] MT entry` on a Flintlock hit and/or a slot-overwrite warning naming the module.

## v3.2.0 - Skill leveling, Perk Tree, Round Swap, VATS CTD, and Weapon Effects Overhaul (2026-12-02, RELEASE)

**ESP:** `Gunslinger.esp`, `218,314 B`, **855 records**, ESL-flagged (`0x200`), FormID range `0x0800`–`0x0B8C` (+ 2 vanilla `OTFT` overrides),
SHA-256 `84335EA76034CAD7C99CBEB0F2951E01B6DC58C41115008FA8BB6C3D6D82A09F`.
Dev copy (`D:\MO2\mods\Gunslinger\Gunslinger.esp`): `218,458 B`, **856 records** (retains `GS_Quest_PerkProbe` `000AE7`),
SHA-256 `F594DCAEACFB8B9A6F84416DD37F7629715F5895F02BBDD126345B2710313CA8`.
Spriggit (`0.41.0` `-u true`) round-trip verified with **0** content diffs across both builds.

**Archive:** `D:\dist\Gunslinger's Arsenal v3.2.zip`, `823,652,666 B` (`785.50 MiB`), **772 files** (`39` compiled `.pex` scripts; `0` `Scripts/Source/` files; `0` `meta.ini`), `testzip()` PASS,
SHA-256 `1442B2D2C950826A352C9164349BA66BD98BC5B487E220832972FDB867B3A053`.

### Fixes in v3.2.0

- **Skill leveling & Gunslinging perk tree (`000AA0`–`000B80`):** Fixed CSF level gating (`GreaterThanOrEqualTo` across all nodes, root `000AA0` unlocked at level `0`, all 64 nodes purchasable immediately with vanilla perk points); fixed `EPMagic_SpellHasKeyword` (`func 693`) + multi-tier anti-stacking; added `GS_Quest_PerkMaint` (`000B80`) Player alias to restore animation event hooks and sync `Variable02` (`GS_Skill_GunslingingLevel`) across loads/menus/trainer/console edits; replaced `GetCombatTarget()`/`GetCurrentCrosshairRef()` with non-latent aim-cone targeting.
- **Round Swap visibility & perk audit fixes (`Pass #2`):** Converted all `SpeedMult`/`DamageResist`/`ResistMagic` debuff MGEFs to `PeakValueModifier` (`Hostile|Recover|Detrimental`, positive magnitude); added `FXPersist` + `Duration >= 1` for visible round shaders (`Frost`/`Incendiary`/`Shock`/marks); converted AoE rounds to `TargetActor` with foot-unit radii; fixed Mutagen `GetIsReferenceConditionData` `Target:` serialization on `000AF4`/`000AF5`/`000B81`; refreshed form resolution in `GS_PerkCoreScript.EnsureInitialized()`.
- **VATS ranged killcam CTD fix (`Pass #3` — `SkyrimSE.exe+06BCCA0`):** Switched 16 offensive `MGEF`-only projectiles from `Type: Arrow` (`64`) to `Type: Missile` (`1`) and split shared `000807`/`00080F` into `000B83`/`000B84` `Missile` clones for `MGEF`s while keeping `000807`/`00080F` `Arrow` strictly for crossbow `AMMO`, eliminating the `Actor::ProcessVATSAttack` NULL-weapon dereference crash on lethal shots.
- **Full custom weapon effects & scripts pass (`Pass #4`):**
  - Fixed all **21** remaining armor/resist/speed debuffs (`PeakValueModifier` + positive magnitude) and set `ActorValue: DamageResist` on *Goldfinger* (`0009C8`).
  - Fixed **12** `GetDistanceConditionData` conditions (`Target: 000014:Skyrim.esm`) on *Frostcrag*, *Lawman's Cane*, and *Goldfinger*.
  - Converted all **6** equipped-passive `Ability` spells (*Balgruuf's Sidearm*, *Bonecutter*, *Imperial Dragon Rifle*, *Seer*, *Stormcloak Hero Rifle*, *Sybaris*) to `ConstantEffect` (`NoDuration`, `Duration: 0`) + `AddSpell`/`RemoveSpell`, and fixed *Seer* (`00098B` / `00098C`) to `Archetype: DetectLife` (`HitShader: 000146`, `Magnitude: 150`, `GetDead == 0`).
  - Fixed *Stake Driver* (`000990`/`0009C0` `ComparisonValue: 1` + flags), *Artificer's Focus* (`0009BC` `RunOnType: Target` tier gating + removed `NoRecast`), *Focus*/*Goldfinger* temper recipes (`0009BF`/`0009CF`), *Lawman's Cane* (`0009A2` outlaw factions only), *Harpooner* (`000982` `dur=6` + wired `000983` `dur=8`), *Sunbird* (`000A2E` `dur=6`, `000A2F` `dur=4`), *Shrike* (`000B89` conditional stagger), *Exakios* (`000889` `EnchantmentAmount: 600`), *Matchbox/Pepperbox* (`000808` removed `NoRecast`), *Mortar/Bash* MGEFs (`Hostile|Detrimental`), and silent explosion `Sound1` fields.
  - Wrapped 3 script `Sound` properties in `SOUN` records (`000B85`–`000B87`), replaced vanilla `05B452` & `03EB1B` with owned `000B88` (*Devil Ranger* `Aimed` `SoulTrap`) & `000B8C` (`MarksmanPowerModifier`), moved *Devil Ranger* ghost combat/15s cleanup onto `GS_SpellDevilRangerGhostTimer` (`000B8B` / `GS_DevilRangerGhostTimerScript`), scaled `GS_AdvancedRampScript` (`8.0 * stacks`), refunded *Gorgon* ammo on unequip, fixed Fleshbound *Harvest Flesh* (`NoDeathDispel`) + *Carnage Charge* (`000B68` 2 condition tabs on `GetEquipped(000B44)`), and added save-reload auto-loader bounce in `GS_PerkMaintAliasScript`.

## v3.0.0 - Gunslinging skill tree, seven new guns (2026-11-12, RELEASE)

**ESP:** `Gunslinger.esp`, 195,706 B, **772 records**, ESL-flagged, next object id `0xB2D`,
SHA-256 `89902B5C29E434DC...`. The dev copy keeps one extra record (the `GS_Quest_PerkProbe`
harness) at 195,850 B / 773 records; the probe is stripped from the ship ESP only.
Spriggit round-trip byte-identical across 774 files.
### New requirements in v3.0

| mod | version tested | why |
|---|---|---|
| **Custom Skills Framework** | 3.1.0 | the `Gunslinging` skill, its AVs and every perk node live here. Without it the tree does not exist and `CustomSkills.AdvanceSkill` is a no-op |
| **Custom Skills Menu - A Custom Skills Framework Unified Menu** | 1.1.7 | supplies `metaSkillMenu.esp` and `tweenmenu.swf`, the menu host |
| **Denji - A Custom Skills Menu Update** | 1.4.1 | overrides the menu SWF and adds the Lua that reads `CustomSkills/*.json` and derives the menu name from the filename |

Carried over from v2.0, unchanged: **SkyPatcher** (leveled lists and vendor containers), **SPID**
(NPC targeting), **Open Animation Replacer** (gun animation submods).

**Not required: UIExtensions.** Round Swap uses two vanilla `Message` records
(`GS_MESS_RoundHand` and the three `GS_MESS_RoundT1/2/3` tier lists), not a UIExtensions list
menu. UIExtensions appears in `V3_RESEARCH.md` only as a possible future upgrade.

The mod ships everything else it needs: `SKSE/Plugins/CustomSkills/Gunslinger.json` and
`meshes/Interface/Gunslinger/GS_PerkSkydome.nif`.

**Mod folder:** `Gunslinger's Arsenal` staged from the tested dev tree, 739 files after the probe
removal (740 dev files minus the probe `.pex` and `.psc`), verified against dev by hash.
**Archive:** `D:\dist\Gunslinger v3.0.zip`, 738 entries, `meta.ini` excluded,
SHA-256 `FCB725FC2296E589C2D3AAB990FB973C37B711F7160176CFED658B7E99E2AC90`.

### Custom skill (new)

`Gunslinging` via Custom Skills Framework: 64 perk nodes, its own skydome
(`Interface/Gunslinger/GS_PerkSkydome.nif`), opened through Custom Skills Menu. Skill id
`Gunslinging`, level GLOB `AE0`, `useMult 0.6`, starting level 15, root perk gated at 20.
Guns carry `Skill: -1`, so the engine awards no skill XP; `GS_SkillXPScript` is the only source,
driven by `arrowRelease` (crossbow family) and `MRh/MLh_SpellFire_Event` (staff family).

### Seven v3.0 weapons

Crude Matchlock (staff, Forsworn), Officer's Sidearm (staff, CW command), Noble Duelling Pistol
(staff, vampires/Thalmor), Reaver Blunderbuss (crossbow, Solstheim), Militia Rifle (crossbow, hold
guards), Monster Hunter Carbine (crossbow, Silver Hand), Dawnguard Guillotine Gun (2H axe, Dawnguard).
20 records at `0xB19`-`0xB2C`. Staff pistols clone the full WEAP/ENCH/MGEF/STAT chain; long guns
clone WEAP/STAT only. Donor rider effects were dropped so a common gun does not inherit the unique
it was cloned from.

### Distribution

`SkyPatcher/leveledList/Gunslinger-v3.ini` carries only the ammo-free guns - Crude Matchlock into
`LItemForswornWeaponBow` (4.0%, level 12), Dawnguard Guillotine Gun into `LItemDawnguardWeaponAny`
(33.3%, level 25) - plus Solstheim bandit loot and blacksmith stock for the rest.
`GunslingerV3_DISTR.ini` carries the faction kits, because a leveled list grants a weapon OR ammo,
never both: Officer's Sidearm to CW high command (60%), Noble Duelling Pistol to vampires (25%,
level 15) and Thalmor (40%, level 12), Monster Hunter Carbine + 20 rounds to the Silver Hand (30%,
level 10), Militia Rifle + 20 rounds to the 13 hold guard factions (20%, level 10), Reaver
Blunderbuss + 10 rounds to `DLC2EncBandit*` (30%, level 10).

### Fixes in this release

- **Every perk-hook spell was landing on the player.** `CastOn` called
  `s.Cast(tgt, pl)` but the signature is `Cast(akSource, akTarget)`, so marks, staggers, fear,
  prone and round effects were cast *from* the enemy *at* the player. This caused the self-slow,
  the invisible debuff stacking, and why enemies never showed frost or marks. Now `s.Cast(pl, tgt)`.
- **Officer's Sidearm had no model.** The mesh was written as `GS_V3ImperialSidearm.nif` while the
  WEAP and its first-person STAT both referenced `GS_V3OfficersSidearm.nif`. Not only invisible in
  both views - firing a null-model weapon was the crash reported against a wolf.
- **Culverin textures replaced.** The Strikethrough Rifle diffuse was rebaked; the stock butt sampled a flat
  grey island (181,181,181) at u 0.12-0.24, v 0.85-0.91. That island is now black. All four
  maps (`gs_strikethrough_{d,n,s,m}.dds`) replaced from the remake set, BC7 with full mips.
- **Knockback is family-scaled.** `PushActorAway` was a flat 90 (and 45 in `Knockdown`), which threw
  targets ~30 m. Now pistol 6 / rifle 10 / shotgun 18 / heavy 24, with a floor of 10 for a
  knockdown so a pistol still puts the target on the floor.
- **Steady Nerves was unreachable and ungated.** The root node still linked to the retired
  `RangeTime` id, leaving the replacement node out of the graph, and its perk had no
  `HasPerk(Gunslinger)` prerequisite. Both fixed; the tree now has 64/64 reachable nodes, no
  dangling links and no cycles.

### Known limitations

- **First person is unchanged.** `VERIFIED_ENGINE_TRUTHS.md` §7.20/§7.23: the 1P mesh drives third
  person too, so the two views cannot be tuned independently through the mesh, and the weapon node's
  translation cannot be baked into an animation. Family B (crossbow) guns are awkward in FP; this is
  accepted, see `FIRST_PERSON_PLACEMENT.md`.
- The seven v3 meshes are 7.6k-13.8k tris each (~81k total), about 3x a vanilla hero weapon. A
  decimation pass to ~4k is specified but not done.
- `audit_gun_distribution.py` does not follow template/leveled-NPC chains, so Forsworn distribution
  is verified by list flags only.


## v2.0.1 - tracers, distribution, mortar damage (2026-11-10, PATCH)

**Archive:** `D:\dist\Gunslinger's Arsenal v2.0.1 Patch.zip` — 51,017 B, 6 entries,
SHA256 `608ef287936ab875bc2686c5b606f5b22bf6f1f8b62c9e9260a3bc942a8357e1`.
**Applies to:** `Gunslinger's Arsenal v2.0.zip`. This is a patch, not a full mod - the BSA
archives, scripts, sounds and animations are unchanged and not included.
**ESP:** `Gunslinger.esp` md5 `47c0c536834f610ab495d8b8a68fb9dc`, 160,950 B, 635 records,
ESL flag preserved, masters Skyrim.esm + Update.esm.

Manifest: `Gunslinger.esp` (replaced), `SKSE/Plugins/Gunslinger_DISTR.ini` (new),
`SkyPatcher/leveledList/Gunslinger.ini` (replaced), `SkyPatcher/npc/Gunslinger.esp.ini`
(neutralised to a comment-only stub), `meshes/Weapons/Gunslinger/projectiles/GS_BulletTracer.nif`
(new), `textures/gunslinger/projectiles/gs_bullettracer.dds` (new).

### Tracers

No projectile in the mod ever had a tracer, and vanilla Skyrim has exactly one in the whole game
(`MG07StaffProjectile`). `PROJ` has no second model slot — `Tracer Chance` only makes the
projectile's own model read as a streak — so the model is the tracer. New 4-quad ribbon
(280 u along +Y, additive `BSEffectShaderProperty`, emission `(1.0, 0.86, 0.62) x 2.4`) applied to
14 bullet/shell projectiles with `TracerChance: 1`. The Ballista keeps its bolt mesh and gains the
flag only. Energy projectiles and slow lobbed ordnance keep their bespoke models.

### Distribution

`LItemBanditWeaponMissile` is the one **Use All** list in the bandit chain (it supplies an archer's
bow *and* arrows from one entry). Nine guns had been injected into it, so every archer received all
of them; worse, with `LVLF` bit `0x01` clear the list collapses to the highest eligible tier, so at
level 24 every archer got a Heavy Ballista and lost his bow. Archers now get no guns.

Guns are injected into leaf lists only: bandit 1H/2H melee 8.3%, boss 1H/2H 25%. Rank and file only
receive ammo-free guns (staff pistols, 2H-axe guillotine guns). Ammo moved out of weapon lists.

Four wrong FormIDs corrected: `00087782` is `LootBanditWeapon50` (not "LootBanditChest"),
`0003DF1F` is `LItemBanditBossMace`, `0003DF23` is `LItemBanditBossGreatsword`, and `00046051` is
`LItemSoldierSonsSword` — that last one was handing the boss-tier bandit pool (Damascus Shotgun at
level 35 plus 15 Ballista Bolts) to every Stormcloak soldier's sword slot.

Civil War soldiers were unreachable by leveled lists at all: Imperial soldiers carry a hardcoded
`Imperialsword` and Stormcloak rank and file a hardcoded `IronGreatsword`, with no `LVLI` in the
path. Every NPC grant now runs through SPID (`Gunslinger_DISTR.ini`), which edits actor inventories:
rank and file by faction at 35% deterministic plus 10 rounds always, veteran sidearms at level 20+,
high command with the Dragon/Hero rifles.

Three NPC targets in the old SkyPatcher npc config were broken: `0198B2`/`0CD6DD` (Tullius) are not
NPC records, `01412A` (meant to be Galmar) is **Elda the innkeeper**, and `01B135` is not an NPC
either. Tolan and Carcette also had the Stake Driver, a crossbow, with no ammunition.

### Mortar damage

A guillotine bash returned 10 damage in a 321 radius with force 20 — half a sword swing and no
stagger, for one Mortar Shell. `ExplMortarShellImpact` `000822` is now **40 dmg / r320 / force 500**;
`ExplMortarPistolBlast` `00087B` (the Mortar Pistol's only damage source, since its WEAP is
`Damage 0`) is **30 dmg / r321 / force 300**. `ExplMortarFallbackBlast` stays at 2 by design.

### Save safety

No records added or removed; only field values inside existing records changed. Load order position,
masters and FormIDs are untouched. SkyPatcher and SPID are load-time only and leave nothing in the
save, and no Papyrus scripts changed.

## v2.0 - full release (2026-11-04)

**Archive:** `D:\dist\Gunslinger's Arsenal v2.0.zip` — 679 MB.

Baseline for the v2.0.1 patch above. ESP md5 `4f1b5ae75ed431cde1dee0b1191f7099`, 160,971 B.

## v1.11 - pistol rebalance (2026-10-21)

**Archive:** `D:\Dist\Gunslinger's Arsenal v1.11.zip` — 510.1 MB, 177 entries,
SHA256 `ea5cb380f7f07fb4f88461ae09e8b376b96da96db14bcd521c03e9be453b3b9a`.
**ESP:** `Gunslinger.esp` md5 `cb6a8496e5f458f3ab8b79e1247b0709`, 133,056 B, 525 records,
ESL flag preserved, masters Skyrim.esm + Update.esm.

### Why pistols needed a rebalance

Family A staff pistols have **no scaling path at all**: no WEAP `BasicStats.Damage`
(so no skill multiplier, and tempering multiplies zero), no `MagicDamage*` keyword
(so destruction damage perks never see them), and spell magnitude is never scaled by
skill. A pistol's number was frozen at its authored value for the whole playthrough,
while Family B crossbows scale three ways — WEAP damage x Archery, + ammo damage,
+ smithing.

### What was tried and rejected — the hidden Marksman perk

Three iterations, all failed:

1. **First shape crashed on draw.** `EPMagic_SpellHasKeyword` was in condition tab 0,
   which is evaluated outside a spell context (the perk-list refresh `AddPerk` causes,
   and weapon draw), so it read a null spell. Crash log: `call [rax+0x20]`,
   `rax = 0x006400640000000A`, `BGSKeyword [0xFE6E6A31]`,
   `BGSEntryPointPerkEntry*` in the stack.
2. **Tab order fixed** — `PRKC 00` skill / `PRKC 01` keyword, byte-for-byte the
   vanilla `AugmentedFlames` shape, plus `RunOnTabIndex` (without it Mutagen
   serialises every group as `PRKC 00`). Crash gone, but **no scaling in game**:
   Archery 1100 changed nothing, so the keyword condition never matched for staff
   casts and all five entries failed.
3. Conclusion: `ModSpellMagnitude` + `EPMagic_SpellHasKeyword` does **not** gate
   reliably on a staff-cast enchantment. Removed entirely — perk, keyword, the 28
   MGEF keyword tags, and the `AddPerk` plumbing in `GS_RewardScript`.

`MagicSkill` stays **Archery** on all 51 pistol-exclusive MGEFs, so pistols still
level the skill they are thematically tied to.

### Flat damage instead

With the value fixed for the whole playthrough it is set high enough to stay useful
without beating a fully scaled crossbow. Crossbow top end (Frostcrag 55 + ~10 ammo,
x1.5 at Archery 100, plus smithing) stays clearly above these.

| pistol | per projectile |
|---|---:|
| Common Flintlock | 28 |
| Mortar Pistol | 30 |
| Ivory Flintlock / Advanced Pistol | 32 |
| Ordan | 34 |
| The Ghoul | 36 |
| Rosemary | 38 |
| Matchbox Flintlock | 3 x 12 (36) |
| Devil Ranger | 22 + 22 (44) |
| Eurus / Sunbird | 45 |
| Glintstone | 48 |
| Pepperbox Flintlock | 4 x 13 (52) |
| Alixe / Seer / Balgruuf's Sidearm | 50 |
| High Queen's Stiletto | 55 |
| Riftbreaker | 60 |
| Goldfinger | 65 |
| Exakios | 70 |
| Emperor's Hand | 38 + 38 (76) + 120 execute |

Verified in-binary: **21/21** enchantments at the values above, 525 records, **no PERK
record**, no `GS_KYWD_PistolShot`, 51 MGEFs at `MagicSkill: Archery`, ESL flag intact.

### Packaging

BSA holds **377 files** (147 meshes + 230 textures), compressed, format v0x69, archive
flags `0x00000087`, file flags `0x00000003` — the same shape as the v1.1 archive.
Kept **loose** deliberately:

- `meshes\actors\character\animations\OpenAnimationReplacer\**` — 85 `.hkx` + 15 OAR
  `.json`. Animations must never be archived.
- `Scripts\` 38, `SKSE\` 3, `sound\` 33.

Verified: **553/553 files** match the dev mod exactly, zero missing and zero extra
(v1.1 shipped short of scripts and sounds); zip CRC passes on all entries.

### Deferred

**Ammo Swap** (per-hand ammo types) is designed but not built — see
`AMMO_SWAP_DESIGN.md`. Three rules do not map onto a staff-cast weapon
("+25% of final damage" needs a perk multiplier not a record magnitude; spells
already ignore armour so "ignore 50% armour" must become a `DamageResist` debuff;
"explosion equal to final damage" cannot read final damage at impact). Collaboration
with the OHCF author is the likely path.

## v1.1 — Remodel + arsenal expansion (2026-10-19, `dist/Gunslinger-v1.1.zip`)

Full remodel program: every gun mesh re-authored lean + fresh PBRify bakes (Karris-class 50k verts gone).
New guns: Incarnon trio (Atronis/Cykros/Dydima), Bonecutter, Faction Uniques (Sunbird/Stake Driver) —
57 arsenal entries. Atronis reworked into a single-shot Fus-style sound cannon (voicepush script +
ShoutArea wave, autoloader removed as broken). Whiteout fixes: NIF spec/env tame ×2 (1.0/1.0 →
0.22/0.25), hot specular maps darkened at intake, full diffuse ×0.5 test (revert staged).
Exakios render crash fixed (glow slot removed — it bound specular as BackLighting). Guillotine blades
re-seated twice per tests (final: −X), Bonecutter ×2 size. BSA rebuilt (372 files, round-trip
verified) + loose ESP/Scripts/SKSE/OAR-side files; zip integrity OK. ESP `929e0a28`, ESL-flagged.

Fixed from intake: Karris bounds refit; sheen cause confirmed (see entry below, now shipped as the
tame passes); guillotine orientation (user-verified twice); Bonecutter invisible (missing 1P file in
live tree); Cane/Riftbreaker family corrections; Riftbreaker slug + dead slug record cleanup.

## v1 — Initial release (2026-10-17)

52 weapons across 4 families (Staff pistols, Crossbow rifles, Crossbow shotguns, TwoHandAxe guillotine guns), 6 ammunition families, forge/temper recipes, leveled-list + vendor distribution (SkyPatcher/KID), 33 quest-reward grants via `GS_RewardScript`, ESL-flagged ESPFE (`Gunslinger.esp` + `Gunslinger.bsa`).

### Reported bugs (post-release intake — move to Fixed when shipped)

- [2026-10-18] Weapons auto-added on load — BY DESIGN (`GS_RewardScript` retroactive quest rewards). No action.
- [2026-10-18] Karris inventory-render CTD — NO DEFECT FOUND in file (NIF parses, 2×BSTriShape, 50,610 verts finite, normals+UVs present, no NaN/Inf; all 3 DDS valid 2048/mips/DXGI; footer intact; 1P twin identical). Real defect fixed alongside: ObjectBounds were template garbage half the mesh size → refit to extents. Most likely reporter-side or one-off; remodel replaces the file anyway. Reopen ONLY with a crash log showing the fault address.
- [2026-10-18] Animations don't line up on all guns — user-side OAR setup per reporter. No action unless reproduced on clean profile.
- [2026-10-18] Weird sheen on textures — FIXED in v1.1 (NIF-side spec/env tame, not texture-side: `Spec_Str` 1.0→0.22, `Env_Map_Scale` 1.0→0.25 arsenal-wide + hot `_s` darkened at intake + diffuse ×0.5 test). NOT PBR-in-normals (measured: deployed `_n` == baked source within BC7 noise, green correlation +0.9–1.0, alpha opaque 255 everywhere). Cause was bright specular maps arsenal-wide (means 90–180) + envmap + community shaders.
