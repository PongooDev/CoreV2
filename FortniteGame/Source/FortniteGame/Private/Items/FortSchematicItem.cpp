#include "pch.h"
#include "Items/FortSchematicItem.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Items/FortQuickBars.h"
#include "Items/FortSchematicItemDefinition.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/NumericLimits.h"
#include "Missions/FortItemCollectedParams.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "Player/FortPlayerController.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortInventory, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortInventory)

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);

void FFortItemQuantityPair::SetItemDefinition(UFortItemDefinition* InItemDefinition)
{
    ItemPrimaryAssetId = UKismetSystemLibrary::GetPrimaryAssetIdFromObject(reinterpret_cast<UObject*>(InItemDefinition));
}

UFortItemDefinition* FFortItemQuantityPair::LoadItemDefinition() const
{
    if (Member_ItemDefinition.IsAvailable())
    {
        const TAssetPtr<UFortItemDefinition>& Item = ItemDefinition;
        if (UFortItemDefinition* Loaded = Item.LoadSynchronous())
        {
            return Loaded;
        }
    }
    // Builds with both (6.x) may fill only the id. 10.40+ has only the id: the asset manager's path for it, loaded
    // (UKismetSystemLibrary's lookup, as LoadAccolade does). Reading the gone ItemDefinition was a Fatal that took the server down on an 11.00 STW craft (#870).
    if (!Member_ItemPrimaryAssetId.IsAvailable())
    {
        return nullptr;
    }
    const FString Path = UKismetSystemLibrary::GetSoftObjectReferenceFromPrimaryAssetId(ItemPrimaryAssetId);
    UObject* Loaded = Path.Len() > 0 ? LoadObject<UObject>(nullptr, *Path) : nullptr;
    return Cast<UFortItemDefinition>(Loaded);
}

bool UFortAlterableItem::GetActiveAlterationTemplateIds(TArray<FString>& OutTemplateIds, TArray<UObject*>& OutDefinitions, int32_t PretendLevel) const
{
    if (!Member_Alterations.IsAvailable() || !Member_AlterationInstances.IsAvailable() || !FFortItemEntry::HasAlterations())
    {
        return false;
    }

    const TArray<FString>& TemplateIds = Alterations;
    const TArray<UObject*>& Instances = AlterationInstances;
    const TArray<UObject*> Active = GetActiveAlterations(PretendLevel);
    for (UObject* Definition : Active)
    {
        for (int32_t Index = 0; Definition && Index < Instances.Num() && Index < TemplateIds.Num(); ++Index)
        {
            if (Instances[Index] == Definition)
            {
                OutTemplateIds.Add(TemplateIds[Index]);
                OutDefinitions.Add(Definition);
                break;
            }
        }
    }
    return true;
}

void UFortSchematicItem::GetSchematicRequirements(TStructArray<FSchematicRequirement>& Requirements) const
{
    Reflection::FParams Params(StaticFunction_GetSchematicRequirements());
    if (Params.Call(const_cast<UFortSchematicItem*>(this)))
    {
        Params.Relocate(L"Requirements", &Requirements, sizeof(FScriptArray));
    }
}

FRecipe* UFortSchematicItem::GetSchematicRecipe(Reflection::FParams& Recipe) const
{
    return Recipe.Call(const_cast<UFortSchematicItem*>(this)) ? static_cast<FRecipe*>(Recipe.GetAddress(L"ReturnValue")) : nullptr;
}

int32_t UFortSchematicItem::GetSchematicQuantityProduced() const
{
    Reflection::FParams Params(StaticFunction_GetSchematicQuantityProduced());
    return Params.Call(const_cast<UFortSchematicItem*>(this)) ? Params.Take<int32_t>(L"ReturnValue") : 0;
}

bool UFortSchematicItem::TakesRequestedTier()
{
    static const bool bTakesTier = []
    {
        UFunction* Rpc = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerController:ServerCraftSchematic");
        return Rpc && Rpc->FindPropertyByName(FName(L"RequestedTier", FNAME_Find)) != nullptr;
    }();
    return bTakesTier;
}

bool UFortSchematicItem::TakesCraftAmount()
{
    static const bool bTakesAmount = []
    {
        UFunction* Rpc = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerController:ServerCraftSchematic");
        return Rpc && Rpc->FindPropertyByName(FName(L"CraftAmount", FNAME_Find)) != nullptr;
    }();
    return bTakesAmount;
}

