#pragma once

#include "ObjectLayout.h"
#include "UObject/Object.h"

class AActor;
struct FPickupInstigatorData;

class UFortPickupInstigator : public UObject
{
    DefineUnrealClass(UFortPickupInstigator, FortniteGame)
    DefineUFunction(GetInstigatorData)
    DefineUFunction(SetTrackedIndex)
    DefineUFunction(GetTrackedIndex)
};

// What registers items with UFortPickupInstigatorRegistryComponent: a device's item list (UFortMinigameItemListComponent).
// The native interface; no Blueprint implements it.
class IFortPickupInstigator
{
public:
    // Object's, null when it doesn't implement it.
    static IFortPickupInstigator* Get(UObject* Object);
    // The actor an instigator belongs to: a component's owner, or itself.
    static AActor* GetActor(UObject* PickupInstigator);

    bool GetInstigatorData(FPickupInstigatorData& InstigatorData, int32_t ItemIndex) { return CallVirtual<bool, IFortPickupInstigator, FPickupInstigatorData&>(this, GetInstigatorDataIndex, InstigatorData, ItemIndex); }
    void SetTrackedIndex(int32_t TrackedIndex, int32_t ItemIndex) { CallVirtual<void>(this, SetTrackedIndexIndex, TrackedIndex, ItemIndex); }
    int32_t GetTrackedIndex(int32_t ItemIndex) { return CallVirtual<int32_t>(this, GetTrackedIndexIndex, ItemIndex); }

    // The slots, read off the interface's execs.
    static bool ResolveSlots();
    static inline int32_t GetInstigatorDataIndex = -1;
    static inline int32_t SetTrackedIndexIndex = -1;
    static inline int32_t GetTrackedIndexIndex = -1;
};
