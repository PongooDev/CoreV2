#include "pch.h"
#include "Missions/FortMission.h"
#include "Creative/FortLevelSaveComponent.h"
#include "Creative/FortVolume.h"
#include "AI/FortAIDirector.h"
#include "Finder.h"
#include "FortMissionTimerComponent.h"
#include "Hooks.h"
#include "Log.h"
#include "Engine/World.h"
#include "Items/FortBadgeItemDefinition.h"
#include "Missions/FortMissionInfo.h"
#include "Missions/FortMissionLibrary.h"
#include "Missions/FortMissionManager.h"
#include "Player/FortPlayerController.h"
#include "STW/FortGameStateBoss.h"
#include "Templates/Casts.h"
#include "UObject/UObjectIterator.h"
#include "ReflectionParams.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "UObject/Class.h"
#include "UObject/ObjectMacros.h"
#include "UObject/UnrealType.h"
#include "Containers/Array.h"
#include "HAL/UnrealMemory.h"
#include "Templates/UnrealTemplate.h"

// std::vector: Finder's results, kept by rule.
#include <vector>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortMission, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortMission)

namespace
{
    class FEventParms
    {
    public:
        explicit FEventParms(UFunction* InFunction)
            : Function(InFunction)
        {
            if (Function)
            {
                Buffer.AddZeroed(static_cast<int32_t>(FMath::Max<size_t>(Function->ParmsSize, Function->GetPropertiesSize()) + sizeof(uint64_t)));
                Function->InitializeStruct(Buffer.GetData());
            }
        }

        FEventParms(const FEventParms&) = delete;
        FEventParms& operator=(const FEventParms&) = delete;

        ~FEventParms()
        {
            if (Function)
            {
                Function->DestroyStruct(Buffer.GetData());
            }
        }

        UFunction* GetFunction() const { return Function; }
        uint8_t* GetData() { return Buffer.GetData(); }

        template <typename T>
        T* Find(const wchar_t* Name)
        {
            UProperty* Property = Function ? Function->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
            return Property && static_cast<size_t>(Property->GetSize()) == sizeof(T) ? reinterpret_cast<T*>(Buffer.GetData() + Property->GetOffset_ForInternal()) : nullptr;
        }

        bool Call(UObject* Object)
        {
            if (!Function || !Object)
            {
                return false;
            }
            Object->ProcessEvent(Function, Buffer.GetData());
            return true;
        }

    private:
        UFunction* Function;
        TArray<uint8_t> Buffer;
    };
}

static UFunction* FindEventOverride(const UObject* Object, UFunction* NativeEvent)
{
    return Object && NativeEvent ? Object->FindFunction(NativeEvent->GetFName()) : nullptr;
}

static void StepEventParms(void* TheStack, UFunction* Function)
{
    FEventParms Parms(Function);
    for (UProperty* Property = Function ? Function->GetChildProperties() : nullptr; Property; Property = Property->Next)
    {
        if ((Property->PropertyFlags & (CPF_Parm | CPF_ReturnParm)) == CPF_Parm)
        {
            P_STACK.StepCompiledIn<UProperty>(Parms.GetData() + Property->GetOffset_ForInternal());
        }
    }
    P_FINISH;
}

// StopMissionAIEncounter hands the encounter to the director right after the folded GetCurrent:
// AIDirector->StopEncounter(Encounter, EFortObjectiveStatus::Max_None, false, true), the reason loaded with
// lea r8d, [r9+imm8] (r9d = 0) just before the call on 1.1 and 1.2, mov r8b, imm8 a few instructions before it on
// 1.7.2 (0x682D76). That callee is AFortAIDirector::StopEncounter.
static void ResolveStopEncounter(uintptr_t GetCurrentCall)
{
    const std::vector<std::pair<uintptr_t, uintptr_t>> Calls = Finder::DirectCalls(GetCurrentCall + 5, GetCurrentCall + 0x40);
    const uint8_t* Load = Calls.empty() ? nullptr : reinterpret_cast<const uint8_t*>(Calls.front().first - 4);
    bool bReasonLoad = Load && Load[0] == 0x45 && Load[1] == 0x8D && Load[2] == 0x41;
    for (const uint8_t* Move = Load ? Load - 0xC : nullptr; Move && !bReasonLoad && Move + 3 <= Load + 4; ++Move)
    {
        bReasonLoad = Move[0] == 0x41 && Move[1] == 0xB0;
    }
    if (!bReasonLoad)
    {
        UE_LOG(LogFortMission, Error, TEXT("Finder: AFortAIDirector::StopEncounter call in AFortMission::StopMissionAIEncounter not found"));
        return;
    }
    Natives::AFortAIDirector_StopEncounter = reinterpret_cast<decltype(Natives::AFortAIDirector_StopEncounter)>(Calls.front().second);
    UE_LOG(LogFortMission, Log, TEXT("Finder: AFortAIDirector::StopEncounter +0x%llX"), Calls.front().second - Finder::ImageBase());
}

