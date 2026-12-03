#include "pch.h"
#include "Building/BuildingProp_CaptureArea.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Packed.h"
#include "Player/FortPlayerController.h"
#include "UObject/Class.h"

#include <cstring>

DEFINE_LOG_CATEGORY_STATIC(LogFortCaptureArea, Log, All);

// 11.00 (CL-9603448) strips the item half of the device. The execs are intact and read the parameters (the item list by
// reference, AddedScore through the frame's MostRecentPropertyAddress), then call bodies the build folded to nothing:
// execCaptureItemsFromPickup 0x7FF6FA36DDE0 calls 0x7FF6F9A0F960 ("mov dword ptr [r9], 0; xor eax, eax; ret"),
// execCaptureItemsFromPlayer 0x7FF6FA36DF20 calls 0x7FF6F9A0F970 ("mov rax, [rsp+28h]; mov dword ptr [rax], 0; xor eax,
// eax; ret"), execRemoveItemsFromPlayer 0x7FF6FA36EBA0 calls the shared empty function. 10.40 and 12.41 are stripped the
// same way and the 21.40 PDB has only the UFunction names, so the bodies below are Core's best guess from the Blueprint.
int32_t ABuildingProp_CaptureArea::CaptureItemsFromPickup(const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPickup* Pickup, int32_t& AddedScore)
{
    AddedScore = 0;
#if WITH_SERVER_CODE
    if (!Pickup)
    {
        return 0;
    }
    // Core's guess: the pickup's whole stack counts when its item is one of the filter's; the Blueprint destroys it then.
    const FFortItemEntry& Entry = Pickup->PrimaryPickupItemEntry;
    UFortWorldItemDefinition* const ItemDefinition = static_cast<UFortWorldItemDefinition*>(Entry.ItemDefinition);
    if (!ItemDefinition || !ItemsToCapture.Contains(ItemDefinition))
    {
        return 0;
    }
    const int32_t Captured = Entry.Count > 0 ? Entry.Count : 1;
    UE_LOG(LogFortCaptureArea, Log, TEXT("ABuildingProp_CaptureArea::CaptureItemsFromPickup: %s captured %d %s"), *GetName(), Captured, *ItemDefinition->GetName());
    return Captured;
#else
    return 0;
#endif
}

int32_t ABuildingProp_CaptureArea::CaptureItemsFromPlayer(bool bRemoveOnFound, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController, int32_t& AddedScore)
{
    AddedScore = 0;
#if WITH_SERVER_CODE
    if (!PlayerController)
    {
        return 0;
    }
    // Core's guess: every item of the filter's the player holds counts; ConsumeItemOnScoring takes them.
    int32_t Captured = 0;
    for (UFortWorldItemDefinition* ItemDefinition : ItemsToCapture)
    {
        if (!ItemDefinition)
        {
            continue;
        }
        Captured += bRemoveOnFound ? UFortKismetLibrary::K2_RemoveItemFromPlayer(PlayerController, ItemDefinition, -1, true) : PlayerController->GetItemQuantity(ItemDefinition);
    }
    if (Captured > 0)
    {
        UE_LOG(LogFortCaptureArea, Log, TEXT("ABuildingProp_CaptureArea::CaptureItemsFromPlayer: %s captured %d item(s) from %s%s"), *GetName(), Captured, *PlayerController->GetName(), bRemoveOnFound ? TEXT(", taken") : TEXT(""));
    }
    return Captured;
#else
    return 0;
#endif
}

void ABuildingProp_CaptureArea::RemoveItemsFromPlayer(const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    if (!PlayerController)
    {
        return;
    }
    int32_t Removed = 0;
    for (UFortWorldItemDefinition* ItemDefinition : ItemsToCapture)
    {
        if (ItemDefinition)
        {
            Removed += UFortKismetLibrary::K2_RemoveItemFromPlayer(PlayerController, ItemDefinition, -1, true);
        }
    }
    if (Removed > 0)
    {
        UE_LOG(LogFortCaptureArea, Log, TEXT("ABuildingProp_CaptureArea::RemoveItemsFromPlayer: %s took %d item(s) from %s"), *GetName(), Removed, *PlayerController->GetName());
    }
#endif
}

