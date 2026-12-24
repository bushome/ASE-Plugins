#include "HomeSystem.h"

#include "Helper.h"
#include "PluginGuards.h"

namespace
{
	constexpr auto DamageHook = "APrimalCharacter.TakeDamage";
	// The EnemyFix release treats IDs at or below this value as non-player teams.
	constexpr int NonPlayerTeamMax = 50000;
	DECLARE_HOOK(APrimalCharacter_TakeDamage, float, APrimalCharacter*, float, const FDamageEvent&, AController*, AActor*);

	struct Registrations
	{
		PluginGuards::HookGuard damage_hook;
		std::vector<PluginGuards::Registration> chat_commands;
	};

	std::unique_ptr<Registrations> registrations;

	struct SavedHomes
	{
		int64 row_id = 0;
		int64 add_cooldown = 0;
		int64 teleport_cooldown = 0;
		std::string original;
		nlohmann::json homes = nlohmann::json::object();
	};

	std::optional<SavedHomes> ReadHomes(uint64 steam_id)
	{
		try
		{
			SQLite::Statement query(ArkHome::GetDB(),
				"SELECT Id, Homes, AddHomeCooldown, TpHomeCooldown FROM Players WHERE SteamId = ? ORDER BY Id LIMIT 1;");
			query.bind(1, static_cast<int64>(steam_id));
			SavedHomes record;
			if (query.executeStep())
			{
				record.row_id = query.getColumn(0).getInt64();
				record.original = query.getColumn(1).getString();
				record.homes = nlohmann::json::parse(record.original);
				record.add_cooldown = query.getColumn(2).getInt64();
				record.teleport_cooldown = query.getColumn(3).getInt64();
				if (!record.homes.is_object())
					throw std::runtime_error("Saved homes must be a JSON object");
			}
			return record;
		}
		catch (const std::exception& error)
		{
			Log::GetLog()->error("ArkHomes could not read homes for {}: {}", steam_id, error.what());
			return std::nullopt;
		}
	}

	bool SaveHomes(uint64 steam_id, const SavedHomes& record, int64 add_cooldown)
	{
		try
		{
			const auto homes = record.homes.dump();
			auto& db = ArkHome::GetDB();
			if (record.row_id == 0)
			{
				SQLite::Statement insert(db, "INSERT INTO Players (SteamId, Homes, AddHomeCooldown) "
					"SELECT ?, ?, ? WHERE NOT EXISTS (SELECT 1 FROM Players WHERE SteamId = ?);");
				insert.bind(1, static_cast<int64>(steam_id));
				insert.bind(2, homes);
				insert.bind(3, add_cooldown);
				insert.bind(4, static_cast<int64>(steam_id));
				return insert.exec() == 1;
			}

			SQLite::Statement update(db, "UPDATE Players SET Homes = ?, AddHomeCooldown = ? "
				"WHERE Id = ? AND SteamId = ? AND Homes = ? AND COALESCE(AddHomeCooldown, 0) = ?;");
			update.bind(1, homes);
			update.bind(2, add_cooldown);
			update.bind(3, record.row_id);
			update.bind(4, static_cast<int64>(steam_id));
			update.bind(5, record.original);
			update.bind(6, record.add_cooldown);
			return update.exec() == 1;
		}
		catch (const std::exception& error)
		{
			Log::GetLog()->error("ArkHomes could not save homes for {}: {}", steam_id, error.what());
			return false;
		}
	}

	void SetHomeCooldown(uint64 steam_id, int64 cooldown)
	{
		try
		{
			SQLite::Statement query(ArkHome::GetDB(), "UPDATE Players SET TpHomeCooldown = ? WHERE Id = "
				"(SELECT Id FROM Players WHERE SteamId = ? ORDER BY Id LIMIT 1);");
			query.bind(1, cooldown);
			query.bind(2, static_cast<int64>(steam_id));
			query.exec();
		}
		catch (const std::exception& error)
		{
			Log::GetLog()->error("ArkHomes could not save home cooldown for {}: {}", steam_id, error.what());
		}
	}

	void NearbyStructures(const FVector& position, int radius, TArray<AActor*>& structures)
	{
		auto* world = ArkApi::GetApiUtils().GetWorld();
		if (!world || radius <= 0)
			return;

		TArray<AActor*> ignored;
		TArray<TEnumAsByte<enum EObjectTypeQuery>> types;
		UKismetSystemLibrary::SphereOverlapActors_NEW(world, position, static_cast<float>(radius), &types,
			APrimalStructure::GetPrivateStaticClass(), &ignored, &structures);
	}

	bool EnemyNear(const FVector& position, int team, int radius)
	{
		TArray<AActor*> structures;
		NearbyStructures(position, radius, structures);
		for (auto* structure : structures)
		{
			if (structure)
			{
				const int owner = structure->TargetingTeamField();
				if (owner > NonPlayerTeamMax && owner != team)
					return true;
			}
		}
		return false;
	}

