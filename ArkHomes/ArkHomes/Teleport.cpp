#include "Teleport.h"

#include "Helper.h"
#include "HomeSystem.h"

#include <SQLiteCpp/Transaction.h>

namespace
{
	FString registered_command;
	bool registered = false;

	std::optional<int64> ReadCooldown(uint64 steam_id)
	{
		try
		{
			SQLite::Statement query(ArkHome::GetDB(),
				"SELECT TeleportCooldown FROM Players WHERE SteamId = ? ORDER BY Id LIMIT 1;");
			query.bind(1, static_cast<int64>(steam_id));
			return query.executeStep() ? query.getColumn(0).getInt64() : 0;
		}
		catch (const std::exception& error)
		{
			Log::GetLog()->error("ArkHomes could not read teleport cooldown for {}: {}", steam_id, error.what());
			return std::nullopt;
		}
	}

	bool SaveCooldown(uint64 steam_id, int64 cooldown)
	{
		try
		{
			auto& db = ArkHome::GetDB();
			SQLite::Transaction transaction(db);
			SQLite::Statement insert(db, "INSERT INTO Players (SteamId) SELECT ? "
				"WHERE NOT EXISTS (SELECT 1 FROM Players WHERE SteamId = ?);");
			insert.bind(1, static_cast<int64>(steam_id));
			insert.bind(2, static_cast<int64>(steam_id));
			insert.exec();

			SQLite::Statement update(db, "UPDATE Players SET TeleportCooldown = ? WHERE Id = "
				"(SELECT Id FROM Players WHERE SteamId = ? ORDER BY Id LIMIT 1);");
			update.bind(1, cooldown);
			update.bind(2, static_cast<int64>(steam_id));
			if (update.exec() != 1)
				return false;
			transaction.commit();
			return true;
		}
		catch (const std::exception& error)
		{
			Log::GetLog()->error("ArkHomes could not save teleport cooldown for {}: {}", steam_id, error.what());
			return false;
		}
	}

	void CompleteTeleport(AShooterPlayerController* player, uint64 steam_id, const FVector& destination, int)
	{
		if (!player)
			return;

		const auto config = ArkHome::Settings();
		const auto& general = config->at("General");
		if (HomeSystem::IsEnemyStructureNear(player, general.value("EnemyStructureMinDistance", 10000)))
			return ArkHome::Send(player, "CantTpNearEnemy");

		if (!SaveCooldown(steam_id, ArkHome::CooldownAfter(general.value("TeleportCooldown", 1))))
			return ArkHome::Send(player, "TeleportUnavailable", "Teleporting is temporarily unavailable.");

		player->SetPlayerPos(destination.X, destination.Y, destination.Z);
		ArkHome::Send(player, "HomeTeleported");
	}

	void TpCmd(AShooterPlayerController* player, FString* message, EChatSendMode::Type)
	{
		if (ArkApi::IApiUtils::IsPlayerDead(player) || !message)
			return;

		TArray<FString> arguments;
		message->ParseIntoArray(arguments, L" ", true);
		if (!arguments.IsValidIndex(1))
			return ArkHome::Send(player, "TpUsage");

		const auto config = ArkHome::Settings();
		const auto& destinations = config->at("Teleport");
		const auto found = destinations.find(arguments[1].ToString());
		if (found == destinations.end())
			return ArkHome::Send(player, "TpNameNotExists");

		const uint64 steam_id = ArkApi::IApiUtils::GetSteamIdFromController(player);
		if (!steam_id || Helper::HasPendingTeleport(steam_id))
			return;

		const auto cooldown = ReadCooldown(steam_id);
		if (!cooldown)
			return ArkHome::Send(player, "TeleportUnavailable", "Teleporting is temporarily unavailable.");
		if (!ArkHome::CheckCooldown(player, *cooldown))
			return;

		const auto& general = config->at("General");
		if (HomeSystem::IsEnemyStructureNear(player, general.value("EnemyStructureMinDistance", 10000)))
			return ArkHome::Send(player, "CantTpNearEnemy");

		const auto& locations = *found;
		const auto index = FMath::RandRange(0, static_cast<int>(locations.size() - 1));
		const auto target = ArkHome::ReadPosition(locations.at(static_cast<size_t>(index)));
		const int delay = general.value("TeleportDelay", 15);
		if (target && Helper::ScheduleTeleport(player, steam_id, *target, delay, 0, &CompleteTeleport))
			ArkApi::GetApiUtils().SendChatMessage(player, ArkHome::GetText("Sender"), *ArkHome::GetText("HomeTeleportStart"), delay);
	}
}

namespace Teleport
{
	void Init()
	{
		registered_command = ArkHome::GetText("TpCmd");
		registered = true;
		ArkApi::GetCommands().AddChatCommand(registered_command, &TpCmd);
	}

	void Unload()
	{
		if (registered)
		{
			ArkApi::GetCommands().RemoveChatCommand(registered_command);
			registered = false;
		}
	}
}
