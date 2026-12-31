#include "pch.h"
#include "AI/FortQueryContexts.h"
#include "AI/FortAIEncounterInfo.h"
#include "AI/FortAIGoalManager.h"
#include "ReflectionParams.h"
#include "Containers/ScriptArray.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Pawns/FortAIPawn.h"
#include "Player/FortControllerComponent_Ghost.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortAI, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortAI)

static constexpr size_t GoalInfoSize = sizeof(FFortAIAssignmentGoalInfo::GoalInfo);

static UObject* QueryOwnerOf(void* QueryInstance)
{
    if (Natives::FEnvQueryInstance_Owner < 0)
    {
        return nullptr;
    }
    return reinterpret_cast<const FWeakObjectPtr*>(static_cast<uint8_t*>(QueryInstance) + Natives::FEnvQueryInstance_Owner)->Get();
}

static void AddAssignmentGoals(TArray<FFortAIAssignmentGoalInfo>& Goals, UObject* Assignment)
{
    if (!Assignment || Natives::UFortAIAssignment_Goals < 0)
    {
        return;
    }

    const FScriptArray& AssignmentGoals = *reinterpret_cast<const FScriptArray*>(reinterpret_cast<uint8_t*>(Assignment) + Natives::UFortAIAssignment_Goals);
    const int32_t GoalSize = FFortAIGoal::StaticStruct()->GetStructureSize();
    for (int32_t Index = 0; Index < AssignmentGoals.Num(); ++Index)
    {
        FFortAIAssignmentGoalInfo Item;
        FMemory::Memcpy(Item.GoalInfo, static_cast<const uint8_t*>(AssignmentGoals.GetData()) + static_cast<size_t>(Index) * GoalSize, GoalInfoSize);
        Item.Assignment = Assignment;
        Goals.Add(Item);
    }
}

static void SetGoalContext(void* ContextData, const TArray<FFortAIAssignmentGoalInfo>& Goals)
{
    Natives::UFortQueryItemType_Goal_SetContextHelper(ContextData, reinterpret_cast<const FScriptArray&>(Goals));
}

void UFortQueryContext_EncounterPrimaryAssignmentGoals::ProvideContext(void* QueryInstance, void* ContextData) const
{
#if WITH_SERVER_CODE
    UObject* QueryOwner = QueryOwnerOf(QueryInstance);
    if (!QueryOwner)
    {
        return;
    }

    TArray<FFortAIAssignmentGoalInfo> Goals;
    void* EncounterInfoOwner = Natives::UObject_GetInterfaceAddress(QueryOwner, UFortAIEncounterInfoOwnerInterface::StaticClass());
    if (EncounterInfoOwner)
    {
        if (UObject* EncounterInfo = CallVirtual<UObject*>(EncounterInfoOwner, Natives::IFortAIEncounterInfoOwnerInterface_GetEncounterInfoIndex))
        {
            if (AFortAIGoalManager* GoalManager = AFortAIGoalManager::GetCurrent(QueryOwner))
            {
                UScriptStruct* IdentifierStruct = FFortAIAssignmentIdentifier::StaticStruct();
                TArray<uint8_t> IdentifierStorage;
                IdentifierStorage.AddZeroed(IdentifierStruct->GetStructureSize());
                FFortAIAssignmentIdentifier* PrimaryIdentifier = reinterpret_cast<FFortAIAssignmentIdentifier*>(IdentifierStorage.GetData());
                IdentifierStruct->InitializeStruct(PrimaryIdentifier);
                PrimaryIdentifier->AssignmentType = EAssignmentType::GetEncounter();
                PrimaryIdentifier->AssignmentTeam = EFortTeam::GetMonster();
                AddAssignmentGoals(Goals, GoalManager->FindAssignment(*PrimaryIdentifier, EncounterInfo));
                IdentifierStruct->DestroyStruct(PrimaryIdentifier);
            }
            else
            {
                UE_LOG(LogFortAI, Warning, TEXT("Unable to get specific assignment goals for UFortQueryContext_EncounterPrimaryAssignmentGoals.  No Goal Manager found!  Owner (%s) is an Encounter Info Owner, and the Encounter exists."), *QueryOwner->GetName());
            }
        }
        else
        {
            UE_LOG(LogFortAI, Warning, TEXT("Unable to find encounter info for UFortQueryContext_EncounterPrimaryAssignmentGoals.  Owner (%s) is an Encounter Info Owner, but its EncounterInfo is nullptr."), *QueryOwner->GetName());
        }
    }
    else
    {
        UE_LOG(LogFortAI, Warning, TEXT("Unable to find encounter info for UFortQueryContext_EncounterPrimaryAssignmentGoals.  Owner is %s"), *QueryOwner->GetName());
    }
    SetGoalContext(ContextData, Goals);
#endif
}

