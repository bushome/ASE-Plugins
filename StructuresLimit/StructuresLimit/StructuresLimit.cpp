#include "json.hpp"

#include <API/ARK/Ark.h>

#include <fstream>
#include <memory>
#include <optional>

#include "PluginGuards.h"

#pragma comment(lib, "ArkApi.lib")

namespace
{
	constexpr int PlacementAllowed = 1;
	constexpr int PlacementDenied = 0;
	constexpr auto PlacementHook = "APrimalStructure.IsAllowedToBuild";
	constexpr auto PlacedHook = "APrimalStructure.PlacedStructure";
	constexpr auto DestroyedHook = "APrimalStructure.Destroyed";
	constexpr auto JoinTribeHook = "AShooterPlayerState.AddToTribe";

	DECLARE_HOOK(APrimalStructure_IsAllowedToBuild, int, APrimalStructure*, APlayerController*, FVector, FRotator,
		FPlacementData*, bool, FRotator, bool);
	DECLARE_HOOK(APrimalStructure_PlacedStructure, void, APrimalStructure*, AShooterPlayerController*);
	DECLARE_HOOK(APrimalStructure_Destroyed, void, APrimalStructure*);
	DECLARE_HOOK(AShooterPlayerState_AddToTribe, bool, AShooterPlayerState*, FTribeData*, bool, bool, bool, APlayerController*);

	struct Rule
	{
		FString name;
		int limit;
	};

	struct Settings
	{
		std::map<FString, size_t> rules_by_path;
		std::vector<Rule> rules;
		int max_amount;
		int check_interval;
		bool ignore_admin;
		float notification_scale;
		float notification_time;
		FString sender;
		FString show_command;
		FString reached_limit;
		FString show_format;
		FString total_format;
		bool show_notification;
		FLinearColor show_color;
		float show_scale;
		float show_time;
		FString inviting_merge_fail;
		FString invited_merge_fail;
		FString inviting_tribe_fail;
		FString invited_player_fail;
	};

	struct Counts
	{
		int total = 0;
		std::vector<int> by_rule;
	};

	struct StructureCount
	{
		int team;
		std::optional<size_t> rule;
	};

	struct ClassRule
	{
		FName name;
		std::optional<size_t> rule;
	};

	struct WorldCounts
	{
		std::unordered_map<int, Counts> teams;
		// Actor pointers are identities here. Destruction erases them and each recount replaces the index.
		std::unordered_map<const APrimalStructure*, StructureCount> actors;
	};

	// The placement, destruction, tribe, command, and timer callbacks run on the game thread.
	Settings settings;
	WorldCounts counts;
	std::unordered_map<UClass*, ClassRule> class_rules;
	UWorld* counted_world = nullptr;
	std::chrono::steady_clock::time_point next_recount;

	// Members are released in reverse order: the commands and timer first, the counting hooks last.
	struct Registrations
	{
		PluginGuards::HookGuard destroyed_hook;
		PluginGuards::HookGuard placed_hook;
		PluginGuards::HookGuard join_tribe_hook;
		PluginGuards::HookGuard placement_hook;
		PluginGuards::Registration timer;
		PluginGuards::Registration show_command;
		PluginGuards::Registration get_bp_command;
	};

	std::unique_ptr<Registrations> registrations;

