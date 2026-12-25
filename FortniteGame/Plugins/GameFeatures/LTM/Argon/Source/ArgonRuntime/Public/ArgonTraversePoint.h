#pragma once

#include "Athena/AthenaLTMTraversePoint.h"

// Rally Royale's finishes, one for each of the mutator's routes, by the route's tag. The levels place them hidden.
class AArgonTraversePoint : public AAthenaLTMTraversePoint
{
    DefineUnrealClass(AArgonTraversePoint, ArgonRuntime)

public:
    static bool IsAvailable() { return AAthenaLTMTraversePoint::IsAvailable() && StaticClass() != nullptr; }

    // Core's name: the state and its server half, which puts the point on the ground and turns its overlaps on (14.30
    // 0x1FBBA10).
    void Activate();
};
