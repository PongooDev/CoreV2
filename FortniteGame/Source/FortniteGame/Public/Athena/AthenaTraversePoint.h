#pragma once

#include "GameFramework/Actor.h"
#include "Reflection.h"

// 13.40's order.
enum class EAthenaTraversePointState : uint8_t
{
    None,
    Hidden,
    Active,
    TouchedByPlayer,
    Finished
};

// A place of the map a mode's players touch (8.x+).
class AAthenaTraversePoint : public AActor
{
    DefineUnrealClass(AAthenaTraversePoint, FortniteGame)
    // Intact: each state's server half, which the state's setter ran.
    DefineUFunction(OnNewState_Active_Server)
    DefineUFunction(OnNewState_Hidden_Server)

public:
    DefineUProperty(EAthenaTraversePointState, CurrentState)

    static bool IsAvailable() { return StaticClass() && Member_CurrentState.IsAvailable() && FindStaticFunction_OnNewState_Active_Server() && FindStaticFunction_OnNewState_Hidden_Server(); }

protected:
    static ptrdiff_t CurrentStateOffset() { return Member_CurrentState.GetOffsetChecked(); }
};
