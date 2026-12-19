#pragma once

// The bundled mysql++11 wrapper passes size_t lengths to the C API's unsigned long parameters.
#pragma warning(push)
#pragma warning(disable: 4267)
#include <mysql++11.h>
#pragma warning(pop)

#include "IDatabase.h"

#include <atomic>
#include <ctime>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

class MySql : public IDatabase
{
public:
	explicit MySql(std::string server, std::string username, std::string password, std::string db_name, const unsigned int port,
		std::string table_players, std::string table_groups, std::string table_tribes)
		: table_players_(move(table_players)), table_tribes_(move(table_tribes)),
		table_groups_(move(table_groups))
	{
		try
		{
			daotk::mysql::connect_options options;
			options.server = move(server);
			options.username = move(username);
			options.password = move(password);
			options.dbname = move(db_name);
			options.autoreconnect = true;
			options.timeout = 30;
			options.port = port;
			// Without these a MariaDB server that stops answering mid-query would block the calling thread
			// indefinitely; game-thread writes would freeze the server.
			options.read_timeout = 10;
			options.write_timeout = 10;
			options_ = options;

			// If the database can't be reached now, the sync thread keeps trying: it opens this connection and
			// creates the tables once it can, and admins are told at login until then.
			auto connection = std::make_shared<daotk::mysql::connection>();
			if (connection->open(options_))
			{
				db_.store(connection);
				tables_ready_ = SetupTables(*connection);
				if (!tables_ready_)
					MarkUnavailable(std::string("couldn't create the Permissions tables: ") + connection->error_message());
			}
			else
				MarkUnavailable(connection->open_error());
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->critical("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
		}
	}

	bool IsFieldExists(std::string tableName, std::string fieldName) override
	{
		try
		{
			auto result = Db()->query(fmt::format(
				"SHOW COLUMNS FROM {} LIKE '{}';",
				tableName, fieldName)).count();
			return result > 0;
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({}) Unexpected DB error {}", __FUNCTION__, exception.what());
			return false;
		}
	}

	bool IsPlayerExists(uint64 steam_id) override
	{
		std::lock_guard<std::mutex> lg(playersMutex);
		if (permissionPlayers.find(steam_id) == permissionPlayers.end())
			return false;

		return true;
	}

	// Game thread, for a player who is not in the cache: creates their row if it is missing and loads it.
	// The row may already exist from another map that this one hasn't synced yet. Loading it keeps the
	// write that follows (AddPlayerToGroup, for example) from replacing their groups with only the new one.
	bool AddPlayer(uint64 steam_id) override
	{
		const LocalWrite write(*this);
		try
		{
			auto row = CreateAndReadPlayer(*Db(), steam_id);
			if (!row)
				return false;

			std::lock_guard<std::mutex> lg(playersMutex);
			permissionPlayers[steam_id] = std::move(*row);
			return true;
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return false;
		}
	}

	bool IsGroupExists(const FString& group) override
	{
		std::lock_guard<std::mutex> lg(groupsMutex);
		if (permissionGroups.find(group.ToString()) == permissionGroups.end())
			return false;

		return true;
	}

	TArray<FString> GetPlayerGroups(uint64 steam_id, bool includeTimed = true) override
	{
		TArray<FString> groups;

		if (IsPlayerExists(steam_id))
		{
			std::lock_guard<std::mutex> lg(playersMutex);
			if (includeTimed)
			{
				auto nowSecs = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
				groups = permissionPlayers[steam_id].getGroups(nowSecs);
			}
			else
			{
				groups = permissionPlayers[steam_id].Groups;
			}
		}

		return groups;
	}

	CachedPermission HydratePlayerGroups(uint64 steam_id) override
	{
		std::lock_guard<std::mutex> lg(playersMutex);
		return permissionPlayers[steam_id];
	}

	TArray<FString> GetGroupPermissions(const FString& group) override
	{
		if (group.IsEmpty())
			return {};

		TArray<FString> permissions;

		if (IsGroupExists(group))
		{
			std::lock_guard<std::mutex> lg(groupsMutex);
			FString permissions_fstr(permissionGroups[group.ToString()]);
			permissions_fstr.ParseIntoArray(permissions, L",", true);
		}

		return permissions;
	}

	TArray<FString> GetAllGroups() override
	{
		TArray<FString> all_groups;
		std::unordered_map<std::string, std::string> localGroups;

		{
			std::lock_guard lock(groupsMutex);
			localGroups = permissionGroups;
		}

		for (auto& group : localGroups)
		{
			all_groups.Add(group.first.c_str());
		}

		return all_groups;
	}

	TArray<uint64> GetGroupMembers(const FString& group) override
	{
		TArray<uint64> members;
		std::unordered_map<uint64, CachedPermission> localPlayers;

		{
			std::lock_guard lock(playersMutex);
			localPlayers = permissionPlayers;
		}

		for (auto& players : localPlayers)
		{
			if (Permissions::IsPlayerInGroup(players.first, group))
				members.Add(players.first);
		}

		return members;
	}

	std::optional<std::string> AddPlayerToGroup(uint64 steam_id, const FString& group) override
	{
		const LocalWrite write(*this);
		if (!IsPlayerExists(steam_id))
			AddPlayer(steam_id);

		if (!IsGroupExists(group))
			return  "Group does not exist";

		// Pelayori 29-07-2025: Permissions::IsPlayerInGroup returns also timed permissions so we can't use it to determine if the player is permanently in the group.
		TArray<FString> groups = GetPlayerGroups(steam_id, false);
		if (groups.Contains(group))
			return "Player was already added";

		try
		{
			groups.AddUnique(group);

			FString query_groups("");

			for (const FString& group_name : groups)
				query_groups += group_name + ",";

			const bool updated = Db()->query(fmt::format("UPDATE {} SET PermissionGroups = '{}' WHERE SteamId = {};", table_players_, Esc(query_groups.ToString()), steam_id));
			if (!updated)
			{
				return "Unexpected DB error";
			}
			else
			{
				std::lock_guard<std::mutex> lg(playersMutex);
				permissionPlayers[steam_id].Groups.AddUnique(group);
			}
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return "Unexpected DB error";
		}

		return {};
	}

	std::optional<std::string> RemovePlayerFromGroup(uint64 steam_id, const FString& group) override
	{
		const LocalWrite write(*this);
		if (!IsPlayerExists(steam_id) || !IsGroupExists(group))
			return "Player or group does not exist";

		if (!Permissions::IsPlayerInGroup(steam_id, group))
			return "Player is not in group";

		TArray<FString> groups = GetPlayerGroups(steam_id, false);

		FString new_groups;

		for (const FString& current_group : groups)
		{
			if (current_group != group)
				new_groups += current_group + ",";
		}

		try
		{
			const bool updated = Db()->query(fmt::format("UPDATE {} SET PermissionGroups = '{}' WHERE SteamId = {};", table_players_, Esc(new_groups.ToString()), steam_id));
			if (!updated)
			{
				return "Unexpected DB error";
			}
			else
			{
				std::lock_guard<std::mutex> lg(playersMutex);
				permissionPlayers[steam_id].Groups.Remove(group);
			}
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return "Unexpected DB error";
		}

		return {};
	}

	std::optional<std::string> AddGroup(const FString& group) override
	{
		const LocalWrite write(*this);
		if (auto invalid = ValidateGroupName(group))
			return invalid;

		if (IsGroupExists(group))
			return "Group already exists";

		try
		{
			const bool updated = Db()->query(fmt::format("INSERT INTO {} (GroupName) VALUES ('{}');", table_groups_, Esc(group.ToString())));
			if (!updated)
			{
				return "Unexpected DB error";
			}
			else
			{
				std::lock_guard<std::mutex> lg(groupsMutex);
				permissionGroups[group.ToString()] = "";
			}
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return "Unexpected DB error";
		}

		return {};
	}

	std::optional<std::string> RemoveGroup(const FString& group) override
	{
		const LocalWrite write(*this);
		if (!IsGroupExists(group))
			return "Group does not exist";

		// Remove all players from this group

		TArray<uint64> group_members = GetGroupMembers(group);

		for (uint64 player : group_members)
		{
			RemovePlayerFromGroup(player, group);
		}

		// Delete group

		try
		{
			const bool updated = Db()->query(fmt::format("DELETE FROM {} WHERE GroupName = '{}';", table_groups_, Esc(group.ToString())));
			if (!updated)
			{
				return "Unexpected DB error";
			}
			else
			{
				std::lock_guard<std::mutex> lg(groupsMutex);
				permissionGroups.erase(group.ToString());
			}
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return "Unexpected DB error";
		}

		return {};
	}

	std::optional<std::string> GroupGrantPermission(const FString& group, const FString& permission) override
	{
		const LocalWrite write(*this);
		if (!IsGroupExists(group))
			return "Group does not exist";

		if (Permissions::IsGroupHasPermission(group, permission))
			return "Group already has this permission";

		try
		{
			const bool updated = Db()->query(fmt::format("UPDATE {} SET Permissions = concat(Permissions, '{},') WHERE GroupName = '{}';", table_groups_, Esc(permission.ToString()), Esc(group.ToString())));
			if (!updated)
			{
				return "Unexpected DB error";
			}
			else
			{
				std::lock_guard<std::mutex> lg(groupsMutex);
				std::string groupPermissions = fmt::format("{},{}", permission.ToString(), permissionGroups[group.ToString()]);
				permissionGroups[group.ToString()] = groupPermissions;
			}
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return "Unexpected DB error";
		}

		return {};
	}

	std::optional<std::string> GroupRevokePermission(const FString& group, const FString& permission) override
	{
		const LocalWrite write(*this);
		if (!IsGroupExists(group))
			return "Group does not exist";

		if (!Permissions::IsGroupHasPermission(group, permission))
			return "Group does not have this permission";

		TArray<FString> permissions = GetGroupPermissions(group);

		FString new_permissions;

		for (const FString& current_perm : permissions)
		{
			if (current_perm != permission)
				new_permissions += current_perm + ",";
		}

		try
		{
			const bool updated = Db()->query(fmt::format("UPDATE {} SET Permissions = '{}' WHERE GroupName = '{}';", table_groups_, Esc(new_permissions.ToString()), Esc(group.ToString())));
			if (!updated)
			{
				return "Unexpected DB error";
			}
			else
			{
				std::lock_guard<std::mutex> lg(groupsMutex);
				permissionGroups[group.ToString()] = new_permissions.ToString();
			}
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return "Unexpected DB error";
		}

		return {};
	}

	std::optional<std::string> AddPlayerToTimedGroup(uint64 steam_id, const FString& group, int secs, int delaySecs) override
	{
		const LocalWrite write(*this);
		if (!IsPlayerExists(steam_id))
			AddPlayer(steam_id);

		if (!IsGroupExists(group))
			return  "Group does not exist";

		TArray<TimedGroup> groups;
		if (IsPlayerExists(steam_id))
		{
			{
				std::lock_guard lock(playersMutex);
				groups = permissionPlayers[steam_id].TimedGroups;
			}
		}

		// Pelayori 29-07-2025: Existing timed permissions timer extension

		// Permissions::IsPlayerInGroup returns also timed permissions so we can't use it to determine if the player is permanently in the group.
		TArray<FString> permanentPlayerGroups = GetPlayerGroups(steam_id, false);
		if (permanentPlayerGroups.Contains(group))
			return "Player is already permanently in this group.";

		long long ExpireAtSecs = 0;
		long long delayUntilSecs = 0;
		if (delaySecs > 0) {
			delayUntilSecs = std::chrono::duration_cast<std::chrono::seconds>((std::chrono::system_clock::now() + std::chrono::seconds(delaySecs)).time_since_epoch()).count();
		}
		ExpireAtSecs = std::chrono::duration_cast<std::chrono::seconds>((std::chrono::system_clock::now() + std::chrono::seconds(secs)).time_since_epoch()).count();

		// If it exists in the timed already, extend the timer, else add it as new
		// TimedGroup has had operator== defined, so we can use Contains
		if (groups.Contains(group))
		{
			TimedGroup* current_group = groups.FindByKey(group);
			if (!current_group)
				groups.Add(TimedGroup{ group, delayUntilSecs, ExpireAtSecs });
			else
			{
				const auto now = std::time(nullptr);
				if (current_group->ExpireAtTime <= now)
				{
					current_group->ExpireAtTime = ExpireAtSecs;
					current_group->DelayUntilTime = delayUntilSecs;
				}
				else
				{
					// Active: extend by the requested duration only (secs includes the delay). Still waiting to
					// activate: keep the existing rule and add the full value.
					const int extension = current_group->DelayUntilTime > now ? secs : (std::max)(secs - delaySecs, 0);
					current_group->ExpireAtTime += extension;
				}
			}
		}
		else
		{
			groups.Add(TimedGroup{ group, delayUntilSecs, ExpireAtSecs });
		}

		FString new_groups;
		for (const TimedGroup& current_group : groups)
		{
			new_groups += FString::Format("{};{};{},", current_group.DelayUntilTime, current_group.ExpireAtTime, current_group.GroupName.ToString());
		}
		try
		{
			const bool updated = Db()->query(fmt::format("UPDATE {} SET TimedPermissionGroups = '{}' WHERE SteamId = {};", table_players_, Esc(new_groups.ToString()), steam_id));
			if (!updated)
			{
				return "Unexpected DB error";
			}
			else
			{
				std::lock_guard<std::mutex> lg(playersMutex);
				permissionPlayers[steam_id].TimedGroups = groups;
			}
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return "Unexpected DB error";
		}

		return {};
	}

	std::optional<std::string> RemovePlayerFromTimedGroup(uint64 steam_id, const FString& group) override
	{
		const LocalWrite write(*this);
		if (!IsPlayerExists(steam_id) || !IsGroupExists(group))
			return "Player or group does not exist";

		TArray<TimedGroup> groups;
		{
			std::lock_guard lock(playersMutex);
			groups = permissionPlayers[steam_id].TimedGroups;
		}

		FString new_groups;

		int32 groupIndex = INDEX_NONE;
		for (int32 Index = 0; Index != groups.Num(); ++Index)
		{
			const TimedGroup& current_group = groups[Index];
			if (current_group.GroupName != group)
				new_groups += FString::Format("{};{};{},", current_group.DelayUntilTime, current_group.ExpireAtTime, current_group.GroupName.ToString());
			else
				groupIndex = Index;
		}
		if (groupIndex == INDEX_NONE)
			return "Player is not in timed group";

		try
		{
			const bool updated = Db()->query(fmt::format("UPDATE {} SET TimedPermissionGroups = '{}' WHERE SteamId = {};", table_players_, Esc(new_groups.ToString()), steam_id));
			if (!updated)
			{
				return "Unexpected DB error";
			}
			else
			{
				std::lock_guard<std::mutex> lg(playersMutex);
				permissionPlayers[steam_id].TimedGroups.RemoveAt(groupIndex);
			}
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return "Unexpected DB error";
		}

		return {};
	}

	bool IsTribeExists(int tribeId) override
	{
		bool found = false;

		std::lock_guard<std::mutex> lg(tribesMutex);
		if (permissionTribes.find(tribeId) == permissionTribes.end())
			found = false;
		else
			found = true;

		return found;
	}

	bool AddTribe(int tribeId) override
	{
		const LocalWrite write(*this);
		try
		{
			if (Db()->query(fmt::format("INSERT INTO {} (TribeId) VALUES ({});", table_tribes_, tribeId)))
			{
				std::lock_guard<std::mutex> lg(tribesMutex);
				permissionTribes[tribeId] = CachedPermission("", "");
				return true;
			}
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return false;
		}

		return false;
	}

	TArray<FString> GetTribeGroups(int tribeId, bool includeTimed = true) override
	{
		TArray<FString> groups;

		if (IsTribeExists(tribeId))
		{
			std::lock_guard<std::mutex> lg(tribesMutex);
			if (includeTimed)
			{
				auto nowSecs = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
				groups = permissionTribes[tribeId].getGroups(nowSecs);
			}
			else
			{
				groups = permissionTribes[tribeId].Groups;
			}
		}

		return groups;
	}

	CachedPermission HydrateTribeGroups(int tribeId) override
	{
		std::lock_guard<std::mutex> lg(tribesMutex);
		return permissionTribes[tribeId];
	}

	std::optional<std::string> AddTribeToGroup(int tribeId, const FString& group) override
	{
		const LocalWrite write(*this);
		if (!IsTribeExists(tribeId))
			AddTribe(tribeId);

		if (!IsGroupExists(group))
			return  "Group does not exist";

		// Pelayori 29-07-2025: Permissions::IsPlayerInGroup returns also timed permissions so we can't use it to determine if the player is permanently in the group.
		TArray<FString> groups = GetTribeGroups(tribeId, false);
		if (groups.Contains(group))
			return "Tribe was already added";

		try
		{
			groups.AddUnique(group);

			FString query_groups("");

			for (const FString& group_name : groups)
				query_groups += group_name + ",";

			const bool updated = Db()->query(fmt::format("UPDATE {} SET PermissionGroups = '{}' WHERE TribeId = {};", table_tribes_, Esc(query_groups.ToString()), tribeId));
			if (!updated)
			{
				return "Unexpected DB error";
			}
			else
			{
				std::lock_guard<std::mutex> lg(tribesMutex);
				permissionTribes[tribeId].Groups.Add(group);
			}
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return "Unexpected DB error";
		}

		return {};
	}

	std::optional<std::string> RemoveTribeFromGroup(int tribeId, const FString& group) override
	{
		const LocalWrite write(*this);
		if (!IsTribeExists(tribeId) || !IsGroupExists(group))
			return "Tribe or group does not exist";

		if (!Permissions::IsTribeInGroup(tribeId, group))
			return "Tribe is not in group";

		TArray<FString> groups = GetTribeGroups(tribeId, false);

		FString new_groups;

		for (const FString& current_group : groups)
		{
			if (current_group != group)
				new_groups += current_group + ",";
		}

		try
		{
			const bool updated = Db()->query(fmt::format("UPDATE {} SET PermissionGroups = '{}' WHERE TribeId = {};", table_tribes_, Esc(new_groups.ToString()), tribeId));
			if (!updated)
			{
				return "Unexpected DB error";
			}
			else
			{
				std::lock_guard<std::mutex> lg(tribesMutex);
				permissionTribes[tribeId].Groups.Remove(group);
			}
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return "Unexpected DB error";
		}

		return {};
	}

	std::optional<std::string> AddTribeToTimedGroup(int tribeId, const FString& group, int secs, int delaySecs) override
	{
		const LocalWrite write(*this);
		if (!IsTribeExists(tribeId))
			AddTribe(tribeId);

		if (!IsGroupExists(group))
			return  "Group does not exist";

		TArray<TimedGroup> groups;
		if (IsTribeExists(tribeId))
		{
			{
				std::lock_guard lock(tribesMutex);
				groups = permissionTribes[tribeId].TimedGroups;
			}
		}

		// Pelayori 29-07-2025: Existing timed permissions timer extension

		// Permissions::IsPlayerInGroup returns also timed permissions so we can't use it to determine if the player is permanently in the group.
		TArray<FString> permanentPlayerGroups = GetTribeGroups(tribeId, false);
		if (permanentPlayerGroups.Contains(group))
			return "Tribe is already permanetly in this group.";

		long long ExpireAtSecs = 0;
		long long delayUntilSecs = 0;
		if (delaySecs > 0) {
			delayUntilSecs = std::chrono::duration_cast<std::chrono::seconds>((std::chrono::system_clock::now() + std::chrono::seconds(delaySecs)).time_since_epoch()).count();
		}
		ExpireAtSecs = std::chrono::duration_cast<std::chrono::seconds>((std::chrono::system_clock::now() + std::chrono::seconds(secs)).time_since_epoch()).count();

		// If it exists in the timed already, extend the timer, else add it as new
		// TimedGroup has had operator== defined, so we can use Contains
		if (groups.Contains(group))
		{
			TimedGroup* current_group = groups.FindByKey(group);
			if (!current_group)
				groups.Add(TimedGroup{ group, delayUntilSecs, ExpireAtSecs });
			else
			{
				const auto now = std::time(nullptr);
				if (current_group->ExpireAtTime <= now)
				{
					current_group->ExpireAtTime = ExpireAtSecs;
					current_group->DelayUntilTime = delayUntilSecs;
				}
				else
				{
					// Active: extend by the requested duration only (secs includes the delay). Still waiting to
					// activate: keep the existing rule and add the full value.
					const int extension = current_group->DelayUntilTime > now ? secs : (std::max)(secs - delaySecs, 0);
					current_group->ExpireAtTime += extension;
				}
			}
		}
		else
		{
			groups.Add(TimedGroup{ group, delayUntilSecs, ExpireAtSecs });
		}

		FString new_groups;
		for (const TimedGroup& current_group : groups)
		{
			new_groups += FString::Format("{};{};{},", current_group.DelayUntilTime, current_group.ExpireAtTime, current_group.GroupName.ToString());
		}
		try
		{
			const bool updated = Db()->query(fmt::format("UPDATE {} SET TimedPermissionGroups = '{}' WHERE TribeId = {};", table_tribes_, Esc(new_groups.ToString()), tribeId));
			if (!updated)
			{
				return "Unexpected DB error";
			}
			else
			{
				std::lock_guard<std::mutex> lg(tribesMutex);
				permissionTribes[tribeId].TimedGroups = groups;
			}
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return "Unexpected DB error";
		}

		return {};
	}

	std::optional<std::string> RemoveTribeFromTimedGroup(int tribeId, const FString& group) override
	{
		const LocalWrite write(*this);
		if (!IsTribeExists(tribeId) || !IsGroupExists(group))
			return "Tribe or group does not exist";

		TArray<TimedGroup> groups;
		{
			std::lock_guard lock(tribesMutex);
			groups = permissionTribes[tribeId].TimedGroups;
		}

		FString new_groups;

		int32 groupIndex = INDEX_NONE;
		for (int32 Index = 0; Index != groups.Num(); ++Index)
		{
			const TimedGroup& current_group = groups[Index];
			if (current_group.GroupName != group)
				new_groups += FString::Format("{};{};{},", current_group.DelayUntilTime, current_group.ExpireAtTime, current_group.GroupName.ToString());
			else
				groupIndex = Index;
		}
		if (groupIndex == INDEX_NONE)
			return "Tribe is not in timed group";

		try
		{
			const bool updated = Db()->query(fmt::format("UPDATE {} SET TimedPermissionGroups = '{}' WHERE TribeId = {};", table_tribes_, Esc(new_groups.ToString()), tribeId));
			if (!updated)
			{
				return "Unexpected DB error";
			}
			else
			{
				std::lock_guard<std::mutex> lg(tribesMutex);
				permissionTribes[tribeId].TimedGroups.RemoveAt(groupIndex);
			}
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return "Unexpected DB error";
		}

		return {};
	}

	bool Init() override
	{
		// Sync reads use their own connection. Init runs on the sync thread while the game thread writes through
		// db_, and a MySQL connection can't be shared between threads: daotk only locks around sending the query,
		// not around reading the result.
		std::lock_guard<std::mutex> lg(syncMutex_);

		// Each failure keeps the current cache; the next sync tries again.
		if (!OpenSyncConnection())
		{
			MarkUnavailable(sync_db_.open_error());
			return true;
		}
		if (!sync_db_.is_open()) // the server went away; with autoreconnect the ping also tries to reconnect
		{
			MarkUnavailable(std::to_string(sync_db_.error_code()) + ": " + sync_db_.error_message());
			return true;
		}
		if (!tables_ready_)
		{
			tables_ready_ = SetupTables(sync_db_);
			if (!tables_ready_)
			{
				MarkUnavailable(std::string("couldn't create the Permissions tables: ") + sync_db_.error_message());
				return true;
			}
		}

		// The game thread's connection is opened here, not on the game thread, so a slow or unreachable server
		// never stalls the game. It is only replaced while it has no handle, so no result from it is in use.
		if (!Db()->has_handle())
		{
			auto connection = std::make_shared<daotk::mysql::connection>();
			if (!connection->open(options_))
			{
				MarkUnavailable(connection->open_error());
				ReadAndApplySync(); // reads still work, so keep the cache current
				return true;
			}
			db_.store(connection);
		}

		// A successful ping does not mean the Permissions tables can be read. Keep the outage
		// active until every table has been read and the snapshot applied.
		bool complete = false;
		const bool synced = ReadAndApplySync(&complete);
		if (complete)
			MarkAvailable();
		return synced;
	}

	std::optional<std::string> UnavailableReason() const override
	{
		std::lock_guard<std::mutex> lock(statusMutex_);
		if (unavailable_reason_.empty())
			return std::nullopt;

		std::tm since{};
		gmtime_s(&since, &unavailable_since_);
		char time_text[16]{};
		std::strftime(time_text, sizeof(time_text), "%H:%M", &since);
		return fmt::format("Permissions can't reach its database (since {} UTC): {}. Groups are from the last successful sync, or empty.",
			time_text, unavailable_reason_);
	}

	// Called by the sync thread as it exits, so the connection it opened is closed on the same thread,
	// before that thread unregisters from libmariadb.
	void CloseSyncConnection() override
	{
		std::lock_guard<std::mutex> lg(syncMutex_);
		sync_db_.close();
		sync_db_open_ = false;
	}

	bool EnsurePlayer(uint64 steam_id) override
	{
		std::lock_guard<std::mutex> lg(syncMutex_);
		if (!OpenSyncConnection())
		{
			MarkUnavailable(sync_db_.open_error());
			return false;
		}

		try
		{
			auto row = CreateAndReadPlayer(sync_db_, steam_id);
			if (!row)
				return false;

			std::lock_guard<std::mutex> players(playersMutex);
			permissionPlayers.try_emplace(steam_id, std::move(*row));
			return true;
		}
		catch (const std::exception& exception)
		{
			MarkUnavailable(fmt::format("{}: {}", __FUNCTION__, exception.what()));
			return false;
		}
	}

	std::optional<std::unordered_map<std::string, std::string>> InitGroups() override
	{
		std::unordered_map<std::string, std::string> pGroups;

		try
		{
			CheckedSelect(sync_db_, fmt::format("SELECT GroupName, Permissions FROM {};", table_groups_), 2)
				.each([&pGroups](std::string groupName, std::string groupPermissions)
					{
						pGroups[groupName] = groupPermissions;
						return true;
					});
		}
		catch (const std::exception& exception)
		{
			MarkUnavailable(fmt::format("{}: {}", __FUNCTION__, exception.what()));
			return std::nullopt;
		}

		return pGroups;
	}

	std::optional<std::unordered_map<uint64, CachedPermission>> InitPlayers() override
	{
		std::unordered_map<uint64, CachedPermission> pPlayers;

		try
		{
			CheckedSelect(sync_db_, fmt::format("SELECT SteamId, PermissionGroups, TimedPermissionGroups FROM {};", table_players_), 3)
				.each([&pPlayers](uint64 steam_id, std::string groups, std::string timedGroups)
					{
						pPlayers[steam_id] = CachedPermission(FString(groups), FString(timedGroups));
						return true;
					});
		}
		catch (const std::exception& exception)
		{
			MarkUnavailable(fmt::format("{}: {}", __FUNCTION__, exception.what()));
			return std::nullopt;
		}

		return pPlayers;
	}

	std::optional<std::unordered_map<int, CachedPermission>> InitTribes() override
	{
		std::unordered_map<int, CachedPermission> pTribes;

		try
		{
			CheckedSelect(sync_db_, fmt::format("SELECT TribeId, PermissionGroups, TimedPermissionGroups FROM {};", table_tribes_), 3)
				.each([&pTribes](int tribeId, std::string groups, std::string timedGroups)
					{
						pTribes[tribeId] = CachedPermission(FString(groups), FString(timedGroups));
						return true;
					});
		}
		catch (const std::exception& exception)
		{
			MarkUnavailable(fmt::format("{}: {}", __FUNCTION__, exception.what()));
			return std::nullopt;
		}

		return pTribes;
	}

	bool UpgradeDatabase(daotk::mysql::connection& connection)
	{
		if (connection.query(fmt::format("SHOW COLUMNS FROM {} LIKE 'TimedPermissionGroups';", table_players_)).count() > 0)
			return true;
		if (connection.query(fmt::format("ALTER TABLE {} ADD COLUMN TimedPermissionGroups VARCHAR(256) DEFAULT '' AFTER PermissionGroups;", table_players_)))
			return true;
		Log::GetLog()->critical("({} {}) Failed to update Permissions {} table!", __FILE__, __FUNCTION__, table_players_);
		return false;
	}

private:
	// ASE's mysql++11 wrapper returns a false result on query failure rather than throwing.
	// A successful SELECT has column metadata even if it returned zero rows. A missing
	// result must not be published as an empty permission cache or clear the outage status.
	static daotk::mysql::results CheckedSelect(daotk::mysql::connection& connection,
		const std::string& sql, unsigned int expected_columns)
	{
		auto result = connection.query(sql);
		if (!result || result.fields() != expected_columns)
		{
			if (const auto code = connection.error_code(); code != 0)
				throw std::runtime_error(fmt::format("MariaDB {}: {}", code, connection.error_message()));
			throw std::runtime_error("Permissions SELECT returned no valid result set");
		}
		return result;
	}

	// Escapes a value for use inside '...' in a query (same set of characters as mysql_real_escape_string).
	static std::string Esc(const std::string& in)
	{
		std::string out;
		out.reserve(in.size());
		for (const char c : in)
		{
			switch (c)
			{
			case '\0': out += "\\0"; break;
			case '\n': out += "\\n"; break;
			case '\r': out += "\\r"; break;
			case '\\': out += "\\\\"; break;
			case '\'': out += "\\'"; break;
			case '"': out += "\\\""; break;
			case '\x1a': out += "\\Z"; break;
			default: out += c;
			}
		}
		return out;
	}

	// Creates the tables and the default groups if they are missing. Returns false if any step failed, so
	// the sync thread tries again.
	bool SetupTables(daotk::mysql::connection& connection)
	{
		try
		{
			bool result = connection.query(fmt::format("CREATE TABLE IF NOT EXISTS {} ("
				"Id INT NOT NULL AUTO_INCREMENT,"
				"SteamId BIGINT(11) NOT NULL,"
				"PermissionGroups VARCHAR(256) NOT NULL DEFAULT 'Default,',"
				"TimedPermissionGroups VARCHAR(256) NOT NULL DEFAULT '',"
				"PRIMARY KEY(Id),"
				"UNIQUE INDEX SteamId_UNIQUE (SteamId ASC));", table_players_));
			result &= static_cast<bool>(connection.query(fmt::format("CREATE TABLE IF NOT EXISTS {} ("
				"Id INT NOT NULL AUTO_INCREMENT,"
				"TribeId BIGINT(11) NOT NULL,"
				"PermissionGroups VARCHAR(256) NOT NULL DEFAULT '',"
				"TimedPermissionGroups VARCHAR(256) NOT NULL DEFAULT '',"
				"PRIMARY KEY(Id),"
				"UNIQUE INDEX SteamId_UNIQUE (TribeId ASC));", table_tribes_)));
			result &= static_cast<bool>(connection.query(fmt::format("CREATE TABLE IF NOT EXISTS {} ("
				"Id INT NOT NULL AUTO_INCREMENT,"
				"GroupName VARCHAR(128) NOT NULL,"
				"Permissions VARCHAR(768) NOT NULL DEFAULT '',"
				"PRIMARY KEY(Id),"
				"UNIQUE INDEX GroupName_UNIQUE (GroupName ASC));", table_groups_)));

			// Add default groups
			result &= static_cast<bool>(connection.query(fmt::format("INSERT INTO {} (GroupName, Permissions)"
				"SELECT 'Admins', '*,'"
				"WHERE NOT EXISTS(SELECT 1 FROM {} WHERE GroupName = 'Admins');",
				table_groups_,
				table_groups_)));
			result &= static_cast<bool>(connection.query(fmt::format("INSERT INTO {} (GroupName)"
				"SELECT 'Default'"
				"WHERE NOT EXISTS(SELECT 1 FROM {} WHERE GroupName = 'Default');",
				table_groups_,
				table_groups_)));

			result &= UpgradeDatabase(connection);

			if (!result)
				Log::GetLog()->critical("({} {}) Failed to create table! {}", __FILE__, __FUNCTION__, connection.error_message());
			return result;
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->critical("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return false;
		}
	}

	// Creates the player's row if it is missing (INSERT IGNORE: it may already exist from another map in
	// the cluster), then reads it back. Throws on a database error.
	std::optional<CachedPermission> CreateAndReadPlayer(daotk::mysql::connection& connection, uint64 steam_id)
	{
		if (!connection.query(fmt::format("INSERT IGNORE INTO {} (SteamId, PermissionGroups) VALUES ({}, 'Default,');", table_players_, steam_id)))
			throw std::runtime_error(fmt::format("MariaDB {}: {}", connection.error_code(), connection.error_message()));

		std::optional<CachedPermission> row;
		CheckedSelect(connection, fmt::format("SELECT PermissionGroups, TimedPermissionGroups FROM {} WHERE SteamId = {};", table_players_, steam_id), 2)
			.each([&row](std::string groups, std::string timedGroups)
				{
					row.emplace(FString(groups), FString(timedGroups));
					return false;
				});
		return row;
	}

	// Opens the sync thread's connection if it isn't open yet. Call with syncMutex_ held.
	bool OpenSyncConnection()
	{
		if (!sync_db_open_)
			sync_db_open_ = sync_db_.open(options_);
		return sync_db_open_;
	}

	// The game thread's connection. Always set, but without a handle until it has been opened.
	std::shared_ptr<daotk::mysql::connection> Db() const
	{
		return db_.load();
	}

	// Logs the first failure of an outage and keeps the latest reason for the notices.
	void MarkUnavailable(const std::string& reason)
	{
		std::lock_guard<std::mutex> lock(statusMutex_);
		if (unavailable_reason_.empty())
		{
			unavailable_since_ = std::time(nullptr);
			Log::GetLog()->error("Permissions can't reach its database: {}", reason);
		}
		unavailable_reason_ = reason.empty() ? "unknown error" : reason;
	}

	void MarkAvailable()
	{
		std::lock_guard<std::mutex> lock(statusMutex_);
		if (unavailable_reason_.empty())
			return;
		unavailable_reason_.clear();
		Log::GetLog()->info("Permissions reached its database again");
	}

	std::atomic<std::shared_ptr<daotk::mysql::connection>> db_{ std::make_shared<daotk::mysql::connection>() };
	daotk::mysql::connection sync_db_;
	daotk::mysql::connect_options options_;
	std::mutex syncMutex_;
	bool sync_db_open_ = false;
	bool tables_ready_ = false; // after the constructor, only the sync thread touches this

	mutable std::mutex statusMutex_;
	std::string unavailable_reason_; // empty while the database is reachable
	std::time_t unavailable_since_ = 0;
	std::string table_players_;
	std::string table_tribes_;
	std::string table_groups_;
};
