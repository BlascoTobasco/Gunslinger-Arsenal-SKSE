#include "Forms.h"

namespace Gunslinger
{
	namespace
	{
		template <class T>
		T* Lookup(RE::TESDataHandler* a_dh, RE::FormID a_localId, const char* a_mod = Forms::kEsp)
		{
			return a_dh->LookupForm<T>(a_localId, a_mod);
		}
	}

	Forms& Forms::Get()
	{
		static Forms instance;
		return instance;
	}

	bool Forms::Resolve()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		if (!dh) {
			return false;
		}
		plugin = dh->LookupModByName(kEsp);
		if (!plugin) {
			logger::info("{} is not in the load order; plugin idle.", kEsp);
			loaded = false;
			return false;
		}

		kwPistol = Lookup<RE::BGSKeyword>(dh, 0x0802);
		kwRifle = Lookup<RE::BGSKeyword>(dh, 0x0805);
		kwShotgun = Lookup<RE::BGSKeyword>(dh, 0x080C);
		kwHeavy = Lookup<RE::BGSKeyword>(dh, 0x0A39);
		kwMGEFPistol = Lookup<RE::BGSKeyword>(dh, 0x0AED);
		kwMGEFShotgun = Lookup<RE::BGSKeyword>(dh, 0x0AEE);
		kwMortarRifle = Lookup<RE::BGSKeyword>(dh, 0x093C);
		kwThumper = Lookup<RE::BGSKeyword>(dh, 0x095D);
		kwGatling = Lookup<RE::BGSKeyword>(dh, 0x0A30);
		kwBallista = Lookup<RE::BGSKeyword>(dh, 0x0A3B);
		kwMissile = Lookup<RE::BGSKeyword>(dh, 0x0A44);
		kwMR = Lookup<RE::BGSKeyword>(dh, 0x0840);
		kwFB = Lookup<RE::BGSKeyword>(dh, 0x0841);
		kwWS = Lookup<RE::BGSKeyword>(dh, 0x08A3);
		kwSY = Lookup<RE::BGSKeyword>(dh, 0x08AA);
		kwDOM = Lookup<RE::BGSKeyword>(dh, 0x08D2);
		kwDEM = Lookup<RE::BGSKeyword>(dh, 0x0A5B);
		kwAlchemistMaw = Lookup<RE::BGSKeyword>(dh, 0x0C10);
		kwActorUndead = Lookup<RE::BGSKeyword>(dh, 0x013796, "Skyrim.esm");
		kwActorVampire = Lookup<RE::BGSKeyword>(dh, 0x0A82BB, "Skyrim.esm");
		kwActorDwarven = Lookup<RE::BGSKeyword>(dh, 0x01397A, "Skyrim.esm");
		kwActorGhost = Lookup<RE::BGSKeyword>(dh, 0x0D205E, "Skyrim.esm");
		kwActorAnimal = Lookup<RE::BGSKeyword>(dh, 0x013798, "Skyrim.esm");

		skillLevel = Lookup<RE::TESGlobal>(dh, 0x0AE0);
		globQuickShotSuppressed = Lookup<RE::TESGlobal>(dh, 0x0C49);
		roundLeft = Lookup<RE::TESGlobal>(dh, 0x0B09);
		roundRight = Lookup<RE::TESGlobal>(dh, 0x0B0A);