	Settings ReadConfig()
	{
		std::ifstream file(ArkApi::Tools::GetCurrentDir() + "/ArkApi/Plugins/StructuresLimit/config.json");
		if (!file)
			throw std::runtime_error("Can't open StructuresLimit config.json");

		const auto config = nlohmann::json::parse(file);
		const auto& general = config.at("General");
		const auto& messages = config.at("Messages");
		const auto& structures = config.at("Structures");
		if (!structures.is_object())
			throw std::runtime_error("Structures must be a JSON object");

		const auto read_text = [&](const char* key, const char* fallback)
		{
			return FString(ArkApi::Tools::Utf8Decode(messages.value(key, fallback)).c_str());
		};

		Settings result{};
		result.max_amount = general.at("MaxAmount").get<int>();
		result.check_interval = (std::max)(1, general.value("CheckInterval", 30));
		result.ignore_admin = general.value("IgnoreAdmin", false);
		result.notification_scale = general.value("NotificationScale", 1.3f);
		result.notification_time = general.value("NotificationDisplayTime", 4.0f);
		result.sender = read_text("Sender", "StructuresLimit");
		result.show_command = read_text("ShowLimitsCmd", "/ShowLimits");
		result.reached_limit = read_text("ReachLimit", "You have reached the structure limit.");
		result.show_format = read_text("ShowLimitMsg", "{}: {}/{}\n");
		result.total_format = read_text("TotalLimitMsg", "Total: {}/{}");
		result.show_notification = messages.value("ShowLimitsType", "Chat") == "Notification";
		const auto color = messages.value("NotificationColor", nlohmann::json::object());
		result.show_color = FLinearColor(color.value("Red", 1.0f), color.value("Green", 0.0f), color.value("Blue", 0.5f));
		result.show_scale = messages.value("ShowLimitsScale", 1.0f);
		result.show_time = messages.value("ShowLimitsDisplayTime", 10.0f);
		result.inviting_merge_fail = read_text("InvitingMergeFail", "The combined tribes would exceed a structure limit.");
		result.invited_merge_fail = read_text("InvitedMergeFail", "The combined tribes would exceed a structure limit.");
		result.inviting_tribe_fail = read_text("InvitingTribeFail", "That player would put your tribe over a structure limit.");
		result.invited_player_fail = read_text("InvitedPlayerFail", "Joining this tribe would exceed a structure limit.");
		if (result.max_amount < 0 || result.show_command.IsEmpty())
			throw std::runtime_error("MaxAmount must be nonnegative and ShowLimitsCmd must be set");

		result.rules.reserve(structures.size());
		for (auto it = structures.begin(); it != structures.end(); ++it)
		{
			const int limit = it.value().at("Count").get<int>();
			if (limit < 0)
				throw std::runtime_error("Structure Count must be nonnegative for " + it.key());
			FString path(ArkApi::Tools::Utf8Decode(it.key()).c_str());
			result.rules_by_path.emplace(path, result.rules.size());
			result.rules.push_back({FString(ArkApi::Tools::Utf8Decode(it.value().value("Name", it.key())).c_str()), limit});
		}
		return result;
	}

	std::optional<size_t> RuleForClass(UClass* item_class)
	{
		if (!item_class || settings.rules.empty())
			return std::nullopt;

		const FName name = item_class->NameField();
		const auto cached = class_rules.find(item_class);
		if (cached != class_rules.end() && cached->second.name.ComparisonIndex == name.ComparisonIndex &&
			cached->second.name.Number == name.Number)
			return cached->second.rule;

		const auto configured = settings.rules_by_path.find(ArkApi::IApiUtils::GetClassBlueprint(item_class));
		const auto rule = configured == settings.rules_by_path.end() ? std::nullopt : std::optional<size_t>(configured->second);
		class_rules.insert_or_assign(item_class, ClassRule{name, rule});
		return rule;
	}

	std::optional<size_t> RuleForStructure(APrimalStructure& structure)
	{
		if (const auto rule = RuleForClass(structure.ClassField()))
			return rule;
		if (const auto rule = RuleForClass(structure.PickupGivesItemField().uClass))
			return rule;
		return RuleForClass(structure.ConsumesPrimalItemField().uClass);
	}

	void CountStructure(WorldCounts& current, APrimalStructure& structure)
	{
		const int team = structure.TargetingTeamField();
		if (team == 0 || current.actors.find(&structure) != current.actors.end())
			return;

		auto& team_counts = current.teams[team];
		const auto rule = RuleForStructure(structure);
		team_counts.by_rule.resize(settings.rules.size());
		current.actors.emplace(&structure, StructureCount{team, rule});
		++team_counts.total;
		if (rule)
			++team_counts.by_rule[*rule];
	}

	void Recount(UWorld* world)
	{
		WorldCounts fresh;
		class_rules.clear();
		if (world)
		{
			auto* structure_class = APrimalStructure::GetPrivateStaticClass();
			for (auto* level : world->LevelsField())
			{
				if (!level)
					continue;

				for (auto* actor : level->GetActorsField())
				{
					if (actor && actor->IsA(structure_class) && !actor->bPendingKillPending()())
						CountStructure(fresh, *static_cast<APrimalStructure*>(actor));
				}
			}
		}
		counts = std::move(fresh);
		counted_world = world;
		next_recount = std::chrono::steady_clock::now() + std::chrono::seconds(settings.check_interval);
	}

	void Update()
	{
		auto* world = ArkApi::GetApiUtils().GetWorld();
		if (world != counted_world || (world && std::chrono::steady_clock::now() >= next_recount))
			Recount(world);
	}

