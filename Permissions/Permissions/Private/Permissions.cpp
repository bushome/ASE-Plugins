#include "../Public/ArkPermissions.h"

#include "Main.h"

#include <algorithm>
#include <atomic>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_set>

struct PermissionCallback
{
	PermissionCallback(FString command, bool onlyCheckOnline, bool cacheBySteamId, bool cacheByTribe, std::function<TArray<FString>(uint64*, int*)> callback)
		: command(std::move(command)),
		cacheBySteamId(std::move(cacheBySteamId)),
		cacheByTribe(std::move(cacheByTribe)),
		onlyCheckOnline(std::move(onlyCheckOnline)),
		callback(std::move(callback))
	{
	}

	FString command;
	bool cacheBySteamId, cacheByTribe, onlyCheckOnline;
	std::function<TArray<FString>(uint64*, int*)> callback;
};

struct PermissionGroupUpdatedCallback
{
	PermissionGroupUpdatedCallback(FString CallbackName, std::function<void(uint64, int)> callback)
		: SubscriberUID(std::move(CallbackName)),
		callback(std::move(callback))
	{
	}

	FString SubscriberUID;
	std::function<void(uint64, int)> callback;
};

struct PermissionGroupUpdatedDetailedCallback
{
	PermissionGroupUpdatedDetailedCallback(FString CallbackName, std::function<void(uint64, int, const FString&, bool, bool, bool)> callback)
		: SubscriberUID(std::move(CallbackName)),
		callback(std::move(callback))
	{
	}

	FString SubscriberUID;
	std::function<void(uint64, int, const FString&, bool, bool, bool)> callback;
};

namespace Permissions
{
	// Returned by the exported functions when Permissions failed to start: callers get an error or an
	// empty list (no groups, so permission checks fail closed) instead of a crash.
	std::optional<std::string> NotRunning()
	{
		return "Permissions is not running (see the Permissions log)";
	}

	std::atomic<DWORD> callback_thread_id{0};
	std::mutex notifications_mutex;
	std::deque<std::function<void()>> queued_notifications;

	void SetPermissionCallbackThread()
	{
		callback_thread_id.store(GetCurrentThreadId());
	}

	bool IsPermissionCallbackThread()
	{
		return callback_thread_id.load() == GetCurrentThreadId();
	}

	void RequirePermissionCallbackThread()
	{
		if (!IsPermissionCallbackThread())
			throw std::runtime_error("Permissions callback registration must run on the game thread");
	}

	// Removing is a no-op once Permissions has stopped (another plugin may unload after it)
	bool CanRemoveRegistration()
	{
		if (callback_thread_id.load() == 0)
			return false;
		RequirePermissionCallbackThread();
		return true;
	}

	// A subscriber or callback belongs to another plugin: an exception from it is logged, not passed on.
	// Logged once per name: a broken callback would otherwise fill the log on every group lookup.
	std::unordered_set<std::string> reported_subscribers;

	void ReportSubscriberError(const FString& name, const char* what)
	{
		const std::string key = name.ToString();
		if (!reported_subscribers.insert(key).second)
			return;
		Log::GetLog()->warn("Permissions subscriber '{}' threw: {} (further errors from it are not logged)", key,
			what ? what : "unknown exception");
	}

	template <typename F>
	void CallSubscriber(const FString& name, F&& call)
	{
		try
		{
			call();
		}
		catch (const std::exception& error)
		{
			ReportSubscriberError(name, error.what());
		}
		catch (...)
		{
			ReportSubscriberError(name, nullptr);
		}
	}

	void DrainPermissionNotifications()
	{
		std::deque<std::function<void()>> queued;
		{
			std::lock_guard lock(notifications_mutex);
			queued.swap(queued_notifications);
		}
		for (auto& event : queued)
			event();
	}