void AFortMission::HookCallSites()
{
    for (UFunction* Function : { StaticFunction_StopMissionAIEncounter(), StaticFunction_StopEncounterSequence() })
    {
        if (uint8_t* Call = Finder::NullGetCurrentCall(Function))
        {
            if (Function == StaticFunction_StopMissionAIEncounter())
            {
                ResolveStopEncounter(reinterpret_cast<uintptr_t>(Call));
            }
            Hooks::RedirectCall(L"AFortAIDirector::GetCurrent", Call, reinterpret_cast<void*>(&AFortAIDirector::GetCurrent));
        }
        else
        {
            UE_LOG(LogFortMission, Error, TEXT("Finder: AFortAIDirector::GetCurrent call in %s not found"), Function ? *Function->GetName() : L"(none)");
        }
    }

    if (uint8_t* Call = Finder::SharedEmptyCallInImplementation(AFortObjectiveBase::StaticFunction_GrantRewardsByTag()))
    {
        Hooks::RedirectCall(L"AFortObjectiveBase::GrantRewardsByTag -> AFortMission::GrantRewardsByTag", Call, reinterpret_cast<void*>(&GrantRewardsByTagCall));
    }
    else
    {
        UE_LOG(LogFortMission, Error, TEXT("Finder: AFortMission::GrantRewardsByTag call in AFortObjectiveBase::GrantRewardsByTag not found"));
    }

    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        return;
    }
    uint8_t* InitializeCall = Finder::ImplementationCall(StaticFunction_InitializeActorsForMission());
    uint8_t* SpawnCall = Finder::ImplementationCall(StaticFunction_SpawnAtPlacementActorsAsArray());
    if (InitializeCall && SpawnCall)
    {
        Natives::AFortMission_InitializeActorsForMission = reinterpret_cast<decltype(Natives::AFortMission_InitializeActorsForMission)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(InitializeCall), 1, 5));
        UE_LOG(LogFortMission, Log, TEXT("Finder: AFortMission::InitializeActorsForMission +0x%llX"), reinterpret_cast<uintptr_t>(Natives::AFortMission_InitializeActorsForMission) - Finder::ImageBase());
        Hooks::RedirectCall(L"AFortMission::SpawnAtPlacementActorsAsArray", SpawnCall, reinterpret_cast<void*>(&SpawnAtPlacementActorsAsArrayCall));
    }
    else
    {
        UE_LOG(LogFortMission, Error, TEXT("Finder: AFortMission::SpawnAtPlacementActorsAsArray / InitializeActorsForMission implementation call not found"));
    }
}

TArray<AActor*>* AFortMission::SpawnAtPlacementActorsAsArrayCall(TArray<AActor*>* Result, AFortMission* Mission, bool* bSucceeded)
{
    new (Result) TArray<AActor*>();
#if WITH_SERVER_CODE
    *bSucceeded = Mission && Natives::AFortMission_InitializeActorsForMission(Mission, Mission, Result);
#else
    *bSucceeded = false;
#endif
    return Result;
}

ptrdiff_t AFortMission::MissionInfoOffset()
{
    return Member_MissionInfo.GetOffsetChecked();
}

bool AFortMission::IsPrimaryMission() const
{
    UFortMissionInfo* Info = MissionInfo;
    return Info && Info->MissionType == EFortMissionType::GetPrimary();
}

