#include <chrono>
#include <cmath>
#include <deque>
#include <fstream>
#include <limits>
#include <random>

#include <API/ARK/Ark.h>
#include <API/UE/Math/ColorList.h>

#include "json.hpp"

#pragma comment(lib, "ArkApi.lib")

namespace
{
	using Clock = std::chrono::steady_clock;
	constexpr auto WelcomeHook = "AShooterGameMode.StartNewShooterPlayer";
	constexpr auto TimerId = "AdvertTimer";
	constexpr auto ReloadCommand = "Advert.Reload";

	DECLARE_HOOK(AShooterGameMode_StartNewShooterPlayer, void, AShooterGameMode*, APlayerController*, bool, bool,
		const FPrimalPlayerCharacterConfigStruct&, UPrimalPlayerData*);

	enum class Display
	{
		ServerChat,
		ClientChat,
		Notification
	};

	struct Announcement
	{
		std::wstring text;
		Display display;
		FLinearColor color{1.0f, 1.0f, 1.0f, 1.0f};
		float scale = 1.0f;
		float duration = 0.0f;
	};

	struct Settings
	{
		bool welcome_enabled = false;
		std::wstring welcome;
		FLinearColor welcome_color{1.0f, 1.0f, 1.0f, 1.0f};
		std::chrono::seconds interval{120};
		std::vector<Announcement> announcements;
	};

	struct Welcome
	{
		Clock::time_point due;
		TWeakObjectPtr<AShooterPlayerController> player;
	};

	// AseApi dispatches player-start, console commands and timers on the game thread.
	Settings settings;
	std::deque<Welcome> welcomes;
	Clock::time_point next_announcement;
	bool timer_registered = false;
	bool reload_registered = false;

	FLinearColor ReadColor(const nlohmann::json& entry, const char* key)
	{
		const auto& value = entry.at(key);
		if (!value.is_array() || value.size() != 4)
			throw std::runtime_error(std::string(key) + " must contain four RGBA numbers");
		float rgba[4];
		for (size_t i = 0; i < 4; ++i)
		{
			const auto& component = value.at(i);
			if (!component.is_number() || !std::isfinite(rgba[i] = component.get<float>()))
				throw std::runtime_error(std::string(key) + " must contain finite RGBA numbers");
		}
		return {rgba[0], rgba[1], rgba[2], rgba[3]};
	}

	float ReadDisplayValue(const nlohmann::json& entry, const char* key)
	{
		const auto& value = entry.at(key);
		if (!value.is_number())
			throw std::runtime_error(std::string(key) + " must be a number");
		const float number = value.get<float>();
		if (!std::isfinite(number) || number < 0)
			throw std::runtime_error(std::string(key) + " must be finite and nonnegative");
		return number;
	}

	Settings ParseSettings(const nlohmann::json& config)
	{
		const auto& section = config.at("AdvertMessages");
		const auto& interval = section.at("Interval");
		if (!interval.is_number_integer() || interval.get<double>() <= 0 ||
			interval.get<double>() > (std::numeric_limits<int>::max)())
			throw std::runtime_error("Interval must be a positive integer in seconds");

		Settings result;
		result.interval = std::chrono::seconds(interval.get<int>());
		result.welcome_enabled = section.at("WelcomeMsgEnabled").get<bool>();
		if (result.welcome_enabled)
		{
			result.welcome = ArkApi::Tools::Utf8Decode(section.at("WelcomeMsg").get<std::string>());
			result.welcome_color = ReadColor(section, "WelcomeMsgColor");
		}

		const auto& entries = section.at("Messages");
		if (!entries.is_array())
			throw std::runtime_error("AdvertMessages.Messages must be an array");

		result.announcements.reserve(entries.size());
		for (const auto& entry : entries)
		{
			Announcement announcement{};
			announcement.text = ArkApi::Tools::Utf8Decode(entry.at("Message").get<std::string>());
			const auto type = entry.at("Type").get<std::string>();
			if (type == "ClientChat")
				announcement.display = Display::ClientChat;
			else if (type == "ServerChat")
			{
				announcement.display = Display::ServerChat;
				announcement.color = ReadColor(entry, "Color");
			}
			else if (type == "Notification")
			{
				announcement.display = Display::Notification;
				announcement.color = ReadColor(entry, "Color");
				announcement.scale = ReadDisplayValue(entry, "DisplayScale");
				announcement.duration = ReadDisplayValue(entry, "DisplayTime");
			}
			else
				throw std::runtime_error("Unknown message Type: " + type);
			result.announcements.push_back(std::move(announcement));
		}
		return result;
	}

	Settings ReadConfig()
	{
		const auto path = ArkApi::Tools::GetCurrentDir() + "/ArkApi/Plugins/ArkAdvert/config.json";
		std::ifstream file(path);
		if (!file)
			throw std::runtime_error("Can't open ArkAdvert config.json");
		return ParseSettings(nlohmann::json::parse(file));
	}

