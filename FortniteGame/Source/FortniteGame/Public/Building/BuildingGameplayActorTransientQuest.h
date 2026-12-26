#pragma once

#include "Building/BuildingGameplayActor.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "UObject/Stack.h"

class AFortPlayerStateAthena;

// A bounty board (BP_BountyBoard, from 15.00).
class ABuildingGameplayActorTransientQuest : public ABuildingGameplayActor
{
    DefineUnrealClass(ABuildingGameplayActorTransientQuest, FortniteGame)
    DefineUFunction(StartUpdatingInteractionText)
    DefineUFunction(StopUpdatingInteractionText)
    DefineUFunction(MulticastSetInteractionText)
    DefineUFunction(OnBountyStarted)

public:
    DefineUProperty(TArray<AActor*>, PawnsInTriggerVolume)
    DefineUProperty(FGameplayTagQuery, TargetFilter)
    DefineUStructProperty(FScalableFloat, ChanceToBeHuman)
    DefineUProperty(float, InteractionTextRefreshRate)

    // The Blueprint calls these on the server as an actor comes near and goes. Empty in the build.
    void StartUpdatingInteractionText(const AActor* TriggeredActor);
    void StopUpdatingInteractionText(const AActor* TriggeredActor);
    // Tells the players near whether there is a bounty for them.
    void ServerUpdateInteractionText();
    // The Blueprint's: the board is empty for these players from now on.
    void OnBountyStarted(const TArray<AFortPlayerStateAthena*>& HunterPlayerStates);

    static void HookNatives();

private:
    void QueueInteractionTextUpdate();
    void MulticastSetInteractionText(AActor* PawnInTriggerVolume, bool bBountyAvailable, bool bBountyInProgress);

    DECLARE_FUNCTION(execStartUpdatingInteractionText);
    DECLARE_FUNCTION(execStopUpdatingInteractionText);
};