TArray<AFortPlayerController*> AFortMission::GetParticipatingMissionControllers()
{
    Reflection::FParams Params(StaticFunction_GetParticipatingMissionControllers(), true);
    return Params.Call(this) ? Params.Take<TArray<AFortPlayerController*>>(L"ReturnValue") : TArray<AFortPlayerController*>();
}

ptrdiff_t AFortMission::ActiveObjectivesOffset()
{
    return Member_ActiveObjectives.GetOffsetChecked();
}

void AFortMission::ObjectiveStatusUpdated(AFortObjectiveBase* Objective, EFortObjectiveStatus NewStatus)
{
    if (Natives::AFortMission_ObjectiveStatusUpdatedIndex < 0 && !Finder::ResolveMissionObjectivesLive())
    {
        return;
    }
    CallVirtual<void>(this, Natives::AFortMission_ObjectiveStatusUpdatedIndex, Objective, NewStatus);
}

AFortMissionManager* AFortMission::GetMissionManager() const
{
    UWorld* World = GetWorld();
    for (TObjectIterator<AFortMissionManager> It; It; ++It)
    {
        if (It->GetWorld() == World && !It->IsPendingKill())
        {
            return *It;
        }
    }
    return nullptr;
}

TArray<UFortWorldItemDefinition*> AFortMission::GetRewardItemsByTag(const FGameplayTag& RewardTag)
{
    Reflection::FParams Params(StaticFunction_GetRewardItemsByTag(), true);
    Params.Set(L"RewardTag", RewardTag);
    TArray<UFortWorldItemDefinition*> Items;
    if (Params.Call(this))
    {
        Items = Params.Take<TArray<UFortWorldItemDefinition*>>(L"OutRewardItems");
    }
    return Items;
}

void AFortMission::GrantRewardsByTag(FGameplayTag RewardTag, EFortRewardType RewardType)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return;
    }

    for (UFortWorldItemDefinition* Item : GetRewardItemsByTag(RewardTag))
    {
        if (UFortBadgeItemDefinition* Badge = Cast<UFortBadgeItemDefinition>(reinterpret_cast<UObject*>(Item)))
        {
            GrantBadge(Badge, RewardType);
        }
    }
#endif
}

// The intact native slot gives the badge to every player (count 1, capped, through the mission manager's
// EarnedBadgesArray) and spawns an AFortClientAnnouncement_Basic: the mission name, the badge's name and icon, 3 s.
void AFortMission::GrantBadge(UFortBadgeItemDefinition* Badge, EFortRewardType RewardType)
{
#if WITH_SERVER_CODE
    AFortMissionManager* MissionManager = Role == ROLE_Authority && Badge ? GetMissionManager() : nullptr;
    if (!MissionManager)
    {
        return;
    }

    if (Natives::AFortMission_GrantBadgeIndex < 0 && !Finder::ResolveMissionBadgeLive(AFortMissionManager::EarnedBadgesArrayOffset()))
    {
        MissionManager->GrantBadge(Badge, RewardType, GetParticipatingMissionControllers());
        return;
    }

    CallVirtual<void>(this, Natives::AFortMission_GrantBadgeIndex, Badge, static_cast<uint8_t>(RewardType));
    UWorld* World = GetWorld();
    int32_t NumPlayers = 0;
    for (TObjectIterator<AFortPlayerController> It; It; ++It)
    {
        if (It->GetWorld() == World)
        {
            MissionManager->SyncMissionRewardItems(*It);
            ++NumPlayers;
        }
    }
    UE_LOG(LogFortMission, Log, TEXT("AFortMission::GrantBadge: %s %s (%s, %d MP) to %d player(s), announced"), *GetName(), *Badge->GetName(), RewardType.ToString().c_str(), Badge->GetMissionPoints(), NumPlayers);
#endif
}

void AFortMission::GrantRewardsByTagCall(AFortMission* This, FGameplayTag RewardTag, EFortRewardType RewardType)
{
    This->GrantRewardsByTag(RewardTag, RewardType);
}

