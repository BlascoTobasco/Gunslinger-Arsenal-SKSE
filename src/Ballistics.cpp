#include "Ballistics.h"
#include "Config.h"
#include "Forms.h"
#include "Perks.h"
#include "V4Weapons.h"

#include <MinHook.h>

namespace Gunslinger
{
	namespace
	{
		using Launch_t = RE::ProjectileHandle* (*)(RE::ProjectileHandle* a_result, RE::Projectile::LaunchData& a_data);
		Launch_t g_origLaunch{ nullptr };

		struct DesiredTrajectory
		{
			RE::NiPoint3 origin{};
			RE::NiPoint3 aimPoint{};
			float        angleX{ 0.0f };
			float        angleZ{ 0.0f };
			bool         zeroGrav{ true };
			bool         isPrimary{ false };
			std::uint8_t ticks{ 0 };
			bool         loggedImpact{ false };
		};

		std::mutex                                        g_trajMutex;
		std::unordered_map<RE::FormID, DesiredTrajectory> g_desiredTraj;
		std::uint32_t                                     g_shotLogCount{ 0 };
		thread_local bool                                 g_spawningExtra{ false };
		thread_local RE::TESObjectREFR*                   g_lastPickRef{ nullptr };
		thread_local RE::NiPoint3                         g_lastCamPos{};