int32_t ABuildingProp_CaptureArea::CaptureItemsFromPickupCall(ABuildingProp_CaptureArea* This, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPickup* Pickup, int32_t& AddedScore)
{
    return This->CaptureItemsFromPickup(ItemsToCapture, Pickup, AddedScore);
}

int32_t ABuildingProp_CaptureArea::CaptureItemsFromPlayerCall(ABuildingProp_CaptureArea* This, bool bRemoveOnFound, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController, int32_t& AddedScore)
{
    return This->CaptureItemsFromPlayer(bRemoveOnFound, ItemsToCapture, PlayerController, AddedScore);
}

void ABuildingProp_CaptureArea::RemoveItemsFromPlayerCall(ABuildingProp_CaptureArea* This, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController)
{
    This->RemoveItemsFromPlayer(ItemsToCapture, PlayerController);
}

namespace
{
#if WITH_SERVER_CODE
    bool BodyIs(uintptr_t Function, std::initializer_list<uint8_t> Bytes)
    {
        return Function && std::memcmp(reinterpret_cast<const void*>(Function), Bytes.begin(), Bytes.size()) == 0;
    }

    // The exec's direct call into its stripped body: the one call whose target Stripped accepts.
    uint8_t* StrippedBodyCall(UFunction* Function, bool (*Stripped)(uintptr_t))
    {
        const uintptr_t Exec = Function ? reinterpret_cast<uintptr_t>(Function->GetNativeFunc()) : 0;
        const uintptr_t End = Exec ? Finder::FunctionEnd(Exec) : 0;
        if (!Exec || !End || End - Exec > 0x300)
        {
            return nullptr;
        }
        uint8_t* Site = nullptr;
        for (const auto& [Call, Target] : Finder::DecodedDirectCalls(Exec))
        {
            if (Stripped(Target))
            {
                if (Site)
                {
                    return nullptr;
                }
                Site = reinterpret_cast<uint8_t*>(Call);
            }
        }
        return Site;
    }

    void RedirectStrippedBody(UFunction* Function, bool (*Stripped)(uintptr_t), void* Body, const wchar_t* Name)
    {
        if (!Function)
        {
            Log::Error(L"Finder: {} not found", Name);
            return;
        }
        uint8_t* const Call = StrippedBodyCall(Function, Stripped);
        if (!Call)
        {
            Log::Info(L"Finder: {} is native in this build", Name);
            return;
        }
        Hooks::RedirectCall(Name, Call, Body);
        Log::Info(L"Finder: {}'s body (call at 0x{:X}) is stripped, restored", Name, reinterpret_cast<uintptr_t>(Call) - Finder::ImageBase());
    }
#endif
}

void ABuildingProp_CaptureArea::HookCallSites()
{
#if WITH_SERVER_CODE
    // 11.00 on: Core restores the device's item capture from 11.00 (the build in development); 10.40 and older keep the build's.
    if (Packed::Changelist() < 9562734 || !StaticClass())
    {
        return;
    }
    RedirectStrippedBody(FindStaticFunction_CaptureItemsFromPickup(), [](uintptr_t Target) { return BodyIs(Target, { 0x41, 0xC7, 0x01, 0x00, 0x00, 0x00, 0x00, 0x33, 0xC0, 0xC3 }); },
        reinterpret_cast<void*>(&CaptureItemsFromPickupCall), L"ABuildingProp_CaptureArea::CaptureItemsFromPickup");
    RedirectStrippedBody(FindStaticFunction_CaptureItemsFromPlayer(), [](uintptr_t Target) { return BodyIs(Target, { 0x48, 0x8B, 0x44, 0x24, 0x28, 0xC7, 0x00, 0x00, 0x00, 0x00, 0x00, 0x33, 0xC0, 0xC3 }); },
        reinterpret_cast<void*>(&CaptureItemsFromPlayerCall), L"ABuildingProp_CaptureArea::CaptureItemsFromPlayer");
    RedirectStrippedBody(FindStaticFunction_RemoveItemsFromPlayer(), [](uintptr_t Target) { return Finder::IsStubFunction(Target); },
        reinterpret_cast<void*>(&RemoveItemsFromPlayerCall), L"ABuildingProp_CaptureArea::RemoveItemsFromPlayer");
#endif
}
