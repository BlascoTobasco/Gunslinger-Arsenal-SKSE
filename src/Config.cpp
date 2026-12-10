#include "Config.h"

namespace Gunslinger
{
	Settings& Settings::Get()
	{
		static Settings instance;
		return instance;
	}

	void Settings::Load()
	{
		constexpr auto path = L"Data/SKSE/Plugins/Gunslinger.ini";
		if (!std::filesystem::exists(path)) {
			logger::info("Gunslinger.ini not found; using defaults.");
			return;
		}

		CSimpleIniA ini;
		ini.SetUnicode();
		if (ini.LoadFile(path) < 0) {
			logger::warn("Failed to parse Gunslinger.ini; using defaults.");
			return;
		}

		bCrosshairAimCorrection = ini.GetBoolValue("Ballistics", "bCrosshairAimCorrection", bCrosshairAimCorrection);
		bMultiBarrelVolley = ini.GetBoolValue("Ballistics", "bMultiBarrelVolley", bMultiBarrelVolley);
		bAutoEquipValidAmmo = ini.GetBoolValue("Ballistics", "bAutoEquipValidAmmo", bAutoEquipValidAmmo);
		bAmmoMismatchPenalty = ini.GetBoolValue("Ballistics", "bAmmoMismatchPenalty", bAmmoMismatchPenalty);

		bEnablePelletSpread = ini.GetBoolValue("Shotguns", "bEnablePelletSpread", bEnablePelletSpread);
		iStandardPellets = std::clamp<int>(static_cast<int>(ini.GetLongValue("Shotguns", "iStandardPellets", iStandardPellets)), 2, 16);
		iHeavyPellets = std::clamp<int>(static_cast<int>(ini.GetLongValue("Shotguns", "iHeavyPellets", iHeavyPellets)), 2, 16);
		iRapidPellets = std::clamp<int>(static_cast<int>(ini.GetLongValue("Shotguns", "iRapidPellets", iRapidPellets)), 2, 16);
		fStandardSpreadDeg = std::clamp<float>(static_cast<float>(ini.GetDoubleValue("Shotguns", "fStandardSpreadDeg", fStandardSpreadDeg)), 0.5f, 20.0f);
		fHeavySpreadDeg = std::clamp<float>(static_cast<float>(ini.GetDoubleValue("Shotguns", "fHeavySpreadDeg", fHeavySpreadDeg)), 0.5f, 20.0f);
		fPelletDamageTotalMult = std::clamp<float>(static_cast<float>(ini.GetDoubleValue("Shotguns", "fPelletDamageTotalMult", fPelletDamageTotalMult)), 0.5f, 3.0f);

		bEnableNativeAutoLoaders = ini.GetBoolValue("AutoLoader", "bEnableNativeAutoLoaders", bEnableNativeAutoLoaders);
		iAutoLoaderSoundVariant = std::clamp<int>(static_cast<int>(ini.GetLongValue("AutoLoader", "iSoundVariant", iAutoLoaderSoundVariant)), 0, 3);
		bEnablePerkEngine = ini.GetBoolValue("Perks", "bEnablePerkEngine", bEnablePerkEngine);

		bOneClickFirePistols = ini.GetBoolValue("Controls", "bOneClickFirePistols", bOneClickFirePistols);
		bOneClickFireCrossbows = ini.GetBoolValue("Controls", "bOneClickFireCrossbows", bOneClickFireCrossbows);

		logger::info("Loaded Gunslinger.ini (Crosshair={}, Pellets={}/{}/{}, AutoLoaders={}, Perks={}, OneClick={}/{})",
			bCrosshairAimCorrection, iStandardPellets, iHeavyPellets, iRapidPellets, bEnableNativeAutoLoaders, bEnablePerkEngine,
			bOneClickFirePistols, bOneClickFireCrossbows);
	}
}
