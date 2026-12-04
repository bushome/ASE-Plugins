#include <algorithm>
#include <cmath>
#include <fstream>
#include <list>
#include <map>

#include <API/ARK/Ark.h>
#include <API/UE/Math/ColorList.h>

#include "json.hpp"

#pragma comment(lib, "ArkApi.lib")

namespace
{
	constexpr auto ReloadCommand = "CustomChat.Reload";

	enum class Display
	{
		ServerChat,
		ClientChat,
		Notification
	};

	struct Reply
	{
		std::wstring text;
		Display display;
		FLinearColor color{1.0f, 1.0f, 1.0f, 1.0f};
		float scale = 1.0f;
		float duration = 0.0f;
	};

	// AseApi compares command names case-insensitively, as does FString ordering.
	using Replies = std::map<FString, Reply>;
	Replies active_replies;
	std::list<FString> registered_commands;
	bool reload_registered = false;

	FLinearColor ReadColor(const nlohmann::json& entry)
	{
		const auto& values = entry.at("Color");
		if (!values.is_array() || values.size() != 4)
			throw std::runtime_error("Color must contain four RGBA numbers");
		float rgba[4];
		for (size_t i = 0; i < 4; ++i)
		{
			const auto& component = values.at(i);
			if (!component.is_number() || !std::isfinite(rgba[i] = component.get<float>()))
				throw std::runtime_error("Color must contain finite RGBA numbers");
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

	Replies ParseReplies(const nlohmann::json& config)
	{
		const auto& entries = config.at("ChatCommands");
		if (!entries.is_array())
			throw std::runtime_error("ChatCommands must be an array");

		Replies candidate;
		for (const auto& item : entries)
		{
			const auto name = ArkApi::Tools::Utf8Decode(item.at("Command").get<std::string>());
			if (name.empty() || name.find_first_of(L" \t\r\n") != std::wstring::npos ||
				name.find(L'\0') != std::wstring::npos)
				throw std::runtime_error("Command must be a single nonempty word");

			Reply reply{};
			reply.text = ArkApi::Tools::Utf8Decode(item.at("Reply").get<std::string>());
			const auto type = item.at("Type").get<std::string>();
			if (type == "ClientChat")
				reply.display = Display::ClientChat;
			else if (type == "ServerChat")
			{
				reply.display = Display::ServerChat;
				reply.color = ReadColor(item);
			}
			else if (type == "Notification")
			{
				reply.display = Display::Notification;
				reply.color = ReadColor(item);
				reply.scale = ReadDisplayValue(item, "DisplayScale");
				reply.duration = ReadDisplayValue(item, "DisplayTime");
			}
			else
				throw std::runtime_error("Unknown reply Type: " + type);
			if (!candidate.emplace(FString(name.c_str()), std::move(reply)).second)
				throw std::runtime_error("Duplicate command: " + item.at("Command").get<std::string>());
		}
		return candidate;
	}

	Replies ReadConfig()
	{
		const auto path = ArkApi::Tools::GetCurrentDir() + "/ArkApi/Plugins/CustomChat/config.json";
		std::ifstream file(path);
		if (!file)
			throw std::runtime_error("Can't open CustomChat config.json");
		return ParseReplies(nlohmann::json::parse(file));
	}

	void SendReply(AShooterPlayerController* player, const Reply& reply)
	{
		auto& api = ArkApi::GetApiUtils();
		switch (reply.display)
		{
		case Display::ServerChat:
			api.SendServerMessage(player, reply.color, reply.text.c_str());
			break;
		case Display::ClientChat:
			api.SendChatMessage(player, L"Server", reply.text.c_str());
			break;
		case Display::Notification:
			api.SendNotification(player, reply.color, reply.scale, reply.duration, nullptr, reply.text.c_str());
			break;
		}
	}

	void RegisterChatCommand(const FString& name)
	{
		ArkApi::GetCommands().AddChatCommand(name, [name](AShooterPlayerController* player, FString*, EChatSendMode::Type)
		{
			const auto reply = active_replies.find(name);
			if (reply != active_replies.end())
				SendReply(player, reply->second);
		});
	}

	void RemoveObsoleteCommands(std::list<FString>& names, const Replies& keep)
	{
		auto& commands = ArkApi::GetCommands();
		for (auto name = names.begin(); name != names.end();)
		{
			if (keep.find(*name) != keep.end())
			{
				++name;
				continue;
			}

			try
			{
				commands.RemoveChatCommand(*name);
				name = names.erase(name);
			}
			catch (const std::exception& error)
			{
				Log::GetLog()->error("CustomChat command cleanup failed: {}", error.what());
				++name;
			}
		}
	}

	void ApplyReplies(Replies candidate)
	{
		std::list<FString> to_register;
		for (const auto& [name, reply] : candidate)
		{
			if (std::find(registered_commands.begin(), registered_commands.end(), name) == registered_commands.end())
				to_register.push_back(name);
		}

		// Moving nodes after registration keeps successful registrations tracked without another allocation.
		std::list<FString> added;
		try
		{
			while (!to_register.empty())
			{
				RegisterChatCommand(to_register.front());
				added.splice(added.end(), to_register, to_register.begin());
			}
		}
		catch (...)
		{
			RemoveObsoleteCommands(added, active_replies);
			registered_commands.splice(registered_commands.end(), added);
			throw;
		}

		registered_commands.splice(registered_commands.end(), added);
		active_replies.swap(candidate);
		RemoveObsoleteCommands(registered_commands, active_replies);
	}

	void ReloadConfig(APlayerController* controller, FString*, bool)
	{
		auto* player = static_cast<AShooterPlayerController*>(controller);
		try
		{
			ApplyReplies(ReadConfig());
			ArkApi::GetApiUtils().SendServerMessage(player, FColorList::Green, "Reloaded config");
		}
		catch (const std::exception& error)
		{
			Log::GetLog()->error("CustomChat reload failed: {}", error.what());
			ArkApi::GetApiUtils().SendServerMessage(player, FColorList::Red, "Failed to reload config");
		}
	}

	void Unload()
	{
		if (reload_registered)
		{
			ArkApi::GetCommands().RemoveConsoleCommand(ReloadCommand);
			reload_registered = false;
		}
		active_replies.clear();
		RemoveObsoleteCommands(registered_commands, active_replies);
	}
}

extern "C" __declspec(dllexport) void Plugin_Init()
{
	if (reload_registered)
		return;

	Log::Get().Init("CustomChat");
	try
	{
		ApplyReplies(ReadConfig());
		ArkApi::GetCommands().AddConsoleCommand(ReloadCommand, &ReloadConfig);
		reload_registered = true;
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
