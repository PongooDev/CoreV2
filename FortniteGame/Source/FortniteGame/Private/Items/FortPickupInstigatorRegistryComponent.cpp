#include "pch.h"
#include "Items/FortPickupInstigatorRegistryComponent.h"
#include "Finder.h"
#include "Hooks.h"
#include "Items/FortItem.h"
#include "Items/FortPickup.h"
#include "Items/FortPickupInstigator.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Minigame/FortMinigameItemListComponent.h"
#include "Natives.h"
#include "Packed.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPickup, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPickup)

DEFINE_LOG_CATEGORY_STATIC(LogFortPickupInstigator, Log, All);

// Every client build strips what fills the registry (11.01 CL-9728272, RVAs): AddPickupInstigator is "return INDEX_NONE"
// 0x78E220, RemovePickupInstigator and RemoveAllItemsForPickupInstigator have the shared execs 0x1E64AC0 and 0x1E47000 that
// call the empty function. 12.41 is stripped the same way, so the three are Core's best guess from what reads the registry.
// ClearPickupInstigators (shared exec 0xA15690) is left: nothing in the image or the packages calls it.

UFortPickupInstigatorRegistryComponent* UFortPickupInstigatorRegistryComponent::Get(const AActor* ActorContext)
{
    return bRestored && ActorContext ? Natives::UFortPickupInstigatorRegistryComponent_Get(ActorContext) : nullptr;
}

FPickupInstigator* UFortPickupInstigatorRegistryComponent::FindInstigator(int32_t TrackedIndex) const
{
    TStructArray<FPickupInstigator>& Items = InstigatorRegistry.Items;
    for (int32_t Index = 0; TrackedIndex != INDEX_NONE && Index < Items.Num(); ++Index)
    {
        if (Items[Index].TrackedIndex == TrackedIndex)
        {
            return &Items[Index];
        }
    }
    return nullptr;
}

void UFortPickupInstigatorRegistryComponent::RegistryChanged()
{
    if (AActor* Owner = GetOwner())
    {
        Owner->FlushNetDormancy();
        Owner->ForceNetUpdate();
    }
}

// The item list calls it for each of its items whenever the list changes or loads, so an item that is registered already
// keeps its index and only gives its data again. Clients run the same change from the replicated item (0x17981E0).
int32_t UFortPickupInstigatorRegistryComponent::AddPickupInstigator(UObject* PickupInstigator, int32_t ItemIndex)
{
#if WITH_SERVER_CODE
    const AActor* const Owner = GetOwner();
    IFortPickupInstigator* const Instigator = IFortPickupInstigator::Get(PickupInstigator);
    if (!Owner || Owner->Role != ROLE_Authority || !Instigator)
    {
        return INDEX_NONE;
    }
    FPickupInstigatorArray& Registry = InstigatorRegistry;
    int32_t TrackedIndex = Instigator->GetTrackedIndex(ItemIndex);
    FPickupInstigator* Item = FindInstigator(TrackedIndex);
    // A copied device has its source's index, and a list an earlier game registered has one this registry doesn't know.
    const bool bNewItem = !Item || Item->GetPickupInstigator().Get() != PickupInstigator;
    if (bNewItem)
    {
        TrackedIndex = Registry.NextTrackedIndex;
        Registry.NextTrackedIndex = TrackedIndex + 1;
        Item = &Registry.Items.AddDefaulted();
        Item->TrackedIndex = TrackedIndex;
        Item->GetPickupInstigator() = PickupInstigator;
    }
    if (!Instigator->GetInstigatorData(Item->InstigatorData, ItemIndex))
    {
        if (bNewItem)
        {
            Registry.Items.RemoveAt(Registry.Items.Num() - 1);
        }
        return INDEX_NONE;
    }
    Registry.MarkItemDirty(*Item);
    const FPickupInstigatorData& InstigatorData = Item->InstigatorData;
    const int32_t TeamIndex = InstigatorData.TeamIndex;
    const int32_t TargetAttitude = InstigatorData.TargetAttitude;
    const int32_t ScoreValue = InstigatorData.ScoreValue;
    const FString PickupClassName = GetNameSafe(reinterpret_cast<const UObject*>(static_cast<UClass*>(InstigatorData.OverridePickupClass)));
    if (bNewItem)
    {
        Instigator->SetTrackedIndex(TrackedIndex, ItemIndex);
        AActor* const InstigatorActor = IFortPickupInstigator::GetActor(PickupInstigator);
        if (InstigatorActor && HandleInstigatorDestroyedFunction)
        {
            InstigatorActor->OnDestroyed.AddUniqueDynamic(this, HandleInstigatorDestroyedFunction->GetFName());
        }
    }
    RegistryChanged();
    GetMember_OnPickupInstigatorDataChanged().ProcessMulticastDelegate(&TrackedIndex);
    UE_LOG(LogFortPickupInstigator, Log, TEXT("UFortPickupInstigatorRegistryComponent::AddPickupInstigator: %s's item %d is %d%s (team %d, for %d, score %d, drops as %s)"),
        *GetNameSafe(PickupInstigator->GetOuter()), ItemIndex, TrackedIndex, bNewItem ? TEXT("") : TEXT(" still"), TeamIndex, TargetAttitude, ScoreValue, *PickupClassName);
    return TrackedIndex;
#else
    return INDEX_NONE;
#endif
}

