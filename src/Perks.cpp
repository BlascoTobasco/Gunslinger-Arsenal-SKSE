#include "Perks.h"
#include "Ballistics.h"
#include "Config.h"
#include "V4Weapons.h"

namespace Gunslinger
{
	namespace
	{
		struct RuntimeState
		{
			std::mutex mutex;
			std::chrono::steady_clock::time_point lastMoveTime{ std::chrono::steady_clock::now() };
			std::chrono::steady_clock::time_point lastShotTime{};
			std::chrono::steady_clock::time_point lastTimeRight{};
			std::chrono::steady_clock::time_point lastTimeLeft{};
			std::chrono::steady_clock::time_point heavyStackTime{};

			const RE::TESObjectWEAP* lastWeapon{ nullptr };
			std::int32_t             freshShots{ 0 };
			std::int32_t             shotIndex{ 0 };
			RE::FormID               lastTgt{ 0 };
			RE::FormID               lastTgtRight{ 0 };
			RE::FormID               lastTgtLeft{ 0 };

			std::int32_t             heavyStacks{ 0 };
			RE::FormID               heavyTarget{ 0 };

			std::int32_t             chamberStreak{ 0 };
			RE::FormID               chamberTarget{ 0 };
			bool                     chamberReady{ false };

			std::unordered_map<RE::FormID, std::chrono::steady_clock::time_point> proneTargets;
		};

		RuntimeState g_state;
		std::mutex g_detectMutex;
		std::unordered_map<RE::FormID, std::chrono::steady_clock::time_point> g_lastUndetected;

		struct ActiveImpact
		{
			bool       active{ false };
			RE::Actor* victim{ nullptr };
			float      mult{ 1.0f };
		};
		thread_local ActiveImpact g_activeImpact;

		float ElapsedSec(std::chrono::steady_clock::time_point a_then, std::chrono::steady_clock::time_point a_now)
		{
			return std::chrono::duration<float>(a_now - a_then).count();
		}

		bool RandomChance(int a_oneInN)
		{
			static thread_local std::mt19937 rng{ std::random_device{}() };
			std::uniform_int_distribution<int> dist(1, a_oneInN);
			return dist(rng) == 1;
		}

		float PushForceForFamily(GunFamily a_fam)
		{
			switch (a_fam) {
			case GunFamily::Shotgun: return 18.0f;
			case GunFamily::Heavy: return 24.0f;
			case GunFamily::Rifle: return 10.0f;
			default: return 6.0f;
			}
		}

		void PushTargetAway(RE::Actor* a_caster, RE::Actor* a_target, float a_force)
		{
			if (!a_caster || !a_target) {
				return;
			}
			if (auto* proc = a_target->GetActorRuntimeData().currentProcess) {
				proc->KnockExplosion(a_target, a_caster->GetPosition(), a_force);
			}
		}

		bool IsStationary(RE::PlayerCharacter* a_pl, std::chrono::steady_clock::time_point a_now)
		{
			float spd = 0.0f;
			a_pl->GetGraphVariableFloat("Speed", spd);
			return spd < 1.0f && ElapsedSec(g_state.lastMoveTime, a_now) >= 3.0f;
		}

		bool IsTargetProne(RE::Actor* a_tgt, std::chrono::steady_clock::time_point a_now)
		{
			if (!a_tgt) {
				return false;
			}
			const auto& f = Forms::Get();
			if (auto* state = a_tgt->AsActorState(); state && state->GetKnockState() == RE::KNOCK_STATE_ENUM::kDown) {
				return true;  // genuinely knocked down (explosions, pushes), not only Kneecapper-marked
			}
			if (f.efProne && a_tgt->AsMagicTarget() && a_tgt->AsMagicTarget()->HasMagicEffect(f.efProne)) {
				return true;
			}
			auto it = g_state.proneTargets.find(a_tgt->GetFormID());
			return it != g_state.proneTargets.end() && ElapsedSec(it->second, a_now) <= 3.5f;
		}

		std::int32_t StackCap(RE::PlayerCharacter* a_pl)
		{
			const auto& f = Forms::Get();
			if (f.pkSustained3 && a_pl->HasPerk(f.pkSustained3)) return 100;
			if (f.pkSustained2 && a_pl->HasPerk(f.pkSustained2)) return 60;
			if (f.pkSustained1 && a_pl->HasPerk(f.pkSustained1)) return 30;
			return 0;
		}

		bool UpdateTargetTrackingLocked(RE::PlayerCharacter* a_pl, GunFamily a_fam, RE::Actor* a_tgt, bool a_leftHand, std::chrono::steady_clock::time_point a_now)
		{
			const RE::FormID tgtId = a_tgt->GetFormID();
			if (tgtId == g_state.lastTgt && ElapsedSec(g_state.lastShotTime, a_now) < 0.06f) {
				return false;
			}
			if (tgtId == g_state.lastTgt && ElapsedSec(g_state.lastShotTime, a_now) <= 1.0f) {
				g_state.shotIndex += 1;
			} else {
				g_state.shotIndex = 1;
			}
			g_state.lastTgt = tgtId;
			g_state.lastShotTime = a_now;

			if (!a_leftHand) {
				g_state.lastTgtRight = tgtId;
				g_state.lastTimeRight = a_now;
			} else {
				g_state.lastTgtLeft = tgtId;
				g_state.lastTimeLeft = a_now;
			}

			// Heavy sustained stacks
			const auto cap = StackCap(a_pl);
			if (a_fam == GunFamily::Heavy && cap > 0) {
				if (tgtId == g_state.heavyTarget && ElapsedSec(g_state.heavyStackTime, a_now) <= 2.0f) {
					g_state.heavyStacks = std::min(cap, g_state.heavyStacks + 1);
				} else {
					g_state.heavyStacks = 1;
				}
				g_state.heavyTarget = tgtId;
				g_state.heavyStackTime = a_now;
			} else {
				g_state.heavyStacks = 0;
			}

			// Chamber check
			const auto& f = Forms::Get();
			g_state.chamberReady = false;
			if (a_fam == GunFamily::Rifle && f.pkChamber && a_pl->HasPerk(f.pkChamber)) {
				if (tgtId == g_state.chamberTarget) {
					g_state.chamberStreak += 1;
				} else {
					g_state.chamberTarget = tgtId;
					g_state.chamberStreak = 1;
				}
				if (g_state.chamberStreak >= 4) {
					g_state.chamberReady = true;
					g_state.chamberStreak = 0;
				}
			} else {
				g_state.chamberStreak = 0;
				g_state.chamberTarget = 0;
			}
			return true;
		}