	void ApplySettings(Settings candidate, Clock::time_point now)
	{
		settings = std::move(candidate);
		next_announcement = now + settings.interval;
		if (!settings.welcome_enabled)
			welcomes.clear();
	}

	void Hook_AShooterGameMode_StartNewShooterPlayer(AShooterGameMode* game_mode, APlayerController* new_player,
		bool force_create_new_player_data, bool is_from_login,
		const FPrimalPlayerCharacterConfigStruct& char_config, UPrimalPlayerData* ark_player_data)
	{
		TWeakObjectPtr<AShooterPlayerController> welcome_player;
		if (timer_registered && settings.welcome_enabled && is_from_login && new_player &&
			new_player->IsA(AShooterPlayerController::GetPrivateStaticClass()))
			welcome_player = GetWeakReference(static_cast<AShooterPlayerController*>(new_player));

		AShooterGameMode_StartNewShooterPlayer_original(game_mode, new_player, force_create_new_player_data, is_from_login,
			char_config, ark_player_data);

		if (welcome_player.Get())
			welcomes.push_back({Clock::now() + std::chrono::seconds(5), welcome_player});
	}

	void SendWelcomes(Clock::time_point now)
	{
		while (!welcomes.empty() && welcomes.front().due <= now)
		{
			auto entry = welcomes.front().player;
			welcomes.pop_front();
			auto* player = entry.Get();
			if (!player || !settings.welcome_enabled)
				continue;

			auto& api = ArkApi::GetApiUtils();
			auto* world = api.GetWorld();
			if (!world)
				continue;

			for (auto controller : world->PlayerControllerListField())
			{
				if (controller.Get() == player)
				{
					api.SendServerMessage(player, settings.welcome_color, settings.welcome.c_str());
					break;
				}
			}
		}
	}

	void AdvertTimer()
	{
		const auto now = Clock::now();
		SendWelcomes(now);

		if (settings.announcements.empty() || now < next_announcement)
			return;

		next_announcement = now + settings.interval;
		static std::mt19937 random(std::random_device{}());
		const auto index = std::uniform_int_distribution<size_t>(0, settings.announcements.size() - 1)(random);
		const auto& entry = settings.announcements[index];
		auto& api = ArkApi::GetApiUtils();
		switch (entry.display)
		{
		case Display::ServerChat:
			api.SendServerMessageToAll(entry.color, entry.text.c_str());
			break;
		case Display::ClientChat:
			api.SendChatMessageToAll(L"Server", entry.text.c_str());
			break;
		case Display::Notification:
			api.SendNotificationToAll(entry.color, entry.scale, entry.duration, nullptr, entry.text.c_str());
			break;
		}
	}

	void ReloadConfig(APlayerController* controller, FString*, bool)
	{
		auto* player = static_cast<AShooterPlayerController*>(controller);
		try
		{
			ApplySettings(ReadConfig(), Clock::now());
			ArkApi::GetApiUtils().SendServerMessage(player, FColorList::Green, "Reloaded config");
		}
		catch (const std::exception& error)
		{
			Log::GetLog()->error("ArkAdvert reload failed: {}", error.what());
			ArkApi::GetApiUtils().SendServerMessage(player, FColorList::Red, "Failed to reload config");
		}
	}

	void Unload()
	{
		auto& commands = ArkApi::GetCommands();
		if (timer_registered)
		{
			commands.RemoveOnTimerCallback(TimerId);
			timer_registered = false;
		}
		welcomes.clear();
		if (reload_registered)
		{
			commands.RemoveConsoleCommand(ReloadCommand);
			reload_registered = false;
		}
		if (AShooterGameMode_StartNewShooterPlayer_original)
		{
			if (!ArkApi::GetHooks().DisableHook(WelcomeHook, &Hook_AShooterGameMode_StartNewShooterPlayer))
				throw std::runtime_error("ArkAdvert could not remove its welcome hook");
			AShooterGameMode_StartNewShooterPlayer_original = nullptr;
		}
	}
}

extern "C" __declspec(dllexport) void Plugin_Init()
{
	if (timer_registered)
		return;

	Log::Get().Init("ArkAdvert");
	ApplySettings(ReadConfig(), Clock::now());
	try
	{
		// A reload can enable welcomes without reinstalling the hook.
		if (!ArkApi::GetHooks().SetHook(WelcomeHook, &Hook_AShooterGameMode_StartNewShooterPlayer,
			&AShooterGameMode_StartNewShooterPlayer_original))
			throw std::runtime_error("ArkAdvert could not install its welcome hook");

		auto& commands = ArkApi::GetCommands();
		commands.AddConsoleCommand(ReloadCommand, &ReloadConfig);
		reload_registered = true;
		commands.AddOnTimerCallback(TimerId, &AdvertTimer);
		timer_registered = true;
	}
	catch (...)
	{
		Unload();
		throw;
	}
}

extern "C" __declspec(dllexport) void Plugin_Unload()
{
	Unload();
}
