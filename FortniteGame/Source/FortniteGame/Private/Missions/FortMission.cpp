#include "pch.h"
#include "Missions/FortMission.h"
#include "Creative/FortLevelSaveComponent.h"
#include "Creative/FortVolume.h"
#include "AI/FortAIDirector.h"
#include "AI/FortAIEncounterInfo.h"
#include "AI/FortAIEncounterSequence.h"
#include "AI/FortAIGoalManager.h"
#include "Finder.h"
#include "FortMissionTimerComponent.h"
#include "Hooks.h"
#include "Log.h"
#include "Engine/World.h"
#include "Items/FortBadgeItemDefinition.h"
#include "FortGameState.h"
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

#include <intrin.h>
#include <iterator>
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

static void StepParms(void* TheStack, FEventParms& Parms)
{
    UFunction* const Function = Parms.GetFunction();
    for (UProperty* Property = Function ? Function->GetChildProperties() : nullptr; Property; Property = Property->Next)
    {
        if ((Property->PropertyFlags & (CPF_Parm | CPF_ReturnParm)) == CPF_Parm)
        {
            P_STACK.StepCompiledIn<UProperty>(Parms.GetData() + Property->GetOffset_ForInternal());
        }
    }
    P_FINISH;
}

static void StepEventParms(void* TheStack, UFunction* Function)
{
    FEventParms Parms(Function);
    StepParms(TheStack, Parms);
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

// AFortMission's weak array of the encounters it started, unreflected (15.50 and 16.00 +0x538): Natives::AFortMission_ActiveEncounters.
static TArray<TWeakObjectPtr<UFortAIEncounterInfo>>& ActiveEncountersOf(AFortMission* Mission)
{
    return *reinterpret_cast<TArray<TWeakObjectPtr<UFortAIEncounterInfo>>*>(reinterpret_cast<uint8_t*>(Mission) + Natives::AFortMission_ActiveEncounters);
}

#if WITH_SERVER_CODE
// Epic's two static helpers of the director (15.21 0xFFFF800903D5E420 and 0xFFFF800903D5E510), which filled the start parameters.
static UFortAIEncounterInfo* StartEncounter(AFortAIDirector* AIDirector, AFortMission* Mission, UClass* EncounterTemplate, uint8_t MissionType, const FFortGeneratedEncounterProfile* Profile, const TArray<AActor*>& TargetActors,
    UFortAIAssignmentSettings* AssignmentSettings, const FEncounterEnvironmentQueryInfo& EnvironmentQueryInfo, AActor* QueryActor, const FGameplayTagContainer& InjectedTags, const FFortEncounterSettings& EncounterSettings,
    int32_t ActivationDelay, bool bUseAssignments)
{
    alignas(16) uint8_t Storage[sizeof(FFortAIEncounterStartParams)] = {};
    FFortAIEncounterStartParams& Params = *reinterpret_cast<FFortAIEncounterStartParams*>(Storage);
    // Epic passes GetMissionName's text; it is only for the log.
    const FString MissionName = Mission->GetName();
    Natives::FFortAIEncounterStartParams_Construct(&Params, &MissionName, MissionType, &TargetActors, AIDirector, bUseAssignments, reinterpret_cast<UObject*>(AssignmentSettings));
    FEncounterEnvironmentQueryInfo::StaticStruct()->CopyScriptStruct(Params.EnvironmentQueryInfo, &EnvironmentQueryInfo);
    // FEncounterEnvironmentQueryInfo's query actor, not reflected.
    *reinterpret_cast<TWeakObjectPtr<AActor>*>(Params.EnvironmentQueryInfo + 0x18) = TWeakObjectPtr<AActor>(QueryActor);
    Params.ActivationDelay = ActivationDelay;
    if (Profile)
    {
        FFortGeneratedEncounterProfile::StaticStruct()->CopyScriptStruct(Params.EncounterProfile, Profile);
    }
    FFortEncounterSettings::StaticStruct()->CopyScriptStruct(Params.EncounterSettings, &EncounterSettings);
    Params.InjectedTags = InjectedTags;
    UFortAIEncounterInfo* const Encounter = AIDirector->StartEncounter(EncounterTemplate, Params);
    Natives::FFortAIEncounterStartParams_Destruct(&Params);
    return Encounter;
}
#endif

void AFortMission::RegisterEncounter(UFortAIEncounterInfo* Encounter)
{
    static const FName HandleEncounterEnemyAISpawned(L"HandleEncounterEnemyAISpawned");
    Encounter->OnEncounterEnemySpawned.AddUnique(FScriptDelegate(this, HandleEncounterEnemyAISpawned));
    ActiveEncountersOf(this).AddUnique(TWeakObjectPtr<UFortAIEncounterInfo>(Encounter));
}

// 15.50 0x2B8F5E0. Not here: the UFortAISystem's notice of a primary mission's targets (15.50 0x1FE3950), a function 16.00 has no
// caller of.
UFortAIEncounterInfo* AFortMission::StartMissionAIEncounter(UClass* EncounterTemplate, const TArray<AActor*>& TargetActors, UFortAIAssignmentSettings* AssignmentSettings, const FEncounterEnvironmentQueryInfo& EnvironmentQueryInfo,
    AActor* QueryActor, const FGameplayTagContainer& InjectedTags, const FFortEncounterSettings& EncounterSettings, int32_t ActivationDelay)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return nullptr;
    }
    AFortAIDirector* const AIDirector = AFortAIDirector::GetCurrent(GetWorld());
    if (!AIDirector)
    {
        UE_LOG(LogFortMission, Warning, TEXT("StartMissionAIEncounter: No AI Director!"));
        return nullptr;
    }
    UFortAIEncounterInfo* const Encounter = StartEncounter(AIDirector, this, EncounterTemplate, EFortMissionType::GetMax_None(), nullptr, TargetActors, AssignmentSettings, EnvironmentQueryInfo, QueryActor, InjectedTags,
        EncounterSettings, ActivationDelay, true);
    if (Encounter)
    {
        RegisterEncounter(Encounter);
    }
    return Encounter;
