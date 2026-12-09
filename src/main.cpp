#include "AutoLoader.h"
#include "Ballistics.h"
#include "Config.h"
#include "Forms.h"
#include "Perks.h"
#include "Trigger.h"
#include "V4Weapons.h"

namespace
{
	void SetupLog()
	{
		auto path = SKSE::log::log_directory();
		if (!path) {
			return;
		}
		*path /= "Gunslinger.log"sv;
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
		auto log = std::make_shared<spdlog::logger>("global log"s, std::move(sink));
		log->set_level(spdlog::level::info);
		log->flush_on(spdlog::level::info);
		spdlog::set_default_logger(std::move(log));
		spdlog::set_pattern("[%H:%M:%S.%e] [%l] %v"s);
	}

	void OnSKSEMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		if (!a_msg) {
			return;
		}
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kDataLoaded:
			Gunslinger::Settings::Get().Load();
			if (Gunslinger::Forms::Get().Resolve()) {
				Gunslinger::Ballistics::Install();
				Gunslinger::Perks::Install();
				Gunslinger::AutoLoader::Install();
				Gunslinger::Trigger::Install();
			}
			break;
		case SKSE::MessagingInterface::kNewGame:
		case SKSE::MessagingInterface::kPostLoadGame:
			Gunslinger::Ballistics::ResetState();
			Gunslinger::Perks::ResetState();
			Gunslinger::AutoLoader::ResetState();
			Gunslinger::Trigger::ResetState();
			Gunslinger::V4Weapons::ResetState();
			Gunslinger::AutoLoader::RegisterPlayerSink();
			if (const auto& f = Gunslinger::Forms::Get(); f.loaded) {
				auto* pl = RE::PlayerCharacter::GetSingleton();
				auto  grantSpell = [&](RE::SpellItem* a_spell, const char* a_label) {
					if (!a_spell) {
						logger::warn("[GS] {} spell form did not resolve on load", a_label);
						return;
					}
					if (pl && !pl->HasSpell(a_spell)) {
						pl->AddSpell(a_spell);
						logger::info("[GS] granted {} on load", a_label);
					} else {
						logger::info("[GS] {} already known on load", a_label);
					}
				};
				grantSpell(f.powerRoundSwap, "RoundSwap power");
				grantSpell(f.spDiagProbe, "DiagProbe ability (temp)");
			}
			break;
		default:
			break;
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SetupLog();
	SKSE::Init(a_skse);

	logger::info("Gunslinger v4.0.1 loading...");

	if (auto* messaging = SKSE::GetMessagingInterface()) {
		messaging->RegisterListener(OnSKSEMessage);
	}

	return true;
}