void UFortQueryContext_GoalProviderRootAssignmentGoals::ProvideContext(void* QueryInstance, void* ContextData) const
{
#if WITH_SERVER_CODE
    UFortAIGoalProvider_EnvQuery* GoalProvider = Cast<UFortAIGoalProvider_EnvQuery>(QueryOwnerOf(QueryInstance));
    if (!GoalProvider)
    {
        return;
    }

    AFortAIGoalManager* GoalManager = AFortAIGoalManager::GetCurrent(GoalProvider->GetWorld());
    TArray<FFortAIAssignmentGoalInfo> Goals;
    if (GoalManager)
    {
        AddAssignmentGoals(Goals, GoalManager->FindAssignment(GoalProvider->GetRootAssignmentIdentifier(), GoalProvider->GetEncounterInfo()));
    }
    SetGoalContext(ContextData, Goals);
#endif
}

void UFortAIAssignment::AddValidGoalsForAI(AFortAIController* AI, AFortAIPawn* Pawn, TArray<FFortAIAssignmentGoalInfo>& OutGoals)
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
            FFortAIAssignmentGoalInfo Item;
            FMemory::Memcpy(Item.GoalInfo, Goal, GoalInfoSize);
            Item.Assignment = this;
            OutGoals.Add(Item);
        }
    }
#endif
}

void UFortQueryContext_AllGoals::ProvideContext(void* QueryInstance, void* ContextData) const
{
#if WITH_SERVER_CODE
    UObject* QueryOwner = QueryOwnerOf(QueryInstance);
    AFortAIPawn* Pawn = Cast<AFortAIPawn>(QueryOwner);
    AFortAIController* AI = Cast<AFortAIController>(Pawn ? reinterpret_cast<UObject*>(static_cast<AController*>(Pawn->Controller)) : QueryOwner);
    if (!AI)
    {
        return;
    }

    TArray<FFortAIAssignmentGoalInfo> Goals;
    if (AFortAIGoalManager* GoalManager = AFortAIGoalManager::GetCurrent(reinterpret_cast<UObject*>(static_cast<AController*>(AI))))
    {
        GoalManager->AddValidGoalsForAI(Pawn, Goals);
    }
    SetGoalContext(ContextData, Goals);

    // Core's diagnostics (#406): what a pawn class's all-goals context held, once per pawn class and outcome.
    static TSet<FString> Logged;
    const FString PawnClass = Pawn ? reinterpret_cast<UObject*>(Pawn)->GetClass()->GetName() : FString(L"none");
    const FString LogKey = PawnClass + (Goals.Num() ? L"|some" : L"|none");
    if (Logged.Num() < 200 && !Logged.Contains(LogKey))
    {
        Logged.Add(LogKey);
        UE_LOG(LogFortAI, Log, TEXT("UFortQueryContext_AllGoals: %s's goal context: %d goals from its encounter's and the world's assignments"), *PawnClass, Goals.Num());
    }
#endif
}