	int CountFriendlyStructures(AShooterPlayerController* player, int radius, int required)
	{
		TArray<AActor*> structures;
		NearbyStructures(ArkApi::IApiUtils::GetPosition(player), radius, structures);
		const auto team = player->TargetingTeamField();
		int count = 0;
		for (auto* structure : structures)
		{
			if (structure && structure->TargetingTeamField() == team && ++count == required)
				break;
		}
		return count;
	}

	std::string CommandName(FString* message)
	{
		TArray<FString> arguments;
		if (message)
			message->ParseIntoArray(arguments, L" ", true);
		return arguments.IsValidIndex(1) ? arguments[1].ToString() : std::string{};
	}

	void AddHome(AShooterPlayerController* player, FString* message, EChatSendMode::Type)
	{
		if (ArkApi::IApiUtils::IsPlayerDead(player))
			return;

		const auto name = CommandName(message);
		if (name.empty())
			return ArkHome::Send(player, "AddHomeUsage");

		const auto steam_id = ArkApi::IApiUtils::GetSteamIdFromController(player);
		if (!steam_id || !Helper::HasHomePermission(steam_id))
			return ArkHome::Send(player, "NoPermissions");

		auto record = ReadHomes(steam_id);
		if (!record)
			return ArkHome::Send(player, "FailedAddHome");
		if (record->homes.find(name) != record->homes.end())
			return ArkHome::Send(player, "HomeNameExists");

		const auto config = ArkHome::Settings();
		const auto& general = config->at("General");
		const auto max_homes = general.value("MaxHomes", 2);
		if (record->homes.size() >= static_cast<size_t>(max_homes))
		{
			ArkApi::GetApiUtils().SendChatMessage(player, ArkHome::GetText("Sender"), *ArkHome::GetText("NoMoreHomes"), max_homes);
			return;
		}
		if (!ArkHome::CheckCooldown(player, record->add_cooldown))
			return;

		const auto required = general.value("MinStructures", 3);
		if (required > 0)
		{
			const auto count = CountFriendlyStructures(player, general.value("Radius", 5000), required);
			if (count < required)
			{
				ArkApi::GetApiUtils().SendChatMessage(player, ArkHome::GetText("Sender"),
					*ArkHome::GetText("NotEnoughStructures"), count, required);
				return;
			}
		}

		const auto position = ArkApi::IApiUtils::GetPosition(player);
		record->homes[name] = {position.X, position.Y, position.Z};
		const bool saved = SaveHomes(steam_id, *record, ArkHome::CooldownAfter(general.value("AddHomeCooldown", 1)));
		ArkHome::Send(player, saved ? "AddedHome" : "FailedAddHome");
	}

	void RemoveHome(AShooterPlayerController* player, FString* message, EChatSendMode::Type)
	{
		if (ArkApi::IApiUtils::IsPlayerDead(player))
			return;

		const auto name = CommandName(message);
		if (name.empty())
			return ArkHome::Send(player, "RemoveHomeUsage");

		const auto steam_id = ArkApi::IApiUtils::GetSteamIdFromController(player);
		auto record = steam_id ? ReadHomes(steam_id) : std::nullopt;
		if (!record)
			return ArkHome::Send(player, "FailedRemoveHome");
		if (record->homes.erase(name) == 0)
			return ArkHome::Send(player, "HomeNameNotExists");

		const bool saved = SaveHomes(steam_id, *record, record->add_cooldown);
		ArkHome::Send(player, saved ? "RemovedHome" : "FailedRemoveHome");
	}

	void ListHomes(AShooterPlayerController* player, FString*, EChatSendMode::Type)
	{
		if (ArkApi::IApiUtils::IsPlayerDead(player))
			return;

		const auto steam_id = ArkApi::IApiUtils::GetSteamIdFromController(player);
		if (!steam_id || !Helper::HasHomePermission(steam_id))
			return ArkHome::Send(player, "NoPermissions");

		const auto record = ReadHomes(steam_id);
		if (!record)
			return ArkHome::Send(player, "HomesUnavailable", "Your saved homes are currently unavailable.");
		if (record->homes.empty())
			return ArkHome::Send(player, "NoHomesSet");

		std::string names;
		for (auto home = record->homes.begin(); home != record->homes.end(); ++home)
		{
			if (!names.empty())
				names += ", ";
			names += home.key();
		}
		const auto list = ArkApi::Tools::Utf8Decode(names);
		ArkApi::GetApiUtils().SendChatMessage(player, ArkHome::GetText("Sender"), *ArkHome::GetText("ListOfHomes"), list.c_str());
	}

	bool CanUseHomeDestination(AShooterPlayerController* player, const FVector& destination, const nlohmann::json& general)
	{
		if (!general.value("CanTpWithDino", true) && ArkApi::IApiUtils::IsRidingDino(player))
		{
			ArkHome::Send(player, "CantRideDino");
			return false;
		}

		const int radius = general.value("EnemyStructureMinDistance", 10000);
		if (HomeSystem::IsEnemyStructureNear(player, radius) || EnemyNear(destination, player->TargetingTeamField(), radius))
		{
			ArkHome::Send(player, "CantTpNearEnemy");
			return false;
		}
		return true;
	}

