#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_ItemPromotion.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/Mutators/FortAthenaMutator_Titanium.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Pawns/FortPawn.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "Weapons/FortWeapon.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortItemPromotion, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortItemPromotion)

static uint8_t (*ItemPromotionHandleRespawnPlayerAfterDeath)(AFortAthenaMutator_ItemPromotion* This, bool* bOutHandled, AController* Controller, bool bEnterSkydiving) = nullptr;
static int32_t HandleRespawnPlayerAfterDeathIndex = -1;

static UFortWeaponItemDefinition* FindUpgradedWeapon(UDataTable* UpgradeTable, const UFortWeaponItemDefinition* Weapon)
{
    const uint8_t Vertical = static_cast<uint8_t>(EFortWeaponUpgradeDirection::GetVertical());
    for (auto& Pair : UpgradeTable->GetRowMap())
    {
        const FWeaponUpgradeItemRow* const Row = reinterpret_cast<const FWeaponUpgradeItemRow*>(Pair.Value);
        if (Row && Row->CurrentWeaponDef == Weapon && Row->Direction == Vertical)
        {
            return Row->UpgradedWeaponDef;
        }
    }
    return nullptr;
}

// Best guess, the body is gone from every build: one weapon at random, all of them with bPromoteAllItemsOnRespawn. The new
// one comes loaded, as the upgrade bench's (ABuildingItemWeaponUpgradeActor).
void AFortAthenaMutator_ItemPromotion::PromoteItems(AFortPlayerControllerAthena* PlayerController)
{
#if WITH_SERVER_CODE
    AFortInventory* const Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    if (Role != ROLE_Authority || !Inventory || !UpgradeTable)
    {
        return;
    }
    const FGameplayTagContainer& ValidTags = ValidWeaponTags;
    TArray<FGuid> Items;
    TArray<UFortWeaponItemDefinition*> Upgrades;
    for (UFortWorldItem* const Item : static_cast<TArray<UFortWorldItem*>&>(static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances))
    {
        const FFortItemEntry* const Entry = Item ? &static_cast<const FFortItemEntry&>(Item->ItemEntry) : nullptr;
        UFortWeaponItemDefinition* const Weapon = Entry ? Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition)) : nullptr;
        if (!Weapon || !static_cast<const FGameplayTagContainer&>(Weapon->GameplayTags).HasAny(ValidTags))
        {
            continue;
        }
        UFortWeaponItemDefinition* const Upgrade = FindUpgradedWeapon(UpgradeTable, Weapon);
        if (Upgrade && Upgrade->GetRarity() <= HighestUpgradeTier)
        {
            Items.Add(Entry->ItemGuid);
            Upgrades.Add(Upgrade);
        }
    }
    const int32_t NumItems = Items.Num();
    const bool bAll = bPromoteAllItemsOnRespawn.GetValueAtLevel(0.0f) > 0.0f;
    const int32_t First = bAll || NumItems == 0 ? 0 : FMath::RandHelper(NumItems);
    const int32_t Last = bAll ? NumItems : FMath::Min(First + 1, NumItems);
    for (int32_t Index = First; Index < Last; ++Index)
    {
        if (UFortKismetLibrary::K2_RemoveItemFromPlayerByGuid(PlayerController, Items[Index], -1, true) > 0)
        {
            UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, Upgrades[Index], 1, true, 1, true);
            UE_LOG(LogFortItemPromotion, Log, TEXT("%s comes back with %s (one of %d weapons to promote)"), *PlayerController->GetName(), *Upgrades[Index]->GetName(), NumItems);
        }
    }
    if (NumItems == 0)
    {
        UE_LOG(LogFortItemPromotion, Log, TEXT("%s comes back and has no weapon to promote"), *PlayerController->GetName());
    }
#endif
}

UFortWeaponItemDefinition* AFortAthenaMutator_ItemPromotion::GetModifiedItemDefinitionFromTable(UFortWeaponItemDefinition* ItemDefinition, uint8_t Tier)
{
    const uint8_t Vertical = static_cast<uint8_t>(EFortWeaponUpgradeDirection::GetVertical());
    UFortWeaponItemDefinition* Definition = UpgradeTable ? ItemDefinition : nullptr;
    // A family has one row per step between two rarities, so a table that loops ends here too.
    for (int32_t Step = 0; Definition && Step < 16; ++Step)
    {
        const uint8_t Rarity = Definition->GetRarity();
        UFortWeaponItemDefinition* Next = nullptr;
        bool bInTable = false;
        for (auto& Pair : UpgradeTable->GetRowMap())
        {
            const FWeaponUpgradeItemRow* const Row = reinterpret_cast<const FWeaponUpgradeItemRow*>(Pair.Value);
            if (!Row || Row->Direction != Vertical)
            {
                continue;
            }
            if (Row->CurrentWeaponDef == Definition)
            {
                bInTable = true;
                Next = Tier > Rarity ? static_cast<UFortWeaponItemDefinition*>(Row->UpgradedWeaponDef) : Next;
            }
            else if (Row->UpgradedWeaponDef == Definition)
            {
                bInTable = true;
                Next = Tier < Rarity ? static_cast<UFortWeaponItemDefinition*>(Row->CurrentWeaponDef) : Next;
            }
        }
        if (Rarity == Tier)
        {
            return bInTable ? Definition : nullptr;
        }
        Definition = Next;
    }
    return nullptr;
}

