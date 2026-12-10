#include "V4Weapons.h"
#include "Forms.h"
#include "Perks.h"

namespace Gunslinger
{
	namespace
	{
		struct V4State
		{
			std::mutex mutex;

			// 1. Alchemist's Maw: 0 = Flame, 1 = Frost, 2 = Poison (hold bash >= 0.35s to switch)
			int                                   alchMode{ 0 };
			bool                                  alchBashHolding{ false };
			bool                                  alchBashSwitched{ false };
			std::chrono::steady_clock::time_point alchBashStart{};
			std::chrono::steady_clock::time_point lastGlowSync{};

			// 8. Reconifex: 0 = Automatic repeater, 1 = Single gold slug (hold bash >= 0.35s to switch)
			int                                   reconMode{ 0 };
			bool                                  reconBashHolding{ false };
			bool                                  reconBashSwitched{ false };
			std::chrono::steady_clock::time_point reconBashStart{};

			// 2. Gilded Sovereign: per-target opening salvo cooldown + draw window
			std::unordered_map<RE::FormID, std::chrono::steady_clock::time_point> gildedLastHit;

			// 3. Tonal Focuser: right-attack hold charge timer
			bool                                  tonalHolding{ false };
			bool                                  tonalTier3Chimed{ false };
			std::chrono::steady_clock::time_point tonalHoldStart{};
			int                                   tonalLastTier{ 1 };
			std::chrono::steady_clock::time_point tonalLastRelease{};

			// 4. Trinity Breaker: 1 -> 2 -> 3 simultaneous 3-hammer volley


			// 5. Chainbound: pellet hit counter per victim within 0.20s
			struct PelletBurst
			{
				int                                   hits{ 0 };
				std::chrono::steady_clock::time_point firstHit{};
			};
			std::unordered_map<RE::FormID, PelletBurst> chainBursts;
			std::unordered_map<RE::FormID, std::chrono::steady_clock::time_point> chainShackledUntil;

			// 6. Silver-Blood Heirloom: 3-hit Silver Debt counter per victim
			std::unordered_map<RE::FormID, int> silverStacks;

			// 7. Embermill: heat gauge (0..100) + overheat vent cooldown
			float                                 emberHeat{ 0.0f };
			float                                 emberCooldown{ 0.0f };
			std::chrono::steady_clock::time_point emberLastShot{};
		};

		V4State g_v4;

		float ElapsedSec(std::chrono::steady_clock::time_point a_then, std::chrono::steady_clock::time_point a_now)
		{
			if (a_then.time_since_epoch().count() == 0) {
				return 999.0f;
			}
			return std::chrono::duration<float>(a_now - a_then).count();
		}

		void PlaySnd(RE::BGSSoundDescriptorForm* a_snd)
		{
			if (!a_snd) return;
			if (auto* am = RE::BSAudioManager::GetSingleton()) {
				am->Play(a_snd);
			}
		}

		void ApplyMawGlowOnTree(RE::NiAVObject* a_root, int a_mode)
		{
			if (!a_root) return;
			static constexpr RE::NiColor kModeColors[3] = {
				{ 1.00f, 0.35f, 0.04f }, // 0: Flame Napalm (fiery orange)
				{ 0.15f, 0.78f, 1.00f }, // 1: Frost Cryo-Sludge (icy cyan)
				{ 0.25f, 1.00f, 0.18f }  // 2: Poison Caustic Bile (acid green)
			};
			const auto& col = kModeColors[std::clamp(a_mode, 0, 2)];

			auto* weapNode = a_root->GetObjectByName("Weapon");
			RE::NiAVObject* searchRoot = weapNode ? weapNode : a_root;
			RE::BSVisit::TraverseScenegraphGeometries(searchRoot, [&](RE::BSGeometry* a_geom) -> RE::BSVisit::BSVisitControl {
				if (!a_geom) return RE::BSVisit::BSVisitControl::kContinue;
				const auto& nm = a_geom->name;
				const bool  isMawShape = (!nm.empty() && std::string_view(nm.c_str()).find("alchemists-maw") != std::string_view::npos);
				if (!weapNode && !isMawShape) {
					return RE::BSVisit::BSVisitControl::kContinue;
				}
				auto& prop = a_geom->GetGeometryRuntimeData().shaderProperty;
				if (auto* lsp = netimmerse_cast<RE::BSLightingShaderProperty*>(prop.get())) {
					if (lsp->emissiveColor) {
						*lsp->emissiveColor = col;
					}
					lsp->emissiveMult = 2.4f;
				}
				return RE::BSVisit::BSVisitControl::kContinue;
			});
		}