DEFINE_FUNCTION(AFortMission::execGrantRewardsByTag)
{
    P_GET_STRUCT(FGameplayTag, Z_Param_RewardTag);
    P_GET_PROPERTY(UByteProperty, Z_Param_RewardType);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMission*>(Context)->GrantRewardsByTag(Z_Param_RewardTag, EFortRewardType{ Z_Param_RewardType });
    P_NATIVE_END;
}

bool AFortMission::GetAdditionalMissionSuccessBadges(TArray<UFortWorldItemDefinition*>& SuccessItems)
{
    FEventParms Parms(FindEventOverride(this, StaticFunction_GetAdditionalMissionSuccessBadges()));
    TArray<UFortWorldItemDefinition*>* Items = Parms.Find<TArray<UFortWorldItemDefinition*>>(L"SuccessItems");
    bool* ReturnValue = Parms.Find<bool>(L"ReturnValue");
    if (!Items || !ReturnValue || !Parms.Call(this))
    {
        return false;
    }
    SuccessItems = MoveTemp(*Items);
    return *ReturnValue;
}

int32_t AFortMission::GetAdditionalMissionCompletionMissionPoints(EFortMissionStatus CompletionStatus)
{
    FEventParms Parms(FindEventOverride(this, StaticFunction_GetAdditionalMissionCompletionMissionPoints()));
    EFortMissionStatus* Status = Parms.Find<EFortMissionStatus>(L"CompletionStatus");
    int32_t* ReturnValue = Parms.Find<int32_t>(L"ReturnValue");
    if (!Status || !ReturnValue)
    {
        return 0;
    }
    *Status = CompletionStatus;
    return Parms.Call(this) ? *ReturnValue : 0;
}

void AFortMission::BlueprintCustomHandleMissionEvent(const FFortMissionEvent& MissionEvent)
{
    FEventParms Parms(FindEventOverride(this, StaticFunction_BlueprintCustomHandleMissionEvent()));
    UFunction* Function = Parms.GetFunction();
    UScriptStruct* EventStruct = FFortMissionEvent::StaticStruct();
    if (!Function || !EventStruct)
    {
        return;
    }

    TArray<uint8_t> Event;
    Event.AddZeroed(EventStruct->GetStructureSize());
    EventStruct->InitializeStruct(Event.GetData());
    EventStruct->CopyScriptStruct(Event.GetData(), &MissionEvent);
    for (UProperty* Param = Function->GetChildProperties(); Param; Param = Param->Next)
    {
        UProperty* Member = (Param->PropertyFlags & CPF_Parm) ? EventStruct->FindPropertyByName(Param->GetFName()) : nullptr;
        if (Member && Member->GetSize() == Param->GetSize())
        {
            uint8_t* const MemberValue = Event.GetData() + Member->GetOffset_ForInternal();
            FMemory::Memswap(MemberValue, Parms.GetData() + Param->GetOffset_ForInternal(), Member->GetSize());
        }
    }
    UProperty* EventParam = Function->FindPropertyByName(FName(L"MissionEvent", FNAME_Find));
    if (EventParam && EventParam->GetSize() == EventStruct->GetStructureSize())
    {
        EventStruct->CopyScriptStruct(Parms.GetData() + EventParam->GetOffset_ForInternal(), &MissionEvent);
    }

    Parms.Call(this);
    EventStruct->DestroyStruct(Event.GetData());
}

void AFortMission::CustomHandleMissionEvent(const FFortMissionEvent& MissionEvent)
{
    AFortGameStateBoss::LogMissionEvent(this, MissionEvent);
    CustomHandleMissionEventOG(this, MissionEvent);

#if WITH_SERVER_CODE
    if (Role == ROLE_Authority)
    {
        BlueprintCustomHandleMissionEvent(MissionEvent);
    }
#endif
}

void AFortMission::CustomHandleMissionEventHK(AFortMission* This, const FFortMissionEvent& MissionEvent)
{
    This->CustomHandleMissionEvent(MissionEvent);
}

int32_t AFortMission::GetDaysRemainingBeforeOverPar()
{
    Reflection::FParams Params(StaticFunction_GetDaysRemainingBeforeOverPar());
    return Params.Call(this) ? Params.Take<int32_t>(L"ReturnValue") : -1;
}

