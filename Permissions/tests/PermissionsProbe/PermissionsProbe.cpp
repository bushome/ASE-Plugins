// PermissionsProbe: logs Permissions 3.0 group change notifications and exercises permission callbacks that
// remove themselves or throw. Test servers only. See README.md.
#include <bit>

#include <ArkPermissions.h>

#include <stdexcept>
#include <string>

#pragma comment(lib, "ArkApi.lib")
#pragma comment(lib, "Permissions.lib")

namespace
{
	constexpr auto command = "PermissionsProbe";
	const FString subscriber = L"PermissionsProbe";
	const FString self_remove = L"PermissionsProbe.SelfRemove";
	const FString after = L"PermissionsProbe.After";
	const FString thrower = L"PermissionsProbe.Throw";

	void OnGroupsUpdated(uint64 steam_id, int tribe_id)
	{
		Log::GetLog()->info("PermissionsProbe: groups updated steam_id={} tribe_id={}", steam_id, tribe_id);
	}

	void OnGroupsUpdatedDetailed(uint64 steam_id, int tribe_id, const FString& group, bool added, bool timed, bool tribe_group)
	{
		Log::GetLog()->info("PermissionsProbe: detailed steam_id={} tribe_id={} group={} added={} timed={} tribe_group={}",
			steam_id, tribe_id, group.ToString(), added, timed, tribe_group);
	}

	// Removes itself while Permissions is walking the callback list
	TArray<FString> SelfRemovingCallback(uint64*, int*)
	{
		Permissions::RemovePlayerPermissionCallback(self_remove);
		Log::GetLog()->info("PermissionsProbe: self-removing callback ran and removed itself");
		return {};
	}

	// Registered after the self-removing one: it must still run in the same lookup
	TArray<FString> AfterCallback(uint64*, int*)
	{
		Log::GetLog()->info("PermissionsProbe: callback after the self-removing one ran");
		TArray<FString> groups;
		groups.Add(L"ProbeGroup");
		return groups;
	}

	TArray<FString> ThrowingCallback(uint64*, int*)
	{
		throw std::runtime_error("PermissionsProbe intentional callback exception");
	}

	std::string GroupList(uint64 steam_id)
	{
		std::string text;
		for (const auto& group : Permissions::GetPlayerGroups(steam_id))
		{
			if (!text.empty())
				text += ", ";
			text += group.ToString();
		}
		return text.empty() ? "(none)" : text;
	}

	void RemoveProbeCallbacks()
	{
		Permissions::RemovePlayerPermissionCallback(self_remove);
		Permissions::RemovePlayerPermissionCallback(after);
		Permissions::RemovePlayerPermissionCallback(thrower);
	}

	void Rcon(RCONClientConnection* connection, RCONPacket* packet, UWorld*)
	{
		TArray<FString> parts;
		packet->Body.ParseIntoArray(parts, L" ", true);

		std::string reply = "Usage: PermissionsProbe selfremove|throw|clear <SteamID>";
		if (parts.Num() == 3)
		{
			const uint64 steam_id = std::stoull(parts[2].ToString());
			if (parts[1].Equals(L"selfremove", ESearchCase::IgnoreCase))
			{
				RemoveProbeCallbacks();
				Permissions::AddPlayerPermissionCallback(self_remove, false, false, false, &SelfRemovingCallback);
				Permissions::AddPlayerPermissionCallback(after, false, false, false, &AfterCallback);
				reply = "selfremove: groups " + GroupList(steam_id) + " | again: " + GroupList(steam_id);
				// Left registered, it would run (and log) on every group lookup on the server
				RemoveProbeCallbacks();
			}
			else if (parts[1].Equals(L"throw", ESearchCase::IgnoreCase))
			{
				RemoveProbeCallbacks();
				Permissions::AddPlayerPermissionCallback(thrower, false, false, false, &ThrowingCallback);
				reply = "throw: groups " + GroupList(steam_id);
				RemoveProbeCallbacks();
			}
			else if (parts[1].Equals(L"clear", ESearchCase::IgnoreCase))
			{
				RemoveProbeCallbacks();
				reply = "clear: groups " + GroupList(steam_id);
			}
		}

		Log::GetLog()->info("PermissionsProbe: {}", reply);
		FString text(reply.c_str());
		connection->SendMessageW(packet->Id, 0, &text);
	}
}

extern "C" __declspec(dllexport) void Plugin_Init()
{
	Log::Get().Init("PermissionsProbe");
	Permissions::SubscribePermissionGroupUpdatedCallback(subscriber, &OnGroupsUpdated);
	Permissions::SubscribePermissionGroupUpdatedDetailedCallback(subscriber, &OnGroupsUpdatedDetailed);
	ArkApi::GetCommands().AddRconCommand(command, &Rcon);
	Log::GetLog()->info("PermissionsProbe: subscribed to group change notifications");
}

extern "C" __declspec(dllexport) void Plugin_Unload()
{
	ArkApi::GetCommands().RemoveRconCommand(command);
	RemoveProbeCallbacks();
	Permissions::UnSubscribePermissionGroupUpdatedCallback(subscriber);
	Permissions::UnSubscribePermissionGroupUpdatedDetailedCallback(subscriber);
}
