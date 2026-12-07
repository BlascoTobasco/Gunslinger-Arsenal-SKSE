#pragma once

namespace Gunslinger
{
	class Trigger
	{
	public:
		static void Install();
		static void ResetState();
		static void OnAnimEvent(std::string_view a_tag);
		static void Update(RE::PlayerCharacter* a_player);
	};
}