bool AFortMission::IsUnderPar()
{
    return !bFiredParTimeEvent && GetDaysRemainingBeforeOverPar() > 0;
}

void AFortMission::HandleDeferredMissionEvent(const FFortMissionEvent& MissionEvent)
{
    HandleDeferredMissionEventOG(this, MissionEvent);

#if WITH_SERVER_CODE
    UFortMissionInfo* Info = MissionInfo;
    if (Role != ROLE_Authority || !Info || !Info->UnderParBadge || Info->ParTime <= 0 || bFiredParTimeEvent)
    {
        return;
    }
    if (MissionEvent.EventType != FName(L"DayPhaseChange", FNAME_Find) || MissionStatus != EFortMissionStatus::GetInProgress())
    {
        return;
    }
    if (GetDaysRemainingBeforeOverPar() > 0)
    {
        return;
    }

    bFiredParTimeEvent = true;
    UFortMissionLibrary::ExecuteMissionEvent(this, FName(L"MissionParTimeHit", FNAME_Find), MissionGuid, FGameplayTagContainer(), nullptr);
#endif
}

void AFortMission::HandleDeferredMissionEventHK(AFortMission* This, const FFortMissionEvent& MissionEvent)
{
    This->HandleDeferredMissionEvent(MissionEvent);
}

DEFINE_FUNCTION(AFortMission::execGetAdditionalMissionSuccessBadges)
{
    StepEventParms(TheStack, StaticFunction_GetAdditionalMissionSuccessBadges());
    P_NATIVE_BEGIN;
    *static_cast<bool*>(RESULT_PARAM) = false;
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortMission::execGetAdditionalMissionCompletionMissionPoints)
{
    StepEventParms(TheStack, StaticFunction_GetAdditionalMissionCompletionMissionPoints());
    P_NATIVE_BEGIN;
    *static_cast<int32_t*>(RESULT_PARAM) = 0;
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortMission::execBlueprintCustomHandleMissionEvent)
{
    StepEventParms(TheStack, StaticFunction_BlueprintCustomHandleMissionEvent());
}

bool AFortMission::GetMissionTimeElapsed(float& OutTimeElapsed) const
{
    if (!UFortMissionTimerComponent::FindStaticFunction_GetMissionTimerTimeElapsed())
    {
        return false;
    }
    UFortMissionTimerComponent* Timer = Member_TimerElapsedComponent.IsAvailable() ? static_cast<UFortMissionTimerComponent*>(TimerElapsedComponent) : nullptr;
    if (!Timer && UFortMissionTimerComponent::HasUpdateQuestsTimeElapsed())
    {
        for (UActorComponent* const Component : GetComponentsByClass(UFortMissionTimerComponent::StaticClass()))
        {
            UFortMissionTimerComponent* const Candidate = static_cast<UFortMissionTimerComponent*>(Component);
            if (Candidate && static_cast<bool>(Candidate->bUpdateQuestsTimeElapsed))
            {
                Timer = Candidate;
                break;
            }
        }
    }
    OutTimeElapsed = Timer ? Timer->GetMissionTimerTimeElapsed() : 0.0f;
    return Timer != nullptr;
}

void AFortMission::HookNatives()
{
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        return;
    }

    if (UFunction* Function = StaticFunction_GrantRewardsByTag())
    {
        Function->SetNativeFunc(&execGrantRewardsByTag);
        UE_LOG(LogFortMission, Log, TEXT("Hook AFortMission::GrantRewardsByTag: native"));
    }
    if (UFunction* Function = StaticFunction_GetAdditionalMissionSuccessBadges())
    {
        Function->SetNativeFunc(&execGetAdditionalMissionSuccessBadges);
        UE_LOG(LogFortMission, Log, TEXT("Hook AFortMission::GetAdditionalMissionSuccessBadges: native"));
    }
    if (UFunction* Function = StaticFunction_GetAdditionalMissionCompletionMissionPoints())
    {
        Function->SetNativeFunc(&execGetAdditionalMissionCompletionMissionPoints);
        UE_LOG(LogFortMission, Log, TEXT("Hook AFortMission::GetAdditionalMissionCompletionMissionPoints: native"));
    }
    if (UFunction* Function = StaticFunction_BlueprintCustomHandleMissionEvent())
    {
        Function->SetNativeFunc(&execBlueprintCustomHandleMissionEvent);
        UE_LOG(LogFortMission, Log, TEXT("Hook AFortMission::BlueprintCustomHandleMissionEvent: native"));
    }
}