#else
    return nullptr;
#endif
}

// 15.50 0x2B8F980. Not here: see StartMissionAIEncounter.
UFortAIEncounterInfo* AFortMission::StartMissionAIEncounterFromGeneratedProfile(int32_t GeneratedEncounterProfileIndex, const TArray<AActor*>& TargetActors, UFortAIAssignmentSettings* AssignmentSettings,
    const FEncounterEnvironmentQueryInfo& EnvironmentQueryInfo, AActor* QueryActor, const FGameplayTagContainer& InjectedTags, const FFortEncounterSettings& EncounterSettings, int32_t ActivationDelay, bool bUseAssignments)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return nullptr;
    }
    UWorld* const World = GetWorld();
    AFortAIDirector* const AIDirector = AFortAIDirector::GetCurrent(World);
    AFortGameStateZone* const GameState = World ? Cast<AFortGameStateZone>(World->GameState) : nullptr;
    if (!AIDirector || !GameState)
    {
        UE_LOG(LogFortMission, Warning, TEXT("StartMissionAIEncounterFromGeneratedProfile: No AI Director!"));
        return nullptr;
    }

    TStructArray<FFortGeneratedEncounterProfile>& Profiles = GeneratedMissionOptions.GeneratedEncounterProfiles;
    const bool bHasProfile = GeneratedEncounterProfileIndex >= 0 && GeneratedEncounterProfileIndex < Profiles.Num();
    if (Natives::AFortMission_RegenerateEncounterOptions && bHasProfile
        && (FMath::Abs(GameState->GameDifficulty - Profiles[GeneratedEncounterProfileIndex].EncounterDifficultyLevel) > 1.e-8f || Profiles[GeneratedEncounterProfileIndex].bShouldReselectOptionsPerInstance
            || EncounterSettings.InjectedOverrideCategories.Num() > 0))
    {
        Natives::AFortMission_RegenerateEncounterOptions(this, GeneratedEncounterProfileIndex, true, &EncounterSettings.InjectedOverrideCategories);
    }
    if (!bHasProfile || GeneratedEncounterProfileIndex >= Profiles.Num())
    {
        UE_LOG(LogFortMission, Warning, TEXT("StartMissionAIEncounterFromGeneratedProfile: Mission %s trying to start encounter with no generated encounter profile found for index %i"), *GetName(), GeneratedEncounterProfileIndex);
        return nullptr;
    }

    UClass* const EncounterClass = AIDirector->BaseEncounterClass;
    UFortMissionInfo* const Info = MissionInfo;
    UFortAIEncounterInfo* const Encounter = EncounterClass ? StartEncounter(AIDirector, this, EncounterClass, Info ? Info->MissionType : EFortMissionType::GetMax_None(), &Profiles[GeneratedEncounterProfileIndex], TargetActors,
        AssignmentSettings, EnvironmentQueryInfo, QueryActor, InjectedTags, EncounterSettings, ActivationDelay, bUseAssignments) : nullptr;
    if (Encounter)
    {
        *reinterpret_cast<TWeakObjectPtr<AFortMission>*>(reinterpret_cast<uint8_t*>(Encounter) + UFortAIEncounterInfo::AssociatedMissionOffset()) = TWeakObjectPtr<AFortMission>(this);
        RegisterEncounter(Encounter);
    }
    UE_LOG(LogFortMission, Log, TEXT("AFortMission::StartMissionAIEncounterFromGeneratedProfile: %s, profile %d, %d target(s): %s"), *GetName(), GeneratedEncounterProfileIndex, TargetActors.Num(),
        Encounter ? *Encounter->GetName() : TEXT("no encounter"));
    return Encounter;
#else
    return nullptr;
#endif
}

// 15.50 0x2B76090.
UFortAIEncounterSequence* AFortMission::CreateEncounterSequence(const FGameplayTagContainer& SequenceTags)
{
#if WITH_SERVER_CODE
    TStructArray<FFortGeneratedEncounterSequence>& Sequences = GeneratedMissionOptions.GeneratedEncounterSequences;
    for (int32_t Index = 0; Index < Sequences.Num(); ++Index)
    {
        if (SequenceTags.HasAll(Sequences[Index].EncounterSequenceTags))
        {
            return CreateEncounterSequenceByIndex(Index);
        }
    }
    UE_LOG(LogFortMission, Error, TEXT("CreateEncounterSequence: %s has no generated encounter sequence for the tags"), *GetName());
#endif
    return nullptr;
}

