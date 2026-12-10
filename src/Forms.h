#pragma once

namespace Gunslinger
{
	enum class GunFamily : std::uint8_t
	{
		None = 0,
		Pistol,
		Rifle,
		Shotgun,
		Heavy
	};

	enum class AmmoCategory : std::uint8_t
	{
		None = 0,
		Rifle,
		Shotgun,
		Mortar,
		Thumper,
		Gatling,
		Ballista,
		Missile,
		Alchemical,
		Flesh
	};

	struct AutoLoaderConfig
	{
		RE::TESObjectWEAP* weapon{ nullptr };
		float              interval{ 0.25f };
		std::int32_t       roundsPerFeed{ 0x7FFFFFFF };
		RE::BGSSoundDescriptorForm* windDownSound{ nullptr };
	};

	struct Forms
	{
		static constexpr const char* kEsp = "Gunslinger.esp";
		const RE::TESFile*           plugin{ nullptr };

		// Keywords
		RE::BGSKeyword* kwPistol{ nullptr };
		RE::BGSKeyword* kwRifle{ nullptr };
		RE::BGSKeyword* kwShotgun{ nullptr };
		RE::BGSKeyword* kwHeavy{ nullptr };
		RE::BGSKeyword* kwMGEFPistol{ nullptr };
		RE::BGSKeyword* kwMGEFShotgun{ nullptr };
		RE::BGSKeyword* kwMortarRifle{ nullptr };
		RE::BGSKeyword* kwThumper{ nullptr };
		RE::BGSKeyword* kwGatling{ nullptr };
		RE::BGSKeyword* kwBallista{ nullptr };
		RE::BGSKeyword* kwMissile{ nullptr };
		RE::BGSKeyword* kwMR{ nullptr };
		RE::BGSKeyword* kwFB{ nullptr };
		RE::BGSKeyword* kwWS{ nullptr };
		RE::BGSKeyword* kwSY{ nullptr };
		RE::BGSKeyword* kwDOM{ nullptr };
		RE::BGSKeyword* kwDEM{ nullptr };
		RE::BGSKeyword* kwAlchemistMaw{ nullptr };
		RE::BGSKeyword* kwActorUndead{ nullptr };
		RE::BGSKeyword* kwActorVampire{ nullptr };
		RE::BGSKeyword* kwActorDwarven{ nullptr };
		RE::BGSKeyword* kwActorGhost{ nullptr };
		RE::BGSKeyword* kwActorAnimal{ nullptr };

		// Globals
		RE::TESGlobal* skillLevel{ nullptr };
		RE::TESGlobal* globQuickShotSuppressed{ nullptr };
		RE::TESGlobal* roundLeft{ nullptr };
		RE::TESGlobal* roundRight{ nullptr };

		// Perks
		RE::BGSPerk* pkGunslinger{ nullptr };
		RE::BGSPerk* pkSteadyNerves{ nullptr };
		RE::BGSPerk* pkThickCoat{ nullptr };
		RE::BGSPerk* pkLucky{ nullptr };
		RE::BGSPerk* pkDuelist1{ nullptr };
		RE::BGSPerk* pkDuelist2{ nullptr };
		RE::BGSPerk* pkDuelist3{ nullptr };
		RE::BGSPerk* pkKit1{ nullptr };
		RE::BGSPerk* pkKit2{ nullptr };
		RE::BGSPerk* pkKit3{ nullptr };
		RE::BGSPerk* pkAkimbo1{ nullptr };
		RE::BGSPerk* pkAkimbo2{ nullptr };
		RE::BGSPerk* pkAkimbo3{ nullptr };
		RE::BGSPerk* pkCoup1{ nullptr };
		RE::BGSPerk* pkCoup2{ nullptr };
		RE::BGSPerk* pkCoup3{ nullptr };
		RE::BGSPerk* pkQuick1{ nullptr };
		RE::BGSPerk* pkQuick2{ nullptr };
		RE::BGSPerk* pkQuick3{ nullptr };
		RE::BGSPerk* pkDeadMan{ nullptr };
		RE::BGSPerk* pkOSOK1{ nullptr };
		RE::BGSPerk* pkOSOK2{ nullptr };
		RE::BGSPerk* pkOSOK3{ nullptr };
		RE::BGSPerk* pkSteady3{ nullptr };
		RE::BGSPerk* pkChamber{ nullptr };
		RE::BGSPerk* pkCold1{ nullptr };
		RE::BGSPerk* pkCold2{ nullptr };
		RE::BGSPerk* pkCold3{ nullptr };
		RE::BGSPerk* pkProne1{ nullptr };
		RE::BGSPerk* pkProne2{ nullptr };
		RE::BGSPerk* pkProne3{ nullptr };
		RE::BGSPerk* pkOverwatch{ nullptr };
		RE::BGSPerk* pkKnee1{ nullptr };
		RE::BGSPerk* pkKnee2{ nullptr };
		RE::BGSPerk* pkKnee3{ nullptr };
		RE::BGSPerk* pkBell1{ nullptr };
		RE::BGSPerk* pkBell2{ nullptr };
		RE::BGSPerk* pkBell3{ nullptr };
		RE::BGSPerk* pkShock1{ nullptr };
		RE::BGSPerk* pkShock2{ nullptr };
		RE::BGSPerk* pkShock3{ nullptr };
		RE::BGSPerk* pkBreach1{ nullptr };
		RE::BGSPerk* pkBreach2{ nullptr };
		RE::BGSPerk* pkBreach3{ nullptr };
		RE::BGSPerk* pkDouble1{ nullptr };
		RE::BGSPerk* pkDouble2{ nullptr };
		RE::BGSPerk* pkDouble3{ nullptr };
		RE::BGSPerk* pkNoWitnesses{ nullptr };
		RE::BGSPerk* pkSustained1{ nullptr };
		RE::BGSPerk* pkSustained2{ nullptr };
		RE::BGSPerk* pkSustained3{ nullptr };
		RE::BGSPerk* pkBeaten1{ nullptr };
		RE::BGSPerk* pkBeaten2{ nullptr };
		RE::BGSPerk* pkBeaten3{ nullptr };
		RE::BGSPerk* pkCrater1{ nullptr };
		RE::BGSPerk* pkCrater2{ nullptr };
		RE::BGSPerk* pkCrater3{ nullptr };
		RE::BGSPerk* pkWalking1{ nullptr };
		RE::BGSPerk* pkWalking2{ nullptr };
		RE::BGSPerk* pkOverpressure{ nullptr };
		RE::BGSPerk* pkVanillaQuickShot{ nullptr };

