#pragma once

#include "GameFramework/Actor.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class UPrimitiveComponent;

// An exit of Impossible Escape (16.40, DaybreakLevelExit_BP_C, seven in Apollo_Terrain_LTM_Daybreak_LevelExits): a repaired
// helicopter flown into an active one escapes.
class ADaybreakLevelExit : public AActor
{
    DefineUnrealClass(ADaybreakLevelExit, DaybreakRuntime)
    DefineUFunction(GetLevelExitCollision)
    DefineUFunction(OnLevelExitOverlap)
    DefineUFunction(OnRep_bIsActive)

public:
    DefineUProperty(bool, bIsActive)

    static bool IsAvailable() { return StaticClass() && Member_bIsActive.IsAvailable() && FindStaticFunction_GetLevelExitCollision() && FindStaticFunction_OnLevelExitOverlap() && FindStaticFunction_OnRep_bIsActive(); }
    // Core's name.
    void SetActive(bool bNewActive);
    void OnLevelExitOverlap(AActor* OtherActor);

    static void HookNatives();

private:
    DECLARE_FUNCTION(execOnLevelExitOverlap);
    UPrimitiveComponent* GetLevelExitCollision();
};