		float ChooseBonusPctLocked(RE::PlayerCharacter* a_pl, GunFamily a_fam, RE::Actor* a_tgt, float a_dist, float a_hpPct,
			bool a_akimbo, bool a_fresh, bool a_stationary, bool a_prone, bool a_detected, bool a_leftHand, std::chrono::steady_clock::time_point a_now,
			bool& a_outKnockdown, RE::SpellItem*& a_outFollowupMark)
		{
			const auto& f = Forms::Get();
			a_outKnockdown = false;
			a_outFollowupMark = nullptr;

			// Overwatch is a RIDER (knockdown + consumes the 3 s stand-still charge) that applies whenever it is
			// armed, even when a stronger damage tier below wins the single-winner choice (v4.1).
			const bool overwatchArmed = a_fam == GunFamily::Rifle && f.pkOverwatch && a_pl->HasPerk(f.pkOverwatch) && a_stationary;
			if (overwatchArmed) {
				a_outKnockdown = true;
				g_state.lastMoveTime = a_now;  // consume: fresh 3s stationary required before next proc
			}

			const bool deadPair = a_leftHand
				? (g_state.lastTgtRight == a_tgt->GetFormID() && ElapsedSec(g_state.lastTimeRight, a_now) <= 1.5f)
				: (g_state.lastTgtLeft == a_tgt->GetFormID() && ElapsedSec(g_state.lastTimeLeft, a_now) <= 1.5f);

			const float bellRange = (f.pkBell2 && a_pl->HasPerk(f.pkBell2)) ? 300.0f : 200.0f;
			const float osokThresh = (f.pkOSOK2 && a_pl->HasPerk(f.pkOSOK2)) ? 0.90f : 0.999f;
			const float coupThresh = ((f.pkCoup2 && a_pl->HasPerk(f.pkCoup2)) || (f.pkCoup3 && a_pl->HasPerk(f.pkCoup3))) ? 0.50f : 0.30f;

			// 150%
			if (a_fam == GunFamily::Shotgun && f.pkBell1 && a_pl->HasPerk(f.pkBell1)) {
				if ((a_prone && a_dist <= bellRange) || (f.pkBell3 && a_pl->HasPerk(f.pkBell3) && a_dist <= bellRange && a_hpPct <= 0.50f)) {
					return 1.50f;
				}
			}
			if (a_fam == GunFamily::Rifle && f.pkOSOK3 && a_pl->HasPerk(f.pkOSOK3) && a_hpPct >= 0.90f) {
				return 1.50f;
			}

			// 125%
			if (a_fam == GunFamily::Rifle && f.pkCold3 && a_pl->HasPerk(f.pkCold3) && !a_detected) {
				return 1.25f;
			}

			// 100%
			if (overwatchArmed) {
				return 1.00f;
			}
			if (a_fam == GunFamily::Pistol && f.pkDeadMan && a_pl->HasPerk(f.pkDeadMan) && a_akimbo && deadPair) {
				a_outKnockdown = true;
				return 1.00f;
			}
			if (a_fam == GunFamily::Rifle && f.pkOSOK1 && a_pl->HasPerk(f.pkOSOK1) && a_hpPct >= osokThresh) {
				return 1.00f;
			}
			if (a_fam == GunFamily::Pistol && f.pkCoup1 && a_pl->HasPerk(f.pkCoup1) && a_hpPct < coupThresh) {
				return 1.00f;
			}
			if (a_fam == GunFamily::Rifle && f.pkCold2 && a_pl->HasPerk(f.pkCold2) && !a_detected) {
				return 1.00f;
			}

			// 75%
			if (a_fam == GunFamily::Rifle && f.pkCold1 && a_pl->HasPerk(f.pkCold1) && !a_detected) {
				return 0.75f;
			}

			// 50%
			if (f.pkQuick1 && a_pl->HasPerk(f.pkQuick1) && a_fresh) {
				return 0.50f;
			}
			if (a_fam == GunFamily::Shotgun && f.pkDouble1 && a_pl->HasPerk(f.pkDouble1) && g_state.shotIndex >= 2) {
				const bool hasDouble2 = f.pkDouble2 && a_pl->HasPerk(f.pkDouble2);
				if (g_state.shotIndex == 2 || (hasDouble2 && g_state.shotIndex == 3)) {
					return 0.50f;
				}
			}
			if (a_fam == GunFamily::Rifle && f.pkSteady3 && a_pl->HasPerk(f.pkSteady3) && a_stationary) {
				// not consumed: "standing still for 3s adds +50%" holds for every shot while you stay still (v4.1)
				return 0.50f;
			}
			if (a_fam == GunFamily::Rifle && g_state.chamberReady) {
				return 0.50f;
			}

			// 25% - Akimbo 1
			if (a_fam == GunFamily::Pistol && f.pkAkimbo1 && a_pl->HasPerk(f.pkAkimbo1) && a_akimbo) {
				return 0.25f;
			}

			return 0.0f;
		}

		// Position-based AoE perks (Shockwave / No Witnesses / Crater). They only need the victim's
		// POSITION, so they also run when the victim died from the hit (v4.1: a killing blow used to
		// skip them, which made No Witnesses -- it needs an enemy under 20% health -- almost never fire).
		void ApplyAreaPerks(RE::PlayerCharacter* a_pl, GunFamily a_fam, RE::Actor* a_tgt, float a_dist, float a_hpPct, std::int32_t a_heavyStacks)
		{
			const auto& f = Forms::Get();
			// Every hostile to the player within radius of a centre point. Handles are copied first so a
			// cast that changes the process list cannot invalidate the iteration.
			auto forEachHostileNear = [&](const RE::NiPoint3& centre, float radius, auto&& fn) {
				if (auto* plists = RE::ProcessLists::GetSingleton()) {
					std::vector<RE::ActorHandle> handles(plists->highActorHandles.begin(), plists->highActorHandles.end());
					for (auto& ah : handles) {
						auto  optr = ah.get();
						auto* other = optr.get();
						if (!other || other == a_pl || other->IsDead()) continue;
						if (!other->IsHostileToActor(a_pl)) continue;
						if (other->GetPosition().GetDistance(centre) > radius) continue;
						fn(other);
					}
				}
			};
			const float shockRange = (f.pkShock2 && a_pl->HasPerk(f.pkShock2)) ? 300.0f : 200.0f;
			if (a_fam == GunFamily::Shotgun && f.pkShock1 && a_pl->HasPerk(f.pkShock1) && a_dist <= shockRange) {
				static std::atomic<int> s_shockLog{ 0 };
				if (s_shockLog.fetch_add(1) < 25) {
					logger::info("[Perks] Shockwave proc victim=0x{:08X} range={:.0f} victimDead={}", a_tgt->GetFormID(), shockRange, a_tgt->IsDead());
				}
				const auto centre = a_tgt->GetPosition();
				const bool shock3 = f.pkShock3 && a_pl->HasPerk(f.pkShock3);
				const bool shock2 = f.pkShock2 && a_pl->HasPerk(f.pkShock2);
				forEachHostileNear(centre, shockRange, [&](RE::Actor* other) {
					if (shock3 && other->GetPosition().GetDistance(centre) <= 150.0f) {
						Perks::Knockdown(a_pl, a_fam, other);
					} else {
						Perks::CastOn(f.spStaggerSingle, other, a_pl);
						if (shock2) {
							// Shockwave II (v4.1): the blast also shoves enemies back (replaces the unimplementable "twice as hard" stagger)
							PushTargetAway(a_pl, other, PushForceForFamily(a_fam));
						}
					}
				});
			}
			if (a_fam == GunFamily::Shotgun && f.pkNoWitnesses && a_pl->HasPerk(f.pkNoWitnesses) && a_hpPct < 0.20f) {
				static std::atomic<int> s_fearLog{ 0 };
				if (s_fearLog.fetch_add(1) < 25) {
					logger::info("[Perks] No Witnesses proc victim=0x{:08X} victimDead={}", a_tgt->GetFormID(), a_tgt->IsDead());
				}
				const auto centre = a_tgt->GetPosition();
				forEachHostileNear(centre, 400.0f, [&](RE::Actor* other) {
					Perks::CastOn(f.spFear400, other, a_pl);
				});
			}
			if (a_fam == GunFamily::Heavy && a_heavyStacks >= 10 && f.pkCrater1 && a_pl->HasPerk(f.pkCrater1)) {
				static std::atomic<int> s_craterLog{ 0 };
				if (s_craterLog.fetch_add(1) < 25) {
					logger::info("[Perks] Crater proc victim=0x{:08X} stacks={} victimDead={}", a_tgt->GetFormID(), a_heavyStacks, a_tgt->IsDead());
				}
				const auto centre = a_tgt->GetPosition();
				const bool crater3 = f.pkCrater3 && a_pl->HasPerk(f.pkCrater3);
				const bool crater2 = f.pkCrater2 && a_pl->HasPerk(f.pkCrater2);
				const float craterRange = (crater3 || crater2) ? 300.0f : 200.0f;
				forEachHostileNear(centre, craterRange, [&](RE::Actor* other) {
					if (crater3 && other->GetPosition().GetDistance(centre) <= 150.0f) {
						Perks::Knockdown(a_pl, a_fam, other);
					} else {
						Perks::CastOn(f.spStaggerSingle, other, a_pl);
					}
				});
			}
		}

