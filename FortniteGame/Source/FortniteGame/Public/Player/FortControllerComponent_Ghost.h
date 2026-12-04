#pragma once

#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class AFortPlayerController;
class AFortPlayerPawn;
class UClass;
class UFortGadgetItemDefinition;

// A player who goes down becomes a ghost instead (11.00+): the component the dungeons' mission (Mission_Starlight,
// ControllerComponent_GhostDBNO_Starlight) adds to each player's controller. The ghost walks on, harmless and unharmed, until
// a revive totem (BP_Starlight_ReviveTotem) ends it. The controller keeps the ghost mode itself
// (AFortPlayerControllerGameplay::StartGhostMode and EndGhostMode, whole in every build).
class UFortControllerComponent_Ghost : public UActorComponent
{
    DefineUnrealClass(UFortControllerComponent_Ghost, FortniteGame)
    DefineUFunction(StartGhostMode)
    DefineUFunction(EndGhostMode)
    DefineUFunction(ReviveAndBecomeGhosted)
    DefineUFunction(OnPawnDBNOStateChange)

public:
    DefineUProperty(UFortGadgetItemDefinition*, ItemProvidingGhostMode)
    DefineUProperty(FGameplayTagContainer, GhostModeTags)
    DefineBitfieldUProperty(bBecomeInvulnerableWhenGhosted)
    DefineBitfieldUProperty(bSetHealthAndShieldsToZeroWhenGhosted)
    DefineUProperty(UClass*, DBNOToGhostReviveGameplayEffect)

    void StartGhostMode();
    void EndGhostMode();
    void ReviveAndBecomeGhosted();
    DECLARE_FUNCTION(execStartGhostMode);
    DECLARE_FUNCTION(execEndGhostMode);
    DECLARE_FUNCTION(execReviveAndBecomeGhosted);

    static void HookNatives();

private:
    AFortPlayerController* GetPlayerController() const;
    bool IsInGhostMode(AFortPlayerController* PlayerController) const;
    void AddGhostModeTags(AFortPlayerPawn* Pawn, int32_t Count) const;
    static void ReviveAndBecomeGhostedCall(UFortControllerComponent_Ghost* This);
};