		pkGunslinger = Lookup<RE::BGSPerk>(dh, 0x0AA0);
		pkSteadyNerves = Lookup<RE::BGSPerk>(dh, 0x0AA1);
		pkThickCoat = Lookup<RE::BGSPerk>(dh, 0x0AA2);
		pkLucky = Lookup<RE::BGSPerk>(dh, 0x0AA3);
		pkDuelist1 = Lookup<RE::BGSPerk>(dh, 0x0AA4);
		pkDuelist2 = Lookup<RE::BGSPerk>(dh, 0x0AA5);
		pkDuelist3 = Lookup<RE::BGSPerk>(dh, 0x0AA6);
		pkKit1 = Lookup<RE::BGSPerk>(dh, 0x0AA7);
		pkKit2 = Lookup<RE::BGSPerk>(dh, 0x0AA8);
		pkKit3 = Lookup<RE::BGSPerk>(dh, 0x0AA9);
		pkAkimbo1 = Lookup<RE::BGSPerk>(dh, 0x0AAA);
		pkAkimbo2 = Lookup<RE::BGSPerk>(dh, 0x0AAB);
		pkAkimbo3 = Lookup<RE::BGSPerk>(dh, 0x0AAC);
		pkCoup1 = Lookup<RE::BGSPerk>(dh, 0x0AAD);
		pkCoup2 = Lookup<RE::BGSPerk>(dh, 0x0AAE);
		pkCoup3 = Lookup<RE::BGSPerk>(dh, 0x0AAF);
		pkQuick1 = Lookup<RE::BGSPerk>(dh, 0x0AB0);
		pkQuick2 = Lookup<RE::BGSPerk>(dh, 0x0AB1);
		pkQuick3 = Lookup<RE::BGSPerk>(dh, 0x0AB2);
		pkDeadMan = Lookup<RE::BGSPerk>(dh, 0x0AB3);
		pkOSOK1 = Lookup<RE::BGSPerk>(dh, 0x0AB4);
		pkOSOK2 = Lookup<RE::BGSPerk>(dh, 0x0AB5);
		pkOSOK3 = Lookup<RE::BGSPerk>(dh, 0x0AB6);
		pkSteady3 = Lookup<RE::BGSPerk>(dh, 0x0AB9);
		pkChamber = Lookup<RE::BGSPerk>(dh, 0x0ABC);
		pkCold1 = Lookup<RE::BGSPerk>(dh, 0x0ABD);
		pkCold2 = Lookup<RE::BGSPerk>(dh, 0x0ABE);
		pkCold3 = Lookup<RE::BGSPerk>(dh, 0x0ABF);
		pkProne1 = Lookup<RE::BGSPerk>(dh, 0x0AC0);
		pkProne2 = Lookup<RE::BGSPerk>(dh, 0x0AC1);
		pkProne3 = Lookup<RE::BGSPerk>(dh, 0x0AC2);
		pkOverwatch = Lookup<RE::BGSPerk>(dh, 0x0AC3);
		pkKnee1 = Lookup<RE::BGSPerk>(dh, 0x0AC4);
		pkKnee2 = Lookup<RE::BGSPerk>(dh, 0x0AC5);
		pkKnee3 = Lookup<RE::BGSPerk>(dh, 0x0AC6);
		pkBell1 = Lookup<RE::BGSPerk>(dh, 0x0AC7);
		pkBell2 = Lookup<RE::BGSPerk>(dh, 0x0AC8);
		pkBell3 = Lookup<RE::BGSPerk>(dh, 0x0AC9);
		pkShock1 = Lookup<RE::BGSPerk>(dh, 0x0ACA);
		pkShock2 = Lookup<RE::BGSPerk>(dh, 0x0ACB);
		pkShock3 = Lookup<RE::BGSPerk>(dh, 0x0ACC);
		pkBreach1 = Lookup<RE::BGSPerk>(dh, 0x0ACD);
		pkBreach2 = Lookup<RE::BGSPerk>(dh, 0x0ACE);
		pkBreach3 = Lookup<RE::BGSPerk>(dh, 0x0ACF);
		pkDouble1 = Lookup<RE::BGSPerk>(dh, 0x0AD0);
		pkDouble2 = Lookup<RE::BGSPerk>(dh, 0x0AD1);
		pkDouble3 = Lookup<RE::BGSPerk>(dh, 0x0AD2);
		pkNoWitnesses = Lookup<RE::BGSPerk>(dh, 0x0AD3);
		pkSustained1 = Lookup<RE::BGSPerk>(dh, 0x0AD4);
		pkSustained2 = Lookup<RE::BGSPerk>(dh, 0x0AD5);
		pkSustained3 = Lookup<RE::BGSPerk>(dh, 0x0AD6);
		pkBeaten1 = Lookup<RE::BGSPerk>(dh, 0x0AD7);
		pkBeaten2 = Lookup<RE::BGSPerk>(dh, 0x0AD8);
		pkBeaten3 = Lookup<RE::BGSPerk>(dh, 0x0AD9);
		pkCrater1 = Lookup<RE::BGSPerk>(dh, 0x0ADA);
		pkCrater2 = Lookup<RE::BGSPerk>(dh, 0x0ADB);
		pkCrater3 = Lookup<RE::BGSPerk>(dh, 0x0ADC);
		pkWalking1 = Lookup<RE::BGSPerk>(dh, 0x0ADD);
		pkWalking2 = Lookup<RE::BGSPerk>(dh, 0x0ADE);
		pkOverpressure = Lookup<RE::BGSPerk>(dh, 0x0ADF);
		pkVanillaQuickShot = Lookup<RE::BGSPerk>(dh, 0x105F19, "Skyrim.esm");

