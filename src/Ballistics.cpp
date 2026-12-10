#include "Ballistics.h"
#include "Config.h"
#include "Forms.h"
#include "Perks.h"
#include "TrueDirectionalMovementAPI.h"
#include "V4Weapons.h"

#include <MinHook.h>

namespace Gunslinger
{
	namespace
	{
		using Launch_t = RE::ProjectileHandle* (*)(RE::ProjectileHandle* a_result, RE::Projectile::LaunchData& a_data);
		Launch_t          g_origLaunch{ nullptr };
		TDM_API::IVTDM1*  g_tdmApi{ nullptr };

		struct DesiredTrajectory
		{
			RE::NiPoint3 origin{};
			RE::NiPoint3 aimPoint{};
			float        angleX{ 0.0f };
			float        angleZ{ 0.0f };
			bool         zeroGrav{ true };
			bool         tdmLocked{ false };
			bool enforce{ false };
			bool isPrimary{ false };
			std::uint8_t ticks{ 0 };
			bool loggedImpact{ false };
			bool snapFix{ false };  // v5: cancel engine +Y init advance at ticks 1-2 (position only)
		};

		std::mutex                                        g_trajMutex;
		std::unordered_map<RE::FormID, DesiredTrajectory> g_desiredTraj;
		std::uint32_t                                     g_tdmLogCount{ 0 };
		std::uint32_t                                     g_freeLogCount{ 0 };
		std::atomic<float>                                g_crosshairNormX{ 0.5f };
		std::atomic<float>                                g_crosshairNormY{ 0.5f };
		std::atomic<float>                                g_crosshairRawX{ 0.0f };
		std::atomic<float>                                g_crosshairRawY{ 0.0f };
		std::atomic<float>                                g_crosshairRectL{ 0.0f };
		std::atomic<float>                                g_crosshairRectT{ 0.0f };
		std::atomic<float>                                g_crosshairRectR{ 0.0f };
		std::atomic<float>                                g_crosshairRectB{ 0.0f };
		std::atomic<int>                                  g_rayYMode{ 0 };  // 0=unprobed, 1=topIsZero, -1=bottomIsZero
		thread_local bool                                 g_spawningExtra{ false };
		thread_local RE::TESObjectREFR*                   g_lastPickRef{ nullptr };
		thread_local int                                  g_lastPickLayer{ -1 };
		thread_local RE::NiPoint3                         g_lastCamPos{};
		thread_local bool                                 g_lastPulledOrigin{ false };

		void RecordDesiredTrajectory(RE::FormID a_id, const RE::NiPoint3& a_origin, const RE::NiPoint3& a_aimPoint,
			float a_angleX, float a_angleZ, bool a_zeroGrav, bool a_tdmLocked, bool a_enforce, bool a_isPrimary, bool a_snapFix = false)
		{
			std::scoped_lock lk(g_trajMutex);
			if (g_desiredTraj.size() > 1024) {
				g_desiredTraj.clear();
			}
			g_desiredTraj[a_id] = { a_origin, a_aimPoint, a_angleX, a_angleZ, a_zeroGrav, a_tdmLocked, a_enforce, a_isPrimary, 0, false, a_snapFix };
		}

		void EraseDesiredTrajectory(RE::FormID a_id)
		{
			std::scoped_lock lk(g_trajMutex);
			g_desiredTraj.erase(a_id);
		}

		bool IsSolidAimLayer(RE::COL_LAYER a_layer)
		{
			switch (a_layer) {
			case RE::COL_LAYER::kStatic:
			case RE::COL_LAYER::kAnimStatic:
			case RE::COL_LAYER::kTransparent:
			case RE::COL_LAYER::kClutter:
			case RE::COL_LAYER::kWeapon:
			case RE::COL_LAYER::kBiped:
			case RE::COL_LAYER::kTrees:
			case RE::COL_LAYER::kProps:
			case RE::COL_LAYER::kTerrain:
			case RE::COL_LAYER::kGround:
			case RE::COL_LAYER::kDebrisLarge:
			case RE::COL_LAYER::kTransparentSmall:
			case RE::COL_LAYER::kTransparentSmallAnim:
			case RE::COL_LAYER::kWard:
			case RE::COL_LAYER::kStairHelper:
			case RE::COL_LAYER::kDeadBip:
			case RE::COL_LAYER::kBipedNoCC:
				return true;
			default:
				return false;
			}
		}

		bool IsSolidAimHit(const RE::hkpCollidable* a_col, RE::TESObjectREFR* a_hitRef, RE::PlayerCharacter* a_player)
		{
			if (!a_col) {
				return false;
			}
			// Reject all Havok phantoms (e.g. hkpSimpleShapePhantom / NPC Senses NPCAura2.nif) and phase borders
			if (a_col->broadPhaseHandle.type != static_cast<std::int8_t>(RE::hkpWorldObject::BroadPhaseType::kEntity)) {
				return false;
			}
			const RE::COL_LAYER layer = a_col->GetCollisionLayer();
			if (!IsSolidAimLayer(layer)) {
				return false;
			}
			if (a_hitRef) {
				if (a_hitRef == a_player) {
					return false;
				}
				if (a_player) {
					RE::NiPointer<RE::Actor> mount;
					if (a_player->GetMount(mount) && mount.get() == a_hitRef) {
						return false;
					}
				}
				// Reject dynamically spawned 0xFFxxxxxx non-actor aura/trigger activators
				if (!a_hitRef->As<RE::Actor>() &&
					a_hitRef->GetBaseObject() &&
					a_hitRef->GetBaseObject()->GetFormType() == RE::FormType::Activator &&
					(a_hitRef->GetFormID() >> 24) == 0xFF) {
					return false;
				}
			}
			return true;
		}

		RE::NiPoint3 ResolveTargetLockPoint(RE::Actor* a_target)
		{
			if (auto* root3d = a_target->Get3D()) {
				static constexpr const char* kTorsoBones[] = {
					"NPC Spine2 [Spn2]",
					"NPC Spine1 [Spn1]",
					"NPC Spine [Spn0]",
					"NPC Spine2",
					"NPC Spine1",
					"NPC COM [COM ]",
					"Torso",
					"Body"
				};
				for (const char* bone : kTorsoBones) {
					if (auto* node = root3d->GetObjectByName(bone)) {
						return node->world.translate;
					}
				}
			}
			const RE::NiPoint3 basePos = a_target->GetPosition();
			const RE::NiPoint3 eyePos = a_target->GetLookingAtLocation();
			const float        eyeDz = eyePos.z - basePos.z;
			if (eyeDz > 15.0f && eyeDz < 400.0f) {
				return { basePos.x, basePos.y, basePos.z + eyeDz * 0.72f };
			}
			return { basePos.x, basePos.y, basePos.z + 65.0f * a_target->GetScale() };
		}

		int GetVolleyExtraCount(const RE::TESObjectWEAP* a_weap, const Forms& a_f)
		{
			if (!a_weap) return 0;
			if (a_f.kwMR && a_weap->HasKeyword(a_f.kwMR)) return 2;
			if (a_f.kwFB && a_weap->HasKeyword(a_f.kwFB)) return 1;
			if (a_f.kwWS && a_weap->HasKeyword(a_f.kwWS)) return 3;
			if (a_f.kwSY && a_weap->HasKeyword(a_f.kwSY)) return 1;
			if (a_f.kwDOM && a_weap->HasKeyword(a_f.kwDOM)) return 1;
			if (a_f.kwDEM && a_weap->HasKeyword(a_f.kwDEM)) return 1;
			return 0;
		}

		// True 3D conical spread using an orthonormal basis around `a_dir` and sqrt(u) uniform disk sampling.
		// Eliminates Euler box distortion and 1/cos(pitch) stretching at steep aim angles.
		RE::NiPoint3 SampleConicalDirection(const RE::NiPoint3& a_dir, float a_spreadDeg)
		{
			static thread_local std::mt19937      rng{ std::random_device{}() };
			std::uniform_real_distribution<float> u01(0.0f, 1.0f);

			RE::NiPoint3 worldUp{ 0.0f, 0.0f, 1.0f };
			if (std::abs(a_dir.z) > 0.99f) {
				worldUp = { 0.0f, 1.0f, 0.0f };
			}
			RE::NiPoint3 right = a_dir.Cross(worldUp);
			right.Unitize();
			RE::NiPoint3 up = right.Cross(a_dir);
			up.Unitize();

			const float spreadRad = a_spreadDeg * (std::numbers::pi_v<float> / 180.0f);
			const float maxRadius = std::tan(spreadRad);
			const float r = maxRadius * std::sqrt(u01(rng));
			const float theta = 2.0f * std::numbers::pi_v<float> * u01(rng);

			RE::NiPoint3 pelletDir = a_dir + (right * (r * std::cos(theta))) + (up * (r * std::sin(theta)));
			pelletDir.Unitize();
			return pelletDir;
		}

		void DirToSkyrimAngles(const RE::NiPoint3& a_dir, float& a_outAngleX, float& a_outAngleZ)
		{
			constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
			a_outAngleX = -std::asin(std::clamp(a_dir.z, -1.0f, 1.0f));
			float az = std::atan2(a_dir.x, a_dir.y);
			if (az < 0.0f) {
				az += kTwoPi;
			}
			a_outAngleZ = az;
		}