		void ApplyControlAndRounds(RE::PlayerCharacter* a_pl, GunFamily a_fam, RE::Actor* a_tgt, float a_dist, float a_hpPct,
			bool a_akimbo, bool a_fresh, bool a_detected, bool a_leftHand, std::int32_t a_heavyStacks, std::int32_t a_shotIndex,
			std::chrono::steady_clock::time_point a_now)
		{
			const auto& f = Forms::Get();

			if (a_fam == GunFamily::Pistol && a_akimbo) {
				if (f.pkAkimbo2 && a_pl->HasPerk(f.pkAkimbo2)) {
					Perks::CastOn(f.spStaggerSingle, a_tgt, a_pl);
				}
				if (f.pkAkimbo3 && a_pl->HasPerk(f.pkAkimbo3)) {
					Perks::CastOn(f.spMark40, a_tgt, a_pl);
				}
			}
			// Duelist / Akimbo marks apply on every qualifying hit, independent of the single-winner bonus tier
			if (a_fam == GunFamily::Pistol) {
				if (f.pkDuelist3 && a_pl->HasPerk(f.pkDuelist3)) {
					Perks::CastOn(f.spMark40Drain, a_tgt, a_pl);
				} else if (f.pkDuelist2 && a_pl->HasPerk(f.pkDuelist2)) {
					Perks::CastOn(f.spMark40Slow, a_tgt, a_pl);
				} else if (f.pkDuelist1 && a_pl->HasPerk(f.pkDuelist1)) {
					Perks::CastOn(f.spMark40, a_tgt, a_pl);
				}
				if (a_akimbo && f.pkAkimbo1 && a_pl->HasPerk(f.pkAkimbo1)) {
					Perks::CastOn(f.spMark25, a_tgt, a_pl);
				}
			}
			if (f.pkQuick2 && a_pl->HasPerk(f.pkQuick2) && a_fresh) {
				Perks::CastOn(f.spStaggerSingle, a_tgt, a_pl);
			}
			if (a_fam == GunFamily::Shotgun && f.pkKnee1 && a_pl->HasPerk(f.pkKnee1)) {
				const float kneeRange = (f.pkKnee2 && a_pl->HasPerk(f.pkKnee2)) ? 300.0f : 200.0f;
				if (a_tgt->AsActorState()->IsSprinting() || a_dist <= kneeRange) {
					if (f.pkKnee3 && a_pl->HasPerk(f.pkKnee3)) {
						PushTargetAway(a_pl, a_tgt, PushForceForFamily(a_fam) * 2.0f);
					} else {
						Perks::Knockdown(a_pl, a_fam, a_tgt);
					}
					Perks::CastOn(f.spProne, a_tgt, a_pl);
					std::scoped_lock lk(g_state.mutex);
					g_state.proneTargets[a_tgt->GetFormID()] = a_now;
				}
			}
			if (a_fam == GunFamily::Shotgun && a_dist <= 200.0f && f.pkBreach1 && a_pl->HasPerk(f.pkBreach1)) {
				bool isBlocking = false;
				a_tgt->GetGraphVariableBool("IsBlocking", isBlocking);
				if (isBlocking) {
					// Breach is C++-only since 2026-12-10 (ESP ModTargetStagger EPs removed:
					// they double-fired with this branch and could not express T2 duration).
					if (f.pkBreach2 && a_pl->HasPerk(f.pkBreach2)) {
						Perks::CastOn(f.spStaggerSingle2s, a_tgt, a_pl);
					} else {
						Perks::CastOn(f.spStaggerSingle, a_tgt, a_pl);
					}
					if (f.pkBreach3 && a_pl->HasPerk(f.pkBreach3) && f.spStaggerSingle) {
						// Flinch every other hostile within 300u of the victim (Coup III enumeration precedent)
						static std::atomic<int> s_breach3Log{ 0 };
						if (s_breach3Log.fetch_add(1) < 25) {
							logger::info("[Perks] Breach III flinch enumeration victim=0x{:08X}", a_tgt->GetFormID());
						}
						const auto victimPos = a_tgt->GetPosition();
						if (auto* plists = RE::ProcessLists::GetSingleton()) {
							for (auto& ah : plists->highActorHandles) {
								auto optr = ah.get();
								auto* other = optr.get();
								if (!other || other == a_tgt || other->IsDead()) continue;
								if (!other->IsHostileToActor(a_pl)) continue;
								if (other->GetPosition().GetDistance(victimPos) <= 300.0f) {
									Perks::CastOn(f.spStaggerSingle, other, a_pl);
								}
							}
						}
					}
				}
			}
			ApplyAreaPerks(a_pl, a_fam, a_tgt, a_dist, a_hpPct, a_heavyStacks);
			if (a_fam == GunFamily::Shotgun && f.pkDouble3 && a_pl->HasPerk(f.pkDouble3) && a_shotIndex >= 3) {
				Perks::Knockdown(a_pl, a_fam, a_tgt);
			}
			if (a_fam == GunFamily::Rifle && f.pkCold3 && a_pl->HasPerk(f.pkCold3) && !a_detected) {
				Perks::CastOn(f.spStaggerSingle, a_tgt, a_pl);
			}
			if (a_fam == GunFamily::Heavy && f.pkOverpressure && a_pl->HasPerk(f.pkOverpressure)) {
				const auto cap = StackCap(a_pl);
				if (cap > 0 && a_heavyStacks >= cap) {
					Perks::CastOn(f.spBlast, a_tgt, a_pl);
					if (f.exExplosive) {
						a_tgt->PlaceObjectAtMe(f.exExplosive, false);
					}
				}
			}

			// Gunsmith's Kit Round Swap (pistols)
			if (a_fam == GunFamily::Pistol && f.pkKit1 && a_pl->HasPerk(f.pkKit1)) {
				int r = 0;
				if (a_leftHand && f.roundLeft) {
					r = static_cast<int>(f.roundLeft->value);
				} else if (!a_leftHand && f.roundRight) {
					r = static_cast<int>(f.roundRight->value);
				}
				RE::SpellItem* rSpell = nullptr;
				RE::BGSExplosion* rExp = nullptr;
				switch (r) {
				case 1: rSpell = f.spRoundFire; rExp = f.exFire; break;
				case 2: rSpell = f.spRoundFrost; rExp = f.exFrost; break;
				case 3: rSpell = f.spRoundShock; rExp = f.exShock; break;
				case 4: rSpell = f.spRoundPoison; break;
				case 5: rSpell = f.spRoundAP; break;
				case 6: rSpell = f.spRoundExplosive; rExp = f.exExplosive; break;
				default: break;
				}
				// Round tiers are gated by Gunsmith Kit II/III perks (Papyrus menu also gates selection)
				if ((r == 3 || r == 4) && !(f.pkKit2 && a_pl->HasPerk(f.pkKit2))) {
					rSpell = nullptr;
					rExp = nullptr;  // shock round's explosion must not leak without Kit II
				}
				if (r >= 5 && !(f.pkKit3 && a_pl->HasPerk(f.pkKit3))) {
					rSpell = nullptr;
					rExp = nullptr;
				}
				if (rSpell) Perks::CastOn(rSpell, a_tgt, a_pl);
				if (rExp) a_tgt->PlaceObjectAtMe(rExp, false);
			}
		}

