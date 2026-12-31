#pragma once

#include "AI/FortAIDirector.h"
#include "AI/FortAIEncounterInfo.h"
#include "Containers/Array.h"
#include "GameplayTagContainer.h"
#include "Missions/FortMissionInfo.h"
#include "UObject/Object.h"

class AActor;
class AFortMission;
class UFortAIAssignmentSettings;

// Encounters a mission starts one after the other, from the encounter profiles it generated.
class UFortAIEncounterSequence : public UObject
{
    DefineUnrealClass(UFortAIEncounterSequence, FortniteGame)
    DefineUFunction(StopCurrentEncounter)
    DefineUFunction(StartCurrentEncounterWithSavedData)

public:
    DefineUStructProperty(FFortGeneratedEncounterSequence, GeneratedEncounterSequence)
    DefineUProperty(int32_t, CurrentEncounterIndexInSequence)
    DefineUProperty(UFortAIEncounterInfo*, CurrentEncounter)
    DefineUProperty(AFortAIDirector*, AssociatedAIDirector)
    DefineUProperty(AFortMission*, AssociatedMission)
    DefineUProperty(TArray<AActor*>, TargetActors)
    DefineUProperty(UFortAIAssignmentSettings*, AssignmentSettings)
    DefineUStructProperty(FEncounterEnvironmentQueryInfo, OverrideEnvironmentQueryInfo)
    DefineUProperty(AActor*, OptionalQueryActor)
    DefineUProperty(FGameplayTagContainer, InjectedTags)
    DefineUStructProperty(FFortEncounterSettings, EncounterSettings)

    static bool HasMembers();

    void Initialize(const FFortGeneratedEncounterSequence& InGeneratedEncounterSequence, AFortMission* InAssociatedMission, AFortAIDirector* InAssociatedAIDirector);
    void StopCurrentEncounter();
    // Starts the mission's encounter of the current index; an EFortEncounterSequenceResult. Core's name.
    uint8_t StartEncounterAtCurrentIndex();

    static void HookCallSites(uintptr_t StartFromGeneratedProfile);
};
