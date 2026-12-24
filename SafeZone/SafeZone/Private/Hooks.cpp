#include "Hooks.h"

#include "SafeZoneManager.h"
#include "SafeZones.h"
#include "PluginGuards.h"
#include "SzTools.h"

#include <limits>
#include <optional>
#include <vector>


namespace SafeZones::Hooks
{
	DECLARE_HOOK(AShooterGameMode_InitGame, void, AShooterGameMode*, FString*, FString*, FString*);

	DECLARE_HOOK(APrimalStructure_IsAllowedToBuild, int, APrimalStructure*, APlayerController*, FVector, FRotator,
		FPlacementData*, bool, FRotator, bool);
	DECLARE_HOOK(APrimalCharacter_TakeDamage, float, APrimalCharacter*, float, const FDamageEvent&, AController*, AActor*);
	DECLARE_HOOK(APrimalStructure_TakeDamage, float, APrimalStructure*, float, const FDamageEvent&, AController*, AActor*);
	DECLARE_HOOK(APrimalDinoCharacter_CanCarryCharacter, bool, APrimalDinoCharacter*, APrimalCharacter*);

	DECLARE_HOOK(AShooterPlayerController_ServerRequestRespawnAtPoint_Impl, void, AShooterPlayerController *, int , int);
	DECLARE_HOOK(AShooterPlayerState_ServerRequestCreateNewPlayer_Impl, void, AShooterPlayerState *, DWORD64);

	DECLARE_HOOK(AActor_ReceiveActorBeginOverlap, void, AActor*, AActor*);
	DECLARE_HOOK(AActor_ReceiveActorEndOverlap, void, AActor*, AActor*);

	DECLARE_HOOK(AShooterCharacter_CanDragCharacter, bool, AShooterCharacter*, APrimalCharacter*);
	DECLARE_HOOK(APrimalCharacter_CanBeCarried, bool, APrimalCharacter*, APrimalCharacter*);
	DECLARE_HOOK(AShooterCharacter_AllowGrappling_Implementation, bool, AShooterCharacter*);
	DECLARE_HOOK(APrimalBuff_Grappled_CanPullChar_Implementation, bool, APrimalBuff_Grappled*, APrimalCharacter*, const bool);
	DECLARE_HOOK(AShooterProjectile_OnImpact, void, AShooterProjectile*, FHitResult*, bool);
	DECLARE_HOOK(AShooterGameMode_IsTribeWar, bool, AShooterGameMode*, int, int);
	DECLARE_HOOK(AShooterGameMode_StartNewShooterPlayer, void, AShooterGameMode*, APlayerController*, bool, bool, FPrimalPlayerCharacterConfigStruct*, UPrimalPlayerData*);
	DECLARE_HOOK(APrimalDinoCharacter_BeginPlay, void, APrimalDinoCharacter*);


	namespace
	{
		// No exception may leave a hook: it would end the server. Every hook below runs the plugin's own part through
		// Guarded, which logs the error, and calls the game's function outside it. If a check fails with an error,
		// the game's own rules apply.
		using PluginGuards::Guarded;

		class ScopedTribeWar
		{
		public:
			ScopedTribeWar(std::shared_ptr<SafeZone> zone, int first, int second)
				: zone_(std::move(zone)), first_(first), second_(second)
			{
				zone_->AddTribesPairForTribeWarCheck(first_, second_);
			}

			~ScopedTribeWar()
			{
				Guarded("SafeZone tribe war cleanup", [this] { zone_->RemoveTribesFromTribeWarPair(first_, second_); }, [] {});
			}

			ScopedTribeWar(const ScopedTribeWar&) = delete;
			ScopedTribeWar& operator=(const ScopedTribeWar&) = delete;

		private:
			std::shared_ptr<SafeZone> zone_;
			const int first_;
			const int second_;
		};

