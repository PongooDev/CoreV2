#include "pch.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "AIController.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/FortGameModeAthena.h"
#include "Building/BuildingFoundation.h"
#include "Containers/Set.h"
#include "Engine/DataTable.h"
#include "GameFramework/Actor.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"

void UFortServerBotManagerAthena::SetBotMutator(AFortAthenaMutator_Bots* InBotMutator)
{
#if WITH_SERVER_CODE
    CachedBotMutator = InBotMutator;
    if (InBotMutator && HasBusDropCaches() && FCoreAthenaBotManager::HasNativePlayerBots())
    {
        CacheBusDropFoundations();
    }
#endif
}

bool UFortServerBotManagerAthena::CanActivateBotsBrain() const
{
    const ptrdiff_t Offset = Natives::UFortServerBotManagerAthena_CanActivateBotsBrainOffset;
    return Offset > 0 && *(reinterpret_cast<const uint8_t*>(this) + Offset) != 0;
}

void UFortServerBotManagerAthena::CheckForBotBrainActivation()
{
#if WITH_SERVER_CODE
    // 21.40 arms it on CheckBotReadyTimerHandle; 11.00 has no trace of its trigger, so Core runs it where Phoebe's warmup
    // goes on (OnAllBotsSpawned, UnpauseWarmupFailSafe) and, at the latest, as the bots board the aircraft.
    static UClass* const BotControllerClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotController");
    const ptrdiff_t Offset = Natives::UFortServerBotManagerAthena_CanActivateBotsBrainOffset;
    if (!BotControllerClass || !Natives::AFortAthenaAIBotController_StartBehaviorTree || Offset <= 0 || CanActivateBotsBrain() || !FCoreAthenaBotManager::HasNativePlayerBots())
    {
        return;
    }
    *(reinterpret_cast<uint8_t*>(this) + Offset) = 1;
    UProperty* const BrainProperty = AAIController::StaticClass() ? AAIController::StaticClass()->FindPropertyByName(FName(L"BrainComponent", FNAME_Find)) : nullptr;
    int32_t Bots = 0;
    int32_t Running = 0;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(this), BotControllerClass))
    {
        AController* const Controller = Cast<AController>(reinterpret_cast<UObject*>(Actor));
        if (!Controller || !Controller->Pawn)
        {
            continue;
        }
        ++Bots;
        Natives::AFortAthenaAIBotController_StartBehaviorTree(Actor, nullptr);
        UObject* const Brain = BrainProperty ? *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(Actor) + BrainProperty->GetOffset_ForInternal()) : nullptr;
        UFunction* const IsRunning = Brain ? Brain->FindFunction(FName(L"IsRunning")) : nullptr;
        Reflection::FParams Params(IsRunning, true);
        Running += IsRunning && Params.Call(Brain) && Params.Take<bool>(L"ReturnValue") ? 1 : 0;
    }
    Log::Info(L"Battle Royale bots: {} activates its bots' brains: {} of {} behavior trees running", GetName().ToStdString(), Running, Bots);
    AFortGameModeAthena* const GameMode = CachedGameMode;
    UWorld* const World = GameMode ? GameMode->GetWorld() : nullptr;
    Log::Info(L"Battle Royale navigation: {}", UAthenaNavSystem::DescribeNavigationData(World));
#endif
}