	// Iterating a copy keeps the loop valid if a callback adds or removes registrations; each entry is
	// checked again before it's called, so one removed during the loop is skipped.
	template <typename Entry>
	std::vector<std::weak_ptr<Entry>> SnapshotCallbacks(const std::vector<std::shared_ptr<Entry>>& callbacks)
	{
		return {callbacks.begin(), callbacks.end()};
	}

	template <typename Entry>
	bool StillRegistered(const std::vector<std::shared_ptr<Entry>>& callbacks, const std::shared_ptr<Entry>& entry)
	{
		return entry && std::find(callbacks.begin(), callbacks.end(), entry) != callbacks.end();
	}

#pragma region Subscribers
	std::vector<std::shared_ptr<PermissionGroupUpdatedCallback>> permissionGroupUpdatedSubscribers;
	std::vector<std::shared_ptr<PermissionGroupUpdatedDetailedCallback>> permissionGroupUpdatedDetailedSubscribers;

	void SubscribePermissionGroupUpdatedCallback(FString CallbackName, const std::function<void(uint64, int)>& callback)
	{
		RequirePermissionCallbackThread();
		permissionGroupUpdatedSubscribers.push_back(std::make_shared<PermissionGroupUpdatedCallback>(CallbackName, callback));
	}

	void UnSubscribePermissionGroupUpdatedCallback(FString CallbackName)
	{
		if (!CanRemoveRegistration())
			return;
		auto iter = std::find_if(permissionGroupUpdatedSubscribers.begin(), permissionGroupUpdatedSubscribers.end(),
			[&CallbackName](const std::shared_ptr<PermissionGroupUpdatedCallback>& data) -> bool {return data->SubscriberUID == CallbackName; });

		if (iter != permissionGroupUpdatedSubscribers.end())
			permissionGroupUpdatedSubscribers.erase(iter);
	}

	void SubscribePermissionGroupUpdatedDetailedCallback(FString CallbackName, const std::function<void(uint64, int, const FString&, bool, bool, bool)>& callback)
	{
		RequirePermissionCallbackThread();
		permissionGroupUpdatedDetailedSubscribers.push_back(std::make_shared<PermissionGroupUpdatedDetailedCallback>(CallbackName, callback));
	}

	void UnSubscribePermissionGroupUpdatedDetailedCallback(FString CallbackName)
	{
		if (!CanRemoveRegistration())
			return;
		auto iter = std::find_if(permissionGroupUpdatedDetailedSubscribers.begin(), permissionGroupUpdatedDetailedSubscribers.end(),
			[&CallbackName](const std::shared_ptr<PermissionGroupUpdatedDetailedCallback>& data) -> bool {return data->SubscriberUID == CallbackName; });

		if (iter != permissionGroupUpdatedDetailedSubscribers.end())
			permissionGroupUpdatedDetailedSubscribers.erase(iter);
	}

	void NotifySubscribers(uint64 steam_id, int tribeId)
	{
		if (!IsPermissionCallbackThread())
		{
			std::lock_guard lock(notifications_mutex);
			if (callback_thread_id.load() != 0)
				queued_notifications.emplace_back([steam_id, tribeId] { NotifySubscribers(steam_id, tribeId); });
			return;
		}
		for (const auto& entry : SnapshotCallbacks(permissionGroupUpdatedSubscribers))
		{
			const auto subscriber = entry.lock();
			if (StillRegistered(permissionGroupUpdatedSubscribers, subscriber))
				CallSubscriber(subscriber->SubscriberUID, [&] { subscriber->callback(steam_id, tribeId); });
		}
	}