		bool ProjectWorldToScreen(const RE::NiPoint3& a_worldPt, float& a_outX, float& a_outY, float& a_outZ)
		{
			if (auto* worldCam = RE::Main::WorldRootCamera()) {
				return worldCam->WorldPtToScreenPt3(a_worldPt, a_outX, a_outY, a_outZ, 1e-5f);
			}
			return false;
		}

		void EnforceVelocity(RE::Projectile* a_proj, float a_angleX, float a_angleZ, bool a_zeroGrav)
		{
			if (!a_proj) {
				return;
			}
			auto&       rt = a_proj->GetProjectileRuntimeData();
			const float curSpd = rt.linearVelocity.Length();
			float       spd = (curSpd > 10.0f) ? curSpd : a_proj->GetSpeed();
			if (spd <= 10.0f) {
				if (auto* bproj = a_proj->GetProjectileBase(); bproj && bproj->data.speed > 10.0f) {
					spd = bproj->data.speed;
				}
			}

			if (a_zeroGrav || curSpd <= 10.0f) {
				const RE::NiPoint3 dir{
					std::sin(a_angleZ) * std::cos(a_angleX),
					std::cos(a_angleZ) * std::cos(a_angleX),
					-std::sin(a_angleX)
				};
				if (spd > 10.0f) {
					rt.linearVelocity = dir * spd;
					rt.velocity = dir * spd;
				}
				a_proj->data.angle.x = a_angleX;
				a_proj->data.angle.z = a_angleZ;
			} else {
				const float horiz = std::sqrt(rt.linearVelocity.x * rt.linearVelocity.x + rt.linearVelocity.y * rt.linearVelocity.y);
				if (horiz > 10.0f) {
					rt.linearVelocity.x = std::sin(a_angleZ) * horiz;
					rt.linearVelocity.y = std::cos(a_angleZ) * horiz;
					rt.velocity = rt.linearVelocity;
				}
				a_proj->data.angle.z = a_angleZ;
			}
			rt.flags.reset(RE::Projectile::Flags::kAutoAim);
		}

		bool PreUpdateLock(RE::Projectile* a_proj, DesiredTrajectory& a_outTraj, std::uint8_t& a_outTick)
		{
			if (!a_proj) {
				return false;
			}
			{
				std::scoped_lock lk(g_trajMutex);
				auto             it = g_desiredTraj.find(a_proj->GetFormID());
				if (it == g_desiredTraj.end()) {
					return false;
				}
				if (it->second.ticks < 250) {
					++it->second.ticks;
				}
				a_outTraj = it->second;
				a_outTick = it->second.ticks;
			}

			auto&       rt = a_proj->GetProjectileRuntimeData();
			const auto  prePos = a_proj->GetPosition();
			const auto  preVel = rt.linearVelocity;
			const float preAngX = a_proj->data.angle.x * (180.0f / std::numbers::pi_v<float>);
			const float preAngZ = a_proj->data.angle.z * (180.0f / std::numbers::pi_v<float>);
			const float preDist = rt.distanceMoved;

			bool snappedOrigin = false;
			if (a_outTraj.enforce) {
				// Guard against Skyrim's unrotated +Y bounding-box advance between Launch and UpdateImpl t=1
				if (a_outTick == 1 && (prePos - a_outTraj.origin).Length() > 2.0f) {
					a_proj->data.location = a_outTraj.origin;
					rt.unk0A8.translate = a_outTraj.origin;
					rt.distanceMoved = 0.0f;
					if (auto* obj3d = a_proj->Get3D()) {
						obj3d->local.translate = a_outTraj.origin;
						obj3d->world.translate = a_outTraj.origin;
					}
					snappedOrigin = true;
				}
				if (a_outTick == 1 || (a_outTraj.zeroGrav && !a_outTraj.tdmLocked)) {
					EnforceVelocity(a_proj, a_outTraj.angleX, a_outTraj.angleZ, a_outTraj.zeroGrav);
				}
			}
			// v5 snap-fix (addendum 24): the engine's unrotated +Y init advance (280u on
			// GS_BulletTracer-class models) lands BEFORE tick 1 on some launches
			// (distMoved already 280 at PreUpdate; Dawnguard primary always, Shadowmark
			// rarely) — position ends up offset a constant 280u world-north of the
			// intended trajectory while velocity stays correct. Snap POSITION ONLY
			// back onto the recorded trajectory line at ticks 1-2; velocity untouched.
			if (a_outTraj.snapFix && !a_outTraj.enforce && (a_outTick == 1 || a_outTick == 2)) {
				const RE::NiPoint3 trajDir{
					std::sin(a_outTraj.angleZ) * std::cos(a_outTraj.angleX),
					std::cos(a_outTraj.angleZ) * std::cos(a_outTraj.angleX),
					-std::sin(a_outTraj.angleX)
				};
				const RE::NiPoint3 expectedPos = a_outTraj.origin + trajDir * (a_outTick == 1 ? 0.0f : preDist);
				if ((prePos - expectedPos).Length() > 2.0f) {
					a_proj->data.location = expectedPos;
					rt.unk0A8.translate = expectedPos;
					if (a_outTick == 1) {
						rt.distanceMoved = 0.0f;
					}
					if (auto* obj3d = a_proj->Get3D()) {
						obj3d->local.translate = expectedPos;
						obj3d->world.translate = expectedPos;
					}
					snappedOrigin = true;
				}
			}
			// v3 diagnostic (2026-12-10): tick-1/2 pre-update velocity. Launch-time
			// postVel reads 0 (velocity initializes in/after first UpdateImpl), and
			// flight direction is two-state (parallel vs engine-converged) — this log
			// shows where the divergence appears. preAng values are already degrees.
			if (a_outTick == 1 || a_outTick == 2) {
				static std::atomic<int> s_velPreLog{ 0 };
				if (s_velPreLog.fetch_add(1) < 120) {
					const float spdPre = preVel.Length();
					float       yawZPre = std::atan2(preVel.x, preVel.y) * (180.0f / std::numbers::pi_v<float>);
					if (yawZPre < 0.0f) {
						yawZPre += 360.0f;
					}
					const float pitchUpPre = (spdPre > 1.0f) ? std::asin(std::clamp(preVel.z / spdPre, -1.0f, 1.0f)) * (180.0f / std::numbers::pi_v<float>) : 0.0f;
					logger::info("[Ballistics:velPre] fid=0x{:08X} tick={} velYawZ={:.2f} velPitchUp={:.2f} spd={:.0f} preAng=({:.2f},{:.2f}) distMoved={:.1f} enforce={} tdm={}",
						a_proj->GetFormID(), static_cast<int>(a_outTick), yawZPre, pitchUpPre, spdPre, preAngX, preAngZ, preDist, a_outTraj.enforce, a_outTraj.tdmLocked);
				}
			}
			(void)snappedOrigin;
			return true;
		}

		void PostUpdateCheck(RE::Projectile* a_proj, const DesiredTrajectory& a_traj, std::uint8_t a_tick)
		{
			if (!a_proj) {
				return;
			}
			auto&      rt = a_proj->GetProjectileRuntimeData();
			const bool hasImpact = !rt.impacts.empty();

			// v3 diagnostic: post-update velocity at ticks 1-2 (after engine UpdateImpl
			// has initialized velocity) — compare with [Ballistics:velPre] same fid.
			if (a_tick == 1 || a_tick == 2) {
				static std::atomic<int> s_velPostLog{ 0 };
				if (s_velPostLog.fetch_add(1) < 120) {
					const RE::NiPoint3& pv = rt.linearVelocity;
					const float         spdPost = pv.Length();
					float               yawZPost = std::atan2(pv.x, pv.y) * (180.0f / std::numbers::pi_v<float>);
					if (yawZPost < 0.0f) {
						yawZPost += 360.0f;
					}
					const float pitchUpPost = (spdPost > 1.0f) ? std::asin(std::clamp(pv.z / spdPost, -1.0f, 1.0f)) * (180.0f / std::numbers::pi_v<float>) : 0.0f;
					logger::info("[Ballistics:velPost] fid=0x{:08X} tick={} velYawZ={:.2f} velPitchUp={:.2f} spd={:.0f} dataAng=({:.2f},{:.2f}) autoAimFlag={}",
						a_proj->GetFormID(), static_cast<int>(a_tick), yawZPost, pitchUpPost, spdPost,
						a_proj->data.angle.x * (180.0f / std::numbers::pi_v<float>), a_proj->data.angle.z * (180.0f / std::numbers::pi_v<float>),
						rt.flags.any(RE::Projectile::Flags::kAutoAim));
				}
			}

			if (hasImpact && a_traj.isPrimary) {
				bool doLog = false;
				{
					std::scoped_lock lk(g_trajMutex);
					auto             it = g_desiredTraj.find(a_proj->GetFormID());
					if (it != g_desiredTraj.end() && !it->second.loggedImpact) {
						g_desiredTraj.erase(it);  // consume on log: recycled FormIDs must not inherit this entry
						doLog = true;
					}
				}
				if (doLog) {
					RE::NiPoint3 impLoc = a_proj->GetPosition();
					RE::FormID   colId = 0;
					std::string  colName = "world";
					if (auto* imp = rt.impacts.front()) {
						impLoc = imp->desiredTargetLoc;
						if (auto ref = imp->collidee.get()) {
							colId = ref->GetFormID();
							if (const char* n = ref->GetName(); n && n[0]) {
								colName = n;
							}
						}
					}
					const float      errDist = (impLoc - a_traj.aimPoint).Length();
					const RE::FormID impFid = a_proj->GetFormID();
					// Screen projection deferred to a main-thread task: this hook runs on
					// BSJobs job threads, where touching WorldRootCamera races rendering.
					if (auto* tasks = SKSE::GetTaskInterface()) {
						tasks->AddTask([impFid, a_tick, impLoc, aimPoint = a_traj.aimPoint, errDist, colName, colId]() {
							float sx = -1.0f, sy = -1.0f, sz = -1.0f;
							ProjectWorldToScreen(impLoc, sx, sy, sz);
							logger::info("[Ballistics:imp] fid=0x{:08X} t={} impPos=({:.1f},{:.1f},{:.1f}) aimPt=({:.1f},{:.1f},{:.1f}) err={:.1f} impScr=({:.3f},{:.3f}) hit='{}'(0x{:08X})",
								impFid, a_tick,
								impLoc.x, impLoc.y, impLoc.z,
								aimPoint.x, aimPoint.y, aimPoint.z,
								errDist, sx, sy, colName, colId);
						});
					}
				}
			}
		}

