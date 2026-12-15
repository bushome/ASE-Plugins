#include "Hooks.h"

#include "Main.h"

namespace Permissions::Hooks
{
	DECLARE_HOOK(AShooterGameMode_HandleNewPlayer, bool, AShooterGameMode*, AShooterPlayerController*,
	UPrimalPlayerData*, AShooterCharacter*, bool);
	DECLARE_HOOK(AShooterPlayerController_ClientNotifyAdmin, void, AShooterPlayerController*);

	// Detours: the API does not catch exceptions here, so each body runs inside Guarded and the
	// original is called exactly once, outside it, on every path.

	bool Hook_AShooterGameMode_HandleNewPlayer(AShooterGameMode* _this, AShooterPlayerController* new_player,
											   UPrimalPlayerData* player_data, AShooterCharacter* player_character,
											   bool is_from_login)
	{
		PluginGuards::Guarded("Permissions login hook", [&]
		{
			if (!database || !new_player)
				return;

			const uint64 steam_id = ArkApi::IApiUtils::GetSteamIdFromController(new_player);

			// The database write happens on the sync thread; the game thread never waits on it here.
			if (!database->IsPlayerExists(steam_id))
				RequestNewPlayer(steam_id);
		}, [] {});

		return AShooterGameMode_HandleNewPlayer_original(_this, new_player, player_data, player_character,
														 is_from_login);
	}

	void Hook_AShooterPlayerController_ClientNotifyAdmin(AShooterPlayerController* player_controller)
	{
		PluginGuards::Guarded("Permissions admin hook", [&]
		{
			if (!database || !player_controller)
				return;

			const uint64 steam_id = ArkApi::IApiUtils::GetSteamIdFromController(player_controller);

			// While the database can't be reached, tell each admin as they log in rather than leaving it to
			// the server log.
			if (const auto reason = database->UnavailableReason())
			{
				const FString notice(reason->c_str());
				ArkApi::GetApiUtils().SendServerMessage(player_controller, FColorList::Red, L"{}", *notice);
				return;
			}

			if (!IsPlayerInGroup(steam_id, "Admins"))
			{
				if (const auto error = Permissions::AddPlayerToGroup(steam_id, FString("Admins")))
					Log::GetLog()->error("({} {}) Couldn't add admin {} to Admins: {}", __FILE__, __FUNCTION__, steam_id, *error);
			}
		}, [] {});

		AShooterPlayerController_ClientNotifyAdmin_original(player_controller);
	}

	Installed Install()
	{
		Installed hooks;
		hooks.login = PluginGuards::HookGuard("AShooterGameMode.HandleNewPlayer_Implementation",
			&Hook_AShooterGameMode_HandleNewPlayer, &AShooterGameMode_HandleNewPlayer_original);
		hooks.notify_admin = PluginGuards::HookGuard("AShooterPlayerController.ClientNotifyAdmin",
			&Hook_AShooterPlayerController_ClientNotifyAdmin, &AShooterPlayerController_ClientNotifyAdmin_original);
		return hooks;
	}
}
