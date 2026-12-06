#pragma once

#include "Components/ActorComponent.h"
#include "Creative/PropertyOverrideData.h"
#include "Engine/NetSerialization.h"
#include "StructArray.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

class AFortPickup;
class APlayerController;
struct FFortItemEntry;

// What a device says of its items: whose they are and who may take them (AFortPickupCreative's "Belongs to another
// team!"), their beam's colour, what capturing one adds to the score, and the pickup class one drops as (how long it stays).
struct FPickupInstigatorData
{
    DefineUnrealStruct(FPickupInstigatorData, FortniteGame)
    DefineUProperty(uint8_t, TeamIndex)
    DefineUProperty(uint8_t, TargetAttitude)
    DefineUProperty(float, AccentColorParam)
    DefineUProperty(int32_t, ScoreValue)
    DefineUStructProperty(FPropertyOverrideData, ItemOptionData)
    DefineUProperty(UClass*, OverridePickupClass)

public:
    static bool IsReflected()
    {
        return Member_TeamIndex.IsAvailable() && Member_TargetAttitude.IsAvailable() && Member_ScoreValue.IsAvailable() && Member_ItemOptionData.IsAvailable() && Member_OverridePickupClass.IsAvailable();
    }
};

struct FPickupInstigator : public FFastArraySerializerItem
{
    DefineUnrealStruct(FPickupInstigator, FortniteGame)
    DefineUProperty(int32_t, TrackedIndex)
    DefineUStructProperty(FPickupInstigatorData, InstigatorData)

public:
    // The object that registered the item (a FWeakObjectPtr the build doesn't reflect), the struct's last member: the
    // notifies (11.01 CL-9728272 0x1794FB0) resolve +0x98 of 0xA0 and ask it for its IFortPickupEventHandler.
    FWeakObjectPtr& GetPickupInstigator() { return *reinterpret_cast<FWeakObjectPtr*>(reinterpret_cast<uint8_t*>(this) + StaticStruct()->GetStructureSize() - sizeof(FWeakObjectPtr)); }
    static bool IsReflected() { return Member_TrackedIndex.IsAvailable() && Member_InstigatorData.IsAvailable() && FPickupInstigatorData::IsReflected(); }
};

struct FPickupInstigatorArray : public FFastArraySerializer
{
    DefineUnrealStruct(FPickupInstigatorArray, FortniteGame)
    DefineUStructArrayProperty(FPickupInstigator, Items)
    DefineUProperty(int32_t, NextTrackedIndex)

public:
    static bool IsReflected() { return Member_Items.IsAvailable() && Member_NextTrackedIndex.IsAvailable(); }
};

// The items a Creative game's devices track, on the game (Minigame_PlayerCreated's component). A device's item list
// registers its items (UFortMinigameItemListComponent, bAllowItemTracking: the Capture Item Spawner); each gets a tracked
// index, which goes with the item as its entry's PickupInstigatorHandle state, through the spawned pickup, the inventory it
// is taken into and the pickup it is dropped as. AFortPickupCreative reports to the registry (NotifyPickupSpawned /
// Dropped, OnPickup, OnPickupDestroyed), which tells the device (IFortPickupEventHandler). All that is intact.
class UFortPickupInstigatorRegistryComponent : public UActorComponent
{
    DefineUnrealClass(UFortPickupInstigatorRegistryComponent, FortniteGame)
    DefineUStructProperty(FPickupInstigatorArray, InstigatorRegistry)
    DefineUProperty(FMulticastScriptDelegate, OnPickupInstigatorDataChanged)
    DefineUProperty(FMulticastScriptDelegate, OnPickupInstigatorDataRemoved)
    DefineUFunction(AddPickupInstigator)
    DefineUFunction(RemovePickupInstigator)
    DefineUFunction(RemoveAllItemsForPickupInstigator)
    DefineUFunction(DestroyDroppedPickups)
    DefineUFunction(NotifyItemCaptured)
    DefineUFunction(NotifyItemRemoved)
    DefineUFunction(NotifyPickupCaptured)

public:
    // The registry of the game ActorContext belongs to (11.01 0x178B060): a player state's island, else the island the actor
    // is on. Null without one, or where the registry isn't restored.
    static UFortPickupInstigatorRegistryComponent* Get(const AActor* ActorContext);

    int32_t AddPickupInstigator(UObject* PickupInstigator, int32_t ItemIndex);
    void RemovePickupInstigator(UObject* PickupInstigator, int32_t ItemIndex);
    void RemoveAllItemsForPickupInstigator(UObject* PickupInstigator);
    FPickupInstigator* FindInstigator(int32_t TrackedIndex) const;

    void NotifyItemCaptured(int32_t TrackedIndex, APlayerController* PlayerController, const FFortItemEntry& ItemEntry);
    void NotifyItemRemoved(int32_t TrackedIndex, APlayerController* PlayerController, const FFortItemEntry& ItemEntry);
    void NotifyPickupCaptured(int32_t TrackedIndex, AFortPickup* Pickup);

    // Core's names (21.40's are IFortPickupInstigator's per-item-index Get/SetTrackedIndex, FortPickupInstigator.h;
    // these read the entry). The tracked index an item entry carries, INDEX_NONE without one or where the registry
    // isn't restored.
    static int32_t GetTrackedIndex(const FFortItemEntry& ItemEntry);
    static void SetTrackedIndex(FFortItemEntry& ItemEntry, int32_t TrackedIndex);
    // The index leaves an entry whose item is about to become a pickup, so its removal isn't the item's end.
    static void ReleaseTrackedIndex(FFortItemEntry& ItemEntry);
    // The class a tracked entry's dropped pickup takes; null for an untracked one.
    UClass* GetDroppedPickupClass(int32_t TrackedIndex) const;

    static void HookNatives();
    static bool IsRestored() { return bRestored; }

private:
    void RemoveInstigatorAt(int32_t Index);
    void RegistryChanged();
    void HandleInstigatorDestroyed(AActor* DestroyedActor);
    DECLARE_FUNCTION(execHandleInstigatorDestroyed);

    static int32_t AddPickupInstigatorCall(UFortPickupInstigatorRegistryComponent* This, UObject* PickupInstigator, int32_t ItemIndex);

    static inline bool bRestored = false;
    static inline UFunction* HandleInstigatorDestroyedFunction = nullptr;
};
