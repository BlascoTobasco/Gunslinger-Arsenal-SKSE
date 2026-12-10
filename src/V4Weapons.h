#pragma once

namespace Gunslinger
{
	class V4Weapons
	{
	public:
		static void ResetState();
		static void Update(RE::PlayerCharacter* a_player, float a_delta);
		static int  GetAlchemistMode();
		static int  GetReconMode();
		// AutoLoader gate: Reconifex single (heavy) mode feeds nothing; native tap shot only
		static bool ReconAutoAllowed(const RE::TESObjectWEAP* a_weap);

		// Called from Trigger AttackBlockProcessButtonHook (main thread)
		// Returns true if input was consumed (e.g. Alchemist's Maw bash-to-cycle-mode)
		static bool OnButtonInput(RE::PlayerCharacter* a_player, const RE::BSFixedString& a_userEvent, bool a_isDown);

		// Called from AutoLoader for Embermill dynamic spin-up & overheat vent
		// Returns false if Embermill is currently venting/cooling down (blocks firing)
		static bool OnEmbermillPreFire(RE::PlayerCharacter* a_player, float& a_outInterval);

		// Called from Ballistics::ProjectileLaunchThunk before velocity/gravity calculation
		// May swap a_data.projectileBase (Alchemist's Maw 3 liquid modes, Tonal Focuser charge tiers)
		// Returns extra volley count (Trinity Breaker shot 3 -> +2 extra simultaneous shots)
		static int OnProjectileLaunch(RE::PlayerCharacter* a_player, const RE::TESObjectWEAP* a_weap, RE::Projectile::LaunchData& a_data);

		// Called from Perks hit hooks (both Family A MagicTarget and Family B HandleHealthDamage)
		// Adjusts a_damage in-place and schedules main-thread post-hit effects safely via AddTask
		static void OnWeaponHit(RE::PlayerCharacter* a_player, const RE::TESObjectWEAP* a_weap, RE::Actor* a_victim,
			float& a_damage, float a_dist, bool a_isFamilyA);
	};
}
