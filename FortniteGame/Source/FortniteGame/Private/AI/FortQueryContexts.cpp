#include "pch.h"
#include "AI/FortQueryContexts.h"
#include "AI/FortAIGoalManager.h"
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