UFortSchematicItemDefinition* UFortSchematicItem::GetSchematicDefinitionAtTier(uint8_t RequestedTier) const
{
    UFortSchematicItemDefinition* const OwnDefinition = Cast<UFortSchematicItemDefinition>(reinterpret_cast<UObject*>(GetItemDefinitionBP()));
    if (RequestedTier == 0 || !OwnDefinition)
    {
        return OwnDefinition;
    }
    // Core reads the lower definition's recipe and quantity by its UFunctions.
    if (Natives::UFortSchematicItem_GetSchematicDefinitionAtTier && UFortSchematicItemDefinition::FindStaticFunction_GetRecipe() && UFortSchematicItemDefinition::FindStaticFunction_GetQuantityProduced())
    {
        return Natives::UFortSchematicItem_GetSchematicDefinitionAtTier(this, RequestedTier);
    }
    return UFortItemDefinition::HasTier() && RequestedTier < static_cast<uint8_t>(OwnDefinition->Tier) ? nullptr : OwnDefinition;
}

bool UFortSchematicItem::CanCraftSchematic(AFortPlayerController* PlayerController, uint8_t& OutFailCause, bool bConsiderReservedItems, int32_t Count, uint8_t RequestedTier)
{
    if (!Natives::UFortSchematicItem_CanCraftSchematic && !Finder::ResolveCraftingLive())
    {
        return false;
    }
    // 7.10 (CL-4667333, 0x109FA70) takes the tier before the count: (PlayerController, OutFailCause,
    // bConsiderReservedItems, Tier, Count). The tier picks the definition whose recipe is checked (0x10AFA20: the
    // schematic's own for 0 or a tier at or above its own, else a lower tier's) and the count multiplies each cost. Its
    // callers pass both ([rsp+20h] the tier, [rsp+28h] the count: 0x12B2A40, 0x10BD54E); 7.00's (0x106FAC0) take the count
    // at [rsp+20h].
    if (TakesRequestedTier())
    {
        using FCanCraftSchematicWithTier = bool (*)(UFortSchematicItem*, AFortPlayerController*, uint8_t*, bool, int32_t, int32_t);
        return reinterpret_cast<FCanCraftSchematicWithTier>(Natives::UFortSchematicItem_CanCraftSchematic)(this, PlayerController, &OutFailCause, bConsiderReservedItems, RequestedTier, Count);
    }
    return Natives::UFortSchematicItem_CanCraftSchematic(this, PlayerController, &OutFailCause, bConsiderReservedItems, Count);
}

