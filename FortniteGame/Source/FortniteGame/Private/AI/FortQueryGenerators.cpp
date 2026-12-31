#include "pch.h"
#include "AI/FortQueryGenerators.h"
#if WITH_SERVER_CODE
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/AI/Systems/AthenaAIServiceLoot.h"
#endif
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "Pawns/FortAIPawn.h"
#include "Pawns/FortPawn.h"
#include "Player/FortControllerComponent_Ghost.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

#include <cfloat>
#include <cstring>
#include <new>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortAI, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortAI)

static constexpr size_t GoalItemSize = 0x20;
static constexpr size_t GoalInfoSize = 0x18;

static AFortAIController* QueryController(void* QueryInstance, APawn*& OutPawn)
{
    OutPawn = nullptr;
    if (Natives::FEnvQueryInstance_Owner < 0)
    {
        return nullptr;
    }
    const FWeakObjectPtr& OwnerPtr = *reinterpret_cast<const FWeakObjectPtr*>(static_cast<uint8_t*>(QueryInstance) + Natives::FEnvQueryInstance_Owner);
    OutPawn = Cast<APawn>(OwnerPtr.Get());
    return OutPawn ? Cast<AFortAIController>(reinterpret_cast<UObject*>(static_cast<AController*>(OutPawn->Controller))) : nullptr;
}

static void AddGoalItem(void* QueryInstance, AActor* Actor, UObject* Assignment, const uint8_t* GoalInfo)
{
    uint8_t* Instance = static_cast<uint8_t*>(QueryInstance);
    if (*reinterpret_cast<const uint16_t*>(Instance + Natives::FEnvQueryInstance_ValueSize) < GoalItemSize)
    {
        return;
    }

    const uint64_t Item = Natives::FEnvQueryInstance_AddItemData(QueryInstance, FWeakObjectPtr(reinterpret_cast<UObject*>(Actor)));
    const uint32_t DataOffset = static_cast<uint32_t>(Item >> 32) & 0x7FFFFFFF;
    uint8_t* Data = *reinterpret_cast<uint8_t**>(Instance + Natives::FEnvQueryInstance_RawData) + DataOffset;
    if (GoalInfo)
    {
        FMemory::Memcpy(Data, GoalInfo, GoalInfoSize);
    }
    else
    {
        const FVector InvalidLocation(FLT_MAX, FLT_MAX, FLT_MAX);
        FMemory::Memcpy(Data + 8, &InvalidLocation, sizeof(FVector));
    }
    if (Assignment)
    {
        new (Data + GoalInfoSize) FWeakObjectPtr(Assignment);
    }
}

static bool HasValidGoal(const uint8_t* GoalInfo)
{
    if (reinterpret_cast<const FWeakObjectPtr*>(GoalInfo)->Get())
    {
        return true;
    }
    const FVector& Location = *reinterpret_cast<const FVector*>(GoalInfo + 8);
    return Location.X != FLT_MAX || Location.Y != FLT_MAX || Location.Z != FLT_MAX;
}

// Core's diagnostics (#406): what a pawn class's goal queries got from an assignment, once per pawn class, assignment
// and outcome, so a match log shows why an AI that sleeps had no goal to pick.
static void LogAssignmentGoals(const APawn* Pawn, const FFortAIAssignmentIdentifier& Identifier, const wchar_t* Outcome, int32_t Usable, int32_t Total)
{
    static TSet<FString> Logged;
    const FString PawnClass = Pawn ? reinterpret_cast<const UObject*>(Pawn)->GetClass()->GetName() : FString(L"none");
    const FString Assignment = FString::Printf(L"%s, team %s", *Identifier.AssignmentType.ToString(), *Identifier.AssignmentTeam.ToString());
    bool bLogged = true;
    if (Logged.Num() < 200)
    {
        Logged.Add(PawnClass + L"|" + Assignment + L"|" + Outcome, &bLogged);
    }
    if (!bLogged)
    {
        UE_LOG(LogFortAI, Log, TEXT("UFortQueryGenerator_SpecificAssignmentGoals: %s's goal query, assignment (%s): %s, %d of %d goals usable"), *PawnClass, *Assignment, Outcome, Usable, Total);
    }
}

