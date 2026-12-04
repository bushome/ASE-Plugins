#ifdef PERMISSIONS_ARK
#include <ArkPermissions.h>
#else
#include <AtlasPermissions.h>
#endif

#include <atomic>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "json.hpp"

#ifdef PERMISSIONS_ARK
#pragma comment(lib, "ArkApi.lib")
#else
#pragma comment(lib, "AtlasApi.lib")
#endif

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

	std::unique_ptr<const Settings> settings;
	std::atomic<DWORD> game_thread_id{0};

	Settings ReadConfig()
	{
#ifdef PERMISSIONS_ARK
		const auto path = ArkApi::Tools::GetCurrentDir() + "/ArkApi/Plugins/AdminsPermissions/config.json";
#else
		const auto path = ArkApi::Tools::GetCurrentDir() + "/AtlasApi/Plugins/AdminsPermissions/config.json";
#endif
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
			player->bIsAdmin() = true;
			player->bCheatPlayer() = true;
		}

		~ScopedPrivileges()
		{
			if (auto* player = controller_.Get())
			{
				player->bIsAdmin() = was_admin_;
				player->bCheatPlayer() = was_cheat_;
			}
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
		if (!player || !message || GetCurrentThreadId() != game_thread_id.load())
			return;

		FString name;
		FString command;
		if (!ParseCommand(*message, name, command))
			return;

		const uint64 steam_id = ArkApi::IApiUtils::GetSteamIdFromController(player);
		if (!steam_id || !Permissions::IsPlayerHasPermission(steam_id, L"Cheat." + name))
		{
			ArkApi::GetApiUtils().SendChatMessage(player, settings->sender, L"{}", *settings->no_permissions);
			return;
		}

		auto* game_mode = ArkApi::GetApiUtils().GetShooterGameMode();
		if (!game_mode)
			return;

		auto player_ref = GetWeakReference(player);
		const FString player_name = ArkApi::IApiUtils::GetCharacterName(player);
		FString audit(fmt::format(*settings->log_message, *player_name, *command).c_str());
		game_mode->PrintToGameplayLog(&audit);
		player = player_ref.Get();
		if (!player)
			return;

		{
			const ScopedPrivileges privileges(player);
			FString result;
			static_cast<APlayerController*>(player)->ConsoleCommand(&result, &command, true);
		}

		if (settings->print_to_chat)
			ArkApi::GetApiUtils().SendServerMessageToAll(FColorList::Yellow, L"{}", *audit);
	}
}

extern "C" __declspec(dllexport) void Plugin_Init()
{
	if (settings)
		return;

	Log::Get().Init("AdminsPermissions");
	if (!ArkApi::Tools::IsPluginLoaded("Permissions"))
		throw std::runtime_error("AdminsPermissions requires Permissions.dll to be loaded first");
	auto next = std::make_unique<Settings>(ReadConfig());
	ArkApi::GetCommands().AddChatCommand("/cheat", &OnChatMessage);
	settings = std::move(next);
	game_thread_id.store(GetCurrentThreadId());
}

extern "C" __declspec(dllexport) void Plugin_Unload()
{
	if (!settings)
		return;

	ArkApi::GetCommands().RemoveChatCommand("/cheat");
	game_thread_id.store(0);
	settings.reset();
}