// 15.50 0x2B761A0.
UFortAIEncounterSequence* AFortMission::CreateEncounterSequenceByIndex(int32_t EncounterSequenceIndex)
{
#if WITH_SERVER_CODE
    TStructArray<FFortGeneratedEncounterSequence>& Sequences = GeneratedMissionOptions.GeneratedEncounterSequences;
    if (EncounterSequenceIndex < 0 || EncounterSequenceIndex >= Sequences.Num())
    {
        UE_LOG(LogFortMission, Error, TEXT("CreateEncounterSequenceByIndex: %s has no generated encounter sequence %d"), *GetName(), EncounterSequenceIndex);
        return nullptr;
    }
    AFortAIDirector* const AIDirector = AFortAIDirector::GetCurrent(GetWorld());
    return AIDirector ? AIDirector->CreateEncounterSequence(Sequences[EncounterSequenceIndex], this) : nullptr;
#else
    return nullptr;
#endif
}

// 15.50 0x2B91030; what is left of it (16.00 0x47E4134) forgets the encounter and unbinds the mission.
void AFortMission::StopMissionAIEncounter(UFortAIEncounterInfo* EncounterToStop)
{
    StopMissionAIEncounterOG(this, EncounterToStop);
#if WITH_SERVER_CODE
    AFortAIDirector* const AIDirector = Role == ROLE_Authority ? AFortAIDirector::GetCurrent(GetWorld()) : nullptr;
    if (AIDirector && EncounterToStop)
    {
        AIDirector->StopEncounter(EncounterToStop, EFortObjectiveStatus::GetMax_None(), false, true);
    }
#endif
}

// 15.50 0x2B90FF0.
void AFortMission::StopEncounterSequence(UFortAIEncounterSequence* SequenceToStop)
{
#if WITH_SERVER_CODE
    if (AFortAIDirector* const AIDirector = Role == ROLE_Authority ? AFortAIDirector::GetCurrent(GetWorld()) : nullptr)
    {
        AIDirector->StopEncounterSequence(SequenceToStop);
    }
#endif
}

void AFortMission::StopMissionAIEncounterCall(AFortMission* This, UFortAIEncounterInfo* EncounterToStop)
{
    This->StopMissionAIEncounter(EncounterToStop);
}

UFortAIEncounterSequence* AFortMission::CreateEncounterSequenceCall(AFortMission* This, const FGameplayTagContainer& SequenceTags)
{
    return This->CreateEncounterSequence(SequenceTags);
}

UFortAIEncounterSequence* AFortMission::CreateEncounterSequenceByIndexCall(AFortMission* This, int32_t EncounterSequenceIndex)
{
    return This->CreateEncounterSequenceByIndex(EncounterSequenceIndex);
}

// Where the callers keep the one target they no longer pass on: a TArray on their stack, from their rsp at the call.
static int32_t GCallerTargetActors = -1;

// The struct arguments are the caller's copies, passed by value: the callee frees them.
__declspec(noinline) UFortAIEncounterInfo* AFortMission::StartMissionAIEncounterFromGeneratedProfileCall(AFortMission* This, int32_t GeneratedEncounterProfileIndex, void*, void*, FEncounterEnvironmentQueryInfo* EnvironmentQueryInfo,
    void*, FGameplayTagContainer* InjectedTags, FFortEncounterSettings* EncounterSettings)
{
    const TArray<AActor*>& TargetActors = *reinterpret_cast<const TArray<AActor*>*>(static_cast<const uint8_t*>(_AddressOfReturnAddress()) + 8 + GCallerTargetActors);
    UFortAIEncounterInfo* const Encounter = This->StartMissionAIEncounterFromGeneratedProfile(GeneratedEncounterProfileIndex, TargetActors, nullptr, *EnvironmentQueryInfo, nullptr, *InjectedTags, *EncounterSettings, 0, true);
    FEncounterEnvironmentQueryInfo::StaticStruct()->DestroyStruct(EnvironmentQueryInfo);
    InjectedTags->~FGameplayTagContainer();
    FFortEncounterSettings::StaticStruct()->DestroyStruct(EncounterSettings);
    return Encounter;
}

template <typename T>
static const T& ParmOf(FEventParms& Parms, const wchar_t* Name)
{
    UProperty* const Property = Parms.GetFunction()->FindPropertyByName(FName(Name, FNAME_Find));
    return *reinterpret_cast<const T*>(Parms.GetData() + Property->GetOffset_ForInternal());
}

DEFINE_FUNCTION(AFortMission::execStartMissionAIEncounter)
{
    FEventParms Parms(StaticFunction_StartMissionAIEncounter());
    StepParms(TheStack, Parms);
    *static_cast<UFortAIEncounterInfo**>(RESULT_PARAM) = static_cast<AFortMission*>(Context)->StartMissionAIEncounter(ParmOf<UClass*>(Parms, L"EncounterTemplate"), ParmOf<TArray<AActor*>>(Parms, L"TargetActors"),
        ParmOf<UFortAIAssignmentSettings*>(Parms, L"AssignmentSettings"), ParmOf<FEncounterEnvironmentQueryInfo>(Parms, L"EnvironmentQueryInfo"), ParmOf<AActor*>(Parms, L"QueryActor"),
        ParmOf<FGameplayTagContainer>(Parms, L"InjectedTags"), ParmOf<FFortEncounterSettings>(Parms, L"EncounterSettings"), ParmOf<int32_t>(Parms, L"ActivationDelay"));
}

