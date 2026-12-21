#include "pch.h"
#include "Missions/FortMissionManager.h"
#include "FortGameState.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Natives.h"
#include "Templates/Casts.h"
#include "UObject/UObjectIterator.h"

AFortMissionManager* AFortMissionManager::GetCurrent(const UWorld* World)
{
    if (!World)
    {
        return nullptr;
    }
    if (AFortGameState::HasMissionManager())
    {
        AFortGameState* GameState = Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState()));
        return GameState ? static_cast<AFortMissionManager*>(GameState->MissionManager) : nullptr;
    }
    // A build whose game state doesn't reflect MissionManager: the world's own manager.
    for (TObjectIterator<AFortMissionManager> It; It; ++It)
    {
        if (It->GetWorld() == World && !It->IsPendingKill())
        {
            return *It;
        }
    }
    return nullptr;
}

void FFortMissionManagerRecord::Construct(FFortMissionManagerRecord* This, UClass* InMissionManagerClass)
{
    if (Natives::FFortMissionManagerRecord_FFortMissionManagerRecord || Finder::ResolveMissionManagerLive(AFortGameState::MissionManagerOffset()))
    {
        Natives::FFortMissionManagerRecord_FFortMissionManagerRecord(This, InMissionManagerClass);
    }
}