		bool IsProtected(AActor* actor, int type, AActor* caused_by = nullptr)
		{
			return Guarded("SafeZone protection check",
				[&] { return SafeZoneManager::Get().CheckActorAction(actor, type, caused_by); }, [] { return false; });
		}

		// Lets tribes fight in a PvP zone on a PvE server, for the length of one damage call.
		void AllowTribeWar(std::optional<ScopedTribeWar>& war, AActor* target, AActor* causer)
		{
			if (!target || !causer || !SafeZoneManager::ShouldDoTribeWarCheck())
				return;

			const int target_team = target->TargetingTeamField();
			const int causer_team = causer->TargetingTeamField();
			auto* root = target->RootComponentField();
			auto zone = root ? SafeZoneManager::Get().GetNearestZone(root->RelativeLocationField()) : nullptr;
			if (zone
				&& !zone->prevent_pvp
				&& zone->IsOverlappingActor(target)
				&& target_team > 50000
				&& causer_team > 50000)
				war.emplace(std::move(zone), target_team, causer_team);
		}

		FString SpawnRegionName(int index)
		{
			auto* world = ArkApi::GetApiUtils().GetWorld();
			auto* game_data = world ? UPrimalGameData::BPGetGameData() : nullptr;
			auto* regions = game_data ? game_data->GetPlayerSpawnRegions(world) : nullptr;
			return regions && regions->IsValidIndex(index) ? (*regions)[index] : FString();
		}
	}

	void Hook_AShooterGameMode_InitGame(AShooterGameMode* a_shooter_game_mode, FString* map_name, FString* options,
	                                    FString* error_message)
	{
		AShooterGameMode_InitGame_original(a_shooter_game_mode, map_name, options, error_message);

		Guarded("SafeZone map start", []
		{
			Tools::Timer::Get().DelayExec(
				[]()
				{
					SafeZoneManager::Get().ClearAllTriggerSpheres();
					SafeZoneManager::Get().ReloadConfiguredZones();
				},
				1);
		}, [] {});
	}

	int Hook_APrimalStructure_IsAllowedToBuild(APrimalStructure* _this, APlayerController* PC, FVector AtLocation,
	                                           FRotator AtRotation, FPlacementData* OutPlacementData,
	                                           bool bDontAdjustForMaxRange, FRotator PlayerViewRotation,
	                                           bool bFinalPlacement)
	{
		if (bFinalPlacement 
			&& PC 
			&& !Guarded("SafeZone building check", [&] { return SafeZoneManager::Get().CanBuild(PC, AtLocation, true); },
				[] { return true; }))
			return 0;

		return APrimalStructure_IsAllowedToBuild_original(_this, PC, AtLocation, AtRotation, OutPlacementData,
		                                                  bDontAdjustForMaxRange, PlayerViewRotation, bFinalPlacement);
	}

	float Hook_APrimalCharacter_TakeDamage(APrimalCharacter* _this, float Damage, const FDamageEvent& DamageEvent,
	                                       AController* EventInstigator, AActor* DamageCauser)
	{
		bool blocked = false;
		std::optional<ScopedTribeWar> temporary_war;
		Guarded("SafeZone character damage", [&]
		{
			if (!_this || _this->IsDead())
				return;
			blocked = SafeZoneManager::Get().CheckActorAction(_this, 1, DamageCauser);
			if (blocked)
				return;
			Damage *= SafeZoneManager::Get().GetDamageMultiplier(_this, false);
			AllowTribeWar(temporary_war, _this, DamageCauser);
		}, [] {});

		if (blocked)
			return 0.f;
		return APrimalCharacter_TakeDamage_original(_this, Damage, DamageEvent, EventInstigator, DamageCauser);
	}

