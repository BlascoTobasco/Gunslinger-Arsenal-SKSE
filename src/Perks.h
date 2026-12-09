#pragma once

#include "Forms.h"

namespace Gunslinger
{
	class Perks
	{
	public:
		static void Install();
		static void ResetState();

		// Called by AutoLoader animation event sink
		static void OnPlayerMoved();
		static void OnWeaponDraw();
		static void OnShotFired(const RE::TESObjectWEAP* a_weap, bool a_leftHand);

		// Called by Ballistics
		static void RegisterPelletScale(RE::FormID a_projId, float a_scale);
		static void RegisterMismatchedProjectile(RE::FormID a_projId);
		static void ClearProjectileState(RE::FormID a_projId);

		// Helper used by MagicTarget & ArrowProjectile hooks
		static float ComputeBaseFamilyMultiplier(RE::PlayerCharacter* a_player, GunFamily a_family);
		static void  CastOn(RE::SpellItem* a_spell, RE::Actor* a_target, RE::Actor* a_caster);
		static void  CastOnDeferred(RE::SpellItem* a_spell, RE::Actor* a_target, RE::Actor* a_caster);
		static void  Knockdown(RE::Actor* a_caster, GunFamily a_family, RE::Actor* a_target);
		// Pre-hit detection cache: RequestDetectionLevel(caller=perceiver -> target) - stealth checks
		// (the hit itself alerts the victim first), so stealth bonuses poll the cache instead.
		static void UpdateDetectionCache();
		static bool PlayerUndetectedBy(RE::Actor* a_victim);
	};
}