void UFortPickupInstigatorRegistryComponent::RemovePickupInstigator(UObject* PickupInstigator, int32_t ItemIndex)
{
#if WITH_SERVER_CODE
    IFortPickupInstigator* const Instigator = IFortPickupInstigator::Get(PickupInstigator);
    const int32_t TrackedIndex = Instigator ? Instigator->GetTrackedIndex(ItemIndex) : INDEX_NONE;
    TStructArray<FPickupInstigator>& Items = InstigatorRegistry.Items;
    for (int32_t Index = Items.Num() - 1; TrackedIndex != INDEX_NONE && Index >= 0; --Index)
    {
        if (Items[Index].TrackedIndex == TrackedIndex && Items[Index].GetPickupInstigator().Get() == PickupInstigator)
        {
            Instigator->SetTrackedIndex(INDEX_NONE, ItemIndex);
            RemoveInstigatorAt(Index);
            return;
        }
    }
#endif
}

void UFortPickupInstigatorRegistryComponent::RemoveAllItemsForPickupInstigator(UObject* PickupInstigator)
{
#if WITH_SERVER_CODE
    // Also a device that is being destroyed (bEvenIfPendingKill).
    TStructArray<FPickupInstigator>& Items = InstigatorRegistry.Items;
    for (int32_t Index = Items.Num() - 1; PickupInstigator && Index >= 0; --Index)
    {
        if (Index < Items.Num() && Items[Index].GetPickupInstigator().Get(true) == PickupInstigator)
        {
            RemoveInstigatorAt(Index);
        }
    }
#endif
}

// AFortPickupCreative's OnPickupInstigatorDataRemoved (0x1367530) puts a pickup that had the index back to the default data.
void UFortPickupInstigatorRegistryComponent::RemoveInstigatorAt(int32_t Index)
{
    FPickupInstigatorArray& Registry = InstigatorRegistry;
    int32_t TrackedIndex = Registry.Items[Index].TrackedIndex;
    Registry.Items.RemoveAt(Index);
    Registry.MarkArrayDirty();
    RegistryChanged();
    GetMember_OnPickupInstigatorDataRemoved().ProcessMulticastDelegate(&TrackedIndex);
    UE_LOG(LogFortPickupInstigator, Log, TEXT("UFortPickupInstigatorRegistryComponent: item %d is no longer tracked, %d left"), TrackedIndex, Registry.Items.Num());
}

// Core's: no caller of RemoveAllItemsForPickupInstigator is left. AActor::Destroyed broadcasts after EndPlay, where the
// device's Blueprint destroys the pickups it still has by their tracked indices.
void UFortPickupInstigatorRegistryComponent::HandleInstigatorDestroyed(AActor* DestroyedActor)
{
#if WITH_SERVER_CODE
    TStructArray<FPickupInstigator>& Items = InstigatorRegistry.Items;
    for (int32_t Index = Items.Num() - 1; Index >= 0; --Index)
    {
        UObject* const PickupInstigator = Index < Items.Num() ? Items[Index].GetPickupInstigator().Get(true) : nullptr;
        if (PickupInstigator && IFortPickupInstigator::GetActor(PickupInstigator) == DestroyedActor)
        {
            RemoveInstigatorAt(Index);
        }
    }
#endif
}

