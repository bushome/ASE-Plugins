#pragma once

#include "ArkHomes.h"

namespace HomeSystem
{
	void Init();
	void Unload();
	bool IsEnemyStructureNear(AShooterPlayerController* player, int radius);
}
