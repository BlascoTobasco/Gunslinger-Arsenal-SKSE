#include "AutoLoader.h"
#include "RE/B/BGSStandardSoundDef.h"
#include "Ballistics.h"
#include "Config.h"
#include "Forms.h"
#include "Perks.h"
#include "Trigger.h"
#include "V4Weapons.h"

namespace Gunslinger
{
	namespace
	{
		struct AutoFeedState
		{
			std::mutex                            mutex;
			RE::AttackBlockHandler*               abHandler{ nullptr };

			// Physical-hold auto-loader state (11 auto-loader weapons only)
			bool                                  triggerHeld{ false };
			bool                                  autoActive{ false };
			bool                                  feeding{ false };
			bool                                  firedAny{ false };
			const AutoLoaderConfig*               activeCfg{ nullptr };
			float                                 timer{ 0.0f };
			std::int32_t                          roundsLeft{ 0 };
			std::chrono::steady_clock::time_point autoArmedAt{};

			bool                                  suppressedQuickShot{ false };
			const RE::TESObjectWEAP*              lastEquippedAuto{ nullptr };
			std::uint32_t                         logCount{ 0 };
			std::int32_t                          grantRetries{ 0 };
		};

		AutoFeedState g_feed;

		float ElapsedSec(std::chrono::steady_clock::time_point a_then, std::chrono::steady_clock::time_point a_now)
		{
			if (a_then.time_since_epoch().count() == 0) {
				return 999.0f;
			}
			return std::chrono::duration<float>(a_now - a_then).count();
		}

		void ClearHeldRight(RE::AttackBlockHandler* a_ab)
		{
			if (!a_ab) {
				return;
			}
#ifdef ENABLE_SKYRIM_AE
			auto& rd = a_ab->GetRuntimeData();
#else
			auto& rd = *a_ab;
#endif
			rd.heldRight = false;
			if (!rd.heldLeft) {
				a_ab->SetHeldStateActive(false);
			}
		}

		bool IsGameplayBlockedByUI()
		{
			auto* ui = RE::UI::GetSingleton();
			if (!ui) {
				return false;
			}
			return ui->GameIsPaused() ||
				ui->IsApplicationMenuOpen() ||
				ui->IsItemMenuOpen() ||
				ui->IsModalMenuOpen();
		}

		bool CanFireCrossbowNow(RE::PlayerCharacter* a_pl)
		{
			if (!a_pl || a_pl->IsDead() || IsGameplayBlockedByUI()) {
				return false;
			}
			auto* st = a_pl->AsActorState();
			if (!st || !st->IsWeaponDrawn() || st->IsSprinting() || st->IsStaggered() || st->IsSwimming()) {
				return false;
			}
			if (a_pl->IsOnMount() || a_pl->IsInKillMove()) {
				return false;
			}
			return true;
		}

