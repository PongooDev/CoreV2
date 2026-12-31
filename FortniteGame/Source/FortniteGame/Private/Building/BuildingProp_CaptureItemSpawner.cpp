#include "pch.h"
#include "Building/BuildingProp_CaptureItemSpawner.h"
#include "Finder.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickupInstigatorRegistryComponent.h"
#include "Items/FortSchematicItem.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/StructOnScope.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortBuilding, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortBuilding)

DEFINE_LOG_CATEGORY_STATIC(LogFortCaptureItemSpawner, Log, All);

// Every client build strips the count (11.01 CL-9728272, RVAs): AddItemRef and RemoveItemRef share an exec (0x1E4EA30)
// whose body 0x14EC640 only returns ItemRefCount (9.41 0x1BC8AC0 and 0x12F51D0 already do), ResetItemRefCount has the
// shared parameterless exec 0xA15690. Of its IFortPickupEventHandler (vtable 0x4BACB50) HandlePickupClaimed (0x7A5610:
// bPickupWasClaimed = true) is whole and HandlePickupDestroyed (0x14FA410) is left as "if (bPickupWasClaimed)
// bPickupWasClaimed = false"; HandleItemCaptured, HandleItemRemoved, HandlePickupCaptured, HandlePickupDropped and
// HandlePickupSpawned are empty.
//
// Best guess, from those remains and the Blueprint: a spawned item counts until it is gone. A pickup destroyed because
// somebody took it doesn't end it (that is what bPickupWasClaimed is for), the item lives on in the inventory and in the
// pickup it is dropped as; any other destroyed pickup, and an item removed from an inventory, does. So a capture ends it
// through the pickup's destruction or the item's removal that follow it, not in HandleItemCaptured / HandlePickupCaptured.
int32_t ABuildingProp_CaptureItemSpawner::AddItemRef()
{
#if WITH_SERVER_CODE
    ItemRefCount = ItemRefCount + 1;
#endif
    return ItemRefCount;
}

// Items of an earlier game can still end after ResetItemRefCount.
int32_t ABuildingProp_CaptureItemSpawner::RemoveItemRef()
{
#if WITH_SERVER_CODE
    ItemRefCount = FMath::Max(static_cast<int32_t>(ItemRefCount) - 1, 0);
#endif
    return ItemRefCount;
}

void ABuildingProp_CaptureItemSpawner::ResetItemRefCount()
{
#if WITH_SERVER_CODE
    ItemRefCount = 0;
#endif
}

void ABuildingProp_CaptureItemSpawner::HandlePickupSpawned_Implementation()
{
#if WITH_SERVER_CODE
    AddItemRef();
    UE_LOG(LogFortCaptureItemSpawner, Log, TEXT("ABuildingProp_CaptureItemSpawner::HandlePickupSpawned: %s has %d item(s) out"), *GetName(), static_cast<int32_t>(ItemRefCount));
#endif
}

void ABuildingProp_CaptureItemSpawner::HandlePickupDestroyed_Implementation()
{
    if (bPickupWasClaimed)
    {
        bPickupWasClaimed = false;
        return;
    }
#if WITH_SERVER_CODE
    RemoveItemRef();
    UE_LOG(LogFortCaptureItemSpawner, Log, TEXT("ABuildingProp_CaptureItemSpawner::HandlePickupDestroyed: %s's item is gone, %d out"), *GetName(), static_cast<int32_t>(ItemRefCount));
#endif
}

void ABuildingProp_CaptureItemSpawner::HandleItemRemoved_Implementation()
{
#if WITH_SERVER_CODE
    RemoveItemRef();
    UE_LOG(LogFortCaptureItemSpawner, Log, TEXT("ABuildingProp_CaptureItemSpawner::HandleItemRemoved: %s's item left an inventory, %d out"), *GetName(), static_cast<int32_t>(ItemRefCount));
#endif
}

// The exec (0x1E4FD00) reads its three and calls the shared empty function; the multicast's body (0x14FE140) is whole: the
// message (bShowCaptureEvents) and K2_NotifyFeedbackEvent, the Blueprint's sounds.
void ABuildingProp_CaptureItemSpawner::SendCaptureItemFeedbackEvent(const FGameplayFeedbackEventParams& EventParams, UFortItemDefinition* ItemDefinition, int32_t Quantity)
{
#if WITH_SERVER_CODE
    Reflection::FParams Params(StaticFunction_NetMulticast_NotifyFeedbackEvent(), true);
    FFortItemQuantityPair* const ItemEntry = static_cast<FFortItemQuantityPair*>(Params.GetAddress(L"ItemEntry"));
    if (ItemEntry && Params.CopyStruct(L"EventParams", &EventParams))
    {
        ItemEntry->SetItemDefinition(ItemDefinition);
        ItemEntry->Quantity = Quantity;
        Params.Call(this);
    }
#endif
}

DEFINE_FUNCTION(ABuildingProp_CaptureItemSpawner::execAddItemRef)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<int32_t*>(Z_Param__Result) = static_cast<ABuildingProp_CaptureItemSpawner*>(Context)->AddItemRef();
    P_NATIVE_END;
}

