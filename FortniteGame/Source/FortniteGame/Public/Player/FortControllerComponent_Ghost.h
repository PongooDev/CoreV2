#pragma once

#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

class AFortPlayerController;
class AFortPlayerPawn;
class UClass;
class UFortGadgetItemDefinition;
struct FAbilityEndedData;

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
    DefineUFunction(HandleAbilityEnded)

public:
    DefineUProperty(UFortGadgetItemDefinition*, ItemProvidingGhostMode)
    DefineUProperty(FGameplayTagContainer, GhostModeTags)
    DefineUProperty(FGameplayTagContainer, AbilitiesToBlockWhenGhosted)
    DefineBitfieldUProperty(bBecomeAIIgnoredWhenGhosted)
    DefineBitfieldUProperty(bBecomeInvulnerableWhenGhosted)
    DefineBitfieldUProperty(bSetHealthAndShieldsToZeroWhenGhosted)
    DefineUProperty(UClass*, DBNOToGhostReviveGameplayEffect)

    void StartGhostMode();
    void EndGhostMode();
    void ReviveAndBecomeGhosted();
    DECLARE_FUNCTION(execStartGhostMode);
    DECLARE_FUNCTION(execEndGhostMode);
    DECLARE_FUNCTION(execReviveAndBecomeGhosted);

    // Whether Goal is the pawn of a ghost whose component has bBecomeAIIgnoredWhenGhosted: no enemy's goal.
    static bool IsIgnoredByAI(UObject* Goal);

    static void HookNatives();

private:
    AFortPlayerController* GetPlayerController() const;
    bool IsInGhostMode(AFortPlayerController* PlayerController) const;
    void AddGhostModeTags(AFortPlayerPawn* Pawn, int32_t Count) const;
    // AbilitiesToBlockWhenGhosted on the pawn's ability system, through its own BP_BlockAbilitiesWithTags and
    // BP_UnBlockAbilitiesWithTags.
    void BlockAbilities(AFortPlayerPawn* Pawn, bool bBlock) const;
    // An ability that ends takes the invulnerability with it (the one that had the player down): the build's
    // HandleAbilityEnded (11.20 CL-10297577 0x16832D0) puts it back, bound to the controller's delegate of every ability's
    // end (+0x1090) by the stripped StartGhostMode. Core binds its own.
    void OnAbilityEnded(const FAbilityEndedData& AbilityData);
    static inline ptrdiff_t AbilityEndedDelegateOffset = -1;
    static inline TArray<FWeakObjectPtr> GhostsIgnoredByAI;
    static void ReviveAndBecomeGhostedCall(UFortControllerComponent_Ghost* This);
};
