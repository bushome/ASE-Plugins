#pragma once

#include <API/Ark/Ark.h>

inline void SendRconReply(RCONClientConnection* rcon_connection, int packet_id, const FString& msg)
{
	FString reply = msg + "\n";
	rcon_connection->SendMessageW(packet_id, 0, &reply);
}

inline bool GiveItem(AShooterPlayerController* shooter_pc, FString* blueprint_path, int quantity_override,
                     float quality_override, bool force_blueprint)
{
	TArray<UPrimalItem*> out_items;
	return shooter_pc->GiveItem(&out_items, blueprint_path, quantity_override, quality_override, force_blueprint,
	                            false, 0);
}

inline APrimalDinoCharacter* FindDinoWithID(unsigned int dino_id1, unsigned int dino_id2)
{
	UWorld* world = ArkApi::GetApiUtils().GetWorld();
	return world ? APrimalDinoCharacter::FindDinoWithID(world, dino_id1, dino_id2) : nullptr;
}