		void PlaySound(RE::BGSSoundDescriptorForm* a_sound, const RE::NiPoint3* a_pos = nullptr, std::uint32_t a_flags = 18)
		{
			if (!a_sound) {
				return;
			}
			if (auto* am = RE::BSAudioManager::GetSingleton()) {
				// TEMP diag (sound hunt 2026-12-10): once per descriptor, dump the
				// engine-loaded state so Reconifex can be diffed against Gatling.
				{
					static RE::BGSSoundDescriptorForm* seen[16]{};
					static int seenCount = 0;
					bool known = false;
					for (int i = 0; i < seenCount; ++i) {
						known = known || (seen[i] == a_sound);
					}
					if (!known && seenCount < 16) {
						seen[seenCount++] = a_sound;
						auto* desc = a_sound->soundDescriptor;
						if (desc) {
							auto* def = static_cast<RE::BGSStandardSoundDef*>(desc);
							logger::info("[AutoLoader:diag] desc form=0x{:08X} type=0x{:08X} files={} freqVar={} prio={} dbVar={} staticAtt={} maxDist={:.1f}",
								a_sound->GetFormID(), desc->GetType(), def->soundFiles.size(),
								def->soundCharacteristics.frequencyVariance, def->soundCharacteristics.priority,
								def->soundCharacteristics.dbVariance, def->soundCharacteristics.staticAttenuation,
								desc->GetMaxAudibleDistance());
						} else {
							logger::info("[AutoLoader:diag] desc form=0x{:08X} soundDescriptor=NULL", a_sound->GetFormID());
						}
					}
				}
				// Engine-native playback pattern (PapyrusExtender evidence,
				// 2026-12-10): am->Play(descriptor) creates a positional voice
				// at the world origin with default flags -> distance-attenuated
				// to silence beyond maxDist from origin (Gatling also silent
				// with amPlay=true every shot). Player's own weapon sounds are
				// played by the engine as 2D: attackSound2D + flags 18,
				// positioned, via sound handle. Callers pass flags 18/16.
				// 2026-12-10 addendum 44: every shot logged dur=0 with played=true, i.e. a
				// voice with NO audio data. Suspect: we passed the FORM's embedded
				// BSISoundDescriptor sub-object (form+0x20); the engine/Papyrus path hands
				// the audio manager the real BGSStandardSoundDef (form->soundDescriptor).
				// 2026-12-10 addendum 47: cycling per shot made only the positioned variants audible (every 2nd
				// shot -> irregular, not matching fire rate). Variant is now fixed from Gunslinger.ini
				// [AutoLoader] iSoundVariant (default 1). GetDuration()/IsPlaying() read 0/false right after
				// Play() for every variant, so they are NOT success signals; the next shot logs 'prev' instead.
				//   0 = form sub-object (old, known silent)
				//   1 = soundDescriptor, flags 0x1A, positioned + follows player node
				//   2 = soundDescriptor, caller flags, positioned
				//   3 = soundDescriptor, flags 0x1A, no position (engine default)
				static std::atomic<int> s_playLog{ 0 };
				static RE::BSSoundHandle s_prev{};
				static int               s_prevVariant = -1;
				const int                variant = std::clamp(Settings::Get().iAutoLoaderSoundVariant, 0, 3);
				// Evidence for the NEXT shot's log line: is the previous shot's voice still playing?
				if (s_prevVariant >= 0 && s_playLog.load() < 60) {
					logger::info("[AutoLoader:diag] prev v{} still playing={} dur={}", s_prevVariant, s_prev.IsPlaying(), s_prev.GetDuration());
				}
				RE::BSISoundDescriptor* desc = a_sound->soundDescriptor ?
				                                   static_cast<RE::BSISoundDescriptor*>(a_sound->soundDescriptor) :
				                                   static_cast<RE::BSISoundDescriptor*>(a_sound);
				if (variant == 0) {
					desc = a_sound;
				}
				const std::uint32_t flags = (variant == 2) ? a_flags : 0x1A;
				RE::BSSoundHandle   handle{};
				const bool          got = am->GetSoundHandle(handle, desc, flags);
				bool                played = false;
				if (got) {
					if (variant != 3) {
						if (a_pos) {
							handle.SetPosition(*a_pos);
						}
						if (variant == 1) {
							if (auto* pl = RE::PlayerCharacter::GetSingleton(); pl && pl->Get3D()) {
								handle.SetObjectToFollow(pl->Get3D());
							}
						}
					}
					played = handle.Play();
					s_prev = handle;
					s_prevVariant = variant;
				}
				if (s_playLog.fetch_add(1) < 60) {
					logger::info("[AutoLoader:diag] PlaySound v{} form=0x{:08X} flags=0x{:X} got={} valid={} soundID={} played={}",
						variant, a_sound->GetFormID(), flags, got, handle.IsValid(), handle.soundID, played);
				}
			}
		}

		void QueueAttackStop()
		{
			if (auto* tasks = SKSE::GetTaskInterface()) {
				tasks->AddTask([]() {
					if (auto* p = RE::PlayerCharacter::GetSingleton(); p && !p->IsDead()) {
						p->NotifyAnimationGraph("attackStop");
					}
				});
			}
		}

