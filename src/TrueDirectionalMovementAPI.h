#pragma once
#include <functional>
#include <stdint.h>

/*
* Official True Directional Movement API header (ersh1/TrueDirectionalMovement)
* Optional runtime lookup via GetModuleHandleA("TrueDirectionalMovement.dll") -- zero hard dependency.
*/
namespace TDM_API
{
	constexpr const auto TDMPluginName = "TrueDirectionalMovement";

	using PluginHandle = SKSE::PluginHandle;
	using ActorHandle = RE::ActorHandle;

	enum class InterfaceVersion : uint8_t
	{
		V1,
		V2,
		V3,
		V4,
		V5
	};

	enum class APIResult : uint8_t
	{
		OK,
		NotOwner,
		MustKeep,
		AlreadyGiven,
		AlreadyTaken,
		BadThread,
	};

	enum class DirectionalMovementMode : uint8_t
	{
		kDisabled,
		kVanillaStyle,
		kDirectional,
		kTargetLock
	};

	class IVTDM1
	{
	public:
		[[nodiscard]] virtual unsigned long GetTDMThreadId() const noexcept = 0;
		[[nodiscard]] virtual bool          GetDirectionalMovementState() const noexcept = 0;
		[[nodiscard]] virtual bool          GetTargetLockState() const noexcept = 0;
		[[nodiscard]] virtual ActorHandle   GetCurrentTarget() const noexcept = 0;
		[[nodiscard]] virtual APIResult     RequestDisableDirectionalMovement(PluginHandle a_myPluginHandle) noexcept = 0;
		[[nodiscard]] virtual APIResult     RequestDisableHeadtracking(PluginHandle a_myPluginHandle) noexcept = 0;
		virtual PluginHandle                GetDisableDirectionalMovementOwner() const noexcept = 0;
		virtual PluginHandle                GetDisableHeadtrackingOwner() const noexcept = 0;
		virtual APIResult                   ReleaseDisableDirectionalMovement(PluginHandle a_myPluginHandle) noexcept = 0;
		virtual APIResult                   ReleaseDisableHeadtracking(PluginHandle a_myPluginHandle) noexcept = 0;
	};

	typedef void* (*_RequestPluginAPI)(const InterfaceVersion interfaceVersion);

	[[nodiscard]] inline void* RequestPluginAPI(const InterfaceVersion a_interfaceVersion = InterfaceVersion::V1)
	{
		auto pluginHandle = GetModuleHandleA("TrueDirectionalMovement.dll");
		if (!pluginHandle) {
			return nullptr;
		}
		auto requestAPIFunction = reinterpret_cast<_RequestPluginAPI>(GetProcAddress(pluginHandle, "RequestPluginAPI"));
		if (requestAPIFunction) {
			return requestAPIFunction(a_interfaceVersion);
		}
		return nullptr;
	}
}