static TArray<AActor*> PerceivedHostileActors(AFortAIController* Controller)
{
    UObject* Perception = Controller->PerceptionComponent;
    UFunction* Function = Perception ? Perception->FindFunction(FName(L"GetPerceivedHostileActors", FNAME_Find)) : nullptr;
    if (!Function)
    {
        return {};
    }
    Reflection::FParams Params(Function, true);
    return Params.Call(Perception) ? Params.Take<TArray<AActor*>>(L"OutActors") : TArray<AActor*>();
}

void UFortQueryGenerator_Enemies::GenerateItems(void* QueryInstance) const
{
#if WITH_SERVER_CODE
    APawn* Pawn = nullptr;
    AFortAIController* Controller = QueryController(QueryInstance, Pawn);
    if (!Controller || !AFortAIGoalManager::GetCurrent(Controller))
    {
        return;
    }

    AFortAIPawn* const AIPawn = Cast<AFortAIPawn>(reinterpret_cast<UObject*>(Pawn));
    // 21.40 0x153402690.
    const bool bOnlyPerceived = bPerceivedEnemiesOnly
        || (Member_bSleepCapableAIUsePerceivedEnemiesOnly.IsAvailable() && bSleepCapableAIUsePerceivedEnemiesOnly && AIPawn && AIPawn->CanSleep());
    const bool bSkipSleeping = Member_bIgnoreSleepingAIs.IsAvailable() && bIgnoreSleepingAIs;

    TArray<AActor*> Enemies;
    if (bOnlyPerceived)
    {
        Enemies = PerceivedHostileActors(Controller);
    }
    else
    {
        // Epic asks the goal manager's own enemy list (21.40 0x153402690, GetValidGoalEnemiesForGoalComponentEQI). The goal
        // manager runs a goal query every frame, and one of an AI that perceives nobody ends here: walking every object
        // for the player controllers took 28 ms of each frame (13.30).
        UWorld* const World = Controller->GetWorld();
        AGameStateBase* const GameState = World ? World->GetGameState() : nullptr;
        if (GameState)
        {
            for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
            {
                AFortPlayerController* const Player = PlayerState ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(PlayerState->GetOwner())) : nullptr;
                if (Player && Player->MyFortPawn)
                {
                    Enemies.Add(reinterpret_cast<AActor*>(static_cast<AFortPawn*>(Player->MyFortPawn)));
                }
            }
        }
    }

    int32_t Added = 0;
    for (AActor* Enemy : Enemies)
    {
        AFortPawn* EnemyPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(Enemy));
        AFortAIPawn* const EnemyAI = bSkipSleeping ? Cast<AFortAIPawn>(reinterpret_cast<UObject*>(Enemy)) : nullptr;
        if (Enemy && !(EnemyPawn && EnemyPawn->IsDead()) && !(EnemyAI && EnemyAI->IsSleeping()))
        {
            AddGoalItem(QueryInstance, Enemy, nullptr, nullptr);
            ++Added;
        }
    }

    // Core's diagnostics (#406): whether a pawn class's goal queries see enemies at all (its perception's hostile
    // actors), once per pawn class and outcome.
    static TSet<FString> Logged;
    const FString PawnClass = reinterpret_cast<UObject*>(Pawn)->GetClass()->GetName();
    bool bLogged = true;
    if (Logged.Num() < 200)
    {
        Logged.Add(PawnClass + (bOnlyPerceived ? L"|perceived" : L"|all") + (Added ? L"|some" : L"|none"), &bLogged);
    }
    if (!bLogged)
    {
        UE_LOG(LogFortAI, Log, TEXT("UFortQueryGenerator_Enemies: %s's goal query: %d %s enemies"), *PawnClass, Added, bOnlyPerceived ? L"perceived" : L"living player");
    }
#endif
}

