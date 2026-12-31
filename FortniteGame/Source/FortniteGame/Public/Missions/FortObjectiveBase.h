#pragma once

#include "Containers/Array.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "UObject/Stack.h"

class AFortMission;
class EFortRewardType;
class FText;
class UFortBadgeItemDefinition;
class UFortMissionTimerComponent;
class UFortWorldItemDefinition;

class EFortObjectiveStatus
{
    DefineUnrealEnum(EFortObjectiveStatus, FortniteGame)
    DefineUEnumValue(Created)
    DefineUEnumValue(InProgress)
    DefineUEnumValue(Succeeded)
    DefineUEnumValue(Failed)
    DefineUEnumValue(NeutralCompletion)
    DefineUEnumValue(Max_None)
};

class AFortObjectiveBase : public AActor
{
    DefineUnrealClass(AFortObjectiveBase, FortniteGame)
    DefineUFunction(GrantRewardsByTag)
    DefineUFunction(StartPlayingObjective)
    DefineUFunction(StopObjective)
    DefineUFunction(ClearObjectiveTimer)
    DefineUFunction(OnRep_ObjectiveStatus)
    DefineUFunction(BlueprintOnStartPlaying)
    DefineUFunction(BlueprintOnActivated)
    DefineUFunction(BlueprintOnObjectiveEnd)

public:
    DefineUProperty(TArray<UFortWorldItemDefinition*>, ItemsToGiveOnObjectiveStart)
    DefineBitfieldUProperty(bStartPlayingOnMissionStart)
    DefineUProperty(EFortObjectiveStatus, ObjectiveStatus)
    DefineUProperty(FGameplayTagContainer, ObjectiveHandle)
    DefineUProperty(UFortBadgeItemDefinition*, ObjectiveRewardBadge)
    DefineUProperty(UFortMissionTimerComponent*, TimerComponent)

    static bool HasTimerComponent() { return Member_TimerComponent.IsAvailable(); }

    AFortMission* GetMission() const;
    void SetObjectiveStatus(EFortObjectiveStatus NewStatus);
    bool ActivateObjective();
    bool StartPlayingObjective();
    void StopObjective(EFortObjectiveStatus Status, const FText& Description, UObject* ExtraBadgeToGrant);
    void ClearObjectiveTimer();
    void BlueprintOnStartPlaying();
    void BlueprintOnActivated();
    void BlueprintOnObjectiveEnd(EFortObjectiveStatus Status);
    void SendObjectiveEndedEvent(EFortObjectiveStatus Status);

    // The mission's, while it runs. Core's own where the build's has lost its call (AFortMission::HookCallSites).
    void GrantRewardsByTag(FGameplayTag RewardTag, EFortRewardType RewardType);
    DECLARE_FUNCTION(execGrantRewardsByTag);

    static void HookNatives();
    static void HookVTables();

private:
    static bool ActivateObjectiveHK(AFortObjectiveBase* This);
    static bool StartPlayingObjectiveHK(AFortObjectiveBase* This);
    static void StopObjectiveHK(AFortObjectiveBase* This, EFortObjectiveStatus Status, const FText& Description, UObject* ExtraBadgeToGrant);
};