void UFortQueryContext_AllGoals::HookVTables()
{
    UClass* Class = StaticClass();
    UObject* Default = Class ? Class->GetDefaultObject(false) : nullptr;
    void** VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t Index = Natives::UEnvQueryContext_ProvideContextIndex;
    if (!VTable || Index < 0)
    {
        return;
    }

    // 6.02 to 6.20 keep Epic's body, whose AFortAIGoalManager::GetCurrent call HookCallSites redirects.
    const uintptr_t ProvideContext = reinterpret_cast<uintptr_t>(VTable[Index]);
    if (!Finder::IsFoldedGoalManagerUser(ProvideContext))
    {
        UE_LOG(LogFortAI, Log, TEXT("UFortQueryContext_AllGoals::ProvideContext (0x%llX) is the build's own: it calls AFortAIGoalManager::GetCurrent"), ProvideContext - Finder::ImageBase());
        return;
    }
    if (!Natives::UFortAIAssignment_CanPawnUse || !Natives::FFortAIGoal_CanAIUse || Natives::UFortAIAssignment_Goals < 0 || !Natives::UFortQueryItemType_Goal_SetContextHelper
        || !Natives::UObject_GetInterfaceAddress || Natives::IFortAIEncounterInfoOwnerInterface_GetEncounterInfoIndex < 0)
    {
        UE_LOG(LogFortAI, Error, TEXT("UFortQueryContext_AllGoals::ProvideContext (0x%llX) lost its goal manager calls, but the assignment and goal checks, the goal context helper or the encounter lookup weren't found; not restored"), ProvideContext - Finder::ImageBase());
        return;
    }
    UE_LOG(LogFortAI, Log, TEXT("UFortQueryContext_AllGoals::ProvideContext (0x%llX) lost everything after AFortAIGoalManager::GetCurrent; Core restores it"), ProvideContext - Finder::ImageBase());
    Hooks::SwapVTable(L"UFortQueryContext_AllGoals::ProvideContext", VTable, Index, reinterpret_cast<void*>(&ProvideContextHK));
}

void UFortQueryContext_AllGoals::ProvideContextHK(UFortQueryContext_AllGoals* This, void* QueryInstance, void* ContextData)
{
    This->ProvideContext(QueryInstance, ContextData);
}

void UFortQueryContext_EncounterPrimaryAssignmentGoals::HookVTables()
{
    UObject* EncounterPrimaryDefault = StaticClass()->GetDefaultObject(false);
    UObject* GoalProviderRootDefault = UFortQueryContext_GoalProviderRootAssignmentGoals::StaticClass()->GetDefaultObject(false);
    void** EncounterPrimaryVTable = EncounterPrimaryDefault ? *reinterpret_cast<void***>(EncounterPrimaryDefault) : nullptr;
    void** GoalProviderRootVTable = GoalProviderRootDefault ? *reinterpret_cast<void***>(GoalProviderRootDefault) : nullptr;
    if (!EncounterPrimaryVTable || !GoalProviderRootVTable || !Finder::ResolveQueryContextsLive(EncounterPrimaryVTable, UFortQueryItemType_Goal::StaticClass()))
    {
        return;
    }

    const int32_t Index = Natives::UEnvQueryContext_ProvideContextIndex;
    Hooks::SwapVTable(L"UFortQueryContext_EncounterPrimaryAssignmentGoals::ProvideContext", EncounterPrimaryVTable, Index, reinterpret_cast<void*>(&ProvideContextHK));
    Hooks::SwapVTable(L"UFortQueryContext_GoalProviderRootAssignmentGoals::ProvideContext", GoalProviderRootVTable, Index, reinterpret_cast<void*>(&UFortQueryContext_GoalProviderRootAssignmentGoals::ProvideContextHK));
}

void UFortQueryContext_EncounterPrimaryAssignmentGoals::ProvideContextHK(UFortQueryContext_EncounterPrimaryAssignmentGoals* This, void* QueryInstance, void* ContextData)
{
    This->ProvideContext(QueryInstance, ContextData);
}

void UFortQueryContext_GoalProviderRootAssignmentGoals::ProvideContextHK(UFortQueryContext_GoalProviderRootAssignmentGoals* This, void* QueryInstance, void* ContextData)
{
    This->ProvideContext(QueryInstance, ContextData);
}

