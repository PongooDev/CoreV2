#pragma once

#include "Components/ActorComponent.h"
#include "Reflection.h"
#include "UObject/ScriptDelegates.h"

// What tells an actor it is in water, a projectile for one (16.00 on, CL-15685441).
class UFortWaterInteractionComponent : public UActorComponent
{
    DefineUnrealClass(UFortWaterInteractionComponent, FortniteGame)
    DefineUFunction(IsInWater)

public:
    // (AFortWaterBodyActor* WaterBody, UFortWaterInteractionComponent* WaterInteractionComponent, bool bIsFirstBody)
    DefineUProperty(FMulticastScriptDelegate, OnEnterWaterEvent)
    static bool HasOnEnterWaterEvent() { return Member_OnEnterWaterEvent.IsAvailable(); }

    bool IsInWater() const;
};