		spMark25 = Lookup<RE::SpellItem>(dh, 0x0AF7);
		spMark40 = Lookup<RE::SpellItem>(dh, 0x0AEB);
		spMark40Slow = Lookup<RE::SpellItem>(dh, 0x0AF8);
		spMark40Drain = Lookup<RE::SpellItem>(dh, 0x0AF9);
		spStagger200 = Lookup<RE::SpellItem>(dh, 0x0AFD);
		spStagger300 = Lookup<RE::SpellItem>(dh, 0x0AFE);
		spStaggerSingle = Lookup<RE::SpellItem>(dh, 0x0B82);
		spStaggerSingle2s = Lookup<RE::SpellItem>(dh, 0x0C54);
		spFear400 = Lookup<RE::SpellItem>(dh, 0x0AFF);
		spProne = Lookup<RE::SpellItem>(dh, 0x0B00);
		spBlast = Lookup<RE::SpellItem>(dh, 0x0B01);
		efProne = Lookup<RE::EffectSetting>(dh, 0x0AF6);
		spRoundFire = Lookup<RE::SpellItem>(dh, 0x0B10);
		spRoundFrost = Lookup<RE::SpellItem>(dh, 0x0B11);
		spRoundShock = Lookup<RE::SpellItem>(dh, 0x0B12);
		spRoundPoison = Lookup<RE::SpellItem>(dh, 0x0B13);
		spRoundAP = Lookup<RE::SpellItem>(dh, 0x0B14);
		spRoundExplosive = Lookup<RE::SpellItem>(dh, 0x0B15);
		powerRoundSwap = Lookup<RE::SpellItem>(dh, 0x0B03);
		spDiagProbe = Lookup<RE::SpellItem>(dh, 0x0C4B);
		exFire = Lookup<RE::BGSExplosion>(dh, 0x09F0);
		exFrost = Lookup<RE::BGSExplosion>(dh, 0x09F1);
		exShock = Lookup<RE::BGSExplosion>(dh, 0x09F2);
		exExplosive = Lookup<RE::BGSExplosion>(dh, 0x0B16);
		exEmbermillVent = Lookup<RE::BGSExplosion>(dh, 0x0C03);

		ammoBullets = Lookup<RE::TESAmmo>(dh, 0x0809);
		ammoShells = Lookup<RE::TESAmmo>(dh, 0x080E);
		ammoExplosive = Lookup<RE::TESAmmo>(dh, 0x08B6);
		ammoMortar = Lookup<RE::TESAmmo>(dh, 0x081D);
		ammoCanister = Lookup<RE::TESAmmo>(dh, 0x0970);
		ammoBallista = Lookup<RE::TESAmmo>(dh, 0x0A3E);
		ammoMissile = Lookup<RE::TESAmmo>(dh, 0x0A45);
		ammoT1 = Lookup<RE::TESAmmo>(dh, 0x09E6);
		ammoT2 = Lookup<RE::TESAmmo>(dh, 0x09E7);
		ammoH1 = Lookup<RE::TESAmmo>(dh, 0x09E8);
		ammoH2 = Lookup<RE::TESAmmo>(dh, 0x09E9);
		ammoH3 = Lookup<RE::TESAmmo>(dh, 0x09EA);
		ammoH4 = Lookup<RE::TESAmmo>(dh, 0x09EB);
		ammoExpShell = Lookup<RE::TESAmmo>(dh, 0x090E);
		ammoBoneShard = Lookup<RE::TESAmmo>(dh, 0x0B30);
		ammoFleshChunk = Lookup<RE::TESAmmo>(dh, 0x0B31);
		ammoAlchemicalFuel = Lookup<RE::TESAmmo>(dh, 0x0BE0);

		weapGhoul = Lookup<RE::TESObjectWEAP>(dh, 0x0877);
		weapStarkwedder = Lookup<RE::TESObjectWEAP>(dh, 0x08F5);
		weapFourBore = Lookup<RE::TESObjectWEAP>(dh, 0x0839);
		weapCommonBlunderbuss = Lookup<RE::TESObjectWEAP>(dh, 0x080B);
		weapHunterBlunderbuss = Lookup<RE::TESObjectWEAP>(dh, 0x0837);
		weapReaverBlunderbuss = Lookup<RE::TESObjectWEAP>(dh, 0x0B25);
		weapDamascusShotgun = Lookup<RE::TESObjectWEAP>(dh, 0x0A99);
		weapDevilRanger = Lookup<RE::TESObjectWEAP>(dh, 0x08E1);
		weapDominator = Lookup<RE::TESObjectWEAP>(dh, 0x08CF);
		weapLawmansCane = Lookup<RE::TESObjectWEAP>(dh, 0x09A4);
		weapGoldfinger = Lookup<RE::TESObjectWEAP>(dh, 0x09CD);
		weapHeadhunter = Lookup<RE::TESObjectWEAP>(dh, 0x0898);

