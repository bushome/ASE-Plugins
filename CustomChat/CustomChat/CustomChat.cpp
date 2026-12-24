#include <cmath>
#include <fstream>
#include <map>
#include <memory>

#include <API/ARK/Ark.h>
#include <API/UE/Math/ColorList.h>

#include "PluginGuards.h"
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
	using ChatCommands = std::map<FString, PluginGuards::Registration>;

	struct PluginState
	{
		Replies replies;
		ChatCommands chat_commands;
		PluginGuards::Registration reload_command;
	};

	std::unique_ptr<PluginState> state;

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

	PluginGuards::Registration RegisterChatCommand(const FString& name)
	{
		return PluginGuards::ChatCommand(name, [name](AShooterPlayerController* player, FString*, EChatSendMode::Type)
		{
			if (!state)
				return;
			const auto reply = state->replies.find(name);
			if (reply != state->replies.end())
				SendReply(player, reply->second);
		});
	}

	void ApplyReplies(PluginState& target, Replies candidate)
	{
		// If a registration fails, this map takes the ones already made back out and the old replies stay in use.
		ChatCommands added;
		for (const auto& [name, reply] : candidate)
		{
			if (!target.chat_commands.contains(name))
				added.emplace(name, RegisterChatCommand(name));
		}

		// Nothing below can fail: nodes are moved, not copied.
		target.chat_commands.merge(added);
		target.replies.swap(candidate);
		std::erase_if(target.chat_commands, [&target](const auto& command) { return !target.replies.contains(command.first); });
	}

	void ReloadConfig(APlayerController* controller, FString*, bool)
	{
		auto* player = static_cast<AShooterPlayerController*>(controller);
		try
		{
			if (!state)
				return;
			ApplyReplies(*state, ReadConfig());
			ArkApi::GetApiUtils().SendServerMessage(player, FColorList::Green, "Reloaded config");
		}
		catch (const std::exception& error)
		{
			Log::GetLog()->error("CustomChat reload failed: {}", error.what());
			ArkApi::GetApiUtils().SendServerMessage(player, FColorList::Red, "Failed to reload config");
		}
	}
}

extern "C" __declspec(dllexport) void Plugin_Init()
{
	if (state)
		return;

	Log::Get().Init("CustomChat");
	auto next = std::make_unique<PluginState>();
	ApplyReplies(*next, ReadConfig());
	next->reload_command = PluginGuards::ConsoleCommand(ReloadCommand, &ReloadConfig);
	state = std::move(next);
}

extern "C" __declspec(dllexport) void Plugin_Unload()
{
	state.reset();
}
