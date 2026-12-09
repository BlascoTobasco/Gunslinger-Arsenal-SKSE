# Gunslinger SKSE Plugin (`Gunslinger.dll`)

Open-source CommonLibSSE-NG SKSE plugin for **Gunslinger's Arsenal** (Skyrim SE/AE). Companion ESP sources live in `esp-src/` (Spriggit YAML — edit YAML, deserialize, then re-serialize and diff). See `CHANGELOG.md` for release history.

## What It Does

### 1. Ballistics (`src/Ballistics.cpp`)

- MinHooks `Projectile::Launch` for player-fired Gunslinger weapons. **By default (`bCrosshairAimCorrection=false`) the primary shot's LaunchData passes through untouched** — native engine aiming (incl. `autoAim` crosshair convergence) and True Directional Movement steering are preserved; the thunk only read-backs spawn position/angles for capped diagnostic logging (`[Ballistics:aimdiag]`).
- Hooks `ArrowProjectile::UpdateImpl` / `MissileProjectile::UpdateImpl` (vtable slot `0xAB`, `0xAC` on VR) to enforce recorded desired trajectories — velocity enforcement, tick-1 origin snap against Skyrim's unrotated bounding-box advance — for tracked shots. Locked trajectory state is mutex-guarded and copied out before any enforcement.
- **Opt-in crosshair correction (`bCrosshairAimCorrection=true`, off by default):** True Directional Movement target-lock aiming via the TDM plugin API, otherwise a solid-layer-filtered Havok raycast from the live HUD crosshair (`NiCamera::WindowPointToRay` with a one-time Y-origin self-probe, so SmoothCam's moved crosshair is honoured). Includes point-blank origin pull-back so a muzzle past the target still converges. This mode is planned for replacement/deletion (see Known Limitations).
- **Shotgun pellets:** true 3D conical spread (orthonormal basis around the aim direction, sqrt-uniform disk sampling — no Euler-box distortion at steep pitches). Pellets, multi-barrel volleys, and Alchemist's Maw extra globs are spawned from deferred SKSE main-thread tasks, never nested inside a launch on a job thread. Centre direction is re-derived from current aim at task execution when correction is off.
- **Ammo handling:** auto-equips valid ammo when a Family B crossbow is equipped (`TESEquipEvent`), registers mismatched-ammo projectiles for the −75% damage penalty, and HUD-warns on mismatch.

### 2. Unified Impact Perk Engine (`src/Perks.cpp`)

- Hooks `MagicTarget::AddTarget` (Character + PlayerCharacter vtables; Family A staff pistols/shotguns), `Character::HandleHealthDamage` slot `0x104` (Family B crossbow scaling, pellet/Maw-glob normalization, ammo-mismatch penalty), and `PlayerCharacter::HandleHealthDamage` (Thick Coat armed-gun guard). Gunslinger effects are rejected on `NonActorMagicTarget` to avoid phantom-target races. Post-hit effects are deferred through the SKSE task interface with dead-target guards.
- Reads the Gunslinging skill level from global `GS_Skill_GunslingingLevel` (`0xAE0`) directly.
- Applies Gunslinger damage perks (Gunslinger, Walking Arsenal, Prone Position, Akimbo, Duelist's Opening, Coup de Grace, Quickdraw, Dead Man's Hand, One Shot One Kill, Cold Bore, Overwatch, Steady Breath, Chamber Check, Executioner's Bell, Double Tap, Sustained Fire, Beaten Zone, Lucky Shot, Thick Coat) plus Gunsmith's Kit Round Swap (per-hand round globals) on impact.
- **Stealth:** a pre-hit detection cache (polled 4×/s) records actors who cannot perceive the player (`victim->RequestDetectionLevel(player) <= 0`, direction verified live), so undetected-hit bonuses evaluate the pre-shot state rather than the post-hit alert state.

### 3. Native Auto-Loaders (`src/AutoLoader.cpp`)

- Hooks `PlayerCharacter::Update` and the player animation-graph event sink to drive 13 automatic/burst firearms — *Cykros, Dourhallow, Dydima, Artificer's Focus, Gatling Gun, Gorgon, Heavy Cannon, Jurard's Quadramill, Stake Driver, Starkwedder, Dwarven Thumper, Alchemist's Maw, Embermill* — with no Papyrus polling.
- Fires via Skyrim's native aim calculation (`Actor::Unk_A0` from the weapon fire node) with `autoAim=true`, so auto-loaders honour vanilla 1P/3P crosshair convergence, SmoothCam, and TDM target lock. QuickShot perk suppression is managed while an auto-loader is equipped.
- Alchemist's Maw consumes 1 fuel canister per 3 bursts.

### 4. One-Click Firing (`src/Trigger.cpp`)

- Hooks `AttackBlockHandler::ProcessButton` and `ActorMagicCaster` (StartCharge / StartReady / InterruptCast / SetCastingTimer) so Family A staff pistols (excluding *Goldfinger*) fire on a single click without hold-and-release, absorbing premature cast interrupts during the ready window. Default on for pistols (`bOneClickFirePistols`), off for crossbows (`bOneClickFireCrossbows`).

### 5. Unique Weapons (`src/V4Weapons.cpp`)

- **Alchemist's Maw:** hold-bash cycles Flame/Frost/Poison liquid modes (projectile swapped at launch; extra globs use no-pool variants), with live emissive glow sync.
- **Gilded Sovereign** opening salvo (mark + stagger), **Borebreaker** block-break, **Tonal Focuser** hold-charge tiers (projectile swaps), **Trinity Breaker** every-3rd-shot hammer volley, **Chainbound** pellet-burst shackle, **Silver-Blood Heirloom** 3-hit debt, **Embermill** heat gauge + vent, **Alik'r Jezzail** fast projectile, **Shadowmark Carbine** silent subsonic projectile.
- **Stealth trio:** Hushlock / Shadowmark / Sithis's Breath undetected damage bonuses (via the detection cache) and on-kill rewards (Shadow Muffle, Shadow Veil).

## Configuration

All features can be toggled in `Data/SKSE/Plugins/Gunslinger.ini` (`[Ballistics] bCrosshairAimCorrection=false`, `bMultiBarrelVolley`, `bAutoEquipValidAmmo`, `bAmmoMismatchPenalty`; `[Shotguns]` pellet counts/spread/damage multiplier; `[AutoLoader] bEnableNativeAutoLoaders`; `[Perks] bEnablePerkEngine`; `[Controls] bOneClickFirePistols=true`, `bOneClickFireCrossbows=false`).

## Known Limitations

- **Family B damage hook (open):** `Character::HandleHealthDamage` fires for player hits on creatures, but its gate required positive damage while vanilla sends negative — crossbow scaling never applied (sign flip added 2026-12-09). Player arrow/explosion damage to humanoid NPCs produces no CH entries at all (guard hits), so NPC-side Family B scaling still needs a ProcessImpacts-side hook (probed 2026-12-09: runs on BSJobs job threads, called every tick per projectile). Separately, the MagicTarget vtable slot was observed overwritten after DataLoaded by another plugin (thunk fired twice at load, then never again all session); a slot guard now re-detects this, logs the overwriting module, and re-asserts chained.
- **Alchemist's Maw stability (open):** three incidents during sustained poison-mode fire on kill (heap corruption `0xC0000374`, one pure hang). Mitigations deployed — no-pool extra glob variants, hazard Limit 4 / Lifetime 4 / Interval 2, armor-melt effect removed from the poison pool spell — are **unproven**; repro with Trainwreck enabled is pending. Next step if it recurs: strip PlacedObject pools entirely.
- **Aiming (Phase 3 pending):** with crosshair correction off (default), deferred pellets/volleys do not receive the engine convergence the primary shot gets (`autoAim=false` on extras), and 1P crossbow spawn offset / 3P TDM-lock pitch gaps are known. Planned: `Unk_A0` convergence for Arrow primaries, mirrored into deferred extras, and deletion of the latent ON-mode raycast machinery.

## Building

Requires CMake 3.21+, Ninja, MSVC (C++23), vcpkg packages `spdlog`, `fmt`, and `minhook`, plus [CommonLibSSE-NG](https://github.com/CharmedBaryon/CommonLibSSE-NG) — either set `COMMONLIBSSE_PATH` (environment variable or CMake option) or clone it into `extern/CommonLibSSE-NG` (it is not vendored in this repo).

```powershell
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT\scripts\buildsystems\vcpkg.cmake" `
  -DVCPKG_TARGET_TRIPLET=x64-windows-static-md `
  -DCOMMONLIBSSE_PATH=path/to/CommonLibSSE-NG
cmake --build build --config Release
```

## License

MIT License — see [LICENSE](LICENSE).