void UFortQueryGenerator_SpecificAssignmentGoals::GenerateItems(void* QueryInstance) const
{
#if WITH_SERVER_CODE
    APawn* Pawn = nullptr;
    AFortAIController* Controller = QueryController(QueryInstance, Pawn);
    AFortAIGoalManager* GoalManager = Controller ? AFortAIGoalManager::GetCurrent(Controller) : nullptr;
    if (!GoalManager || Natives::UFortAIAssignment_Goals < 0)
    {
        return;
    }

    const FFortAIAssignmentIdentifier& Identifier = AssignmentIdentifier;
    const EAssignmentType Type = Identifier.AssignmentType;
    UObject* Encounter = Type == EAssignmentType::GetEncounter() ? Controller->GetEncounterInfo() : nullptr;
    // 21.40 0x15340B4D0.
    UObject* Assignment = Type == EAssignmentType::GetEncounter() && !Encounter ? nullptr
        : GoalManager->FindOrCreateAssignmentForAI(Identifier, Controller, Member_AssignmentSettings.IsAvailable() ? AssignmentSettings : nullptr, Member_GoalProvider.IsAvailable() ? GoalProvider : nullptr);
    if (!Assignment)
    {
        LogAssignmentGoals(Pawn, Identifier, Type == EAssignmentType::GetEncounter() && !Encounter ? L"no encounter" : L"no such assignment", 0, 0);
        return;
    }

    // As the game's generator (1.9 0x30B8C0) does: only an assignment this pawn can use, and only the goals this AI can
    // take. The goal loop rejects the others anyway, and a query option with only rejected goals keeps the query from
    // falling through to its next option, such as AllEnemiesAndDefaultWorld's enemies after a world assignment of
    // placement actors (#143: a mimic spawned with no perceived enemy got no target and turned back into a chest).
    const bool bChecksGoals = Natives::UFortAIAssignment_CanPawnUse && Natives::FFortAIGoal_CanAIUse;
    const FScriptArray& Goals = *reinterpret_cast<const FScriptArray*>(reinterpret_cast<uint8_t*>(Assignment) + Natives::UFortAIAssignment_Goals);
    if (bChecksGoals && !Natives::UFortAIAssignment_CanPawnUse(Assignment, Controller->GetGoalUser(reinterpret_cast<UObject*>(Pawn))))
    {
        LogAssignmentGoals(Pawn, Identifier, L"the assignment doesn't take this pawn", 0, Goals.Num());
        return;
    }
    UObject* Settings = static_cast<UFortAIAssignment*>(Assignment)->GetAssignmentSettings();

    const int32_t GoalSize = FFortAIGoal::StaticStruct()->GetStructureSize();
    int32_t Usable = 0;
    for (int32_t Index = 0; Index < Goals.Num(); ++Index)
    {
        const uint8_t* Goal = static_cast<const uint8_t*>(Goals.GetData()) + static_cast<size_t>(Index) * GoalSize;
        if (HasValidGoal(Goal) && (!bChecksGoals || Natives::FFortAIGoal_CanAIUse(Goal, Controller->GetGoalUser(reinterpret_cast<UObject*>(static_cast<AController*>(Controller))), Settings)))
        {
            AddGoalItem(QueryInstance, reinterpret_cast<AActor*>(reinterpret_cast<const FWeakObjectPtr*>(Goal)->Get()), Assignment, Goal);
            ++Usable;
        }
    }
    LogAssignmentGoals(Pawn, Identifier, Usable ? L"goals generated" : L"every goal rejected", Usable, Goals.Num());
#endif
}

void UFortAIAssignment::AddValidGoalsForAIToEQI(AFortAIController* AI, AFortAIPawn* Pawn, void* QueryInstance)
{
#if WITH_SERVER_CODE
    if (Natives::UFortAIAssignment_Goals < 0 || !Natives::FFortAIGoal_CanAIUse)
    {
        return;
    }
    const FScriptArray& Goals = *reinterpret_cast<const FScriptArray*>(reinterpret_cast<uint8_t*>(this) + Natives::UFortAIAssignment_Goals);
    UObject* Settings = GetAssignmentSettings();
    const int32_t GoalSize = FFortAIGoal::StaticStruct()->GetStructureSize();
    for (int32_t Index = 0; Index < Goals.Num(); ++Index)
    {
        const uint8_t* Goal = static_cast<const uint8_t*>(Goals.GetData()) + static_cast<size_t>(Index) * GoalSize;
        if (Natives::FFortAIGoal_CanAIUse(Goal, AI->GetGoalUser(reinterpret_cast<UObject*>(static_cast<AController*>(AI))), Settings)
            && !UFortControllerComponent_Ghost::IsIgnoredByAI(reinterpret_cast<const FWeakObjectPtr*>(Goal)->Get()))
        {
            AddGoalItem(QueryInstance, reinterpret_cast<AActor*>(reinterpret_cast<const FWeakObjectPtr*>(Goal)->Get()), this, Goal);
        }
    }
#endif
}