		void ApplyMawGlow(RE::PlayerCharacter* a_player, int a_mode)
		{
			if (!a_player) return;
			ApplyMawGlowOnTree(a_player->Get3D(true), a_mode);
			ApplyMawGlowOnTree(a_player->Get3D(false), a_mode);
		}

		bool IsSilverVulnerable(RE::Actor* a_actor, const Forms& a_f)
		{
			if (!a_actor) return false;
			if (a_f.kwActorUndead && a_actor->HasKeyword(a_f.kwActorUndead)) return true;
			if (a_f.kwActorVampire && a_actor->HasKeyword(a_f.kwActorVampire)) return true;
			if (a_f.kwActorGhost && a_actor->HasKeyword(a_f.kwActorGhost)) return true;
			if (a_f.kwActorAnimal && a_actor->HasKeyword(a_f.kwActorAnimal)) return true;
			return false;
		}
	}

	int V4Weapons::GetAlchemistMode()
	{
		std::scoped_lock lk(g_v4.mutex);
		return g_v4.alchMode;
	}

	int V4Weapons::GetReconMode()
	{
		std::scoped_lock lk(g_v4.mutex);
		return g_v4.reconMode;
	}

	bool V4Weapons::ReconAutoAllowed(const RE::TESObjectWEAP* a_weap)
	{
		if (a_weap != Forms::Get().weapReconifex) {
			return true;
		}
		return GetReconMode() == 0;
	}

	void V4Weapons::ResetState()
	{
		std::scoped_lock lk(g_v4.mutex);
		g_v4.alchMode = 0;
		g_v4.alchBashHolding = false;
		g_v4.alchBashSwitched = false;
		g_v4.alchBashStart = {};
		g_v4.reconMode = 0;
		g_v4.reconBashHolding = false;
		g_v4.reconBashSwitched = false;
		g_v4.reconBashStart = {};
		g_v4.lastGlowSync = {};
		g_v4.gildedLastHit.clear();
		g_v4.tonalHolding = false;
		g_v4.tonalTier3Chimed = false;
		g_v4.tonalHoldStart = {};
		g_v4.tonalLastTier = 1;
		g_v4.tonalLastRelease = {};

		g_v4.chainBursts.clear();
		g_v4.chainShackledUntil.clear();
		g_v4.silverStacks.clear();
		g_v4.emberHeat = 0.0f;
		g_v4.emberCooldown = 0.0f;
		g_v4.emberLastShot = {};
	}

