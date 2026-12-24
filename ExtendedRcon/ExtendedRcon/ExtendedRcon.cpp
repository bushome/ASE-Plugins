#include "Helper.h"

#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

#include "PluginGuards.h"

#pragma comment(lib, "ArkApi.lib")

namespace
{
	// FindNativeOffset is only exported by some AseApi builds, so it is looked up at run time. Without it the
	// official API's GetAddress is used: it reports an unknown function as the module base and an unknown
	// field as offset 0.
	using FindNativeOffsetFn = bool (*)(const char*, intptr_t*);

	FindNativeOffsetFn NativeFinder()
	{
		static const FindNativeOffsetFn finder = []() -> FindNativeOffsetFn
		{
			HMODULE api = nullptr;
			const auto anchor = static_cast<LPVOID (*)(const std::string&)>(&GetAddress);
			if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
					reinterpret_cast<LPCWSTR>(anchor), &api) || api == nullptr)
				return nullptr;
			return reinterpret_cast<FindNativeOffsetFn>(reinterpret_cast<void*>(
				GetProcAddress(api, "?FindNativeOffset@@YA_NPEBDPEA_J@Z")));
		}();
		return finder;
	}

	bool HasNativeFunction(const char* name)
	{
		if (const FindNativeOffsetFn finder = NativeFinder())
			return finder(name, nullptr);
		const LPVOID address = GetAddress(std::string(name));
		return address != nullptr && address != static_cast<LPVOID>(GetModuleHandleW(nullptr));
	}

	bool FieldOffsetOf(const char* name, intptr_t* offset)
	{
		if (const FindNativeOffsetFn finder = NativeFinder())
			return finder(name, offset);
		const auto found = static_cast<intptr_t>(GetAddress(nullptr, std::string(name)));
		if (offset)
			*offset = found;
		return found != 0;
	}
}

namespace
{
	// Dino IDs are unsigned 32-bit numbers. The signed form of the upper half is accepted as well.
	unsigned int ParseDinoId(const FString& text)
	{
		const long long value = std::stoll(*text);
		if (value < (std::numeric_limits<int>::min)() || value > (std::numeric_limits<unsigned int>::max)())
			throw std::out_of_range("dino ID");
		return static_cast<unsigned int>(value);
	}

	// Runs visit for every connected player. False if there's no world yet.
	template <typename Visitor>
	bool ForEachPlayer(Visitor&& visit)
	{
		UWorld* world = ArkApi::GetApiUtils().GetWorld();
		if (!world)
			return false;

		// A copy: visiting a player can change the game's own list.
		const auto player_controllers = world->PlayerControllerListField();
		for (TWeakObjectPtr<APlayerController> player_controller : player_controllers)
		{
			APlayerController* controller = player_controller.Get();
			if (controller && controller->IsA(AShooterPlayerController::GetPrivateStaticClass()))
				visit(static_cast<AShooterPlayerController*>(controller));
		}
		return true;
	}

	// Runs visit for every dino of a team. False if there's no world yet.
	template <typename Visitor>
	bool ForEachTeamDino(int team, Visitor&& visit)
	{
		UWorld* world = ArkApi::GetApiUtils().GetWorld();
		if (!world)
			return false;

		TArray<AActor*> found_actors;
		UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(world), APrimalDinoCharacter::GetPrivateStaticClass(),
		                                      &found_actors);
		for (AActor* actor : found_actors)
		{
			if (actor && actor->TargetingTeamField() == team)
				visit(static_cast<APrimalDinoCharacter*>(actor));
		}
		return true;
	}

	constexpr auto server_not_ready = "The server is still starting";
}

