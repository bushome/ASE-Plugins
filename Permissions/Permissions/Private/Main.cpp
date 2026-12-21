#define _CRT_SECURE_NO_WARNINGS

#include "json.hpp"

#include "Database/SqlLiteDB.h"
#include "Database/MysqlDB.h"

#include "Main.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

#include "../Public/ArkPermissions.h"

#include "Hooks.h"
#include "Helper.h"
#include "MysqlGuards.h"
#include "PluginGuards.h"

#pragma comment(lib, "ArkApi.lib")

namespace Permissions
{
	nlohmann::json config;
	time_t lastDatabaseSyncTime = time(0);
	int SyncFrequency = 60;
	// Converts an hours argument ("1.5") to whole seconds. Throws std::out_of_range for negative values
	// or anything over ten years, so the callers' catch reports it as a parsing error.
	long HoursToSeconds(const FString& hours_str)
	{
		const double hours = std::stod(*hours_str);
		if (!(hours >= 0.0) || hours > 87600.0)
			throw std::out_of_range("hours must be between 0 and 87600");
		return static_cast<long>(hours * 3600.0);
	}


	FTribeData* GetTribeData(AShooterPlayerController* playerController)
	{
		if (!playerController)
			return nullptr;

		FTribeData* result = nullptr;
		auto playerState = reinterpret_cast<AShooterPlayerState*>(playerController->PlayerStateField());
		if (playerState)
		{
			result = playerState->MyTribeDataField();
		}
		return result;
	}

	int GetTribeId(AShooterPlayerController* playerController)
	{
		int tribeId = 0;

		auto playerState = reinterpret_cast<AShooterPlayerState*>(playerController->PlayerStateField());
		if (playerState)
		{
			FTribeData* tribeData = GetTribeData(playerController);
			if (tribeData)
				tribeId = tribeData->TribeIDField();
		}

		return tribeId;
	}

	TArray<FString> GetTribeDefaultGroups(FTribeData* tribeData) {
		TArray<FString> groups;
		if (tribeData) {
			auto world = ArkApi::GetApiUtils().GetWorld();
			if (!world)
				return groups;
			auto tribeId = tribeData->TribeIDField();
			auto Tribemates = tribeData->MembersPlayerDataIDField();
			const auto& player_controllers = world->PlayerControllerListField();
			int tribematesOnline = 0;
			for (TWeakObjectPtr<APlayerController> player_controller : player_controllers)
			{
				AShooterPlayerController* pc = static_cast<AShooterPlayerController*>(player_controller.Get());
				if (pc)
				{
					auto playerId = pc->GetLinkedPlayerID();
					if (Tribemates.Contains(playerId)) {
						tribematesOnline++;
					}
				}
			}
			groups.Add(FString::Format("TribeSize:{}", Tribemates.Num()));
			groups.Add(FString::Format("TribeOnline:{}", tribematesOnline));
		}
		return groups;
	}

	// AddPlayerToGroup
	std::optional<std::string> AddPlayerToGroup(const FString& cmd)
	{
		TArray<FString> parsed;
		cmd.ParseIntoArray(parsed, L" ", true);

		if (!parsed.IsValidIndex(2))
			return "Wrong syntax";

		uint64 steam_id;

		const FString group = *parsed[2];

		try
		{
			steam_id = std::stoull(*parsed[1]);
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Parsing error {}", __FILE__, __FUNCTION__, exception.what());
			return "Parsing error";
		}

		return AddPlayerToGroup(steam_id, group);
	}