void UFortQueryGenerator_AssignmentGoal::GenerateItems(void* QueryInstance) const
{
#if WITH_SERVER_CODE
    if (Natives::FEnvQueryInstance_Owner < 0)
    {
        return;
    }
    UObject* QueryOwner = reinterpret_cast<const FWeakObjectPtr*>(static_cast<uint8_t*>(QueryInstance) + Natives::FEnvQueryInstance_Owner)->Get();
    AFortAIPawn* Pawn = Cast<AFortAIPawn>(QueryOwner);
    AFortAIController* AI = Cast<AFortAIController>(Pawn ? reinterpret_cast<UObject*>(static_cast<AController*>(Pawn->Controller)) : QueryOwner);
    AFortAIGoalManager* GoalManager = AI ? AFortAIGoalManager::GetCurrent(reinterpret_cast<UObject*>(static_cast<AController*>(AI))) : nullptr;
    if (!GoalManager)
    {
        return;
    }

    const FScriptArray& RawData = *reinterpret_cast<const FScriptArray*>(static_cast<uint8_t*>(QueryInstance) + Natives::FEnvQueryInstance_RawData);
    const int32_t RawDataBefore = RawData.Num();
    GoalManager->AddValidGoalsForAIToEQI(Pawn, QueryInstance);

    // Core's diagnostics (#406): what a pawn class's assignment goal query got, once per pawn class and outcome.
    const uint16_t ValueSize = *reinterpret_cast<const uint16_t*>(static_cast<uint8_t*>(QueryInstance) + Natives::FEnvQueryInstance_ValueSize);
    const int32_t Added = ValueSize ? (RawData.Num() - RawDataBefore) / ValueSize : 0;
    static TSet<FString> Logged;
    const FString PawnClass = Pawn ? reinterpret_cast<UObject*>(Pawn)->GetClass()->GetName() : FString(L"none");
    bool bLogged = true;
    if (Logged.Num() < 200)
    {
        Logged.Add(PawnClass + (Added ? L"|some" : L"|none"), &bLogged);
    }
    if (!bLogged)
    {
        UE_LOG(LogFortAI, Log, TEXT("UFortQueryGenerator_AssignmentGoal: %s's goal query: %d goals from its encounter's and the world's assignments"), *PawnClass, Added);
    }
#endif
}

void UFortQueryGenerator_AssignmentGoal::HookVTables()
{
    UClass* Class = StaticClass();
    UObject* Default = Class ? Class->GetDefaultObject(false) : nullptr;
    void** VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t Index = Natives::UEnvQueryGenerator_GenerateItemsIndex;
    if (!VTable || Index < 0)
    {
        return;
    }

    // 6.02 to 6.20 keep Epic's body, whose AFortAIGoalManager::GetCurrent call HookCallSites redirects.
    const uintptr_t GenerateItems = reinterpret_cast<uintptr_t>(VTable[Index]);
    if (!Finder::IsFoldedGoalManagerUser(GenerateItems))
    {
        UE_LOG(LogFortAI, Log, TEXT("UFortQueryGenerator_AssignmentGoal::GenerateItems (0x%llX) is the build's own: it calls AFortAIGoalManager::GetCurrent"), GenerateItems - Finder::ImageBase());
        return;
    }
    if (!Natives::UFortAIAssignment_CanPawnUse || !Natives::FFortAIGoal_CanAIUse || Natives::UFortAIAssignment_Goals < 0 || !Natives::FEnvQueryInstance_AddItemData
        || !Natives::UObject_GetInterfaceAddress || Natives::IFortAIEncounterInfoOwnerInterface_GetEncounterInfoIndex < 0)
    {
        UE_LOG(LogFortAI, Error, TEXT("UFortQueryGenerator_AssignmentGoal::GenerateItems (0x%llX) lost its goal manager calls, but the assignment and goal checks or the encounter lookup weren't found; not restored"), GenerateItems - Finder::ImageBase());
        return;
    }
    UE_LOG(LogFortAI, Log, TEXT("UFortQueryGenerator_AssignmentGoal::GenerateItems (0x%llX) lost everything after AFortAIGoalManager::GetCurrent; Core restores it"), GenerateItems - Finder::ImageBase());
    Hooks::SwapVTable(L"UFortQueryGenerator_AssignmentGoal::GenerateItems", VTable, Index, reinterpret_cast<void*>(&GenerateItemsHK));
}

