#include "ArkHomes.h"

#include "Helper.h"
#include "HomeSystem.h"
#include "PluginGuards.h"
#include "Teleport.h"

#include <atomic>
#include <cmath>
#include <fstream>
#include <limits>
#include <memory>

#pragma comment(lib, "ArkApi.lib")

namespace
{
	// Read on the game thread and replaced by reload; std::atomic<std::shared_ptr> (C++20) makes each swap atomic.
	std::atomic<std::shared_ptr<const nlohmann::json>> active_config;

	// Opened in Plugin_Init and closed in Plugin_Unload, not when the DLL is freed.
	std::unique_ptr<SQLite::Database> database;

	struct Registrations
	{
		PluginGuards::Registration reload_console;
		PluginGuards::Registration reload_rcon;
		PluginGuards::Registration timer;
	};

	std::unique_ptr<Registrations> registrations;

	void ReadConfig()
	{
		const std::string path = ArkApi::Tools::GetCurrentDir() + "/ArkApi/Plugins/ArkHomes/config.json";
		std::ifstream file{path};
		if (!file)
			throw std::runtime_error("Can't open ArkHomes config.json");

		auto config = nlohmann::json::parse(file);
		const auto& general = config.at("General");
		const auto& messages = config.at("Messages");
		if (!general.is_object() || !messages.is_object())
			throw std::runtime_error("General and Messages must be JSON objects");

		for (const auto* key : {"HomeTpDelay", "TeleportDelay", "TpHomeCooldown", "TeleportCooldown", "AddHomeCooldown",
			"MaxHomes", "MinStructures", "Radius", "EnemyStructureMinDistance", "CostPerHomeTeleport"})
		{
			const auto value = general.find(key);
			if (value != general.end() && (!value->is_number_integer() || value->get<double>() < 0 ||
				value->get<double>() > (std::numeric_limits<int>::max)()))
				throw std::runtime_error(std::string(key) + " must be a nonnegative integer");
		}
		for (const auto* key : {"CanTpWithDino", "UsePermissions", "UseArkShop"})
		{
			const auto value = general.find(key);
			if (value != general.end() && !value->is_boolean())
				throw std::runtime_error(std::string(key) + " must be true or false");
		}
		for (auto message = messages.begin(); message != messages.end(); ++message)
		{
			if (!message->is_string())
				throw std::runtime_error("Message " + message.key() + " must be text");
		}

		const auto previous = ArkHome::Settings();
		for (const auto* key : {"AddHomeCmd", "RemoveHomeCmd", "ListHomesCmd", "HomeCmd", "TpCmd"})
		{
			const auto name = messages.at(key).get<std::string>();
			if (name.empty())
				throw std::runtime_error(std::string(key) + " must be set");
			if (previous && previous->at("Messages").at(key) != messages.at(key))
				throw std::runtime_error(std::string(key) + " changes require an ArkHomes restart");
		}

		if (config.find("Teleport") == config.end())
			config["Teleport"] = nlohmann::json::object();
		auto& destinations = config.at("Teleport");
		if (!destinations.is_object())
			throw std::runtime_error("Teleport must be an object of named destinations");

		for (auto it = destinations.begin(); it != destinations.end(); ++it)
		{
			auto& points = it.value();
			if (ArkHome::ReadPosition(points))
				points = nlohmann::json::array({points});
			else if (!points.is_array() || points.empty() ||
				std::any_of(points.begin(), points.end(), [](const auto& point) { return !ArkHome::ReadPosition(point); }))
				throw std::runtime_error("Invalid coordinates for teleport " + it.key());
		}

		active_config.store(std::make_shared<const nlohmann::json>(std::move(config)));
	}

	void ReloadConfig(APlayerController* controller, FString*, bool)
	{
		if (!controller || !controller->IsA(AShooterPlayerController::GetPrivateStaticClass()))
			return;

		auto* player = static_cast<AShooterPlayerController*>(controller);
		if (!player->bIsAdmin()())
			return;

		try
		{
			ReadConfig();
			ArkApi::GetApiUtils().SendServerMessage(player, FColorList::Green, "Reloaded ArkHomes config");
		}
		catch (const std::exception& error)
		{
			ArkApi::GetApiUtils().SendServerMessage(player, FColorList::Red, "ArkHomes reload failed: {}", error.what());
			Log::GetLog()->error("ArkHomes reload failed: {}", error.what());
		}
	}