		// --- VTable Hooks --------------------------------------------------------------------
		template <int Id>
		struct MagicTargetAddTargetHook
		{
			static bool Thunk(RE::MagicTarget* a_this, RE::MagicTarget::AddTargetData& a_data)
			{
				static std::atomic<int> s_mtFires{ 0 };
				if (s_mtFires.fetch_add(1) == 0) {
					logger::info("[Perks] MT hook fired (first), casterIsPlayer={}", a_data.caster == RE::PlayerCharacter::GetSingleton());
				}
				// Entry probe (diagnostic): player-caster only, so ambient NPC-cast volume at
				// load cannot exhaust the log budget before a Gunslinger shot. Runs before all
				// gates so entry stays observable even if keyword/weapon gates fail downstream.
				if (a_data.caster == RE::PlayerCharacter::GetSingleton()) {
					static std::atomic<int> s_mtPlayerProbe{ 0 };
					if (s_mtPlayerProbe.fetch_add(1) < 50) {
						auto* statsObj    = a_this ? a_this->GetTargetStatsObject() : nullptr;
						auto* victimActor = statsObj ? statsObj->As<RE::Actor>() : nullptr;
						logger::info("[Probe] MT player-caster entry tid={} victim={} spell={} effect={} mag={:.2f}",
							GetCurrentThreadId(),
							victimActor ? victimActor->GetFormID() : RE::FormID{ 0 },
							a_data.magicItem ? a_data.magicItem->GetFormID() : RE::FormID{ 0 },
							a_data.effect && a_data.effect->baseEffect ? a_data.effect->baseEffect->GetFormID() : RE::FormID{ 0 },
							a_data.magnitude);
					}
				}
				const auto& cfg = Settings::Get();
				const auto& f = Forms::Get();
				auto* pl = RE::PlayerCharacter::GetSingleton();

				bool            postEffects = false;
				bool            postCounted = true;  // shotgun: only the counted (first) pellet runs post-effects
				bool            coupLethal = false;
				RE::NiPoint3    coupVictimPos{};
				RE::Actor*      victim = nullptr;
				GunFamily       fam = GunFamily::None;
				bool            leftHand = false;
				float           dist = 0.0f;
				float           hpPct = 1.0f;
				bool            akimbo = false;
				bool            fresh = false;
				bool            detected = true;
				std::int32_t    hStacks = 0;
				std::int32_t    sIdx = 1;
				bool            knockdown = false;
				RE::SpellItem*  followupMark = nullptr;
				const auto      now = std::chrono::steady_clock::now();

				if (cfg.bEnablePerkEngine && f.loaded && pl && a_data.caster == pl && a_data.effect && a_data.effect->baseEffect) {
					auto* mgef = a_data.effect->baseEffect;
					const bool isPistolMGEF = (f.kwMGEFPistol && mgef->HasKeyword(f.kwMGEFPistol));
					const bool isShotgunMGEF = (f.kwMGEFShotgun && mgef->HasKeyword(f.kwMGEFShotgun));
					const bool isHealthDmg = (mgef->GetArchetype() == RE::EffectArchetypes::ArchetypeID::kValueModifier &&
						mgef->data.primaryAV == RE::ActorValue::kHealth && mgef->IsHostile());

					if ((isPistolMGEF || isShotgunMGEF) && isHealthDmg) {
						auto* statsObj = a_this ? a_this->GetTargetStatsObject() : nullptr;
						victim = statsObj ? statsObj->As<RE::Actor>() : nullptr;
						if (victim && victim != pl && !victim->IsDead()) {
							leftHand = (a_data.castingSource == RE::MagicSystem::CastingSource::kLeftHand);
							auto* equipped = pl->GetEquippedObject(leftHand);
							auto* weap = equipped ? equipped->As<RE::TESObjectWEAP>() : nullptr;
							if (!weap) {
								equipped = pl->GetEquippedObject(!leftHand);
								weap = equipped ? equipped->As<RE::TESObjectWEAP>() : nullptr;
							}
							fam = weap ? f.GetGunFamily(weap) : (isShotgunMGEF ? GunFamily::Shotgun : GunFamily::Pistol);

							bool countedHit = false;
							float totalMult = Perks::ComputeBaseFamilyMultiplier(pl, fam);
							if (cfg.bEnablePelletSpread && weap && f.IsShotgunWeapon(weap)) {
								const auto [pellets, _] = Ballistics::GetShotgunPelletParams(weap);
								if (pellets > 1) {
									totalMult *= (cfg.fPelletDamageTotalMult / static_cast<float>(pellets));
								}
							}

							dist = pl->GetPosition().GetDistance(victim->GetPosition());
							const float maxHP = victim->GetActorValueMax(RE::ActorValue::kHealth);
							const float curHP = victim->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
							hpPct = (maxHP > 0.0f) ? std::clamp(curHP / maxHP, 0.0f, 1.0f) : 1.0f;
							akimbo = f.IsAkimbo(pl);

							{
								std::scoped_lock lk(g_state.mutex);
								g_state.lastWeapon = weap;
								fresh = (g_state.freshShots <= 1) || (f.pkQuick3 && pl->HasPerk(f.pkQuick3) && g_state.freshShots <= 2);
								const bool stationary = IsStationary(pl, now);
								const bool prone = IsTargetProne(victim, now);
								detected = !Perks::PlayerUndetectedBy(victim);
								countedHit = UpdateTargetTrackingLocked(pl, fam, victim, leftHand, now);
								hStacks = g_state.heavyStacks;
								sIdx = g_state.shotIndex;

								const float bonusPct = ChooseBonusPctLocked(pl, fam, victim, dist, hpPct, akimbo, fresh, stationary, prone, detected, leftHand, now, knockdown, followupMark);
								totalMult *= (1.0f + bonusPct);
							}

							if (countedHit && f.pkLucky && pl->HasPerk(f.pkLucky) && RandomChance(10)) {
								totalMult *= 2.0f;
							}

							a_data.magnitude *= totalMult;
							V4Weapons::OnWeaponHit(pl, weap, victim, a_data.magnitude, dist, true);
							{
								const float coupThresh = ((f.pkCoup2 && pl->HasPerk(f.pkCoup2)) || (f.pkCoup3 && pl->HasPerk(f.pkCoup3))) ? 0.50f : 0.30f;
								coupLethal = (fam == GunFamily::Pistol && f.pkCoup3 && pl->HasPerk(f.pkCoup3) && hpPct < coupThresh && a_data.magnitude >= curHP);
								coupVictimPos = victim->GetPosition();
							}
							postEffects = true;
							postCounted = countedHit;
						}
					}
				}

				// Family B instantaneous weapon-enchant effects (no AED/AEE keyword, duration 0) apply per
				// pellet unless scaled here. Duration/PeakValue effects are NoRecast/peak-managed by the
				// engine and must NOT be scaled. This branch only rescales magnitude; no perk/tracking.
				if (!postEffects && cfg.bEnablePerkEngine && f.loaded && pl && a_data.caster == pl && a_data.effect && a_data.effect->baseEffect) {
					auto* mgef2 = a_data.effect->baseEffect;
					const bool isInstantHealthMag = mgef2->GetArchetype() == RE::EffectArchetypes::ArchetypeID::kValueModifier &&
						(mgef2->data.primaryAV == RE::ActorValue::kHealth || mgef2->data.primaryAV == RE::ActorValue::kMagicka) &&
						mgef2->IsHostile() && a_data.effect->effectItem.duration == 0;
					if (isInstantHealthMag && cfg.bEnablePelletSpread) {
						bool leftHand2 = (a_data.castingSource == RE::MagicSystem::CastingSource::kLeftHand);
						auto* eq2 = pl->GetEquippedObject(leftHand2);
						auto* weap2 = eq2 ? eq2->As<RE::TESObjectWEAP>() : nullptr;
						if (!weap2) {
							eq2 = pl->GetEquippedObject(!leftHand2);
							weap2 = eq2 ? eq2->As<RE::TESObjectWEAP>() : nullptr;
						}
						if (weap2 && (f.IsShotgunWeapon(weap2) || weap2 == f.weapDevilRanger)) {
							const auto [pellets2, unusedSpread] = Ballistics::GetShotgunPelletParams(weap2);
							if (pellets2 > 1) {
								a_data.magnitude *= (cfg.fPelletDamageTotalMult / static_cast<float>(pellets2));
							}
						}
					}
				}
				const bool res = func(a_this, a_data);
				if (postEffects && victim && (fam != GunFamily::Shotgun || postCounted)) {  // queue even on synchronous kill: Coup III branch needs the dead victim; other branches guard on alive inside the task
					const RE::ActorHandle victimHandle = victim->GetHandle();
					if (auto* tasks = SKSE::GetTaskInterface()) {
						tasks->AddTask([victimHandle, fam, dist, hpPct, akimbo, fresh, detected, leftHand, hStacks, sIdx, knockdown, followupMark, now, coupLethal, coupVictimPos]() {
							auto* p = RE::PlayerCharacter::GetSingleton();
							auto  tgtPtr = victimHandle.get();
							auto* tgt = tgtPtr.get();
							if (!p) {
								return;
							}
							// Coup de Grace III: a Coup kill marks every hostile within 300u of the victim
							if (coupLethal && tgt && tgt->IsDead()) {
								const auto& ff2 = Forms::Get();
								if (ff2.spMark40) {
									if (auto* plists = RE::ProcessLists::GetSingleton()) {
										for (auto& ah : plists->highActorHandles) {
											auto optr = ah.get();
											auto* other = optr.get();
											if (!other || other == p || other->IsDead()) continue;
											if (!other->IsHostileToActor(p)) continue;
											if (other->GetPosition().GetDistance(coupVictimPos) <= 300.0f) {
												Perks::CastOn(ff2.spMark40, other, p);
											}
										}
									}
								}
							}
							if (!tgt) {
								return;
							}
							if (tgt->IsDead()) {
								// Killing blow: victim-specific effects are moot but the position-based AoE perks still apply
								ApplyAreaPerks(p, fam, tgt, dist, hpPct, hStacks);
								return;
							}
							if (knockdown) {
								Perks::Knockdown(p, fam, tgt);
							}
							if (followupMark) {
								Perks::CastOn(followupMark, tgt, p);
							}
							ApplyControlAndRounds(p, fam, tgt, dist, hpPct, akimbo, fresh, detected, leftHand, hStacks, sIdx, now);
						});
					}
				}
				return res;
			}