	float Hook_APrimalStructure_TakeDamage(APrimalStructure* _this, float Damage, const FDamageEvent& DamageEvent,
		AController* EventInstigator, AActor* DamageCauser)
	{
		bool blocked = false;
		std::optional<ScopedTribeWar> temporary_war;
		Guarded("SafeZone structure damage", [&]
		{
			blocked = SafeZoneManager::Get().CheckActorAction(_this, 2, DamageCauser);
			if (blocked)
				return;
			Damage *= SafeZoneManager::Get().GetDamageMultiplier(_this, true);
			AllowTribeWar(temporary_war, _this, DamageCauser);
		}, [] {});

		if (blocked)
			return 0.f;
		return APrimalStructure_TakeDamage_original(_this, Damage, DamageEvent, EventInstigator, DamageCauser);
	}

	bool Hook_APrimalDinoCharacter_CanCarryCharacter(APrimalDinoCharacter* _this, APrimalCharacter* CanCarryPawn)
	{
		return IsProtected(CanCarryPawn, 1, _this)
			       ? false
			       : APrimalDinoCharacter_CanCarryCharacter_original(_this, CanCarryPawn);
	}

	bool  Hook_APrimalCharacter_CanBeCarried(APrimalCharacter* _this, APrimalCharacter* ByCarrier)
	{
		return IsProtected(_this, 1, ByCarrier) 
			? false 
			: APrimalCharacter_CanBeCarried_original(_this, ByCarrier);
	}

	bool  Hook_AShooterCharacter_CanDragCharacter(AShooterCharacter* _this, APrimalCharacter* Character)
	{
		return IsProtected(Character, 1, _this)
			? false
			: AShooterCharacter_CanDragCharacter_original(_this, Character);
	}

	bool  Hook_AShooterCharacter_AllowGrappling_Implementation(AShooterCharacter* _this)
	{
		return IsProtected(_this, 1)
			? false
			: AShooterCharacter_AllowGrappling_Implementation_original(_this);
	}

	bool Hook_APrimalBuff_Grappled_CanPullChar_Implementation(APrimalBuff_Grappled* _this, APrimalCharacter* ForChar, const bool bForStart)
	{
		return IsProtected(ForChar, 1, _this->OwnerField())
			? false
			: APrimalBuff_Grappled_CanPullChar_Implementation_original(_this, ForChar, bForStart);
	}

	void Hook_AShooterProjectile_OnImpact(AShooterProjectile* _this, FHitResult* HitResult, bool bFromReplication)
	{
		const bool blocked = Guarded("SafeZone grappling hook", [&]
		{
			if (!_this || !HitResult || !_this->IsA(APrimalProjectileGrapplingHook::GetPrivateStaticClass()))
				return false;
			AActor* hitActor = HitResult->GetActor();
			return hitActor && hitActor->IsA(APrimalCharacter::GetPrivateStaticClass()) &&
				SafeZoneManager::Get().CheckActorAction(hitActor, 1, _this->DamageCauserField());
		}, [] { return false; });

		if (blocked)
		{
			_this->Destroy(false, false);
			return;
		}
		AShooterProjectile_OnImpact_original(_this, HitResult, bFromReplication);
	}

	void TeleportPlayer(AShooterPlayerController* pc, FString spawnName)
	{
		if (!pc)
			return;
		if (!pc->CharacterField())
		{
			Tools::Timer::Get().DelayExec([player = GetWeakReference(pc), spawnName]() mutable
			{
				if (auto* controller = player.Get())
					TeleportPlayer(controller, spawnName);
			}, 1);
			return;
		}

		try
		{
			auto spawn_points = config.value("OverrideSpawnPoint", nlohmann::json::object());

			auto* game_mode = ArkApi::GetApiUtils().GetShooterGameMode();
			if (!game_mode)
				return;
			FString map_name("");
			game_mode->GetMapName(&map_name);

			auto map_spawn_points = spawn_points.value(map_name.ToString(), nlohmann::json::object());

			if (!map_spawn_points.empty())
			{
				auto spawn_list = map_spawn_points.value(spawnName.ToString(), nlohmann::json::array());
				const auto spawn_count = spawn_list.size();
				if (!spawn_list.is_array() || spawn_count == 0 || spawn_count > (std::numeric_limits<int32>::max)())
					return;

				const int32 idx = FMath::RandHelper(static_cast<int32>(spawn_count));

				const std::vector<float> spawn = spawn_list[idx];

				if (spawn.size() >= 3)
				{
					pc->SetPlayerPos(spawn[0], spawn[1], spawn[2]);
				}
			}
		}
		catch (const std::exception& ex)
		{
			Log::GetLog()->error("Error: {} [{}:{}]", ex.what(), __FUNCTION__, __LINE__);
		}
	}