	void V4Weapons::Update(RE::PlayerCharacter* a_player, float a_delta)
	{
		const auto& f = Forms::Get();
		if (!a_player || !f.loaded || a_delta <= 0.0f) {
			return;
		}
		const auto now = std::chrono::steady_clock::now();
		bool playTonalReady = false;
		bool alchDidSwitch = false;
		bool reconDidSwitch = false;
		bool syncMawGlow = false;
		int  curAlchMode = 0;
		int  curReconMode = 0;

		auto* eq = a_player->GetEquippedObject(false);
		auto* eqWeap = eq ? eq->As<RE::TESObjectWEAP>() : nullptr;
		const bool holdingMaw = (eqWeap == f.weapAlchemistsMaw) && a_player->AsActorState() && a_player->AsActorState()->IsWeaponDrawn();
		const bool holdingRecon = (eqWeap == f.weapReconifex) && a_player->AsActorState() && a_player->AsActorState()->IsWeaponDrawn();

		{
			std::scoped_lock lk(g_v4.mutex);

			// Alchemist's Maw hold-bash (>= 0.35s) mode cycle
			if (g_v4.alchBashHolding) {
				if (!holdingMaw) {
					g_v4.alchBashHolding = false;
					g_v4.alchBashSwitched = false;
				} else if (!g_v4.alchBashSwitched && ElapsedSec(g_v4.alchBashStart, now) >= 0.35f) {
					g_v4.alchBashSwitched = true;
					g_v4.alchMode = (g_v4.alchMode + 1) % 3;
					alchDidSwitch = true;
					syncMawGlow = true;
					g_v4.lastGlowSync = now;
				}
			}
			curAlchMode = g_v4.alchMode;

			// Reconifex hold-bash (>= 0.35s) fire-mode toggle: 0 = Automatic, 1 = Single gold slug
			if (g_v4.reconBashHolding) {
				if (!holdingRecon) {
					g_v4.reconBashHolding = false;
					g_v4.reconBashSwitched = false;
				} else if (!g_v4.reconBashSwitched && ElapsedSec(g_v4.reconBashStart, now) >= 0.35f) {
					g_v4.reconBashSwitched = true;
					g_v4.reconMode = (g_v4.reconMode + 1) % 2;
					reconDidSwitch = true;
				}
			}
			curReconMode = g_v4.reconMode;

			// Periodic live glow sync (handles 1P<->3P switch, draw/sheathe, reload)
			if (holdingMaw && !syncMawGlow && ElapsedSec(g_v4.lastGlowSync, now) >= 0.35f) {
				g_v4.lastGlowSync = now;
				syncMawGlow = true;
			}

			// Embermill heat dissipation & vent cooldown
			if (g_v4.emberCooldown > 0.0f) {
				g_v4.emberCooldown = std::max(0.0f, g_v4.emberCooldown - a_delta);
			}
			if (g_v4.emberHeat > 0.0f && ElapsedSec(g_v4.emberLastShot, now) > 0.35f) {
				g_v4.emberHeat = std::max(0.0f, g_v4.emberHeat - 22.0f * a_delta);
			}

			// Tonal Focuser Tier-3 full-charge chime cue at 1.7s hold
			if (g_v4.tonalHolding && !g_v4.tonalTier3Chimed) {
				if (ElapsedSec(g_v4.tonalHoldStart, now) >= 1.7f) {
					g_v4.tonalTier3Chimed = true;
					playTonalReady = true;
				}
			}
		}

		if (alchDidSwitch) {
			static constexpr const char* kModeNames[3] = {
				"Alchemist's Maw: Flame Napalm",
				"Alchemist's Maw: Frost Cryo-Sludge",
				"Alchemist's Maw: Poison Caustic Bile"
			};
			PlaySnd(f.sndGoldfingerCharge);
			RE::SendHUDMessage::ShowHUDMessage(kModeNames[curAlchMode]);
		}
		if (reconDidSwitch) {
			static constexpr const char* kReconNames[2] = {
				"Reconifex: Automatic Repeater",
				"Reconifex: Single Gold Slug"
			};
			PlaySnd(f.sndGoldfingerCharge);
			RE::SendHUDMessage::ShowHUDMessage(kReconNames[curReconMode]);
		}
		if (syncMawGlow) {
			ApplyMawGlow(a_player, curAlchMode);
		}
		if (playTonalReady) {
			PlaySnd(f.sndGoldfingerCharge);
			RE::SendHUDMessage::ShowHUDMessage("Tonal Focuser: Overcharged!");
		}
	}

	bool V4Weapons::OnButtonInput(RE::PlayerCharacter* a_player, const RE::BSFixedString& a_userEvent, bool a_isDown)
	{
		const auto& f = Forms::Get();
		auto*       ue = RE::UserEvents::GetSingleton();
		if (!a_player || !ue || !f.loaded || a_player->IsDead()) {
			return false;
		}
		auto* st = a_player->AsActorState();
		if (!st || !st->IsWeaponDrawn()) {
			return false;
		}

		auto* eq = a_player->GetEquippedObject(false);
		auto* weap = eq ? eq->As<RE::TESObjectWEAP>() : nullptr;
		if (!weap) {
			return false;
		}

		// Alchemist's Maw: tap Left Attack (< 0.35s) = normal bash; hold >= 0.35s = switch Flame/Frost/Poison
		if (weap == f.weapAlchemistsMaw && a_userEvent == ue->leftAttack) {
			const auto now = std::chrono::steady_clock::now();
			if (a_isDown) {
				std::scoped_lock lk(g_v4.mutex);
				g_v4.alchBashHolding = true;
				g_v4.alchBashSwitched = false;
				g_v4.alchBashStart = now;
				return true; // Wait for release (<0.35s -> bash) or hold (>=0.35s -> element switch)
			} else {
				bool doNormalBash = false;
				{
					std::scoped_lock lk(g_v4.mutex);
					if (g_v4.alchBashHolding) {
						doNormalBash = !g_v4.alchBashSwitched;
						g_v4.alchBashHolding = false;
						g_v4.alchBashSwitched = false;
					}
				}
				if (doNormalBash) {
					a_player->NotifyAnimationGraph("bashStart");
				}
				return true;
			}
		}

		// Reconifex: tap Left Attack (< 0.35s) = normal bash; hold >= 0.35s = switch Automatic/Single
		if (weap == f.weapReconifex && a_userEvent == ue->leftAttack) {
			const auto now = std::chrono::steady_clock::now();
			if (a_isDown) {
				std::scoped_lock lk(g_v4.mutex);
				g_v4.reconBashHolding = true;
				g_v4.reconBashSwitched = false;
				g_v4.reconBashStart = now;
				return true; // Wait for release (<0.35s -> bash) or hold (>=0.35s -> fire-mode switch)
			} else {
				bool doNormalBash = false;
				{
					std::scoped_lock lk(g_v4.mutex);
					if (g_v4.reconBashHolding) {
						doNormalBash = !g_v4.reconBashSwitched;
						g_v4.reconBashHolding = false;
						g_v4.reconBashSwitched = false;
					}
				}
				if (doNormalBash) {
					a_player->NotifyAnimationGraph("bashStart");
				}
				return true;
			}
		}

		// Tonal Focuser: track hold duration on rightAttack
		if (weap == f.weapTonalFocuser && a_userEvent == ue->rightAttack) {
			const auto now = std::chrono::steady_clock::now();
			std::scoped_lock lk(g_v4.mutex);
			if (a_isDown) {
				g_v4.tonalHolding = true;
				g_v4.tonalTier3Chimed = false;
				g_v4.tonalHoldStart = now;
			} else if (g_v4.tonalHolding) {
				const float held = ElapsedSec(g_v4.tonalHoldStart, now);
				g_v4.tonalHolding = false;
				g_v4.tonalLastTier = (held >= 1.7f) ? 3 : ((held >= 0.8f) ? 2 : 1);
				g_v4.tonalLastRelease = now;
			}
		}

		return false;
	}

