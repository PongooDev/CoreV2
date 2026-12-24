#include "pch.h"
#include "Items/InventoryManagementLibrary.h"

#include "Finder.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortPickup.h"
#include "Logging/LogMacros.h"
#include "Pawns/FortAIPawn.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);

bool UInventoryManagementLibrary::GiveItemEntryToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface> InventoryOwner, const FFortItemEntry& ItemEntry)
{
#if WITH_SERVER_CODE
    // 14.10: a dying Gorger or Gatherer gives itself its loot before it drops everything (NPC_Pawn_Parent).
    if (AFortAIPawn* const AIPawn = Cast<AFortAIPawn>(InventoryOwner.GetObject()))
    {
        AFortInventory* const Inventory = AIPawn->GetWorldInventory();
        return Inventory && Inventory->AddWorldItemCopy(nullptr, ItemEntry, ItemEntry.Count, -1, nullptr) > 0;
    }
    AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(InventoryOwner.GetObject());
    return PlayerController && AFortPickup::GiveItemEntryToPlayer(PlayerController, ItemEntry);
#else
    return false;
#endif
}

bool UInventoryManagementLibrary::GiveItemEntryToInventoryOwnerHK(TScriptInterface<IFortInventoryOwnerInterface>* InventoryOwner, const FFortItemEntry* ItemEntry)
{
    return InventoryOwner && ItemEntry && GiveItemEntryToInventoryOwner(*InventoryOwner, *ItemEntry);
}

static bool CallsStub(uintptr_t Function)
{
    for (const auto& [Call, Target] : Finder::DecodedDirectCalls(Function))
    {
        if (Finder::IsStubFunction(Target))
        {
            return true;
        }
    }
    return false;
}

// 13.40 (CL-14113327): UFortItemEntryComponent::AddItemToInventoryOwner (0x2273930; 21.40 0x14983CDF0) checks that it has an item and calls
// GiveItemEntryToInventoryOwner, which the build stripped to the shared return stub (0x91DA70), as the UFunction's own exec does
// (0x3192790). The same on 13.20 (0x2181A80, 0x307B370) and 13.30 (0x21EB260, 0x30F7840). A thrown Gas Can keeps its item in that
// component: BGA_Petrol_Pickup, which doesn't read the result, destroyed the can and the item was gone.
void UInventoryManagementLibrary::HookNatives()
{
#if WITH_SERVER_CODE
    UFunction* const Give = FindStaticFunction_GiveItemEntryToInventoryOwner();
    UFunction* const Add = UFortItemEntryComponent::FindStaticFunction_AddItemToInventoryOwner();
    if (uint8_t* const Call = Give ? Finder::StrippedBodyCall(Give, &Finder::IsStubFunction) : nullptr)
    {
        Hooks::RedirectCall(L"UInventoryManagementLibrary::GiveItemEntryToInventoryOwner", Call, reinterpret_cast<void*>(&GiveItemEntryToInventoryOwnerHK));
    }
    uint8_t* const AddCall = Add ? Finder::ImplementationCall(Add) : nullptr;
    const uintptr_t AddBody = AddCall ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(AddCall), 1, 5) : 0;
    if (uint8_t* const Call = AddBody && !Finder::IsStubFunction(AddBody) ? Finder::StrippedCallIn(AddBody, &Finder::IsStubFunction) : nullptr)
    {
        Hooks::RedirectCall(L"UFortItemEntryComponent::AddItemToInventoryOwner -> GiveItemEntryToInventoryOwner", Call, reinterpret_cast<void*>(&GiveItemEntryToInventoryOwnerHK));
    }
    else if (AddBody && !Finder::IsStubFunction(AddBody) && !CallsStub(AddBody))
    {
        UE_LOG(LogFort, Log, TEXT("UFortItemEntryComponent::AddItemToInventoryOwner gives its item itself, nothing to restore"));
    }
    else if (Add)
    {
        UE_LOG(LogFort, Error, TEXT("Finder: UFortItemEntryComponent::AddItemToInventoryOwner's stripped give not found, a thrown Gas Can is lost when it is picked up"));
    }
#endif
}
