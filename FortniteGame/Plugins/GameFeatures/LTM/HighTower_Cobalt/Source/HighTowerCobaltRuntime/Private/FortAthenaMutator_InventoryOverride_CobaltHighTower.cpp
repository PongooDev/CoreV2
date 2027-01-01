#include "pch.h"
#include "FortAthenaMutator_InventoryOverride_CobaltHighTower.h"
#include "Finder.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCobaltHighTowerLoadouts, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCobaltHighTowerLoadouts)

// The order the match's heroes come in. 14.10 keeps an unreflected array after LoadoutBuckets (+0x498) that nothing left in
// the image reads or writes, probably this.
struct FLoadoutBucketOrder
{
    FWeakObjectPtr Mutator;
    TArray<int32_t> Buckets;
    int32_t Index = -1;
};
static FLoadoutBucketOrder LoadoutBucketOrder;

static bool IsOn(const FScalableFloat& Value)
{
    return Value.GetValueAtLevel(0.0f) != 0.0f;
}

bool AFortAthenaMutator_InventoryOverride_CobaltHighTower::IsAvailable()
{
    return StaticClass() && HasInventoryLoadouts() && Member_LoadoutBuckets.IsAvailable() && FItemLoadoutBucket::HasSelectedLoadout() && FItemLoadoutContainer::HasEnabled()
        && FItemLoadoutContainer::HasLoadoutList();
}

void AFortAthenaMutator_InventoryOverride_CobaltHighTower::ResetInventories()
{
#if WITH_SERVER_CODE
    FLoadoutBucketOrder& Order = LoadoutBucketOrder;
    if (Order.Mutator.Get() != reinterpret_cast<const UObject*>(this))
    {
        Order = FLoadoutBucketOrder();
        Order.Mutator = reinterpret_cast<const UObject*>(this);
    }
    TStructArray<FItemLoadoutBucket>& Buckets = LoadoutBuckets;
    if (++Order.Index >= Order.Buckets.Num())
    {
        // Best guess: the four rounds have the four heroes in a random order.
        Order.Buckets.Reset();
        Order.Index = 0;
        for (int32_t Index = 0; Index < Buckets.Num(); ++Index)
        {
            if (IsOn(Buckets[Index].bEnabled))
            {
                Order.Buckets.Insert(Index, FMath::RandHelper(Order.Buckets.Num() + 1));
            }
        }
    }
    if (!Order.Buckets.IsValidIndex(Order.Index))
    {
        return;
    }
    FItemLoadoutBucket& Bucket = Buckets[Order.Buckets[Order.Index]];
    const TStructArray<FItemLoadoutContainer>& Loadouts = Bucket.Loadouts;
    TArray<int32_t> Enabled;
    for (int32_t Index = 0; Index < Loadouts.Num(); ++Index)
    {
        if (IsOn(Loadouts[Index].bEnabled))
        {
            Enabled.Add(Index);
        }
    }
    const int32_t Picked = Enabled.Num() > 0 ? Enabled[FMath::RandHelper(Enabled.Num())] : -1;
    Bucket.GetSelectedLoadout() = Picked >= 0 ? &Loadouts[Picked] : nullptr;
    FString Names;
    for (const UFortGadgetItemDefinition* const Gadget : Picked >= 0 ? GetGadgets(Loadouts[Picked]) : TArray<UFortGadgetItemDefinition*>())
    {
        Names += FString::Printf(L"%s%s", Names.IsEmpty() ? L"" : L", ", *reinterpret_cast<const UObject*>(Gadget)->GetName());
    }
    UE_LOG(LogFortCobaltHighTowerLoadouts, Log, TEXT("Marvel Knockout: hero bucket %d, loadout %d of %d enabled: %s"), Order.Buckets[Order.Index], Picked, Enabled.Num(), *Names);
#endif
}

const FItemLoadoutContainer* AFortAthenaMutator_InventoryOverride_CobaltHighTower::GetLoadoutForPlayer(const AController* Controller, uint8_t* OutInventorySpawnOverride, uint8_t* OutLootDropOverride)
{
#if WITH_SERVER_CODE
    // The warmup has the first round's loadout.
    if (LoadoutBucketOrder.Mutator.Get() != reinterpret_cast<const UObject*>(this))
    {
        ResetInventories();
    }
    const FLoadoutBucketOrder& Order = LoadoutBucketOrder;
    return Order.Buckets.IsValidIndex(Order.Index) ? static_cast<TStructArray<FItemLoadoutBucket>&>(LoadoutBuckets)[Order.Buckets[Order.Index]].GetSelectedLoadout() : nullptr;
#else
    return nullptr;
#endif
}