	bool V4Weapons::OnEmbermillPreFire(RE::PlayerCharacter* a_player, float& a_outInterval)
	{
		const auto& f = Forms::Get();
		const auto  now = std::chrono::steady_clock::now();
		bool        doVent = false;
		{
			std::scoped_lock lk(g_v4.mutex);
			if (g_v4.emberCooldown > 0.0f) {
				return false;
			}
			g_v4.emberHeat = std::min(100.0f, g_v4.emberHeat + 6.0f);
			g_v4.emberLastShot = now;
			const float t = g_v4.emberHeat / 100.0f;
			// Linearly spin up from 0.25s (4 rps) -> 0.125s (8 rps)
			a_outInterval = 0.25f - 0.125f * t;
			if (g_v4.emberHeat >= 100.0f) {
				g_v4.emberHeat = 0.0f;
				g_v4.emberCooldown = 1.5f;
				doVent = true;
			}
		}

		if (doVent && a_player) {
			PlaySnd(f.sndGatlingWindDown);
			RE::SendHUDMessage::ShowHUDMessage("Embermill: Furnace Venting!");
			if (auto* tasks = SKSE::GetTaskInterface()) {
				tasks->AddTask([]() {
					auto* p = RE::PlayerCharacter::GetSingleton();
					const auto& ff = Forms::Get();
					if (p && !p->IsDead()) {
						// Vent as a forward-offset explosion sphere (no direct Health effect on the player,
						// who would otherwise take the spell magnitude as self-damage on top of the blast).
						const float hdVent = p->GetAimHeading();
						const float ptVent = p->GetAimAngle();
						RE::NiPoint3 ventPos = p->GetPosition();
						ventPos.z += 70.0f;
						ventPos.x += std::sin(hdVent) * std::cos(ptVent) * 140.0f;
						ventPos.y += std::cos(hdVent) * std::cos(ptVent) * 140.0f;
						ventPos.z += -std::sin(ptVent) * 140.0f;
						if (ff.exEmbermillVent) {
							if (auto placed = p->PlaceObjectAtMe(ff.exEmbermillVent, false)) {
								placed->SetPosition(ventPos);
							}
						}
					}
				});
			}
		}
		return true;
	}

