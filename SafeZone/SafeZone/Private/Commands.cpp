#include "Commands.h"

#include "SafeZones.h"
#include "SafeZoneManager.h"

#include "PluginGuards.h"
#include "SzTools.h"

#include <filesystem>
#include <fstream>
#include <vector>

namespace SafeZones::Commands
{
	nlohmann::basic_json<> FindZoneConfigByName(const std::string& name)
	{
		nlohmann::basic_json<> safezone_config;

		auto safe_zones = config.value("SafeZones", nlohmann::json::array());
		for (const auto& safe_zone : safe_zones)
		{
			if (safe_zone.value("Name", "") == name)
			{
				safezone_config = safe_zone;
				break;
			}
		}

		return safezone_config;
	}

	// "SZGiveItems <zone name>", from the console or RCON.
	void GiveZoneItems(const FString& command)
	{
		TArray<FString> parsed;
		command.ParseIntoArray(parsed, L" ", true);

		if (parsed.IsValidIndex(1))
		{
			parsed.RemoveAt(0);
			FString name = FString::Join(parsed, L" ");

			nlohmann::basic_json<> safezone_config = FindZoneConfigByName(name.ToString());
			if (safezone_config.empty())
				return;

			const auto& items_entry = safezone_config.value("ItemsConfig", nlohmann::json::object());

			const auto safe_zone = SafeZoneManager::Get().FindZoneByName(name);
			if (!safe_zone)
				return;

			for (AActor* actor : safe_zone->GetActorsInsideZone())
			{
				if (!actor)
					continue;

				if (!actor->IsA(AShooterCharacter::GetPrivateStaticClass())
					&& !actor->IsA(APrimalDinoCharacter::GetPrivateStaticClass()))
					continue;

				AShooterPlayerController* player = nullptr;
				
				if (actor->IsA(AShooterCharacter::GetPrivateStaticClass()))
				{
					player = ArkApi::GetApiUtils().FindControllerFromCharacter(
						static_cast<AShooterCharacter*>(actor));
				}
				else
				{
					AShooterCharacter* rider = static_cast<APrimalDinoCharacter*>(actor)->RiderField().Get();
					if (rider)
					{
						player = ArkApi::GetApiUtils().FindControllerFromCharacter(rider);
					}
				}

				if (player)
				{
					// Give items
					auto items_map = items_entry.value("Items", nlohmann::json::array());
					for (const auto& item : items_map)
					{
						const int amount = item.at("Amount");
						const float quality = item.at("Quality");
						const bool force_blueprint = item.at("ForceBlueprint");
						std::string blueprint = item.at("Blueprint");

						TArray<UPrimalItem*> out;
						FString fblueprint(blueprint.c_str());

						player->GiveItem(&out, &fblueprint, amount, quality, force_blueprint, false, quality);
					}

					// Give dinos
					auto dinos_map = items_entry.value("Dinos", nlohmann::json::array());
					for (const auto& dino : dinos_map)
					{
						const int level = dino.at("Level");
						std::string blueprint = dino.at("Blueprint");
						const bool neuter = dino.value("Neutered", false);
						const std::string saddle = dino.value("SaddleBlueprint", "");

						const FString fblueprint(blueprint.c_str());

						if (!safe_zone->cryopod_dinos)
							ArkApi::GetApiUtils().SpawnDino(player, fblueprint, nullptr, level, true, neuter);
						else
							SafeZones::Tools::GiveDino(player, level, neuter, blueprint, saddle);
					}
				}
			}
		}
	}
	void SZGiveItems(APlayerController*, FString* cmd, bool)
	{
		GiveZoneItems(*cmd);
	}

	void SZGiveItems_RCON(RCONClientConnection*, RCONPacket* p, UWorld*)
	{
		GiveZoneItems(p->Body);
	}

	void SZEnterSettings(APlayerController*, FString* cmd, bool)
	{
		TArray<FString> parsed;
		cmd->ParseIntoArray(parsed, L" ", true);

		if (parsed.IsValidIndex(3))
		{
			const FString name = parsed[1];

			const auto safe_zone = SafeZoneManager::Get().FindZoneByName(name);
			if (!safe_zone)
				return;

			bool prevent_entering;
			bool prevent_leaving;

			try
			{
				prevent_entering = std::stoi(*parsed[2]) != 0;
				prevent_leaving = std::stoi(*parsed[3]) != 0;
			}
			catch (const std::exception&)
			{
				return;
			}

			safe_zone->prevent_entering = prevent_entering;
			safe_zone->prevent_leaving = prevent_leaving;
		}
	}

	bool ReloadZones()
	{
		try
		{
			ReadConfig();
			SafeZoneManager::Get().ReloadConfiguredZones();
			return true;
		}
		catch (const std::exception& error)
		{
			Log::GetLog()->error("SafeZone reload failed: {}", error.what());
			return false;
		}
	}