		// Spells / MGEFs / Explosions
		RE::SpellItem*     spMark25{ nullptr };
		RE::SpellItem*     spMark40{ nullptr };
		RE::SpellItem*     spMark40Slow{ nullptr };
		RE::SpellItem*     spMark40Drain{ nullptr };
		RE::SpellItem*     spStagger200{ nullptr };
		RE::SpellItem*     spStagger300{ nullptr };
		RE::SpellItem*     spStaggerSingle{ nullptr };
		RE::SpellItem*     spStaggerSingle2s{ nullptr };
		RE::SpellItem*     spFear400{ nullptr };
		RE::SpellItem*     spProne{ nullptr };
		RE::SpellItem*     spBlast{ nullptr };
		RE::EffectSetting* efProne{ nullptr };
		RE::SpellItem*     spRoundFire{ nullptr };
		RE::SpellItem*     spRoundFrost{ nullptr };
		RE::SpellItem*     spRoundShock{ nullptr };
		RE::SpellItem*     spRoundPoison{ nullptr };
		RE::SpellItem*     spRoundAP{ nullptr };
		RE::SpellItem*     spRoundExplosive{ nullptr };
		RE::SpellItem*     powerRoundSwap{ nullptr };
		RE::SpellItem*     spDiagProbe{ nullptr };
		RE::BGSExplosion*  exFire{ nullptr };
		RE::BGSExplosion*  exFrost{ nullptr };
		RE::BGSExplosion*  exShock{ nullptr };
		RE::BGSExplosion*  exExplosive{ nullptr };
		RE::BGSExplosion*  exEmbermillVent{ nullptr };

		// Ammos
		RE::TESAmmo* ammoBullets{ nullptr };
		RE::TESAmmo* ammoShells{ nullptr };
		RE::TESAmmo* ammoExplosive{ nullptr };
		RE::TESAmmo* ammoMortar{ nullptr };
		RE::TESAmmo* ammoCanister{ nullptr };
		RE::TESAmmo* ammoBallista{ nullptr };
		RE::TESAmmo* ammoMissile{ nullptr };
		RE::TESAmmo* ammoT1{ nullptr };
		RE::TESAmmo* ammoT2{ nullptr };
		RE::TESAmmo* ammoH1{ nullptr };
		RE::TESAmmo* ammoH2{ nullptr };
		RE::TESAmmo* ammoH3{ nullptr };
		RE::TESAmmo* ammoH4{ nullptr };
		RE::TESAmmo* ammoExpShell{ nullptr };
		RE::TESAmmo* ammoBoneShard{ nullptr };
		RE::TESAmmo* ammoFleshChunk{ nullptr };
		RE::TESAmmo* ammoAlchemicalFuel{ nullptr };

		// Special weapons
		RE::TESObjectWEAP* weapGhoul{ nullptr };
		RE::TESObjectWEAP* weapStarkwedder{ nullptr };
		RE::TESObjectWEAP* weapFourBore{ nullptr };
		RE::TESObjectWEAP* weapCommonBlunderbuss{ nullptr };
		RE::TESObjectWEAP* weapHunterBlunderbuss{ nullptr };
		RE::TESObjectWEAP* weapReaverBlunderbuss{ nullptr };
		RE::TESObjectWEAP* weapDamascusShotgun{ nullptr };
		RE::TESObjectWEAP* weapDevilRanger{ nullptr };
		RE::TESObjectWEAP* weapDominator{ nullptr };
		RE::TESObjectWEAP* weapLawmansCane{ nullptr };
		RE::TESObjectWEAP* weapGoldfinger{ nullptr };
		RE::TESObjectWEAP* weapHeadhunter{ nullptr };