		weapJezzail = Lookup<RE::TESObjectWEAP>(dh, 0x0B98);
		weapOrcishCoachGun = Lookup<RE::TESObjectWEAP>(dh, 0x0B90);
		weapForswornBlunderbuss = Lookup<RE::TESObjectWEAP>(dh, 0x0B96);
		weapDawnguardShotgun = Lookup<RE::TESObjectWEAP>(dh, 0x0B97);
		weapAlchemistsMaw = Lookup<RE::TESObjectWEAP>(dh, 0x0BD0);
		weapGildedSovereign = Lookup<RE::TESObjectWEAP>(dh, 0x0BD1);
		weapBorebreaker = Lookup<RE::TESObjectWEAP>(dh, 0x0BD2);
		weapTonalFocuser = Lookup<RE::TESObjectWEAP>(dh, 0x0BD3);
		weapTrinityBreaker = Lookup<RE::TESObjectWEAP>(dh, 0x0BD4);
		weapChainbound = Lookup<RE::TESObjectWEAP>(dh, 0x0BD5);
		weapSilverBloodHeirloom = Lookup<RE::TESObjectWEAP>(dh, 0x0BD6);
		weapEmbermill = Lookup<RE::TESObjectWEAP>(dh, 0x0BD7);
		weapHushlockPistol = Lookup<RE::TESObjectWEAP>(dh, 0x0C3A);
		weapShadowmarkCarbine = Lookup<RE::TESObjectWEAP>(dh, 0x0C3B);
	weapReconifex = Lookup<RE::TESObjectWEAP>(dh, 0x0C60);
		weapGatling = Lookup<RE::TESObjectWEAP>(dh, 0x0A34);
		weapSithisBreath = Lookup<RE::TESObjectWEAP>(dh, 0x0C3C);
		weapRosemary = Lookup<RE::TESObjectWEAP>(dh, 0x088E);
		weapMortarHeart = Lookup<RE::TESObjectWEAP>(dh, 0x0B43);

		projAlchFlame = Lookup<RE::BGSProjectile>(dh, 0x0BE1);
		projAlchFrost = Lookup<RE::BGSProjectile>(dh, 0x0BE2);
		projAlchPoison = Lookup<RE::BGSProjectile>(dh, 0x0BE3);
		projAlchFlameNoPool = Lookup<RE::BGSProjectile>(dh, 0x0C51);
		projAlchFrostNoPool = Lookup<RE::BGSProjectile>(dh, 0x0C52);
		projAlchPoisonNoPool = Lookup<RE::BGSProjectile>(dh, 0x0C53);
		projTonalLance = Lookup<RE::BGSProjectile>(dh, 0x0BF8);
		projTonalOverload = Lookup<RE::BGSProjectile>(dh, 0x0BF9);
		projSilentSubsonic = Lookup<RE::BGSProjectile>(dh, 0x0C39);
	projReconGold = Lookup<RE::BGSProjectile>(dh, 0x0C63);
		projJezzailFast = Lookup<RE::BGSProjectile>(dh, 0x0C4D);
		spGildedMark = Lookup<RE::SpellItem>(dh, 0x0BF2);
		efGildedMark = Lookup<RE::EffectSetting>(dh, 0x0BF3);
		spTonalChain = Lookup<RE::SpellItem>(dh, 0x0BFA);
		spTrinitySunder = Lookup<RE::SpellItem>(dh, 0x0BFC);
		spChainShackle = Lookup<RE::SpellItem>(dh, 0x0BFD);
		spSilverBurn = Lookup<RE::SpellItem>(dh, 0x0C00);
		spSilverDebtBurst = Lookup<RE::SpellItem>(dh, 0x0C01);
		spShadowMuffle = Lookup<RE::SpellItem>(dh, 0x0C36);
		spSithisVeil = Lookup<RE::SpellItem>(dh, 0x0C38);
		spAlchFlame = Lookup<RE::SpellItem>(dh, 0x0C12);
		spAlchFrost = Lookup<RE::SpellItem>(dh, 0x0C14);
		spAlchPoison = Lookup<RE::SpellItem>(dh, 0x0C17);
		efAlchFlame = Lookup<RE::EffectSetting>(dh, 0x0C11);
		efAlchFrost = Lookup<RE::EffectSetting>(dh, 0x0C13);
		efAlchPoison = Lookup<RE::EffectSetting>(dh, 0x0C15);
		spRosemarySedate = Lookup<RE::SpellItem>(dh, 0x0C57);
		spRosemaryFrenzy = Lookup<RE::SpellItem>(dh, 0x0C58);
		itemGold = Lookup<RE::TESBoundObject>(dh, 0x00000F, "Skyrim.esm");
		sndGoldfingerCharge = Lookup<RE::BGSSoundDescriptorForm>(dh, 0x09D3);

