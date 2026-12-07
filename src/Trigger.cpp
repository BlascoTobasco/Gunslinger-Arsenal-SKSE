#include "Trigger.h"
#include "AutoLoader.h"
#include "Ballistics.h"
#include "Config.h"
#include "Forms.h"
#include "V4Weapons.h"

namespace Gunslinger
{
	namespace
	{
		struct TriggerState
		{
			std::mutex                            mutex;
			bool                                  armed[2]{ false, false };
			bool                                  readyEventSeen[2]{ false, false };
			bool                                  releaseSent[2]{ false, false };
			bool                                  deferredRelease[2]{ false, false };
			std::chrono::steady_clock::time_point armedAt[2]{};
			std::chrono::steady_clock::time_point releaseSentAt[2]{};
			RE::AttackBlockHandler*               abHandler{ nullptr };
			std::uint32_t                         logCount{ 0 };
		};

		TriggerState g_trig;

		float ElapsedSec(std::chrono::steady_clock::time_point a_then, std::chrono::steady_clock::time_point a_now)
		{
			if (a_then.time_since_epoch().count() == 0) {
				return 999.0f;
			}
			return std::chrono::duration<float>(a_now - a_then).count();
		}

		bool IsOneClickStaff(RE::PlayerCharacter* a_pl, bool a_leftHand)
		{
			const auto& cfg = Settings::Get();
			const auto& f = Forms::Get();
			if (!cfg.bOneClickFirePistols || !f.loaded || !a_pl || a_pl->IsDead()) {
				return false;
			}
			if (!a_pl->AsActorState()->IsWeaponDrawn()) {
				return false;
			}
			auto* eq = a_pl->GetEquippedObject(a_leftHand);
			auto* weap = eq ? eq->As<RE::TESObjectWEAP>() : nullptr;
			return weap && weap->IsStaff() && f.IsGunslingerGun(weap) && weap != f.weapGoldfinger;
		}

		bool CasterHand(const RE::ActorMagicCaster* a_caster, bool& a_outLeft)
		{
			if (!a_caster) {
				return false;
			}
			if (a_caster->castingSource == RE::MagicSystem::CastingSource::kLeftHand) {
				a_outLeft = true;
				return true;
			}
			if (a_caster->castingSource == RE::MagicSystem::CastingSource::kRightHand) {
				a_outLeft = false;
				return true;
			}
			return false;
		}

		bool IsGraphReady(RE::PlayerCharacter* a_pl, bool a_leftHand)
		{
			bool ready = false;
			if (a_pl) {
				a_pl->GetGraphVariableBool(a_leftHand ? "bMLh_Ready" : "bMRh_Ready", ready);
			}
			return ready;
		}

		void FlushDeferredReleaseLocked(int a_hand)
		{
			if (!g_trig.deferredRelease[a_hand]) {
				return;
			}
			g_trig.deferredRelease[a_hand] = false;
			if (auto* ab = g_trig.abHandler) {
#ifdef ENABLE_SKYRIM_AE
				auto& rd = ab->GetRuntimeData();
#else
				auto& rd = *ab;
#endif
				if (a_hand == 1) {
					rd.heldLeft = false;
				} else {
					rd.heldRight = false;
				}
				if (!rd.heldLeft && !rd.heldRight) {
					ab->SetHeldStateActive(false);
				}
			}
		}