	AShooterPlayerController* ShooterController(APlayerController* controller)
	{
		return controller && controller->IsA(AShooterPlayerController::GetPrivateStaticClass())
			? static_cast<AShooterPlayerController*>(controller) : nullptr;
	}

	const Counts& TeamCounts(int team)
	{
		static const Counts empty;
		const auto found = counts.teams.find(team);
		return found == counts.teams.end() ? empty : found->second;
	}

	int RuleCount(const Counts& team, size_t rule)
	{
		return team.by_rule.empty() ? 0 : team.by_rule[rule];
	}

	bool CheckPlacement(APrimalStructure& structure, APlayerController* controller)
	{
		auto* player = ShooterController(controller);
		if (!player || (settings.ignore_admin && player->bIsAdmin()()))
			return true;

		Update();
		const int team = player->TargetingTeamField();
		if (!counted_world || team == 0)
			return true;

		const auto& current = TeamCounts(team);
		const auto rule = RuleForStructure(structure);
		if (current.total < settings.max_amount &&
			(!rule || RuleCount(current, *rule) < settings.rules[*rule].limit))
			return true;

		ArkApi::GetApiUtils().SendNotification(player, FColorList::Red, settings.notification_scale,
			settings.notification_time, nullptr, L"{}", *settings.reached_limit);
		return false;
	}

	int Hook_APrimalStructure_IsAllowedToBuild(APrimalStructure* structure, APlayerController* controller, FVector location,
		FRotator rotation, FPlacementData* placement, bool skip_range, FRotator view, bool final_placement)
	{
		const int result = APrimalStructure_IsAllowedToBuild_original(structure, controller, location, rotation,
			placement, skip_range, view, final_placement);
		if (result != PlacementAllowed || !final_placement)
			return result;

		// No exception may leave a hook. If the limit can't be checked, the game's own answer stands.
		return PluginGuards::Guarded("StructuresLimit placement check",
			[&] { return CheckPlacement(*structure, controller) ? result : PlacementDenied; }, [&] { return result; });
	}

	void Hook_APrimalStructure_PlacedStructure(APrimalStructure* structure, AShooterPlayerController* player)
	{
		APrimalStructure_PlacedStructure_original(structure, player);
		PluginGuards::Guarded("StructuresLimit placed structure", [&]
		{
			if (!structure->bPendingKillPending()())
				CountStructure(counts, *structure);
		}, [] {});
	}

	void ForgetStructure(const APrimalStructure* structure)
	{
		const auto found = counts.actors.find(structure);
		if (found == counts.actors.end())
			return;

		auto& team = counts.teams.at(found->second.team);
		--team.total;
		if (found->second.rule)
			--team.by_rule[*found->second.rule];
		counts.actors.erase(found);
	}

	void Hook_APrimalStructure_Destroyed(APrimalStructure* structure)
	{
		PluginGuards::Guarded("StructuresLimit destroyed structure", [&] { ForgetStructure(structure); }, [] {});
		APrimalStructure_Destroyed_original(structure);
	}

	bool WouldExceedLimit(const Counts& source, const Counts& destination)
	{
		if (source.total == 0)
			return false;
		if (static_cast<int64>(source.total) + destination.total > settings.max_amount)
			return true;
		for (size_t rule = 0; rule < settings.rules.size(); ++rule)
		{
			const int incoming = RuleCount(source, rule);
			if (incoming > 0 && static_cast<int64>(incoming) + RuleCount(destination, rule) > settings.rules[rule].limit)
				return true;
		}
		return false;
	}

	bool MayJoinTribe(AShooterPlayerState* state, FTribeData* tribe, bool merge, bool force, bool from_invite,
		APlayerController* inviter)
	{
		auto* player = ShooterController(state->GetOwnerController());
		auto* current_tribe = state->MyTribeDataField();
		// Ordinary invitations from an existing tribe leave that tribe's structures behind.
		if (player && tribe && !force && from_invite && (merge || !current_tribe || current_tribe->TribeIDField() == 0) &&
			!(settings.ignore_admin && player->bIsAdmin()()))
		{
			Update();
			const int source = player->TargetingTeamField();
			const int destination = tribe->TribeIDField();
			if (source != 0 && destination != 0 && source != destination &&
				WouldExceedLimit(TeamCounts(source), TeamCounts(destination)))
			{
				auto& api = ArkApi::GetApiUtils();
				api.SendChatMessage(player, settings.sender, L"{}",
					*(merge ? settings.invited_merge_fail : settings.invited_player_fail));
				if (auto* admin = ShooterController(inviter))
					api.SendChatMessage(admin, settings.sender, L"{}",
						*(merge ? settings.inviting_merge_fail : settings.inviting_tribe_fail));
				return false;
			}
		}
		return true;
	}