	void SZReloadConfig(APlayerController* player_controller, FString*, bool)
	{
		AShooterPlayerController* shooter_controller = static_cast<AShooterPlayerController*>(player_controller);

		if (ReloadZones())
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, {0, 1, 0}, "Reloaded config");
		else
			ArkApi::GetApiUtils().SendServerMessage(shooter_controller, {1, 0, 0}, "Failed to reload config");
	}

	void SZReloadConfig_RCON(RCONClientConnection* c, RCONPacket* p, UWorld*)
	{
		FString rep = ReloadZones() ? L"Reloaded config" : L"Failed to reload config";
		c->SendMessageW(p->Id, 0, &rep);
	}

	// Writes the whole file under another name first, so a failure can't leave config.json empty or cut off.
	void WriteConfigFile(const nlohmann::ordered_json& content)
	{
		const std::string config_path = ArkApi::Tools::GetCurrentDir() + "/ArkApi/Plugins/SafeZone/config.json";
		const std::string new_path = config_path + ".new";
		{
			std::ofstream file{ new_path, std::ios::trunc };
			file << content.dump(1, '\t');
			file.close();
			if (!file)
				throw std::runtime_error("Can't write " + new_path);
		}
		std::filesystem::rename(new_path, config_path);
	}

	// Default json for creating zones with command
	nlohmann::ordered_json DefaultZone()
	{
		nlohmann::ordered_json new_zone;
		new_zone["Name"] = "";
		new_zone["Position"] = std::vector<float>{};
		new_zone["ForMap"] = "";
		new_zone["Radius"] = 1800;
		new_zone["PreventPVP"] = false;
		new_zone["PreventStructureDamage"] = false;
		new_zone["PreventFriendlyFire"] = false;
		new_zone["PreventWildDinoDamage"] = false;
		new_zone["PlayerDamageMultiplier"] = 1.0f;
		new_zone["DinoDamageMultiplier"] = 1.0f;
		new_zone["StructureDamageMultiplier"] = 1.0f;
		new_zone["PreventBuilding"] = false;
		new_zone["KillWildDinos"] = false;
		new_zone["OnlyKillAggressiveDinos"] = false;
		new_zone["PreventLeaving"] = false;
		new_zone["PreventEntering"] = false;
		new_zone["EnableEvents"] = false;
		new_zone["ScreenNotifications"] = false;
		new_zone["ChatNotifications"] = false;
		new_zone["GiveDinosInCryopod"] = false;
		new_zone["ShowBubble"] = false;
		new_zone["BubbleColor"] = std::vector<float>{ 1, 0, 0 };
		new_zone["SuccessNotificationColor"] = std::vector<float>{
				0,
				1,
				0,
				1
		};
		new_zone["FailNotificationColor"] = std::vector<float>{
			  1,
			  0,
			  0,
			  1
		};
		new_zone["Messages"] = {
			"You have entered {0}",
			"You have left {0}",
			"You can't build here",
			"You are not allowed to enter",
			"You are not allowed to leave",
		};

		return new_zone;
	}

	void SZCreateZone(APlayerController* PC, FString* cmd, bool)
	{
		TArray<FString> parsed;
		cmd->ParseIntoArray(parsed, L" ", true);

		if (parsed.IsValidIndex(1))
		{
			try
			{
				parsed.RemoveAt(0);
				const FString name = FString::Join(parsed, L" ");

				auto new_zone = DefaultZone();
				new_zone["Name"] = name.ToString();

				const FVector pos = ArkApi::GetApiUtils().GetPosition(PC);
				std::vector<float> pos_vec{ pos.X, pos.Y, pos.Z };

				new_zone["Position"] = pos_vec;

				auto* game_mode = ArkApi::GetApiUtils().GetShooterGameMode();
				if (!game_mode)
					throw std::runtime_error("The map is still loading");
				FString map_name;
				game_mode->GetMapName(&map_name);

				new_zone["ForMap"] = map_name.ToString();

				// Start from the file, not from memory: if it couldn't be loaded, nothing is overwritten.
				ReadConfig();
				auto new_config = config;
				new_config["SafeZones"].push_back(new_zone);
				WriteConfigFile(new_config);

				ReadConfig();
			}
			catch (const std::exception& error)
			{
				ArkApi::GetApiUtils().SendServerMessage((AShooterPlayerController*)PC, { 1, 0, 0 }, "Failed to create zone");

				Log::GetLog()->error("SafeZone could not create the zone: {}", error.what());
				return;
			}
		}
	}

	TArray<FString> SpawnRegions()
	{
		auto* world = ArkApi::GetApiUtils().GetWorld();
		auto* game_data = world ? UPrimalGameData::BPGetGameData() : nullptr;
		const auto* regions = game_data ? game_data->GetPlayerSpawnRegions(world) : nullptr;
		return regions ? *regions : TArray<FString>();
	}

	void SZSpawnPoints_Console(APlayerController* PC, FString*, bool)
	{
		if (PC)
		{
			for (const auto& zone : SpawnRegions())
				ArkApi::GetApiUtils().SendChatMessage((AShooterPlayerController*)PC, "SafeZones", *zone);
		}
	}

	void SZSpawnPoints_Rcon(RCONClientConnection* c, RCONPacket* p, UWorld*)
	{
		if (c
			&& p)
		{
			auto regions = SpawnRegions();
			for (auto& zone : regions)
				c->SendMessageW(p->Id, 0, &zone);
		}
	}

	namespace
	{
		std::vector<PluginGuards::Registration> registrations;
	}

	void Init()
	{
		std::vector<PluginGuards::Registration> next;
		next.reserve(8);
		next.push_back(PluginGuards::ConsoleCommand("SZGiveItems", &SZGiveItems));
		next.push_back(PluginGuards::RconCommand("SZGiveItems", &SZGiveItems_RCON));
		next.push_back(PluginGuards::ConsoleCommand("SZEnterSettings", &SZEnterSettings));
		next.push_back(PluginGuards::ConsoleCommand("SZReloadConfig", &SZReloadConfig));
		next.push_back(PluginGuards::RconCommand("SZReloadConfig", &SZReloadConfig_RCON));
		next.push_back(PluginGuards::ConsoleCommand("SZCreateZone", &SZCreateZone));
		next.push_back(PluginGuards::ConsoleCommand("SZShowSpawnPoints", &SZSpawnPoints_Console));
		next.push_back(PluginGuards::RconCommand("SZShowSpawnPoints", &SZSpawnPoints_Rcon));
		registrations = std::move(next);
	}

	void Clean()
	{
		registrations.clear();
	}
}