		void TryAutoRelease(RE::PlayerCharacter* a_pl, bool a_leftHand)
		{
			if (!IsOneClickStaff(a_pl, a_leftHand)) {
				return;
			}
			auto* mc = a_pl->GetMagicCaster(a_leftHand ? RE::MagicSystem::CastingSource::kLeftHand : RE::MagicSystem::CastingSource::kRightHand);
			if (!mc || mc->state.get() != RE::MagicCaster::State::kReady) {
				return;
			}

			const int  hand = a_leftHand ? 1 : 0;
			const auto now = std::chrono::steady_clock::now();
			const bool graphReady = IsGraphReady(a_pl, a_leftHand);

			bool  shouldRelease = false;
			bool  shouldLog = false;
			bool  evSeen = false;
			float elapsed = 0.0f;
			{
				std::scoped_lock lk(g_trig.mutex);
				if (g_trig.armed[hand]) {
					evSeen = g_trig.readyEventSeen[hand];
					elapsed = ElapsedSec(g_trig.armedAt[hand], now);
					const bool readyToFire = evSeen || graphReady || elapsed >= 0.015f;
					const bool canSend = !g_trig.releaseSent[hand] || ElapsedSec(g_trig.releaseSentAt[hand], now) >= 0.025f;
					if (readyToFire && canSend) {
						g_trig.releaseSent[hand] = true;
						g_trig.releaseSentAt[hand] = now;
						shouldRelease = true;
						if (g_trig.logCount < 25) {
							++g_trig.logCount;
							shouldLog = true;
						}
					}
				}
			}

			if (shouldLog) {
				logger::info("[Trigger] TryAutoRelease queuing release hand={} evSeen={} elapsed={:.3f}s graphReady={}",
					a_leftHand ? "L" : "R", evSeen, elapsed, graphReady);
			}

			if (shouldRelease) {
				if (auto* tasks = SKSE::GetTaskInterface()) {
					tasks->AddTask([a_leftHand]() {
						auto* p = RE::PlayerCharacter::GetSingleton();
						if (!p || p->IsDead() || !p->AsActorState()->IsWeaponDrawn()) {
							return;
						}
						p->SetGraphVariableBool(a_leftHand ? "bWantCastLeft" : "bWantCastRight", false);
						auto* caster = p->GetMagicCaster(a_leftHand ? RE::MagicSystem::CastingSource::kLeftHand : RE::MagicSystem::CastingSource::kRightHand);
						if (caster && (caster->state.get() == RE::MagicCaster::State::kReady || IsGraphReady(p, a_leftHand))) {
							RE::SourceActionMap::DoAction(p, a_leftHand ? RE::DEFAULT_OBJECT::kActionLeftRelease : RE::DEFAULT_OBJECT::kActionRightRelease);
						}
					});
				}
			}
		}

		struct AttackBlockProcessButtonHook
		{
			static void Thunk(RE::AttackBlockHandler* a_this, RE::ButtonEvent* a_event, RE::PlayerControlsData* a_data)
			{
				auto* pl = RE::PlayerCharacter::GetSingleton();
				auto* ue = RE::UserEvents::GetSingleton();
				if (a_this && a_event && pl && ue) {
					const auto& evName = a_event->QUserEvent();

					// v4.0 unique input hooks (Alchemist's Maw bash-to-cycle-mode, Tonal Focuser charge timer)
					if ((a_event->IsDown() || a_event->IsUp()) && V4Weapons::OnButtonInput(pl, evName, a_event->IsDown())) {
						return;
					}

					// Auto-loader crossbows only (all other Family B crossbows keep native hold-to-aim & release-to-fire)
					if (evName == ue->rightAttack && (a_event->IsDown() || a_event->IsUp())) {
						if (AutoLoader::OnRightAttackButton(a_this, pl, a_event->IsDown())) {
							return;
						}
					}

					bool matchedHand = false;
					bool isLeft = false;
					if (evName == ue->rightAttack) {
						matchedHand = true;
						isLeft = false;
					} else if (evName == ue->leftAttack) {
						matchedHand = true;
						isLeft = true;
					}

					if (matchedHand && IsOneClickStaff(pl, isLeft)) {
						const int  hand = isLeft ? 1 : 0;
						const auto now = std::chrono::steady_clock::now();

						if (a_event->IsDown()) {
							bool shouldLog = false;
							{
								std::scoped_lock lk(g_trig.mutex);
								g_trig.armed[hand] = true;
								g_trig.readyEventSeen[hand] = false;
								g_trig.releaseSent[hand] = false;
								g_trig.deferredRelease[hand] = false;
								g_trig.armedAt[hand] = now;
								g_trig.releaseSentAt[hand] = {};
								g_trig.abHandler = a_this;
								if (g_trig.logCount < 25) {
									++g_trig.logCount;
									shouldLog = true;
								}
							}
							if (shouldLog) {
								logger::info("[Trigger] IsDown hand={}", isLeft ? "L" : "R");
							}
						} else if (a_event->IsUp()) {
							bool  swallow = false;
							bool  shouldLog = false;
							float elapsed = 0.0f;
							int   mcState = -1;
							{
								std::scoped_lock lk(g_trig.mutex);
								elapsed = ElapsedSec(g_trig.armedAt[hand], now);
								if (g_trig.armed[hand] && elapsed < 0.65f) {
									swallow = true;
									g_trig.deferredRelease[hand] = true;
									g_trig.abHandler = a_this;
									if (auto* mc = pl->GetMagicCaster(isLeft ? RE::MagicSystem::CastingSource::kLeftHand : RE::MagicSystem::CastingSource::kRightHand)) {
										mcState = static_cast<int>(mc->state.get());
									}
									if (g_trig.logCount < 25) {
										++g_trig.logCount;
										shouldLog = true;
									}
								}
							}
							if (swallow) {
								pl->SetGraphVariableBool(isLeft ? "bWantCastLeft" : "bWantCastRight", true);
								if (shouldLog) {
									logger::info("[Trigger] Swallowed IsUp hand={} elapsed={:.3f}s mcState={} graphReady={}",
										isLeft ? "L" : "R", elapsed, mcState, IsGraphReady(pl, isLeft));
								}
								return;
							}
						}
					}
				}

				func(a_this, a_event, a_data);
			}