	void Hook_AShooterPlayerController_ServerRequestRespawnAtPoint_Impl(AShooterPlayerController* _this, int spawnPointID,
	                                                                    int spawnRegionIndex)
	{
		AShooterPlayerController_ServerRequestRespawnAtPoint_Impl_original(_this, spawnPointID, spawnRegionIndex);

		Guarded("SafeZone respawn", [&]
		{
			if (!_this || spawnPointID >= 0)
				return;
			const FString region = SpawnRegionName(spawnRegionIndex);
			if (!region.IsEmpty())
				TeleportPlayer(_this, region);
		}, [] {});
	}

	void Hook_AActor_ReceiveActorBeginOverlap(AActor* _this, AActor* OtherActor)
	{
		Guarded("SafeZone zone entered", [&]
		{
			if (const auto safe_zone = SafeZoneManager::Get().CheckActorOverlap(_this))
				safe_zone->OnEnterSafeZone(OtherActor);
		}, [] {});
		AActor_ReceiveActorBeginOverlap_original(_this, OtherActor);
	}

	void Hook_AActor_ReceiveActorEndOverlap(AActor* _this, AActor* OtherActor)
	{
		Guarded("SafeZone zone left", [&]
		{
			if (const auto safe_zone = SafeZoneManager::Get().CheckActorOverlap(_this))
				safe_zone->OnLeaveSafeZone(OtherActor);
		}, [] {});
		AActor_ReceiveActorEndOverlap_original(_this, OtherActor);
	}

	bool  Hook_AShooterGameMode_IsTribeWar(AShooterGameMode* _this, int TribeID1, int TribeID2)
	{
		if (Guarded("SafeZone tribe war check",
			[&] { return SafeZoneManager::Get().CheckIfTribesAreInTribeWar(TribeID1, TribeID2); }, [] { return false; }))
			return true;

		return AShooterGameMode_IsTribeWar_original(_this, TribeID1, TribeID2);
	}

	void  Hook_AShooterGameMode_StartNewShooterPlayer(AShooterGameMode* _this, APlayerController* NewPlayer, bool bForceCreateNewPlayerData, bool bIsFromLogin, FPrimalPlayerCharacterConfigStruct* charConfig, UPrimalPlayerData* ArkPlayerData)
	{
		AShooterGameMode_StartNewShooterPlayer_original(_this, NewPlayer, bForceCreateNewPlayerData, bIsFromLogin, charConfig, ArkPlayerData);

		Guarded("SafeZone new player", [&]
		{
			if (!NewPlayer || !charConfig || bIsFromLogin)
				return;
			Tools::Timer::Get().DelayExec(
				[](TWeakObjectPtr<AShooterPlayerController> PC, const int spawnRegion)
				{
					if (!PC)
						return;
					const FString region = SpawnRegionName(spawnRegion);
					if (!region.IsEmpty())
						TeleportPlayer(PC, region);
				},
				0, GetWeakReference(static_cast<AShooterPlayerController*>(NewPlayer)), charConfig->PlayerSpawnRegionIndex);
		}, [] {});
	}