void AFortMission::AddOrRemoveTimerTime_Implementation(float TimeToAdd)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return;
    }
    if (UFortMissionTimerComponent* Timer = TimerComponent)
    {
        Timer->AddOrRemoveTime(TimeToAdd);
    }
#endif
}

void AFortMission::AddOrRemoveTimerTimeHK(AFortMission* This, float TimeToAdd)
{
    This->AddOrRemoveTimerTime_Implementation(TimeToAdd);
}

void AFortMission::HookAddOrRemoveTimerTime()
{
    // 9.00 (CL-6337466): AddOrRemoveTimerTime_Implementation (0x1561B50, slot 0xC5) keeps the authority check and the
    // TimerComponent (+0x3D0) load, then jumps to the empty function (0x32B4B0) where it called
    // TimerComponent->AddOrRemoveTime; 8.51 (0x14BA850, +0x3E0) the same. So a Time Cheat moved the defense objective's
    // timer but not the mission's (GenMission_TieredWaves' FortMissionTimer, the wave's end on the clients' HUD).
    UFunction* Function = FindStaticFunction_AddOrRemoveTimerTime();
    if (!Function || !HasTimerComponent() || !UFortMissionTimerComponent::CanAddOrRemoveTime())
    {
        return;
    }
    const int32_t Index = Finder::ImplementationIndex(Function);
    UObject* MissionDefault = Index >= 0 ? StaticClass()->GetDefaultObject(false) : nullptr;
    void* const Original = MissionDefault ? (*reinterpret_cast<void***>(MissionDefault))[Index] : nullptr;
    const auto CallsStub = [](uintptr_t Instruction)
    {
        const uint8_t* Code = reinterpret_cast<const uint8_t*>(Instruction);
        if (Code[0] == 0xE8)
        {
            return Finder::IsStubFunction(Finder::RelativeTarget(Instruction, 1, 5));
        }
        return Code[0] == 0x0F && (Code[1] & 0xF0) == 0x80 && Finder::IsStubFunction(Finder::RelativeTarget(Instruction, 2, 6));
    };
    if (!Original || !Finder::TraceFind(reinterpret_cast<uintptr_t>(Original), 12, CallsStub))
    {
        if (Original)
        {
            UE_LOG(LogFortMission, Log, TEXT("Finder: AFortMission::AddOrRemoveTimerTime_Implementation (slot 0x%X) isn't stripped in this build"), Index);
        }
        return;
    }
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Original)
        {
            Hooks::SwapVTable(L"AFortMission::AddOrRemoveTimerTime_Implementation", VTable, Index, reinterpret_cast<void*>(&AddOrRemoveTimerTimeHK));
        }
    }
}