	void AddPlayerToGroupCmd(APlayerController* player_controller, FString* cmd, bool)
	{
		const auto shooter_controller = static_cast<AShooterPlayerController*>(player_controller);

		auto error = AddPlayerToGroup(*cmd);
		if (!error.has_value())
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Green, "Successfully added player");
		else
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Red, error.value().c_str());
	}

	void AddPlayerToGroupRcon(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
	{
		auto error = AddPlayerToGroup(rcon_packet->Body);
		if (!error.has_value())
			SendRconReply(rcon_connection, rcon_packet->Id, "Successfully added player");
		else
			SendRconReply(rcon_connection, rcon_packet->Id, error.value().c_str());
	}

	// RemovePlayerFromGroup
	std::optional<std::string> RemovePlayerFromGroup(const FString& cmd)
	{
		TArray<FString> parsed;
		cmd.ParseIntoArray(parsed, L" ", true);

		if (!parsed.IsValidIndex(2))
			return "Wrong syntax";

		uint64 steam_id;

		const FString group = *parsed[2];

		try
		{
			steam_id = std::stoull(*parsed[1]);
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Parsing error {}", __FILE__, __FUNCTION__, exception.what());
			return "Parsing error";
		}

		return Permissions::RemovePlayerFromGroup(steam_id, group);
	}

	void RemovePlayerFromGroupCmd(APlayerController* player_controller, FString* cmd, bool)
	{
		const auto shooter_controller = static_cast<AShooterPlayerController*>(player_controller);

		auto error = RemovePlayerFromGroup(*cmd);
		if (!error.has_value())
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Green,
				"Successfully removed player");
		else
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Red, error.value().c_str());
	}

	void RemovePlayerFromGroupRcon(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
	{
		auto error = RemovePlayerFromGroup(rcon_packet->Body);
		if (!error.has_value())
			SendRconReply(rcon_connection, rcon_packet->Id, "Successfully removed player");
		else
			SendRconReply(rcon_connection, rcon_packet->Id, error.value().c_str());
	}

	// AddPlayerToTimedGroup
	std::optional<std::string> AddPlayerToTimedGroup(const FString& cmd)
	{
		TArray<FString> parsed;
		cmd.ParseIntoArray(parsed, L" ", true);

		if (!parsed.IsValidIndex(3))
			return "Wrong syntax, Should be Permissions.AddTimed <steam_id> <group> <hours> [delayHours]";

		long secs = 0;
		long delaySecs = 0;
		uint64 steam_id;

		const FString group = *parsed[2];

		try
		{
			steam_id = std::stoull(*parsed[1]);
			secs = HoursToSeconds(*parsed[3]);
			if (parsed.IsValidIndex(4)) {
				delaySecs = HoursToSeconds(*parsed[4]);
				secs += delaySecs;
			}
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Parsing error {}", __FILE__, __FUNCTION__, exception.what());
			return "Parsing error";
		}
		if (secs < 0 || delaySecs < 0) {
			return "Wrong syntax, Should be Permissions.AddTimed <steam_id> <group> <hours> [delayHours]";
		}

		return AddPlayerToTimedGroup(steam_id, group, secs, delaySecs);
	}

	void AddPlayerToTimedGroupCmd(APlayerController* player_controller, FString* cmd, bool)
	{
		const auto shooter_controller = static_cast<AShooterPlayerController*>(player_controller);

		auto error = AddPlayerToTimedGroup(*cmd);
		if (!error.has_value())
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Green, "Successfully added player to timed group.");
		else
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Red, error.value().c_str());
	}

	void AddPlayerToTimedGroupRcon(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
	{
		auto error = AddPlayerToTimedGroup(rcon_packet->Body);
		if (!error.has_value())
			SendRconReply(rcon_connection, rcon_packet->Id, "Successfully added player to timed group.");
		else
			SendRconReply(rcon_connection, rcon_packet->Id, error.value().c_str());
	}

	// RemovePlayerFromTimedGroup
	std::optional<std::string> RemovePlayerFromTimedGroup(const FString& cmd)
	{
		TArray<FString> parsed;
		cmd.ParseIntoArray(parsed, L" ", true);

		if (!parsed.IsValidIndex(2))
			return "Wrong syntax";

		uint64 steam_id = 0;

		const FString group = *parsed[2];

		try
		{
			steam_id = std::stoull(*parsed[1]);
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Parsing error {}", __FILE__, __FUNCTION__, exception.what());
			return "Parsing error";
		}

		return Permissions::RemovePlayerFromTimedGroup(steam_id, group);
	}

	void RemovePlayerFromTimedGroupCmd(APlayerController* player_controller, FString* cmd, bool)
	{
		const auto shooter_controller = static_cast<AShooterPlayerController*>(player_controller);

		auto error = RemovePlayerFromTimedGroup(*cmd);
		if (!error.has_value())
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Green, "Successfully removed player from timed group.");
		else
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Red, error.value().c_str());
	}

	void RemovePlayerFromTimedGroupRcon(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
	{
		auto error = RemovePlayerFromTimedGroup(rcon_packet->Body);
		if (!error.has_value())
			SendRconReply(rcon_connection, rcon_packet->Id, "Successfully removed player from timed group.");
		else
			SendRconReply(rcon_connection, rcon_packet->Id, error.value().c_str());
	}

	// AddTribeToGroup
	std::optional<std::string> AddTribeToGroup(const FString& cmd)
	{
		TArray<FString> parsed;
		cmd.ParseIntoArray(parsed, L" ", true);

		if (!parsed.IsValidIndex(2))
			return "Wrong syntax";

		int tribe_id;

		const FString group = *parsed[2];

		try
		{
			tribe_id = std::stoi(*parsed[1]);
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Parsing error {}", __FILE__, __FUNCTION__, exception.what());
			return "Parsing error";
		}

		return AddTribeToGroup(tribe_id, group);
	}

	void AddTribeToGroupCmd(APlayerController* player_controller, FString* cmd, bool)
	{
		const auto shooter_controller = static_cast<AShooterPlayerController*>(player_controller);

		auto error = AddTribeToGroup(*cmd);
		if (!error.has_value())
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Green, "Successfully added tribe");
		else
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Red, error.value().c_str());
	}

	void AddTribeToGroupRcon(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
	{
		auto error = AddTribeToGroup(rcon_packet->Body);
		if (!error.has_value())
			SendRconReply(rcon_connection, rcon_packet->Id, "Successfully added tribe");
		else
			SendRconReply(rcon_connection, rcon_packet->Id, error.value().c_str());
	}

	// RemoveTribeFromGroup
	std::optional<std::string> RemoveTribeFromGroup(const FString& cmd)
	{
		TArray<FString> parsed;
		cmd.ParseIntoArray(parsed, L" ", true);

		if (!parsed.IsValidIndex(2))
			return "Wrong syntax";

		int tribe_id;

		const FString group = *parsed[2];

		try
		{
			tribe_id = std::stoi(*parsed[1]);
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Parsing error {}", __FILE__, __FUNCTION__, exception.what());
			return "Parsing error";
		}

		return Permissions::RemoveTribeFromGroup(tribe_id, group);
	}

	void RemoveTribeFromGroupCmd(APlayerController* player_controller, FString* cmd, bool)
	{
		const auto shooter_controller = static_cast<AShooterPlayerController*>(player_controller);

		auto error = RemoveTribeFromGroup(*cmd);
		if (!error.has_value())
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Green,
				"Successfully removed tribe");
		else
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Red, error.value().c_str());
	}

	void RemoveTribeFromGroupRcon(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
	{
		auto error = RemoveTribeFromGroup(rcon_packet->Body);
		if (!error.has_value())
			SendRconReply(rcon_connection, rcon_packet->Id, "Successfully removed tribe");
		else
			SendRconReply(rcon_connection, rcon_packet->Id, error.value().c_str());
	}

	// AddTribeToTimedGroup
	std::optional<std::string> AddTribeToTimedGroup(const FString& cmd)
	{
		TArray<FString> parsed;
		cmd.ParseIntoArray(parsed, L" ", true);

		if (!parsed.IsValidIndex(3))
			return "Wrong syntax, Should be Permissions.AddTribeTimed <tribeId> <group> <hours> [delayHours]";

		long secs = 0;
		long delaySecs = 0;
		int tribe_id;

		const FString group = *parsed[2];

		try
		{
			tribe_id = std::stoi(*parsed[1]);
			secs = HoursToSeconds(*parsed[3]);
			if (parsed.IsValidIndex(4)) {
				delaySecs = HoursToSeconds(*parsed[4]);
				secs += delaySecs;
			}
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Parsing error {}", __FILE__, __FUNCTION__, exception.what());
			return "Parsing error";
		}
		if (secs < 0 || delaySecs < 0) {
			return "Wrong syntax, Should be Permissions.AddTribeTimed <tribeId> <group> <hours> [delayHours]";
		}

		return AddTribeToTimedGroup(tribe_id, group, secs, delaySecs);
	}

	void AddTribeToTimedGroupCmd(APlayerController* player_controller, FString* cmd, bool)
	{
		const auto shooter_controller = static_cast<AShooterPlayerController*>(player_controller);

		auto error = AddTribeToTimedGroup(*cmd);
		if (!error.has_value())
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Green, "Successfully added tribe to timed group.");
		else
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Red, error.value().c_str());
	}

	void AddTribeToTimedGroupRcon(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
	{
		auto error = AddTribeToTimedGroup(rcon_packet->Body);
		if (!error.has_value())
			SendRconReply(rcon_connection, rcon_packet->Id, "Successfully added tribe to timed group.");
		else
			SendRconReply(rcon_connection, rcon_packet->Id, error.value().c_str());
	}

	// RemoveTribeFromTimedGroup
	std::optional<std::string> RemoveTribeFromTimedGroup(const FString& cmd)
	{
		TArray<FString> parsed;
		cmd.ParseIntoArray(parsed, L" ", true);

		if (!parsed.IsValidIndex(2))
			return "Wrong syntax";

		int tribe_id = 0;

		const FString group = *parsed[2];

		try
		{
			tribe_id = std::stoi(*parsed[1]);
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Parsing error {}", __FILE__, __FUNCTION__, exception.what());
			return "Parsing error";
		}

		return Permissions::RemoveTribeFromTimedGroup(tribe_id, group);
	}

	void RemoveTribeFromTimedGroupCmd(APlayerController* player_controller, FString* cmd, bool)
	{
		const auto shooter_controller = static_cast<AShooterPlayerController*>(player_controller);

		auto error = RemoveTribeFromTimedGroup(*cmd);
		if (!error.has_value())
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Green, "Successfully removed tribe from timed group.");
		else
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Red, error.value().c_str());
	}

	void RemoveTribeFromTimedGroupRcon(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
	{
		auto error = RemoveTribeFromTimedGroup(rcon_packet->Body);
		if (!error.has_value())
			SendRconReply(rcon_connection, rcon_packet->Id, "Successfully removed tribe from timed group.");
		else
			SendRconReply(rcon_connection, rcon_packet->Id, error.value().c_str());
	}

	// AddGroup
	std::optional<std::string> AddGroupCommand(const FString& cmd)
	{
		TArray<FString> parsed;
		cmd.ParseIntoArray(parsed, L" ", true);

		if (!parsed.IsValidIndex(1))
			return "Wrong syntax";

		const FString group = *parsed[1];

		return Permissions::AddGroup(group);
	}

	void AddGroupCmd(APlayerController* player_controller, FString* cmd, bool)
	{
		const auto shooter_controller = static_cast<AShooterPlayerController*>(player_controller);

		auto error = AddGroupCommand(*cmd);
		if (!error.has_value())
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Green, "Successfully added group");
		else
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Red, error.value().c_str());
	}

	void AddGroupRcon(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
	{
		auto error = AddGroupCommand(rcon_packet->Body);
		if (!error.has_value())
			SendRconReply(rcon_connection, rcon_packet->Id, "Successfully added group");
		else
			SendRconReply(rcon_connection, rcon_packet->Id, error.value().c_str());
	}

	// RemoveGroup
	std::optional<std::string> RemoveGroupCommand(const FString& cmd)
	{
		TArray<FString> parsed;
		cmd.ParseIntoArray(parsed, L" ", true);

		if (!parsed.IsValidIndex(1))
			return "Wrong syntax";

		const FString group = *parsed[1];

		return Permissions::RemoveGroup(group);
	}

	void RemoveGroupCmd(APlayerController* player_controller, FString* cmd, bool)
	{
		const auto shooter_controller = static_cast<AShooterPlayerController*>(player_controller);

		auto error = RemoveGroupCommand(*cmd);
		if (!error.has_value())
			ArkApi::GetApiUtils().
			SendServerMessage(shooter_controller, FColorList::Green, "Successfully removed group");
		else
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Red, error.value().c_str());
	}

	void RemoveGroupRcon(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
	{
		auto error = RemoveGroupCommand(rcon_packet->Body);
		if (!error.has_value())
			SendRconReply(rcon_connection, rcon_packet->Id, "Successfully removed group");
		else
			SendRconReply(rcon_connection, rcon_packet->Id, error.value().c_str());
	}

	// GroupGrantPermission
	std::optional<std::string> GroupGrantPermission(const FString& cmd)
	{
		TArray<FString> parsed;
		cmd.ParseIntoArray(parsed, L" ", true);

		if (!parsed.IsValidIndex(2))
			return "Wrong syntax";

		const FString group = *parsed[1];
		const FString permission = *parsed[2];

		return Permissions::GroupGrantPermission(group, permission);
	}

	void GroupGrantPermissionCmd(APlayerController* player_controller, FString* cmd, bool)
	{
		const auto shooter_controller = static_cast<AShooterPlayerController*>(player_controller);

		auto error = GroupGrantPermission(*cmd);
		if (!error.has_value())
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Green,
				"Successfully granted permission");
		else
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Red, error.value().c_str());
	}

	void GroupGrantPermissionRcon(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
	{
		auto error = GroupGrantPermission(rcon_packet->Body);
		if (!error.has_value())
			SendRconReply(rcon_connection, rcon_packet->Id, "Successfully granted permission");
		else
			SendRconReply(rcon_connection, rcon_packet->Id, error.value().c_str());
	}

	// GroupRevokePermission
	std::optional<std::string> GroupRevokePermission(const FString& cmd)
	{
		TArray<FString> parsed;
		cmd.ParseIntoArray(parsed, L" ", true);

		if (!parsed.IsValidIndex(2))
			return "Wrong syntax";

		const FString group = *parsed[1];
		const FString permission = *parsed[2];

		return Permissions::GroupRevokePermission(group, permission);
	}

	void GroupRevokePermissionCmd(APlayerController* player_controller, FString* cmd, bool)
	{
		const auto shooter_controller = static_cast<AShooterPlayerController*>(player_controller);

		auto error = GroupRevokePermission(*cmd);
		if (!error.has_value())
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Green,
				"Successfully revoked permission");
		else
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Red, error.value().c_str());
	}

	void GroupRevokePermissionRcon(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
	{
		auto error = GroupRevokePermission(rcon_packet->Body);
		if (!error.has_value())
			SendRconReply(rcon_connection, rcon_packet->Id, "Successfully revoked permission");
		else
			SendRconReply(rcon_connection, rcon_packet->Id, error.value().c_str());
	}

	// PlayerGroups
	std::string getTimeLeft(long long secs, int intervalsToShow) {
		long long days, hours, mins;
		std::string timeLeft = "";
		long long secsLeft = secs;
		int shown = 0;
		if (secsLeft > 0) {
			days = secsLeft / 86400;
			if (days > 0 && intervalsToShow > shown) {
				if (timeLeft.size() > 0) timeLeft += ", ";
				timeLeft += fmt::format("{} Day{}", days, (days > 1 ? "s" : ""));
				secsLeft -= days * 86400;
				shown++;
			}
			hours = secsLeft / 3600;
			if (hours > 0 && intervalsToShow > shown) {
				if (timeLeft.size() > 0) timeLeft += ", ";
				timeLeft += fmt::format("{} Hr{}", hours, (hours > 1 ? "s" : ""));
				secsLeft -= hours * 3600;
				shown++;
			}
			mins = secsLeft / 60;
			if (mins > 0 && intervalsToShow > shown) {
				if (timeLeft.size() > 0) timeLeft += ", ";
				timeLeft += fmt::format("{} Min{}", mins, (mins > 1 ? "s" : ""));
				secsLeft -= mins * 60;
				shown++;
			}
			if (secsLeft > 0 && intervalsToShow > shown) {
				if (timeLeft.size() > 0) timeLeft += ", ";
				timeLeft += fmt::format("{} Sec{}", secsLeft, (secsLeft > 1 ? "s" : ""));
				shown++;
			}
		}
		return timeLeft;
	}

	FString GetTribeGroupsStr(FString tribeDefaults, int tribe_id, bool forChat) {
		if (!database->IsTribeExists(tribe_id))
			return "";

		CachedPermission permissions = database->HydrateTribeGroups(tribe_id);

		FString groups_str = tribeDefaults;
		for (int32 Index = 0; Index != permissions.Groups.Num(); ++Index) {
			if (groups_str.Len() > 0) groups_str += ", ";
			groups_str += permissions.Groups[Index];
		}
		auto nowSecs = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();

		for (int32 Index = 0; Index != permissions.TimedGroups.Num(); ++Index) {
			const TimedGroup& current_group = permissions.TimedGroups[Index];
			if (current_group.ExpireAtTime <= nowSecs) continue;
			if (groups_str.Len() > 0)
				groups_str += "\n";
			groups_str += current_group.GroupName;
			if (current_group.DelayUntilTime > 0 && current_group.DelayUntilTime > nowSecs) {
				auto diff = current_group.DelayUntilTime - nowSecs;
				groups_str += FString::Format(" - Activates in {}", getTimeLeft(diff, 2));
			}
			else if (current_group.ExpireAtTime > nowSecs) {
				auto diff = current_group.ExpireAtTime - nowSecs;
				groups_str += FString::Format(" - Ends in {}", getTimeLeft(diff, 2));
			}
		}
		if (groups_str.Len() > 0) {
			if (forChat) {
				groups_str = FString::Format("<RichColor Color=\"0.91, 0.85 , 0.09, 1\">Tribe Permissions: </>{}", groups_str.ToString());
			}
			else {
				groups_str = FString::Format("Tribe Permissions: {}", groups_str.ToString());
			}
		}
		return groups_str;
	}

	FString GetPlayerGroupsStr(uint64 steam_id, bool forChat) {
		if (!database->IsPlayerExists(steam_id))
			return "";

		CachedPermission permissions = database->HydratePlayerGroups(steam_id);

		FString groups_str;
		for (const FString& current_group : permissions.Groups)
		{
			if (groups_str.Len() > 0) groups_str += ", ";
			groups_str += current_group;
		}
		auto nowSecs = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();

		for (const TimedGroup& current_group : permissions.TimedGroups)
		{
			if (current_group.ExpireAtTime < nowSecs) continue;
			if (groups_str.Len() > 0)
				groups_str += "\n";
			groups_str += current_group.GroupName;
			if (current_group.DelayUntilTime > 0 && current_group.DelayUntilTime > nowSecs) {
				auto diff = current_group.DelayUntilTime - nowSecs;
				groups_str += FString::Format(" - Activates in {}", getTimeLeft(diff, 2));
			}
			else if (current_group.ExpireAtTime > nowSecs) {
				auto diff = current_group.ExpireAtTime - nowSecs;
				groups_str += FString::Format(" - Ends in {}", getTimeLeft(diff, 2));
			}
		}

		// Add the tribe groups of this player's own tribe (only known while they're online).
		AShooterPlayerController* shooter_pc = ArkApi::GetApiUtils().FindPlayerFromSteamId(steam_id);
		if (FTribeData* tribeData = Permissions::GetTribeData(shooter_pc))
		{
			const auto tribeId = tribeData->TribeIDField();
			if (tribeId > 0)
			{
				FString defaults = "";
				for (const auto& tribeGroup : GetTribeDefaultGroups(tribeData))
				{
					if (defaults.Len() > 0) defaults += ", ";
					defaults += tribeGroup;
				}
				FString tribeStr = GetTribeGroupsStr(defaults, tribeId, forChat);
				if (groups_str.Len() > 0 && tribeStr.Len() > 0)
					groups_str += "\n";
				groups_str += tribeStr;
			}
		}

		return groups_str;
	}

	FString PlayerGroups(const FString& cmd)
	{
		TArray<FString> parsed;
		cmd.ParseIntoArray(parsed, L" ", true);

		if (!parsed.IsValidIndex(1))
			return "";

		uint64 steam_id;

		try
		{
			steam_id = std::stoull(*parsed[1]);
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Parsing error {}", __FILE__, __FUNCTION__, exception.what());
			return "";
		}

		return GetPlayerGroupsStr(steam_id, false);
	}

	void PlayerGroupsCmd(APlayerController* player_controller, FString* cmd, bool)
	{
		const auto shooter_controller = static_cast<AShooterPlayerController*>(player_controller);

		const FString result = PlayerGroups(*cmd);
		ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::White, *result);
	}

	void PlayerGroupsRcon(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
	{
		const FString result = PlayerGroups(rcon_packet->Body);
		SendRconReply(rcon_connection, rcon_packet->Id, *result);
	}

	// TribeGroups
	FString TribeGroups(const FString& cmd)
	{
		TArray<FString> parsed;
		cmd.ParseIntoArray(parsed, L" ", true);

		if (!parsed.IsValidIndex(1))
			return "";

		int tribe_id;

		try
		{
			tribe_id = std::stoi(*parsed[1]);
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Parsing error {}", __FILE__, __FUNCTION__, exception.what());
			return "";
		}

		return GetTribeGroupsStr("", tribe_id, false);
	}

	void TribeGroupsCmd(APlayerController* player_controller, FString* cmd, bool)
	{
		const auto shooter_controller = static_cast<AShooterPlayerController*>(player_controller);

		const FString result = TribeGroups(*cmd);
		ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::White, *result);
	}

	void TribeGroupsRcon(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
	{
		const FString result = TribeGroups(rcon_packet->Body);
		SendRconReply(rcon_connection, rcon_packet->Id, *result);
	}

	// GroupPermissions
	FString GroupPermissions(const FString& cmd)
	{
		TArray<FString> parsed;
		cmd.ParseIntoArray(parsed, L" ", true);

		if (!parsed.IsValidIndex(1))
			return "";

		const FString group = *parsed[1];

		TArray<FString> permissions = database->GetGroupPermissions(group);

		FString permissions_str;

		for (const FString& current_perm : permissions)
		{
			permissions_str += current_perm + ",";
		}

		if (!permissions_str.IsEmpty())
			permissions_str.RemoveAt(permissions_str.Len() - 1);

		return permissions_str;
	}

	void GroupPermissionsCmd(APlayerController* player_controller, FString* cmd, bool)
	{
		const auto shooter_controller = static_cast<AShooterPlayerController*>(player_controller);

		const FString result = GroupPermissions(*cmd);
		ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::White, *result);
	}

	void GroupPermissionsRcon(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
	{
		const FString result = GroupPermissions(rcon_packet->Body);
		SendRconReply(rcon_connection, rcon_packet->Id, *result);
	}

	// ListGroups
	FString ListGroups()
	{
		FString groups;

		int i = 1;

		TArray<FString> all_groups = database->GetAllGroups();
		for (const auto& group : all_groups)
		{
			FString permissions;

			TArray<FString> group_permissions = database->GetGroupPermissions(group);
			for (const auto& permission : group_permissions)
			{
				permissions += permission + L"; ";
			}

			groups += FString::Format(L"{0}) {1} - {2}\n", i++, group.ToString(), permissions.ToString());
		}

		return groups;
	}

	void ListGroupsCmd(APlayerController* player_controller, FString* cmd, bool)
	{
		const auto shooter_controller = static_cast<AShooterPlayerController*>(player_controller);

		const FString result = ListGroups();
		ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::White, *result);
	}

	void ListGroupsRcon(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
	{
		const FString result = ListGroups();
		SendRconReply(rcon_connection, rcon_packet->Id, *result);
	}

	// Chat commands
	void ShowMyGroupsChat(AShooterPlayerController* player_controller, FString*, EChatSendMode::Type)
	{
		const uint64 steam_id = ArkApi::IApiUtils::GetSteamIdFromController(player_controller);

		FString groups_str = GetPlayerGroupsStr(steam_id, true);
		if (const auto reason = database ? database->UnavailableReason() : std::nullopt)
			groups_str = FString(reason->c_str()) + L"\n" + groups_str;

		ArkApi::GetApiUtils().SendChatMessage(player_controller, L"Permissions", L"{}", *groups_str);
	}

	std::atomic<bool> syncInProgress{ false };
	std::atomic<bool> syncRetryPending{ false };

	// The sync thread and what it waits on. The game thread asks for work through it; the thread waits
	// on the condition variable, so it costs nothing while idle.
	struct SyncWorker
	{
		std::mutex mutex;
		std::condition_variable_any wake;
		bool requested = false;
		std::vector<uint64> new_players; // logged-in players not yet in the cache
		std::jthread thread;
	};

	// Everything Permissions registers or starts. Members are destroyed in reverse order: the
	// commands and the timer are removed first, then the hooks, then the worker is stopped and
	// joined. The database itself (Permissions::database) is reset after this in Plugin_Unload.
	struct AdminOutageNotice
	{
		TWeakObjectPtr<APlayerController> player;
		std::chrono::steady_clock::time_point due;
		bool sent;
	};

	struct PluginState
	{
		SyncWorker sync;
		Hooks::Installed hooks;
		std::vector<AdminOutageNotice> outage_notices; // game thread only
		std::vector<PluginGuards::Registration> registrations;
	};

	// Set only once Plugin_Init has fully succeeded. Timer callbacks treat null as "not running".
	std::unique_ptr<PluginState> state;

	void LogDatabaseSyncFailure(const char* stage, const char* reason) noexcept
	{
		try
		{
			Log::GetLog()->error("Permissions database sync {}: {}", stage, reason);
		}
		catch (...)
		{
			OutputDebugStringA("Permissions database sync failed");
		}
	}

	void RunDatabaseSync() noexcept
	{
		struct ResetSyncFlag
		{
			~ResetSyncFlag() { syncInProgress.store(false); }
		} reset;
		try
		{
			// A failed read is retried on the next timer tick rather than after a full ClusterSyncTime
			syncRetryPending.store(!database->Init());
		}
		catch (const std::exception& error)
		{
			LogDatabaseSyncFailure("failed", error.what());
		}
		catch (...)
		{
			LogDatabaseSyncFailure("failed", "unknown exception");
		}
	}

	// Body of the sync thread. Waits for a request, runs the sync, and returns when the thread is
	// asked to stop. With MySQL the thread registers with libmariadb for its whole life and closes
	// its own sync connection before it unregisters.
	void SyncLoop(std::stop_token stop, SyncWorker& worker, bool use_mysql)
	{
		std::optional<PluginGuards::MysqlThreadScope> mysql_thread;
		if (use_mysql)
			mysql_thread.emplace();

		struct CloseSyncConnection
		{
			~CloseSyncConnection()
			{
				if (database)
					database->CloseSyncConnection();
			}
		} close_sync;

		while (true)
		{
			std::vector<uint64> players;
			bool sync = false;
			{
				std::unique_lock lock(worker.mutex);
				if (!worker.wake.wait(lock, stop, [&worker] { return worker.requested || !worker.new_players.empty(); }))
					return; // stop requested
				players.swap(worker.new_players);
				sync = std::exchange(worker.requested, false);
			}

			// New players first, so a sync that follows already sees their rows.
			for (const uint64 steam_id : players)
			{
				PluginGuards::Guarded("Permissions new player", [steam_id]
				{
					if (!database->EnsurePlayer(steam_id))
						Log::GetLog()->error("Permissions: couldn't add player {}", steam_id);
				}, [] {});
			}

			if (sync)
				RunDatabaseSync();
		}
	}

	void RequestNewPlayer(uint64 steam_id)
	{
		if (!state)
			return; // not running; the player is queued again on their next login

		auto& worker = state->sync;
		{
			std::lock_guard lock(worker.mutex);
			if (std::find(worker.new_players.begin(), worker.new_players.end(), steam_id) != worker.new_players.end())
				return;
			worker.new_players.push_back(steam_id);
		}
		worker.wake.notify_one();
	}

	// Do not send during ClientNotifyAdmin: the client may still be loading, and the RPC
	// is not guaranteed to fire on every reconnect. Track weak controller identities so a
	// reconnect gets a fresh notice and no disconnected controller is retained.
	void NotifyAdminsOfOutage()
	{
		if (!state || !database)
			return;
		auto& notices = state->outage_notices;
		const auto reason = database->UnavailableReason();
		if (!reason)
		{
			notices.clear(); // rearm for the next outage
			return;
		}
		auto* world = ArkApi::GetApiUtils().GetWorld();
		if (!world)
			return;
		const auto now = std::chrono::steady_clock::now();
		std::vector<AdminOutageNotice> current;
		for (auto controller : world->PlayerControllerListField())
		{
			auto* pc = static_cast<AShooterPlayerController*>(controller.Get());
			if (!pc || !pc->PlayerStateField() || !pc->HasClientLoadedCurrentWorld())
				continue;
			const uint64 steam_id = ArkApi::IApiUtils::GetSteamIdFromController(pc);
			const bool cached_admin = steam_id != 0 && database->GetPlayerGroups(steam_id).Contains(FString("Admins"));
			if (!pc->bIsAdmin()() && !cached_admin)
				continue;
			const auto it = std::find_if(notices.begin(), notices.end(), [pc](const auto& entry)
			{
				auto player = entry.player; // SDK weak-pointer Get() is non-const
				return player.Get() == pc;
			});
			auto& entry = current.emplace_back(it == notices.end() ?
				AdminOutageNotice{controller, now + std::chrono::seconds(5), false} : *it);
			if (!entry.sent && now >= entry.due)
			{
				const FString notice(reason->c_str());
				ArkApi::GetApiUtils().SendServerMessage(pc, FColorList::Red, L"{}", *notice);
				entry.sent = true;
			}
		}
		notices = std::move(current); // forget disconnected or no-longer-admin players
	}

	void DatabaseSync()
	{
		PluginGuards::Guarded("Permissions outage notices", NotifyAdminsOfOutage, [] {});
		DrainPermissionNotifications();
		if (!state || (!syncRetryPending && difftime(time(0), lastDatabaseSyncTime) < SyncFrequency))
			return;
		lastDatabaseSyncTime = time(0);

		// Keep at most one sync queued or active.
		bool expected = false;
		if (!syncInProgress.compare_exchange_strong(expected, true))
			return;
		syncRetryPending.store(false);

		auto& worker = state->sync;
		{
			std::lock_guard lock(worker.mutex);
			worker.requested = true;
		}
		worker.wake.notify_one();
	}

	// Reads config.json. On failure, logs why and returns false, leaving the current settings untouched.
	// Reload applies ClusterSyncTime only; database connection settings take effect at startup.
	bool ReadConfig()
	{
		try
		{
			std::ifstream file{ GetConfigPath() };
			if (!file.is_open())
			{
				Log::GetLog()->error("Can't open config.json");
				return false;
			}

			nlohmann::json loaded;
			file >> loaded;
			if (!loaded.is_object())
			{
				Log::GetLog()->error("config.json must contain a JSON object");
				return false;
			}

			const int sync_frequency = (std::max)(loaded.value("ClusterSyncTime", 60), 20);
			config = std::move(loaded);
			SyncFrequency = sync_frequency;
			return true;
		}
		catch (const std::exception& error)
		{
			Log::GetLog()->error("Can't read config.json: {}", error.what());
			return false;
		}
	}

	void ReloadConfig(APlayerController* player_controller, FString* /*unused*/, bool /*unused*/)
	{
		auto* shooter_controller = static_cast<AShooterPlayerController*>(player_controller);
		if (ReadConfig())
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Green, "Reloaded config");
		else
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, FColorList::Red, "Failed to reload config, kept the current settings");
	}

	void ReloadConfigRcon(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld* /*unused*/)
	{
		if (ReadConfig())
			SendRconReply(rcon_connection, rcon_packet->Id, "Reloaded config");
		else
			SendRconReply(rcon_connection, rcon_packet->Id, "Failed to reload config, kept the current settings (see the Permissions log)");
	}

	bool UseMySqlBackend(const nlohmann::json& settings)
	{
		const auto use_mysql = settings.find("UseMysql");
		if (use_mysql != settings.end() && !use_mysql->is_boolean())
			throw std::runtime_error("config.json: UseMysql must be true or false");

		const auto legacy = settings.find("Database");
		if (legacy == settings.end())
			return use_mysql != settings.end() && use_mysql->get<bool>();

		if (*legacy != "mysql" && *legacy != "sqlite")
			throw std::runtime_error("config.json: Database must be \"mysql\" or \"sqlite\"");

		const bool legacy_mysql = *legacy == "mysql";
		if (use_mysql != settings.end() && use_mysql->get<bool>() != legacy_mysql)
			throw std::runtime_error("config.json: UseMysql and Database disagree; remove the legacy Database setting");

		return legacy_mysql;
	}

	// SqliteFastCommits: optional, default false (synchronous=FULL). Must be a boolean if present.
	bool SqliteFastCommits(const nlohmann::json& settings)
	{
		const auto fast = settings.find("SqliteFastCommits");
		if (fast == settings.end())
			return false;
		if (!fast->is_boolean())
			throw std::runtime_error("config.json: SqliteFastCommits must be true or false");
		return fast->get<bool>();
	}

	// Reads the config, opens the database and builds everything Permissions registers. Returns the
	// state only if every step succeeded; if one throws, what was already registered is removed again
	// as the local state unwinds.
	std::unique_ptr<PluginState> Load()
	{
		Log::Get().Init("Permission");

		if (!ReadConfig())
			throw std::runtime_error("Permissions requires a readable, valid config.json");

		const bool use_mysql = UseMySqlBackend(config);
		if (use_mysql)
		{
			database = std::make_unique<MySql>(
				config.value("MysqlHost", ""),
				config.value("MysqlUser", ""),
				config.value("MysqlPass", ""),
				config.value("MysqlDB", ""),
				config.value("MysqlPort", 3306),
				config.value("MysqlPlayersTable", "Players"),
				config.value("MysqlGroupsTable", "PermissionGroups"),
				config.value("MysqlTribesTable", "TribePermissions"));
		}
		else
		{
			database = std::make_unique<SqlLite>(config.value("DbPathOverride", ""), SqliteFastCommits(config));
		}

		database->Init();
		lastDatabaseSyncTime = time(0);

		auto built = std::make_unique<PluginState>();

		// The worker only touches the SyncWorker it is given, which outlives it: the thread is that
		// object's last member, so it is joined before the rest of it is destroyed.
		SyncWorker* worker = &built->sync;
		worker->thread = PluginGuards::StartThread("Permissions sync",
			[worker, use_mysql](std::stop_token stop) { SyncLoop(stop, *worker, use_mysql); });

		built->hooks = Hooks::Install();

		auto& registrations = built->registrations;
		registrations.reserve(40);

		registrations.push_back(PluginGuards::ConsoleCommand("Permissions.Add", &AddPlayerToGroupCmd));
		registrations.push_back(PluginGuards::ConsoleCommand("Permissions.Remove", &RemovePlayerFromGroupCmd));
		registrations.push_back(PluginGuards::ConsoleCommand("Permissions.RemoveTimed", &RemovePlayerFromTimedGroupCmd));
		registrations.push_back(PluginGuards::ConsoleCommand("Permissions.AddTimed", &AddPlayerToTimedGroupCmd));
		registrations.push_back(PluginGuards::ConsoleCommand("Permissions.AddGroup", &AddGroupCmd));
		registrations.push_back(PluginGuards::ConsoleCommand("Permissions.RemoveGroup", &RemoveGroupCmd));
		registrations.push_back(PluginGuards::ConsoleCommand("Permissions.Grant", &GroupGrantPermissionCmd));
		registrations.push_back(PluginGuards::ConsoleCommand("Permissions.Revoke", &GroupRevokePermissionCmd));
		registrations.push_back(PluginGuards::ConsoleCommand("Permissions.PlayerGroups", &PlayerGroupsCmd));
		registrations.push_back(PluginGuards::ConsoleCommand("Permissions.GroupPermissions", &GroupPermissionsCmd));
		registrations.push_back(PluginGuards::ConsoleCommand("Permissions.ListGroups", &ListGroupsCmd));
		registrations.push_back(PluginGuards::ConsoleCommand("Permissions.Reload", &ReloadConfig));

		registrations.push_back(PluginGuards::ConsoleCommand("Permissions.AddTribe", &AddTribeToGroupCmd));
		registrations.push_back(PluginGuards::ConsoleCommand("Permissions.RemoveTribe", &RemoveTribeFromGroupCmd));
		registrations.push_back(PluginGuards::ConsoleCommand("Permissions.RemoveTribeTimed", &RemoveTribeFromTimedGroupCmd));
		registrations.push_back(PluginGuards::ConsoleCommand("Permissions.AddTribeTimed", &AddTribeToTimedGroupCmd));
		registrations.push_back(PluginGuards::ConsoleCommand("Permissions.TribeGroups", &TribeGroupsCmd));

		registrations.push_back(PluginGuards::RconCommand("Permissions.Add", &AddPlayerToGroupRcon));
		registrations.push_back(PluginGuards::RconCommand("Permissions.Remove", &RemovePlayerFromGroupRcon));
		registrations.push_back(PluginGuards::RconCommand("Permissions.AddTimed", &AddPlayerToTimedGroupRcon));
		registrations.push_back(PluginGuards::RconCommand("Permissions.RemoveTimed", &RemovePlayerFromTimedGroupRcon));
		registrations.push_back(PluginGuards::RconCommand("Permissions.AddGroup", &AddGroupRcon));
		registrations.push_back(PluginGuards::RconCommand("Permissions.RemoveGroup", &RemoveGroupRcon));
		registrations.push_back(PluginGuards::RconCommand("Permissions.Grant", &GroupGrantPermissionRcon));
		registrations.push_back(PluginGuards::RconCommand("Permissions.Revoke", &GroupRevokePermissionRcon));
		registrations.push_back(PluginGuards::RconCommand("Permissions.PlayerGroups", &PlayerGroupsRcon));
		registrations.push_back(PluginGuards::RconCommand("Permissions.GroupPermissions", &GroupPermissionsRcon));
		registrations.push_back(PluginGuards::RconCommand("Permissions.ListGroups", &ListGroupsRcon));
		registrations.push_back(PluginGuards::RconCommand("Permissions.Reload", &ReloadConfigRcon));

		registrations.push_back(PluginGuards::RconCommand("Permissions.AddTribe", &AddTribeToGroupRcon));
		registrations.push_back(PluginGuards::RconCommand("Permissions.RemoveTribe", &RemoveTribeFromGroupRcon));
		registrations.push_back(PluginGuards::RconCommand("Permissions.AddTribeTimed", &AddTribeToTimedGroupRcon));
		registrations.push_back(PluginGuards::RconCommand("Permissions.RemoveTribeTimed", &RemoveTribeFromTimedGroupRcon));
		registrations.push_back(PluginGuards::RconCommand("Permissions.TribeGroups", &TribeGroupsRcon));

		registrations.push_back(PluginGuards::ChatCommand("/groups", &ShowMyGroupsChat));

		registrations.push_back(PluginGuards::TimerCallback("DatabaseSync", &DatabaseSync));

		return built;
	}
}

extern "C" __declspec(dllexport) void Plugin_Init()
{
	if (Permissions::state)
		return;

	Permissions::SetPermissionCallbackThread();

	// Plugin_Init is extern "C", so no exception may leave it. A failed startup is logged and rolled
	// back here instead: Load's local state has already removed its registrations and joined the
	// worker, and the database is closed. The plugin then stays loaded but inactive.
	PluginGuards::Guarded("Permissions startup", []
	{
		Permissions::state = Permissions::Load();
	}, []
	{
		Permissions::ClearPermissionCallbacks();
		Permissions::database.reset();
	});
}

extern "C" __declspec(dllexport) void Plugin_Unload()
{
	// Removes the commands, timer and hooks, then stops and joins the sync worker.
	Permissions::state.reset();
	Permissions::ClearPermissionCallbacks();
	Permissions::database.reset();
}