DEFINE_FUNCTION(AFortMission::execStartMissionAIEncounterFromGeneratedProfile)
{
    FEventParms Parms(StaticFunction_StartMissionAIEncounterFromGeneratedProfile());
    StepParms(TheStack, Parms);
    *static_cast<UFortAIEncounterInfo**>(RESULT_PARAM) = static_cast<AFortMission*>(Context)->StartMissionAIEncounterFromGeneratedProfile(ParmOf<int32_t>(Parms, L"GeneratedEncounterProfileIndex"),
        ParmOf<TArray<AActor*>>(Parms, L"TargetActors"), ParmOf<UFortAIAssignmentSettings*>(Parms, L"AssignmentSettings"), ParmOf<FEncounterEnvironmentQueryInfo>(Parms, L"EnvironmentQueryInfo"),
        ParmOf<AActor*>(Parms, L"QueryActor"), ParmOf<FGameplayTagContainer>(Parms, L"InjectedTags"), ParmOf<FFortEncounterSettings>(Parms, L"EncounterSettings"), ParmOf<int32_t>(Parms, L"ActivationDelay"),
        ParmOf<bool>(Parms, L"bUseAssignments"));
}

DEFINE_FUNCTION(AFortMission::execStopEncounterSequence)
{
    FEventParms Parms(StaticFunction_StopEncounterSequence());
    StepParms(TheStack, Parms);
    static_cast<AFortMission*>(Context)->StopEncounterSequence(ParmOf<UFortAIEncounterSequence*>(Parms, L"SequenceToStop"));
}

// The one function a UFunction's exec calls that has Pattern in it: the exec frees its struct parameters after the call, so the last
// call isn't always the function's.
static uintptr_t ImplementationWith(UFunction* Function, const int32_t* Pattern, size_t Length)
{
    uintptr_t Found = 0;
    int32_t Matches = 0;
    for (const auto& [Site, Target] : Function ? Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(Function->GetNativeFunc())) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        const uintptr_t End = Finder::FunctionEnd(Target);
        if (End && Target != Found && Finder::FindBytes(Target, End, Pattern, Length))
        {
            Found = Target;
            ++Matches;
        }
    }
    return Matches == 1 ? Found : 0;
}

static int32_t RedirectCalls(std::wstring_view Name, uintptr_t Target, void* Destination)
{
    int32_t Redirected = 0;
    for (const uintptr_t Site : Target ? Finder::CallsTo(Target, true) : std::vector<uintptr_t>())
    {
        Redirected += Hooks::RedirectCall(Name, reinterpret_cast<uint8_t*>(Site), Destination) ? 1 : 0;
    }
    return Redirected;
}