		void RecordDesiredTrajectory(RE::FormID a_id, const RE::NiPoint3& a_origin, const RE::NiPoint3& a_aimPoint,
			float a_angleX, float a_angleZ, bool a_zeroGrav, bool a_isPrimary)
		{
			std::scoped_lock lk(g_trajMutex);
			if (g_desiredTraj.size() > 1024) {
				g_desiredTraj.clear();
			}
			g_desiredTraj[a_id] = { a_origin, a_aimPoint, a_angleX, a_angleZ, a_zeroGrav, a_isPrimary, 0, false };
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

			// Guard against Skyrim's unrotated +Y bounding-box advance between Launch and UpdateImpl t=1
			// (e.g. GS_BulletTracer +168, GS_GorgonIceSpike +58.8, GS_Harpoon +32.3, GS_BallistaBolt +17.9).
			bool snappedOrigin = false;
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

			if (a_outTraj.zeroGrav || a_outTick == 1) {
				EnforceVelocity(a_proj, a_outTraj.angleX, a_outTraj.angleZ, a_outTraj.zeroGrav);
			}
			(void)preVel;
			(void)preAngX;
			(void)preAngZ;
			(void)preDist;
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

			if (hasImpact && a_traj.isPrimary) {
				bool doLog = false;
				{
					std::scoped_lock lk(g_trajMutex);
					auto             it = g_desiredTraj.find(a_proj->GetFormID());
					if (it != g_desiredTraj.end() && !it->second.loggedImpact) {
						it->second.loggedImpact = true;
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
					float sx = -1.0f, sy = -1.0f, sz = -1.0f;
					ProjectWorldToScreen(impLoc, sx, sy, sz);
					const float errDist = (impLoc - a_traj.aimPoint).Length();
					logger::info("[Ballistics:imp] fid=0x{:08X} t={} impPos=({:.1f},{:.1f},{:.1f}) aimPt=({:.1f},{:.1f},{:.1f}) err={:.1f} impScr=({:.3f},{:.3f}) hit='{}'(0x{:08X})",
						a_proj->GetFormID(), a_tick,
						impLoc.x, impLoc.y, impLoc.z,
						a_traj.aimPoint.x, a_traj.aimPoint.y, a_traj.aimPoint.z,
						errDist, sx, sy, colName, colId);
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
			bool                           crosshairAim{ true };
			bool                           isShotgun{ false };
			int                            pellets{ 1 };
			float                          spreadDeg{ 0.0f };
			float                          pelletScale{ 1.0f };
			int                            volleyNeed{ 0 };
			bool                           mismatched{ false };
			bool                           doShake{ false };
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

						RE::Projectile::LaunchData ld;
						if (w.isArrow && w.ammo && w.weap) {
							ld = RE::Projectile::LaunchData(pl, w.origin, angles, w.ammo, w.weap);
							ld.enchantItem = w.ench;
							ld.poison = w.poison;
						} else if (w.spell) {
							ld = RE::Projectile::LaunchData(w.bproj, pl, w.origin, angles);
							ld.spell = w.spell;
							ld.castingSource = w.castSrc;
							ld.area = w.area;
						} else {
							ld = RE::Projectile::LaunchData(w.bproj, pl, w.origin, angles);
						}
						ld.projectileBase = w.bproj;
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
							if (w.crosshairAim) {
								EnforceVelocity(extraProj.get(), ld.angleX, ld.angleZ, w.zeroGrav);
								RecordDesiredTrajectory(extraProj->GetFormID(), w.origin, w.aimPoint, ld.angleX, ld.angleZ, w.zeroGrav, false);
							}
							const RE::FormID sid = extraProj->GetFormID();
							if (a_isPellet) {
								Perks::RegisterPelletScale(sid, w.pelletScale);
							}
							if (w.mismatched) {
								Perks::RegisterMismatchedProjectile(sid);
							}
						}
					};

					// Shotgun conical multi-pellet spread (primary barrel)
					if (w.isShotgun && w.pellets > 1) {
						for (int i = 1; i < w.pellets; ++i) {
							spawnDir(SampleConicalDirection(w.dir, w.spreadDeg), true);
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
								const RE::NiPoint3 barrelDir = SampleConicalDirection(w.dir, 0.4f);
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
			if (!weap || !f.IsGunslingerGun(weap)) {
				return g_origLaunch(a_result, a_data);
			}

			const int v4VolleyExtra = V4Weapons::OnProjectileLaunch(pl, weap, a_data);

			const bool isArrow = (a_data.ammoSource != nullptr) ||
				(a_data.projectileBase && a_data.projectileBase->data.types.any(RE::BGSProjectileData::Type::kArrow));

			const float        origXDeg = a_data.angleX * (180.0f / std::numbers::pi_v<float>);
			const float        origZDeg = a_data.angleZ * (180.0f / std::numbers::pi_v<float>);
			const bool         useOrigIn = a_data.useOrigin;
			const bool         autoAimIn = a_data.autoAim;
			const RE::NiPoint3 inOrigin = a_data.origin;
			const RE::NiPoint3 origin = ResolveMuzzleOrigin(pl, weap, a_data, isArrow);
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

			if (cfg.bCrosshairAimCorrection) {
				if (Ballistics::ComputeCrosshairAimPoint(pl, origin, aimPoint, &camFwd)) {
					dir = aimPoint - origin;
					hitDist = dir.Length();
					if (hitDist > 1.0f) {
						dir /= hitDist;
					} else {
						dir = camFwd;
					}
					if (dir.Dot(camFwd) < 0.90f && hitDist < 220.0f) {
						dir = camFwd;
					} else if (dir.Dot(camFwd) < 0.35f) {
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

			const bool isAlchStream = (weap == f.weapAlchemistsMaw);
			if (isAlchStream && a_data.power < 0.5f) {
				a_data.power = 1.0f;
			}

			RE::ProjectileHandle* res = g_origLaunch(a_result, a_data);
			auto                  spawned = res ? res->get() : nullptr;
			if (!spawned) {
				return res;
			}

			const auto  postLaunchPos = spawned->GetPosition();
			const auto  postLaunchVel = spawned->GetProjectileRuntimeData().linearVelocity;
			const float postLaunchAngX = spawned->data.angle.x * (180.0f / std::numbers::pi_v<float>);
			const float postLaunchAngZ = spawned->data.angle.z * (180.0f / std::numbers::pi_v<float>);

			bool logShot = false;
			{
				std::scoped_lock lk(g_trajMutex);
				if (g_shotLogCount < 10) {
					++g_shotLogCount;
					logShot = true;
				}
			}

			if (cfg.bCrosshairAimCorrection) {
				EnforceVelocity(spawned.get(), targetAngleX, targetAngleZ, zeroGrav);
				RecordDesiredTrajectory(spawned->GetFormID(), origin, aimPoint, targetAngleX, targetAngleZ, zeroGrav, logShot);
			}

			bool mismatched = false;
			if (cfg.bAmmoMismatchPenalty && isArrow && a_data.ammoSource) {
				if (!f.IsAmmoValidForWeapon(weap, a_data.ammoSource)) {
					mismatched = true;
					Perks::RegisterMismatchedProjectile(spawned->GetFormID());
				}
			}

			const bool isShotgun = cfg.bEnablePelletSpread && f.IsShotgunWeapon(weap);
			int        pellets = 1;
			float      spreadDeg = 0.0f;
			float      pelletScale = 1.0f;
			if (isShotgun) {
				std::tie(pellets, spreadDeg) = Ballistics::GetShotgunPelletParams(weap);
				pelletScale = cfg.fPelletDamageTotalMult / static_cast<float>(pellets);
				Perks::RegisterPelletScale(spawned->GetFormID(), pelletScale);
			} else if (isAlchStream) {
				// Alchemist's Maw pressurized liquid stream: 3 tight-cone gravity-arcing globs per 0.10s burst
				pellets = 3;
				spreadDeg = 2.4f;
				pelletScale = 1.0f / 3.0f;
			}

			const int  volleyNeed = ((cfg.bMultiBarrelVolley && isArrow && a_data.ammoSource) ? GetVolleyExtraCount(weap, f) : 0) + v4VolleyExtra;
			const bool doShake = (isArrow && weap != f.weapHeadhunter && !isAlchStream);
			const bool spawnSpread = (isShotgun || isAlchStream) && (pellets > 1);

			if (spawnSpread || volleyNeed > 0 || mismatched || doShake) {
				DeferredShotWork work;
				work.bproj = a_data.projectileBase;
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
				work.crosshairAim = cfg.bCrosshairAimCorrection;
				work.isShotgun = spawnSpread;
				work.pellets = pellets;
				work.spreadDeg = spreadDeg;
				work.pelletScale = pelletScale;
				work.volleyNeed = volleyNeed;
				work.mismatched = mismatched;
				work.doShake = doShake;
				DispatchDeferredShotWork(std::move(work));
			}

			if (logShot) {
				auto*       pcam = RE::PlayerCamera::GetSingleton();
				auto*       wcam = RE::Main::WorldRootCamera();
				const bool  is1P = pcam && pcam->IsInFirstPerson();
				const float plYawDeg = pl->GetAngleZ() * (180.0f / std::numbers::pi_v<float>);
				float       aimSX = -1.0f, aimSY = -1.0f, aimSZ = -1.0f;
				ProjectWorldToScreen(aimPoint, aimSX, aimSY, aimSZ);

				RE::NiPoint3 worldUp{ 0.0f, 0.0f, 1.0f };
				RE::NiPoint3 camRight = camFwd.Cross(worldUp);
				camRight.Unitize();
				RE::NiPoint3 camUp = camRight.Cross(camFwd);
				camUp.Unitize();
				const RE::NiPoint3 relOrig = postLaunchPos - g_lastCamPos;
				const float        oR = relOrig.Dot(camRight);
				const float        oF = relOrig.Dot(camFwd);
				const float        oU = relOrig.Dot(camUp);

				std::string pickName = "none";
				RE::FormID  pickId = 0;
				if (g_lastPickRef) {
					pickId = g_lastPickRef->GetFormID();
					if (const char* n = g_lastPickRef->GetName(); n && n[0]) {
						pickName = n;
					}
				}
				const auto  scr = RE::BSGraphics::Renderer::GetScreenSize();
				const float portW = wcam ? wcam->GetRuntimeData2().port.GetWidth() : 0.0f;
				const float portH = wcam ? wcam->GetRuntimeData2().port.GetHeight() : 0.0f;
				const auto  wPos = wcam ? wcam->world.translate : RE::NiPoint3{};
				const auto  wX = wcam ? wcam->world.rotate.GetVectorX() : RE::NiPoint3{};
				const auto  rY = (pcam && pcam->cameraRoot) ? pcam->cameraRoot->world.rotate.GetVectorY() : RE::NiPoint3{};

				logger::info("[Ballistics:launch] fid=0x{:08X} weap='{}' 1P={} arrow={} useOrigIn={} autoAimIn={} plYaw={:.1f} origAng=({:.1f},{:.1f}) wantAng=({:.1f},{:.1f}) postAng=({:.1f},{:.1f})",
					spawned->GetFormID(), weap->GetName(), is1P, isArrow, useOrigIn, autoAimIn, plYawDeg,
					origXDeg, origZDeg,
					targetAngleX * (180.0f / std::numbers::pi_v<float>), targetAngleZ * (180.0f / std::numbers::pi_v<float>),
					postLaunchAngX, postLaunchAngZ);
				logger::info("[Ballistics:geom] fid=0x{:08X} inOrig=({:.1f},{:.1f},{:.1f}) spawnPos=({:.1f},{:.1f},{:.1f}) relRFU=({:.1f},{:.1f},{:.1f}) aimPt=({:.1f},{:.1f},{:.1f}) aimScr=({:.3f},{:.3f}) hitDist={:.0f} pick='{}'(0x{:08X}) postVel=({:.0f},{:.0f},{:.0f})",
					spawned->GetFormID(),
					inOrigin.x, inOrigin.y, inOrigin.z,
					postLaunchPos.x, postLaunchPos.y, postLaunchPos.z,
					oR, oF, oU,
					aimPoint.x, aimPoint.y, aimPoint.z, aimSX, aimSY,
					hitDist, pickName, pickId,
					postLaunchVel.x, postLaunchVel.y, postLaunchVel.z);
				logger::info("[Ballistics:cam] fid=0x{:08X} scr={}x{} port=({:.2f},{:.2f}) camPos=({:.1f},{:.1f},{:.1f}) wPos=({:.1f},{:.1f},{:.1f}) camFwd=({:.2f},{:.2f},{:.2f}) wX=({:.2f},{:.2f},{:.2f}) rY=({:.2f},{:.2f},{:.2f})",
					spawned->GetFormID(), scr.width, scr.height, portW, portH,
					g_lastCamPos.x, g_lastCamPos.y, g_lastCamPos.z,
					wPos.x, wPos.y, wPos.z,
					camFwd.x, camFwd.y, camFwd.z,
					wX.x, wX.y, wX.z,
					rY.x, rY.y, rY.z);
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

		if (auto* holder = RE::ScriptEventSourceHolder::GetSingleton()) {
			holder->AddEventSink(EquipEventSink::GetSingleton());
		}
	}

	void Ballistics::ResetState()
	{
		std::scoped_lock lk(g_trajMutex);
		g_desiredTraj.clear();
		g_shotLogCount = 0;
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

		// Prefer NiCamera::WindowPointToRay at exact screen center (w/2, h/2):
		// mathematically guaranteed to match the rendered center-of-screen crosshair
		// under SmoothCam, Improved Camera SE, and vanilla FOV/projection.
		if (auto* worldCam = RE::Main::WorldRootCamera()) {
			const auto screen = RE::BSGraphics::Renderer::GetScreenSize();
			if (screen.width > 0 && screen.height > 0) {
				RE::NiPoint3 rayOrigin{};
				RE::NiPoint3 rayDir{};
				if (worldCam->WindowPointToRay(
						static_cast<std::int32_t>(screen.width / 2),
						static_cast<std::int32_t>(screen.height / 2),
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

		if (a_outCamFwd) {
			*a_outCamFwd = camFwd;
		}

		auto*           pcam = RE::PlayerCamera::GetSingleton();
		const bool      is1P = pcam && pcam->IsInFirstPerson();
		const float     alongOrigin = (a_muzzleOrigin - camPos).Dot(camFwd);
		float           startOffset = is1P ? std::max(alongOrigin + 20.0f, 35.0f) : std::max(alongOrigin + 60.0f, 90.0f);
		constexpr float kMaxRange = 20000.0f;
		const float     worldScale = RE::bhkWorld::GetWorldScale();

		RE::CFilter filter;
		a_player->GetCollisionFilterInfo(filter);
		filter.SetCollisionLayer(RE::COL_LAYER::kProjectile);

		for (int attempt = 0; attempt < 3; ++attempt) {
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
				a_outPoint = endPos;
				return true;
			}

			const RE::NiPoint3 hitPoint = startPos + (endPos - startPos) * pickData.rayOutput.hitFraction;
			RE::TESObjectREFR* hitRef = pickData.rayOutput.rootCollidable
				? RE::TESHavokUtilities::FindCollidableRef(*pickData.rayOutput.rootCollidable)
				: nullptr;

			if (hitRef == a_player) {
				startOffset = (hitPoint - camPos).Dot(camFwd) + 30.0f;
				continue;
			}

			g_lastPickRef = hitRef;
			a_outPoint = hitPoint;
			return true;
		}

		a_outPoint = camPos + camFwd * kMaxRange;
		return true;
	}
}
