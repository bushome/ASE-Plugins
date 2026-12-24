#include <ArkPermissions.h>

#include <atomic>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "PluginGuards.h"
#include "json.hpp"

#pragma comment(lib, "ArkApi.lib")

#pragma comment(lib, "Permissions.lib")

namespace
{
	struct Settings
	{
		bool print_to_chat;
		FString sender;
		FString log_message;
		FString no_permissions;
	};

	struct PluginState
	{
		Settings settings;
		PluginGuards::Registration cheat_command;
	};

	// Game thread only; game_thread_id is checked before state is read.
	std::unique_ptr<PluginState> state;
	std::atomic<DWORD> game_thread_id{0};

	Settings ReadConfig()
	{
		const auto path = ArkApi::Tools::GetCurrentDir() + "/ArkApi/Plugins/AdminsPermissions/config.json";
		std::ifstream file(path);
		if (!file)
			throw std::runtime_error("Can't open AdminsPermissions config.json");

		const auto config = nlohmann::json::parse(file);
		const auto& messages = config.at("Messages");
		const auto read_text = [&messages](const char* key)
		{
			return FString(ArkApi::Tools::Utf8Decode(messages.at(key).get<std::string>()).c_str());
		};
		Settings next{config.at("PrintToChat").get<bool>(), read_text("Sender"),
		              read_text("LogMsg"), read_text("NoPermissions")};
		// Validate the configured format before it can be used to audit a command.
		const auto example = fmt::format(*next.log_message, L"[player-name]", L"[command-text]");
		if (example.find(L"[player-name]") == std::wstring::npos ||
		    example.find(L"[command-text]") == std::wstring::npos)
			throw std::runtime_error("Messages.LogMsg must include the player name and command text");
		return next;
	}

	class ScopedPrivileges
	{
	public:
		explicit ScopedPrivileges(AShooterPlayerController* player)
			: controller_(GetWeakReference(player)), was_admin_(player->bIsAdmin()()),
			  was_cheat_(player->bCheatPlayer()())
		{
		}

		// Separate from the constructor: a throw half way through still runs the destructor, so an admin flag that
		// was already set is taken back.
		AShooterPlayerController* Elevate()
		{
			auto* player = controller_.Get();
			if (!player)
				return nullptr;
			player->bIsAdmin() = true;
			player->bCheatPlayer() = true;
			return player;
		}

		~ScopedPrivileges()
		{
			PluginGuards::Guarded("AdminsPermissions could not restore the cheat flag", [this]
			{
				if (auto* player = controller_.Get())
					player->bCheatPlayer() = was_cheat_;
			}, [] {});
			PluginGuards::Guarded("AdminsPermissions could not restore the admin flag", [this]
			{
				if (auto* player = controller_.Get())
					player->bIsAdmin() = was_admin_;
			}, [] {});
		}

		ScopedPrivileges(const ScopedPrivileges&) = delete;
		ScopedPrivileges& operator=(const ScopedPrivileges&) = delete;

	private:
		TWeakObjectPtr<AShooterPlayerController> controller_;
		bool was_admin_;
		bool was_cheat_;
	};

	bool ParseCommand(const FString& message, FString& name, FString& command)
	{
		constexpr std::wstring_view prefix = L"/cheat ";
		if (!message.StartsWith(prefix.data(), ESearchCase::IgnoreCase))
			return false;

		std::wstring_view text(*message, message.Len());
		text.remove_prefix(prefix.size());
		const auto first = text.find_first_not_of(L' ');
		if (first == std::wstring_view::npos)
			return false;
		text.remove_prefix(first);

		// Keep the native console call on a single command line.
		for (const wchar_t ch : text)
		{
			if (ch < L' ' || (ch >= 0x7f && ch <= 0x9f) || ch == 0x2028 || ch == 0x2029 ||
			    ch == L'|' || ch == L';')
				return false;
		}

		const auto word = text.substr(0, text.find(L' '));
		if (word.find_first_not_of(L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-") !=
		    std::wstring_view::npos)
			return false;

		name = FString(static_cast<int32>(word.size()), word.data());
		if (name.Equals(L"cheat", ESearchCase::IgnoreCase) || name.Equals(L"admincheat", ESearchCase::IgnoreCase) ||
		    name.Equals(L"exec", ESearchCase::IgnoreCase))
			return false;

		command = FString(static_cast<int32>(text.size()), text.data());
		return true;
	}

	void OnChatMessage(AShooterPlayerController* player, FString* message, EChatSendMode::Type)
	{
		if (!player || !message || GetCurrentThreadId() != game_thread_id.load() || !state)
			return;

		const Settings& settings = state->settings;

		FString name;
		FString command;
		if (!ParseCommand(*message, name, command))
			return;

		const uint64 steam_id = ArkApi::IApiUtils::GetSteamIdFromController(player);
		if (!steam_id || !Permissions::IsPlayerHasPermission(steam_id, L"Cheat." + name))
		{
			ArkApi::GetApiUtils().SendChatMessage(player, settings.sender, L"{}", *settings.no_permissions);
			return;
		}

		auto* game_mode = ArkApi::GetApiUtils().GetShooterGameMode();
		if (!game_mode)
			return;

		auto player_ref = GetWeakReference(player);
		const bool print_to_chat = settings.print_to_chat; // the command below may change anything
		const FString player_name = ArkApi::IApiUtils::GetCharacterName(player);
		FString audit(fmt::format(*settings.log_message, *player_name, *command).c_str());
		game_mode->PrintToGameplayLog(&audit);
		player = player_ref.Get();
		if (!player)
			return;

		{
			ScopedPrivileges privileges(player);
			if (auto* elevated = privileges.Elevate())
			{
				FString result;
				static_cast<APlayerController*>(elevated)->ConsoleCommand(&result, &command, true);
			}
		}

		if (print_to_chat)
			ArkApi::GetApiUtils().SendServerMessageToAll(FColorList::Yellow, L"{}", *audit);
	}
}

extern "C" __declspec(dllexport) void Plugin_Init()
{
	if (state)
		return;

	Log::Get().Init("AdminsPermissions");
	if (!ArkApi::Tools::IsPluginLoaded("Permissions"))
		throw std::runtime_error("AdminsPermissions requires Permissions.dll to be loaded first");

	auto next = std::make_unique<PluginState>();
	next->settings = ReadConfig();
	next->cheat_command = PluginGuards::ChatCommand("/cheat", &OnChatMessage);
	state = std::move(next);
	game_thread_id.store(GetCurrentThreadId());
}

extern "C" __declspec(dllexport) void Plugin_Unload()
{
	game_thread_id.store(0);
	state.reset();
}