// 16.00 (CL-15685441) inlines AFortAIDirector::GetCurrent's null into every one of them, so no call is left to redirect: the execs
// of StartMissionAIEncounter (0x4DEB5D8) and StopEncounterSequence (0x4DEBDA8) do nothing, StartMissionAIEncounterFromGeneratedProfile
// (0x47E3584), CreateEncounterSequence (0x47CF214) and ...ByIndex (0x47CF300) give null, StopMissionAIEncounter (0x47E4134) leaves
// the director out.
void AFortMission::HookEncounters()
{
    UFunction* const Start = FindStaticFunction_StartMissionAIEncounter();
    UFunction* const StartFromProfile = FindStaticFunction_StartMissionAIEncounterFromGeneratedProfile();
    UFunction* const StopSequence = StaticFunction_StopEncounterSequence();
    // cmp byte ptr [mission+Role], 3.
    const int32_t RolePattern[] = { 0x80, -1, -1, -1, 0x00, 0x00, 0x03 };
    const uintptr_t StartBody = ImplementationWith(StartFromProfile, RolePattern, std::size(RolePattern));
    const uintptr_t StopBody = ImplementationWith(StaticFunction_StopMissionAIEncounter(), RolePattern, std::size(RolePattern));
    // add rcx, 5E8h (GeneratedMissionOptions).
    const int32_t Options = Member_GeneratedMissionOptions.IsAvailable() ? static_cast<int32_t>(Member_GeneratedMissionOptions.GetOffsetChecked()) : 0;
    const int32_t OptionsPattern[] = { 0x48, 0x81, 0xC1, Options & 0xFF, (Options >> 8) & 0xFF, 0x00, 0x00 };
    const uintptr_t CreateByIndex = ImplementationWith(FindStaticFunction_CreateEncounterSequenceByIndex(), OptionsPattern, std::size(OptionsPattern));
    const uintptr_t CreateByTags = ImplementationWith(FindStaticFunction_CreateEncounterSequence(), OptionsPattern, std::size(OptionsPattern));

    // lea rdi, [rbx+538h] (0x47E4134's list of encounters), the first member it takes.
    const int32_t EncountersPattern[] = { 0x48, 0x8D, 0xBB, -1, -1, 0x00, 0x00 };
    const uintptr_t Encounters = StopBody ? Finder::FindBytes(StopBody, Finder::FunctionEnd(StopBody), EncountersPattern, std::size(EncountersPattern)) : 0;

    if (!Start || !StartFromProfile || !StopSequence || !StartBody || !Encounters || !CreateByIndex || !CreateByTags || !Member_GeneratedMissionOptions.IsAvailable() || !FFortGeneratedDifficultyOptions::HasGeneratedEncounters()
        || !UFortAIEncounterInfo::HasOnEncounterEnemySpawned() || UFortAIEncounterInfo::AssociatedMissionOffset() <= 0 || !AFortAIDirector::ResolveStartEncounter())
    {
        UE_LOG(LogFortMission, Error, TEXT("Finder: the mission encounters' functions aren't all found (start %d, stop %d, encounters %d, sequences %d and %d), Save the World's mission encounters don't start"),
            StartBody != 0, StopBody != 0, Encounters != 0, CreateByIndex != 0, CreateByTags != 0);
        return;
    }
    Natives::AFortMission_ActiveEncounters = *reinterpret_cast<const int32_t*>(Encounters + 3);

    // mov r8d, r13d; lea r9, [rax+808h]; call; mov rdx, rax; mov rcx, r14; call (0x47E4B09 in 0x47E49F0): picks a profile's options again.
    const int32_t RegeneratePattern[] = { 0x45, 0x8B, 0xC5, 0x4C, 0x8D, 0x88, -1, -1, 0x00, 0x00, 0xE8, -1, -1, -1, -1, 0x48, 0x8B, 0xD0, 0x49, 0x8B, 0xCE, 0xE8 };
    const uintptr_t Regenerate = Finder::FindBytes(Finder::TextBegin(), Finder::TextEnd(), RegeneratePattern, std::size(RegeneratePattern));
    if (Regenerate && !Finder::FindBytes(Regenerate + 1, Finder::TextEnd(), RegeneratePattern, std::size(RegeneratePattern)))
    {
        Natives::AFortMission_RegenerateEncounterOptions = reinterpret_cast<decltype(Natives::AFortMission_RegenerateEncounterOptions)>(Finder::FunctionStart(Regenerate));
    }
    else
    {
        UE_LOG(LogFortMission, Warning, TEXT("Finder: the mission encounters' options aren't picked again for another difficulty (function not found)"));
    }

    UFortAIEncounterSequence::HookCallSites(StartBody);
    StopMissionAIEncounterOG = reinterpret_cast<decltype(StopMissionAIEncounterOG)>(StopBody);
    RedirectCalls(L"AFortMission::StopMissionAIEncounter", StopBody, reinterpret_cast<void*>(&StopMissionAIEncounterCall));
    RedirectCalls(L"AFortMission::CreateEncounterSequenceByIndex", CreateByIndex, reinterpret_cast<void*>(&CreateEncounterSequenceByIndexCall));
    RedirectCalls(L"AFortMission::CreateEncounterSequence", CreateByTags, reinterpret_cast<void*>(&CreateEncounterSequenceCall));

    // The C++ callers (0x47E2350, AFortMission_ActiveThreat 0x47E2C08, AFortMission_RiftSpawners 0x47E2E10) still build their array of one
    // target: mov dword or qword ptr [rsp+58h], 1, its Num.
    for (const uintptr_t Site : Finder::CallsTo(StartBody, false))
    {
        const uintptr_t Function = Site - reinterpret_cast<uintptr_t>(StartFromProfile->GetNativeFunc()) < 0x1000 ? 0 : Finder::FunctionStart(Site);
        const int32_t NumPattern[] = { 0xC7, 0x44, 0x24, -1, 0x01, 0x00, 0x00, 0x00 };
        const uintptr_t Num = Function ? Finder::FindBytes(Function, Site, NumPattern, std::size(NumPattern)) : 0;
        const int32_t Offset = Num ? *reinterpret_cast<const uint8_t*>(Num + 3) - 8 : -1;
        if (Offset > 0 && (GCallerTargetActors < 0 || GCallerTargetActors == Offset))
        {
            GCallerTargetActors = Offset;
            Hooks::RedirectCall(L"AFortMission::StartMissionAIEncounterFromGeneratedProfile", reinterpret_cast<uint8_t*>(Site), reinterpret_cast<void*>(&StartMissionAIEncounterFromGeneratedProfileCall));
        }
    }

    Start->SetNativeFunc(&execStartMissionAIEncounter);
    StartFromProfile->SetNativeFunc(&execStartMissionAIEncounterFromGeneratedProfile);
    StopSequence->SetNativeFunc(&execStopEncounterSequence);
    UE_LOG(LogFortMission, Log, TEXT("Finder: the mission encounters are stripped, restored: start +0x%llX, stop +0x%llX, sequences +0x%llX and +0x%llX, options picked again by +0x%llX, encounters +0x%llX, callers' targets +0x%X"),
        StartBody - Finder::ImageBase(), StopBody - Finder::ImageBase(), CreateByTags - Finder::ImageBase(), CreateByIndex - Finder::ImageBase(),
        Natives::AFortMission_RegenerateEncounterOptions ? reinterpret_cast<uintptr_t>(Natives::AFortMission_RegenerateEncounterOptions) - Finder::ImageBase() : 0, static_cast<uint64_t>(Natives::AFortMission_ActiveEncounters),
        GCallerTargetActors);
}