		sndGatlingWindDown = Lookup<RE::BGSSoundDescriptorForm>(dh, 0x0B85);

		autoLoaders.clear();
		auto addAuto = [&](RE::FormID fid, float interval, std::int32_t rounds, RE::BGSSoundDescriptorForm* snd = nullptr) {
			if (auto* w = Lookup<RE::TESObjectWEAP>(dh, fid)) {
				autoLoaders.push_back({ w, interval, rounds, snd });
			}
		};
		addAuto(0x0A1A, 0.25f, 0x7FFFFFFF);                       // Cykros
		addAuto(0x08B0, 0.30f, 0x7FFFFFFF);                       // Dourhallow
		addAuto(0x0A22, 0.30f, 0x7FFFFFFF);                       // Dydima
		addAuto(0x09BD, 0.28f, 0x7FFFFFFF);                       // Artificer's Focus
		addAuto(0x0A34, 0.08f, 0x7FFFFFFF, sndGatlingWindDown);   // Gatling Gun
		addAuto(0x08C4, 0.15f, 0x7FFFFFFF);                       // Gorgon
		addAuto(0x0A52, 0.18f, 0x7FFFFFFF);                       // Heavy Cannon
		addAuto(0x0A48, 0.22f, 4);                                // Jurard's Quadramill
		addAuto(0x09A5, 0.35f, 0x7FFFFFFF);                       // Stake Driver
		addAuto(0x08F5, 0.15f, 0x7FFFFFFF);                       // Starkwedder
		addAuto(0x0976, 0.16f, 6);                                // Dwarven Thumper
		addAuto(0x0BD4, 0.16f, 7);                                // Trinity Breaker (7-barrel feed, Sunder on every hit)
		addAuto(0x0BD0, 0.33f, 0x7FFFFFFF);                       // Alchemist's Maw (single glob per 0.33s; rate cut from 30/s 2026-12-10)
		addAuto(0x0BD7, 0.25f, 0x7FFFFFFF, sndGatlingWindDown);   // Embermill (spin-up furnace rifle)
	addAuto(0x0C60, 0.33f, 0x7FFFFFFF);                       // Reconifex (auto mode only; single-heavy gated in AutoLoader)

