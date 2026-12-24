#pragma once

#include "Building/BuildingActor.h"

class UFortInteractContextInfo;
struct FInteractionType;

// 12.50+: what a player queues for a match at without leaving to the lobby, Party Royale's Battle Bus (BP_Papaya_MatchmakingBus).
class AFortMatchmakingActor : public ABuildingActor
{
    DefineUnrealClass(AFortMatchmakingActor, FortniteGame)

public:
    static void HookVTables();

private:
    // IFortInteractInterface's, so Interface is the actor's IFortInteractInterface.
    static void FillContextInfoHK(void* Interface, const FInteractionType& InteractType, UFortInteractContextInfo& ContextInfo);
};