void AFortMission::HookCallSites()
{
    const bool bInlined = Finder::HasColdPieces() && !Finder::NullGetCurrentCall(StaticFunction_StopEncounterSequence());
    if (bInlined)
    {
        HookEncounters();
    }
    for (UFunction* Function : { StaticFunction_StopMissionAIEncounter(), StaticFunction_StopEncounterSequence() })
    {
        if (bInlined)
        {
            break;
        }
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
    else if (Finder::HasColdPieces() && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        // 16.00 (CL-15685441): the exec (0x4E03A64) holds the inlined body up to the mission's class check; the call after it is gone.
        AFortObjectiveBase::HookNatives();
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
    if (InitializeCall && Finder::HasColdPieces())
    {
        // 16.00 (CL-15685441): the exec (0x4DEB4C8, no other UFunction's) has the stripped body inlined. What it calls after its
        // parameters (0x4DEB5B6) is the free of the result's old array.
        Natives::AFortMission_InitializeActorsForMission = reinterpret_cast<decltype(Natives::AFortMission_InitializeActorsForMission)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(InitializeCall), 1, 5));
        StaticFunction_SpawnAtPlacementActorsAsArray()->SetNativeFunc(&execSpawnAtPlacementActorsAsArray);
        UE_LOG(LogFortMission, Log, TEXT("Finder: AFortMission::InitializeActorsForMission +0x%llX, SpawnAtPlacementActorsAsArray: native"),
            reinterpret_cast<uintptr_t>(Natives::AFortMission_InitializeActorsForMission) - Finder::ImageBase());
    }
    else if (InitializeCall && SpawnCall)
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

DEFINE_FUNCTION(AFortMission::execSpawnAtPlacementActorsAsArray)
{
    P_GET_OBJECT(AFortMission, Z_Param_Mission);
    P_GET_UBOOL_REF(Z_Param_Out_bSucceeded);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<TArray<AActor*>*>(RESULT_PARAM)->~TArray();
    SpawnAtPlacementActorsAsArrayCall(static_cast<TArray<AActor*>*>(RESULT_PARAM), Z_Param_Mission, &Z_Param_Out_bSucceeded);
    P_NATIVE_END;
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
    AFortMissionManager* MissionManager = Role == ROLE_Authority && Badge ? AFortMissionManager::GetCurrent(GetWorld()) : nullptr;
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
    for (FConstPlayerControllerIterator Iterator = World->GetPlayerControllerIterator(); Iterator; ++Iterator)
    {
        AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Iterator->Get()));
        if (PlayerController)
        {
            MissionManager->SyncMissionRewardItems(PlayerController);
            ++NumPlayers;
        }
    }
    UE_LOG(LogFortMission, Log, TEXT("AFortMission::GrantBadge: %s %s (%s, %d MP) to %d player(s), announced"), *GetName(), *Badge->GetName(), *RewardType.ToString(), Badge->GetMissionPoints(), NumPlayers);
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

// 15.50's (0x2B73980), 16.00's is inlined into its exec (0x4DE8258) and has lost its call.
void AFortMission::ApplyTieredModifierSet(const TStructArray<FTieredModifierSetData>& ModifierSetData, int32_t Tier, int32_t WaveNum, bool bDeferTemporaryModifiers, TArray<FActiveGameplayModifierHandle>& OutAppliedModifiers)
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    AFortGameStateZone* const GameStateZone = World && ModifierSetData.Num() > 0 ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (GameStateZone)
    {
        const ptrdiff_t RandomList = Finder::MissionModifiersRRVOffset();
        GameStateZone->ApplyWaveBasedModifiers(ModifierSetData, Tier, WaveNum, bDeferTemporaryModifiers, RandomList > 0 ? reinterpret_cast<FFortBuildingRandomList*>(reinterpret_cast<uint8_t*>(this) + RandomList) : nullptr, OutAppliedModifiers);
    }
#endif
}