DEFINE_FUNCTION(UFortPickupInstigatorRegistryComponent::execHandleInstigatorDestroyed)
{
    P_GET_OBJECT(AActor, Z_Param_DestroyedActor);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortPickupInstigatorRegistryComponent*>(Context)->HandleInstigatorDestroyed(Z_Param_DestroyedActor);
    P_NATIVE_END;
}

void UFortPickupInstigatorRegistryComponent::NotifyItemCaptured(int32_t TrackedIndex, APlayerController* PlayerController, const FFortItemEntry& ItemEntry)
{
    Reflection::FParams Params(StaticFunction_NotifyItemCaptured(), true);
    Params.Set(L"TrackedIndex", TrackedIndex);
    Params.Set(L"PlayerController", PlayerController);
    Params.CopyStruct(L"ItemEntry", &ItemEntry);
    Params.Call(this);
}

void UFortPickupInstigatorRegistryComponent::NotifyItemRemoved(int32_t TrackedIndex, APlayerController* PlayerController, const FFortItemEntry& ItemEntry)
{
    Reflection::FParams Params(StaticFunction_NotifyItemRemoved(), true);
    Params.Set(L"TrackedIndex", TrackedIndex);
    Params.Set(L"PlayerController", PlayerController);
    Params.CopyStruct(L"ItemEntry", &ItemEntry);
    Params.Call(this);
}

void UFortPickupInstigatorRegistryComponent::NotifyPickupCaptured(int32_t TrackedIndex, AFortPickup* Pickup)
{
    Reflection::FParams Params(StaticFunction_NotifyPickupCaptured());
    Params.Set(L"TrackedIndex", TrackedIndex);
    Params.Set(L"Pickup", Pickup);
    Params.Call(this);
}

int32_t UFortPickupInstigatorRegistryComponent::GetTrackedIndex(const FFortItemEntry& ItemEntry)
{
    int32_t TrackedIndex = INDEX_NONE;
    return bRestored && ItemEntry.FindIntValue(EFortItemEntryState::GetPickupInstigatorHandle(), TrackedIndex) ? TrackedIndex : INDEX_NONE;
}

void UFortPickupInstigatorRegistryComponent::SetTrackedIndex(FFortItemEntry& ItemEntry, int32_t TrackedIndex)
{
    if (bRestored && TrackedIndex != INDEX_NONE)
    {
        ItemEntry.SetStateValue(EFortItemEntryState::GetPickupInstigatorHandle(), TrackedIndex);
    }
}

void UFortPickupInstigatorRegistryComponent::ReleaseTrackedIndex(FFortItemEntry& ItemEntry)
{
    if (GetTrackedIndex(ItemEntry) != INDEX_NONE)
    {
        ItemEntry.RemoveStateValue(EFortItemEntryState::GetPickupInstigatorHandle());
    }
}

// Nothing left in the build reads OverridePickupClass. Only an AFortPickupCreative reports to the registry, which is also
// what the Capture Item Spawner's Blueprint falls back to without a preset.
UClass* UFortPickupInstigatorRegistryComponent::GetDroppedPickupClass(int32_t TrackedIndex) const
{
    const FPickupInstigator* const Item = FindInstigator(TrackedIndex);
    if (!Item)
    {
        return nullptr;
    }
    UClass* const OverridePickupClass = Item->InstigatorData.OverridePickupClass;
    return OverridePickupClass ? OverridePickupClass : FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortPickupCreative");
}

int32_t UFortPickupInstigatorRegistryComponent::AddPickupInstigatorCall(UFortPickupInstigatorRegistryComponent* This, UObject* PickupInstigator, int32_t ItemIndex)
{
    return This->AddPickupInstigator(PickupInstigator, ItemIndex);
}

