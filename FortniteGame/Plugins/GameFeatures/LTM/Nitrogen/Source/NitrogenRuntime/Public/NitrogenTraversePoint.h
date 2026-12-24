#pragma once

#include "Athena/AthenaLTMTraversePoint.h"
#include "Delegates/Delegate.h"

class AFortPlayerStateAthena;

// 13.40's order.
enum class ENitrogenTraversePointMode : uint8_t
{
    Pickup,
    DropOff
};

// Joy Ride's stops: where a passenger waits, and where one wants to go. The levels place them, on the server and the clients
// alike, and they replicate only once they are used. A client shows an active pick-up to a player without a fare and an active
// drop-off to the player whose fare goes there (13.40 0x1231F20).
class ANitrogenTraversePoint : public AAthenaLTMTraversePoint
{
    DefineUnrealClass(ANitrogenTraversePoint, NitrogenRuntime)
    DefineUFunction(OnEndOverlap)

public:
    DefineUProperty(ENitrogenTraversePointMode, CurrentNitrogenTraversePointMode)

    static bool IsAvailable() { return AAthenaLTMTraversePoint::IsAvailable() && StaticClass() && Member_CurrentNitrogenTraversePointMode.IsAvailable(); }

    // Restored (13.40: `ret`, vtable slot 0x151): the taxi at the stop picks its fare up or drops it off.
    void OnStartOverlap(AActor* OverlappedActor, AActor* OtherActor);
    // Core's name: the state and its server half.
    void SetTraversePointActive(bool bActive);

    // 14.00: what OnEndOverlap (0x127ADA0, intact, bound by the point's BeginPlay) broadcasts for each player in a vehicle
    // that leaves the active stop. Unreflected; the name is Core's. Null where the build has none.
    using FOnPlayerEndOverlap = TMulticastDelegate<ANitrogenTraversePoint*, AFortPlayerStateAthena*>;
    FOnPlayerEndOverlap* GetOnPlayerEndOverlapDelegate();
    static bool HasOnPlayerEndOverlapDelegate() { return GetOnPlayerEndOverlapOffset() > 0; }

    // Swaps the stripped OnStartOverlap. False where it isn't stripped or wasn't found.
    static bool HookVTable();

private:
    static ptrdiff_t GetOnPlayerEndOverlapOffset();
    static void OnStartOverlapHK(ANitrogenTraversePoint* This, AActor* OverlappedActor, AActor* OtherActor);
};