		loaded = kwPistol && kwRifle && kwShotgun && kwHeavy && skillLevel;
		logger::info("Resolved Gunslinger.esp forms: loaded={}, autoLoaders={}", loaded, autoLoaders.size());
		return loaded;
	}

	GunFamily Forms::GetGunFamily(const RE::TESObjectWEAP* a_weap) const
	{
		if (!a_weap || !loaded) {
			return GunFamily::None;
		}
		if (kwPistol && a_weap->HasKeyword(kwPistol)) {
			return GunFamily::Pistol;
		}
		if (kwShotgun && a_weap->HasKeyword(kwShotgun)) {
			return GunFamily::Shotgun;
		}
		if (kwHeavy && a_weap->HasKeyword(kwHeavy)) {
			return GunFamily::Heavy;
		}
		if (kwRifle && a_weap->HasKeyword(kwRifle)) {
			return GunFamily::Rifle;
		}
		return GunFamily::None;
	}

	bool Forms::IsGunslingerGun(const RE::TESObjectWEAP* a_weap) const
	{
		return GetGunFamily(a_weap) != GunFamily::None;
	}

	bool Forms::IsShotgunWeapon(const RE::TESObjectWEAP* a_weap) const
	{
		if (!a_weap || !loaded) {
			return false;
		}
		return (kwShotgun && a_weap->HasKeyword(kwShotgun)) || (a_weap == weapGhoul);
	}

	bool Forms::IsAkimbo(const RE::Actor* a_actor) const
	{
		if (!a_actor || !kwPistol) {
			return false;
		}
		const auto* l = a_actor->GetEquippedObject(true);
		const auto* r = a_actor->GetEquippedObject(false);
		const auto* wl = l ? l->As<RE::TESObjectWEAP>() : nullptr;
		const auto* wr = r ? r->As<RE::TESObjectWEAP>() : nullptr;
		return wl && wr && wl->HasKeyword(kwPistol) && wr->HasKeyword(kwPistol);
	}

	AmmoCategory Forms::GetAmmoCategory(const RE::TESObjectWEAP* a_weap) const
	{
		if (!a_weap || !loaded) {
			return AmmoCategory::None;
		}
		if (kwAlchemistMaw && a_weap->HasKeyword(kwAlchemistMaw)) {
			return AmmoCategory::Alchemical;
		}
		if (kwMissile && a_weap->HasKeyword(kwMissile)) {
			return AmmoCategory::Missile;
		}
		if (kwBallista && a_weap->HasKeyword(kwBallista)) {
			return AmmoCategory::Ballista;
		}
		if (kwGatling && a_weap->HasKeyword(kwGatling)) {
			return AmmoCategory::Gatling;
		}
		if (kwThumper && a_weap->HasKeyword(kwThumper)) {
			return AmmoCategory::Thumper;
		}
		if (kwMortarRifle && a_weap->HasKeyword(kwMortarRifle)) {
			return AmmoCategory::Mortar;
		}
		if (weapMortarHeart && a_weap == weapMortarHeart) {
			return AmmoCategory::Flesh;  // Mortar Heart: Bone Shards (spec) or Flesh Chunks
		}
		if (kwRifle && a_weap->HasKeyword(kwRifle)) {
			return AmmoCategory::Rifle;
		}
		if (kwShotgun && a_weap->HasKeyword(kwShotgun)) {
			return AmmoCategory::Shotgun;
		}
		return AmmoCategory::None;
	}

	bool Forms::IsAmmoValidForWeapon(const RE::TESObjectWEAP* a_weap, const RE::TESAmmo* a_ammo) const
	{
		if (!a_weap || !a_ammo) {
			return true;
		}
		const auto cat = GetAmmoCategory(a_weap);
		if (cat == AmmoCategory::None) {
			return true;
		}

		const bool isRifleAmmo = (a_ammo == ammoBullets || a_ammo == ammoExplosive || a_ammo == ammoT1 || a_ammo == ammoT2 || a_ammo == ammoBoneShard);
		const bool isShotgunAmmo = (a_ammo == ammoShells || a_ammo == ammoH1 || a_ammo == ammoH2 || a_ammo == ammoH3 || a_ammo == ammoH4 || a_ammo == ammoExpShell || a_ammo == ammoFleshChunk);
		const bool isMortarAmmo = (a_ammo == ammoMortar);
		const bool isThumperAmmo = (a_ammo == ammoCanister);
		const bool isMissileAmmo = (a_ammo == ammoMissile);
		const bool isGunslingerCartridge = isRifleAmmo || isShotgunAmmo || isMortarAmmo || isThumperAmmo;

		switch (cat) {
		case AmmoCategory::Rifle:
			return isRifleAmmo;
		case AmmoCategory::Shotgun:
			return isShotgunAmmo;
		case AmmoCategory::Mortar:
			return isMortarAmmo;
		case AmmoCategory::Thumper:
			return isThumperAmmo;
		case AmmoCategory::Gatling:
			return isRifleAmmo || isShotgunAmmo;
		case AmmoCategory::Ballista:
			// Accepts Ballista bolts + vanilla/CC bolts; penalizes firearm cartridges
			return !isGunslingerCartridge;
		case AmmoCategory::Missile:
			return isMissileAmmo;
		case AmmoCategory::Alchemical:
			return (a_ammo == ammoAlchemicalFuel);
		case AmmoCategory::Flesh:
			return (a_ammo == ammoBoneShard || a_ammo == ammoFleshChunk);
		default:
			return true;
		}
	}

	const AutoLoaderConfig* Forms::FindAutoLoader(const RE::TESObjectWEAP* a_weap) const
	{
		if (!a_weap) {
			return nullptr;
		}
		for (const auto& cfg : autoLoaders) {
			if (cfg.weapon == a_weap) {
				return &cfg;
			}
		}
		return nullptr;
	}
}