		bool FireAutoRound(RE::PlayerCharacter* a_pl, RE::TESObjectWEAP* a_weap)
		{
			if (!a_pl || !a_weap || a_pl->IsDead()) {
				return false;
			}

			const auto&  f = Forms::Get();
			auto*        ammo = a_pl->GetCurrentAmmo();
			auto         countAmmo = [&](RE::TESAmmo* a_check) -> std::int32_t {
				if (!a_check) return 0;
				const auto inv = a_pl->GetInventory([a_check](const RE::TESBoundObject& a_obj) {
					return &a_obj == a_check;
				});
				if (auto it = inv.find(a_check); it != inv.end()) {
					return it->second.first;
				}
				return 0;
			};

			// If no ammo or wrong ammo type is equipped (e.g. Alchemist's Maw needs Alchemical Fuel Canister),
			// try to auto-switch to a valid carried ammo before dry-firing.
			std::int32_t carried = countAmmo(ammo);
			if (!ammo || carried <= 0 || !f.IsAmmoValidForWeapon(a_weap, ammo)) {
				RE::TESAmmo* fallback = nullptr;
				const auto   allAmmo = a_pl->GetInventory([](const RE::TESBoundObject& a_obj) {
					return a_obj.GetFormType() == RE::FormType::Ammo;
				});
				for (const auto& [obj, data] : allAmmo) {
					if (data.first <= 0) continue;
					auto* cand = obj->As<RE::TESAmmo>();
					if (cand && f.IsAmmoValidForWeapon(a_weap, cand)) {
						fallback = cand;
						carried = data.first;
						break;
					}
				}
				if (fallback) {
					ammo = fallback;
					if (auto* em = RE::ActorEquipManager::GetSingleton()) {
						em->EquipObject(a_pl, ammo);
					}
				} else if (a_weap == f.weapAlchemistsMaw) {
					PlaySound(a_weap->attackFailSound);
					RE::SendHUDMessage::ShowHUDMessage("Alchemist's Maw requires Alchemical Fuel Canisters!");
					return false;
				}
			}

			if (!ammo || !ammo->GetRuntimeData().data.projectile || carried <= 0) {
				PlaySound(a_weap->attackFailSound);
				return false;
			}

			// TEMP diagnostic (auto-sound hunt 2026-12-10): capped per-shot trace
			static std::atomic<int> s_diagFire{ 0 };
			const bool              diagFire = s_diagFire.fetch_add(1) < 60;
			if (diagFire) {
				logger::info("[AutoLoader:diag] FireAutoRound weap='{}' ammo=0x{:08X} carried={} atkSnd={:p} atkSnd2D={:p} failSnd={:p}",
					a_weap->GetName(), ammo->GetFormID(), carried,
					static_cast<void*>(a_weap->attackSound), static_cast<void*>(a_weap->attackSound2D), static_cast<void*>(a_weap->attackFailSound));
			}

			RE::NiPoint3 origin = a_pl->GetPosition();
			origin.z += a_pl->IsSneaking() ? 75.0f : 115.0f;
			RE::NiAVObject* fireNode = nullptr;
			// Vanilla crossbow parity: origin/convergence from the weapon fire node, not the magic node.
			// (Ballistics::ResolveMuzzleOrigin already resolves arrows this way.)
			if (auto* root3d = a_pl->GetCurrent3D()) {
				fireNode = a_weap->GetFireNode(root3d);
			}
			if (!fireNode) {
				if (auto* proc = a_pl->GetActorRuntimeData().currentProcess) {
					const auto& biped = a_pl->GetBiped2();
					fireNode = proc->GetWeaponNode(biped);
					if (!fireNode) {
						fireNode = proc->GetMagicNode(biped);
					}
				}
			}

			// Use Skyrim's native Actor::Unk_A0 aim calculation + autoAim=true + power=1.0f so
			// auto-loaders natively honor vanilla 1P/3P crosshair convergence, SmoothCam, and TDM Target Lock.
			RE::Projectile::ProjectileRot angles{ a_pl->GetAimAngle(), a_pl->GetAimHeading() };
			if (fireNode) {
				origin = fireNode->world.translate;
				a_pl->Unk_A0(fireNode, angles.x, angles.z, origin);
			}
			RE::Projectile::LaunchData ld(a_pl, origin, angles, ammo, a_weap);
			ld.autoAim = true;
			ld.power = 1.0f;
			RE::ProjectileHandle handle{};
			RE::Projectile::Launch(&handle, ld);

			if (diagFire) {
				logger::info("[AutoLoader:diag] launched spawned={} then PlaySound(attackSound)", handle.get() != nullptr);
			}
			a_pl->RemoveItem(ammo, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
			// Player's own shots: engine uses attackSound2D + flags 18 (2D,
			// distance-independent); fall back to attackSound + flags 16.
			// Reconifex AUTO mode only: use the Gatling Gun's shot sound (user request 2026-12-10).
			// The single/heavy tap shot goes through the native path and keeps Reconifex's own sound.
			const RE::TESObjectWEAP* sndSrc = a_weap;
			{
				const auto& fs = Forms::Get();
				if (a_weap == fs.weapReconifex && fs.weapGatling &&
					(fs.weapGatling->attackSound2D || fs.weapGatling->attackSound)) {
					sndSrc = fs.weapGatling;
				}
			}
			if (sndSrc->attackSound2D) {
				PlaySound(sndSrc->attackSound2D, &origin, 18);
			} else {
				PlaySound(sndSrc->attackSound, &origin, 16);
			}
			Perks::OnShotFired(a_weap, false);
			return true;
		}

		class AnimEventSink final : public RE::BSTEventSink<RE::BSAnimationGraphEvent>
		{
		public:
			static AnimEventSink* GetSingleton()
			{
				static AnimEventSink instance;
				return &instance;
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::BSAnimationGraphEvent* a_event, RE::BSTEventSource<RE::BSAnimationGraphEvent>*) override
			{
				if (!a_event) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const std::string_view tag = a_event->tag.data() ? a_event->tag.data() : "";
				Trigger::OnAnimEvent(tag);
				if (tag == "FootLeft" || tag == "FootRight" || tag == "JumpUp") {
					Perks::OnPlayerMoved();
					return RE::BSEventNotifyControl::kContinue;
				}
				if (tag == "weaponDraw") {
					Perks::OnWeaponDraw();
					return RE::BSEventNotifyControl::kContinue;
				}

				auto* pl = RE::PlayerCharacter::GetSingleton();
				if (!pl) {
					return RE::BSEventNotifyControl::kContinue;
				}

				const bool isLeftSpell = (tag == "MLh_SpellFire_Event");
				const bool isRightSpell = (tag == "MRh_SpellFire_Event");
				const bool isArrow = (tag == "arrowRelease");

				if (isLeftSpell || isRightSpell || isArrow) {
					auto* eq = pl->GetEquippedObject(isLeftSpell);
					auto* weap = eq ? eq->As<RE::TESObjectWEAP>() : nullptr;
					if (!weap) {
						eq = pl->GetEquippedObject(!isLeftSpell);
						weap = eq ? eq->As<RE::TESObjectWEAP>() : nullptr;
					}
					if (weap && Forms::Get().IsGunslingerGun(weap)) {
						Perks::OnShotFired(weap, isLeftSpell);
					}
				}

				if (tag == "weaponSheathe" || tag == "staggerStart" || tag == "SprintStart") {
					RE::BGSSoundDescriptorForm* windDown = nullptr;
					{
						std::scoped_lock lk(g_feed.mutex);
						if (g_feed.feeding && g_feed.activeCfg) {
							windDown = g_feed.activeCfg->windDownSound;
						}
						g_feed.feeding = false;
						g_feed.triggerHeld = false;
						g_feed.autoActive = false;
						g_feed.firedAny = false;
						ClearHeldRight(g_feed.abHandler);
					}
					PlaySound(windDown);
				}

				return RE::BSEventNotifyControl::kContinue;
			}
		};

		struct PlayerUpdateHook
		{
			static void Thunk(RE::Actor* a_this, float a_delta)
			{
				func(a_this, a_delta);

				const auto& cfg = Settings::Get();
				const auto& f = Forms::Get();
				auto*       pl = RE::PlayerCharacter::GetSingleton();
				if (!pl || a_this != pl || !f.loaded) {
					return;
				}
				Trigger::Update(pl);
				Perks::EnsureMTSlot();
				Perks::UpdateDetectionCache();
				V4Weapons::Update(pl, a_delta);
				// Grant retry: PostLoadGame AddSpell can silently miss timing on some loads;
				// retry a few player updates and log the outcome exactly once per success.
				if (g_feed.grantRetries < 5) {
					AutoLoader::RegisterPlayerSink();  // PostLoadGame registration can attach to a discarded graph; re-assert while retrying grants
					++g_feed.grantRetries;
					if (f.powerRoundSwap && !pl->HasSpell(f.powerRoundSwap)) {
						pl->AddSpell(f.powerRoundSwap);
						logger::info("[GS] granted RoundSwap power (deferred retry)");
					}
				}
				if (cfg.bCrosshairAimCorrection) {
					Ballistics::UpdateCrosshairScreenPos(pl);
				}

				if (!cfg.bEnableNativeAutoLoaders) {
					return;
				}

				// QuickShot suppression while holding an auto-loader weapon
				auto*       eq = pl->GetEquippedObject(false);
				auto*       weap = eq ? eq->As<RE::TESObjectWEAP>() : nullptr;
				const auto* autoCfg = f.FindAutoLoader(weap);

				const bool globSuppressed = f.globQuickShotSuppressed && f.globQuickShotSuppressed->value >= 1.0f;
				if (autoCfg && !g_feed.suppressedQuickShot && f.pkVanillaQuickShot && pl->HasPerk(f.pkVanillaQuickShot)) {
					g_feed.suppressedQuickShot = true;
					g_feed.lastEquippedAuto = weap;
					pl->RemovePerk(f.pkVanillaQuickShot);
					pl->SetGraphVariableBool("bperkquickdraw", false);
					if (f.globQuickShotSuppressed) {
						f.globQuickShotSuppressed->value = 1.0f;  // persistent marker: survives save/load while holding an auto-loader
					}
				} else if (!autoCfg && g_feed.suppressedQuickShot) {
					g_feed.suppressedQuickShot = false;
					g_feed.lastEquippedAuto = nullptr;
					if (f.pkVanillaQuickShot) {
						pl->AddPerk(f.pkVanillaQuickShot);
						pl->SetGraphVariableBool("bperkquickdraw", true);
					}
					if (f.globQuickShotSuppressed) {
						f.globQuickShotSuppressed->value = 0.0f;
					}
				} else if (!autoCfg && globSuppressed && f.pkVanillaQuickShot && !pl->HasPerk(f.pkVanillaQuickShot)) {
					// Recovered after save/load: perk was suppressed and saved away while an auto-loader was held
					pl->AddPerk(f.pkVanillaQuickShot);
					pl->SetGraphVariableBool("bperkquickdraw", true);
					if (f.globQuickShotSuppressed) {
						f.globQuickShotSuppressed->value = 0.0f;
					}
				}

				const auto                  now = std::chrono::steady_clock::now();
				RE::TESObjectWEAP*          fireWeap = nullptr;
				RE::BGSSoundDescriptorForm* stopWindDown = nullptr;
				bool                        stopAutoAnim = false;
				{
					std::scoped_lock lk(g_feed.mutex);
					if (g_feed.autoActive) {
						const bool stillValid = g_feed.triggerHeld &&
							autoCfg && g_feed.activeCfg == autoCfg &&
							CanFireCrossbowNow(pl);
						if (!stillValid) {
							if (g_feed.feeding && g_feed.activeCfg) {
								stopWindDown = g_feed.activeCfg->windDownSound;
							}
							if (g_feed.firedAny) {
								stopAutoAnim = true;
							}
							g_feed.feeding = false;
							g_feed.triggerHeld = false;
							g_feed.autoActive = false;
							g_feed.firedAny = false;
						} else {
							// Begin feeding once weapon has finished its ~0.20s aim raise while LMB is physically held
							if (!g_feed.feeding) {
								const bool drawn = (pl->AsActorState()->GetAttackState() == RE::ATTACK_STATE_ENUM::kBowDrawn);
								if (drawn || ElapsedSec(g_feed.autoArmedAt, now) >= 0.22f) {
									g_feed.feeding = true;
									g_feed.timer = 0.0f;
								}
							}
							if (g_feed.feeding) {
								g_feed.timer -= a_delta;
								if (g_feed.timer <= 0.0f) {
									if (autoCfg->weapon == f.weapReconifex && !V4Weapons::ReconAutoAllowed(autoCfg->weapon)) {
										// Reconifex switched to single mode mid-hold: stop feeding
										// silently (no attackStop/clear; native release fires the slug)
										g_feed.feeding = false;
										g_feed.autoActive = false;
									} else if (g_feed.roundsLeft > 0) {
										float nextInterval = autoCfg->interval;
										bool  allowFire = true;
										if (autoCfg->weapon == f.weapEmbermill) {
											allowFire = V4Weapons::OnEmbermillPreFire(pl, nextInterval);
										}
										if (allowFire) {
											g_feed.roundsLeft -= 1;
											// carry the frame overshoot (timer is <= 0 here) so the average rate equals 1/interval
											// instead of drifting to the next frame boundary (0.33s read 0.33-0.37s, Gatling 11.8/s)
											g_feed.timer = std::max(g_feed.timer + nextInterval, 0.5f * nextInterval);
											g_feed.firedAny = true;
											fireWeap = autoCfg->weapon;
										} else {
											g_feed.feeding = false;
											stopAutoAnim = true;
										}
									} else {
										if (g_feed.activeCfg) {
											stopWindDown = g_feed.activeCfg->windDownSound;
										}
										g_feed.feeding = false;
										stopAutoAnim = true;
									}
								}
							}
						}
					}
				}

				PlaySound(stopWindDown);
				// stopAutoAnim stops (mag empty / Embermill overheat / invalid state) must also
				// clear autoActive, otherwise next frame re-arms feeding and respams attackStop
				// + wind-down every frame while LMB is held.
				if (stopAutoAnim) {
					std::scoped_lock lk(g_feed.mutex);
					if (g_feed.autoActive) {
						g_feed.autoActive = false;
						ClearHeldRight(g_feed.abHandler);
					}
				}
				if (stopAutoAnim) {
					pl->NotifyAnimationGraph("attackStop");
				}
				if (fireWeap) {
					if (!FireAutoRound(pl, fireWeap)) {
						RE::BGSSoundDescriptorForm* dryWindDown = nullptr;
						{
							std::scoped_lock lk(g_feed.mutex);
							if (g_feed.feeding && g_feed.activeCfg) {
								dryWindDown = g_feed.activeCfg->windDownSound;
							}
							g_feed.feeding = false;
						}
						{
							std::scoped_lock lk(g_feed.mutex);
							g_feed.autoActive = false;
							ClearHeldRight(g_feed.abHandler);
						}
						PlaySound(dryWindDown);
						pl->NotifyAnimationGraph("attackStop");
					}
				}
			}

			static inline REL::Relocation<decltype(Thunk)> func;
		};
	}