	void NotifySubscribersDetailed(uint64 steam_id, int tribeId, const FString& groupChanged, bool bAddedGroup, bool bIsTimedGroup, bool bIsTribeGroup)
	{
		if (!IsPermissionCallbackThread())
		{
			std::lock_guard lock(notifications_mutex);
			if (callback_thread_id.load() != 0)
				queued_notifications.emplace_back([=] { NotifySubscribersDetailed(steam_id, tribeId, groupChanged, bAddedGroup, bIsTimedGroup, bIsTribeGroup); });
			return;
		}
		for (const auto& entry : SnapshotCallbacks(permissionGroupUpdatedDetailedSubscribers))
		{
			const auto subscriber = entry.lock();
			if (StillRegistered(permissionGroupUpdatedDetailedSubscribers, subscriber))
				CallSubscriber(subscriber->SubscriberUID, [&] { subscriber->callback(steam_id, tribeId, groupChanged, bAddedGroup, bIsTimedGroup, bIsTribeGroup); });
		}
	}

	// Sends both notifications for a change made through the exported functions. The detailed one only
	// for a change that succeeded.
	std::optional<std::string> NotifyChange(std::optional<std::string> result, uint64 steam_id, int tribeId,
		const FString& group, bool added, bool timed)
	{
		NotifySubscribers(steam_id, tribeId);
		if (!result.has_value())
			NotifySubscribersDetailed(steam_id, tribeId, group, added, timed, tribeId != 0);
		return result;
	}
#pragma endregion Subscribers

	std::vector<std::shared_ptr<PermissionCallback>> playerPermissionCallbacks;
	void AddPlayerPermissionCallback(FString CallbackName, bool onlyCheckOnline, bool cacheBySteamId, bool cacheByTribe, const std::function<TArray<FString>(uint64*, int*)>& callback) {
		RequirePermissionCallbackThread();
		playerPermissionCallbacks.push_back(std::make_shared<PermissionCallback>(CallbackName, onlyCheckOnline, cacheBySteamId, cacheByTribe, callback));
	}
	void RemovePlayerPermissionCallback(FString CallbackName) {
		if (!CanRemoveRegistration())
			return;
		auto iter = std::find_if(playerPermissionCallbacks.begin(), playerPermissionCallbacks.end(),
			[&CallbackName](const std::shared_ptr<PermissionCallback>& data) -> bool {return data->command == CallbackName; });

		if (iter != playerPermissionCallbacks.end())
			playerPermissionCallbacks.erase(iter);
	}

	void ClearPermissionCallbacks()
	{
		callback_thread_id.store(0);
		{
			std::lock_guard lock(notifications_mutex);
			queued_notifications.clear();
		}
		reported_subscribers.clear();
		permissionGroupUpdatedSubscribers.clear();
		permissionGroupUpdatedDetailedSubscribers.clear();
		playerPermissionCallbacks.clear();
	}

	TArray<FString> GetCallbackGroups(uint64 steamId, int tribeId, bool isOnline) {
		TArray<FString> groups;
		if (!database || !IsPermissionCallbackThread())
			return groups;
		for (const auto& entry : SnapshotCallbacks(playerPermissionCallbacks))
		{
			const auto permissionCallback = entry.lock();
			// onlyCheckOnline means "only ask this callback about online players", not "never ask it".
			if (!StillRegistered(playerPermissionCallbacks, permissionCallback) || (permissionCallback->onlyCheckOnline && !isOnline))
				continue;

			// Each callback has its own cache entry, so one callback's cached result can't stand in for another's.
			TArray<FString> callbackGroups;
			bool cached = false;
			if (permissionCallback->cacheBySteamId)
				cached = database->GetCachedPlayerCallbackGroups(steamId, permissionCallback->command, callbackGroups);
			if (!cached && permissionCallback->cacheByTribe && tribeId > 0)
				cached = database->GetCachedTribeCallbackGroups(tribeId, permissionCallback->command, callbackGroups);

			if (!cached)
			{
				// The callback may fill in the tribe id (it gets a pointer), so the tribe cache uses the value after the call.
				int callbackTribeId = tribeId;
				bool answered = false;
				CallSubscriber(permissionCallback->command, [&]
				{
					callbackGroups = permissionCallback->callback(&steamId, &callbackTribeId);
					answered = true;
				});
				if (!answered)
					continue;
				if (permissionCallback->cacheBySteamId)
					database->UpdatePlayerGroupCallbacks(steamId, permissionCallback->command, callbackGroups);
				if (permissionCallback->cacheByTribe && callbackTribeId > 0)
					database->UpdateTribeGroupCallbacks(callbackTribeId, permissionCallback->command, callbackGroups);
			}

			for (const auto& group : callbackGroups)
				groups.AddUnique(group);
		}
		return groups;
	}

