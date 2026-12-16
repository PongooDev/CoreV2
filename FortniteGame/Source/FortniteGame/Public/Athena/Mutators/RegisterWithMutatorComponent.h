#pragma once

#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/Stack.h"

// An actor component that registers its owner with the playlist's mutators once they are all in (from 12.21): 12.50's
// Operation: Payload route splines (BP_UraniumPayloadSplineActor) and POI cameras (UraniumPOICamera) carry one, tagged
// with their POI and Athena.LTM.Uranium.Spline or .POICamera.
//
// The build keeps its data and the mutators' side (IRegisterWithMutatorComponentManager::RegisterComponentWithMutator,
// AFortAthenaMutator_Uranium's 12.50 0x1B03830). Its server half is stripped: BeginPlay (12.50 slot 0x64) is only a thunk
// to UActorComponent's (0x69A660), and HandleAllGameplayModifiersRegistered's exec is the shared empty one (0x752DE0).
class URegisterWithMutatorComponent : public UActorComponent
{
    DefineUnrealClass(URegisterWithMutatorComponent, FortniteGame)
    DefineUFunction(HandleAllGameplayModifiersRegistered)

public:
    DefineUProperty(FGameplayTagContainer, GameplayTags)

    void BeginPlay();
    void HandleAllGameplayModifiersRegistered();

    static void HookVTables();

private:
    DECLARE_FUNCTION(execHandleAllGameplayModifiersRegistered);
    static void BeginPlayHK(URegisterWithMutatorComponent* This);
    bool& GetRegistrationComplete() const;
};
