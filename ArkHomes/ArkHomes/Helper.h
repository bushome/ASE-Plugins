#pragma once

#include "ArkHomes.h"

namespace Helper
{
	using TeleportCompletion = void (*)(AShooterPlayerController*, uint64, const FVector&, int);

	bool HasPendingTeleports();
	bool HasPendingTeleport(uint64 steam_id);
	bool ScheduleTeleport(AShooterPlayerController* player, uint64 steam_id, const FVector& destination,
		int delay_seconds, int price, TeleportCompletion complete);
	void CancelTeleport(uint64 steam_id, bool notify);
	void UpdateTeleports();
	void CancelAllTeleports();

	bool HasHomePermission(uint64 steam_id);
	bool CheckTeleportPoints(AShooterPlayerController* player, uint64 steam_id, int price, bool spend);
}
