#include <API/ARK/Ark.h>

#include <memory>

#include "PluginGuards.h"

#pragma comment(lib, "ArkApi.lib")

namespace
{
	AShooterCharacter* GetAdminCharacter(APlayerController* controller)
	{
		if (!controller || !controller->IsA(AShooterPlayerController::GetPrivateStaticClass()))
			return nullptr;

		auto* player = static_cast<AShooterPlayerController*>(controller);
		if (!player->bIsAdmin()())
			return nullptr;

		auto* character = player->GetPlayerCharacter();
		return character && !character->IsDead() ? character : nullptr;
	}

	void ClearOwnership(APrimalStructure& structure, bool clear_team)
	{
		FString empty_name;
		structure.OwningPlayerIDField() = 0;
		structure.OwningPlayerNameField() = empty_name;
		if (clear_team)
			structure.OwnerNameField() = empty_name;
		structure.NetUpdateOriginalOwnerNameAndID(0, &empty_name);
		if (clear_team)
			structure.NetUpdateTeamAndOwnerName(0, &empty_name);
	}

	void ClearAimedStructures(APlayerController* controller, bool clear_team)
	{
		auto* character = GetAdminCharacter(controller);
		if (!character)
			return;

		AActor* actor = character->GetAimedActor(ECollisionChannel::ECC_GameTraceChannel1, nullptr,
		                                         0.0f, 0.0f, nullptr, nullptr, false, false, false);
		if (!actor || !actor->IsA(APrimalStructure::GetPrivateStaticClass()))
			return;

		auto* structure = static_cast<APrimalStructure*>(actor);
		TArray<APrimalStructure*> linked_structures;
		structure->GetAllLinkedStructures(&linked_structures);
		ClearOwnership(*structure, clear_team);
		for (auto* linked : linked_structures)
		{
			if (linked && linked != structure)
				ClearOwnership(*linked, clear_team);
		}
	}
}

void RemoveOwnershipRadiusCmd(APlayerController* player_controller, FString* cmd, bool)
{
	if (!cmd || !GetAdminCharacter(player_controller))
		return;

	auto* world = ArkApi::GetApiUtils().GetWorld();
	if (!world)
		return;

	TArray<FString> parsed;
	cmd->ParseIntoArray(parsed, L" ", true);
	if (!parsed.IsValidIndex(1))
		return;

	int radius;
	try
	{
		size_t length = 0;
		radius = std::stoi(*parsed[1], &length);
		if (radius <= 0 || length != static_cast<size_t>(parsed[1].Len()))
			return;
	}
	catch (const std::exception& exception)
	{
		Log::GetLog()->warn("Invalid RemoveOwnershipRadius argument: {}", exception.what());
		return;
	}

	TArray<AActor*> structures;
	TArray<AActor*> actors_ignore;
	TArray<TEnumAsByte<enum EObjectTypeQuery>> types;
	auto* structure_class = APrimalStructure::GetPrivateStaticClass();
	UKismetSystemLibrary::SphereOverlapActors_NEW(world, ArkApi::IApiUtils::GetPosition(player_controller),
	                                              static_cast<float>(radius), &types, structure_class,
	                                              &actors_ignore, &structures);

	for (auto* actor : structures)
	{
		if (actor && actor->IsA(structure_class))
			ClearOwnership(*static_cast<APrimalStructure*>(actor), false);
	}
}

void RemoveOwnershipCmd(APlayerController* player_controller, FString*, bool)
{
	ClearAimedStructures(player_controller, false);
}

void RemoveAllOwnershipCmd(APlayerController* player_controller, FString*, bool)
{
	ClearAimedStructures(player_controller, true);
}

namespace
{
	struct PluginState
	{
		PluginGuards::Registration radius_command;
		PluginGuards::Registration aimed_command;
		PluginGuards::Registration aimed_all_command;
	};

	std::unique_ptr<PluginState> state;
}

extern "C" __declspec(dllexport) void Plugin_Init()
{
	if (state)
		return;

	Log::Get().Init("RemoveOwnership");

	auto next = std::make_unique<PluginState>();
	next->radius_command = PluginGuards::ConsoleCommand("RemoveOwnershipRadius", &RemoveOwnershipRadiusCmd);
	next->aimed_command = PluginGuards::ConsoleCommand("RemoveOwnership", &RemoveOwnershipCmd);
	next->aimed_all_command = PluginGuards::ConsoleCommand("RemoveAllOwnership", &RemoveAllOwnershipCmd);
	state = std::move(next);
}

extern "C" __declspec(dllexport) void Plugin_Unload()
{
	state.reset();
}