	TArray<FString> GetPlayerGroups(uint64 steam_id)
	{
		if (!database)
			return {};
		TArray<FString> groups = database->GetPlayerGroups(steam_id);
		// Tribe and callback groups need game objects: only on the game thread, with a world
		if (!IsPermissionCallbackThread())
			return groups;
		auto world = ArkApi::GetApiUtils().GetWorld();
		if (!world)
			return groups;
		auto shooter_pc = ArkApi::GetApiUtils().FindPlayerFromSteamId(steam_id);
		int tribeId = -1;
		bool isOnline = false;
		if (shooter_pc) {
			auto tribeData = GetTribeData(shooter_pc);
			isOnline = true;
			if (tribeData) {
				tribeId = tribeData->TribeIDField();
				auto tribeGroups = GetTribeGroups(tribeId);
				for (auto tribeGroup : tribeGroups)
				{
					if (!groups.Contains(tribeGroup))
					{
						groups.Add(tribeGroup);
					}
				}
				auto defaultTribeGroups = GetTribeDefaultGroups(tribeData);
				for (auto tribeGroup : defaultTribeGroups)
				{
					if (!groups.Contains(tribeGroup))
					{
						groups.Add(tribeGroup);
					}
				}
			}
		}
		auto callbackGroups = GetCallbackGroups(steam_id, tribeId, isOnline);
		for (auto group : callbackGroups)
		{
			if (!groups.Contains(group))
				groups.Add(group);
		}
		return groups;
	}

	TArray<FString> GetTribeGroups(int tribeId)
	{
		if (!database)
			return {};
		return database->GetTribeGroups(tribeId);
	}

	TArray<FString> GetGroupPermissions(const FString& group)
	{
		if (!database)
			return {};
		if (group.IsEmpty())
			return {};
		return database->GetGroupPermissions(group);
	}

	TArray<FString> GetAllGroups()
	{
		if (!database)
			return {};
		return database->GetAllGroups();
	}

	TArray<uint64> GetGroupMembers(const FString& group)
	{
		if (!database)
			return {};
		return database->GetGroupMembers(group);
	}

	bool IsPlayerInGroup(uint64 steam_id, const FString& group)
	{
		TArray<FString> groups = GetPlayerGroups(steam_id);

		for (const auto& current_group : groups)
		{
			if (current_group == group)
				return true;
		}

		return false;
	}

	bool IsTribeInGroup(int tribeId, const FString& group)
	{
		TArray<FString> groups = GetTribeGroups(tribeId);

		for (const auto& current_group : groups)
		{
			if (current_group == group)
				return true;
		}

		return false;
	}

	std::optional<std::string> AddPlayerToGroup(uint64 steam_id, const FString& group)
	{
		if (!database)
			return NotRunning();
		if (auto reason = database->UnavailableReason())
			return reason;
		return NotifyChange(database->AddPlayerToGroup(steam_id, group), steam_id, 0, group, true, false);
	}

	std::optional<std::string> RemovePlayerFromGroup(uint64 steam_id, const FString& group)
	{
		if (!database)
			return NotRunning();
		if (auto reason = database->UnavailableReason())
			return reason;
		return NotifyChange(database->RemovePlayerFromGroup(steam_id, group), steam_id, 0, group, false, false);
	}