			static inline REL::Relocation<decltype(Thunk)> func;
		};

		struct StartChargeImplHook
		{
			static bool Thunk(RE::ActorMagicCaster* a_this)
			{
				const bool ok = func(a_this);
				bool       isLeft = false;
				auto*      pl = RE::PlayerCharacter::GetSingleton();
				if (ok && a_this && pl && a_this->actor == pl && CasterHand(a_this, isLeft) && IsOneClickStaff(pl, isLeft)) {
					a_this->castingTimer = 0.0f;
					std::scoped_lock lk(g_trig.mutex);
					const int        hand = isLeft ? 1 : 0;
					if (!g_trig.armed[hand]) {
						g_trig.armed[hand] = true;
						g_trig.readyEventSeen[hand] = false;
						g_trig.releaseSent[hand] = false;
						g_trig.armedAt[hand] = std::chrono::steady_clock::now();
					}
				}
				return ok;
			}

			static inline REL::Relocation<decltype(Thunk)> func;
		};

		struct SetCastingTimerForChargeHook
		{
			static void Thunk(RE::ActorMagicCaster* a_this)
			{
				func(a_this);
				bool  isLeft = false;
				auto* pl = RE::PlayerCharacter::GetSingleton();
				if (a_this && pl && a_this->actor == pl && CasterHand(a_this, isLeft) && IsOneClickStaff(pl, isLeft)) {
					a_this->castingTimer = 0.0f;
				}
			}

			static inline REL::Relocation<decltype(Thunk)> func;
		};

		struct StartReadyImplHook
		{
			static void Thunk(RE::ActorMagicCaster* a_this)
			{
				func(a_this);
				bool  isLeft = false;
				auto* pl = RE::PlayerCharacter::GetSingleton();
				if (a_this && pl && a_this->actor == pl && CasterHand(a_this, isLeft)) {
					TryAutoRelease(pl, isLeft);
				}
			}

			static inline REL::Relocation<decltype(Thunk)> func;
		};

		struct InterruptCastImplHook
		{
			static void Thunk(RE::ActorMagicCaster* a_this, bool a_depleteEnergy)
			{
				bool  isLeft = false;
				auto* pl = RE::PlayerCharacter::GetSingleton();
				if (a_this && pl && a_this->actor == pl && CasterHand(a_this, isLeft)) {
					const int  hand = isLeft ? 1 : 0;
					const auto now = std::chrono::steady_clock::now();
					bool       absorb = false;
					bool       shouldLog = false;
					{
						std::scoped_lock lk(g_trig.mutex);
						if (IsOneClickStaff(pl, isLeft) && g_trig.armed[hand] && ElapsedSec(g_trig.armedAt[hand], now) < 0.65f) {
							auto* st = pl->AsActorState();
							if (st->GetWeaponState() == RE::WEAPON_STATE::kDrawn &&
								!st->IsStaggered() && !st->IsSprinting() && !pl->IsDead()) {
								absorb = true;
								if (g_trig.logCount < 25) {
									++g_trig.logCount;
									shouldLog = true;
								}
							}
						}
						if (!absorb) {
							g_trig.armed[hand] = false;
							g_trig.readyEventSeen[hand] = false;
							g_trig.releaseSent[hand] = false;
							FlushDeferredReleaseLocked(hand);
						}
					}
					if (absorb) {
						pl->SetGraphVariableBool(isLeft ? "bWantCastLeft" : "bWantCastRight", true);
						if (shouldLog) {
							logger::info("[Trigger] Absorbed premature InterruptCast hand={}", isLeft ? "L" : "R");
						}
						return;
					}
				}
				func(a_this, a_depleteEnergy);
			}

