#pragma once

#include "Athena/AthenaTraversePoint.h"
#include "GameplayTagContainer.h"

// The traverse points a level places by their tags.
class AAthenaLTMTraversePoint : public AAthenaTraversePoint
{
    DefineUnrealClass(AAthenaLTMTraversePoint, FortniteGame)
    // Bound to the point's own OnActorBeginOverlap; the exec calls the virtual of the same name.
    DefineUFunction(OnStartOverlap)

public:
    DefineUProperty(FGameplayTagContainer, TraversePointGameplayTags)

    static bool IsAvailable() { return AAthenaTraversePoint::IsAvailable() && StaticClass() && Member_TraversePointGameplayTags.IsAvailable() && FindStaticFunction_OnStartOverlap(); }
};