	int V4Weapons::OnProjectileLaunch(RE::PlayerCharacter*, const RE::TESObjectWEAP* a_weap, RE::Projectile::LaunchData& a_data)
	{
		const auto& f = Forms::Get();
		if (!a_weap || !f.loaded) {
			return 0;
		}

		// Alchemist's Maw: swap gravity-arcing liquid projectile to active tank mode
		if (a_weap == f.weapAlchemistsMaw) {
			int mode = 0;
			{
				std::scoped_lock lk(g_v4.mutex);
				mode = g_v4.alchMode;
			}
			RE::BGSProjectile* chosen = (mode == 1) ? f.projAlchFrost : ((mode == 2) ? f.projAlchPoison : f.projAlchFlame);
			if (chosen) {
				a_data.projectileBase = chosen;
			}
			return 0;
		}

		// Tonal Focuser: swap projectile to piercing rail / overloaded tonal blast based on hold tier
		if (a_weap == f.weapTonalFocuser) {
			const auto now = std::chrono::steady_clock::now();
			int        tier = 1;
			{
				std::scoped_lock lk(g_v4.mutex);
				if (ElapsedSec(g_v4.tonalLastRelease, now) <= 1.5f) {
					tier = g_v4.tonalLastTier;
				} else if (g_v4.tonalHolding) {
					const float held = ElapsedSec(g_v4.tonalHoldStart, now);
					tier = (held >= 1.7f) ? 3 : ((held >= 0.8f) ? 2 : 1);
				}
			}
			if (tier == 3 && f.projTonalOverload) {
				a_data.projectileBase = f.projTonalOverload;
			} else if (tier == 2 && f.projTonalLance) {
				a_data.projectileBase = f.projTonalLance;
			}
			return 0;
		}

		// Alik'r Jezzail: dedicated high-velocity projectile
		if (a_weap == f.weapJezzail) {
			if (f.projJezzailFast) {
				a_data.projectileBase = f.projJezzailFast;
			}
			return 0;
		}

		// Reconifex: single-shot mode swaps to the gold slug projectile (automatic mode keeps Rifle Bullet)
		if (a_weap == f.weapReconifex) {
			if (GetReconMode() == 1 && f.projReconGold) {
				a_data.projectileBase = f.projReconGold;
			}
			return 0;
		}

		// Shadowmark Carbine: swap standard Rifle Bullet projectile to truly silent subsonic projectile (SoundLevel 0)
		if (a_weap == f.weapShadowmarkCarbine) {
			if (f.projSilentSubsonic) {
				a_data.projectileBase = f.projSilentSubsonic;
			}
			return 0;
		}


		return 0;
	}

	void V4Weapons::OnWeaponHit(RE::PlayerCharacter* a_player, const RE::TESObjectWEAP* a_weap, RE::Actor* a_victim,
		float& a_damage, float a_dist, bool)
	{
		const auto& f = Forms::Get();
		if (!a_player || !a_weap || !a_victim || !f.loaded) {
			return;
		}

		const auto            now = std::chrono::steady_clock::now();
		const RE::FormID      vid = a_victim->GetFormID();
		const RE::ActorHandle vHandle = a_victim->GetHandle();
		const float           curHP = a_victim->AsActorValueOwner() ? a_victim->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth) : 9999.0f;

		// Reconifex single mode: triple damage per slug (mode read at hit time, Maw precedent)
		if (a_weap == f.weapReconifex) {
			if (GetReconMode() == 1) {
				a_damage *= 3.0f;
			}
			return;
		}

		// 0. Alchemist's Maw: impact DoT from the active tank mode. Ground pools removed
		// 2026-12-10 (sustained PlacedObject hazard placement correlated with the heap-
		// corruption/hang incidents, and projectile+pool AoE was overpowered); the former
		// pool spells now apply on hit instead. Skip victims already carrying the effect so
		// sustained bursts do not recast every glob.
		if (a_weap == f.weapAlchemistsMaw) {
			const int              mode = GetAlchemistMode();
			RE::SpellItem*         dotSpell = (mode == 1) ? f.spAlchFrost : ((mode == 2) ? f.spAlchPoison : f.spAlchFlame);
			RE::EffectSetting*     dotEffect = (mode == 1) ? f.efAlchFrost : ((mode == 2) ? f.efAlchPoison : f.efAlchFlame);
			const bool             alreadyDoT = dotEffect && a_victim->AsMagicTarget() && a_victim->AsMagicTarget()->HasMagicEffect(dotEffect);
			if (dotSpell && !alreadyDoT && !a_victim->IsDead()) {
				Perks::CastOnDeferred(dotSpell, a_victim, a_player);
				static std::atomic<int> s_mawDoTLog{ 0 };
				if (s_mawDoTLog.fetch_add(1) < 25) {
					logger::info("[V4] Maw impact DoT: mode={} spell=0x{:08X} victim=0x{:08X}", mode, dotSpell->GetFormID(), vid);
				}
			}
			return;
		}

