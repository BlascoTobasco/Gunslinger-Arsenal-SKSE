# Gunslinger SKSE Plugin (`Gunslinger.dll`)

Open-source CommonLibSSE-NG SKSE plugin for **Gunslinger's Arsenal** (Skyrim SE/AE/VR).

## What It Does
1. **Crosshair-Accurate Ballistics (`src/Ballistics.cpp`)**
   - Hooks `ArrowProjectile::UpdateImpl` and `MissileProjectile::UpdateImpl` on first update (`distanceMoved == 0 && livingTime == 0`) for player-fired Gunslinger weapons.
   - Raycasts from `PlayerCamera::cameraRoot` via `bhkWorld::PickObject` to eliminate Skyrim's hardcoded crossbow `f1P/3PBoltTiltUpAngle` upward loft and 1P/3P `MagicNode` parallax without modifying `Skyrim.ini` or vanilla crossbows.
   - Preserves gravity drop on mortars, Thumper canisters, and Quadramill canisters while keeping bullets/bolts flat.
   - Implements **conical multi-pellet shotgun spread** (5–8 independent physical projectiles via `Projectile::Launch`), simultaneous multi-barrel volleys, and instant valid-ammo auto-equip + mismatch enforcement (`TESEquipEvent`).
2. **Unified Impact Perk Engine (`src/Perks.cpp`)**
   - Hooks `MagicTarget::AddTarget` (Family A Staff pistols & staff shotguns), `ArrowProjectile::AddImpact` + `Character::HandleHealthDamage` (Family B Crossbow guns), and `PlayerCharacter::HandleHealthDamage` (`Thick Coat` gun-only guard).
   - Reads `GS_Skill_GunslingingLevel` (`Gunslinger.esp|0xAE0`) directly — eliminates `Variable02` / `Variable10` actor-value pollution.
   - Applies all Gunslinger damage perks (`Gunslinger`, `Walking Arsenal`, `Prone Position`, `Akimbo 1/2/3`, `Duelist's Opening`, `Coup de Grace`, `Quickdraw`, `Dead Man's Hand`, `One Shot One Kill`, `Cold Bore`, `Overwatch`, `Steady Breath III`, `Chamber Check`, `Executioner's Bell`, `Double Tap`, `Sustained Fire`, `Beaten Zone`, `Lucky Shot`) + `Gunsmith's Kit` Round Swap on exact impact.
3. **Native Auto-Loaders (`src/AutoLoader.cpp`)**
   - Hooks `BSAnimationGraphEvent` and `PlayerCharacter::Update` to drive all 11 automatic/burst firearms (*Dourhallow*, *Gatling Gun*, *Cykros*, *Dydima*, *Artificer's Focus*, *Gorgon*, *Heavy Cannon*, *Quadramill*, *Stake Driver*, *Starkwedder*, *Thumper*) with zero background Papyrus polling.
4. **One-Click Firing (`src/Trigger.cpp` + `src/AutoLoader.cpp`)**
   - Fires Family A Staff guns (pistols, revolvers, staff shotguns; excludes *Goldfinger* railgun) and non-auto-loader Family B Crossbow guns on a single click without hold-and-release or Nemesis/Pandora behavior edits, while preserving hold-to-fire automatic fire on the 11 auto-loaders.

## Configuration
All features can be toggled or tuned in `Data/SKSE/Plugins/Gunslinger.ini`.

## Building
Requires CMake 3.21+, Ninja, MSVC (C++23), `vcpkg` (`spdlog`, `fmt`, `simpleini`), and [CommonLibSSE-NG](https://github.com/CharmedBaryon/CommonLibSSE-NG).

```powershell
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT\scripts\buildsystems\vcpkg.cmake" `
  -DVCPKG_TARGET_TRIPLET=x64-windows-static-md `
  -DCOMMONLIBSSE_PATH=path/to/CommonLibSSE-NG
cmake --build build --config Release
```

## License
MIT License — see [LICENSE](LICENSE).
