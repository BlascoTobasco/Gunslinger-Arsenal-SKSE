#pragma once

namespace Gunslinger
{
	struct Settings
	{
		// [Ballistics]
		bool bCrosshairAimCorrection{ false };
		bool bMultiBarrelVolley{ true };
		bool bAutoEquipValidAmmo{ true };
		bool bAmmoMismatchPenalty{ true };

		// [Shotguns]
		bool  bEnablePelletSpread{ true };
		int   iStandardPellets{ 6 };
		int   iHeavyPellets{ 8 };
		int   iRapidPellets{ 5 };
		float fStandardSpreadDeg{ 3.2f };
		float fHeavySpreadDeg{ 4.0f };
		float fPelletDamageTotalMult{ 1.25f };

		// [AutoLoader]
		bool bEnableNativeAutoLoaders{ true };

		// [Perks]
		bool bEnablePerkEngine{ true };

		// [Controls]
		bool bOneClickFirePistols{ true };
		bool bOneClickFireCrossbows{ false };

		static Settings& Get();
		void             Load();
	};
}