void AFortMission::HookVTables()
{
    if (Natives::AFortMission_ObjectiveStatusUpdatedIndex < 0)
    {
        Finder::ResolveMissionObjectivesLive();
    }
    if (Natives::AFortMission_GrantBadgeIndex < 0)
    {
        Finder::ResolveMissionBadgeLive(AFortMissionManager::EarnedBadgesArrayOffset());
    }

    // After the finders above, which read AFortMission's vtable and stop at a slot outside the game's code.
    HookAddOrRemoveTimerTime();

    if (Natives::AFortMission_CustomHandleMissionEventIndex < 0 && !Finder::ResolveMissionEventLive())
    {
        return;
    }

    const int32_t Index = Natives::AFortMission_CustomHandleMissionEventIndex;
    UObject* MissionDefault = StaticClass()->GetDefaultObject(false);
    void* const Original = MissionDefault ? (*reinterpret_cast<void***>(MissionDefault))[Index] : nullptr;
    CustomHandleMissionEventOG = reinterpret_cast<decltype(CustomHandleMissionEventOG)>(Original);
    const bool bHasDeferred = Finder::ResolveMissionParTimeLive(reinterpret_cast<uintptr_t>(Original));
    const int32_t DeferredIndex = Natives::AFortMission_HandleDeferredMissionEventIndex;
    void* const DeferredOriginal = bHasDeferred && MissionDefault ? (*reinterpret_cast<void***>(MissionDefault))[DeferredIndex] : nullptr;
    HandleDeferredMissionEventOG = reinterpret_cast<decltype(HandleDeferredMissionEventOG)>(DeferredOriginal);
    for (TObjectIterator<UClass> It; Original && It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Original)
        {
            Hooks::SwapVTable(L"AFortMission::CustomHandleMissionEvent", VTable, Index, reinterpret_cast<void*>(&CustomHandleMissionEventHK));
        }
        if (VTable && DeferredOriginal && VTable[DeferredIndex] == DeferredOriginal)
        {
            Hooks::SwapVTable(L"AFortMission::HandleDeferredMissionEvent", VTable, DeferredIndex, reinterpret_cast<void*>(&HandleDeferredMissionEventHK));
        }
    }
}

void AFortMission_RiftSpawners::HandleAISpawned(UFortAIEncounterInfo* Encounter, AFortAIPawn* SpawnedEnemy)
{
#if WITH_SERVER_CODE
    // 8.20 (CL-5625478) strips the body: execHandleAISpawned (0x18DEB60) reads its two parameters and calls the shared
    // empty function (8.30's 0x19B5750 too). The island's rollback after a Creative game (ULevelSaveBaseComponent's
    // creation set, which the volume's clear empties at PostGameReset, 0x1322260 -> 0x1012DC0: an AI pawn is killed) is
    // where the game removes what was made during the game; the volume adds its trackable actors, AI pawns among them
    // (0x100EE20), as they enter it while it is read-only (AFortVolumeManager's HandleActorEnteredVolume, 0x101E0C0), but a
    // Creative rift's creatures outlived the game on 8.20. Core's: a creature a rift spawns inside an island goes into that
    // island's creation set (a headless 8.20 server's Deimos_Fiend so registered was killed by the island's rollback,
    // MinigameExitReadOnlyForVolume, within 5 s).
    AActor* Enemy = reinterpret_cast<AActor*>(SpawnedEnemy);
    if (Role != ROLE_Authority || !Enemy)
    {
        return;
    }
    AFortVolumeManager* Manager = AFortVolumeManager::Get(this);
    AFortVolume* Volume = Manager ? Manager->GetVolumeForActor(Enemy) : nullptr;
    UFortLevelSaveComponent* LevelSave = Volume ? UFortLevelSaveComponent::GetForVolume(reinterpret_cast<AActor*>(Volume)) : nullptr;
    if (LevelSave)
    {
        LevelSave->RegisterCreationToRollback(Enemy);
    }
#endif
}

DEFINE_FUNCTION(AFortMission_RiftSpawners::execHandleAISpawned)
{
    P_GET_OBJECT(UFortAIEncounterInfo, Z_Param_Encounter);
    P_GET_OBJECT(AFortAIPawn, Z_Param_SpawnedEnemy);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMission_RiftSpawners*>(Context)->HandleAISpawned(Z_Param_Encounter, Z_Param_SpawnedEnemy);
    P_NATIVE_END;
}

void AFortMission_RiftSpawners::HookNatives()
{
#if WITH_SERVER_CODE
    // Only where the build strips it and has the island rollback's UFunction (6.20 on has the level save component; the
    // Creative rifts come with 8.00).
    UFunction* Function = StaticClass() ? FindStaticFunction_HandleAISpawned() : nullptr;
    uint8_t* NativeCall = Function ? Finder::ImplementationCall(Function) : nullptr;
    if (!NativeCall || !Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5)) || !ULevelSaveBaseComponent::HasRegisterCreationToRollback())
    {
        return;
    }
    Function->SetNativeFunc(&execHandleAISpawned);
    UE_LOG(LogFortMission, Log, TEXT("Finder: AFortMission_RiftSpawners::HandleAISpawned is stripped, restored"));
#endif
}