	void ReloadConfigRcon(RCONClientConnection* connection, RCONPacket* packet, UWorld*)
	{
		FString reply;
		try
		{
			ReadConfig();
			reply = "Reloaded ArkHomes config";
		}
		catch (const std::exception& error)
		{
			Log::GetLog()->error("ArkHomes reload failed: {}", error.what());
			reply = error.what();
		}
		connection->SendMessageW(packet->Id, 0, &reply);
	}
}

namespace ArkHome
{
	SQLite::Database& GetDB()
	{
		if (!database)
			throw std::runtime_error("The ArkHomes database is not open");
		return *database;
	}

	std::shared_ptr<const nlohmann::json> Settings()
	{
		return active_config.load();
	}

	std::optional<FVector> ReadPosition(const nlohmann::json& position)
	{
		if (!position.is_array() || position.size() != 3)
			return std::nullopt;

		float values[3];
		for (size_t i = 0; i < 3; ++i)
		{
			const auto& coordinate = position.at(i);
			if (!coordinate.is_number())
				return std::nullopt;

			const auto value = coordinate.get<double>();
			if (!std::isfinite(value) || std::abs(value) > (std::numeric_limits<float>::max)())
				return std::nullopt;
			values[i] = static_cast<float>(value);
		}
		return FVector(values[0], values[1], values[2]);
	}

	FString GetText(const std::string& key, const char* fallback)
	{
		return FString(ArkApi::Tools::Utf8Decode(Settings()->at("Messages").value(key, fallback)).c_str());
	}

	void Send(AShooterPlayerController* player, const char* key, const char* fallback)
	{
		ArkApi::GetApiUtils().SendChatMessage(player, GetText("Sender"), L"{}", *GetText(key, fallback));
	}

	bool CheckCooldown(AShooterPlayerController* player, int64 ends_at)
	{
		const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
		if (ends_at <= now)
			return true;

		ArkApi::GetApiUtils().SendChatMessage(player, GetText("Sender"), *GetText("HomeCooldown"), ends_at - now);
		return false;
	}

	int64 CooldownAfter(int minutes)
	{
		return std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()) + static_cast<int64>(minutes) * 60;
	}
}

namespace
{
	void Stop()
	{
		registrations.reset();
		Helper::CancelAllTeleports();
		Teleport::Unload();
		HomeSystem::Unload();
		database.reset();
		active_config.store(nullptr);
	}
}

extern "C" __declspec(dllexport) void Plugin_Unload()
{
	Stop();
}

extern "C" __declspec(dllexport) void Plugin_Init()
{
	if (registrations)
		return;

	Log::Get().Init("ArkHomes");
	try
	{
		ReadConfig();
		database = std::make_unique<SQLite::Database>(ArkApi::Tools::GetCurrentDir() + "/ArkApi/Plugins/ArkHomes/ArkHomes.db",
			SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE);
		database->exec("CREATE TABLE IF NOT EXISTS Players ("
			"Id integer primary key autoincrement not null,"
			"SteamId integer default 0,"
			"Homes text default '{}',"
			"TpHomeCooldown integer default 0,"
			"AddHomeCooldown integer default 0,"
			"TeleportCooldown integer default 0);");

		HomeSystem::Init();
		Teleport::Init();

		auto next = std::make_unique<Registrations>();
		next->reload_console = PluginGuards::ConsoleCommand("ArkHome.Reload", &ReloadConfig);
		next->reload_rcon = PluginGuards::RconCommand("ArkHome.Reload", &ReloadConfigRcon);
		next->timer = PluginGuards::TimerCallback("ArkHomes.Teleports", &Helper::UpdateTeleports);
		registrations = std::move(next);
	}
	catch (...)
	{
		Stop();
		throw;
	}
}
