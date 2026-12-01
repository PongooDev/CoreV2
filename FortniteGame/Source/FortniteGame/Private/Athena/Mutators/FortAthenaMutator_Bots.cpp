#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Bots.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/Mutators/FortAthenaMutator_SpawningPolicyData.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Math/Transform.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

namespace
{
    // 10.40 (CL-9380822): the Phoebe assets a bots mutator Blueprint would reference (the pawn's AIControllerClass is
    // BP_PhoebePlayerController_C, whose BehaviorTree is BT_Phoebe).
    constexpr const wchar_t* PhoebeManagerClassPath = L"/Game/Athena/AI/Phoebe/BP_PhoebeManager.BP_PhoebeManager_C";
    constexpr const wchar_t* PhoebePawnClassPath = L"/Game/Athena/AI/Phoebe/BP_PlayerPawn_Athena_Phoebe.BP_PlayerPawn_Athena_Phoebe_C";
    constexpr const wchar_t* BaseQueryPath = L"/Game/Athena/AI/Phoebe/EQS/EQS_Phoebe_BaseNavigation.EQS_Phoebe_BaseNavigation";
    constexpr const wchar_t* PlacementQueryPath = L"/Game/Athena/AI/Phoebe/EQS/EQS_Phoebe_SpawnAroundPOI.EQS_Phoebe_SpawnAroundPOI";
}

AFortAthenaMutator_Bots* AFortAthenaMutator_Bots::SpawnPhoebeMutator(AFortGameModeAthena* GameMode, int32_t NumBots)
{
#if WITH_SERVER_CODE
    if (!GameMode || NumBots <= 0 || !IsAvailable() || !UFortAthenaMutator_PlayerBotSpawningPolicyData::IsAvailable() || !AFortAthenaMutator_SpawningPolicyEQS::StaticClass())
    {
        return nullptr;
    }
    UClass* ManagerClass = LoadObject<UClass>(nullptr, PhoebeManagerClassPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    UClass* PawnClass = LoadObject<UClass>(nullptr, PhoebePawnClassPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    UObject* BaseQuery = StaticLoadObject(UEnvQuery::StaticClass(), nullptr, BaseQueryPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    UObject* PlacementQuery = StaticLoadObject(UEnvQuery::StaticClass(), nullptr, PlacementQueryPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!ManagerClass || !PawnClass || !BaseQuery || !PlacementQuery)
    {
        Log::Error(L"Battle Royale bots: Phoebe's assets didn't load (manager {}, pawn {}, base query {}, placement query {}), so the match has no native bots",
            ManagerClass != nullptr, PawnClass != nullptr, BaseQuery != nullptr, PlacementQuery != nullptr);
        return nullptr;
    }

    // Deferred, so the items are in place before its BeginPlay counts them and has the game mode make the manager.
    FTransform SpawnTransform;
    SpawnTransform.Rotation.W = 1.0f;
    AFortAthenaMutator_Bots* Mutator = Cast<AFortAthenaMutator_Bots>(UGameplayStatics::BeginDeferredActorSpawnFromClass(GameMode, StaticClass(), SpawnTransform,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn));
    if (!Mutator)
    {
        Log::Error(L"Battle Royale bots: the bots mutator didn't spawn");
        return nullptr;
    }
    UFortAthenaMutator_PlayerBotSpawningPolicyData* Item = NewObject<UFortAthenaMutator_PlayerBotSpawningPolicyData>(Mutator, UFortAthenaMutator_PlayerBotSpawningPolicyData::StaticClass());
    if (Item)
    {
        Item->NumItemsToSpawn.Value = static_cast<float>(NumBots);
        Item->GetMember_ItemPlacementQuery().SetPath(PlacementQuery->GetPathName());
        Item->PlayerBotPawn = PawnClass;
        Mutator->BotSpawningDataItems.Add(Item);
    }
    Mutator->ServerBotManagerClass = ManagerClass;
    Mutator->GetMember_BasePlacementQuery().SetPath(BaseQuery->GetPathName());
    UGameplayStatics::FinishSpawningActor(Mutator, SpawnTransform);
    UObject* Manager = GameMode->GetServerBotManager();
    Log::Info(L"Battle Royale bots: {} spawns Phoebe ({}, {} bots at most, from game phase {}); the game mode's server bot manager is {}", Mutator->GetName().ToStdString(),
        PawnClass->GetName().ToStdString(), NumBots, static_cast<int32_t>(Mutator->GamePhaseToStartSpawning), Manager ? Manager->GetName().ToStdString() : std::wstring(L"none"));
    return Mutator;
#else
    return nullptr;
#endif
}
