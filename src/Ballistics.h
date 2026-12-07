#pragma once

namespace Gunslinger
{
	class Ballistics
	{
	public:
		static void Install();
		static void ResetState();
		static void UpdateCrosshairScreenPos(RE::PlayerCharacter* a_player);
		static bool GetCameraForward(RE::PlayerCharacter* a_player, RE::NiPoint3& a_outCamPos, RE::NiPoint3& a_outCamFwd);
		static bool ComputeCrosshairAimPoint(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_muzzleOrigin, RE::NiPoint3& a_outPoint, RE::NiPoint3* a_outCamFwd = nullptr);
		static std::pair<int, float> GetShotgunPelletParams(const RE::TESObjectWEAP* a_weap);
	};
}
