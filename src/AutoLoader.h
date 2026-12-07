#pragma once

namespace Gunslinger
{
	class AutoLoader
	{
	public:
		static void Install();
		static void RegisterPlayerSink();
		static void ResetState();
		static bool OnRightAttackButton(RE::AttackBlockHandler* a_handler, RE::PlayerCharacter* a_player, bool a_isDown);
	};
}