	void AutoLoader::Install()
	{
		const std::size_t               updateSlot = REL::Module::IsVR() ? 0x0AF : 0x0AD;
		REL::Relocation<std::uintptr_t> playerVT{ RE::VTABLE_PlayerCharacter[0] };
		PlayerUpdateHook::func = playerVT.write_vfunc(updateSlot, PlayerUpdateHook::Thunk);

		logger::info("Installed AutoLoader hook (PlayerCharacter::Update).");
	}

	void AutoLoader::RegisterPlayerSink()
	{
		if (auto* pl = RE::PlayerCharacter::GetSingleton()) {
			pl->RemoveAnimationGraphEventSink(AnimEventSink::GetSingleton());
			pl->AddAnimationGraphEventSink(AnimEventSink::GetSingleton());
		}
	}

	void AutoLoader::ResetState()
	{
		std::scoped_lock lk(g_feed.mutex);
		g_feed.abHandler = nullptr;
		g_feed.triggerHeld = false;
		g_feed.autoActive = false;
		g_feed.feeding = false;
		g_feed.firedAny = false;
		g_feed.activeCfg = nullptr;
		g_feed.roundsLeft = 0;
		g_feed.timer = 0.0f;
		g_feed.autoArmedAt = {};
		g_feed.suppressedQuickShot = false;
		g_feed.lastEquippedAuto = nullptr;
		g_feed.logCount = 0;
		g_feed.grantRetries = 0;
	}