		struct ArrowUpdateImplHook
		{
			static void Thunk(RE::Projectile* a_this, float a_delta)
			{
				DesiredTrajectory traj{};
				std::uint8_t      tick = 0;
				const bool        tracked = PreUpdateLock(a_this, traj, tick);
				func(a_this, a_delta);
				if (tracked) {
					PostUpdateCheck(a_this, traj, tick);
				}
			}
			static inline REL::Relocation<decltype(Thunk)> func;
		};

		struct MissileUpdateImplHook
		{
			static void Thunk(RE::Projectile* a_this, float a_delta)
			{
				DesiredTrajectory traj{};
				std::uint8_t      tick = 0;
				const bool        tracked = PreUpdateLock(a_this, traj, tick);
				func(a_this, a_delta);
				if (tracked) {
					PostUpdateCheck(a_this, traj, tick);
				}
			}
			static inline REL::Relocation<decltype(Thunk)> func;
		};

		// (ProcessImpacts probe structs removed 2026-12-09; see Install note.)

		RE::NiPoint3 ResolveMuzzleOrigin(RE::PlayerCharacter* a_pl, RE::TESObjectWEAP* a_weap,
			const RE::Projectile::LaunchData& a_data, bool a_isArrow)
		{
			if (a_data.origin.SqrLength() > 1.0f) {
				return a_data.origin;
			}
			if (a_isArrow && a_weap) {
				if (auto* root3d = a_pl->GetCurrent3D()) {
					if (auto* fireNode = a_weap->GetFireNode(root3d)) {
						return fireNode->world.translate;
					}
				}
			}
			if (!a_isArrow) {
				if (auto* caster = a_pl->GetMagicCaster(a_data.castingSource)) {
					if (auto* node = caster->GetMagicNode()) {
						return node->world.translate;
					}
				}
			}
			if (auto* proc = a_pl->GetActorRuntimeData().currentProcess) {
				if (auto* node = proc->GetMagicNode(a_pl->GetBiped2())) {
					return node->world.translate;
				}
			}
			RE::NiPoint3 pos = a_pl->GetPosition();
			pos.z += a_pl->IsSneaking() ? 75.0f : 115.0f;
			return pos;
		}

		// Deferred main-thread task payload so BSJobs::JobThread NEVER calls GetInventory, RemoveItem,
		// ShowHUDMessage, ShakeCamera, or nested Projectile::Launch (which deadlocks multi-barrel weapons).
		struct DeferredShotWork
		{
			RE::BGSProjectile*             bproj{ nullptr };
			RE::BGSProjectile*             bprojExtra{ nullptr };
			bool                           isArrow{ false };
			RE::TESAmmo*                   ammo{ nullptr };
			RE::TESObjectWEAP*             weap{ nullptr };
			RE::MagicItem*                 spell{ nullptr };
			RE::MagicSystem::CastingSource castSrc{ RE::MagicSystem::CastingSource::kOther };
			RE::EnchantmentItem*           ench{ nullptr };
			RE::AlchemyItem*               poison{ nullptr };
			std::int32_t                   area{ 0 };
			float                          power{ 1.0f };
			float                          scale{ 1.0f };
			RE::NiPoint3                   origin{};
			RE::NiPoint3                   aimPoint{};
			RE::NiPoint3                   dir{};
			bool                           zeroGrav{ true };
			bool                           tdmLocked{ false };
			bool                           crosshairAim{ true };
			bool                           isShotgun{ false };
			int                            pellets{ 1 };
			float                          spreadDeg{ 0.0f };
			float                          pelletScale{ 1.0f };
			int                            volleyNeed{ 0 };
			bool                           mismatched{ false };
			bool                           doShake{ false };
			bool                           isGS{ false };  // v5: gates pellet/volley advance-snap tracking
		};