void UFortQueryGenerator_AssignmentGoal::GenerateItemsHK(UFortQueryGenerator_AssignmentGoal* This, void* QueryInstance)
{
    This->GenerateItems(QueryInstance);
}

void UFortQueryGenerator_Enemies::HookVTables()
{
    UObject* EnemiesDefault = StaticClass()->GetDefaultObject(false);
    UObject* AssignmentGoalsDefault = UFortQueryGenerator_SpecificAssignmentGoals::StaticClass()->GetDefaultObject(false);
    void** EnemiesVTable = EnemiesDefault ? *reinterpret_cast<void***>(EnemiesDefault) : nullptr;
    void** AssignmentGoalsVTable = AssignmentGoalsDefault ? *reinterpret_cast<void***>(AssignmentGoalsDefault) : nullptr;
    if (!EnemiesVTable || !AssignmentGoalsVTable || !Finder::ResolveQueryGeneratorsLive(EnemiesVTable))
    {
        return;
    }

    Finder::ResolveAssignmentGoalChecksLive(UFortAIAssignmentSettings::MaxAIAllowedForAssignmentOffset(), UFortAIAssignmentSettings::MaxAIAllowedPerGoalOffset());

    const int32_t Index = Natives::UEnvQueryGenerator_GenerateItemsIndex;
    Hooks::SwapVTable(L"UFortQueryGenerator_Enemies::GenerateItems", EnemiesVTable, Index, reinterpret_cast<void*>(&GenerateItemsHK));
    Hooks::SwapVTable(L"UFortQueryGenerator_SpecificAssignmentGoals::GenerateItems", AssignmentGoalsVTable, Index, reinterpret_cast<void*>(&UFortQueryGenerator_SpecificAssignmentGoals::GenerateItemsHK));
}

void UFortQueryGenerator_Enemies::GenerateItemsHK(UFortQueryGenerator_Enemies* This, void* QueryInstance)
{
    This->GenerateItems(QueryInstance);
}

void UFortQueryGenerator_SpecificAssignmentGoals::GenerateItemsHK(UFortQueryGenerator_SpecificAssignmentGoals* This, void* QueryInstance)
{
    This->GenerateItems(QueryInstance);
}

void UFortQueryGenerator_LootGoalsAthena::HookCallSites()
{
#if WITH_SERVER_CODE
    // After UFortQueryGenerator_Enemies::HookVTables, which finds the GenerateItems slot and the query owner offset.
    // 13.00 (CL-13649278) GenerateItems 0x1AB7BC0 needs both the server bot manager (its loot octree, +0x610) and the
    // goal manager of its query owner; AFortAIGoalManager::HookCallSites redirects the second (0x1AB7BF6).
    UClass* const Class = StaticClass();
    UObject* const Default = Class ? Class->GetDefaultObject(false) : nullptr;
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t Index = Natives::UEnvQueryGenerator_GenerateItemsIndex;
    if (!VTable || Index < 0 || Natives::FEnvQueryInstance_Owner < 0 || !UFortServerBotManagerAthena::StaticClass())
    {
        return;
    }
    if (uint8_t* const Call = Finder::LootGoalsServerBotManagerCall(reinterpret_cast<uintptr_t>(VTable[Index]), static_cast<int32_t>(Natives::FEnvQueryInstance_Owner)))
    {
        Hooks::RedirectCall(L"UFortQueryGenerator_LootGoalsAthena::GenerateItems GetServerBotManager", Call, reinterpret_cast<void*>(&UFortServerBotManagerAthena::GetServerBotManager));
    }
#endif
}