	bool AutoLoader::OnRightAttackButton(RE::AttackBlockHandler* a_handler, RE::PlayerCharacter* a_player, bool a_isDown)
	{
		const auto now = std::chrono::steady_clock::now();

		if (!a_isDown) {
			bool                        swallow = false;
			bool                        sendStop = false;
			RE::BGSSoundDescriptorForm* windDown = nullptr;
			{
				std::scoped_lock lk(g_feed.mutex);
				g_feed.triggerHeld = false;
				if (g_feed.autoActive) {
					if (g_feed.feeding && g_feed.activeCfg) {
						windDown = g_feed.activeCfg->windDownSound;
					}
					const bool alreadyFired = g_feed.firedAny;
					g_feed.autoActive = false;
					g_feed.feeding = false;
					g_feed.firedAny = false;
					if (alreadyFired) {
						// Stop cleanly after auto-feed burst without triggering an extra vanilla release/reload
						ClearHeldRight(a_handler);
						swallow = true;
						sendStop = true;
					}
					// If released before 0.22s (quick single tap), let native release fire 1 clean shot!
				}
			}
			PlaySound(windDown);
			if (sendStop) {
				QueueAttackStop();
			}
			return swallow;
		}

		// Non-auto-loader Family B crossbows keep 100% native hold-to-aim and release-to-fire.
		const auto& f = Forms::Get();
		const auto& cfg = Settings::Get();
		if (!f.loaded || !cfg.bEnableNativeAutoLoaders || !CanFireCrossbowNow(a_player)) {
			return false;
		}

		auto* eq = a_player->GetEquippedObject(false);
		auto* weap = eq ? eq->As<RE::TESObjectWEAP>() : nullptr;
		if (!weap || !weap->IsCrossbow()) {
			return false;
		}

		const auto* autoCfg = f.FindAutoLoader(weap);
		if (!autoCfg) {
			return false;
		}
		// Reconifex single (heavy) mode: do not arm the autoloader; native tap shot only
		if (!V4Weapons::ReconAutoAllowed(weap)) {
			return false;
		}

		bool shouldLog = false;
		{
			std::scoped_lock lk(g_feed.mutex);
			g_feed.abHandler = a_handler;
			g_feed.triggerHeld = true;
			g_feed.autoActive = true;
			g_feed.feeding = false;
			g_feed.firedAny = false;
			g_feed.activeCfg = autoCfg;
			g_feed.roundsLeft = autoCfg->roundsPerFeed;
			g_feed.timer = 0.0f;
			g_feed.autoArmedAt = now;
			if (g_feed.logCount < 25) {
				++g_feed.logCount;
				shouldLog = true;
			}
		}
		if (shouldLog) {
			logger::info("[AutoLoader] IsDown auto weap='{}' (0x{:08X}) interval={:.2f}",
				weap->GetName(), weap->GetFormID(), autoCfg->interval);
		}
		// Pass IsDown through so the character raises into crossbow_aim.hkx naturally
		return false;
	}
}
