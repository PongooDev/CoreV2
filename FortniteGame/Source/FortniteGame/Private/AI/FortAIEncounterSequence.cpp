#include "pch.h"
#include "AI/FortAIEncounterSequence.h"
#include "AI/FortAIDirector.h"
#include "AI/FortAIEncounterInfo.h"
#include "Finder.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Missions/FortMission.h"
#include "Missions/FortMissionInfo.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortAIEncounterSequence, Log, All);

bool UFortAIEncounterSequence::HasMembers()
{
    return Member_GeneratedEncounterSequence.IsAvailable() && Member_CurrentEncounterIndexInSequence.IsAvailable() && Member_CurrentEncounter.IsAvailable() && Member_AssociatedAIDirector.IsAvailable()
        && Member_AssociatedMission.IsAvailable() && Member_TargetActors.IsAvailable() && Member_AssignmentSettings.IsAvailable() && Member_OverrideEnvironmentQueryInfo.IsAvailable()
        && Member_OptionalQueryActor.IsAvailable() && Member_InjectedTags.IsAvailable() && Member_EncounterSettings.IsAvailable();
}

// 15.50 0x1FDF490.
void UFortAIEncounterSequence::Initialize(const FFortGeneratedEncounterSequence& InGeneratedEncounterSequence, AFortMission* InAssociatedMission, AFortAIDirector* InAssociatedAIDirector)
{
    FFortGeneratedEncounterSequence::StaticStruct()->CopyScriptStruct(&GeneratedEncounterSequence, &InGeneratedEncounterSequence);
    AssociatedAIDirector = InAssociatedAIDirector;
    AssociatedMission = InAssociatedMission;
}

void UFortAIEncounterSequence::StopCurrentEncounter()
{
    Reflection::FParams Params(StaticFunction_StopCurrentEncounter(), true);
    Params.Call(this);
}

// 16.00 0x4059B80, 15.50 0x1FE0933: 0 when the mission was asked, 2 when there is nothing to start.
uint8_t UFortAIEncounterSequence::StartEncounterAtCurrentIndex()
{
#if WITH_SERVER_CODE
    AFortMission* const Mission = AssociatedMission;
    const int32_t Index = CurrentEncounterIndexInSequence;
    if (!Mission || Index < 0 || Index >= GeneratedEncounterSequence.NumEncountersInSequence)
    {
        return 2;
    }
    // The activation delay of StartCurrentEncounter is no longer passed on in this build.
    CurrentEncounter = Mission->StartMissionAIEncounterFromGeneratedProfile(GeneratedEncounterSequence.StartingGeneratedEncounterProfileIndex + Index, TargetActors, AssignmentSettings,
        OverrideEnvironmentQueryInfo, OptionalQueryActor, InjectedTags, EncounterSettings, 0, true);
    return 0;
#else
    return 2;
#endif
}

static uint8_t StartEncounterAtCurrentIndexCall(UFortAIEncounterSequence* This)
{
    return This->StartEncounterAtCurrentIndex();
}

// StartCurrentEncounterWithSavedData's body (16.00 0x4066274) starts the encounter in one function (0x4059B80, two calls),
// whose call of the mission's emptied start no longer passes the targets.
void UFortAIEncounterSequence::HookCallSites(uintptr_t StartFromGeneratedProfile)
{
    UFunction* const Function = StaticFunction_StartCurrentEncounterWithSavedData();
    int32_t Hooked = 0;
    for (const auto& [ExecSite, Implementation] : Function && HasMembers() ? Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(Function->GetNativeFunc())) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        for (const auto& [Site, Target] : Finder::DecodedDirectCalls(Implementation))
        {
            bool bStarts = false;
            for (const auto& [Inner, Callee] : Finder::DecodedDirectCalls(Target))
            {
                bStarts = bStarts || Callee == StartFromGeneratedProfile;
            }
            if (bStarts && Hooks::RedirectCall(L"UFortAIEncounterSequence's start of an encounter", reinterpret_cast<uint8_t*>(Site), reinterpret_cast<void*>(&StartEncounterAtCurrentIndexCall)))
            {
                ++Hooked;
            }
        }
    }
    if (Hooked == 0)
    {
        UE_LOG(LogFortAIEncounterSequence, Error, TEXT("Finder: UFortAIEncounterSequence's start of an encounter not found, encounter sequences don't start"));
    }
}