		// 1. Gilded Sovereign: Opening Salvo (2x + stagger + Gilded Mark); +35% vs Marked; kill bounty
		if (a_weap == f.weapGildedSovereign) {
			const bool isMarked = f.efGildedMark && a_victim->AsMagicTarget() && a_victim->AsMagicTarget()->HasMagicEffect(f.efGildedMark);
			bool       opening = false;
			{
				std::scoped_lock lk(g_v4.mutex);
				auto it = g_v4.gildedLastHit.find(vid);
				if (it == g_v4.gildedLastHit.end() || ElapsedSec(it->second, now) >= 10.0f) {
					opening = true;
				}
				g_v4.gildedLastHit[vid] = now;
				if (g_v4.gildedLastHit.size() > 128) g_v4.gildedLastHit.clear();
			}
			if (opening) {
				a_damage *= 2.0f;
			} else if (isMarked) {
				a_damage *= 1.35f;
			}
			const bool lethalOnMarked = (isMarked || opening) && (a_damage >= curHP);
			if (auto* tasks = SKSE::GetTaskInterface()) {
				tasks->AddTask([vHandle, opening, lethalOnMarked, isMarked]() {
					auto* p = RE::PlayerCharacter::GetSingleton();
					auto  tPtr = vHandle.get();
					auto* tgt = tPtr.get();
					const auto& ff = Forms::Get();
					if (!p) return;
					if ((opening || isMarked == false) && tgt && !tgt->IsDead()) {
						// Mark re-applies whenever unmarked (opening window alone lets sustained fire outlast the 8s mark)
						if (ff.spGildedMark) Perks::CastOnDeferred(ff.spGildedMark, tgt, p);
					}
					if (opening && tgt && !tgt->IsDead()) {
						if (ff.spStaggerSingle) Perks::CastOnDeferred(ff.spStaggerSingle, tgt, p);
						logger::info("[V4] Gilded opening salvo: mark+stagger cast on 0x{:08X}", tgt->GetFormID());
					}
					if (lethalOnMarked) {
						if (auto* avo = p->AsActorValueOwner()) {
							avo->RestoreActorValue(RE::ActorValue::kStamina, 40.0f);
							avo->RestoreActorValue(RE::ActorValue::kMagicka, 40.0f);
						}
						if (ff.itemGold) {
							p->AddObjectToContainer(ff.itemGold, nullptr, 25, nullptr);
						}
					}
				});
			}
			return;
		}

		// 2. Borebreaker: heavy knockback + 3x shield/block break & +50% damage vs blocking foes
		if (a_weap == f.weapBorebreaker) {
			const bool blocking = a_victim->IsBlocking();
			if (blocking) {
				a_damage *= 1.50f;
			}
			if (auto* tasks = SKSE::GetTaskInterface()) {
				tasks->AddTask([vHandle, blocking]() {
					auto* p = RE::PlayerCharacter::GetSingleton();
					auto  tPtr = vHandle.get();
					auto* tgt = tPtr.get();
					const auto& ff = Forms::Get();
					if (!p || !tgt || tgt->IsDead()) return;
					Perks::Knockdown(p, GunFamily::Heavy, tgt);
					if (blocking) {
						if (auto* avo = tgt->AsActorValueOwner()) {
							avo->DamageActorValue(RE::ActorValue::kStamina, avo->GetActorValue(RE::ActorValue::kStamina));  // full drain: block drops at 0 stamina
						}
						if (ff.spStaggerSingle) Perks::CastOn(ff.spStaggerSingle, tgt, p);
					}
				});
			}
			return;
		}

		// 3. Tonal Focuser: Tier 1 chain shock, Tier 2 piercing 1.65x + stagger, Tier 3 2.5x + magicka drain + automaton bane
		if (a_weap == f.weapTonalFocuser) {
			int tier = 1;
			{
				std::scoped_lock lk(g_v4.mutex);
				if (ElapsedSec(g_v4.tonalLastRelease, now) <= 1.5f) {  // match the launch-side tier window (was 6.0f: stale tiers stuck long after an aborted charge)
					tier = g_v4.tonalLastTier;
				}
			}
			if (tier == 2) {
				a_damage *= 1.65f;
			} else if (tier == 3) {
				a_damage *= 2.50f;
				if (f.kwActorDwarven && a_victim->HasKeyword(f.kwActorDwarven)) {
					a_damage *= 1.50f;
				}
			}
			if (auto* tasks = SKSE::GetTaskInterface()) {
				tasks->AddTask([vHandle, tier]() {
					auto* p = RE::PlayerCharacter::GetSingleton();
					auto  tPtr = vHandle.get();
					auto* tgt = tPtr.get();
					const auto& ff = Forms::Get();
					if (!p || !tgt || tgt->IsDead()) return;
					if (tier == 1 && ff.spTonalChain) {
						if (auto* plists = RE::ProcessLists::GetSingleton()) {
							const auto vPos = tgt->GetPosition();
							for (auto& ah : plists->highActorHandles) {
								auto ptr = ah.get();
								auto* other = ptr.get();
								if (!other || other == p || other == tgt || other->IsDead()) continue;
								if (!other->IsHostileToActor(p)) continue;
								if (other->GetPosition().GetDistance(vPos) <= 350.0f) {
									Perks::CastOn(ff.spTonalChain, other, p);
									break;
								}
							}
						}
					} else if (tier >= 2) {
						if (ff.spStaggerSingle) Perks::CastOn(ff.spStaggerSingle, tgt, p);
						if (tier == 3) {
							if (auto* avo = tgt->AsActorValueOwner()) {
								avo->DamageActorValue(RE::ActorValue::kMagicka, 150.0f);
							}
						}
					}
				});
			}
			return;
		}