	bool Hook_AShooterPlayerState_AddToTribe(AShooterPlayerState* state, FTribeData* tribe, bool merge, bool force,
		bool from_invite, APlayerController* inviter)
	{
		const bool allowed = PluginGuards::Guarded("StructuresLimit tribe check",
			[&] { return MayJoinTribe(state, tribe, merge, force, from_invite, inviter); }, [] { return true; });
		if (!allowed)
			return false;

		const bool added = AShooterPlayerState_AddToTribe_original(state, tribe, merge, force, from_invite, inviter);
		if (added)
			next_recount = {};
		return added;
	}

	void ShowStructuresLimits(AShooterPlayerController* player, FString*, EChatSendMode::Type)
	{
		if (ArkApi::IApiUtils::IsPlayerDead(player))
			return;

		Update();
		try
		{
			const auto& team = TeamCounts(player->TargetingTeamField());
			FString text;
			for (size_t i = 0; i < settings.rules.size(); ++i)
			{
				const auto& rule = settings.rules[i];
				text += FString::Format(*settings.show_format, *rule.name, RuleCount(team, i), rule.limit);
			}
			text += FString::Format(*settings.total_format, team.total, settings.max_amount);
			auto& api = ArkApi::GetApiUtils();
			if (settings.show_notification)
				api.SendNotification(player, settings.show_color, settings.show_scale, settings.show_time, nullptr, L"{}", *text);
			else
				api.SendChatMessage(player, settings.sender, L"{}", *text);
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->warn("Could not show structure limits: {}", exception.what());
		}
	}

	void GetBpPathCmd(APlayerController* controller, FString*, bool)
	{
		auto* player = ShooterController(controller);
		auto* character = player ? player->GetPlayerCharacter() : nullptr;
		if (!character || character->IsDead())
			return;

		auto* actor = character->GetAimedActor(ECollisionChannel::ECC_GameTraceChannel2, nullptr,
			0.0f, 0.0f, nullptr, nullptr, false, false, false);
		if (!actor || !actor->IsA(APrimalStructure::GetPrivateStaticClass()))
			return;

		auto* structure = static_cast<APrimalStructure*>(actor);
		auto* item = structure->PickupGivesItemField().uClass;
		if (!item)
			item = structure->ConsumesPrimalItemField().uClass;
		const auto path = ArkApi::IApiUtils::GetClassBlueprint(item ? item : structure->ClassField());
		ArkApi::GetApiUtils().SendChatMessage(player, settings.sender, L"{}", *path);
		Log::GetLog()->info("Structure blueprint: {}", path.ToString());
	}

	void ClearState()
	{
		counts = {};
		class_rules = {};
		settings = {};
		counted_world = nullptr;
		next_recount = {};
	}
}

extern "C" __declspec(dllexport) void Plugin_Unload()
{
	registrations.reset();
	ClearState();
}

extern "C" __declspec(dllexport) void Plugin_Init()
{
	if (registrations)
		return;

	Log::Get().Init("StructuresLimit");

	try
	{
		settings = ReadConfig();

		auto next = std::make_unique<Registrations>();
		next->destroyed_hook = PluginGuards::HookGuard(DestroyedHook, &Hook_APrimalStructure_Destroyed,
			&APrimalStructure_Destroyed_original);
		next->placed_hook = PluginGuards::HookGuard(PlacedHook, &Hook_APrimalStructure_PlacedStructure,
			&APrimalStructure_PlacedStructure_original);
		next->join_tribe_hook = PluginGuards::HookGuard(JoinTribeHook, &Hook_AShooterPlayerState_AddToTribe,
			&AShooterPlayerState_AddToTribe_original);
		next->placement_hook = PluginGuards::HookGuard(PlacementHook, &Hook_APrimalStructure_IsAllowedToBuild,
			&APrimalStructure_IsAllowedToBuild_original);
		next->timer = PluginGuards::TimerCallback("StructuresLimit", &Update);
		next->show_command = PluginGuards::ChatCommand(settings.show_command, &ShowStructuresLimits);
		next->get_bp_command = PluginGuards::ConsoleCommand("GetBp", &GetBpPathCmd);

		if (ArkApi::GetApiUtils().GetStatus() == ArkApi::ServerStatus::Ready)
			Update();
		registrations = std::move(next);
	}
	catch (...)
	{
		ClearState();
		throw;
	}
}
