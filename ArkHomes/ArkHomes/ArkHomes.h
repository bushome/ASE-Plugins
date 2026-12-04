#pragma once

#define _CRT_SECURE_NO_WARNINGS

#include <SQLiteCpp/Database.h>
#include <API/ARK/Ark.h>
#include <API/UE/Math/ColorList.h>

#include <memory>
#include <optional>

#include "json.hpp"

namespace ArkHome
{
	SQLite::Database& GetDB();
	std::shared_ptr<const nlohmann::json> Settings();
	std::optional<FVector> ReadPosition(const nlohmann::json& position);
	FString GetText(const std::string& key, const char* fallback = "No message");
	void Send(AShooterPlayerController* player, const char* key, const char* fallback = "No message");
	bool CheckCooldown(AShooterPlayerController* player, int64 ends_at);
	int64 CooldownAfter(int minutes);
}
