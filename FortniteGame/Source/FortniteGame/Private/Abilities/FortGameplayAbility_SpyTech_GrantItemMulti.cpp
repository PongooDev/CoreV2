#include "pch.h"
#include "Abilities/FortGameplayAbility_SpyTech_GrantItemMulti.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortInventoryOwnerInterface.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"
#include "UObject/ScriptInterface.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortSpyTech, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortSpyTech)

static void (*GrantItemsNative)(UFortGameplayAbility_SpyTech_GrantItemMulti* This) = nullptr;

static int32_t CountHeld(AFortInventory* Inventory, const UFortItemDefinition* Item)
{
    int32_t Count = 0;
    for (UFortWorldItem* Held : static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances)
    {
        if (Held && static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Held->ItemEntry).ItemDefinition) == Item)
        {
            Count += static_cast<int32_t>(static_cast<FFortItemEntry&>(Held->ItemEntry).Count);
        }
    }
    return Count;
}

void UFortGameplayAbility_SpyTech_GrantItemMulti::GrantItems()
{
#if WITH_SERVER_CODE
    // The build's body (13.40 0x1B547F0; the same on 12.61, 13.00, 13.20 and 13.30) loads the table and the items, evaluates each row's
    // NumberOfItemsToGrant and drops the result, and takes the items bRemoveExistingBeforeGrant names: only the give is
    // stripped. While something isn't loaded it streams it in and calls itself again.
    TAssetPtr<UDataTable>& TablePtr = Reflection::AccessMember<TAssetPtr<UDataTable>>(this, Member_GrantableItemListTable);
    AFortPlayerController* const PlayerController = static_cast<AFortPlayerControllerAthena*>(FortPlayerController);
    TScriptInterface<IFortInventoryOwnerInterface> InventoryOwner(PlayerController, nullptr);
    AFortInventory* Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    if (!PlayerController)
    {
        // Core's: Epic's bots (13.00+) hold their items on a controller the body doesn't know. 13.40's Shuffle gives them this
        // ability too (bApplyToAIPawns), and a rocket launcher is no weapon they have infinite ammo for.
        AFortPawn* const Pawn = GetActivatingPawn();
        UObject* const Controller = Pawn ? reinterpret_cast<UObject*>(static_cast<AController*>(Pawn->Controller)) : nullptr;
        UClass* const OwnerInterface = UFortInventoryOwnerInterface::StaticClass();
        IFortInventoryOwnerInterface* const Interface = Controller && OwnerInterface && Natives::UObject_GetInterfaceAddress && Natives::IFortInventoryOwnerInterface_GetWorldInventoryIndex >= 0
            ? static_cast<IFortInventoryOwnerInterface*>(Natives::UObject_GetInterfaceAddress(Controller, OwnerInterface)) : nullptr;
        if (Interface)
        {
            InventoryOwner = TScriptInterface<IFortInventoryOwnerInterface>(Controller, Interface);
            Inventory = Interface->GetWorldInventory();
            TablePtr.LoadSynchronous();
        }
    }
    UDataTable* const Table = Inventory ? TablePtr.Get() : nullptr;
    if (!Table)
    {
        GrantItemsNative(this);
        return;
    }

    TArray<const FGrantItemMultiData*> Rows;
    for (auto& Pair : Table->GetRowMap())
    {
        const FGrantItemMultiData* const Row = reinterpret_cast<const FGrantItemMultiData*>(Pair.Value);
        const UFortItemDefinition* const Item = Row ? static_cast<const TAssetPtr<UFortItemDefinition>&>(Row->ItemToGrant).LoadSynchronous() : nullptr;
        if (Item && (!Row->bRequiresPreviousInstance || CountHeld(Inventory, Item) > 0))
        {
            Rows.Add(Row);
        }
    }
    GrantItemsNative(this);
    for (const FGrantItemMultiData* Row : Rows)
    {
        UFortWorldItemDefinition* const Item = Cast<UFortWorldItemDefinition>(static_cast<const TAssetPtr<UFortItemDefinition>&>(Row->ItemToGrant).Get());
        if (!Item)
        {
            continue;
        }
        // Only what fits: GiveItemToInventoryOwner drops the rest at the pawn, and this runs every few seconds.
        const int32_t Room = Inventory->GetMaxStackSize(Item) - CountHeld(Inventory, Item);
        const int32_t Number = FMath::Min(static_cast<int32_t>(static_cast<const FScalableFloat&>(Row->NumberOfItemsToGrant).GetValueAtLevel(0.0f)), Room);
        if (Number > 0)
        {
            UFortKismetLibrary::GiveItemToInventoryOwner(InventoryOwner, Item, Number, false);
        }
    }
    static int32_t Logged = 0;
    if (Logged < 6)
    {
        ++Logged;
        UE_LOG(LogFortSpyTech, Log, TEXT("GrantItems: %s gives %s %d kinds of %s"), *GetName(), *InventoryOwner.GetObject()->GetName(), Rows.Num(), *Table->GetName());
    }
#endif
}

void UFortGameplayAbility_SpyTech_GrantItemMulti::GrantItemsHK(UFortGameplayAbility_SpyTech_GrantItemMulti* This)
{
    if (This)
    {
        This->GrantItems();
    }
}

void UFortGameplayAbility_SpyTech_GrantItemMulti::HookCallSites()
{
#if WITH_SERVER_CODE
    const UFunction* const Function = StaticClass() ? FindStaticFunction_GrantItems() : nullptr;
    if (!Function || !Member_GrantableItemListTable.IsAvailable() || !FGrantItemMultiData::IsAvailable())
    {
        return;
    }
    uintptr_t Body = 0;
    std::vector<uintptr_t> Calls;
    std::vector<uintptr_t> Leas;
    if (!Finder::ResolveSpyTechGrantItemsSites(Function, FGrantItemMultiData::ItemToGrantOffset(), FGrantItemMultiData::NumberOfItemsToGrantOffset(), Body, Calls, Leas))
    {
        UE_LOG(LogFortSpyTech, Warning, TEXT("Finder: UFortGameplayAbility_SpyTech_GrantItemMulti::GrantItems isn't found or its give isn't dropped, left as the build has it"));
        return;
    }
    // The body does everything but the give: each of the build's own calls, and the timer and load callbacks, come here first.
    GrantItemsNative = reinterpret_cast<void (*)(UFortGameplayAbility_SpyTech_GrantItemMulti*)>(Body);
    for (const uintptr_t Call : Calls)
    {
        Hooks::RedirectCall(L"UFortGameplayAbility_SpyTech_GrantItemMulti::GrantItems", reinterpret_cast<uint8_t*>(Call), reinterpret_cast<void*>(&GrantItemsHK));
    }
    for (const uintptr_t Lea : Leas)
    {
        Hooks::RedirectAddress(L"UFortGameplayAbility_SpyTech_GrantItemMulti::GrantItems", reinterpret_cast<uint8_t*>(Lea), reinterpret_cast<void*>(&GrantItemsHK));
    }
#endif
}
