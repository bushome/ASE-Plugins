#pragma once

#include "Base.h"

namespace ArkShop::Kits
{
	void Init();

	/**
	* \brief Adds or reduces kits of the specific player
	*/
	SHOP_API bool ChangeKitAmount(const FString& kit_name, int amount, uint64 steam_id);

	/**
	 * \brief Checks if player has permissions to use this kit
	 */
	SHOP_API bool CanUseKit(AShooterPlayerController* player_controller, uint64 steam_id, const FString& kit_name);

	/**
	* \brief Checks if kit exists in server config
	*/
	SHOP_API bool IsKitExists(const FString& kit_name);

	void InitKitData(uint64 steam_id);

	/**
	 * \brief Logs a warning for every kit that has no Items, Dinos or Commands
	 */
	void WarnEmptyKits();
} // namespace Kits // namespace ArkShop
