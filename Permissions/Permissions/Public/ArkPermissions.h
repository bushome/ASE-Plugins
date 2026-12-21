#pragma once

#include <API/Ark/Ark.h>

#ifdef ARK_EXPORTS
#define ARK_API __declspec(dllexport)
#else
#define ARK_API __declspec(dllimport)
#endif

namespace Permissions
{
	ARK_API TArray<FString> GetPlayerGroups(uint64 steam_id);
	ARK_API TArray<FString> GetGroupPermissions(const FString& group);
	ARK_API TArray<uint64> GetGroupMembers(const FString& group);

	ARK_API bool IsPlayerInGroup(uint64 steam_id, const FString& group);

	ARK_API std::optional<std::string> AddPlayerToGroup(uint64 steam_id, const FString& group);
	ARK_API std::optional<std::string> RemovePlayerFromGroup(uint64 steam_id, const FString& group);

	ARK_API std::optional<std::string> AddGroup(const FString& group);
	ARK_API std::optional<std::string> RemoveGroup(const FString& group);

	ARK_API bool IsGroupHasPermission(const FString& group, const FString& permission);
	ARK_API bool IsPlayerHasPermission(uint64 steam_id, const FString& permission);

	ARK_API std::optional<std::string> GroupGrantPermission(const FString& group, const FString& permission);
	ARK_API std::optional<std::string> GroupRevokePermission(const FString& group, const FString& permission);

	ARK_API std::optional<std::string> AddPlayerToTimedGroup(uint64 steam_id, const FString& group, int secs, int delaySecs);
	ARK_API std::optional<std::string> RemovePlayerFromTimedGroup(uint64 steam_id, const FString& group);

	ARK_API std::optional<std::string> AddTribeToGroup(int tribeId, const FString& group);
	ARK_API std::optional<std::string> RemoveTribeFromGroup(int tribeId, const FString& group);

	ARK_API std::optional<std::string> AddTribeToTimedGroup(int tribeId, const FString& group, int secs, int delaySecs);
	ARK_API std::optional<std::string> RemoveTribeFromTimedGroup(int tribeId, const FString& group);

	ARK_API bool IsTribeInGroup(int tribeId, const FString& group);
	ARK_API bool IsTribeHasPermission(int tribeId, const FString& permission);
	ARK_API TArray<FString> GetTribeGroups(int tribeId);

	ARK_API void AddPlayerPermissionCallback(FString CallbackName, bool onlyCheckOnline, bool cacheBySteamId, bool cacheByTribe, const std::function<TArray<FString>(uint64*, int*)>& callback);
	ARK_API void RemovePlayerPermissionCallback(FString CallbackName);

	// Group change notifications (3.0). Called on the game thread after a player's or tribe's groups change
	// through Permissions (commands, RCON or another plugin). steam_id is 0 for a tribe change, tribeId is 0
	// for a player change. CallbackName must be unique; plugin name plus server id is a good choice.
	// Subscribe and unsubscribe from the game thread, and unsubscribe in Plugin_Unload.
	ARK_API void SubscribePermissionGroupUpdatedCallback(FString CallbackName, const std::function<void(uint64, int)>& callback);
	ARK_API void UnSubscribePermissionGroupUpdatedCallback(FString CallbackName);

	// As above, plus the group that changed and whether it was added, timed and a tribe group.
	// Only sent when the change succeeded.
	ARK_API void SubscribePermissionGroupUpdatedDetailedCallback(FString CallbackName, const std::function<void(uint64, int, const FString&, bool, bool, bool)>& callback);
	ARK_API void UnSubscribePermissionGroupUpdatedDetailedCallback(FString CallbackName);
}