bool AFortAthenaMutator_ItemPromotion::SetItemToTier(AFortPlayerControllerAthena* PlayerController, UFortWorldItem* Item, uint8_t Tier)
{
#if WITH_SERVER_CODE
    AFortInventory* const Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    const FFortItemEntry* const Entry = Inventory && Item ? &static_cast<const FFortItemEntry&>(Item->ItemEntry) : nullptr;
    UFortWeaponItemDefinition* const Weapon = Entry ? Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition)) : nullptr;
    UFortWeaponItemDefinition* const Modified = Weapon ? GetModifiedItemDefinitionFromTable(Weapon, Tier) : nullptr;
    if (!Modified || Modified == Weapon)
    {
        return false;
    }
    const FGuid ItemGuid = Entry->ItemGuid;
    const int32_t LoadedAmmo = Entry->LoadedAmmo;
    const AFortPawn* const Pawn = PlayerController->MyFortPawn;
    const AFortWeapon* const HeldWeapon = Pawn ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
    const bool bHeld = HeldWeapon && static_cast<FGuid>(HeldWeapon->ItemEntryGuid) == ItemGuid;
    if (UFortKismetLibrary::K2_RemoveItemFromPlayerByGuid(PlayerController, ItemGuid, -1, true) <= 0)
    {
        return false;
    }
    TArray<UFortWorldItem*>& Instances = static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances;
    const TArray<UFortWorldItem*> Before = Instances;
    UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, Modified, 1, false, 1, true);
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        UFortWorldItem* const NewItem = Instances[Index] && !Before.Contains(Instances[Index]) ? Instances[Index] : nullptr;
        const FFortItemEntry* const NewEntry = NewItem ? &static_cast<const FFortItemEntry&>(NewItem->ItemEntry) : nullptr;
        if (!NewEntry || static_cast<UFortItemDefinition*>(NewEntry->ItemDefinition) != Modified)
        {
            continue;
        }
        const FGuid NewGuid = NewEntry->ItemGuid;
        Inventory->UpdateWorldItemLoadedAmmo(NewItem, FMath::Min(LoadedAmmo, static_cast<int32_t>(NewEntry->LoadedAmmo)));
        // A weapon in hand is followed by its better one, as UFortKismetLibrary::UpgradeAllWeaponsVerticalToRarity does.
        if (bHeld && AFortPlayerController::FindStaticFunction_ClientEquipItem())
        {
            PlayerController->ClientEquipItem(NewGuid, true);
        }
        break;
    }
    UE_LOG(LogFortItemPromotion, Log, TEXT("%s's %s becomes %s"), *PlayerController->GetName(), *Weapon->GetName(), *Modified->GetName());
    return true;
#else
    return false;
#endif
}

uint8_t AFortAthenaMutator_ItemPromotion::FortGameModeAthena_HandleRespawnPlayerAfterDeathHK(AFortAthenaMutator_ItemPromotion* This, bool* bOutHandled, AController* Controller, bool bEnterSkydiving)
{
    This->PromoteItems(Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller)));
    return ItemPromotionHandleRespawnPlayerAfterDeath(This, bOutHandled, Controller, bEnterSkydiving);
}

int32_t AFortAthenaMutator_ItemPromotion::GetHandleRespawnPlayerAfterDeathIndex()
{
    return HandleRespawnPlayerAfterDeathIndex;
}

void AFortAthenaMutator_ItemPromotion::HookVTables(int32_t HandleRespawnPlayerAfterDeathSlot)
{
#if WITH_SERVER_CODE
    UObject* const Default = IsAvailable() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default || ItemPromotionHandleRespawnPlayerAfterDeath)
    {
        return;
    }
    if (HandleRespawnPlayerAfterDeathSlot < 0)
    {
        HandleRespawnPlayerAfterDeathSlot = Finder::HandleRespawnPlayerAfterDeathIndex(AFortPlayerControllerAthena::FindStaticFunction_RespawnPlayerAfterDeath());
    }
    HandleRespawnPlayerAfterDeathIndex = HandleRespawnPlayerAfterDeathSlot;
    if (HandleRespawnPlayerAfterDeathSlot < 0 || !FWeaponUpgradeItemRow::IsAvailable() || !UFortItemDefinition::HasRarity())
    {
        UE_LOG(LogFortItemPromotion, Warning, TEXT("Finder: FortGameModeAthena_HandleRespawnPlayerAfterDeath's slot (0x%X) or the upgrade table's row not found, the weapons of who respawns aren't promoted"),
            HandleRespawnPlayerAfterDeathSlot);
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    void** const BaseVTable = *reinterpret_cast<void***>(AFortAthenaMutator::StaticClass()->GetDefaultObject(false));
    if (VTable[HandleRespawnPlayerAfterDeathSlot] != BaseVTable[HandleRespawnPlayerAfterDeathSlot])
    {
        UE_LOG(LogFortItemPromotion, Log, TEXT("Finder: AFortAthenaMutator_ItemPromotion has a respawn handler of its own (slot 0x%X), left alone"), HandleRespawnPlayerAfterDeathSlot);
        return;
    }
    ItemPromotionHandleRespawnPlayerAfterDeath = reinterpret_cast<decltype(ItemPromotionHandleRespawnPlayerAfterDeath)>(VTable[HandleRespawnPlayerAfterDeathSlot]);
    Hooks::SwapVTable(L"AFortAthenaMutator_ItemPromotion::FortGameModeAthena_HandleRespawnPlayerAfterDeath", VTable, HandleRespawnPlayerAfterDeathSlot,
        reinterpret_cast<void*>(&FortGameModeAthena_HandleRespawnPlayerAfterDeathHK));
#endif
}