			static inline REL::Relocation<decltype(Thunk)> func;
		};

		struct CharacterHandleHealthDamageHook
		{
			static void Thunk(RE::Actor* a_this, RE::Actor* a_attacker, float a_damage)
			{
				static std::atomic<int> s_chEntries{ 0 };
				if (s_chEntries.fetch_add(1) == 0) {
					logger::info("[Perks] CH hook entered (first), attackerIsPlayer={} dmg={}", a_attacker == RE::PlayerCharacter::GetSingleton(), a_damage);
				}
				if (a_attacker == RE::PlayerCharacter::GetSingleton()) {
					static std::atomic<int> s_chPlayer{ 0 };
					if (s_chPlayer.fetch_add(1) < 25) {
						const auto* plNow = RE::PlayerCharacter::GetSingleton();
						const auto* eqNow = plNow ? plNow->GetEquippedObject(false) : nullptr;
						const auto* weapNow = eqNow ? eqNow->As<RE::TESObjectWEAP>() : nullptr;
						logger::info("[Perks] CH player-entry victim={} dmg={:.2f} weap={} isCrossbow={} isGS={} cfgPerks={} loaded={}",
							a_this ? a_this->GetName() : "?", a_damage, weapNow ? weapNow->GetName() : "?",
							weapNow && weapNow->IsCrossbow(), weapNow && Forms::Get().IsGunslingerGun(weapNow), Settings::Get().bEnablePerkEngine, Forms::Get().loaded);
					}
				}
				const auto& cfg = Settings::Get();
				const auto& f = Forms::Get();
				auto*       pl = RE::PlayerCharacter::GetSingleton();
				bool        flipDamageSign = false;  // vanilla damage arrives negative; scaling below works positive, flipped back before func()

				if (cfg.bEnablePerkEngine && f.loaded && pl && a_this && a_this != pl && a_attacker == pl && a_damage != 0.0f) {
					flipDamageSign = a_damage < 0.0f;
					if (flipDamageSign) {
						a_damage = -a_damage;
					}
					auto* eq = pl->GetEquippedObject(false);
					auto* weap = eq ? eq->As<RE::TESObjectWEAP>() : nullptr;
					if (weap && weap->IsCrossbow() && f.IsGunslingerGun(weap)) {
						static std::atomic<int> s_chGate{ 0 };
						if (s_chGate.fetch_add(1) == 0) {
							logger::info("[Perks] CH gate passed (first), weap={}", weap->GetName());
						}
						const GunFamily fam = f.GetGunFamily(weap);
						float           mult = Perks::ComputeBaseFamilyMultiplier(pl, fam);

						// Pellet damage normalization for Family B shotguns
						if (cfg.bEnablePelletSpread && f.IsShotgunWeapon(weap)) {
							const auto [pellets, _] = Ballistics::GetShotgunPelletParams(weap);
							if (pellets > 1) {
								mult *= (cfg.fPelletDamageTotalMult / static_cast<float>(pellets));
							}
						}
						// Ammo mismatch penalty
						if (cfg.bAmmoMismatchPenalty) {
							if (const auto* curAmmo = pl->GetCurrentAmmo(); curAmmo && !f.IsAmmoValidForWeapon(weap, curAmmo)) {
								mult *= 0.25f;
							}
						}

						const auto  now = std::chrono::steady_clock::now();
						const float dist = pl->GetPosition().GetDistance(a_this->GetPosition());
						const float maxHP = a_this->GetActorValueMax(RE::ActorValue::kHealth);
						const float curHP = a_this->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
						const float hpPct = (maxHP > 0.0f) ? std::clamp(curHP / maxHP, 0.0f, 1.0f) : 1.0f;

						bool           knockdown = false;
						bool           fresh = false;
						bool           detected = true;
						std::int32_t   hStacks = 0;
						std::int32_t   sIdx = 1;
						RE::SpellItem* unusedMark = nullptr;
						bool           countedHit = false;
						{
							std::scoped_lock lk(g_state.mutex);
								g_state.lastWeapon = weap;
							fresh = (g_state.freshShots <= 1) || (f.pkQuick3 && pl->HasPerk(f.pkQuick3) && g_state.freshShots <= 2);
							const bool stationary = IsStationary(pl, now);
							const bool prone = IsTargetProne(a_this, now);
							detected = !Perks::PlayerUndetectedBy(a_this);
							countedHit = UpdateTargetTrackingLocked(pl, fam, a_this, false, now);
							hStacks = g_state.heavyStacks;
							sIdx = g_state.shotIndex;

							if (fam == GunFamily::Heavy && hStacks > 0) {
								if (StackCap(pl) > 0) {
									mult *= (1.0f + 0.01f * static_cast<float>(hStacks));
								}
								if (hStacks >= 10) {
									if (f.pkBeaten3 && pl->HasPerk(f.pkBeaten3)) mult *= 1.35f;
									else if (f.pkBeaten2 && pl->HasPerk(f.pkBeaten2)) mult *= 1.25f;
									else if (f.pkBeaten1 && pl->HasPerk(f.pkBeaten1)) mult *= 1.15f;
								}
							}

							const float bonusPct = ChooseBonusPctLocked(pl, fam, a_this, dist, hpPct, false, fresh, stationary, prone, detected, false, now, knockdown, unusedMark);
							mult *= (1.0f + bonusPct);
						}

						if (countedHit && f.pkLucky && pl->HasPerk(f.pkLucky) && RandomChance(10)) {
							mult *= 2.0f;
						}

						a_damage *= mult;
						V4Weapons::OnWeaponHit(pl, weap, a_this, a_damage, dist, false);

						if (!a_this->IsDead() && (fam != GunFamily::Shotgun || countedHit)) {
							const RE::ActorHandle victimHandle = a_this->GetHandle();
							if (auto* tasks = SKSE::GetTaskInterface()) {
								tasks->AddTask([victimHandle, fam, dist, hpPct, fresh, detected, hStacks, sIdx, knockdown, now]() {
									auto* p = RE::PlayerCharacter::GetSingleton();
									auto  tgtPtr = victimHandle.get();
									auto* tgt = tgtPtr.get();
									if (!p || !tgt) {
										return;
									}
									if (tgt->IsDead()) {
										ApplyAreaPerks(p, fam, tgt, dist, hpPct, hStacks);
										return;
									}
									if (knockdown) {
										Perks::Knockdown(p, fam, tgt);
									}
									ApplyControlAndRounds(p, fam, tgt, dist, hpPct, false, fresh, detected, false, hStacks, sIdx, now);
								});
							}
						}
					}
				}
				if (flipDamageSign) {
					a_damage = -a_damage;
				}
				func(a_this, a_attacker, a_damage);
			}

