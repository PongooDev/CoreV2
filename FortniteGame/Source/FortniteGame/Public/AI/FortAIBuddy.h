#pragma once

#include "Pawns/FortAIPawn.h"

// Bud the Mushroom (the Buddy game feature, 12.60 on; FortAIPawn_Bud_C). He is asleep until a player dances next to him, then asks for
// 100 wood; fed, he follows that player and heals them until he runs out of energy (a dance restores it) or loses them. All of that is
// the Blueprint's, from the native class's events: OnListenTagAdded, OnItemsConsumed. Whether a match has him at all is the curve row
// Default.Bud.SpawnManager.MaxSpawnCount (AthenaGameData; 0 in the paks, the backend's hotfix).
class AFortAIBuddy : public AFortAIPawn
{
    DefineUnrealClass(AFortAIBuddy, FortniteGame)

public:
    static void HookCallSites();
};