DEFINE_FUNCTION(AFortMission::execApplyTieredModifierSet)
{
    TStructArray<FTieredModifierSetData> Z_Param_ModifierSetDataTemp{};
    const TStructArray<FTieredModifierSetData>& Z_Param_Out_ModifierSetData = P_STACK.StepCompiledInRef<UArrayProperty, TStructArray<FTieredModifierSetData>>(&Z_Param_ModifierSetDataTemp);
    P_GET_PROPERTY(UIntProperty, Z_Param_Tier);
    P_GET_PROPERTY(UIntProperty, Z_Param_WaveNum);
    P_GET_UBOOL(Z_Param_bDeferTemporaryModifiers);
    TArray<FActiveGameplayModifierHandle> Z_Param_OutAppliedModifiersTemp;
    TArray<FActiveGameplayModifierHandle>& Z_Param_Out_OutAppliedModifiers = P_STACK.StepCompiledInRef<UArrayProperty, TArray<FActiveGameplayModifierHandle>>(&Z_Param_OutAppliedModifiersTemp);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMission*>(Context)->ApplyTieredModifierSet(Z_Param_Out_ModifierSetData, Z_Param_Tier, Z_Param_WaveNum, Z_Param_bDeferTemporaryModifiers, Z_Param_Out_OutAppliedModifiers);
    P_NATIVE_END;
    Z_Param_ModifierSetDataTemp.Empty();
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

// Core's name: the encounter's assignment of the identifier.
UFortAIAssignment* AFortMission::FindEncounterAssignment(FFortAIAssignmentIdentifier& AssignmentIdentifier, UFortAIEncounterInfo* Encounter)
{
    AssignmentIdentifier.AssignmentType = EAssignmentType::GetEncounter();
    AFortAIGoalManager* const GoalManager = Encounter ? AFortAIGoalManager::GetCurrent(Encounter) : nullptr;
    return GoalManager ? static_cast<UFortAIAssignment*>(GoalManager->FindAssignment(AssignmentIdentifier, Encounter)) : nullptr;
}

EAssignmentCreationResult AFortMission::CreateEncounterAssignment(const FGameplayTagContainer& AssignmentTags, UFortAIEncounterInfo* Encounter, UFortAIAssignmentSettings* AssignmentSettings, UClass* GoalProvider,
    FFortAIAssignmentIdentifier& AssignmentIdentifier)
{
    EAssignmentCreationResult Result = EAssignmentCreationResult::GetAssignmentNotFoundOrCreated();
#if WITH_SERVER_CODE
    AssignmentIdentifier.AssignmentType = EAssignmentType::GetEncounter();
    FGameplayTagContainer& IdentifierTags = AssignmentIdentifier.AssignmentGameplayTags;
    IdentifierTags = AssignmentTags;
    AssignmentIdentifier.AssignmentTeam = EFortTeam::GetMonster();
    if (AFortAIGoalManager* const GoalManager = Encounter ? AFortAIGoalManager::GetCurrent(Encounter) : nullptr)
    {
        GoalManager->FindOrCreateAssignment(AssignmentIdentifier, Encounter, AssignmentSettings, GoalProvider, Result);
    }
#endif
    return Result;
}

void AFortMission::AddGoalToEncounterAssignment(FFortAIAssignmentIdentifier& AssignmentIdentifier, UFortAIEncounterInfo* Encounter, const FFortAIGoalInfo& GoalInfo)
{
#if WITH_SERVER_CODE
    if (UFortAIAssignment* const Assignment = FindEncounterAssignment(AssignmentIdentifier, Encounter))
    {
        Assignment->AddGoal(GoalInfo);
    }
#endif
}

void AFortMission::AddGoalsToEncounterAssignment(FFortAIAssignmentIdentifier& AssignmentIdentifier, UFortAIEncounterInfo* Encounter, const TStructArray<FFortAIGoalInfo>& GoalInfos)
{
#if WITH_SERVER_CODE
    UFortAIAssignment* const Assignment = FindEncounterAssignment(AssignmentIdentifier, Encounter);
    for (int32_t Index = 0; Assignment && Index < GoalInfos.Num(); ++Index)
    {
        Assignment->AddGoal(GoalInfos[Index]);
    }
#endif
}

void AFortMission::RemoveGoalFromEncounterAssignment(FFortAIAssignmentIdentifier& AssignmentIdentifier, UFortAIEncounterInfo* Encounter, const FFortAIGoalInfo& GoalInfo)
{
#if WITH_SERVER_CODE
    if (UFortAIAssignment* const Assignment = FindEncounterAssignment(AssignmentIdentifier, Encounter))
    {
        Assignment->RemoveGoal(GoalInfo);
    }
#endif
}

void AFortMission::RemoveGoalsFromEncounterAssignment(FFortAIAssignmentIdentifier& AssignmentIdentifier, UFortAIEncounterInfo* Encounter, const TStructArray<FFortAIGoalInfo>& GoalInfos)
{
#if WITH_SERVER_CODE
    UFortAIAssignment* const Assignment = FindEncounterAssignment(AssignmentIdentifier, Encounter);
    for (int32_t Index = 0; Assignment && Index < GoalInfos.Num(); ++Index)
    {
        Assignment->RemoveGoal(GoalInfos[Index]);
    }
#endif
}

void AFortMission::FindGoalLocationsForEncounterAssignment(const FFortAIAssignmentIdentifier& AssignmentIdentifier, UFortAIEncounterInfo* Encounter, TArray<FVector>& OutGoalLocations)
{
#if WITH_SERVER_CODE
    AFortAIGoalManager* const GoalManager = Encounter ? AFortAIGoalManager::GetCurrent(Encounter) : nullptr;
    if (UFortAIAssignment* const Assignment = GoalManager ? static_cast<UFortAIAssignment*>(GoalManager->FindAssignment(AssignmentIdentifier, Encounter)) : nullptr)
    {
        Assignment->GetGoalLocations(OutGoalLocations);
    }
#endif
}

template <typename T>
static T& SteppedParm(Reflection::FParams& Params, const wchar_t* Name)
{
    return *static_cast<T*>(Params.GetSteppedAddress(Name));
}

DEFINE_FUNCTION(AFortMission::execCreateEncounterAssignment)
{
    Reflection::FParams Params(StaticFunction_CreateEncounterAssignment(), true);
    Params.Step(TheStack);
    *static_cast<uint8_t*>(Z_Param__Result) = static_cast<AFortMission*>(Context)->CreateEncounterAssignment(SteppedParm<FGameplayTagContainer>(Params, L"AssignmentTags"), SteppedParm<UFortAIEncounterInfo*>(Params, L"Encounter"),
        SteppedParm<UFortAIAssignmentSettings*>(Params, L"AssignmentSettings"), SteppedParm<UClass*>(Params, L"GoalProvider"), SteppedParm<FFortAIAssignmentIdentifier>(Params, L"AssignmentIdentifier"));
}

DEFINE_FUNCTION(AFortMission::execAddGoalToEncounterAssignment)
{
    Reflection::FParams Params(StaticFunction_AddGoalToEncounterAssignment(), true);
    Params.Step(TheStack);
    static_cast<AFortMission*>(Context)->AddGoalToEncounterAssignment(SteppedParm<FFortAIAssignmentIdentifier>(Params, L"AssignmentIdentifier"), SteppedParm<UFortAIEncounterInfo*>(Params, L"Encounter"), SteppedParm<FFortAIGoalInfo>(Params, L"GoalInfo"));
}

DEFINE_FUNCTION(AFortMission::execAddGoalsToEncounterAssignment)
{
    Reflection::FParams Params(StaticFunction_AddGoalsToEncounterAssignment(), true);
    Params.Step(TheStack);
    static_cast<AFortMission*>(Context)->AddGoalsToEncounterAssignment(SteppedParm<FFortAIAssignmentIdentifier>(Params, L"AssignmentIdentifier"), SteppedParm<UFortAIEncounterInfo*>(Params, L"Encounter"), SteppedParm<TStructArray<FFortAIGoalInfo>>(Params, L"GoalInfos"));
}

DEFINE_FUNCTION(AFortMission::execRemoveGoalFromEncounterAssignment)
{
    Reflection::FParams Params(StaticFunction_RemoveGoalFromEncounterAssignment(), true);
    Params.Step(TheStack);
    static_cast<AFortMission*>(Context)->RemoveGoalFromEncounterAssignment(SteppedParm<FFortAIAssignmentIdentifier>(Params, L"AssignmentIdentifier"), SteppedParm<UFortAIEncounterInfo*>(Params, L"Encounter"), SteppedParm<FFortAIGoalInfo>(Params, L"GoalInfo"));
}

DEFINE_FUNCTION(AFortMission::execRemoveGoalsFromEncounterAssignment)
{
    Reflection::FParams Params(StaticFunction_RemoveGoalsFromEncounterAssignment(), true);
    Params.Step(TheStack);
    static_cast<AFortMission*>(Context)->RemoveGoalsFromEncounterAssignment(SteppedParm<FFortAIAssignmentIdentifier>(Params, L"AssignmentIdentifier"), SteppedParm<UFortAIEncounterInfo*>(Params, L"Encounter"), SteppedParm<TStructArray<FFortAIGoalInfo>>(Params, L"GoalInfos"));
}

DEFINE_FUNCTION(AFortMission::execFindGoalLocationsForEncounterAssignment)
{
    Reflection::FParams Params(StaticFunction_FindGoalLocationsForEncounterAssignment(), true);
    Params.Step(TheStack);
    static_cast<AFortMission*>(Context)->FindGoalLocationsForEncounterAssignment(SteppedParm<FFortAIAssignmentIdentifier>(Params, L"AssignmentIdentifier"), SteppedParm<UFortAIEncounterInfo*>(Params, L"Encounter"), SteppedParm<TArray<FVector>>(Params, L"OutGoalLocations"));
}

void AFortMission::HookEncounterAssignmentNatives()
{
#if WITH_SERVER_CODE
    // 16.00 (CL-15685441): each only gets the encounter's world where the goal manager was asked. AddGoalTo... and
    // RemoveGoalFrom... share one exec (0x4DE7B00), their plurals another (0x4DE7DDC).
    if (AFortAIGoalManager::IsFolded() && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        const auto SetNative = [](UFunction* Function, FNativeFuncPtr Native)
        {
            if (Function)
            {
                Function->SetNativeFunc(Native);
                UE_LOG(LogFortMission, Log, TEXT("Hook AFortMission::%s: native"), *Function->GetName());
            }
        };
        SetNative(FindStaticFunction_CreateEncounterAssignment(), &execCreateEncounterAssignment);
        SetNative(FindStaticFunction_AddGoalToEncounterAssignment(), &execAddGoalToEncounterAssignment);
        SetNative(FindStaticFunction_AddGoalsToEncounterAssignment(), &execAddGoalsToEncounterAssignment);
        SetNative(FindStaticFunction_RemoveGoalFromEncounterAssignment(), &execRemoveGoalFromEncounterAssignment);
        SetNative(FindStaticFunction_RemoveGoalsFromEncounterAssignment(), &execRemoveGoalsFromEncounterAssignment);
        SetNative(FindStaticFunction_FindGoalLocationsForEncounterAssignment(), &execFindGoalLocationsForEncounterAssignment);
    }
#endif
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
    // 16.00 (CL-15685441): the slot (0xCD) holds the shared empty function itself.
    const bool bEmpty = Original && Original == Natives::SharedEmptyFunction && Finder::HasColdPieces();
    if (!Original || (!bEmpty && !Finder::TraceFind(reinterpret_cast<uintptr_t>(Original), 12, CallsStub)))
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
    if ((!Finder::ExecHasNoBody(Function) && (!NativeCall || !Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5)))) || !ULevelSaveBaseComponent::HasRegisterCreationToRollback())
    {
        return;
    }
    Function->SetNativeFunc(&execHandleAISpawned);
    UE_LOG(LogFortMission, Log, TEXT("Finder: AFortMission_RiftSpawners::HandleAISpawned is stripped, restored"));
#endif
}