			static inline REL::Relocation<decltype(Thunk)> func;
		};

		struct NonActorMagicTargetAddTargetHook
		{
			static bool Thunk(RE::MagicTarget* a_this, RE::MagicTarget::AddTargetData& a_data)
			{
				const auto& f = Forms::Get();
				if (f.loaded && f.plugin) {
					if ((a_data.magicItem && a_data.magicItem->GetFile(0) == f.plugin) ||
						(a_data.effect && a_data.effect->baseEffect && a_data.effect->baseEffect->GetFile(0) == f.plugin)) {
						// Gunslinger weapon enchantments only apply to Actors; rejecting NonActorMagicTarget
						// (e.g. invisible aura phantoms from NPC Senses.esp) prevents parallel Havok JobThread
						// multi-pellet races in NonActorMagicTarget::activeEffects / ScrambledBugs::HitEffectRaceCondition.
						return false;
					}
				}
				return func(a_this, a_data);
			}

			static inline REL::Relocation<decltype(Thunk)> func;
		};

		struct PlayerHandleHealthDamageHook
		{
			static void Thunk(RE::Actor* a_this, RE::Actor* a_attacker, float a_damage)
			{
				const auto& cfg = Settings::Get();
				const auto& f = Forms::Get();
				if (cfg.bEnablePerkEngine && f.loaded && a_this == RE::PlayerCharacter::GetSingleton()) {
					auto* pl = static_cast<RE::PlayerCharacter*>(a_this);
					if (f.pkThickCoat && pl->HasPerk(f.pkThickCoat) && pl->AsActorState()->IsWeaponDrawn()) {
						const auto* r = pl->GetEquippedObject(false);
						const auto* l = pl->GetEquippedObject(true);
						const auto* wr = r ? r->As<RE::TESObjectWEAP>() : nullptr;
						const auto* wl = l ? l->As<RE::TESObjectWEAP>() : nullptr;
						if (f.IsGunslingerGun(wr) || f.IsGunslingerGun(wl)) {
							a_damage *= 0.85f;
						}
					}
				}
				func(a_this, a_attacker, a_damage);
			}