	void Hook_APrimalDinoCharacter_BeginPlay(APrimalDinoCharacter* _this)
	{
		APrimalDinoCharacter_BeginPlay_original(_this);

		Guarded("SafeZone dino spawn", [&]
		{
			Tools::Timer::Get().DelayExec(
				[](TWeakObjectPtr<APrimalDinoCharacter> weak_dino)
				{
					auto* dino = weak_dino.Get();
					if (!dino || dino->IsDead() || dino->BPIsTamed())
						return;

					for (const auto& safe_zone : SafeZoneManager::Get().GetAllSafeZones())
					{
						if (safe_zone->IsOverlappingActor(dino))
						{
							const auto entered = safe_zone; // keeps the zone alive if entering it changes the list
							entered->OnEnterSafeZone(dino);
							break;
						}
					}
				}, 2, GetWeakReference(_this));
		}, [] {});
	}

	namespace
	{
		template <typename Visitor>
		void ForEachHook(Visitor visit)
		{
			visit("AShooterGameMode.InitGame", &Hook_AShooterGameMode_InitGame, AShooterGameMode_InitGame_original);
			visit("APrimalStructure.IsAllowedToBuild", &Hook_APrimalStructure_IsAllowedToBuild, APrimalStructure_IsAllowedToBuild_original);
			visit("APrimalCharacter.TakeDamage", &Hook_APrimalCharacter_TakeDamage, APrimalCharacter_TakeDamage_original);
			visit("APrimalStructure.TakeDamage", &Hook_APrimalStructure_TakeDamage, APrimalStructure_TakeDamage_original);
			visit("APrimalDinoCharacter.CanCarryCharacter", &Hook_APrimalDinoCharacter_CanCarryCharacter, APrimalDinoCharacter_CanCarryCharacter_original);
			visit("AShooterPlayerController.ServerRequestRespawnAtPoint_Implementation", &Hook_AShooterPlayerController_ServerRequestRespawnAtPoint_Impl, AShooterPlayerController_ServerRequestRespawnAtPoint_Impl_original);
			visit("AActor.ReceiveActorBeginOverlap", &Hook_AActor_ReceiveActorBeginOverlap, AActor_ReceiveActorBeginOverlap_original);
			visit("AActor.ReceiveActorEndOverlap", &Hook_AActor_ReceiveActorEndOverlap, AActor_ReceiveActorEndOverlap_original);
			visit("AShooterCharacter.CanDragCharacter", &Hook_AShooterCharacter_CanDragCharacter, AShooterCharacter_CanDragCharacter_original);
			visit("APrimalCharacter.CanBeCarried", &Hook_APrimalCharacter_CanBeCarried, APrimalCharacter_CanBeCarried_original);
			visit("AShooterCharacter.AllowGrappling_Implementation", &Hook_AShooterCharacter_AllowGrappling_Implementation, AShooterCharacter_AllowGrappling_Implementation_original);
			visit("APrimalBuff_Grappled.CanPullChar_Implementation", &Hook_APrimalBuff_Grappled_CanPullChar_Implementation, APrimalBuff_Grappled_CanPullChar_Implementation_original);
			visit("AShooterProjectile.OnImpact", &Hook_AShooterProjectile_OnImpact, AShooterProjectile_OnImpact_original);
			visit("AShooterGameMode.IsTribeWar", &Hook_AShooterGameMode_IsTribeWar, AShooterGameMode_IsTribeWar_original);
			visit("AShooterGameMode.StartNewShooterPlayer", &Hook_AShooterGameMode_StartNewShooterPlayer, AShooterGameMode_StartNewShooterPlayer_original);
			visit("APrimalDinoCharacter.BeginPlay", &Hook_APrimalDinoCharacter_BeginPlay, APrimalDinoCharacter_BeginPlay_original);
		}
	}

	namespace
	{
		std::vector<PluginGuards::HookGuard> installed_hooks;
	}

	void InitHooks()
	{
		// If one can't be installed, this vector takes the others out again.
		std::vector<PluginGuards::HookGuard> next;
		next.reserve(16);
		ForEachHook([&next](const char* name, auto detour, auto& original)
		{
			next.emplace_back(name, detour, &original);
		});
		installed_hooks = std::move(next);
	}

	void RemoveHooks()
	{
		installed_hooks.clear();
	}
}