		// 4. Trinity Breaker: seven-barrel autoloader feed (2026-12-10 redesign, no volley
		// tracking): every hammer hit applies Trinity Sunder (-150 Armor for 8s)
		if (a_weap == f.weapTrinityBreaker) {
			if (f.spTrinitySunder) {
				if (auto* tasks = SKSE::GetTaskInterface()) {
					tasks->AddTask([vHandle]() {
						auto* p = RE::PlayerCharacter::GetSingleton();
						auto  tPtr = vHandle.get();
						auto* tgt = tPtr.get();
						const auto& ff = Forms::Get();
						if (p && tgt && !tgt->IsDead() && ff.spTrinitySunder) {
							Perks::CastOn(ff.spTrinitySunder, tgt, p);
						}
					});
				}
			}
			return;
		}

		// 5. Chainbound: 4+ pellets within 0.2s -> Shackle (-50% speed 4s); +40% dmg point-blank (<420u) or vs Shackled
		if (a_weap == f.weapChainbound) {
			bool procShackle = false;
			bool isShackled = false;
			{
				std::scoped_lock lk(g_v4.mutex);
				auto sit = g_v4.chainShackledUntil.find(vid);
				if (sit != g_v4.chainShackledUntil.end() && now < sit->second) {
					isShackled = true;
				}
				auto& burst = g_v4.chainBursts[vid];
				if (ElapsedSec(burst.firstHit, now) > 0.35f) {
					burst.firstHit = now;
					burst.hits = 1;
				} else {
					burst.hits += 1;
				}
				if (burst.hits == 4) {
					procShackle = true;
					g_v4.chainShackledUntil[vid] = now + std::chrono::seconds(4);
					isShackled = true;
				}
				if (g_v4.chainBursts.size() > 128) g_v4.chainBursts.clear();
			}
			if (isShackled || a_dist <= 420.0f) {
				a_damage *= 1.40f;
			}
			if (procShackle) {
				if (auto* tasks = SKSE::GetTaskInterface()) {
					tasks->AddTask([vHandle]() {
						auto* p = RE::PlayerCharacter::GetSingleton();
						auto  tPtr = vHandle.get();
						auto* tgt = tPtr.get();
						const auto& ff = Forms::Get();
						if (!p || !tgt || tgt->IsDead()) return;
						if (ff.spChainShackle) Perks::CastOnDeferred(ff.spChainShackle, tgt, p);
						if (ff.spStaggerSingle) Perks::CastOnDeferred(ff.spStaggerSingle, tgt, p);
					});
				}
			}
			return;
		}

		// 6. Silver-Blood Heirloom: +40% & regen-halt vs Undead/Vampires/Beasts; every 3rd hit = Silver Debt burst + gold
		if (a_weap == f.weapSilverBloodHeirloom) {
			const bool silverTarget = IsSilverVulnerable(a_victim, f);
			if (silverTarget) {
				a_damage *= 1.40f;
			}
			bool procDebt = false;
			{
				std::scoped_lock lk(g_v4.mutex);
				int& cnt = g_v4.silverStacks[vid];
				cnt = (cnt + 1) % 3;
				procDebt = (cnt == 0);
				if (g_v4.silverStacks.size() > 128) g_v4.silverStacks.clear();
			}
			const bool lethalDebt = procDebt && ((a_damage + 65.0f) >= curHP);
			if (silverTarget || procDebt) {
				if (auto* tasks = SKSE::GetTaskInterface()) {
					tasks->AddTask([vHandle, silverTarget, procDebt, lethalDebt]() {
						auto* p = RE::PlayerCharacter::GetSingleton();
						auto  tPtr = vHandle.get();
						auto* tgt = tPtr.get();
						const auto& ff = Forms::Get();
						if (!p) return;
						if (tgt && !tgt->IsDead()) {
							if (silverTarget && ff.spSilverBurn) Perks::CastOnDeferred(ff.spSilverBurn, tgt, p);
							if (procDebt && ff.spSilverDebtBurst) Perks::CastOnDeferred(ff.spSilverDebtBurst, tgt, p);
						}
						if (lethalDebt && ff.itemGold) {
							p->AddObjectToContainer(ff.itemGold, nullptr, 30, nullptr);
						}
					});
				}
			}
			return;
		}

