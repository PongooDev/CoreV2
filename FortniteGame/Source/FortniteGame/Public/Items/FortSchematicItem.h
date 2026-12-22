#pragma once

#include "Items/FortItem.h"
#include "StructArray.h"
#include "UObject/AssetPtr.h"
#include "UObject/PrimaryAssetId.h"

class AFortPlayerController;
class UFortItemDefinition;
class UFortSchematicItemDefinition;

namespace Reflection
{
    class FParams;
}

struct FSchematicRequirement
{
    DefineUnrealStruct(FSchematicRequirement, FortniteGame)
    DefineUProperty(UFortItemDefinition*, ItemDefinition)
    DefineUProperty(int32_t, Count)
    DefineUProperty(bool, bIsConsumed)
};

// An item and how many of it (from 1.11), a recipe's cost or result: the item is a soft pointer, and from 10.40 a primary
// asset id (ItemPrimaryAssetId, "Ingredient:Ingredient_Nuts_Bolts"; the struct shrinks to 0x14).
struct FFortItemQuantityPair
{
    DefineUnrealStruct(FFortItemQuantityPair, FortniteGame)
    DefineUProperty(int32_t, Quantity)

    // The item, loaded, from whichever of the two the build reflects.
    UFortItemDefinition* LoadItemDefinition() const;
    // 10.40+.
    static bool HasItemPrimaryAssetId() { return Member_ItemPrimaryAssetId.IsAvailable(); }
    void SetItemDefinition(UFortItemDefinition* InItemDefinition);

private:
    DefineUProperty(TAssetPtr<UFortItemDefinition>, ItemDefinition)
    DefineUProperty(FPrimaryAssetId, ItemPrimaryAssetId)
};

// A schematic's recipe (from 1.11, an FTableRowBase), which replaces 1.10's FSchematicRequirement list: what it costs
// (RecipeCosts), bIsConsumed (one flag for the recipe, which crafting doesn't read: every cost is taken) and what it makes.
struct FRecipe
{
    DefineUnrealStruct(FRecipe, FortniteGame)
    DefineUStructArrayProperty(FFortItemQuantityPair, RecipeResults)
    DefineUProperty(bool, bIsConsumed)
    DefineUStructArrayProperty(FFortItemQuantityPair, RecipeCosts)
};

// An account item with perks (a schematic). Alterations holds the template id of each alteration slot's perk ("" for an
// empty slot), the MCP item's "alterations"; the profile load puts the definition each one names at the same index of
// AlterationInstances (4.2 0xD436A0).
class UFortAlterableItem : public UFortItem
{
    DefineUnrealClass(UFortAlterableItem, FortniteGame)

public:
    // The template ids of the perks GetActiveAlterations returns, in its order: what a crafted item's
    // AlterationDefinitions carries. False when the build has no perks on schematics.
    // PretendLevel: the perks of the schematic at that level (-1: its own).
    bool GetActiveAlterationTemplateIds(TArray<FString>& OutTemplateIds, TArray<UObject*>& OutDefinitions, int32_t PretendLevel = -1) const;

private:
    DefineUProperty(TArray<FString>, Alterations)
    DefineUProperty(TArray<UObject*>, AlterationInstances)
};

class UFortSchematicItem : public UFortAlterableItem
{
    DefineUnrealClass(UFortSchematicItem, FortniteGame)
    DefineUFunction(GetSchematicRequirements)
    DefineUFunction(GetSchematicRecipe)
    DefineUFunction(GetSchematicQuantityProduced)

public:
    // Up to 1.10; 1.11 has GetSchematicRecipe in its place.
    void GetSchematicRequirements(TStructArray<FSchematicRequirement>& Requirements) const;
    // From 1.11. The recipe is returned by value, which Core has no layout for: it stays in Recipe's frame, which
    // destroys it, and the result points there (null when the build has no GetSchematicRecipe).
    FRecipe* GetSchematicRecipe(Reflection::FParams& Recipe) const;
    int32_t GetSchematicQuantityProduced() const;
    // RequestedTier (7.10's): 0, or a tier at or above the schematic's own, is the schematic's own recipe.
    bool CanCraftSchematic(AFortPlayerController* PlayerController, uint8_t& OutFailCause, bool bConsiderReservedItems, int32_t Count, uint8_t RequestedTier = 0);
    // The game calls it with the RPC's PostCraftSlot, the primary quick bar slot the crafted item goes to (-1: the first
    // free one), as 2.2's AFortPlayerController::ServerCraftSchematic_Implementation (0x897AD0) does; 7.10's (0x12ECCA0)
    // passes the RPC's RequestedTier after it, and once the RPC has a CraftAmount (seen from 7.40 to 13.20, and 21.40)
    // that comes before the tier. Core crafts an ingredient's shortfall with a CraftAmount of its own.
    int32_t ServerCraftSchematic(AFortPlayerController* PlayerController, int32_t PostCraftSlot, int32_t CraftAmount = 1, uint8_t RequestedTier = 0);

    // From 7.10 (CL-4667333, Down-Tier Crafting) crafting takes a tier: AFortPlayerController::ServerCraftSchematic has
    // RequestedTier.
    static bool TakesRequestedTier();
    // The RPC has a CraftAmount (bulk crafting).
    static bool TakesCraftAmount();
    // The schematic's own definition for 0 or a tier at or above its own, else the lower tier's that it evolved from.
    // Null when the build's can't be found or the schematic has no such tier.
    UFortSchematicItemDefinition* GetSchematicDefinitionAtTier(uint8_t RequestedTier) const;

    static void HookVTables();

private:
    static int32_t ServerCraftSchematicHK(UFortSchematicItem* This, AFortPlayerController* PlayerController, int32_t PostCraftSlot, int32_t CraftAmountOrTier, uint8_t RequestedTier);
};