// The encounter itself or its rift manager's.
static UFortAIEncounterInfo* QueryEncounterOf(void* QueryInstance)
{
    static UClass* const RiftManagerClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAIEncounterRiftManager");
    UObject* const QueryOwner = QueryOwnerOf(QueryInstance);
    if (QueryOwner && RiftManagerClass && QueryOwner->IsA(RiftManagerClass))
    {
        void* const EncounterInfoOwner = Natives::UObject_GetInterfaceAddress(QueryOwner, UFortAIEncounterInfoOwnerInterface::StaticClass());
        return EncounterInfoOwner ? Cast<UFortAIEncounterInfo>(CallVirtual<UObject*>(EncounterInfoOwner, Natives::IFortAIEncounterInfoOwnerInterface_GetEncounterInfoIndex)) : nullptr;
    }
    return Cast<UFortAIEncounterInfo>(QueryOwner);
}

// UEnvQueryItemType_Point's and UEnvQueryItemType_Actor's SetContextHelper: FEnvQueryContextData's ValueType, NumValues, RawData.
static void SetContextValues(void* ContextData, const wchar_t* ItemType, const void* Values, int32_t NumValues, int32_t ValueSize)
{
    struct FEnvQueryContextData
    {
        UClass* ValueType;
        int32_t NumValues;
        TArray<uint8_t> RawData;
    };
    FEnvQueryContextData& Data = *static_cast<FEnvQueryContextData*>(ContextData);
    Data.ValueType = FindObject<UClass>(nullptr, ItemType);
    Data.NumValues = NumValues;
    Data.RawData.Empty();
    Data.RawData.AddZeroed(NumValues * ValueSize);
    if (NumValues > 0)
    {
        FMemory::Memcpy(Data.RawData.GetData(), Values, static_cast<size_t>(NumValues) * ValueSize);
    }
}

static void SetActorContext(void* ContextData, const TArray<AActor*>& Actors)
{
    TArray<FWeakObjectPtr> Values;
    for (AActor* const Actor : Actors)
    {
        Values.Add(FWeakObjectPtr(reinterpret_cast<UObject*>(Actor)));
    }
    SetContextValues(ContextData, L"/Script/AIModule.EnvQueryItemType_Actor", Values.GetData(), Values.Num(), sizeof(FWeakObjectPtr));
}

void UFortQueryContext_EncounterGoalsCenterLocation::ProvideContext(void* QueryInstance, void* ContextData) const
{
#if WITH_SERVER_CODE
    // FNavLocation.
    struct
    {
        FVector Location;
        uint64_t NodeRef = 0;
    } Point;
    static_assert(sizeof(Point) == 0x18);
    UFortAIEncounterInfo* const Encounter = QueryEncounterOf(QueryInstance);
    if (Encounter && Encounter->GetPrimaryGoalsCenter(Point.Location))
    {
        SetContextValues(ContextData, L"/Script/AIModule.EnvQueryItemType_Point", &Point, 1, sizeof(Point));
    }
#endif
}

void UFortQueryContext_EncounterGoalsOnGround::ProvideContext(void* QueryInstance, void* ContextData) const
{
#if WITH_SERVER_CODE
    UFortAIEncounterInfo* const Encounter = QueryEncounterOf(QueryInstance);
    if (!Encounter)
    {
        return;
    }
    TArray<AActor*> GoalActors;
    if (UFortAIAssignment* const Assignment = Encounter->GetPrimaryAssignment())
    {
        Assignment->GetGoalActors(GoalActors);
    }
    for (int32_t Index = GoalActors.Num() - 1; Index >= 0; --Index)
    {
        // IFortAIEncounterTargetInterface's event.
        UObject* const Goal = reinterpret_cast<UObject*>(GoalActors[Index]);
        UFunction* const IsFloatingTarget = Goal->FindFunction(FName(L"IsFloatingTarget", FNAME_Find));
        if (!IsFloatingTarget)
        {
            continue;
        }
        Reflection::FParams Params(IsFloatingTarget, true);
        Params.Call(Goal);
        const uint8_t* const Floating = static_cast<const uint8_t*>(Params.GetAddress(L"ReturnValue"));
        if (Floating && (*Floating & 1))
        {
            GoalActors.RemoveAt(Index);
        }
    }
    SetActorContext(ContextData, GoalActors);
#endif
}