void UFortQueryGenerator_LootGoalsAthena::GenerateItems(void* QueryInstance) const
{
#if WITH_SERVER_CODE
    APawn* Pawn = nullptr;
    AFortAIController* const Controller = QueryController(QueryInstance, Pawn);
    UAthenaAIServiceLoot* const LootService = Controller ? UAthenaAIServiceLoot::GetCurrent(Controller->GetWorld()) : nullptr;
    AFortAIGoalManager* const GoalManager = LootService ? AFortAIGoalManager::GetCurrent(Controller) : nullptr;
    UObject* const Assignment = GoalManager ? GoalManager->FindOrCreateAssignmentForAI(AssignmentIdentifier, Controller, AssignmentSettings, nullptr) : nullptr;
    if (!Assignment)
    {
        return;
    }

    TArray<FVector> Centers;
    Natives::FEnvQueryInstance_PrepareContext(QueryInstance, SearchCenter, Centers);
    // QueryID is right before Owner.
    const int32_t QueryID = *reinterpret_cast<const int32_t*>(static_cast<uint8_t*>(QueryInstance) + Natives::FEnvQueryInstance_Owner - sizeof(int32_t));
    Natives::FAIDataProviderValue_BindData(&HorizontalHalfExtents, reinterpret_cast<UObject*>(Pawn), QueryID);
    Natives::FAIDataProviderValue_BindData(&VerticalHalfExtents, reinterpret_cast<UObject*>(Pawn), QueryID);
    const float Horizontal = Natives::FAIDataProviderFloatValue_GetValue(&HorizontalHalfExtents);
    const float Vertical = Natives::FAIDataProviderFloatValue_GetValue(&VerticalHalfExtents);

    // FFortAIGoalInfo: the actor, no location, bActorAlwaysPerceived.
    alignas(8) uint8_t GoalInfo[GoalInfoSize] = {};
    const FVector InvalidLocation(FLT_MAX, FLT_MAX, FLT_MAX);
    FMemory::Memcpy(GoalInfo + 8, &InvalidLocation, sizeof(FVector));
    GoalInfo[0x14] = 1;
    int32_t Added = 0;
    for (const FVector& Center : Centers)
    {
        TArray<AActor*> LootActors;
        LootService->GetLootOctree().FindLootActors(Center, FVector(Horizontal, Horizontal, Vertical), bAvailableLootOnly, LootActors);
        for (AActor* const LootActor : LootActors)
        {
            new (GoalInfo) FWeakObjectPtr(reinterpret_cast<UObject*>(LootActor));
            AddGoalItem(QueryInstance, LootActor, Assignment, GoalInfo);
            ++Added;
        }
    }
    // Core's diagnostics: once per pawn class and outcome.
    static TSet<FString> Logged;
    const FString PawnClass = reinterpret_cast<UObject*>(Pawn)->GetClass()->GetName();
    bool bLogged = true;
    if (Logged.Num() < 100)
    {
        Logged.Add(PawnClass + (Added ? L"|some" : L"|none"), &bLogged);
    }
    if (!bLogged)
    {
        UE_LOG(LogFortAI, Log, TEXT("UFortQueryGenerator_LootGoalsAthena: %s's goal query: %d loot goals within %.0f x %.0f of %d centre(s)"), *PawnClass, Added, Horizontal, Vertical, Centers.Num());
    }
#endif
}

void UFortQueryGenerator_LootGoalsAthena::GenerateItemsHK(UFortQueryGenerator_LootGoalsAthena* This, void* QueryInstance)
{
    This->GenerateItems(QueryInstance);
}

void UFortQueryGenerator_LootGoalsAthena::HookVTables()
{
#if WITH_SERVER_CODE
    UObject* const Default = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    UObject* const ActorsOfClass = UEnvQueryGenerator_ActorsOfClass::StaticClass() ? UEnvQueryGenerator_ActorsOfClass::StaticClass()->GetDefaultObject(false) : nullptr;
    const int32_t Index = Natives::UEnvQueryGenerator_GenerateItemsIndex;
    const int32_t SearchCenterOffset = UEnvQueryGenerator_ActorsOfClass::SearchCenterOffset();
    if (!AFortAIGoalManager::IsFolded() || !UAthenaAIServiceLoot::IsAvailable() || !Default || !ActorsOfClass || Index < 0 || SearchCenterOffset < 0 || !Natives::FEnvQueryInstance_AddItemData || !Natives::FAIDataProviderValue_BindData)
    {
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    if (!Finder::ResolveFoldedLootGoalsLive(reinterpret_cast<uintptr_t>(VTable[Index]), reinterpret_cast<uintptr_t>((*reinterpret_cast<void***>(ActorsOfClass))[Index]), SearchCenterOffset))
    {
        return;
    }
    if (!Finder::HasLootOctreeLayout())
    {
        UE_LOG(LogFortAI, Error, TEXT("UFortQueryGenerator_LootGoalsAthena::GenerateItems: the loot octree's search isn't as Core knows it, not restored"));
        return;
    }
    Hooks::SwapVTable(L"UFortQueryGenerator_LootGoalsAthena::GenerateItems", VTable, Index, reinterpret_cast<void*>(&GenerateItemsHK));
#endif
}