int32_t UFortSchematicItem::ServerCraftSchematic(AFortPlayerController* PlayerController, int32_t PostCraftSlot, int32_t CraftAmount, uint8_t RequestedTier)
{
#if WITH_SERVER_CODE
    // The slot the RPC passes on is where the item goes, never an amount: read as one, a quick bar slot above 0 crafted and
    // charged that many times.
    uint8_t FailCause = 0;
    const int32_t Count = CraftAmount > 0 ? CraftAmount : 1;
    // The amount is the client's, and CanCraftSchematic multiplies each cost by it as an int32 (13.20 0x2A09900): a huge one
    // wraps to a free craft of as many items. No backpack holds the ingredients of this many.
    if (Count > MAX_uint16)
    {
        UE_LOG(LogFort, Warning, TEXT("ServerCraftSchematic: %s refused, an amount of %d"), *GetName(), Count);
        return 0;
    }
    // 7.10's Down-Tier Crafting: a tier below the schematic's own crafts the lower tier's item from its own recipe. Without
    // that definition it's refused rather than charged and given as the higher (CanCraftSchematic doesn't test it for null).
    UFortSchematicItemDefinition* const Definition = GetSchematicDefinitionAtTier(RequestedTier);
    const bool bLowerTier = static_cast<const UFortItemDefinition*>(Definition) != GetItemDefinitionBP();
    if (!Definition)
    {
        UE_LOG(LogFort, Warning, TEXT("ServerCraftSchematic: %s has no definition at tier %d"), *GetName(), static_cast<int32_t>(RequestedTier));
        return 0;
    }
    if (!PlayerController || !CanCraftSchematic(PlayerController, FailCause, false, Count, RequestedTier))
    {
        UE_LOG(LogFort, Warning, TEXT("ServerCraftSchematic: cannot craft %s x%d (fail cause %d)"), *GetName(), Count, static_cast<int32_t>(FailCause));
        return 0;
    }

    UFortWorldItemDefinition* ResultDefinition = Definition->GetResultWorldItemDefinition();
    const int32_t QuantityProduced = (bLowerTier ? Definition->GetQuantityProduced() : GetSchematicQuantityProduced()) * Count;
    if (!ResultDefinition || QuantityProduced <= 0)
    {
        UE_LOG(LogFort, Warning, TEXT("ServerCraftSchematic: %s has no result item (definition %s, quantity %d)"), *GetName(), *GetNameSafe(Definition), QuantityProduced);
        return 0;
    }

    if (!PlayerController->bCraftFree)
    {
        struct FIngredient
        {
            UFortWorldItemDefinition* Definition;
            int32_t Needed;
            bool bIsConsumed;
        };
        TArray<FIngredient> Ingredients;
        const auto AddIngredient = [&Ingredients, Count](UFortWorldItemDefinition* IngredientDefinition, int32_t PerCraft, bool bIsConsumed)
        {
            if (IngredientDefinition && PerCraft > 0)
            {
                Ingredients.Add(FIngredient{ IngredientDefinition, PerCraft * Count, bIsConsumed });
            }
        };

        if (UFunction* GetRecipe = bLowerTier ? UFortSchematicItemDefinition::FindStaticFunction_GetRecipe() : FindStaticFunction_GetSchematicRecipe())
        {
            // 1.11 has no GetSchematicRequirements: its recipe's costs, read as 1.11's CanCraftSchematic (0x6CEC30) reads
            // them, each cost's item loaded from its soft pointer. Every cost is taken: CanCraftSchematic and the reserved
            // count of a craft in progress (2.1 0x6CF310, 0x893250) never read the recipe's bIsConsumed, which the trap and
            // ammo rows of CraftingRecipes_New leave false. Reading it made crafting free: the client's reservation ended with the
            // craft and the ingredients were back (#193).
            Reflection::FParams RecipeFrame(GetRecipe, true);
            const FRecipe* Recipe = bLowerTier ? Definition->GetRecipe(RecipeFrame) : GetSchematicRecipe(RecipeFrame);
            TStructArray<FFortItemQuantityPair>* Costs = Recipe ? &Recipe->RecipeCosts : nullptr;
            for (int32_t Index = 0; Costs && Index < Costs->Num(); ++Index)
            {
                FFortItemQuantityPair& Cost = (*Costs)[Index];
                AddIngredient(Cast<UFortWorldItemDefinition>(reinterpret_cast<UObject*>(Cost.LoadItemDefinition())), Cost.Quantity, true);
            }
        }
        else
        {
            TStructArray<FSchematicRequirement> Requirements;
            GetSchematicRequirements(Requirements);
            for (int32_t Index = 0; Index < Requirements.Num(); ++Index)
            {
                FSchematicRequirement& Requirement = Requirements[Index];
                AddIngredient(Cast<UFortWorldItemDefinition>(reinterpret_cast<UObject*>(static_cast<UFortItemDefinition*>(Requirement.ItemDefinition))), Requirement.Count, Requirement.bIsConsumed);
            }
            FMemory::Free(Requirements.GetData());
        }

        // What's missing of an ingredient is crafted from its own schematic, at the same tier as CanCraftSchematic checks it
        // (13.20 0x2A09900 passes its tier on). All of it has to be there before anything is taken.
        for (const FIngredient& Ingredient : Ingredients)
        {
            const int32_t Owned = PlayerController->GetItemQuantity(Ingredient.Definition);
            UFortSchematicItem* const IngredientSchematic = Owned < Ingredient.Needed ? PlayerController->GetSchematicForItem(Ingredient.Definition) : nullptr;
            if (IngredientSchematic)
            {
                const int32_t IngredientProduced = FMath::Max(IngredientSchematic->GetSchematicQuantityProduced(), 1);
                IngredientSchematic->ServerCraftSchematic(PlayerController, -1, (Ingredient.Needed - Owned + IngredientProduced - 1) / IngredientProduced, RequestedTier);
            }
        }
        for (const FIngredient& Ingredient : Ingredients)
        {
            const int32_t Owned = PlayerController->GetItemQuantity(Ingredient.Definition);
            if (Owned < Ingredient.Needed)
            {
                UE_LOG(LogFort, Warning, TEXT("ServerCraftSchematic: %s x%d stopped, %d of %d %s"), *GetName(), Count, Owned, Ingredient.Needed, *Ingredient.Definition->GetName());
                return 0;
            }
        }
        for (const FIngredient& Ingredient : Ingredients)
        {
            if (Ingredient.bIsConsumed)
            {
                UFortKismetLibrary::K2_RemoveItemFromPlayer(PlayerController, Ingredient.Definition, Ingredient.Needed);
            }
        }
    }

    UFortQuestManager* QuestManager = PlayerController->GetQuestManager(ESubGame::GetCampaign());
    // The schematic's level, held to a lower tier's top (best guess: the update's "lower level", Epic's body is in no build).
    int32_t Level = GetLevel();
    if (bLowerTier && UFortSchematicItemDefinition::HasMaxLevel() && Definition->MaxLevel > 0)
    {
        Level = FMath::Min(Level, static_cast<int32_t>(Definition->MaxLevel));
    }
    // From 4.2 every weapon and trap schematic carries one perk per alteration slot (Core-Backend #270). The item crafted
    // from it carries the perks its level and rarity unlock, as the backend's CraftWorldItem gives them: the weapon then
    // applies them when it's equipped and a placed trap gets them, both from the item's GetActiveAlterations.
    TArray<FString> AlterationTemplateIds;
    TArray<UObject*> Alterations;
    GetActiveAlterationTemplateIds(AlterationTemplateIds, Alterations, bLowerTier ? Level : -1);
    if (ResultDefinition->GetMaxStackSize() > 1)
    {
        // Traps stack too. CanCraftSchematic measures the room for an entry of the schematic's level and perks (13.20
        // 0x251DEE0's arguments), so that's what is given; ammo's and ingredients' schematics are level 1 without perks.
        // It measures one craft's items whatever the count, so what doesn't fit is handled as GiveItemToInventoryOwner does:
        // a trap past the backpack's size is kept as overflow, anything else drops at the pawn.
        AFortInventory* const StackInventory = PlayerController->WorldInventory;
        if (Alterations.Num() == 0 || !StackInventory)
        {
            UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, ResultDefinition, QuantityProduced, true, FMath::Max(Level, 1));
        }
        else
        {
            UScriptStruct* const EntryStruct = FFortItemEntry::StaticStruct();
            TArray<uint8_t> EntryStorage;
            EntryStorage.AddZeroed(static_cast<int32_t>(EntryStruct->GetStructureSize()));
            FFortItemEntry* const CraftedEntry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
            FFortItemEntry::Construct(CraftedEntry, ResultDefinition, QuantityProduced, FMath::Max(Level, 1));
            CraftedEntry->SetAlterations(AlterationTemplateIds, Alterations);
            const int32_t Given = StackInventory->AddItemStacks(*CraftedEntry, QuantityProduced - StackInventory->GetOverflowAmount(*CraftedEntry, false), -1, true, true,
                [StackInventory](UFortWorldItem* Existing, int32_t Added)
                {
                    FFortItemEntry& ExistingEntry = Existing->ItemEntry;
                    StackInventory->UpdateWorldItemCount(Existing, ExistingEntry.Count + Added);
                    ExistingEntry.AddNewItemCount(Added, true);
                },
                [&](int32_t StackCount, bool bOverflow) -> UFortWorldItem*
                {
                    UFortWorldItem* const WorldItem = Cast<UFortWorldItem>(ResultDefinition->CreateTemporaryItemInstanceBP(StackCount, FMath::Max(Level, 1)));
                    if (!WorldItem)
                    {
                        return nullptr;
                    }
                    FFortItemEntry& NewEntry = WorldItem->ItemEntry;
                    NewEntry.inventory_overflow_date = bOverflow;
                    NewEntry.SetAlterations(AlterationTemplateIds, Alterations);
                    WorldItem->SetOwningControllerForTemporaryItem(PlayerController);
                    StackInventory->AddWorldItem(WorldItem);
                    NewEntry.SetNewItemCount(StackCount, true);
                    if (!bOverflow)
                    {
                        PlayerController->TryAddToQuickBar(WorldItem);
                    }
                    return WorldItem;
                });
            AFortPawn* const Pawn = PlayerController->MyFortPawn;
            if (Given < QuantityProduced && Pawn)
            {
                CraftedEntry->Count = QuantityProduced - Given;
                const FVector Location = Pawn->GetTransform().GetLocation();
                if (AFortPickup* const Pickup = AFortPickup::CreatePickup(PlayerController->GetWorld(), *CraftedEntry, &Location))
                {
                    Pickup->TossPickup(Location, Pawn, 0);
                }
            }
            EntryStruct->DestroyStruct(CraftedEntry);
            if (Given > 0)
            {
                UFortItemCollectedParams::SendItemCollected(PlayerController, ResultDefinition, Given);
            }
        }
        if (QuestManager)
        {
            QuestManager->SendItemStatEvent(EFortQuestObjectiveStatEvent::GetCraft(), ResultDefinition, QuantityProduced);
        }
        return QuantityProduced;
    }

    AFortInventory* Inventory = PlayerController->WorldInventory;
    AFortQuickBars* Bars = PlayerController->QuickBars;
    for (int32_t Crafted = 0; Crafted < QuantityProduced; ++Crafted)
    {
        UFortWorldItem* WorldItem = Cast<UFortWorldItem>(ResultDefinition->CreateTemporaryItemInstanceBP(1, Level));
        if (!Inventory || !WorldItem)
        {
            return Crafted;
        }

        if (Alterations.Num() > 0)
        {
            static_cast<FFortItemEntry&>(WorldItem->ItemEntry).SetAlterations(AlterationTemplateIds, Alterations);
        }
        // CanCraftSchematic measures the room for one craft: the rest of a larger request is overflow, as the stacks above.
        FFortItemEntry& NewEntry = WorldItem->ItemEntry;
        const bool bOverflow = ResultDefinition->bInventorySizeLimited && Inventory->IsBackpackFull();
        NewEntry.inventory_overflow_date = bOverflow;
        WorldItem->SetOwningControllerForTemporaryItem(PlayerController);
        Inventory->AddWorldItem(WorldItem);
        NewEntry.SetNewItemCount(1, true);
        if (bOverflow)
        {
            continue;
        }

        // The first one goes to the primary quick bar slot the player crafted it into (FortInventoryContext's
        // CraftAndSlotSchematic) when that slot takes it and is free; otherwise, and for the rest, the first free slot.
        const EFortQuickBars Primary = EFortQuickBars::GetPrimary();
        const bool bPostCraftSlot = Crafted == 0 && Bars && PostCraftSlot >= 0 && PostCraftSlot < Bars->GetQuickBar(Primary).Slots.Num()
            && Bars->GetSlotData(Primary, PostCraftSlot).AcceptedItemTypes.Contains(ResultDefinition->ItemType)
            && Bars->GetSlot(Primary, PostCraftSlot).Items.Num() == 0;
        if (bPostCraftSlot)
        {
            Bars->ServerAddItemInternal(NewEntry.ItemGuid, Primary, PostCraftSlot);
        }
        else
        {
            PlayerController->TryAddToQuickBar(WorldItem);
        }
    }
    if (QuestManager)
    {
        QuestManager->SendItemStatEvent(EFortQuestObjectiveStatEvent::GetCraft(), ResultDefinition, QuantityProduced);
    }
    return QuantityProduced;