		// 7. Embermill: >50% heat ignites rounds (+25% dmg + incendiary burn)
		if (a_weap == f.weapEmbermill) {
			float heat = 0.0f;
			{
				std::scoped_lock lk(g_v4.mutex);
				heat = g_v4.emberHeat;
			}
			if (heat >= 50.0f) {
				a_damage *= 1.25f;
				if (auto* tasks = SKSE::GetTaskInterface()) {
					tasks->AddTask([vHandle]() {
						auto* p = RE::PlayerCharacter::GetSingleton();
						auto  tPtr = vHandle.get();
						auto* tgt = tPtr.get();
						const auto& ff = Forms::Get();
						if (p && tgt && !tgt->IsDead() && ff.spRoundFire) {
							Perks::CastOn(ff.spRoundFire, tgt, p);
						}
					});
				}
			}
			return;
		}

		// 8. Hushlock Pistol: +50% undetected stealth damage
		if (a_weap == f.weapHushlockPistol) {
			const bool undetectedNow = Perks::PlayerUndetectedBy(a_victim);
			static int s_stealthLog = 0;
			if (s_stealthLog++ < 60) {
				logger::info("[V4] stealth check weap={} victim=0x{:08X} direct={} undetected={}", a_weap->GetName(), a_victim->GetFormID(), a_victim->RequestDetectionLevel(a_player), undetectedNow);
			}
			if (undetectedNow) {
				a_damage *= 1.50f;
			}
			return;
		}

		// 9. Shadowmark Carbine: +65% undetected stealth damage; unseen kill grants 4s Shadow Muffle
		if (a_weap == f.weapShadowmarkCarbine) {
			const bool undetectedNow = Perks::PlayerUndetectedBy(a_victim);
			static int s_stealthLog = 0;
			if (s_stealthLog++ < 60) {
				logger::info("[V4] stealth check weap={} victim=0x{:08X} direct={} undetected={}", a_weap->GetName(), a_victim->GetFormID(), a_victim->RequestDetectionLevel(a_player), undetectedNow);
			}
			if (undetectedNow) {
				a_damage *= 1.65f;
				if (a_damage >= curHP && f.spShadowMuffle) {
					if (auto* tasks = SKSE::GetTaskInterface()) {
						tasks->AddTask([]() {
							auto* p = RE::PlayerCharacter::GetSingleton();
							const auto& ff = Forms::Get();
							if (p && !p->IsDead() && ff.spShadowMuffle) {
								Perks::CastOn(ff.spShadowMuffle, p, p);
							}
						});
					}
				}
			}
			return;
		}

		// 10. Sithis's Breath: 2x undetected damage + 120 Magicka drain; unseen kill grants 4s Invisibility (Shadow Veil)
		if (a_weap == f.weapSithisBreath) {
			const bool undetectedNow = Perks::PlayerUndetectedBy(a_victim);
			static int s_stealthLog = 0;
			if (s_stealthLog++ < 60) {
				logger::info("[V4] stealth check weap={} victim=0x{:08X} direct={} undetected={}", a_weap->GetName(), a_victim->GetFormID(), a_victim->RequestDetectionLevel(a_player), undetectedNow);
			}
			if (undetectedNow) {
				a_damage *= 2.00f;
				const bool unseenKill = (a_damage >= curHP);
				if (auto* tasks = SKSE::GetTaskInterface()) {
					tasks->AddTask([vHandle, unseenKill]() {
						auto* p = RE::PlayerCharacter::GetSingleton();
						auto  tPtr = vHandle.get();
						auto* tgt = tPtr.get();
						const auto& ff = Forms::Get();
						if (!p || p->IsDead()) return;
						if (tgt && !tgt->IsDead()) {
							if (auto* avo = tgt->AsActorValueOwner()) {
								avo->DamageActorValue(RE::ActorValue::kMagicka, 120.0f);
							}
						}
						if (unseenKill && ff.spSithisVeil) {
							Perks::CastOn(ff.spSithisVeil, p, p);
						}
					});
				}
			}
		}

		// 11. Rosemary: undetected hit -> Sedate (calm); detected/open-combat hit -> Frenzy.
		// Decision moved from ENCH-entry IsInCombat conditions (race-prone at hit instant)
		// to the proven pre-hit detection cache used by the stealth branches above.
		if (a_weap == f.weapRosemary) {
			const bool undetectedNow = Perks::PlayerUndetectedBy(a_victim);
			auto*      moodSpell = undetectedNow ? f.spRosemarySedate : f.spRosemaryFrenzy;
			if (moodSpell) {
				Perks::CastOnDeferred(moodSpell, a_victim, a_player);
				static std::atomic<int> s_rosemaryLog{ 0 };
				if (s_rosemaryLog.fetch_add(1) < 25) {
					logger::info("[V4] Rosemary mood cast: undetected={} victim=0x{:08X}", undetectedNow, vid);
				}
			}
			return;
		}
	}
}