void UFortServerBotManagerAthena::GetBotName(FString& OutName)
{
#if WITH_SERVER_CODE
    OutName.Reset();
    if (!FCoreAthenaBotManager::HasNativePlayerBots())
    {
        return;
    }
    // FFortAthenaAIBotNameDataTableRow (11.00: FTableRowBase, then FString Name at +0x8).
    struct FBotNameRow
    {
        uint8_t TableRowBase[0x8];
        FString Name;
    };
    // UFortAthenaAIBotNameDataAsset::DefaultNameDataTable. The region tables (RegionData, by the session's matchmaking
    // region, when UseRegionalNameList is on) need a region this server doesn't have, so the default one is read.
    static UClass* const NameDataClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotNameDataAsset");
    UObject* const NameData = Member_BotNameDataAsset.IsAvailable() ? BotNameDataAsset.LoadSynchronous() : nullptr;
    const UProperty* const DefaultTableProperty = NameData && NameDataClass && NameData->IsA(NameDataClass) ? NameDataClass->FindPropertyByName(FName(L"DefaultNameDataTable", FNAME_Find)) : nullptr;
    TAssetPtr<UObject>* const DefaultTable = DefaultTableProperty ? reinterpret_cast<TAssetPtr<UObject>*>(reinterpret_cast<uint8_t*>(NameData) + DefaultTableProperty->GetOffset_ForInternal()) : nullptr;
    UDataTable* const Table = DefaultTable ? Cast<UDataTable>(DefaultTable->LoadSynchronous()) : nullptr;
    if (!Table)
    {
        static bool bLogged = false;
        if (!bLogged)
        {
            bLogged = true;
            Log::Info(L"Battle Royale bots: {} has no bot name table ({}), so the bots keep the build's own names", GetName().ToStdString(), NameData ? NameData->GetName().ToStdString() : std::wstring(L"no name data"));
        }
        return;
    }

    // Names already given this match (the manager lives for one match).
    static TWeakObjectPtr<UFortServerBotManagerAthena> NamesFor;
    static TSet<FString> UsedNames;
    if (NamesFor.Get() != this)
    {
        NamesFor = TWeakObjectPtr<UFortServerBotManagerAthena>(this);
        UsedNames.Empty();
    }
    TArray<const FString*> Free;
    TArray<const FString*> All;
    for (auto& Pair : Table->GetRowMap())
    {
        const FString& Name = reinterpret_cast<const FBotNameRow*>(Pair.Value)->Name;
        if (Name.Len() == 0)
        {
            continue;
        }
        All.Add(&Name);
        if (!UsedNames.Contains(Name))
        {
            Free.Add(&Name);
        }
    }
    const TArray<const FString*>& Pool = Free.Num() > 0 ? Free : All;
    if (Pool.Num() == 0)
    {
        return;
    }
    OutName = *Pool[FMath::Rand() % Pool.Num()];
    UsedNames.Add(OutName);
    if (UsedNames.Num() <= 3)
    {
        Log::Info(L"Battle Royale bots: {} names a bot {} from {} ({} names, {} still free)", GetName().ToStdString(), OutName.ToStdString(), Table->GetName().ToStdString(), All.Num(),
            Free.Num() - 1);
    }
#endif
}

void UFortServerBotManagerAthena::GetBotNameCall(UFortServerBotManagerAthena* This, FString& OutName)
{
    This->GetBotName(OutName);
}

void UFortServerBotManagerAthena::HookGetBotNameCall(uint8_t* Call)
{
    Hooks::RedirectCall(L"UFortServerBotManagerAthena::GetBotName", Call, reinterpret_cast<void*>(&GetBotNameCall));
}

void UFortServerBotManagerAthena::CacheBusDropFoundations()
{
#if WITH_SERVER_CODE
    // 12.41's SetBotMutator (0x19E65F0) works out the bus drop POIs here: each BattleBusTagQueryPOIList entry's
    // ValidPOIVolumeList from CachedValidPOIVolumeLocations by its POIFilterQuery, weighted by distance to the first
    // flight path (0x19C9080 -> 0x19CB690). 11.00 has none of it (the call was CreateServerBotManager's, stripped), and
    // nothing in 11.00 fills either cache, so UFortAthenaAIBotEvaluator_JumpOffBus never got a destination
    // (0x13C35A0 returned false every tick) and no bot left the bus. Epic's own pick without POI places is a random
    // foundation (0x13C35A0's else branch), so the caches get the world's static foundations here, where Epic set up the
    // drop places. The POI volume caches stay empty: a CachedValidPOIVolumeLocations without the weighted lists would
    // send the pick down the POI branch with nothing to pick.
    TArray<ABuildingFoundation*>& Foundations = GetMember_CachedBuildingFoundations();
    AFortGameModeAthena* const GameMode = CachedGameMode;
    UClass* const FoundationClass = ABuildingFoundation::StaticClass();
    if (GetMember_CachedValidPOIVolumeLocations().Num() > 0 || Foundations.Num() > 0 || !GameMode || !FoundationClass)
    {
        return;
    }
    int32_t Skipped = 0;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(GameMode), FoundationClass))
    {
        ABuildingFoundation* const Foundation = reinterpret_cast<ABuildingFoundation*>(Actor);
        // Dynamic plots (event islands, plots that start disabled) aren't where the map's places are.
        if (!Foundation || Actor->bHidden || Foundation->DynamicFoundationType != static_cast<uint8_t>(EDynamicFoundationType::Static))
        {
            ++Skipped;
            continue;
        }
        Foundations.Add(Foundation);
    }
    Log::Info(L"Battle Royale bots: {} drops its bots at {} of the world's foundations ({} dynamic or hidden left out)", GetName().ToStdString(), Foundations.Num(), Skipped);
#endif
}
