#include "../Public/DBHelper.h"

#include "Main.h"

namespace Permissions::DB
{
	bool IsPlayerExists(uint64 steam_id)
	{
		if (!database)
			return false;
		return database->IsPlayerExists(steam_id);
	}

	bool IsGroupExists(const FString& group)
	{
		if (!database)
			return false;
		return database->IsGroupExists(group);
	}
}