			static inline REL::Relocation<decltype(Thunk)> func;
		};
	}

	static const char* ModuleNameForAddress(std::uintptr_t a_addr)
	{
		static constexpr const char* kCandidates[] = {
			"ScrambledBugs.dll", "TrueHUD.dll", "Precision.dll", "spellcastingreworked.dll",
			"NPCSenses.dll", "po3_SpellPerkItemDistributor.dll", "SpellHotbar2.dll",
			"EM03SpellCrafting.dll", "DynamicPersistentForms.dll", "NPCSpellVariance.dll",
			"TrueDirectionalMovement.dll", "Gunslinger.dll",
		};
		for (const char* name : kCandidates) {
			const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleA(name));
			if (!base) {
				continue;
			}
			const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
			if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
				continue;
			}
			const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
			if (nt->Signature != IMAGE_NT_SIGNATURE) {
				continue;
			}
			if (a_addr >= base && a_addr < base + nt->OptionalHeader.SizeOfImage) {
				return name;
			}
		}
		return "unknown-module";
	}

	void Perks::EnsureMTSlot()
	{
		// Other plugins can overwrite our vtable slots after DataLoaded (observed
		// 2026-12-09 evening: MT thunk fired twice at load, then never again all
		// session, while CH stayed intact; a checkpoint-only guard found the
		// slots intact at ~30s, so the overwrite - if that is the mechanism -
		// happens later). Checkpoint guard (user decision 2026-12-10, reverting
		// the 237caf0 continuous polling): slot reads only at calls 1/60/300/1800
		// (~30s mark; calls arrive every PlayerUpdate + GS launch). On mismatch,
		// log the owning module (warn-capped) and re-assert our thunk chained to
		// the taker's code via write_vfunc's returned pointer. Checkpoints give
		// enough signal to name a conflicting plugin without per-frame polling.
		static std::atomic<int> s_calls{ 0 };
		static std::atomic<int> s_mt0Warn{ 0 };
		static std::atomic<int> s_mt1Warn{ 0 };
		static std::atomic<int> s_chWarn{ 0 };
		const int               n = s_calls.fetch_add(1) + 1;
		if (n != 1 && n != 60 && n != 300 && n != 1800) {
			return;
		}
		auto                    readSlot = [](std::uintptr_t a_vtableAddr, std::size_t a_slot) {
            return *reinterpret_cast<std::uintptr_t*>(a_vtableAddr + a_slot * sizeof(std::uintptr_t));
        };
		bool allIntact = true;
		{
			REL::Relocation<std::uintptr_t> vt{ RE::VTABLE_Character[4] };
			const std::uintptr_t            thunk = reinterpret_cast<std::uintptr_t>(&MagicTargetAddTargetHook<0>::Thunk);
			const std::uintptr_t            cur = readSlot(vt.address(), 0x01);
			if (cur != thunk) {
				allIntact = false;
				if (s_mt0Warn.fetch_add(1) < 5) {
					logger::warn("[Perks] MT(Character) slot overwritten by 0x{:X} ({}) - re-asserting chained", cur, ModuleNameForAddress(cur));
				}
				MagicTargetAddTargetHook<0>::func = vt.write_vfunc(0x01, MagicTargetAddTargetHook<0>::Thunk);
			}
		}
		{
			REL::Relocation<std::uintptr_t> vt{ RE::VTABLE_PlayerCharacter[4] };
			const std::uintptr_t            thunk = reinterpret_cast<std::uintptr_t>(&MagicTargetAddTargetHook<1>::Thunk);
			const std::uintptr_t            cur = readSlot(vt.address(), 0x01);
			if (cur != thunk) {
				allIntact = false;
				if (s_mt1Warn.fetch_add(1) < 5) {
					logger::warn("[Perks] MT(Player) slot overwritten by 0x{:X} ({}) - re-asserting chained", cur, ModuleNameForAddress(cur));
				}
				MagicTargetAddTargetHook<1>::func = vt.write_vfunc(0x01, MagicTargetAddTargetHook<1>::Thunk);
			}
		}
		{
			const std::size_t               dmgSlot = REL::Module::IsVR() ? 0x106 : 0x104;
			REL::Relocation<std::uintptr_t> vt{ RE::VTABLE_Character[0] };
			const std::uintptr_t            thunk = reinterpret_cast<std::uintptr_t>(&CharacterHandleHealthDamageHook::Thunk);
			const std::uintptr_t            cur = readSlot(vt.address(), dmgSlot);
			if (cur != thunk) {
				allIntact = false;
				if (s_chWarn.fetch_add(1) < 5) {
					logger::warn("[Perks] CH slot overwritten by 0x{:X} ({}) - re-asserting chained", cur, ModuleNameForAddress(cur));
				}
				CharacterHandleHealthDamageHook::func = vt.write_vfunc(dmgSlot, CharacterHandleHealthDamageHook::Thunk);
			}
		}
		if (n == 1800) {
			logger::info("[Perks] slot guard: hooks intact={} at ~30s checkpoint (checkpoint guard active thereafter)", allIntact);
		}
	}

	void Perks::Install()
	{
		REL::Relocation<std::uintptr_t> charMT{ RE::VTABLE_Character[4] };
		MagicTargetAddTargetHook<0>::func = charMT.write_vfunc(0x01, MagicTargetAddTargetHook<0>::Thunk);

		REL::Relocation<std::uintptr_t> playerMT{ RE::VTABLE_PlayerCharacter[4] };
		MagicTargetAddTargetHook<1>::func = playerMT.write_vfunc(0x01, MagicTargetAddTargetHook<1>::Thunk);

		REL::Relocation<std::uintptr_t> nonActorMT{ RE::VTABLE_NonActorMagicTarget[1] };
		NonActorMagicTargetAddTargetHook::func = nonActorMT.write_vfunc(0x01, NonActorMagicTargetAddTargetHook::Thunk);

		const std::size_t dmgSlot = REL::Module::IsVR() ? 0x106 : 0x104;
		REL::Relocation<std::uintptr_t> charVT{ RE::VTABLE_Character[0] };
		CharacterHandleHealthDamageHook::func = charVT.write_vfunc(dmgSlot, CharacterHandleHealthDamageHook::Thunk);

		REL::Relocation<std::uintptr_t> playerVT{ RE::VTABLE_PlayerCharacter[0] };
		PlayerHandleHealthDamageHook::func = playerVT.write_vfunc(dmgSlot, PlayerHandleHealthDamageHook::Thunk);

		logger::info("Installed Perks hooks (MagicTarget::AddTarget, HandleHealthDamage).");
		{
			auto readSlot = [](std::uintptr_t a_vtableAddr, std::size_t a_slot) -> std::uintptr_t {
				return *reinterpret_cast<std::uintptr_t*>(a_vtableAddr + a_slot * sizeof(std::uintptr_t));
			};
			REL::Relocation<std::uintptr_t> mtCharVT{ RE::VTABLE_Character[4] };
			REL::Relocation<std::uintptr_t> chCharVT{ RE::VTABLE_Character[0] };
			const auto mtCharPost = readSlot(mtCharVT.address(), 0x01);
			const auto chCharPost = readSlot(chCharVT.address(), dmgSlot);
			logger::info("[Perks] slots after install: MT_char={:X} CH_char={:X} MT_thunk={:X} CH_thunk={:X}", mtCharPost, chCharPost,
				reinterpret_cast<std::uintptr_t>(&MagicTargetAddTargetHook<0>::Thunk), reinterpret_cast<std::uintptr_t>(&CharacterHandleHealthDamageHook::Thunk));
		}
	}

	void Perks::ResetState()
	{
		std::scoped_lock lk(g_state.mutex);
		g_state.lastMoveTime = std::chrono::steady_clock::now();
		g_state.freshShots = 0;
		g_state.shotIndex = 0;
		g_state.lastTgt = 0;
		g_state.lastTgtRight = 0;
		g_state.lastTgtLeft = 0;
		g_state.heavyStacks = 0;
		g_state.heavyTarget = 0;
		g_state.chamberStreak = 0;
		g_state.chamberTarget = 0;
		g_state.chamberReady = false;
		g_state.lastWeapon = nullptr;
		g_state.proneTargets.clear();
	}

	void Perks::OnPlayerMoved()
	{
		std::scoped_lock lk(g_state.mutex);
		g_state.lastMoveTime = std::chrono::steady_clock::now();
	}

	void Perks::OnWeaponDraw()
	{
		std::scoped_lock lk(g_state.mutex);
		g_state.freshShots = 0;
	}

	void Perks::OnShotFired(const RE::TESObjectWEAP* a_weap, bool)
	{
		std::scoped_lock lk(g_state.mutex);
		g_state.lastWeapon = a_weap;
		g_state.freshShots += 1;
	}

	float Perks::ComputeBaseFamilyMultiplier(RE::PlayerCharacter* a_player, GunFamily)
	{
		if (!a_player) {
			return 1.0f;
		}
		const auto& f = Forms::Get();
		float mult = 1.0f;

		if (f.pkGunslinger && a_player->HasPerk(f.pkGunslinger) && f.skillLevel) {
			mult *= (1.0f + 0.01f * f.skillLevel->value);
		}
		if (f.pkWalking2 && a_player->HasPerk(f.pkWalking2)) {
			mult *= 1.15f;
		} else if (f.pkWalking1 && a_player->HasPerk(f.pkWalking1)) {
			mult *= 1.10f;
		}

		if (a_player->IsSneaking()) {
			if (f.pkProne3 && a_player->HasPerk(f.pkProne3)) mult *= 1.50f;
			else if (f.pkProne2 && a_player->HasPerk(f.pkProne2)) mult *= 1.35f;
			else if (f.pkProne1 && a_player->HasPerk(f.pkProne1)) mult *= 1.20f;
		}
		return mult;
	}

	void Perks::UpdateDetectionCache()
	{
		static std::chrono::steady_clock::time_point s_lastPoll{};
		const auto now = std::chrono::steady_clock::now();
		if (ElapsedSec(s_lastPoll, now) < 0.25f) {
			return;
		}
		s_lastPoll = now;
		auto* pl = RE::PlayerCharacter::GetSingleton();
		auto* plists = RE::ProcessLists::GetSingleton();
		if (!pl || !plists) {
			return;
		}
		std::scoped_lock lk(g_detectMutex);
		if (g_lastUndetected.size() > 1024) {
			g_lastUndetected.clear();
		}
		for (auto& ah : plists->highActorHandles) {
			auto ptr = ah.get();
			auto* act = ptr.get();
			if (!act || act == pl || act->IsDead()) {
				continue;
			}
			if (act->RequestDetectionLevel(pl) <= 0) {
				g_lastUndetected[act->GetFormID()] = now;
			} else {
				g_lastUndetected.erase(act->GetFormID());
			}
		}
	}

	bool Perks::PlayerUndetectedBy(RE::Actor* a_victim)
	{
		if (!a_victim) {
			return false;
		}
		auto* pl = RE::PlayerCharacter::GetSingleton();
		if (!pl) {
			return false;
		}
		const auto now = std::chrono::steady_clock::now();
		bool cached = false;
		{
			std::scoped_lock lk(g_detectMutex);
			const auto it = g_lastUndetected.find(a_victim->GetFormID());
			if (it != g_lastUndetected.end() && ElapsedSec(it->second, now) < 0.6f) {
				cached = true;
			}
		}
		if (cached) {
			return true;
		}
		return a_victim->RequestDetectionLevel(pl) <= 0;  // direction verified live: victim perceiving player reads >0 (119-254), unseen reads -3/-4
	}

	void Perks::CastOn(RE::SpellItem* a_spell, RE::Actor* a_target, RE::Actor* a_caster)
	{
		if (!a_spell || !a_target || !a_caster) {
			return;
		}
		if (auto* caster = a_caster->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
			caster->CastSpellImmediate(a_spell, false, a_target, 1.0f, false, 0.0f, a_caster);
		}
	}

	void Perks::CastOnDeferred(RE::SpellItem* a_spell, RE::Actor* a_target, RE::Actor* a_caster)
	{
		if (!a_spell || !a_target || !a_caster) {
			return;
		}
		const auto tgtHandle = a_target->GetHandle();
		const auto castHandle = a_caster->GetHandle();
		if (auto* tasks = SKSE::GetTaskInterface()) {
			tasks->AddTask([a_spell, tgtHandle, castHandle]() {
				auto tgtPtr = tgtHandle.get();
				auto castPtr = castHandle.get();
				if (auto* tgt = tgtPtr.get(); tgt && !tgt->IsDead()) {
					if (auto* cast = castPtr.get()) {
						CastOn(a_spell, tgt, cast);
					}
				}
			});
		}
	}

	void Perks::Knockdown(RE::Actor* a_caster, GunFamily a_family, RE::Actor* a_target)
	{
		if (!a_caster || !a_target) {
			return;
		}
		float force = PushForceForFamily(a_family);
		if (force < 10.0f) {
			force = 10.0f;
		}
		PushTargetAway(a_caster, a_target, force);
	}
}