void UFortQueryContext_EncounterGoalsCenterLocation::ProvideContextHK(UFortQueryContext_EncounterGoalsCenterLocation* This, void* QueryInstance, void* ContextData)
{
    This->ProvideContext(QueryInstance, ContextData);
}

void UFortQueryContext_EncounterGoalsOnGround::ProvideContextHK(UFortQueryContext_EncounterGoalsOnGround* This, void* QueryInstance, void* ContextData)
{
    This->ProvideContext(QueryInstance, ContextData);
}

void UFortQueryContext_EncounterTargetObjective::ProvideContextHK(UFortQueryContext_EncounterTargetObjective* This, void* QueryInstance, void* ContextData)
{
#if WITH_SERVER_CODE
    UFortAIEncounterInfo* const Encounter = QueryEncounterOf(QueryInstance);
    if (UFortAIAssignment* const Assignment = Encounter ? Encounter->GetPrimaryAssignment() : nullptr)
    {
        TArray<AActor*> GoalActors;
        Assignment->GetGoalActors(GoalActors);
        SetActorContext(ContextData, GoalActors);
        return;
    }
#endif
    ProvideContextOG(This, QueryInstance, ContextData);
}

void UFortQueryContext_EncounterGoalsCenterLocation::HookVTables()
{
#if WITH_SERVER_CODE
    const int32_t Index = Natives::UEnvQueryContext_ProvideContextIndex;
    if (!AFortAIGoalManager::IsFolded() || Index < 0 || Natives::FEnvQueryInstance_Owner < 0 || !Natives::UObject_GetInterfaceAddress || Natives::IFortAIEncounterInfoOwnerInterface_GetEncounterInfoIndex < 0)
    {
        return;
    }
    const auto VTableOf = [](UClass* Class) { return Class && Class->GetDefaultObject(false) ? *reinterpret_cast<void***>(Class->GetDefaultObject(false)) : nullptr; };
    void** const Center = VTableOf(StaticClass());
    void** const OnGround = VTableOf(UFortQueryContext_EncounterGoalsOnGround::StaticClass());
    void** const TargetObjective = VTableOf(UFortQueryContext_EncounterTargetObjective::StaticClass());
    // 16.00 0x4088464 has no more than the query owner's casts: push rbx; sub rsp, 20h, so it doesn't even keep ContextData.
    if (!Center || !OnGround || !TargetObjective || !Finder::BodyIs(reinterpret_cast<uintptr_t>(Center[Index]), { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x44, 0x8B, 0x4A }))
    {
        UE_LOG(LogFortAI, Log, TEXT("UFortQueryContext_EncounterGoalsCenterLocation::ProvideContext isn't the folded one, the encounters' goal contexts are left as the build has them"));
        return;
    }
    Hooks::SwapVTable(L"UFortQueryContext_EncounterGoalsCenterLocation::ProvideContext", Center, Index, reinterpret_cast<void*>(&ProvideContextHK));
    Hooks::SwapVTable(L"UFortQueryContext_EncounterGoalsOnGround::ProvideContext", OnGround, Index, reinterpret_cast<void*>(&UFortQueryContext_EncounterGoalsOnGround::ProvideContextHK));
    UFortQueryContext_EncounterTargetObjective::ProvideContextOG = reinterpret_cast<decltype(UFortQueryContext_EncounterTargetObjective::ProvideContextOG)>(TargetObjective[Index]);
    Hooks::SwapVTable(L"UFortQueryContext_EncounterTargetObjective::ProvideContext", TargetObjective, Index, reinterpret_cast<void*>(&UFortQueryContext_EncounterTargetObjective::ProvideContextHK));
#endif
}