void GiveItemNum(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(5))
	{
		uint64 steam_id;
		int item_id;
		int quantity;
		float quality;
		bool force_bp;

		try
		{
			steam_id = std::stoull(*parsed[1]);
			item_id = std::stoi(*parsed[2]);
			quantity = std::stoi(*parsed[3]);
			quality = std::stof(*parsed[4]);
			force_bp = std::stoi(*parsed[5]) != 0;
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		AShooterPlayerController* shooter_pc = ArkApi::GetApiUtils().FindPlayerFromSteamId(steam_id);
		if (!shooter_pc)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find player from the given steam id");
			return;
		}

		const bool result = shooter_pc->GiveItemNum(item_id, quantity, quality, force_bp);

		SendRconReply(rcon_connection, rcon_packet->Id, result ? "Successfully gave items" : "Request has failed");
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void GiveItemCmd(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(5))
	{
		uint64 steam_id;
		FString blueprint;
		int quantity;
		float quality;
		bool force_bp;

		try
		{
			steam_id = std::stoull(*parsed[1]);
			blueprint = parsed[2];
			quantity = std::stoi(*parsed[3]);
			quality = std::stof(*parsed[4]);
			force_bp = std::stoi(*parsed[5]) != 0;
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		AShooterPlayerController* shooter_pc = ArkApi::GetApiUtils().FindPlayerFromSteamId(steam_id);
		if (!shooter_pc)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find player from the given steam id");
			return;
		}

		const bool result = GiveItem(shooter_pc, &blueprint, quantity, quality, force_bp);

		SendRconReply(rcon_connection, rcon_packet->Id, result ? "Successfully gave items" : "Request has failed");
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void GiveItemToAll(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(4))
	{
		FString blueprint;
		int quantity;
		float quality;
		bool force_bp;

		try
		{
			blueprint = parsed[1];
			quantity = std::stoi(*parsed[2]);
			quality = std::stof(*parsed[3]);
			force_bp = std::stoi(*parsed[4]) != 0;
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		if (!ForEachPlayer([&](AShooterPlayerController* shooter_pc)
			{
				GiveItem(shooter_pc, &blueprint, quantity, quality, force_bp);
			}))
		{
			SendRconReply(rcon_connection, rcon_packet->Id, server_not_ready);
			return;
		}

		SendRconReply(rcon_connection, rcon_packet->Id, "Successfully gave items");
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void AddExperience(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(4))
	{
		uint64 steam_id;
		float how_much;
		bool from_tribe_share;
		bool prevent_sharing;

		try
		{
			steam_id = std::stoull(*parsed[1]);
			how_much = std::stof(*parsed[2]);
			from_tribe_share = std::stoi(*parsed[3]) != 0;
			prevent_sharing = std::stoi(*parsed[4]) != 0;
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		AShooterPlayerController* shooter_pc = ArkApi::GetApiUtils().FindPlayerFromSteamId(steam_id);
		if (!shooter_pc)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find player from the given steam id");
			return;
		}

		shooter_pc->AddExperience(how_much, from_tribe_share, prevent_sharing);

		SendRconReply(rcon_connection, rcon_packet->Id, "Successfully added experience");
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void SetPlayerPos(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(4))
	{
		uint64 steam_id;
		float x;
		float y;
		float z;

		try
		{
			steam_id = std::stoull(*parsed[1]);
			x = std::stof(*parsed[2]);
			y = std::stof(*parsed[3]);
			z = std::stof(*parsed[4]);
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		AShooterPlayerController* shooter_pc = ArkApi::GetApiUtils().FindPlayerFromSteamId(steam_id);
		if (!shooter_pc)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find player from the given steam id");
			return;
		}

		shooter_pc->SetPlayerPos(x, y, z);

		SendRconReply(rcon_connection, rcon_packet->Id, "Successfully teleported player");
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void GetPlayerPos(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(1))
	{
		uint64 steam_id;

		try
		{
			steam_id = std::stoull(*parsed[1]);
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		AShooterPlayerController* shooter_pc = ArkApi::GetApiUtils().FindPlayerFromSteamId(steam_id);
		if (!shooter_pc)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find player from the given steam id");
			return;
		}

		FVector pos = shooter_pc->DefaultActorLocationField();

		SendRconReply(rcon_connection, rcon_packet->Id, pos.ToString());
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void TeleportAllPlayers(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(3))
	{
		float x;
		float y;
		float z;

		try
		{
			x = std::stof(*parsed[1]);
			y = std::stof(*parsed[2]);
			z = std::stof(*parsed[3]);
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		if (!ForEachPlayer([&](AShooterPlayerController* shooter_pc) { shooter_pc->SetPlayerPos(x, y, z); }))
		{
			SendRconReply(rcon_connection, rcon_packet->Id, server_not_ready);
			return;
		}

		SendRconReply(rcon_connection, rcon_packet->Id, "Successfully teleported players");
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void KillPlayer(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(1))
	{
		uint64 steam_id;

		try
		{
			steam_id = std::stoull(*parsed[1]);
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		AShooterPlayerController* shooter_pc = ArkApi::GetApiUtils().FindPlayerFromSteamId(steam_id);
		if (!shooter_pc)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find player from the given steam id");
			return;
		}

		AShooterCharacter* character = shooter_pc->GetPlayerCharacter();
		if (!character || character->IsDead())
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Player has no living character");
			return;
		}

		character->Suicide();

		// Send a reply
		SendRconReply(rcon_connection, rcon_packet->Id, "Successfully killed player");
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void TeleportToPlayer(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(2))
	{
		uint64 steam_id;
		uint64 steam_id2;

		try
		{
			steam_id = std::stoull(*parsed[1]);
			steam_id2 = std::stoull(*parsed[2]);
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		AShooterPlayerController* shooter_pc = ArkApi::GetApiUtils().FindPlayerFromSteamId(steam_id);
		if (!shooter_pc)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find player from the given steam id");
			return;
		}

		AShooterPlayerController* shooter_pc2 = ArkApi::GetApiUtils().FindPlayerFromSteamId(steam_id2);
		if (!shooter_pc2)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find player from the given steam id");
			return;
		}

		std::optional<FString> result = ArkApi::IApiUtils::TeleportToPlayer(shooter_pc, shooter_pc2, false, -1);

		SendRconReply(rcon_connection, rcon_packet->Id, result.value_or("Successfully teleported player"));
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void ListPlayerDinos(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(1))
	{
		uint64 steam_id;

		try
		{
			steam_id = std::stoull(*parsed[1]);
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		AShooterPlayerController* shooter_pc = ArkApi::GetApiUtils().FindPlayerFromSteamId(steam_id);
		if (!shooter_pc)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find player from the given steam id");
			return;
		}

		FString reply = "";

		if (!ForEachTeamDino(shooter_pc->TargetingTeamField(), [&](APrimalDinoCharacter* dino)
			{
				FString dino_name;
				dino->GetDinoDescriptiveName(&dino_name);

				reply += FString::Format(TEXT("{}, ID1={}, ID2={}\n"), *dino_name, dino->DinoID1Field(), dino->DinoID2Field());
			}))
		{
			SendRconReply(rcon_connection, rcon_packet->Id, server_not_ready);
			return;
		}

		SendRconReply(rcon_connection, rcon_packet->Id, reply);
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void GetTribeIdOfPlayer(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(1))
	{
		uint64 steam_id;

		try
		{
			steam_id = std::stoull(*parsed[1]);
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		AShooterGameMode* game_mode = ArkApi::GetApiUtils().GetShooterGameMode();
		if (!game_mode)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, server_not_ready);
			return;
		}

		const unsigned int player_id = game_mode->GetPlayerIDForSteamID(steam_id);

		const int tribe_id = game_mode->GetTribeIDOfPlayerID(player_id);

		SendRconReply(rcon_connection, rcon_packet->Id, "Tribe ID - " + FString::FromInt(tribe_id));
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void SpawnDino(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(7))
	{
		uint64 steam_id;
		int dino_lvl;
		bool force_tame;
		float x;
		float y;
		float z;

		try
		{
			steam_id = std::stoull(*parsed[1]);
			dino_lvl = std::stoi(*parsed[3]);
			force_tame = std::stoi(*parsed[4]) != 0;
			x = std::stof(*parsed[5]);
			y = std::stof(*parsed[6]);
			z = std::stof(*parsed[7]);
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		AShooterPlayerController* shooter_pc = ArkApi::GetApiUtils().FindPlayerFromSteamId(steam_id);
		if (!shooter_pc)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find player from the given steam id");
			return;
		}

		const FString blueprint = parsed[2];
		FVector location{x, y, z};

		ArkApi::GetApiUtils().SpawnDino(shooter_pc, blueprint, &location, dino_lvl, force_tame, false);

		SendRconReply(rcon_connection, rcon_packet->Id, "Successfully spawned dino");
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void GetTribeLog(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	if (!rcon_connection || !rcon_packet)
		return;

	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(1))
	{
		int tribe_id;

		try
		{
			size_t consumed = 0;
			tribe_id = std::stoi(*parsed[1], &consumed);
			if (consumed != static_cast<size_t>(parsed[1].Len()))
			{
				SendRconReply(rcon_connection, rcon_packet->Id, "Invalid tribe ID");
				return;
			}
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		auto* game_mode = ArkApi::GetApiUtils().GetShooterGameMode();
		using StructOperation = void (*)(const UScriptStruct*, void*, int);
		const auto initialize = reinterpret_cast<StructOperation>(GetAddress("UScriptStruct.InitializeScriptStruct"));
		const auto destroy = reinterpret_cast<StructOperation>(GetAddress("UScriptStruct.DestroyScriptStruct"));
		if (!game_mode || !HasNativeFunction("UScriptStruct.InitializeScriptStruct") ||
			!HasNativeFunction("UScriptStruct.DestroyScriptStruct"))
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Tribe data is unavailable on this server build");
			return;
		}

		intptr_t log_offset = 0;
		if (!HasNativeFunction("FTribeData.StaticStruct") ||
			!FieldOffsetOf("UStruct.PropertiesSize", nullptr) || !FieldOffsetOf("UStruct.MinAlignment", nullptr) ||
			!HasNativeFunction("AShooterGameMode.GetOrLoadTribeData") ||
			!HasNativeFunction("FMemory.Malloc") || !HasNativeFunction("FMemory.Free") ||
			!FieldOffsetOf("FTribeData.TribeLog", &log_offset))
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Tribe data is unavailable on this server build");
			return;
		}

		auto* type = FTribeData::StaticStruct();
		if (!type)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Tribe data is unavailable on this server build");
			return;
		}

		const int size = type->PropertiesSizeField();
		const int alignment = type->MinAlignmentField();
		if (size <= 0 || alignment <= 0 || (alignment & (alignment - 1)) != 0)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Invalid native tribe data layout");
			return;
		}

		if (log_offset < 0 || log_offset > size || static_cast<size_t>(size - log_offset) < sizeof(TArray<FString>))
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Invalid native tribe log layout");
			return;
		}

		struct TribeDataDeleter
		{
			const UScriptStruct* type;
			StructOperation destroy = nullptr;
			void operator()(FTribeData* data) const
			{
				if (destroy)
					destroy(type, data, 1);
				FMemory::Free(data);
			}
		};

		const auto mask = static_cast<size_t>(alignment - 1);
		const auto stride = (static_cast<size_t>(size) + mask) & ~mask;
		auto* storage = static_cast<FTribeData*>(FMemory::Malloc(stride, alignment));
		if (!storage)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Failed to allocate tribe data");
			return;
		}
		std::unique_ptr<FTribeData, TribeDataDeleter> tribe_data(storage, TribeDataDeleter{type});
		initialize(type, storage, 1);
		tribe_data.get_deleter().destroy = destroy;

		if (!game_mode->GetOrLoadTribeData(tribe_id, storage))
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Failed to load tribe data");
			return;
		}

		FString reply = "";

		for (const FString& log : tribe_data->TribeLogField())
		{
			reply += log;
			reply += L"\n";
		}

		SendRconReply(rcon_connection, rcon_packet->Id, reply);
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void GetDinoPos(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(2))
	{
		unsigned int dino_id1;
		unsigned int dino_id2;

		try
		{
			dino_id1 = ParseDinoId(parsed[1]);
			dino_id2 = ParseDinoId(parsed[2]);
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		APrimalDinoCharacter* dino = FindDinoWithID(dino_id1, dino_id2);
		if (!dino)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find dino");
			return;
		}

		auto* root = dino->RootComponentField();
		if (!root)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Dino has no position");
			return;
		}
		FVector pos = root->RelativeLocationField();

		FString reply = pos.ToString();
		rcon_connection->SendMessageW(rcon_packet->Id, 0, &reply);
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void SetDinoPos(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(5))
	{
		unsigned int dino_id1;
		unsigned int dino_id2;
		float x;
		float y;
		float z;

		try
		{
			dino_id1 = ParseDinoId(parsed[1]);
			dino_id2 = ParseDinoId(parsed[2]);
			x = std::stof(*parsed[3]);
			y = std::stof(*parsed[4]);
			z = std::stof(*parsed[5]);
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		APrimalDinoCharacter* dino = FindDinoWithID(dino_id1, dino_id2);
		if (!dino)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find dino");
			return;
		}

		FVector pos{x, y, z};
		FRotator rot{0, 0, 0};

		dino->TeleportTo(&pos, &rot, true, false);

		SendRconReply(rcon_connection, rcon_packet->Id, "Successfully teleported dino");
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void SetImprintToPlayer(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(3))
	{
		unsigned int dino_id1;
		unsigned int dino_id2;
		uint64 steam_id;
		try
		{
			dino_id1 = ParseDinoId(parsed[1]);
			dino_id2 = ParseDinoId(parsed[2]);
			steam_id = std::stoull(*parsed[3]);
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		APrimalDinoCharacter* dino = FindDinoWithID(dino_id1, dino_id2);
		if (!dino)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find dino");
			return;
		}
		AShooterPlayerController* shooter_pc = ArkApi::GetApiUtils().FindPlayerFromSteamId(steam_id);
		if (!shooter_pc)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find player from the given steam id");
			return;
		}
		FString playerName;
		shooter_pc->GetPlayerCharacterName(&playerName);
		dino->UpdateImprintingDetails(&playerName, shooter_pc->LinkedPlayerIDField());

		SendRconReply(rcon_connection, rcon_packet->Id, "Successfully changed Imprint on dino");
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void SetImprintQuality(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(3))
	{
		unsigned int dino_id1;
		unsigned int dino_id2;
		float quality;

		try
		{
			dino_id1 = ParseDinoId(parsed[1]);
			dino_id2 = ParseDinoId(parsed[2]);
			quality = std::stof(*parsed[3]);
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		APrimalDinoCharacter* dino = FindDinoWithID(dino_id1, dino_id2);
		if (!dino)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find dino");
			return;
		}
		dino->UpdateImprintingQuality(quality);

		SendRconReply(rcon_connection, rcon_packet->Id, "Successfully changed Imprint Quality on dino");
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void AddDinoExperience(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(3))
	{
		unsigned int dino_id1;
		unsigned int dino_id2;
		float how_much;

		try
		{
			dino_id1 = ParseDinoId(parsed[1]);
			dino_id2 = ParseDinoId(parsed[2]);
			how_much = std::stof(*parsed[3]);
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		APrimalDinoCharacter* dino = FindDinoWithID(dino_id1, dino_id2);
		if (!dino)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find dino");
			return;
		}

		auto* char_status = dino->MyCharacterStatusComponentField();
		if (!char_status)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}
		char_status->AddExperience(how_much, false, EXPType::XP_GENERIC);

		SendRconReply(rcon_connection, rcon_packet->Id, "Successfully added experience to dino");
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void KillDino(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(2))
	{
		unsigned int dino_id1;
		unsigned int dino_id2;

		try
		{
			dino_id1 = ParseDinoId(parsed[1]);
			dino_id2 = ParseDinoId(parsed[2]);
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		APrimalDinoCharacter* dino = FindDinoWithID(dino_id1, dino_id2);
		if (!dino)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find dino");
			return;
		}

		dino->Suicide();

		SendRconReply(rcon_connection, rcon_packet->Id, "Killed dino");
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void ClientChat(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L"'", true);

	if (parsed.IsValidIndex(2))
	{
		ArkApi::GetApiUtils().SendChatMessageToAll(parsed[2], *parsed[1]);

		SendRconReply(rcon_connection, rcon_packet->Id, "Sent message");
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void UnlockEngram(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(2))
	{
		uint64 steam_id;
		FString blueprint;

		try
		{
			steam_id = std::stoull(*parsed[1]);
			blueprint = parsed[2];
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		AShooterPlayerController* shooter_pc = ArkApi::GetApiUtils().FindPlayerFromSteamId(steam_id);
		if (!shooter_pc)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find player from the given steam id");
			return;
		}

		UShooterCheatManager* cheat_manager = static_cast<UShooterCheatManager*>(shooter_pc->CheatManagerField());
		if (!cheat_manager)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Player has no cheat manager");
			return;
		}
		cheat_manager->UnlockEngram(&blueprint);

		SendRconReply(rcon_connection, rcon_packet->Id, "Successfully unlocked engram");
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void ScriptCommand(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(2))
	{
		uint64 steam_id;
		FString command;

		try
		{
			steam_id = std::stoull(*parsed[1]);
			command = msg.Replace(*FString::Format(L"scriptcommand {} ", steam_id), L"");
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		AShooterPlayerController* shooter_pc = ArkApi::GetApiUtils().FindPlayerFromSteamId(steam_id);
		if (!shooter_pc)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find player from the given steam id");
			return;
		}

		UShooterCheatManager* cheat_manager = static_cast<UShooterCheatManager*>(shooter_pc->CheatManagerField());
		if (!cheat_manager)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Player has no cheat manager");
			return;
		}
		cheat_manager->ScriptCommand(&command);

		SendRconReply(rcon_connection, rcon_packet->Id, "Successfully executed");
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void FeedDinos(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(1))
	{
		int team_id;

		try
		{
			team_id = std::stoi(*parsed[1]);
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		if (!ForEachTeamDino(team_id, [](APrimalDinoCharacter* dino)
			{
				if (UPrimalCharacterStatusComponent* char_status = dino->MyCharacterStatusComponentField())
				{
					constexpr int food = EPrimalCharacterStatusValue::Food;
					char_status->CurrentStatusValuesField()()[food] = char_status->MaxStatusValuesField()()[food];
				}
			}))
		{
			SendRconReply(rcon_connection, rcon_packet->Id, server_not_ready);
			return;
		}

		SendRconReply(rcon_connection, rcon_packet->Id, "Successfully executed");
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

void DinoColor(RCONClientConnection* rcon_connection, RCONPacket* rcon_packet, UWorld*)
{
	FString msg = rcon_packet->Body;

	TArray<FString> parsed;
	msg.ParseIntoArray(parsed, L" ", true);

	if (parsed.IsValidIndex(4))
	{
		unsigned int dino_id1;
		unsigned int dino_id2;
		int region;
		int color;

		try
		{
			dino_id1 = ParseDinoId(parsed[1]);
			dino_id2 = ParseDinoId(parsed[2]);
			region = std::stoi(*parsed[3]);
			color = std::stoi(*parsed[4]);
		}
		catch (const std::exception&)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		// A dino has six color regions.
		if (region < 0 || region > 5)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Color region must be 0 to 5");
			return;
		}

		APrimalDinoCharacter* dino = FindDinoWithID(dino_id1, dino_id2);
		if (!dino || dino->IsDead())
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Can't find dino");
			return;
		}

		UFunction* func = dino->FindFunctionChecked(FName("ForceUpdateColorSets", EFindName::FNAME_Find));
		if (!func)
		{
			SendRconReply(rcon_connection, rcon_packet->Id, "Request has failed");
			return;
		}

		int args[] = {region, color};
		dino->ProcessEvent(func, args);

		SendRconReply(rcon_connection, rcon_packet->Id, "Successfully executed");
	}
	else
	{
		SendRconReply(rcon_connection, rcon_packet->Id, "Not enough arguments");
	}
}

namespace
{
	struct RconCommand
	{
		const char* name;
		void (*handler)(RCONClientConnection*, RCONPacket*, UWorld*);
	};

	constexpr RconCommand rcon_commands[] = {
		{"GiveItemNum", &GiveItemNum},
		{"GiveItem", &GiveItemCmd},
		{"GiveItemToAll", &GiveItemToAll},
		{"AddExperience", &AddExperience},
		{"SetPlayerPos", &SetPlayerPos},
		{"GetPlayerPos", &GetPlayerPos},
		{"TeleportAllPlayers", &TeleportAllPlayers},
		{"KillPlayer", &KillPlayer},
		{"TeleportToPlayer", &TeleportToPlayer},
		{"ListPlayerDinos", &ListPlayerDinos},
		{"GetTribeIdOfPlayer", &GetTribeIdOfPlayer},
		{"SpawnDino", &SpawnDino},
		{"GetTribeLog", &GetTribeLog},
		{"GetDinoPos", &GetDinoPos},
		{"SetDinoPos", &SetDinoPos},
		{"SetImprintToPlayer", &SetImprintToPlayer},
		{"SetImprintQuality", &SetImprintQuality},
		{"AddDinoExperience", &AddDinoExperience},
		{"KillDino", &KillDino},
		{"ClientChat", &ClientChat},
		{"UnlockEngram", &UnlockEngram},
		{"ScriptCommand", &ScriptCommand},
		{"FeedDinos", &FeedDinos},
		{"DinoColor", &DinoColor},
	};

	std::vector<PluginGuards::Registration> registrations;
}

extern "C" __declspec(dllexport) void Plugin_Init()
{
	if (!registrations.empty())
		return;

	Log::Get().Init("ExtendedRcon");

	std::vector<PluginGuards::Registration> next;
	next.reserve(std::size(rcon_commands));
	for (const auto& command : rcon_commands)
		next.push_back(PluginGuards::RconCommand(command.name, command.handler));
	registrations = std::move(next);
}

extern "C" __declspec(dllexport) void Plugin_Unload()
{
	registrations.clear();
	registrations.shrink_to_fit();
}