DEFINE_FUNCTION(ABuildingProp_CaptureItemSpawner::execRemoveItemRef)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<int32_t*>(Z_Param__Result) = static_cast<ABuildingProp_CaptureItemSpawner*>(Context)->RemoveItemRef();
    P_NATIVE_END;
}

DEFINE_FUNCTION(ABuildingProp_CaptureItemSpawner::execResetItemRefCount)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingProp_CaptureItemSpawner*>(Context)->ResetItemRefCount();
    P_NATIVE_END;
}

void ABuildingProp_CaptureItemSpawner::HandlePickupSpawnedHK(IFortPickupEventHandler* Interface, void*)
{
    FromInterface(Interface)->HandlePickupSpawned_Implementation();
}

void ABuildingProp_CaptureItemSpawner::HandlePickupDestroyedHK(IFortPickupEventHandler* Interface, void*)
{
    FromInterface(Interface)->HandlePickupDestroyed_Implementation();
}

void ABuildingProp_CaptureItemSpawner::HandleItemRemovedHK(IFortPickupEventHandler* Interface, void*, const void*)
{
    FromInterface(Interface)->HandleItemRemoved_Implementation();
}

void ABuildingProp_CaptureItemSpawner::SendCaptureItemFeedbackEventCall(ABuildingProp_CaptureItemSpawner* This, const FGameplayFeedbackEventParams& EventParams, UFortItemDefinition* ItemDefinition, int32_t Quantity)
{
    This->SendCaptureItemFeedbackEvent(EventParams, ItemDefinition, Quantity);
}

// 16.00's, where the empty body is inlined and there is no call to redirect.
DEFINE_FUNCTION(ABuildingProp_CaptureItemSpawner::execSendCaptureItemFeedbackEvent)
{
    FStructOnScope Z_Param_EventParams(FGameplayFeedbackEventParams::StaticStruct());
    P_STACK.StepCompiledIn<UStructProperty>(Z_Param_EventParams.GetStructMemory());
    P_GET_OBJECT(UFortItemDefinition, Z_Param_ItemDefinition);
    P_GET_PROPERTY(UIntProperty, Z_Param_Quantity);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingProp_CaptureItemSpawner*>(Context)->SendCaptureItemFeedbackEvent(*reinterpret_cast<const FGameplayFeedbackEventParams*>(Z_Param_EventParams.GetStructMemory()),
        Z_Param_ItemDefinition, Z_Param_Quantity);
    P_NATIVE_END;
}

