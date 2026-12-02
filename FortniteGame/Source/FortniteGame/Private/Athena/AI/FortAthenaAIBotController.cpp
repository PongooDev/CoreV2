#include "pch.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/FortAthenaAIBotCustomizationData.h"
#include "Finder.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Pawns/FortPawn.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

void AFortAthenaAIBotController::SetStartupInventory(UFortAthenaAIBotInventoryItems* InStartupInventory)
{
#if WITH_SERVER_CODE
    SetStartupInventoryOG(this, InStartupInventory);
    AFortInventory* BotInventory = Inventory;
    UFortAthenaAIBotInventoryItems* Items = Cast<UFortAthenaAIBotInventoryItems>(StartupInventory);
    UAthenaPickaxeItemDefinition* Pickaxe = CosmeticLoadoutBC.Pickaxe;
    UFortWeaponItemDefinition* PickaxeWeapon = Pickaxe ? Pickaxe->WeaponDefinition : nullptr;

    // The body's list: the loadout pickaxe's weapon; then the startup inventory, whose harvesting tool (the default
    // pickaxe) a loadout pickaxe replaces.
    TArray<UFortWorldItemDefinition*> ItemsToGive;
    if (PickaxeWeapon)
    {
        ItemsToGive.Add(PickaxeWeapon);
    }
    static UClass* const MeleeClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortWeaponMeleeItemDefinition");
    for (int32_t Index = 0; Items && Index < Items->Items.Num(); ++Index)
    {
        UFortWorldItemDefinition* Item = Cast<UFortWorldItemDefinition>(Items->Items[Index]);
        if (!Item || (PickaxeWeapon && MeleeClass && reinterpret_cast<UObject*>(Item)->IsA(MeleeClass)))
        {
            continue;
        }
        if (!PickaxeWeapon && MeleeClass && reinterpret_cast<UObject*>(Item)->IsA(MeleeClass))
        {
            PickaxeWeapon = Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(Item));
        }
        ItemsToGive.Add(Item);
    }

    FGuid PickaxeGuid;
    for (int32_t Index = 0; BotInventory && Index < ItemsToGive.Num(); ++Index)
    {
        UFortWorldItemDefinition* ItemDefinition = ItemsToGive[Index];
        UFortWorldItem* WorldItem = Cast<UFortWorldItem>(ItemDefinition->CreateTemporaryItemInstanceBP(1, ItemDefinition->MinLevel));
        if (!WorldItem)
        {
            continue;
        }
        FFortItemEntry& Entry = WorldItem->ItemEntry;
        Entry.LoadFullClip();
        BotInventory->AddWorldItem(WorldItem);
        if (static_cast<UFortWorldItemDefinition*>(PickaxeWeapon) == ItemDefinition)
        {
            PickaxeGuid = Entry.ItemGuid;
        }
    }

    // A player's pawn starts with the pickaxe in hand; the bot's too, so it isn't empty-handed until its tree first
    // picks a weapon.
    AFortPawn* BotPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Pawn)));
    AFortWeapon* Equipped = BotPawn && PickaxeWeapon ? BotPawn->EquipWeaponDefinition(PickaxeWeapon, PickaxeGuid.IsValid() ? PickaxeGuid : FGuid::NewGuid()) : nullptr;

    static int32_t Logged = 0;
    if (Logged < 3)
    {
        ++Logged;
        Log::Info(L"Phoebe: {} starts with {} item(s){}, pickaxe {} {}", GetName().ToStdString(), BotInventory ? ItemsToGive.Num() : 0, BotInventory ? L"" : L" (it has no inventory)",
            PickaxeWeapon ? reinterpret_cast<UObject*>(PickaxeWeapon)->GetName().ToStdString() : L"none", Equipped ? L"in hand" : L"not equipped");
    }
#endif
}

void AFortAthenaAIBotController::SetStartupInventoryCall(AFortAthenaAIBotController* This, UFortAthenaAIBotInventoryItems* InStartupInventory)
{
    This->SetStartupInventory(InStartupInventory);
}

void AFortAthenaAIBotController::HookCallSite(uint8_t* Call)
{
    SetStartupInventoryOG = reinterpret_cast<decltype(SetStartupInventoryOG)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Call), 1, 5));
    Hooks::RedirectCall(L"AFortAthenaAIBotController::SetStartupInventory", Call, reinterpret_cast<void*>(&SetStartupInventoryCall));
}