TArray<UFortGadgetItemDefinition*> AFortAthenaMutator_InventoryOverride_CobaltHighTower::GetGadgets(const FItemLoadoutContainer& Loadout)
{
    TArray<UFortGadgetItemDefinition*> Gadgets;
    const TStructArray<FHotfixableInventoryOverrideItem>& Items = Loadout.LoadoutList;
    for (int32_t Index = 0; Index < Items.Num(); ++Index)
    {
        UFortGadgetItemDefinition* const Gadget = Cast<UFortGadgetItemDefinition>(static_cast<UFortItemDefinition*>(Items[Index].Item));
        if (Gadget && static_cast<const FScalableFloat&>(Items[Index].Count).GetValueAtLevel(0.0f) > 0.0f)
        {
            Gadgets.AddUnique(Gadget);
        }
    }
    return Gadgets;
}

TArray<UFortGadgetItemDefinition*> AFortAthenaMutator_InventoryOverride_CobaltHighTower::GetGadgetsToRemoveOnReset()
{
    TArray<UFortGadgetItemDefinition*> Gadgets;
#if WITH_SERVER_CODE
    const FItemLoadoutContainer* const Current = GetLoadoutForPlayer(nullptr);
    const TArray<UFortGadgetItemDefinition*> Kept = Current && KeepsUnchangedItemsOnReset() ? GetGadgets(*Current) : TArray<UFortGadgetItemDefinition*>();
    const TStructArray<FItemLoadoutBucket>& Buckets = LoadoutBuckets;
    for (int32_t Bucket = 0; Bucket < Buckets.Num(); ++Bucket)
    {
        const TStructArray<FItemLoadoutContainer>& Loadouts = Buckets[Bucket].Loadouts;
        for (int32_t Index = 0; Index < Loadouts.Num(); ++Index)
        {
            for (UFortGadgetItemDefinition* const Gadget : GetGadgets(Loadouts[Index]))
            {
                if (!Kept.Contains(Gadget))
                {
                    Gadgets.AddUnique(Gadget);
                }
            }
        }
    }
#endif
    return Gadgets;
}

static const FItemLoadoutContainer* GetLoadoutForPlayerHK(AFortAthenaMutator_InventoryOverride_CobaltHighTower* This, const AController* Controller, uint8_t* OutInventorySpawnOverride, uint8_t* OutLootDropOverride)
{
    return This->GetLoadoutForPlayer(Controller, OutInventorySpawnOverride, OutLootDropOverride);
}

void AFortAthenaMutator_InventoryOverride_CobaltHighTower::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !IsAvailable())
    {
        return;
    }
    bHooked = true;
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    UObject* const BaseDefault = AFortAthenaMutator_InventoryOverride::StaticClass()->GetDefaultObject(false);
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    void** const BaseVTable = BaseDefault ? *reinterpret_cast<void***>(BaseDefault) : nullptr;
    // GetLoadoutForPlayer is the one slot where this class returns null (xor eax, eax; ret) and the parent has a body (14.10
    // 0x1B1, 14.20 0x1B6, 14.30 0x1B9, 14.40 0x1C0, 14.50 0x1C2, 14.60 0x1C5, 15.00 0x1C6, 15.10 0x1D2, 15.20 0x1D5, 15.30 0x1D9, 16.00 0x1E2, 16.10 0x1E7, 16.20 0x1E8: AFortAthenaMutator has five more virtuals, then three, seven, two, three, one, twelve, three, four and one). The parent has 0x1B2 slots on 14.10,
    // 0x1B7 on 14.20, 0x1BA on 14.30, 0x1C1 on 14.40, 0x1C3 on 14.50, 0x1C6 on 14.60, 0x1C7 on 15.00, 0x1D3 on 15.10, 0x1D6 on 15.20, 0x1DA on 15.30, 0x1E3 on 16.00, 0x1E8 on 16.10, 0x1E9 on 16.20.
    int32_t Index = -1;
    int32_t Found = 0;
    for (int32_t Slot = 0; VTable && BaseVTable && Slot < (Found ? 0x1B2 : 0x1E9); ++Slot)
    {
        const auto* const Entry = static_cast<const uint8_t*>(VTable[Slot]);
        if (VTable[Slot] != BaseVTable[Slot] && Entry && Entry[0] == 0x33 && Entry[1] == 0xC0 && Entry[2] == 0xC3)
        {
            Index = Slot;
            ++Found;
        }
    }
    if (Found != 1)
    {
        UE_LOG(LogFortCobaltHighTowerLoadouts, Warning, TEXT("Finder: AFortAthenaMutator_InventoryOverride_CobaltHighTower's stripped GetLoadoutForPlayer not found (%d candidates), Marvel Knockout gives no powers"), Found);
        return;
    }
    Hooks::SwapVTable(L"AFortAthenaMutator_InventoryOverride_CobaltHighTower::GetLoadoutForPlayer", VTable, Index, reinterpret_cast<void*>(&GetLoadoutForPlayerHK));
    UE_LOG(LogFortCobaltHighTowerLoadouts, Log, TEXT("Finder: AFortAthenaMutator_InventoryOverride_CobaltHighTower::GetLoadoutForPlayer (slot 0x%X) is stripped, restored (Marvel Knockout's powers)"), Index);
#endif
}