void ABuildingProp_CaptureItemSpawner::HookNatives()
{
#if WITH_SERVER_CODE
    // Only the registry tells the device of its items.
    if (!StaticClass() || !UFortPickupInstigatorRegistryComponent::IsRestored())
    {
        return;
    }
    UFunction* const Add = FindStaticFunction_AddItemRef();
    UFunction* const Remove = FindStaticFunction_RemoveItemRef();
    UFunction* const Reset = FindStaticFunction_ResetItemRefCount();
    UFunction* const SendFeedback = FindStaticFunction_SendCaptureItemFeedbackEvent();
    if (!Add || !Remove || !Reset || !SendFeedback || !FindStaticFunction_NetMulticast_NotifyFeedbackEvent() || !Member_ItemRefCount.IsAvailable() || !Member_bPickupWasClaimed.IsAvailable()
        || !FFortItemQuantityPair::HasItemPrimaryAssetId())
    {
        UE_LOG(LogFortBuilding, Error, TEXT("Finder: ABuildingProp_CaptureItemSpawner isn't reflected as expected, a Capture Item Spawner gives its item once"));
        return;
    }
    // mov eax, [rcx+ItemRefCount]; ret
    const auto OnlyReturnsCount = [](UFunction* Function)
    {
        const auto Calls = Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(Function->GetNativeFunc()));
        const uintptr_t Body = Calls.empty() ? 0 : Calls.back().second;
        // 16.00 (CL-15685441 0x4C37690) has it inlined: P_FINISH, mov eax, [rcx+ItemRefCount]; mov [r8], eax; ret.
        const uintptr_t Exec = reinterpret_cast<uintptr_t>(Function->GetNativeFunc());
        for (uintptr_t Site = Exec; Finder::HasColdPieces() && Site < Exec + 0x18; ++Site)
        {
            if (Finder::BodyIs(Site, { 0x8B, 0x81 }) && *reinterpret_cast<const int32_t*>(Site + 2) == Member_ItemRefCount.GetOffsetChecked() && Finder::BodyIs(Site + 6, { 0x41, 0x89, 0x00, 0xC3 }))
            {
                return true;
            }
        }
        return Finder::BodyIs(Body, { 0x8B, 0x81 }) && *reinterpret_cast<const int32_t*>(Body + 2) == Member_ItemRefCount.GetOffsetChecked() && *reinterpret_cast<const uint8_t*>(Body + 6) == 0xC3;
    };
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    void* const Interface = Default ? Natives::UObject_GetInterfaceAddress(Default, UFortPickupEventHandler::StaticClass()) : nullptr;
    void** const VTable = Interface ? *static_cast<void***>(Interface) : nullptr;
    const int32_t SpawnedIndex = Finder::InterfaceImplementationIndex(UFortPickupEventHandler::FindStaticFunction_HandlePickupSpawned());
    const int32_t DestroyedIndex = Finder::InterfaceImplementationIndex(UFortPickupEventHandler::FindStaticFunction_HandlePickupDestroyed());
    const int32_t RemovedIndex = Finder::InterfaceImplementationIndex(UFortPickupEventHandler::FindStaticFunction_HandleItemRemoved());
    const bool bSlotsFound = VTable && SpawnedIndex >= 0 && DestroyedIndex >= 0 && RemovedIndex >= 0;
    // What is left of HandlePickupDestroyed, off the interface: cmp byte ptr [rcx+0Ch], 0; je; mov byte ptr [rcx+0Ch], 0; ret.
    const uint8_t ClaimedOffset = bSlotsFound ? static_cast<uint8_t>(Member_bPickupWasClaimed.GetOffsetChecked() - (static_cast<uint8_t*>(Interface) - reinterpret_cast<uint8_t*>(Default))) : 0;
    const bool bStripped = bSlotsFound && OnlyReturnsCount(Add) && OnlyReturnsCount(Remove) && Finder::ExecRunsStub(Reset)
        && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[SpawnedIndex])) && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[RemovedIndex]))
        && Finder::BodyIs(reinterpret_cast<uintptr_t>(VTable[DestroyedIndex]), { 0x80, 0x79, ClaimedOffset, 0x00, 0x74, 0x04, 0xC6, 0x41, ClaimedOffset, 0x00, 0xC3 });
    if (!bStripped)
    {
        UE_LOG(LogFortBuilding, Error, TEXT("Finder: ABuildingProp_CaptureItemSpawner's item count isn't stripped as expected (event handler slots %d, %d, %d), left alone"), SpawnedIndex, DestroyedIndex, RemovedIndex);
        return;
    }
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        return;
    }
    PickupEventHandlerInterfaceOffset = static_cast<uint8_t*>(Interface) - reinterpret_cast<uint8_t*>(Default);
    Add->SetNativeFunc(&execAddItemRef);
    Remove->SetNativeFunc(&execRemoveItemRef);
    Reset->SetNativeFunc(&execResetItemRefCount);
    Hooks::SwapVTable(L"ABuildingProp_CaptureItemSpawner::HandlePickupSpawned_Implementation", VTable, SpawnedIndex, reinterpret_cast<void*>(&HandlePickupSpawnedHK));
    Hooks::SwapVTable(L"ABuildingProp_CaptureItemSpawner::HandlePickupDestroyed_Implementation", VTable, DestroyedIndex, reinterpret_cast<void*>(&HandlePickupDestroyedHK));
    Hooks::SwapVTable(L"ABuildingProp_CaptureItemSpawner::HandleItemRemoved_Implementation", VTable, RemovedIndex, reinterpret_cast<void*>(&HandleItemRemovedHK));
    UE_LOG(LogFortBuilding, Log, TEXT("Finder: ABuildingProp_CaptureItemSpawner's item count (AddItemRef, RemoveItemRef, ResetItemRefCount: native) and its IFortPickupEventHandler (+0x%llX, slots %d, %d, %d) are stripped, restored"),
        PickupEventHandlerInterfaceOffset, SpawnedIndex, DestroyedIndex, RemovedIndex);

    uint8_t* const SendFeedbackCall = Finder::StrippedBodyCall(SendFeedback, &Finder::IsStubFunction);
    if (!SendFeedbackCall && Finder::HasColdPieces())
    {
        // Its exec (0x4C38EAC) only frees the parameters, a shared pointer in them inline.
        SendFeedback->SetNativeFunc(&execSendCaptureItemFeedbackEvent);
        UE_LOG(LogFortBuilding, Log, TEXT("Hook ABuildingProp_CaptureItemSpawner::SendCaptureItemFeedbackEvent: native"));
        return;
    }
    if (!SendFeedbackCall)
    {
        UE_LOG(LogFortBuilding, Error, TEXT("Finder: ABuildingProp_CaptureItemSpawner::SendCaptureItemFeedbackEvent's stripped call not found, a captured item isn't announced"));
        return;
    }
    Hooks::RedirectCall(L"ABuildingProp_CaptureItemSpawner::SendCaptureItemFeedbackEvent", SendFeedbackCall, reinterpret_cast<void*>(&SendCaptureItemFeedbackEventCall));
    UE_LOG(LogFortBuilding, Log, TEXT("Finder: ABuildingProp_CaptureItemSpawner::SendCaptureItemFeedbackEvent (call at 0x%llX) is stripped, restored"), reinterpret_cast<uintptr_t>(SendFeedbackCall) - Finder::ImageBase());
#endif
}