#else
    return 0;
#endif
}

void UFortSchematicItem::HookVTables()
{
    if (!Finder::ResolveCraftingLive())
    {
        return;
    }

    const int32_t Index = Natives::UFortSchematicItem_ServerCraftSchematicIndex;
    UObject* SchematicDefault = StaticClass()->GetDefaultObject(false);
    void** SchematicVTable = SchematicDefault ? *reinterpret_cast<void***>(SchematicDefault) : nullptr;
    void* const Stripped = SchematicVTable ? SchematicVTable[Index] : nullptr;
    if (!Stripped)
    {
        UE_LOG(LogFortInventory, Error, TEXT("Finder: UFortSchematicItem::ServerCraftSchematic slot not found"));
        return;
    }

    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Stripped)
        {
            Hooks::SwapVTable(L"UFortSchematicItem::ServerCraftSchematic", VTable, Index, reinterpret_cast<void*>(&ServerCraftSchematicHK));
        }
    }
}

int32_t UFortSchematicItem::ServerCraftSchematicHK(UFortSchematicItem* This, AFortPlayerController* PlayerController, int32_t PostCraftSlot, int32_t CraftAmountOrTier, uint8_t RequestedTier)
{
    // Before 7.10 r9 holds nothing of the call's. 7.10 passes RequestedTier in it (the game's own call, 0x12ECD30:
    // Schematic, PlayerController, PostCraftSlot, RequestedTier). With a CraftAmount in the RPC, r9d is the amount and the
    // tier is the fifth argument: 7.40 0x1427E0D, 8.51 0x17046F0, 9.41 0x196E340, 10.40 0x19C6920, 11.31 0x1E3CB28, 12.00
    // 0x21307B0, 12.21 0x225BE00, 12.61 0x2399A70, 13.20 0x287E190. Read as a tier, an amount of 1 refused every schematic
    // above tier I.
    if (TakesCraftAmount())
    {
        return This->ServerCraftSchematic(PlayerController, PostCraftSlot, CraftAmountOrTier, TakesRequestedTier() ? RequestedTier : 0);
    }
    return This->ServerCraftSchematic(PlayerController, PostCraftSlot, 1, TakesRequestedTier() ? static_cast<uint8_t>(CraftAmountOrTier) : 0);
}
