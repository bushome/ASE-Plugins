#pragma once

#include "windows.h"
#include <atomic>
#include <chrono>
#include <list>
#include <mutex>

#include "PluginGuards.h"

namespace SafeZones::Tools
{
	class Timer
	{
	public:
		void Start()
		{
			if (running_)
				return;
			callback_ = PluginGuards::TimerCallback("SZ.HelperTimer.Update", [this] { Update(); });
			running_ = true;
		}

		void Stop()
		{
			running_ = false;
			callback_ = {};
			std::lock_guard<std::mutex> lock(mutex_);
			tasks_.clear();
		}

		template <class Callable, class... Arguments>
		void DelayExec(Callable&& callback, int seconds, Arguments&&... args)
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if (running_)
				tasks_.emplace_back(std::bind(std::forward<Callable>(callback), std::forward<Arguments>(args)...), seconds);
		}

		void Update()
		{
			const auto now = Clock::now();
			std::list<Task> due;
			{
				std::lock_guard<std::mutex> lock(mutex_);
				for (auto it = tasks_.begin(); it != tasks_.end();)
				{
					auto task = it++;
					if (task->execTime <= now)
						due.splice(due.end(), tasks_, task);
				}
			}

			for (const Task& task : due)
			{
				if (!running_)
					break;
				try
				{
					task.callback();
				}
				catch (const std::exception& error)
				{
					Log::GetLog()->error("SafeZone delayed task failed: {}", error.what());
				}
				catch (...)
				{
					Log::GetLog()->error("SafeZone delayed task failed: unknown exception");
				}
			}
		}

		static Timer& Get()
		{
			static Timer instance;
			return instance;
		}

	private:
		using Clock = std::chrono::steady_clock;

		struct Task
		{
			Task(std::function<void()> cbk, int after)
				: callback(std::move(cbk)), execTime(Clock::now() + std::chrono::seconds(after))
			{}

			std::function<void()> callback;
			Clock::time_point execTime;
		};

		std::atomic<bool> running_{false};
		PluginGuards::Registration callback_; // released in Stop
		std::mutex mutex_;
		std::list<Task> tasks_;
	};

	inline int GetRandomNumber(int min, int max)
	{
		const int n = max - min + 1;
		const int remainder = RAND_MAX % n;
		int x;

		do
		{
			x = rand();
		}
		while (x >= RAND_MAX - remainder);

		return min + x % n;
	}

	inline FCustomItemData GetDinoCustomItemData(APrimalDinoCharacter* dino, UPrimalItem* saddle)
	{
		FCustomItemData customItemData;

		FARKDinoData dinoData;
		dino->GetDinoData(&dinoData);

		customItemData.CustomDataName = FName("Dino", EFindName::FNAME_Add);
		customItemData.CustomDataNames.Add(FName("MissionTemporary", EFindName::FNAME_Add));
		customItemData.CustomDataNames.Add(FName("None", EFindName::FNAME_Find));

		customItemData.CustomDataFloats.Add(dino->MyCharacterStatusComponentField()->CurrentStatusValuesField()()[EPrimalCharacterStatusValue::Health]);
		customItemData.CustomDataFloats.Add(dino->MyCharacterStatusComponentField()->CurrentStatusValuesField()()[EPrimalCharacterStatusValue::Stamina]);
		customItemData.CustomDataFloats.Add(dino->MyCharacterStatusComponentField()->CurrentStatusValuesField()()[EPrimalCharacterStatusValue::Torpidity]);
		customItemData.CustomDataFloats.Add(dino->MyCharacterStatusComponentField()->MaxStatusValuesField()()[EPrimalCharacterStatusValue::Health]);
		customItemData.CustomDataFloats.Add(dino->MyCharacterStatusComponentField()->MaxStatusValuesField()()[EPrimalCharacterStatusValue::Stamina]);
		customItemData.CustomDataFloats.Add(dino->MyCharacterStatusComponentField()->MaxStatusValuesField()()[EPrimalCharacterStatusValue::Torpidity]);
		customItemData.CustomDataFloats.Add(dino->bIsFemale()());

		customItemData.CustomDataStrings.Add(dinoData.DinoNameInMap);
		customItemData.CustomDataStrings.Add(dinoData.DinoName);
		customItemData.CustomDataClasses.Add(dinoData.DinoClass);

		FCustomItemByteArray dinoBytes, saddlebytes;
		dinoBytes.Bytes = dinoData.DinoData;
		customItemData.CustomDataBytes.ByteArrays.Add(dinoBytes);
		if (saddle)
		{
			saddle->GetItemBytes(&saddlebytes.Bytes);
			customItemData.CustomDataBytes.ByteArrays.Add(saddlebytes);
		}

		return customItemData;
	}

	//Spawns dino or gives in cryopod
	inline bool GiveDino(AShooterPlayerController* player_controller, int level, bool neutered, std::string blueprint, std::string saddleblueprint)
	{
		bool success = false;
		const FString fblueprint(blueprint.c_str());
		APrimalDinoCharacter* dino = ArkApi::GetApiUtils().SpawnDino(player_controller, fblueprint, nullptr, level, true, neutered);
		if (dino)
		{
			FString cryo = FString(config.value("CryoItemPath", "Blueprint'/Game/Extinction/CoreBlueprints/Weapons/PrimalItem_WeaponEmptyCryopod.PrimalItem_WeaponEmptyCryopod'"));
			UClass* Class = UVictoryCore::BPLoadClass(&cryo);
			UPrimalItem* item = UPrimalItem::AddNewItem(Class, nullptr, false, false, 0, false, 0, false, 0, false, nullptr, 0, false, false);
			if (item)
			{
				UPrimalItem* saddle = nullptr;
				if (saddleblueprint.size() > 0)
				{
					FString fblueprint(saddleblueprint.c_str());
					UClass* Class = UVictoryCore::BPLoadClass(&fblueprint);
					saddle = UPrimalItem::AddNewItem(Class, nullptr, false, false, 0, false, 0, false, 0, false, nullptr, 0, false, false);
				}

				FCustomItemData customItemData = GetDinoCustomItemData(dino, saddle);
				item->SetCustomItemData(&customItemData);
				item->UpdatedItem(true);

				if (player_controller->GetPlayerInventoryComponent())
				{
					UPrimalItem* item2 = player_controller->GetPlayerInventoryComponent()->AddItemObject(item);

					if (item2)
						success = true;
				}
			}

			dino->Destroy(true, false);
		}

		return success;
	}

	inline bool ShouldSendNotification(AActor* player, FVector& zone_pos, int radius)
	{
		if (player->ActorHasTag(FName("IgnoreSzNotification", EFindName::FNAME_Add)))
			return false;

		auto* root = player->RootComponentField();
		if (!root)
			return false;

		FVector player_pos = root->RelativeLocationField();
		const float dist = FVector::Distance(player_pos, zone_pos);

		// Don't show notif if it's away from zone border

		const float min_dist = (float)radius - 100.f;

		if (dist >= min_dist)
			return true;
		else
			return false;
	}
}
