#include "SafeZones.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>

#include "SafeZoneManager.h"
#include "Hooks.h"
#include "Commands.h"
#include "SzTools.h"

#pragma comment(lib, "ArkApi.lib")
#pragma comment(lib, "Permissions.lib")

namespace SafeZones
{
	namespace
	{
		bool loaded = false;

		void ValidateZoneConfig(const nlohmann::ordered_json& candidate)
		{
			if (!candidate.is_object())
				throw std::runtime_error("config.json must be a JSON object");
			// Read by hooks later, where a wrong type would come too late.
			candidate.value("AdminsIgnoreRestrictions", false);
			candidate.value("LogEnterAndLeave", false);
			candidate.value("NotificationScale", 1.0f);
			candidate.value("NotificationDisplayTime", 5.0f);

			const auto zones = candidate.value("SafeZones", nlohmann::ordered_json::array());
			if (!zones.is_array())
				throw std::runtime_error("SafeZones must be an array");

			for (const auto& zone : zones)
			{
				if (!zone.is_object())
					throw std::runtime_error("Each SafeZones entry must be an object");
				for (const char* key : {"Name", "ForMap"})
					zone.value(key, "");
				for (const char* key : {"PreventPVP", "PreventFriendlyFire", "PreventWildDinoDamage", "PreventStructureDamage",
					"PreventBuilding", "KillWildDinos", "OnlyKillAggressiveDinos", "PreventLeaving", "PreventEntering",
					"EnableEvents", "ScreenNotifications", "ChatNotifications", "GiveDinosInCryopod", "ShowBubble"})
					zone.value(key, false);
				const auto radius = zone.find("Radius");
				if (radius != zone.end() && (!radius->is_number_integer() || radius->get<double>() < 0 ||
					radius->get<double>() > (std::numeric_limits<int>::max)()))
					throw std::runtime_error("Radius must be a nonnegative integer");
				const auto messages = zone.value("Messages", nlohmann::ordered_json::array());
				if (!messages.is_array() || !std::all_of(messages.begin(), messages.end(), [](const auto& msg) { return msg.is_string(); }))
					throw std::runtime_error("Zone Messages must be an array of strings");
				for (const char* key : {"PlayerDamageMultiplier", "DinoDamageMultiplier", "StructureDamageMultiplier"})
				{
					const auto value = zone.find(key);
					if (value == zone.end())
						continue;
					if (!value->is_number())
						throw std::runtime_error(std::string(key) + " must be a number");
					const auto multiplier = value->get<double>();
					if (!std::isfinite(multiplier) || multiplier < 0 || multiplier > (std::numeric_limits<float>::max)())
						throw std::runtime_error(std::string(key) + " must be a finite, nonnegative float");
				}

				const auto check_vector = [](const auto& section, const char* key)
				{
					const auto value = section.find(key);
					if (value != section.end() && (!value->is_array() || value->size() < 3 ||
						!std::all_of(value->begin(), value->end(), [](const auto& component) { return component.is_number(); })))
						throw std::runtime_error(std::string(key) + " must have at least three numeric components");
				};
				for (const char* key : {"Position", "BubbleColor", "SuccessNotificationColor", "FailNotificationColor"})
					check_vector(zone, key);
				const auto teleport = zone.value("TeleportOnEnterZone", nlohmann::ordered_json::object());
				if (!teleport.is_object())
					throw std::runtime_error("TeleportOnEnterZone must be an object");
				teleport.value("Enabled", false);
				check_vector(teleport, "TeleportToDestination");
			}
		}
	}

	FString GetText(const std::string& str)
	{
		return FString(ArkApi::Tools::Utf8Decode(config.value("Messages", nlohmann::json::object()).value(str, "No message")).c_str());
	}

	void ReadConfig()
	{
		const std::string config_path = ArkApi::Tools::GetCurrentDir() + "/ArkApi/Plugins/SafeZone/config.json";
		std::ifstream file{config_path};
		if (!file.is_open())
			throw std::runtime_error("Can't open config.json");

		auto candidate = nlohmann::ordered_json::parse(file);
		ValidateZoneConfig(candidate);
		config = std::move(candidate);
	}

	void Clean()
	{
		Tools::Timer::Get().Stop();
		Hooks::RemoveHooks();
		Commands::Clean();
		SafeZoneManager::Get().ClearZones();
		loaded = false;
	}

	void Init()
	{
		if (loaded)
			return;

		Log::Get().Init("SafeZone");

		srand(static_cast<unsigned>(time(nullptr)));

		try
		{
			ReadConfig();
		}
		catch (const std::exception& error)
		{
			// Carry on without zones, so SZReloadConfig can pick up the corrected file.
			Log::GetLog()->error("SafeZone config.json was not loaded, no zones are active: {}", error.what());
			config = nlohmann::ordered_json::object();
		}

		try
		{
			Tools::Timer::Get().Start();
			Hooks::InitHooks();
			Commands::Init();

			if (ArkApi::GetApiUtils().GetStatus() == ArkApi::ServerStatus::Ready)
			{
				Tools::Timer::Get().DelayExec([]
				{
					auto& manager = SafeZoneManager::Get();
					manager.ClearAllTriggerSpheres();
					manager.ReloadConfiguredZones();
				}, 1);
			}
			loaded = true;
		}
		catch (...)
		{
			Clean();
			throw;
		}
	}
}

extern "C" __declspec(dllexport) void Plugin_Init()
{
	SafeZones::Init();
}

extern "C" __declspec(dllexport) void Plugin_Unload()
{
	SafeZones::Clean();
}
