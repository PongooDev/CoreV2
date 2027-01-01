#pragma once

#include "GameplayEffect.h"
#include "Pawns/FortAIPawn.h"

class AFortPlayerPawn;
class UFortWorldItemDefinition;

// Bud the Mushroom (the Buddy game feature, 12.60 on; FortAIPawn_Bud_C). He is asleep until a player dances next to him, then asks for
// 100 wood; fed, he follows that player and heals them until he runs out of energy (a dance restores it) or loses them. All of that is
// the Blueprint's, from the native class's events: OnListenTagAdded, OnItemsConsumed. Whether a match has him at all is the curve row
// Default.Bud.SpawnManager.MaxSpawnCount (AthenaGameData; 0 in the paks, the backend's hotfix).
class AFortAIBuddy : public AFortAIPawn
{
    DefineUnrealClass(AFortAIBuddy, FortniteGame)

public:
    DefineUProperty(UFortWorldItemDefinition*, ConsumableItem)
    DefineUStructProperty(FScalableFloat, ConsumableItemCount)
    DefineUProperty(UFortWorldItemDefinition*, DrainItem)
    DefineUStructProperty(FScalableFloat, DrainItemCount)

    static void HookCallSites();

private:
    // 16.00 on: the two events, which their callers hand 0 where they took the items before.
    static void OnItemsConsumedCall(AFortAIBuddy* This, AFortPlayerPawn* PlayerPawn, int32_t NumConsumed);
    static void OnItemsDrainedCall(AFortAIBuddy* This, AFortPlayerPawn* PlayerPawn, int32_t NumDrained);
};