void UFortPickupInstigatorRegistryComponent::HookNatives()
{
#if WITH_SERVER_CODE
    // Only with the item lists (10.20 on), whose loaded list calls AddPickupInstigator: 9.10 to 10.10 have the registry
    // but no UFortMinigameItemListComponent, and keep the build's behaviour.
    if (!StaticClass() || !UFortMinigameItemListComponent::IsRestored())
    {
        return;
    }
    UFunction* const Add = FindStaticFunction_AddPickupInstigator();
    UFunction* const DestroyDropped = FindStaticFunction_DestroyDroppedPickups();
    if (!Add || !DestroyDropped || !FindStaticFunction_RemovePickupInstigator() || !FindStaticFunction_RemoveAllItemsForPickupInstigator() || !FindStaticFunction_NotifyItemCaptured()
        || !FindStaticFunction_NotifyItemRemoved() || !FindStaticFunction_NotifyPickupCaptured() || !Member_InstigatorRegistry.IsAvailable()
        || !FPickupInstigatorArray::IsReflected() || !FPickupInstigator::IsReflected() || EFortItemEntryState::GetPickupInstigatorHandle() == Reflection::InvalidEnumValue)
    {
        UE_LOG(LogFortPickup, Error, TEXT("Finder: UFortPickupInstigatorRegistryComponent isn't reflected as expected, devices don't track their items"));
        return;
    }
    if (!Finder::ExecRunsStub(FindStaticFunction_RemovePickupInstigator()) || !Finder::ExecRunsStub(FindStaticFunction_RemoveAllItemsForPickupInstigator()))
    {
        UE_LOG(LogFortPickup, Log, TEXT("Finder: UFortPickupInstigatorRegistryComponent's functions aren't all stripped in this build, left alone"));
        return;
    }
    uint8_t* const AddCall = Finder::ItemListAddPickupInstigatorCall(UFortMinigameItemListComponent::FindStaticFunction_OnRep_ItemListData(), Add);
    // DestroyDroppedPickups(ActorContext, TrackedIndex) is static: its body (0x17794A0) gets the actor's registry first.
    const auto DestroyCalls = Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(DestroyDropped->GetNativeFunc()));
    const auto BodyCalls = DestroyCalls.empty() ? DestroyCalls : Finder::DecodedDirectCalls(DestroyCalls.back().second);
    // 16.00 (CL-15685441) has both inlined: the exec (0x4E224E0) gets the registry (0x46D2060) itself, and the item list's calls are gone.
    const bool bInlined = !AddCall && Finder::ExecOnlyReturns(Add, -1);
    uint8_t* const InlinedGet = bInlined ? Finder::ImplementationCall(DestroyDropped) : nullptr;
    const uintptr_t Getter = bInlined ? (InlinedGet ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(InlinedGet), 1, 5) : 0) : BodyCalls.empty() ? 0 : BodyCalls.front().second;
    if ((!AddCall && !bInlined) || !Getter)
    {
        UE_LOG(LogFortPickup, Error, TEXT("Finder: the item list's call of AddPickupInstigator (%s) or the registry's getter (%s) not found, devices don't track their items"), (AddCall || bInlined) ? TEXT("true") : TEXT("false"), (Getter != 0) ? TEXT("true") : TEXT("false"));
        return;
    }
    const UFunction* const Signature = AActor::StaticClass()->FindDelegateSignature(L"OnDestroyed");
    HandleInstigatorDestroyedFunction = Signature ? StaticClass()->AddNativeFunction(L"HandleInstigatorDestroyed", &execHandleInstigatorDestroyed, Signature) : nullptr;
    if (!HandleInstigatorDestroyedFunction || !UFortMinigameItemListComponent::HookPickupInstigator())
    {
        UE_LOG(LogFortPickup, Error, TEXT("Finder: the devices' destruction (%s) or the item list's IFortPickupInstigator can't be handled, devices don't track their items"), (HandleInstigatorDestroyedFunction != nullptr) ? TEXT("true") : TEXT("false"));
        return;
    }
    Natives::UFortPickupInstigatorRegistryComponent_Get = reinterpret_cast<decltype(Natives::UFortPickupInstigatorRegistryComponent_Get)>(Getter);
    if (AddCall)
    {
        Hooks::RedirectCall(L"UFortMinigameItemListComponent's loaded list -> UFortPickupInstigatorRegistryComponent::AddPickupInstigator", AddCall, reinterpret_cast<void*>(&AddPickupInstigatorCall));
    }
    else if (!UFortMinigameItemListComponent::HookItemsLoaded())
    {
        UE_LOG(LogFortPickup, Error, TEXT("Finder: the item list's loaded items not found, devices don't track their items"));
        return;
    }
    bRestored = true;
    UE_LOG(LogFortPickup, Log, TEXT("Finder: UFortPickupInstigatorRegistryComponent (its getter 0x%llX) is stripped, AddPickupInstigator (the item list's call at 0x%llX, 0: its loaded items) and its removals restored"),
        Getter - Finder::ImageBase(), AddCall ? reinterpret_cast<uintptr_t>(AddCall) - Finder::ImageBase() : 0);
#endif
}