		void DispatchDeferredShotWork(DeferredShotWork&& a_work)
		{
			if (auto* tasks = SKSE::GetTaskInterface()) {
				tasks->AddTask([w = std::move(a_work)]() {
					auto* pl = RE::PlayerCharacter::GetSingleton();
					if (!pl || pl->IsDead() || !w.bproj || !g_origLaunch) {
						return;
					}

					if (w.mismatched) {
						RE::SendHUDMessage::ShowHUDMessage("Wrong ammunition (-75% damage)");
					}
					if (w.doShake) {
						RE::ShakeCamera(0.11f, pl->GetPosition(), 0.08f);
					}

					auto spawnDir = [&](const RE::NiPoint3& a_dir, bool a_isPellet) {
						float ax = 0.0f, az = 0.0f;
						DirToSkyrimAngles(a_dir, ax, az);
						RE::Projectile::ProjectileRot angles{ std::clamp(ax, -1.55f, 1.55f), az };

						RE::BGSProjectile* useBproj = (a_isPellet && w.bprojExtra) ? w.bprojExtra : w.bproj;
						RE::Projectile::LaunchData ld;
						if (w.isArrow && w.ammo && w.weap) {
							ld = RE::Projectile::LaunchData(pl, w.origin, angles, w.ammo, w.weap);
							ld.enchantItem = w.ench;
							ld.poison = w.poison;
						} else if (w.spell) {
							ld = RE::Projectile::LaunchData(useBproj, pl, w.origin, angles);
							ld.spell = w.spell;
							ld.castingSource = w.castSrc;
							ld.area = w.area;
						} else {
							ld = RE::Projectile::LaunchData(useBproj, pl, w.origin, angles);
						}
						ld.projectileBase = useBproj;
						ld.origin = w.origin;
						ld.useOrigin = true;
						ld.autoAim = false;
						ld.deferInitialization = false;
						ld.power = w.power;
						ld.scale = w.scale;

						RE::ProjectileHandle handle{};
						g_spawningExtra = true;
						g_origLaunch(&handle, ld);
						g_spawningExtra = false;

						if (auto extraProj = handle.get()) {
							EraseDesiredTrajectory(extraProj->GetFormID());
							if (w.crosshairAim || extraProj->GetProjectileRuntimeData().linearVelocity.Length() <= 10.0f) {
								EnforceVelocity(extraProj.get(), ld.angleX, ld.angleZ, w.zeroGrav);
							}
							if (w.crosshairAim) {
								RecordDesiredTrajectory(extraProj->GetFormID(), w.origin, w.aimPoint, ld.angleX, ld.angleZ, w.zeroGrav, w.tdmLocked, true, false);
							} else if (w.isGS && w.zeroGrav) {
								// v5: track deferred pellets/volleys for tick1/2 advance snap.
								RecordDesiredTrajectory(extraProj->GetFormID(), w.origin, w.origin + a_dir * 1000.0f, ld.angleX, ld.angleZ, w.zeroGrav, w.tdmLocked, false, false, true);
							}
							const RE::FormID sid = extraProj->GetFormID();
							if (a_isPellet) {
								// pellet-scale registry removed (was write-only, never read)
								static std::atomic<int> s_pelletLog{ 0 };
								if (s_pelletLog.fetch_add(1) < 25) {
									logger::info("[Ballistics:pellet] fid=0x{:08X} origin=({:.1f},{:.1f},{:.1f}) ang=({:.2f},{:.2f})",
										sid, ld.origin.x, ld.origin.y, ld.origin.z,
										ld.angleX * (180.0f / std::numbers::pi_v<float>), ld.angleZ * (180.0f / std::numbers::pi_v<float>));
								}
							}
							if (w.mismatched) {
								// mismatch registry removed (was write-only, never read)
							}
						}
					};

					// Spread centre is always the captured primary direction (converged since
					// Phase 3 in OFF mode, raycast dir in ON mode). Re-deriving from GetAim*
					// at execution used a different vector than the native primary flew,
					// which sent 3P shotgun pellets diagonally (2026-12-10 finding).
					RE::NiPoint3 centerDir = w.dir;

					// Shotgun conical multi-pellet spread (primary barrel)
					if (w.isShotgun && w.pellets > 1) {
						for (int i = 1; i < w.pellets; ++i) {
							spawnDir(SampleConicalDirection(centerDir, w.spreadDeg), true);
						}
					}

					// Simultaneous multi-barrel volley (safe on main thread!)
					if (w.volleyNeed > 0 && w.isArrow && w.ammo) {
						RE::TESAmmo* ammo = w.ammo;
						const auto   inv = pl->GetInventory([ammo](const RE::TESBoundObject& a_obj) {
							return &a_obj == ammo;
						});
						std::int32_t carried = 0;
						if (auto it = inv.find(ammo); it != inv.end()) {
							carried = it->second.first;
						}
						const std::int32_t extra = std::min<std::int32_t>(w.volleyNeed, carried);
						if (extra > 0) {
							pl->RemoveItem(ammo, extra, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
							for (int b = 0; b < extra; ++b) {
								const RE::NiPoint3 barrelDir = SampleConicalDirection(centerDir, 0.4f);
								if (w.isShotgun) {
									for (int p = 0; p < w.pellets; ++p) {
										spawnDir(SampleConicalDirection(barrelDir, w.spreadDeg), true);
									}
								} else {
									spawnDir(barrelDir, false);
								}
							}
						}
					}
				});
			}
		}

		RE::ProjectileHandle* ProjectileLaunchThunk(RE::ProjectileHandle* a_result, RE::Projectile::LaunchData& a_data)
		{
			if (g_spawningExtra || !g_origLaunch) {
				return g_origLaunch ? g_origLaunch(a_result, a_data) : a_result;
			}

			Perks::EnsureMTSlot();  // catch late slot overwrites before this shot's impact application
			const auto& cfg = Settings::Get();
			const auto& f = Forms::Get();
			auto*       pl = RE::PlayerCharacter::GetSingleton();
			if (!f.loaded || !pl || a_data.shooter != pl) {
				return g_origLaunch(a_result, a_data);
			}

			RE::TESObjectWEAP* weap = a_data.weaponSource;
			if (!weap && a_data.spell) {
				const bool isLeft = (a_data.castingSource == RE::MagicSystem::CastingSource::kLeftHand);
				auto*      eq = pl->GetEquippedObject(isLeft);
				weap = eq ? eq->As<RE::TESObjectWEAP>() : nullptr;
				if (!weap) {
					eq = pl->GetEquippedObject(!isLeft);
					weap = eq ? eq->As<RE::TESObjectWEAP>() : nullptr;
				}
			}
			if (!weap) {
				return g_origLaunch(a_result, a_data);
			}
			const bool isGS = f.IsGunslingerGun(weap);
			if (!isGS && cfg.bCrosshairAimCorrection) {
				return g_origLaunch(a_result, a_data);  // ON-mode machinery is GS-only by design; OFF falls through for diagnostics
			}

			const int v4VolleyExtra = V4Weapons::OnProjectileLaunch(pl, weap, a_data);

			const bool isArrow = (a_data.ammoSource != nullptr) ||
				(a_data.projectileBase && a_data.projectileBase->data.types.any(RE::BGSProjectileData::Type::kArrow));

			const float        origXDeg = a_data.angleX * (180.0f / std::numbers::pi_v<float>);
			const float        origZDeg = a_data.angleZ * (180.0f / std::numbers::pi_v<float>);
			const bool         useOrigIn = a_data.useOrigin;
			const bool         autoAimIn = a_data.autoAim;
			const RE::NiPoint3 inOrigin = a_data.origin;
			RE::NiPoint3       origin = ResolveMuzzleOrigin(pl, weap, a_data, isArrow);
			RE::NiPoint3       playerChest = pl->GetPosition();
			playerChest.z += pl->IsSneaking() ? 68.0f : 98.0f;
			g_lastPulledOrigin = false;
			RE::NiPoint3       camFwd{};
			RE::NiPoint3       aimPoint{};
			RE::NiPoint3       dir{
				std::sin(a_data.angleZ) * std::cos(a_data.angleX),
				std::cos(a_data.angleZ) * std::cos(a_data.angleX),
				-std::sin(a_data.angleX)
			};
			float       hitDist = 0.0f;
			float       targetAngleX = a_data.angleX;
			float       targetAngleZ = a_data.angleZ;
			const float grav = a_data.projectileBase ? a_data.projectileBase->data.gravity : 0.0f;
			const bool  zeroGrav = (grav <= 0.0001f);
			bool        tdmLocked = false;

			if (cfg.bCrosshairAimCorrection) {
				bool gotAim = false;
				// 1. Honor True Directional Movement target lock directly (aim straight at locked torso
				//    instead of screen center, and yield tick >= 2 velocity to TDM ProjectileAimSupport).
				if (g_tdmApi && g_tdmApi->GetTargetLockState()) {
					if (auto tgtPtr = g_tdmApi->GetCurrentTarget().get(); tgtPtr && !tgtPtr->IsDead()) {
						auto* tgt = tgtPtr.get();
						aimPoint = ResolveTargetLockPoint(tgt);
						RE::NiPoint3 dummyCam{};
						Ballistics::GetCameraForward(pl, dummyCam, camFwd);
						g_lastCamPos = dummyCam;
						g_lastPickRef = tgt;
						g_lastPickLayer = static_cast<int>(RE::COL_LAYER::kBiped);

						// At point-blank range, the outstretched gun barrel can poke past or beside
						// the locked target's torso; pull spawn origin back to player chest so the
						// Havok sweep enters the enemy cleanly from the front.
						RE::NiPoint3 toTgt = aimPoint - playerChest;
						const float  toTgtLen = toTgt.Length();
						const RE::NiPoint3 toTgtDir = (toTgtLen > 1.0f) ? (toTgt / toTgtLen) : camFwd;
						const float  rawDist = (aimPoint - origin).Length();
						if (rawDist < 65.0f || (aimPoint - origin).Dot(toTgtDir) < 35.0f) {
							origin = playerChest + toTgtDir * std::min(10.0f, toTgtLen * 0.25f);
							g_lastPulledOrigin = true;
						}

						dir = aimPoint - origin;
						hitDist = dir.Length();
						if (hitDist > 1.0f) {
							dir /= hitDist;
						} else {
							dir = toTgtDir;
						}
						DirToSkyrimAngles(dir, targetAngleX, targetAngleZ);
						a_data.origin = origin;
						a_data.useOrigin = true;
						a_data.autoAim = false;
						a_data.deferInitialization = false;
						a_data.angleZ = targetAngleZ;
						a_data.angleX = targetAngleX;
						tdmLocked = true;
						gotAim = true;
					}
				}

				// 2. Free-aim crosshair raycast (live HUD crosshair pixel + solid-only Havok entity & layer filter)
				if (!gotAim && Ballistics::ComputeCrosshairAimPoint(pl, origin, aimPoint, &camFwd)) {
					const float rawDist = (aimPoint - origin).Length();
					const float aimAheadOfMuzzle = (aimPoint - origin).Dot(camFwd);
					const float aimAheadOfPlayer = (aimPoint - playerChest).Dot(camFwd);

					// At close range in 3P (or when the gun muzzle pokes past/beside a close enemy),
					// pull origin back to player's upper chest so shots fire cleanly into the target
					// instead of sideways or falling back to parallel camFwd.
					if ((g_lastPickRef != nullptr || rawDist < 120.0f) &&
						(aimAheadOfMuzzle < 45.0f || rawDist < 65.0f)) {
						origin = (aimAheadOfPlayer > 15.0f) ? (playerChest + camFwd * 10.0f) : playerChest;
						g_lastPulledOrigin = true;
					}

					dir = aimPoint - origin;
					hitDist = dir.Length();
					if (hitDist > 1.0f) {
						dir /= hitDist;
					} else {
						dir = camFwd;
					}
					if (hitDist < 8.0f || (g_lastPickRef == nullptr && dir.Dot(camFwd) < 0.50f)) {
						dir = camFwd;
					}
					DirToSkyrimAngles(dir, targetAngleX, targetAngleZ);

					a_data.origin = origin;
					a_data.useOrigin = true;
					a_data.autoAim = false;
					a_data.deferInitialization = false;
					a_data.angleZ = targetAngleZ;
					a_data.angleX = targetAngleX;
				}
			}

			// Phase-3 DLL convergence experiments (2026-12-10) reverted same day: v1 Unk_A0
			// adjusted pitch only (yaw delta 0.000deg live), v2 explicit ray convergence never
			// engaged for Arrow (GetFireNode null on our meshes). Vanilla aiming is pose-driven;
			// OFF mode is pass-through again. Pellet centre fix (captured dir) retained.
			//
			// v3 (2026-12-10, DLL audit addendum 20): v2's Arrow failure was a wrong-API bug,
			// NOT a mesh defect — TESObjectWEAP::GetFireNode searches for a "ProjectileNode"
			// (absent even in vanilla crossbow meshes/skeletons); the crossbow launch path
			// uses the RMagicNode (LaunchArrow parity: proc->GetMagicNode for crossbows).
			// Live Family B flight is two-state: parallel-to-aim vs engine-converged to a
			// near point (~360u ahead), overshooting at wall range. v3 converges explicitly
			// from the actual spawn origin (`origin`, already ResolveMuzzleOrigin-resolved:
			// native prefill / FireAutoRound origin / magic-node fallback) onto the crosshair
			// surface point, with autoAim=false (deferred-pellet precedent) so the engine does
			// not re-converge on top. GS Arrow primaries only, zero-gravity projectiles only,
			// Maw excluded; staff and vanilla weapons stay native. ON mode untouched.
			//
			// v4 (2026-12-10, live-test addendum 22): v3 centred impacts at the picked range
			// but tracers still spawned ~53u off-axis (latR-47/latU-24 aimed) and angled in
			// diagonally. Vanilla spawn is ON-ray (latR+0.4/latU-2.5, fwd~44) and its 1P gun
			// tip is likewise near-ray. In 1P only, project the spawn origin onto the aim ray
			// at the magic node's forward distance (vanilla-style on-ray spawn, straight
			// flight, residual convergence = pitchGap only). 3P keeps v3 convergence from
			// the magic node (diagonal-from-gun is vanilla-normal there).
			//
			// v5 (2026-12-10, live-test addendum 24): extend convergence to staff Missiles in
			// 3P only (3P staff velocity initializes pitched/yawed off data.angle — engine
			// 3P aim init; 1P staff is centred native and stays untouched). Arrow behaviour
			// unchanged from v4. The shotgun/pellet diagonal at ticks 1-2 was NOT direction:
			// velocity == convAng, but position carried the engine's unrotated +Y init
			// advance (+280u world-north, distMoved=280 at tick 1 on Dawnguard/Damascus,
			// 0.0 on clean Shadowmark shots) — handled by the snapFix in PreUpdateLock.
			const bool is1PNow = []() {
				auto* pcamNow = RE::PlayerCamera::GetSingleton();
				return pcamNow && pcamNow->IsInFirstPerson();
			}();
			const bool isStaffSpell = (!isArrow && a_data.spell && weap->IsStaff());
			if (!cfg.bCrosshairAimCorrection && isGS && zeroGrav && weap != f.weapAlchemistsMaw && (isArrow || (isStaffSpell && !is1PNow))) {
				RE::NiPoint3 convergeOrigin = origin;
				bool         projected = false;
				float        projFwd = -1.0f;
				if (isArrow && is1PNow) {
					RE::NiPoint3 camPosTmp{};
					RE::NiPoint3 camFwdTmp2{};
					if (Ballistics::GetCameraForward(pl, camPosTmp, camFwdTmp2)) {
						const RE::NiPoint3 aimDirTmp{
							std::sin(a_data.angleZ) * std::cos(a_data.angleX),
							std::cos(a_data.angleZ) * std::cos(a_data.angleX),
							-std::sin(a_data.angleX)
						};
						const float fwdAlongTmp = (convergeOrigin - camPosTmp).Dot(aimDirTmp);
						if (fwdAlongTmp > 10.0f) {
							convergeOrigin = camPosTmp + aimDirTmp * fwdAlongTmp;
							projected = true;
							projFwd = fwdAlongTmp;
						}
					}
				}
				RE::NiPoint3 targetPoint{};
				RE::NiPoint3 camFwdTmp{};
				bool         haveTarget = Ballistics::ComputeCrosshairAimPoint(pl, convergeOrigin, targetPoint, &camFwdTmp);
				if (!haveTarget) {
					RE::NiPoint3 camPosTmp{};
					if (Ballistics::GetCameraForward(pl, camPosTmp, camFwdTmp)) {
						targetPoint = camPosTmp + camFwdTmp * 2000.0f;
						haveTarget = true;
					}
				}
				RE::NiPoint3 toTarget = targetPoint - convergeOrigin;
				const float  toTargetDist = toTarget.Length();
				// Skip point-blank/behind-muzzle targets: keep the native launch untouched there.
				if (haveTarget && toTargetDist > 20.0f && toTarget.Dot(camFwdTmp) > 0.0f) {
					toTarget /= toTargetDist;
					float convX = 0.0f, convZ = 0.0f;
					DirToSkyrimAngles(toTarget, convX, convZ);
					a_data.origin = convergeOrigin;
					a_data.useOrigin = true;
					a_data.autoAim = false;
					a_data.deferInitialization = false;
					a_data.angleX = convX;
					a_data.angleZ = convZ;
					targetAngleX = convX;
					targetAngleZ = convZ;
					dir = toTarget;
					static std::atomic<int> s_v5Log{ 0 };
					if (s_v5Log.fetch_add(1) < 120) {
						float magicDelta = -1.0f;
						if (auto* procNow = pl->GetActorRuntimeData().currentProcess) {
							if (auto* mnode = procNow->GetMagicNode(pl->GetBiped2())) {
								magicDelta = (mnode->world.translate - convergeOrigin).Length();
							}
						}
						logger::info("[Ballistics:v5] weap=0x{:08X} '{}' projected={} projFwd={:.1f} origin=({:.1f},{:.1f},{:.1f}) magicDelta={:.1f} origAng=({:.2f},{:.2f}) convAng=({:.2f},{:.2f}) tgtDist={:.0f}",
							weap->GetFormID(), weap->GetName(), projected, projFwd, convergeOrigin.x, convergeOrigin.y, convergeOrigin.z, magicDelta,
							origXDeg, origZDeg,
							convX * (180.0f / std::numbers::pi_v<float>), convZ * (180.0f / std::numbers::pi_v<float>), toTargetDist);
					}
				}
			}
			const bool isAlchStream = (weap == f.weapAlchemistsMaw);
			if (isAlchStream && a_data.power < 0.5f) {
				a_data.power = 1.0f;
			}

			RE::ProjectileHandle* res = g_origLaunch(a_result, a_data);
			auto                  spawned = res ? res->get() : nullptr;
			if (!spawned) {
				return res;
			}

			EraseDesiredTrajectory(spawned->GetFormID());  // drop any stale entry recycled onto this FormID before recording ours
			const auto  postLaunchPos = spawned->GetPosition();
			const auto  postLaunchVel = spawned->GetProjectileRuntimeData().linearVelocity;
			const float postLaunchAngX = spawned->data.angle.x * (180.0f / std::numbers::pi_v<float>);
			const float postLaunchAngZ = spawned->data.angle.z * (180.0f / std::numbers::pi_v<float>);

			bool logShot = false;
			{
				std::scoped_lock lk(g_trajMutex);
				if (tdmLocked) {
					if (g_tdmLogCount < 10) {
						++g_tdmLogCount;
						logShot = true;
					}
				} else {
					if (g_freeLogCount < 120) {
						++g_freeLogCount;
						logShot = true;
					}
				}
			}

			if (cfg.bCrosshairAimCorrection) {
				EnforceVelocity(spawned.get(), targetAngleX, targetAngleZ, zeroGrav);
				RecordDesiredTrajectory(spawned->GetFormID(), origin, aimPoint, targetAngleX, targetAngleZ, zeroGrav, tdmLocked, true, logShot);
			} else {
				// Native Skyrim / SmoothCam / TDM aiming: do NOT override primary shot velocity or angles!
				// Read the engine's actual launched position & direction so extra shotgun pellets / volleys
				// spread around the exact native shot trajectory.
				if (postLaunchPos.SqrLength() > 1.0f) {
					origin = postLaunchPos;
				}
				targetAngleX = spawned->data.angle.x;
				targetAngleZ = spawned->data.angle.z;
				dir = {
					std::sin(targetAngleZ) * std::cos(targetAngleX),
					std::cos(targetAngleZ) * std::cos(targetAngleX),
					-std::sin(targetAngleX)
				};
				// v5: record GS zero-grav primaries unconditionally (snap-fix coverage must
				// not stop at the 120-shot diagnostic cap); imp-logging stays capped via
				// isPrimary=logShot (PostUpdateCheck only logs/consumes primaries).
				if (logShot || (isGS && zeroGrav)) {
					RecordDesiredTrajectory(spawned->GetFormID(), origin, origin + dir * 1000.0f, targetAngleX, targetAngleZ, zeroGrav, false, false, logShot, isGS && zeroGrav);
				}
			}

			bool mismatched = false;
			if (cfg.bAmmoMismatchPenalty && isArrow && a_data.ammoSource) {
				if (!f.IsAmmoValidForWeapon(weap, a_data.ammoSource)) {
					mismatched = true;
					// mismatch registry removed (was write-only, never read)
				}
			}

			const bool isShotgun = cfg.bEnablePelletSpread && f.IsShotgunWeapon(weap);
			int        pellets = 1;
			float      spreadDeg = 0.0f;
			float      pelletScale = 1.0f;
			if (isShotgun) {
				std::tie(pellets, spreadDeg) = Ballistics::GetShotgunPelletParams(weap);
				pelletScale = cfg.fPelletDamageTotalMult / static_cast<float>(pellets);
				// pellet-scale registry removed (was write-only, never read)
			} else if (isAlchStream) {
				// Alchemist's Maw: single gravity-arcing glob per shot since the 2026-12-10
				// rate cut (was 3 tight-cone globs per 0.10s burst = 30 projectiles/s, which
				// correlated with the heap-corruption crashes and was grossly overpowered;
				// interval is now 0.33s, so ~3 projectiles/s and no deferred extra globs).
				pellets = 1;
			}

			const int  volleyNeed = ((isGS && cfg.bMultiBarrelVolley && isArrow && a_data.ammoSource) ? GetVolleyExtraCount(weap, f) : 0) + v4VolleyExtra;
			const bool doShake = (isGS && isArrow && weap != f.weapHeadhunter && !isAlchStream);
			const bool spawnSpread = (isShotgun || isAlchStream) && (pellets > 1);

			if (spawnSpread || volleyNeed > 0 || mismatched || doShake) {
				DeferredShotWork work;
				work.bproj = a_data.projectileBase;
				if (isAlchStream) {
					// Single glob per shot since the 2026-12-10 rate cut, so no-pool extras
					// are never spawned now; kept for the mismatched-ammo deferred path.
					// Ground pools were removed entirely earlier the same day; impact DoT
					// is applied in V4Weapons::OnWeaponHit instead.
					const int mawMode = V4Weapons::GetAlchemistMode();
					work.bprojExtra = (mawMode == 1) ? f.projAlchFrostNoPool : ((mawMode == 2) ? f.projAlchPoisonNoPool : f.projAlchFlameNoPool);
				}
				work.isArrow = isArrow;
				work.ammo = a_data.ammoSource;
				work.weap = weap;
				work.spell = a_data.spell;
				work.castSrc = a_data.castingSource;
				work.ench = a_data.enchantItem;
				work.poison = a_data.poison;
				work.area = a_data.area;
				work.power = (a_data.power > 0.01f) ? a_data.power : 1.0f;
				work.scale = (a_data.scale > 0.01f) ? a_data.scale : 1.0f;
				work.origin = origin;
				work.aimPoint = aimPoint;
				work.dir = dir;
				work.zeroGrav = zeroGrav;
				work.tdmLocked = tdmLocked;
				work.crosshairAim = cfg.bCrosshairAimCorrection;
				work.isShotgun = spawnSpread;
				work.pellets = pellets;
				work.spreadDeg = spreadDeg;
				work.pelletScale = pelletScale;
				work.volleyNeed = volleyNeed;
				work.mismatched = mismatched;
				work.doShake = doShake;
				work.isGS = isGS;
				DispatchDeferredShotWork(std::move(work));
			}

			// (camera probing for diagnostics deferred to a main-thread task below)
			if (logShot) {
				auto*       pcam = RE::PlayerCamera::GetSingleton();
				// wcam removed: job-thread camera reads deferred to main-thread task
				const bool  is1P = pcam && pcam->IsInFirstPerson();
				const float plYawDeg = pl->GetAngleZ() * (180.0f / std::numbers::pi_v<float>);
				// aim screen projection deferred to main-thread task
				// (ProjectWorldToScreen deferred)

				// relRFU camera-frame offsets removed (job-thread camera reads deferred)

				std::string pickName = "none";
				RE::FormID  pickId = 0;
				if (g_lastPickRef) {
					pickId = g_lastPickRef->GetFormID();
					if (const char* n = g_lastPickRef->GetName(); n && n[0]) {
						pickName = n;
					}
				}
				// screen/camera reads removed here (deferred to main-thread task)

				logger::info("[Ballistics:launch] fid=0x{:08X} weap='{}' 1P={} arrow={} useOrigIn={} autoAimIn={} plYaw={:.1f} origAng=({:.1f},{:.1f}) wantAng=({:.1f},{:.1f}) postAng=({:.1f},{:.1f})",
					spawned->GetFormID(), weap->GetName(), is1P, isArrow, useOrigIn, autoAimIn, plYawDeg,
					origXDeg, origZDeg,
					targetAngleX * (180.0f / std::numbers::pi_v<float>), targetAngleZ * (180.0f / std::numbers::pi_v<float>),
					postLaunchAngX, postLaunchAngZ);
				logger::info("[Ballistics:geom] fid=0x{:08X} inOrig=({:.1f},{:.1f},{:.1f}) spawnPos=({:.1f},{:.1f},{:.1f}) pull={} aimPt=({:.1f},{:.1f},{:.1f}) hitDist={:.0f} pick='{}'(0x{:08X},L={}) tdmLock={} postVel=({:.0f},{:.0f},{:.0f})",
					spawned->GetFormID(),
					inOrigin.x, inOrigin.y, inOrigin.z,
					postLaunchPos.x, postLaunchPos.y, postLaunchPos.z,
					g_lastPulledOrigin,
					aimPoint.x, aimPoint.y, aimPoint.z,
					hitDist, pickName, pickId, g_lastPickLayer, tdmLocked,
					postLaunchVel.x, postLaunchVel.y, postLaunchVel.z);
				// Camera diagnostics deferred to a main-thread task: this thunk can run
				// on BSJobs job threads, where WindowPointToRay / camera reads race rendering.
				if (auto* tasks = SKSE::GetTaskInterface()) {
					const RE::FormID diagFid = spawned->GetFormID();
					const RE::NiPoint3 diagSpawnPos = postLaunchPos;
					const float diagPostAngX = postLaunchAngX;
					const bool diagCrosshair = cfg.bCrosshairAimCorrection;
					tasks->AddTask([diagFid, diagSpawnPos, diagPostAngX, diagCrosshair]() {
						auto* pl2 = RE::PlayerCharacter::GetSingleton();
						if (!pl2) {
							return;
						}
						auto* pcam2 = RE::PlayerCamera::GetSingleton();
						const bool is1P2 = pcam2 && pcam2->IsInFirstPerson();
						RE::NiPoint3 camPos2{}, camFwd2{};
						if (!Ballistics::GetCameraForward(pl2, camPos2, camFwd2)) {
							return;
						}
						const RE::NiPoint3 relCam = diagSpawnPos - camPos2;
						const float fwdAlong = relCam.Dot(camFwd2);
						const RE::NiPoint3 latVec = relCam - camFwd2 * fwdAlong;
						const float latOff = latVec.Length();
						// Signed lateral/vertical spawn offset (2026-12-10 diagnostic): latOff alone
						// is unsigned and hid left-vs-right spawn flips between shots.
						RE::NiPoint3 camRight = camFwd2.Cross(RE::NiPoint3{ 0.0f, 0.0f, 1.0f });
						if (camRight.Length() > 0.01f) {
							camRight.Unitize();
						} else {
							camRight = { 1.0f, 0.0f, 0.0f };
						}
						const RE::NiPoint3 camUp = camRight.Cross(camFwd2);
						const float latR = latVec.Dot(camRight);
						const float latU = latVec.Dot(camUp);
						// Weapon-node bore direction at task time (diagnostic): separates
						// bore-aligned travel from aim-angle travel on native launches.
						float boreYaw = 0.0f, borePitch = 0.0f;
						bool  haveBore = false;
						RE::NiPoint3 boreVec{};
						if (auto* proc = pl2->GetActorRuntimeData().currentProcess) {
							if (auto* wnode = proc->GetWeaponNode(pl2->GetBiped2())) {
								const RE::NiPoint3 boreDir = wnode->world.rotate.GetVectorY();
								if (boreDir.Length() > 0.5f) {
									boreYaw = std::atan2(-boreDir.x, boreDir.y) * (180.0f / std::numbers::pi_v<float>);
									borePitch = std::asin(std::clamp(boreDir.z, -1.0f, 1.0f)) * (180.0f / std::numbers::pi_v<float>);
									boreVec = boreDir;
									haveBore = true;
								}
							}
						}
						const float camPitchDeg = std::asin(std::clamp(camFwd2.z, -1.0f, 1.0f)) * (180.0f / std::numbers::pi_v<float>);
						const float postPitchUpDeg = -diagPostAngX;  // angle.x is down-positive; camPitch is up-positive
						const bool tdmLockedNow = g_tdmApi && g_tdmApi->GetTargetLockState();
						logger::info("[Ballistics:aimdiag] fid=0x{:08X} 1P={} crosshairCfg={} tdmLockNow={} postAngX={:.1f} postPitchUp={:.1f} camPitch={:.1f} pitchGap={:.1f} latOff={:.1f} fwdAlong={:.1f} latR={:.1f} latU={:.1f} boreYP=({:.1f},{:.1f}) haveBore={} boreVec=({:.3f},{:.3f},{:.3f})",
							diagFid, is1P2, diagCrosshair, tdmLockedNow, diagPostAngX, postPitchUpDeg, camPitchDeg, postPitchUpDeg - camPitchDeg, latOff, fwdAlong, latR, latU, boreYaw, borePitch, haveBore, boreVec.x, boreVec.y, boreVec.z);
					});
				}
			}

			return res;
		}

		class EquipEventSink final : public RE::BSTEventSink<RE::TESEquipEvent>
		{
		public:
			static EquipEventSink* GetSingleton()
			{
				static EquipEventSink instance;
				return &instance;
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* a_event, RE::BSTEventSource<RE::TESEquipEvent>*) override
			{
				if (!a_event || !a_event->equipped) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const auto& cfg = Settings::Get();
				const auto& f = Forms::Get();
				if (!cfg.bAutoEquipValidAmmo || !f.loaded) {
					return RE::BSEventNotifyControl::kContinue;
				}
				auto* pl = RE::PlayerCharacter::GetSingleton();
				if (!pl || a_event->actor.get() != pl) {
					return RE::BSEventNotifyControl::kContinue;
				}
				auto* weap = RE::TESForm::LookupByID<RE::TESObjectWEAP>(a_event->baseObject);
				if (!weap || !weap->IsCrossbow() || !f.IsGunslingerGun(weap)) {
					return RE::BSEventNotifyControl::kContinue;
				}

				const auto* curAmmo = pl->GetCurrentAmmo();
				if (curAmmo && f.IsAmmoValidForWeapon(weap, curAmmo)) {
					return RE::BSEventNotifyControl::kContinue;
				}

				const auto inv = pl->GetInventory([&](const RE::TESBoundObject& a_obj) {
					return a_obj.GetFormType() == RE::FormType::Ammo;
				});
				for (const auto& [obj, data] : inv) {
					if (data.first <= 0) continue;
					auto* ammo = obj->As<RE::TESAmmo>();
					if (ammo && f.IsAmmoValidForWeapon(weap, ammo)) {
						RE::ActorEquipManager::GetSingleton()->EquipObject(pl, ammo);
						break;
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	void Ballistics::Install()
	{
		if (MH_Initialize() != MH_OK && MH_Initialize() != MH_ERROR_ALREADY_INITIALIZED) {
			logger::error("Failed to initialize MinHook for Ballistics.");
			return;
		}

		REL::Relocation<std::uintptr_t> launchTarget{ RELOCATION_ID(42928, 44108) };
		void*                           targetPtr = reinterpret_cast<void*>(launchTarget.address());
		const MH_STATUS                 stCreate = MH_CreateHook(targetPtr, reinterpret_cast<void*>(&ProjectileLaunchThunk), reinterpret_cast<void**>(&g_origLaunch));
		const MH_STATUS                 stEnable = (stCreate == MH_OK) ? MH_EnableHook(targetPtr) : stCreate;
		if (stCreate != MH_OK || stEnable != MH_OK) {
			logger::error("Failed to hook Projectile::Launch at 0x{:X} (create={}, enable={}).",
				launchTarget.address(), static_cast<int>(stCreate), static_cast<int>(stEnable));
		} else {
			logger::info("Installed Ballistics MinHook on Projectile::Launch (0x{:X}).", launchTarget.address());
		}

		const std::size_t               updateImplSlot = REL::Module::IsVR() ? 0xAC : 0xAB;
		REL::Relocation<std::uintptr_t> arrowVT{ RE::VTABLE_ArrowProjectile[0] };
		ArrowUpdateImplHook::func = arrowVT.write_vfunc(updateImplSlot, ArrowUpdateImplHook::Thunk);
		REL::Relocation<std::uintptr_t> missileVT{ RE::VTABLE_MissileProjectile[0] };
		MissileUpdateImplHook::func = missileVT.write_vfunc(updateImplSlot, MissileUpdateImplHook::Thunk);

		// ProcessImpacts probes removed 2026-12-09: thread data captured (job-thread
		// pool, called every tick per projectile); passthrough risk not worth keeping.

		if (auto* holder = RE::ScriptEventSourceHolder::GetSingleton()) {
			holder->AddEventSink(EquipEventSink::GetSingleton());
		}

		g_tdmApi = reinterpret_cast<TDM_API::IVTDM1*>(TDM_API::RequestPluginAPI(TDM_API::InterfaceVersion::V1));
		if (g_tdmApi) {
			logger::info("Connected to True Directional Movement API (Target Lock aiming enabled).");
		}
	}

	void Ballistics::ResetState()
	{
		std::scoped_lock lk(g_trajMutex);
		g_desiredTraj.clear();
		g_tdmLogCount = 0;
		g_freeLogCount = 0;
		g_crosshairNormX.store(0.5f, std::memory_order_relaxed);
		g_crosshairNormY.store(0.5f, std::memory_order_relaxed);
	}

	void Ballistics::UpdateCrosshairScreenPos(RE::PlayerCharacter* a_player)
	{
		float nx = 0.5f;
		float ny = 0.5f;

		auto*      pcam = RE::PlayerCamera::GetSingleton();
		const bool is1P = !pcam || pcam->IsInFirstPerson();
		if (a_player && !is1P) {
			if (auto* ui = RE::UI::GetSingleton()) {
				if (auto hud = ui->GetMenu<RE::HUDMenu>(RE::HUDMenu::MENU_NAME); hud && hud->uiMovie) {
					RE::GFxValue vx;
					RE::GFxValue vy;
					if (hud->uiMovie->GetVariable(&vx, "_root.HUDMovieBaseInstance.CrosshairInstance._x") &&
						hud->uiMovie->GetVariable(&vy, "_root.HUDMovieBaseInstance.CrosshairInstance._y") &&
						vx.IsNumber() && vy.IsNumber()) {
						const auto  rect = hud->uiMovie->GetVisibleFrameRect();
						const float rw = rect.right - rect.left;
						const float rh = rect.bottom - rect.top;
						if (rw > 1.0f && rh > 1.0f) {
							const float x = static_cast<float>(vx.GetNumber());
							const float y = static_cast<float>(vy.GetNumber());
							g_crosshairRawX.store(x, std::memory_order_relaxed);
							g_crosshairRawY.store(y, std::memory_order_relaxed);
							g_crosshairRectL.store(rect.left, std::memory_order_relaxed);
							g_crosshairRectT.store(rect.top, std::memory_order_relaxed);
							g_crosshairRectR.store(rect.right, std::memory_order_relaxed);
							g_crosshairRectB.store(rect.bottom, std::memory_order_relaxed);
							if (x >= rect.left && x <= rect.right && y >= rect.top && y <= rect.bottom) {
								nx = std::clamp((x - rect.left) / rw, 0.05f, 0.95f);
								ny = std::clamp((y - rect.top) / rh, 0.05f, 0.95f);
							}
						}
					}
				}
			}
		}

		g_crosshairNormX.store(nx, std::memory_order_relaxed);
		g_crosshairNormY.store(ny, std::memory_order_relaxed);
	}

	std::pair<int, float> Ballistics::GetShotgunPelletParams(const RE::TESObjectWEAP* a_weap)
	{
		const auto& f = Forms::Get();
		const auto& cfg = Settings::Get();
		// Bal's Dominator (4-barrel volley: 2 shells x 7 pellets = 14 pellets total, largest in mod)
		if (a_weap == f.weapDominator || (f.kwDOM && a_weap && a_weap->HasKeyword(f.kwDOM))) {
			return { 7, 3.8f };
		}
		// Four Bore Blunderbuss (double-barrel volley: 2 barrels x 5 pellets = 10 pellets total, wide scatter)
		if (a_weap == f.weapFourBore || (f.kwFB && a_weap && a_weap->HasKeyword(f.kwFB))) {
			return { 5, 4.2f };
		}
		// Heavy Blunderbusses (single barrel, wide 8-pellet scatter)
		if (a_weap == f.weapCommonBlunderbuss || a_weap == f.weapHunterBlunderbuss || a_weap == f.weapReaverBlunderbuss) {
			return { cfg.iHeavyPellets, 4.2f };
		}
		// Devil Ranger (double-barrel staff shotgun: 8 pellets in one pull)
		if (a_weap == f.weapDevilRanger) {
			return { cfg.iHeavyPellets, 3.6f };
		}
		// Rapid-fire shotguns (Starkwedder, The Ghoul): 5 pellets
		if (a_weap == f.weapStarkwedder || a_weap == f.weapGhoul) {
			return { cfg.iRapidPellets, 3.4f };
		}
		// Compact 1H / cane shotguns (Damascus Shotgun, Lawman's Cane): 6 pellets
		if (a_weap == f.weapDamascusShotgun || a_weap == f.weapLawmansCane) {
			return { cfg.iStandardPellets, cfg.fStandardSpreadDeg };
		}
		// Chainbound (tight 8-pellet flechette choke)
		if (a_weap == f.weapChainbound) {
			return { cfg.iHeavyPellets, 2.8f };
		}
		// Forsworn Bone-Lock Blunderbuss (wide 8-pellet primitive spread)
		if (a_weap == f.weapForswornBlunderbuss) {
			return { cfg.iHeavyPellets, 5.4f };
		}
		// Orcish Coach Gun (7 heavy stagger pellets, medium-wide)
		if (a_weap == f.weapOrcishCoachGun) {
			return { cfg.iStandardPellets + 1, 4.4f };
		}
		// Dawnguard Silver-Bore Shotgun (7 crisp vampire-hunter pellets)
		if (a_weap == f.weapDawnguardShotgun) {
			return { cfg.iStandardPellets + 1, 3.6f };
		}
		// Standard / unique hunting & combat shotguns (Adjudicator, Qahnaarin, Winter's Woe, Karris, Dra'an, Clot-Burst): 7 tight pellets
		return { cfg.iStandardPellets + 1, 3.0f };
	}

	bool Ballistics::GetCameraForward(RE::PlayerCharacter* a_player, RE::NiPoint3& a_outCamPos, RE::NiPoint3& a_outCamFwd)
	{
		if (!a_player) {
			return false;
		}
		auto norm = [](RE::NiPoint3 v) -> RE::NiPoint3 {
			const float l = v.Length();
			return (l > 0.0001f) ? (v / l) : RE::NiPoint3{};
		};

		// Prefer NiCamera::WindowPointToRay at the live HUD crosshair screen pixel:
		// matches centered crosshairs in 1P/vanilla AND SmoothCam's dynamically moved
		// Scaleform HUD crosshair (_root.HUDMovieBaseInstance.CrosshairInstance) in 3P.
		if (auto* worldCam = RE::Main::WorldRootCamera()) {
			const auto screen = RE::BSGraphics::Renderer::GetScreenSize();
			if (screen.width > 0 && screen.height > 0) {
				auto*      pcam = RE::PlayerCamera::GetSingleton();
				const bool is1P = pcam && pcam->IsInFirstPerson();
				const float nx = is1P ? 0.5f : g_crosshairNormX.load(std::memory_order_relaxed);
				const float ny = is1P ? 0.5f : g_crosshairNormY.load(std::memory_order_relaxed);

				// One-time self-check of WindowPointToRay's Y-axis origin (0=top vs 0=bottom)
				// so Scaleform Y (always 0=top) can never be inverted.
				int yMode = g_rayYMode.load(std::memory_order_relaxed);
				if (yMode == 0) {
					RE::NiPoint3 cOrig{}, cDir{}, qOrig{}, qDir{};
					if (worldCam->WindowPointToRay(
							static_cast<std::int32_t>(screen.width / 2),
							static_cast<std::int32_t>(screen.height / 2),
							cOrig, cDir,
							static_cast<float>(screen.width),
							static_cast<float>(screen.height)) &&
						worldCam->WindowPointToRay(
							static_cast<std::int32_t>(screen.width / 2),
							static_cast<std::int32_t>(screen.height / 4),
							qOrig, qDir,
							static_cast<float>(screen.width),
							static_cast<float>(screen.height))) {
						cDir = norm(cDir);
						qDir = norm(qDir);
						if (cDir.Length() > 0.5f && qDir.Length() > 0.5f && std::abs(cDir.z) < 0.92f) {
							RE::NiPoint3 camRight = cDir.Cross(RE::NiPoint3{ 0.0f, 0.0f, 1.0f });
							camRight.Unitize();
							RE::NiPoint3 camUp = camRight.Cross(cDir);
							camUp.Unitize();
							const float dotUp = (qDir - cDir).Dot(camUp);
							if (std::abs(dotUp) > 0.005f) {
								yMode = (dotUp > 0.0f) ? 1 : -1;
								g_rayYMode.store(yMode, std::memory_order_relaxed);
							}
						}
					}
				}

				const float        rayNormY = (yMode < 0) ? (1.0f - ny) : ny;
				const std::int32_t px = std::clamp(static_cast<std::int32_t>(std::lround(nx * static_cast<float>(screen.width))), 1, static_cast<std::int32_t>(screen.width) - 2);
				const std::int32_t py = std::clamp(static_cast<std::int32_t>(std::lround(rayNormY * static_cast<float>(screen.height))), 1, static_cast<std::int32_t>(screen.height) - 2);
				RE::NiPoint3       rayOrigin{};
				RE::NiPoint3       rayDir{};
				if (worldCam->WindowPointToRay(
						px, py,
						rayOrigin, rayDir,
						static_cast<float>(screen.width),
						static_cast<float>(screen.height))) {
					rayDir = norm(rayDir);
					if (rayDir.Length() > 0.5f) {
						a_outCamPos = rayOrigin;
						a_outCamFwd = rayDir;
						return true;
					}
				}
			}
		}

		auto* pcam = RE::PlayerCamera::GetSingleton();
		auto* worldCam = RE::Main::WorldRootCamera();
		if (pcam && pcam->cameraRoot) {
			a_outCamPos = worldCam ? worldCam->world.translate : pcam->cameraRoot->world.translate;
			const RE::NiPoint3 rootY = norm(pcam->cameraRoot->world.rotate.GetVectorY());
			if (rootY.Length() > 0.5f) {
				a_outCamFwd = rootY;
				return true;
			}
		}

		const float heading = a_player->GetAimHeading();
		const float pitch = a_player->GetAimAngle();
		a_outCamPos = worldCam ? worldCam->world.translate : a_player->GetPosition();
		a_outCamFwd = {
			std::sin(heading) * std::cos(pitch),
			std::cos(heading) * std::cos(pitch),
			-std::sin(pitch)
		};
		return true;
	}

	bool Ballistics::ComputeCrosshairAimPoint(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_muzzleOrigin, RE::NiPoint3& a_outPoint, RE::NiPoint3* a_outCamFwd)
	{
		if (!a_player) {
			return false;
		}
		auto* cell = a_player->GetParentCell();
		auto* bhkWorld = cell ? cell->GetbhkWorld() : nullptr;
		if (!bhkWorld) {
			return false;
		}

		RE::NiPoint3 camPos{};
		RE::NiPoint3 camFwd{};
		if (!GetCameraForward(a_player, camPos, camFwd)) {
			return false;
		}
		g_lastCamPos = camPos;
		g_lastPickRef = nullptr;
		g_lastPickLayer = -1;

		if (a_outCamFwd) {
			*a_outCamFwd = camFwd;
		}

		auto*           pcam = RE::PlayerCamera::GetSingleton();
		const bool      is1P = pcam && pcam->IsInFirstPerson();
		RE::NiPoint3    playerChest = a_player->GetPosition();
		playerChest.z += a_player->IsSneaking() ? 68.0f : 98.0f;
		const float     playerAlong = (playerChest - camPos).Dot(camFwd);
		// Start right at the player's torso plane in 3P (NOT past the outstretched gun muzzle!)
		// so close-range enemies directly in front of the player are never skipped.
		float           startOffset = is1P ? 15.0f : std::max(playerAlong + 5.0f, 20.0f);
		constexpr float kMaxRange = 20000.0f;
		const float     worldScale = RE::bhkWorld::GetWorldScale();
		(void)a_muzzleOrigin;

		RE::CFilter filter;
		a_player->GetCollisionFilterInfo(filter);
		filter.SetCollisionLayer(RE::COL_LAYER::kProjectile);

		// Living-actor kCharController fallback: if the ray enters a living enemy's body cylinder
		// and then leaks through a kBiped bone gap to distant background geometry (>70u behind),
		// lock onto the enemy instead of shifting the shot 40-55u sideways into the background.
		RE::Actor*   fallbackCCActor = nullptr;
		RE::NiPoint3 fallbackCCHit{};
		float        fallbackCCAlong = 0.0f;

		auto resolveFallbackCCPoint = [&]() -> RE::NiPoint3 {
			const RE::NiPoint3 torso = ResolveTargetLockPoint(fallbackCCActor);
			const RE::NiPoint3 basePos = fallbackCCActor->GetPosition();
			const RE::NiPoint3 eyePos = fallbackCCActor->GetLookingAtLocation();
			const float        minZ = basePos.z + 15.0f;
			const float        maxZ = std::max(minZ + 10.0f, eyePos.z + 8.0f);
			return {
				fallbackCCHit.x * 0.40f + torso.x * 0.60f,
				fallbackCCHit.y * 0.40f + torso.y * 0.60f,
				std::clamp(fallbackCCHit.z, minZ, maxZ)
			};
		};

		for (int attempt = 0; attempt < 16; ++attempt) {
			if (startOffset >= kMaxRange - 50.0f) {
				break;
			}
			const RE::NiPoint3 startPos = camPos + camFwd * startOffset;
			const RE::NiPoint3 endPos = camPos + camFwd * kMaxRange;

			RE::bhkPickData pickData;
			pickData.rayInput.from = startPos * worldScale;
			pickData.rayInput.to = endPos * worldScale;
			pickData.rayInput.filterInfo = filter;
			pickData.rayInput.enableShapeCollectionFilter = true;

			bool hit = false;
			{
				RE::BSReadLockGuard lock(bhkWorld->worldLock);
				hit = bhkWorld->PickObject(pickData) && pickData.rayOutput.HasHit();
			}
			if (!hit) {
				if (fallbackCCActor) {
					g_lastPickRef = fallbackCCActor;
					g_lastPickLayer = static_cast<int>(RE::COL_LAYER::kCharController);
					a_outPoint = resolveFallbackCCPoint();
					return true;
				}
				a_outPoint = endPos;
				return true;
			}

			const RE::NiPoint3       hitPoint = startPos + (endPos - startPos) * pickData.rayOutput.hitFraction;
			const float              hitAlong = (hitPoint - camPos).Dot(camFwd);
			const RE::hkpCollidable* col = pickData.rayOutput.rootCollidable;
			RE::TESObjectREFR*       hitRef = col ? RE::TESHavokUtilities::FindCollidableRef(*col) : nullptr;

			if (!IsSolidAimHit(col, hitRef, a_player)) {
				// Record living non-player kCharController (Layer 30) as a bone-gap fallback, then
				// step a few units deeper to prefer an exact kBiped bone hit (head/chest) if present.
				if (!fallbackCCActor && col && hitRef && hitRef != a_player &&
					col->broadPhaseHandle.type == static_cast<std::int8_t>(RE::hkpWorldObject::BroadPhaseType::kEntity) &&
					col->GetCollisionLayer() == RE::COL_LAYER::kCharController) {
					if (auto* act = hitRef->As<RE::Actor>(); act && !act->IsDead()) {
						RE::NiPointer<RE::Actor> mount;
						const bool               isMount = a_player->GetMount(mount) && mount.get() == act;
						if (!isMount) {
							fallbackCCActor = act;
							fallbackCCHit = hitPoint;
							fallbackCCAlong = hitAlong;
						}
					}
				}
				startOffset = std::max(startOffset + 4.0f, hitAlong + (hitRef == a_player ? 10.0f : 4.0f));
				continue;
			}

			// If we passed through a living enemy's kCharController and the next solid hit is >70u
			// behind them, the ray slipped through a kBiped gap into the background — hit the enemy!
			if (fallbackCCActor && (hitAlong - fallbackCCAlong) > 70.0f) {
				g_lastPickRef = fallbackCCActor;
				g_lastPickLayer = static_cast<int>(RE::COL_LAYER::kCharController);
				a_outPoint = resolveFallbackCCPoint();
				return true;
			}

			g_lastPickRef = hitRef;
			g_lastPickLayer = static_cast<int>(col->GetCollisionLayer());
			a_outPoint = hitPoint;
			return true;
		}

		if (fallbackCCActor) {
			g_lastPickRef = fallbackCCActor;
			g_lastPickLayer = static_cast<int>(RE::COL_LAYER::kCharController);
			a_outPoint = resolveFallbackCCPoint();
			return true;
		}

		a_outPoint = camPos + camFwd * kMaxRange;
		return true;
	}
}
