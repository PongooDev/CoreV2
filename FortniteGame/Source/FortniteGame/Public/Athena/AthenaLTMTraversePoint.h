#pragma once

#include "Athena/AthenaTraversePoint.h"
#include "Delegates/Delegate.h"
#include "GameplayTagContainer.h"

class AFortPlayerStateAthena;

// The traverse points a level places by their tags.
class AAthenaLTMTraversePoint : public AAthenaTraversePoint
{
    DefineUnrealClass(AAthenaLTMTraversePoint, FortniteGame)
    // Bound to the point's own OnActorBeginOverlap; the exec calls the virtual of the same name.
    DefineUFunction(OnStartOverlap)

public:
    DefineUProperty(FGameplayTagContainer, TraversePointGameplayTags)

    static bool IsAvailable() { return AAthenaTraversePoint::IsAvailable() && StaticClass() && Member_TraversePointGameplayTags.IsAvailable() && FindStaticFunction_OnStartOverlap(); }

    // What the intact OnStartOverlap (14.30 0x21751B0) broadcasts for each player who comes to the active point, on
    // foot or in a vehicle. Unreflected, between CurrentState and TraversePointGameplayTags; the name is Core's. Null where
    // the build has none.
    using FOnPlayerStartOverlap = TMulticastDelegate<AAthenaTraversePoint*, AFortPlayerStateAthena*>;
    FOnPlayerStartOverlap* GetOnPlayerStartOverlapDelegate();

private:
    static ptrdiff_t GetOnPlayerStartOverlapOffset();
};
