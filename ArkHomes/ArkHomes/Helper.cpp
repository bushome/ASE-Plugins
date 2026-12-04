#include "Helper.h"

namespace
{
	using Clock = std::chrono::steady_clock;

	struct InputLock
	{
		TWeakObjectPtr<APrimalCharacter> actor;
		bool was_movement_blocked = false;
		bool was_jump_blocked = false;
		bool active = false;

		void Acquire(APrimalCharacter* character)
		{
			if (!character)
				return;

			actor = GetWeakReference(character);
			was_movement_blocked = character->bPreventMovement()();
			was_jump_blocked = character->bPreventJump()();
			character->bPreventMovement() = true;
			character->bPreventJump() = true;
			active = true;
		}

		void Release()
		{
			if (auto* character = actor.Get())
			{
				character->bPreventMovement() = was_movement_blocked;
				character->bPreventJump() = was_jump_blocked;
			}
		}
	};

	struct PendingTeleport
	{
		TWeakObjectPtr<AShooterPlayerController> player;
		InputLock pawn;
		InputLock mount;
		FVector destination;
		Clock::time_point due;
		int price;
		Helper::TeleportCompletion complete;
	};

	// Gameplay hooks, chat commands and the ArkApi timer use the game thread.
	std::unordered_map<uint64, PendingTeleport> pending;
	std::vector<uint64> ready;

	bool SameSession(PendingTeleport& request, uint64 steam_id)
	{
		auto* player = request.player.Get();
		if (!player || ArkApi::GetApiUtils().FindPlayerFromSteamId(steam_id) != player)
			return false;

		auto* pawn = request.pawn.actor.Get();
		if (!pawn || player->GetPlayerCharacter() != pawn || pawn->IsDead())
			return false;

		auto* mount = ArkApi::IApiUtils::GetRidingDino(player);
		return request.mount.active ? (mount && mount == request.mount.actor.Get()) : mount == nullptr;
	}

	template <typename Function>
	Function PluginExport(const wchar_t* module_name, const char* export_name)
	{
		const auto module = GetModuleHandleW(module_name);
		return module ? reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(module, export_name))) : nullptr;
	}
}

namespace Helper
{
	bool HasPendingTeleports()
	{
		return !pending.empty();
	}

	bool HasPendingTeleport(uint64 steam_id)
	{
		return pending.find(steam_id) != pending.end();
	}

	bool ScheduleTeleport(AShooterPlayerController* player, uint64 steam_id, const FVector& destination,
		int delay_seconds, int price, TeleportCompletion complete)
	{
		auto* pawn = player->GetPlayerCharacter();
		if (!steam_id || !pawn || pawn->IsDead())
			return false;

		auto [entry, inserted] = pending.try_emplace(steam_id);
		if (!inserted)
			return false;

		auto& request = entry->second;
		request.player = GetWeakReference(player);
		request.pawn.Acquire(pawn);
		request.mount.Acquire(ArkApi::IApiUtils::GetRidingDino(player));
		request.destination = destination;
		request.due = Clock::now() + std::chrono::seconds(delay_seconds);
		request.price = price;
		request.complete = complete;
		return true;
	}

	void CancelTeleport(uint64 steam_id, bool notify)
	{
		auto entry = pending.extract(steam_id);
		if (entry.empty())
			return;

		auto& request = entry.mapped();
		request.pawn.Release();
		request.mount.Release();
		if (notify)
		{
			if (auto* player = request.player.Get())
				ArkHome::Send(player, "HomeInterrupt");
		}
	}

	void UpdateTeleports()
	{
		const auto now = Clock::now();
		ready.clear();
		ready.reserve(pending.size());
		for (auto& [steam_id, request] : pending)
		{
			if (request.due <= now || !SameSession(request, steam_id))
				ready.push_back(steam_id);
		}

		for (const auto steam_id : ready)
		{
			const auto entry = pending.find(steam_id);
			if (entry == pending.end())
				continue;

			auto& request = entry->second;
			if (!SameSession(request, steam_id))
			{
				CancelTeleport(steam_id, false);
				continue;
			}
			if (request.due > now)
				continue;

			auto due = pending.extract(entry);
			auto& active = due.mapped();
			active.pawn.Release();
			active.mount.Release();
			try
			{
				active.complete(active.player.Get(), steam_id, active.destination, active.price);
			}
			catch (const std::exception& error)
			{
				Log::GetLog()->error("ArkHomes teleport did not complete: {}", error.what());
			}
		}
	}

	void CancelAllTeleports()
	{
		while (!pending.empty())
			CancelTeleport(pending.begin()->first, false);
	}

	bool HasHomePermission(uint64 steam_id)
	{
		if (!ArkHome::Settings()->at("General").value("UsePermissions", false))
			return true;

		using CheckPermission = bool (*)(uint64, const FString&);
		const auto has_permission = PluginExport<CheckPermission>(L"Permissions.dll", "?IsPlayerHasPermission@Permissions@@YA_N_KAEBVFString@@@Z");
		return has_permission && has_permission(steam_id, FString(L"ArkHomes.Teleport"));
	}

	bool CheckTeleportPoints(AShooterPlayerController* player, uint64 steam_id, int price, bool spend)
	{
		if (price == 0)
			return true;

		using Balance = int (*)(uint64);
		using Debit = bool (*)(int, uint64);
		const auto balance = PluginExport<Balance>(L"ArkShop.dll", "?GetPoints@Points@ArkShop@@YAH_K@Z");
		const auto debit = PluginExport<Debit>(L"ArkShop.dll", "?SpendPoints@Points@ArkShop@@YA_NH_K@Z");
		if (!balance || !debit)
		{
			ArkHome::Send(player, "ShopUnavailable", "ArkShop points are currently unavailable.");
			return false;
		}

		if (spend ? debit(price, steam_id) : balance(steam_id) >= price)
			return true;

		ArkApi::GetApiUtils().SendChatMessage(player, ArkHome::GetText("Sender"), *ArkHome::GetText("NoEnoughPoints"), price);
		return false;
	}
}