			static inline REL::Relocation<decltype(Thunk)> func;
		};
	}

	void Trigger::Install()
	{
		const std::size_t               processButtonSlot = REL::Module::IsAtLeast(SKSE::RUNTIME_SSE_1_7_99) ? 0x06 : 0x04;
		REL::Relocation<std::uintptr_t> abVT{ RE::VTABLE_AttackBlockHandler[0] };
		AttackBlockProcessButtonHook::func = abVT.write_vfunc(processButtonSlot, AttackBlockProcessButtonHook::Thunk);

		REL::Relocation<std::uintptr_t> mcVT{ RE::VTABLE_ActorMagicCaster[0] };
		StartChargeImplHook::func = mcVT.write_vfunc(0x04, StartChargeImplHook::Thunk);
		StartReadyImplHook::func = mcVT.write_vfunc(0x05, StartReadyImplHook::Thunk);
		InterruptCastImplHook::func = mcVT.write_vfunc(0x08, InterruptCastImplHook::Thunk);
		SetCastingTimerForChargeHook::func = mcVT.write_vfunc(0x14, SetCastingTimerForChargeHook::Thunk);

		logger::info("Installed Trigger hooks (AttackBlockHandler::ProcessButton + ActorMagicCaster).");
	}

	void Trigger::ResetState()
	{
		std::scoped_lock lk(g_trig.mutex);
		for (int i = 0; i < 2; ++i) {
			g_trig.armed[i] = false;
			g_trig.readyEventSeen[i] = false;
			g_trig.releaseSent[i] = false;
			g_trig.deferredRelease[i] = false;
			g_trig.armedAt[i] = {};
			g_trig.releaseSentAt[i] = {};
		}
		g_trig.abHandler = nullptr;
		g_trig.logCount = 0;
	}

	void Trigger::OnAnimEvent(std::string_view a_tag)
	{
		auto* pl = RE::PlayerCharacter::GetSingleton();
		if (!pl) {
			return;
		}
		if (a_tag == "MRh_SpellReady_Event" || a_tag == "MLh_SpellReady_Event") {
			const bool isLeft = (a_tag == "MLh_SpellReady_Event");
			const int  hand = isLeft ? 1 : 0;
			bool       shouldLog = false;
			{
				std::scoped_lock lk(g_trig.mutex);
				if (g_trig.armed[hand]) {
					g_trig.readyEventSeen[hand] = true;
					if (g_trig.logCount < 25) {
						++g_trig.logCount;
						shouldLog = true;
					}
				}
			}
			if (shouldLog) {
				logger::info("[Trigger] {} hand={}", a_tag, isLeft ? "L" : "R");
			}
			TryAutoRelease(pl, isLeft);
		} else if (a_tag == "MRh_SpellFire_Event" || a_tag == "MLh_SpellFire_Event") {
			const bool isLeft = (a_tag == "MLh_SpellFire_Event");
			const int  hand = isLeft ? 1 : 0;
			bool       shouldLog = false;
			{
				std::scoped_lock lk(g_trig.mutex);
				const bool wasArmed = g_trig.armed[hand];
				g_trig.armed[hand] = false;
				g_trig.readyEventSeen[hand] = false;
				g_trig.releaseSent[hand] = false;
				FlushDeferredReleaseLocked(hand);
				if (wasArmed && g_trig.logCount < 25) {
					++g_trig.logCount;
					shouldLog = true;
				}
			}
			if (shouldLog) {
				logger::info("[Trigger] {} cleared armed hand={}", a_tag, isLeft ? "L" : "R");
			}
		}
	}

	void Trigger::Update(RE::PlayerCharacter* a_player)
	{
		if (!a_player) {
			return;
		}
		bool       checkHand[2]{ false, false };
		const auto now = std::chrono::steady_clock::now();
		{
			std::scoped_lock lk(g_trig.mutex);
			for (int i = 0; i < 2; ++i) {
				if (g_trig.armed[i]) {
					if (ElapsedSec(g_trig.armedAt[i], now) >= 0.65f) {
						g_trig.armed[i] = false;
						g_trig.readyEventSeen[i] = false;
						g_trig.releaseSent[i] = false;
						FlushDeferredReleaseLocked(i);
					} else {
						checkHand[i] = true;
					}
				}
			}
		}
		if (checkHand[0]) {
			TryAutoRelease(a_player, false);
		}
		if (checkHand[1]) {
			TryAutoRelease(a_player, true);
		}
	}
}