	void CompleteHomeTeleport(AShooterPlayerController* player, uint64 steam_id, const FVector& destination, int price)
	{
		if (!player)
			return;
		if (!Helper::HasHomePermission(steam_id))
			return ArkHome::Send(player, "NoPermissions");

		const auto config = ArkHome::Settings();
		const auto& general = config->at("General");
		if (!CanUseHomeDestination(player, destination, general) || !Helper::CheckTeleportPoints(player, steam_id, price, true))
			return;

		player->SetPlayerPos(destination.X, destination.Y, destination.Z);
		SetHomeCooldown(steam_id, ArkHome::CooldownAfter(general.value("TpHomeCooldown", 1)));
		ArkHome::Send(player, "HomeTeleported");
		if (price > 0)
			ArkApi::GetApiUtils().SendChatMessage(player, ArkHome::GetText("Sender"), *ArkHome::GetText("ChargedPoints"), price);
	}

	void TpHome(AShooterPlayerController* player, FString* message, EChatSendMode::Type)
	{
		if (ArkApi::IApiUtils::IsPlayerDead(player))
			return;

		const auto name = CommandName(message);
		if (name.empty())
			return ArkHome::Send(player, "HomeUsage");
		const auto steam_id = ArkApi::IApiUtils::GetSteamIdFromController(player);
		if (!steam_id || !Helper::HasHomePermission(steam_id))
			return ArkHome::Send(player, "NoPermissions");
		if (Helper::HasPendingTeleport(steam_id))
			return;

		const auto record = ReadHomes(steam_id);
		if (!record)
			return ArkHome::Send(player, "HomesUnavailable", "Your saved homes are currently unavailable.");

		const auto home = record->homes.find(name);
		if (home == record->homes.end())
			return ArkHome::Send(player, "HomeNameNotExists");
		const auto destination = ArkHome::ReadPosition(*home);
		if (!destination)
			return ArkHome::Send(player, "InvalidHomeLocation", "This home has invalid coordinates.");
		if (!ArkHome::CheckCooldown(player, record->teleport_cooldown))
			return;

		const auto config = ArkHome::Settings();
		const auto& general = config->at("General");
		const int price = general.value("UseArkShop", false) ? general.value("CostPerHomeTeleport", 20) : 0;
		if (!CanUseHomeDestination(player, *destination, general) || !Helper::CheckTeleportPoints(player, steam_id, price, false))
			return;

		const int delay = general.value("HomeTpDelay", 20);
		if (Helper::ScheduleTeleport(player, steam_id, *destination, delay, price, &CompleteHomeTeleport))
			ArkApi::GetApiUtils().SendChatMessage(player, ArkHome::GetText("Sender"), *ArkHome::GetText("HomeTeleportStart"), delay);
	}

	float Hook_APrimalCharacter_TakeDamage(APrimalCharacter* character, float amount, const FDamageEvent& event,
		AController* instigator, AActor* causer)
	{
		// The original runs exactly once whatever happens here, and no exception may leave a hook.
		const uint64 steam_id = PluginGuards::Guarded("ArkHomes damage", [&]() -> uint64
		{
			if (amount <= 0 || !Helper::HasPendingTeleports() || !character->IsA(AShooterCharacter::GetPrivateStaticClass()))
				return 0;
			auto* player = ArkApi::GetApiUtils().FindControllerFromCharacter(static_cast<AShooterCharacter*>(character));
			return player ? ArkApi::IApiUtils::GetSteamIdFromController(player) : 0;
		}, []() -> uint64 { return 0; });

		const float damage = APrimalCharacter_TakeDamage_original(character, amount, event, instigator, causer);
		if (steam_id && damage > 0)
			PluginGuards::Guarded("ArkHomes teleport interruption", [&] { Helper::CancelTeleport(steam_id, true); }, [] {});
		return damage;
	}
}

namespace HomeSystem
{
	bool IsEnemyStructureNear(AShooterPlayerController* player, int radius)
	{
		return radius > 0 && EnemyNear(ArkApi::IApiUtils::GetPosition(player), player->TargetingTeamField(), radius);
	}

	void Init()
	{
		auto next = std::make_unique<Registrations>();
		next->damage_hook = PluginGuards::HookGuard(DamageHook, &Hook_APrimalCharacter_TakeDamage,
			&APrimalCharacter_TakeDamage_original);

		const auto register_chat = [&next](const char* key, auto callback)
		{
			next->chat_commands.push_back(PluginGuards::ChatCommand(ArkHome::GetText(key), callback));
		};
		next->chat_commands.reserve(4);
		register_chat("AddHomeCmd", &AddHome);
		register_chat("RemoveHomeCmd", &RemoveHome);
		register_chat("ListHomesCmd", &ListHomes);
		register_chat("HomeCmd", &TpHome);
		registrations = std::move(next);
	}

	void Unload()
	{
		registrations.reset();
	}
}
