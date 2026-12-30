#include "pch.h"
#include "Athena/PapayaPlayerSpawningComponent.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStartWarmup.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "ObjectLayout.h"
#include "Playspace.h"
#include "PlayspaceGameStateComponent_PlayerSpawningManager.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogPapaya, Log, All);

bool& UPapayaPlayerSpawningComponent::OnlyUntaggedStarts()
{
    return *reinterpret_cast<bool*>(reinterpret_cast<uint8_t*>(&BestSpawnPoints) - sizeof(void*));
}

// 15.21 0x2CAFAD0.
void UPapayaPlayerSpawningComponent::FindBestSpawnPoints()
{
#if WITH_SERVER_CODE
    const TArray<AActor*> Starts = UGameplayStatics::GetAllActorsOfClass(this, AFortPlayerStartWarmup::StaticClass());
    TArray<AFortPlayerStartWarmup*>& Best = BestSpawnPoints;
    bool& bOnlyUntagged = OnlyUntaggedStarts();
    for (;;)
    {
        Best.Reset();
        int32_t FewestClaims = 0;
        for (AActor* const Actor : Starts)
        {
            AFortPlayerStartWarmup* const Start = static_cast<AFortPlayerStartWarmup*>(Actor);
            if (!Start || (bOnlyUntagged && Start->PlayerStartTag != FName()))
            {
                continue;
            }
            const int32_t Claims = Start->GetPlayerClaimedCount();
            if (Best.Num() == 0 || Claims < FewestClaims)
            {
                Best.Reset();
                FewestClaims = Claims;
            }
            if (Claims == FewestClaims)
            {
                Best.Add(Start);
            }
        }
        if (Best.Num() > 0 || !bOnlyUntagged)
        {
            return;
        }
        bOnlyUntagged = false;
        UE_LOG(LogPapaya, Warning, TEXT("PapayaPlayerStart:FindBestSpawnPoints - Could not find any non-tagged spawn points - fix content!"));
    }
#endif
}

// 15.21 0x2CC84F0. Epic's takes a free one of HighPrioritySpawnPoints first (0x2CB62C0). Only the mesh Root's command
// PapayaPlayerStart fills that list (0x2CC7A00, start tags for a live event), and Core has no Root that sends it, so that
// part isn't restored.
bool UPapayaPlayerSpawningComponent::GetSpawnInfo(const FPlayspaceUser& User, FPlayspaceSpawningInfo& OutSpawnInfo)
{
#if WITH_SERVER_CODE
    const UWorld* const World = GetWorld();
    if (!World)
    {
        return false;
    }
    if (BestSpawnPoints.Num() == 0)
    {
        FindBestSpawnPoints();
    }
    if (BestSpawnPoints.Num() == 0)
    {
        UE_LOG(LogPapaya, Error, TEXT("PapayaPlayerStart:SetupSpawnInfo - Could not find any spawn points!"));
        return false;
    }
    const int32_t Index = FMath::RandHelper(BestSpawnPoints.Num());
    AFortPlayerStartWarmup* const Start = BestSpawnPoints[Index];
    BestSpawnPoints.RemoveAtSwap(Index);
    if (!Start)
    {
        return false;
    }
    FUniqueNetIdRepl::StaticStruct()->CopyScriptStruct(&OutSpawnInfo.UserId, &User.UserId);
    OutSpawnInfo.SpawnLocationActor = TWeakObjectPtr<AActor>(Start);
    AController* const Controller = User.ControllerCached;
    if (AFortPlayerControllerAthena* const PlayerController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller)))
    {
        PlayerController->SetWarmupPlayerStart(Start);
    }
    // A player who was eliminated comes back after the camera's fade.
    AFortPlayerStateAthena* const PlayerState = Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    const bool bDied = PlayerState && PlayerState->DeathInfo.bInitialized;
    OutSpawnInfo.SpawnTimeServer = World->GetTimeSeconds() + (bDied ? 6.0f : 0.0f);
    OutSpawnInfo.LastLocation = bDied ? static_cast<FVector>(PlayerState->DeathInfo.DeathLocation) : FVector();
    OutSpawnInfo.MinTimeForCameraFadeTransition = bDied ? 5.0f : 0.0f;
    return true;
#else
    return false;
#endif
}

bool UPapayaPlayerSpawningComponent::GetSpawnInfoHK(UPapayaPlayerSpawningComponent* This, const FPlayspaceUser& User, FPlayspaceSpawningInfo& OutSpawnInfo)
{
    return This->GetSpawnInfo(User, OutSpawnInfo);
}

void UPapayaPlayerSpawningComponent::HookVTables()
{
#if WITH_SERVER_CODE
    // Real up to 15.21 (slot 0x81), "return false" from 15.30 (CL-15341163).
    const int32_t Index = GetSpawnInfoSlot();
    UObject* const Default = StaticClass() && Index >= 0 ? StaticClass()->GetDefaultObject(false) : nullptr;
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    if (VTable && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
    {
        Hooks::SwapVTable(L"UPapayaPlayerSpawningComponent::GetSpawnInfo", VTable, Index, reinterpret_cast<void*>(&GetSpawnInfoHK));
    }
#endif
}