		// v4.0 world shotguns & 8 unique weapons
		RE::TESObjectWEAP* weapJezzail{ nullptr };
		RE::TESObjectWEAP* weapOrcishCoachGun{ nullptr };
		RE::TESObjectWEAP* weapForswornBlunderbuss{ nullptr };
		RE::TESObjectWEAP* weapDawnguardShotgun{ nullptr };
		RE::TESObjectWEAP* weapAlchemistsMaw{ nullptr };
		RE::TESObjectWEAP* weapGildedSovereign{ nullptr };
		RE::TESObjectWEAP* weapBorebreaker{ nullptr };
		RE::TESObjectWEAP* weapTonalFocuser{ nullptr };
		RE::TESObjectWEAP* weapTrinityBreaker{ nullptr };
		RE::TESObjectWEAP* weapChainbound{ nullptr };
		RE::TESObjectWEAP* weapSilverBloodHeirloom{ nullptr };
		RE::TESObjectWEAP* weapEmbermill{ nullptr };
		RE::TESObjectWEAP* weapHushlockPistol{ nullptr };
		RE::TESObjectWEAP* weapShadowmarkCarbine{ nullptr };
		RE::TESObjectWEAP* weapSithisBreath{ nullptr };
		RE::TESObjectWEAP* weapRosemary{ nullptr };
		RE::TESObjectWEAP* weapMortarHeart{ nullptr };
		RE::TESObjectWEAP* weapReconifex{ nullptr };
		RE::TESObjectWEAP* weapGatling{ nullptr };  // Reconifex auto mode borrows its shot sound

		// v4.0 projectiles / spells / items
		RE::BGSProjectile*          projAlchFlame{ nullptr };
		RE::BGSProjectile*          projAlchFrost{ nullptr };
		RE::BGSProjectile*          projAlchPoison{ nullptr };
		RE::BGSProjectile*          projAlchFlameNoPool{ nullptr };
		RE::BGSProjectile*          projAlchFrostNoPool{ nullptr };
		RE::BGSProjectile*          projAlchPoisonNoPool{ nullptr };
		RE::BGSProjectile*          projTonalLance{ nullptr };
		RE::BGSProjectile*          projTonalOverload{ nullptr };
		RE::BGSProjectile*          projSilentSubsonic{ nullptr };
		RE::BGSProjectile*          projJezzailFast{ nullptr };
		RE::BGSProjectile*          projReconGold{ nullptr };
		RE::SpellItem*              spGildedMark{ nullptr };
		RE::EffectSetting*          efGildedMark{ nullptr };
		RE::SpellItem*              spTonalChain{ nullptr };
		RE::SpellItem*              spTrinitySunder{ nullptr };
		RE::SpellItem*              spChainShackle{ nullptr };
		RE::SpellItem*              spSilverBurn{ nullptr };
		RE::SpellItem*              spSilverDebtBurst{ nullptr };
		RE::SpellItem*              spShadowMuffle{ nullptr };
		RE::SpellItem*              spSithisVeil{ nullptr };
		RE::SpellItem*              spAlchFlame{ nullptr };
		RE::SpellItem*              spAlchFrost{ nullptr };
		RE::SpellItem*              spAlchPoison{ nullptr };
		RE::EffectSetting*          efAlchFlame{ nullptr };
		RE::EffectSetting*          efAlchFrost{ nullptr };
		RE::EffectSetting*          efAlchPoison{ nullptr };
		RE::SpellItem*              spRosemarySedate{ nullptr };
		RE::SpellItem*              spRosemaryFrenzy{ nullptr };
		RE::TESBoundObject*         itemGold{ nullptr };
		RE::BGSSoundDescriptorForm* sndGoldfingerCharge{ nullptr };

		// Auto-loaders
		std::vector<AutoLoaderConfig> autoLoaders;
		RE::BGSSoundDescriptorForm*   sndGatlingWindDown{ nullptr };

		bool loaded{ false };

		static Forms& Get();
		bool          Resolve();

		[[nodiscard]] GunFamily             GetGunFamily(const RE::TESObjectWEAP* a_weap) const;
		[[nodiscard]] bool                  IsGunslingerGun(const RE::TESObjectWEAP* a_weap) const;
		[[nodiscard]] bool                  IsShotgunWeapon(const RE::TESObjectWEAP* a_weap) const;
		[[nodiscard]] bool                  IsAkimbo(const RE::Actor* a_actor) const;
		[[nodiscard]] AmmoCategory          GetAmmoCategory(const RE::TESObjectWEAP* a_weap) const;
		[[nodiscard]] bool                  IsAmmoValidForWeapon(const RE::TESObjectWEAP* a_weap, const RE::TESAmmo* a_ammo) const;
		[[nodiscard]] const AutoLoaderConfig* FindAutoLoader(const RE::TESObjectWEAP* a_weap) const;
	};
}
