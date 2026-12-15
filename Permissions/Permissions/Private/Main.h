#pragma once

#include "Database/IDatabase.h"

namespace Permissions
{
	// Queues a player who is not in the cache to be added on the sync thread. Called from the login hook,
	// so the game thread never waits on the database during login.
	void RequestNewPlayer(uint64 steam_id);
	inline std::unique_ptr<IDatabase> database;

	std::string GetDbPath();
	int GetTribeId(AShooterPlayerController* playerController);
	FTribeData* GetTribeData(AShooterPlayerController* playerController);
	TArray<FString> GetTribeDefaultGroups(FTribeData* tribeData);
}