	std::optional<std::string> AddPlayerToTimedGroup(uint64 steam_id, const FString& group, int secs, int delaySecs)
	{
		if (!database)
			return NotRunning();
		if (auto reason = database->UnavailableReason())
			return reason;
		return NotifyChange(database->AddPlayerToTimedGroup(steam_id, group, secs, delaySecs), steam_id, 0, group, true, true);
	}

	std::optional<std::string> RemovePlayerFromTimedGroup(uint64 steam_id, const FString& group)
	{
		if (!database)
			return NotRunning();
		if (auto reason = database->UnavailableReason())
			return reason;
		return NotifyChange(database->RemovePlayerFromTimedGroup(steam_id, group), steam_id, 0, group, false, true);
	}

	std::optional<std::string> AddTribeToGroup(int tribeId, const FString& group)
	{
		if (!database)
			return NotRunning();
		if (auto reason = database->UnavailableReason())
			return reason;
		return NotifyChange(database->AddTribeToGroup(tribeId, group), 0, tribeId, group, true, false);
	}

	std::optional<std::string> RemoveTribeFromGroup(int tribeId, const FString& group)
	{
		if (!database)
			return NotRunning();
		if (auto reason = database->UnavailableReason())
			return reason;
		return NotifyChange(database->RemoveTribeFromGroup(tribeId, group), 0, tribeId, group, false, false);
	}

	std::optional<std::string> AddTribeToTimedGroup(int tribeId, const FString& group, int secs, int delaySecs)
	{
		if (!database)
			return NotRunning();
		if (auto reason = database->UnavailableReason())
			return reason;
		return NotifyChange(database->AddTribeToTimedGroup(tribeId, group, secs, delaySecs), 0, tribeId, group, true, true);
	}

	std::optional<std::string> RemoveTribeFromTimedGroup(int tribeId, const FString& group)
	{
		if (!database)
			return NotRunning();
		if (auto reason = database->UnavailableReason())
			return reason;
		return NotifyChange(database->RemoveTribeFromTimedGroup(tribeId, group), 0, tribeId, group, false, true);
	}

	std::optional<std::string> AddGroup(const FString& group)
	{
		if (!database)
			return NotRunning();
		if (auto reason = database->UnavailableReason())
			return reason;
		return database->AddGroup(group);
	}

	std::optional<std::string> RemoveGroup(const FString& group)
	{
		if (!database)
			return NotRunning();
		if (auto reason = database->UnavailableReason())
			return reason;
		return database->RemoveGroup(group);
	}

	bool IsGroupHasPermission(const FString& group, const FString& permission)
	{
		// GetGroupPermissions returns nothing for a group that doesn't exist.
		return GetGroupPermissions(group).Contains(permission);
	}

	// Reads and parses each group's permission list once, checking for the permission and "*" together.
	static bool AnyGroupHasPermission(const TArray<FString>& groups, const FString& permission)
	{
		for (const auto& current_group : groups)
		{
			const TArray<FString> permissions = GetGroupPermissions(current_group);
			if (permissions.Contains(permission) || permissions.Contains(L"*"))
				return true;
		}

		return false;
	}

	bool IsPlayerHasPermission(uint64 steam_id, const FString& permission)
	{
		return AnyGroupHasPermission(GetPlayerGroups(steam_id), permission);
	}

	bool IsTribeHasPermission(int tribeId, const FString& permission)
	{
		return AnyGroupHasPermission(GetTribeGroups(tribeId), permission);
	}

	std::optional<std::string> GroupGrantPermission(const FString& group, const FString& permission)
	{
		if (!database)
			return NotRunning();
		if (auto reason = database->UnavailableReason())
			return reason;
		return database->GroupGrantPermission(group, permission);
	}

	std::optional<std::string> GroupRevokePermission(const FString& group, const FString& permission)
	{
		if (!database)
			return NotRunning();
		if (auto reason = database->UnavailableReason())
			return reason;
		return database->GroupRevokePermission(group, permission);
	}
}